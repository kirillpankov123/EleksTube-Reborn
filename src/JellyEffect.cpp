#pragma GCC optimize("O2", "reciprocal-math", "no-math-errno")
#include "JellyEffect.h"
#include "FrameSprite.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "FastShade.h"
#include "Parallel.h"

typedef DisplayEffect DE;

namespace
{
constexpr int TW = DE::SCREEN_W; // 135
constexpr int TH = DE::SCREEN_H; // 240
constexpr int NT = 6;
constexpr int PITCH = DE::PITCH;
constexpr int CW = DE::CANVAS_W;
constexpr int TCOLS = 17, TROWS = 30; // 8x8 tiles per tube
constexpr float PI_F = 3.14159265f;

constexpr int MAXJ = 14;  // 6 resident + two schools of 3 + spare
constexpr int NM = 150;   // plankton
constexpr int MAXB = 4;   // blooms
constexpr int NTENT = 7, TPTS = 10, NARM = 3, APTS = 9, NRIB = 6, RPTS = 5, HPTS = 8;
constexpr int OFF_ARM = NTENT * TPTS;                 // 70
constexpr int OFF_RIB = OFF_ARM + NARM * APTS;        // 97
constexpr int OFF_HL = OFF_RIB + NRIB * RPTS;         // 127
constexpr int NPTS = OFF_HL + HPTS;                   // 135

// 1.0 = ONE in the accumulation planes (11 bit; room for 32 additive layers in a uint16)
constexpr int ONE = 2048;

constexpr float BLOOM_LIFE = 2.8f, BLOOM_R0 = 12, BLOOM_RMAX = 230; // seconds, px

const float COLS[5][3] = {{0, 0.9f, 1}, {1, 0.12f, 0.7f}, {0.55f, 0.25f, 1}, {1, 0.5f, 0.08f}, {0.15f, 1, 0.45f}};

inline float rnd() { return (float)random(0, 1000000) / 1000000.0f; }
inline float rr(float a, float b) { return a + (b - a) * rnd(); }
inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int floori(float x) { int t = (int)x; return (float)t > x ? t - 1 : t; }
inline float fminf_(float a, float b) { return a < b ? a : b; }
inline float fmaxf_(float a, float b) { return a > b ? a : b; }
inline float rsq(float x) // 1/sqrt(x), one Newton step (0.2 %)
{
  float xh = 0.5f * x;
  uint32_t i;
  memcpy(&i, &x, 4);
  i = 0x5f3759df - (i >> 1);
  float y;
  memcpy(&y, &i, 4);
  return y * (1.5f - xh * y * y);
}
inline int16_t q4(float v) { return (int16_t)floori(v * 4 + 0.5f); }
inline float tubeCx(int i) { return i * PITCH + TW / 2.0f; }

uint8_t SQ256[256]; // sqrt(i/255) * 255 (index = d^2 / R^2 * 255)
uint8_t QL256[256]; // (1 - sqrt(i/255)) * 255
float TAL[10];      // tentacle alpha per segment: 0.5 * (1 - m/10)^1.3

struct Pt { int16_t x, y; }; // 1/4 px, canvas coordinates

constexpr int NSEG = 8; // visible tentacle segments (the fade reaches 0 at the tip)
constexpr int HN = 28; // trail history (frames)

struct Jelly
{
  float x, y, r, ph, sd, vx, vy, s, flare, a, depth;
  float hd;                        // heading: angle from "up", + = to the right (rad)
  float tx, ty, dwell, trav, per;  // target point, dwell timer at it, time since the target was chosen, pulse period
  float col[3];
  bool alive, temp, leaving, arrived;
  int8_t tt, home;                 // target tube, home tube (where a resident lives; schools push it out for a while)
  int16_t trX[HN], trY[HN];        // position history (1/4 px), ring indexed like Mem::ht
  float toX[10], toY[10];          // tentacle trail offsets per segment (px)
  float aoX[9], aoY[9];            // oral arm trail offsets
  // ---- drawn geometry (prepared every step)
  float cx, cy, bw, bh, al;
  float ibw, ibh, ibw2, ibh2, lo2, hi2, loI2, hiI2, invRg2;
  float sk[8];                     // skirt anchor heights: [0] = cy, [1..7] = ends of the 7 scallops
  int Ck[3], Lk[3];                // colour, light colour (ONE = 1.0)
  int aF0, aF1, aIn, aRim;         // alphas x256
  int16_t bx0, by0, bx1, by1;      // last drawn body box (canvas, inclusive); bx1 < bx0 = nothing
  // ---- snapped halo
  bool hOn;
  int16_t hx, hy, hR;
  uint8_t hq;
  int hk[3];                       // colour * alpha * 256 * ONE
  Pt pts[NPTS];
};

struct Mote
{
  float x, y, e;
  int16_t dx, dy;       // drawn position (canvas), dx < -100 = not drawn yet
  int8_t vx, vy;        // 1/16 px/s
  uint8_t p, f;         // phase (0..2pi in 256), twinkle rate
  uint8_t ec[3];        // flare colour (0..255)
  uint8_t col[3];       // drawn colour (0..255)
  uint8_t sz;           // drawn size 1 / 2
};

struct Bloom
{
  bool alive;
  float x, y, t;
  float col[3];
  float prevRr;         // ring radius at the last step (-1 = none yet)
  uint8_t gq;           // drawn centre glow (alpha x255)
  int hk[3];
  float rr, rr2, hw1, hw2, env; // ring radii / half widths now, envelope (0..1)
  int a1, a2;           // ring alphas x256
  int Ck[3];
};
} // namespace

struct JellyEffect::Core
{
  uint16_t *scratch;
  uint32_t scratchWords;
  uint32_t ph[8];
};

struct JellyEffect::Mem
{
  float time;
  uint32_t lastMs;
  float tSchool;
  int lastCol;
  bool frozen;          // test hook: dt = 0
  float ht[HN];         // sim time of every history frame (shared by all medusae)
  int hh, hn;           // newest history frame, valid frames
  float cd[NT];
  float cdAll;
  bool full;
  bool scratchOwned;
  float W[MAXJ][NT];
  Jelly jel[MAXJ];
  Mote mo[NM];
  Bloom bl[MAXB];
  uint32_t mask[NT][TROWS];
  struct Run { uint8_t t; uint8_t x0, y0, w, h8; };
  Run runs[96];
  int nruns;
  volatile int nextRun;
  FastShade fs;
  Core core[2];
  uint32_t pxCount, frames;

  // ------------------------------------------------------------------ dirty tiles
  void markBox(int x0, int y0, int x1, int y1)
  {
    if (y1 < 0 || y0 >= TH) return;
    y0 = imax(y0, 0);
    y1 = imin(y1, TH - 1);
    int r0 = y0 >> 3, r1 = y1 >> 3;
    for (int t = 0; t < NT; t++)
    {
      int lx0 = x0 - t * PITCH, lx1 = x1 - t * PITCH;
      if (lx1 < 0 || lx0 >= TW) continue;
      lx0 = imax(lx0, 0);
      lx1 = imin(lx1, TW - 1);
      uint32_t bits = ((1u << ((lx1 >> 3) - (lx0 >> 3) + 1)) - 1) << (lx0 >> 3);
      for (int r = r0; r <= r1; r++) mask[t][r] |= bits;
    }
  }

  // Tiles that touch the ring band r0..r1 around (bx, by).
  void markAnnulus(float bx, float by, float r0, float r1)
  {
    if (r0 < 0) r0 = 0;
    const float r0s = r0 * r0, r1s = r1 * r1;
    int ya = imax(0, floori(by - r1)), yb = imin(TH - 1, floori(by + r1));
    if (yb < ya) return;
    for (int t = 0; t < NT; t++)
    {
      int xa = imax(0, floori(bx - r1) - t * PITCH), xb = imin(TW - 1, floori(bx + r1) - t * PITCH);
      if (xb < xa) continue;
      for (int row = ya >> 3; row <= (yb >> 3); row++)
      {
        float ty0 = row * 8.0f, ty1 = ty0 + 8.0f;
        float dyn = fmaxf_(0, fmaxf_(ty0 - by, by - ty1));
        float dyf = fmaxf_(fabsf(by - ty0), fabsf(by - ty1));
        for (int col = xa >> 3; col <= (xb >> 3); col++)
        {
          float tx0 = t * PITCH + col * 8.0f, tx1 = tx0 + 8.0f;
          float dxn = fmaxf_(0, fmaxf_(tx0 - bx, bx - tx1));
          float dxf = fmaxf_(fabsf(bx - tx0), fabsf(bx - tx1));
          if (dxn * dxn + dyn * dyn <= r1s && dxf * dxf + dyf * dyf >= r0s) mask[t][row] |= 1u << col;
        }
      }
    }
  }

  // ------------------------------------------------------------------ model
  static int tubeOf(float x)
  {
    int t = (int)floorf(x / PITCH + 0.5f);
    return t < 0 ? 0 : (t >= NT ? NT - 1 : t);
  }
  static float yLo(float r) { return 0.95f * r + 8; }
  static float yHi(float r) { return fmaxf_(yLo(r) + 10, TH - 1.6f * r - 10); }
  static float xLim(float r) { return fmaxf_(0, TW / 2.0f - 0.95f * r - 6); }

  // Pulse shape: contraction over the first PC of the cycle (smooth 0 -> 1), then a slow smooth reopening.
  static constexpr float PC = 0.22f;
  static float sOf(float ph)
  {
    return ph < PC ? 0.5f - 0.5f * cosf(PI_F * ph / PC) : 0.5f + 0.5f * cosf(PI_F * (ph - PC) / (1 - PC));
  }

  void histFill(Jelly &j)
  {
    for (int n = 0; n < HN; n++) { j.trX[n] = q4(j.x); j.trY[n] = q4(j.y); }
  }

  void makeJ(Jelly &j, bool bottom, bool fade)
  {
    memset(&j, 0, sizeof(j));
    int ci;
    do { ci = (int)(rnd() * 5); if (ci > 4) ci = 4; } while (ci == lastCol);
    lastCol = ci;
    j.r = rr(21, 54);
    j.per = 2.8f + j.r * 0.03f;
    j.x = rr(0, CW);
    j.y = bottom ? TH + j.r + 4 : rr(60, 180);
    j.ph = rnd();
    j.s = sOf(j.ph);
    j.sd = rr(0, 6.3f);
    j.hd = 0;
    j.a = fade ? 0 : 1;
    j.depth = 0.55f + 0.45f * j.r / 54;
    for (int c = 0; c < 3; c++) j.col[c] = COLS[ci][c];
    j.alive = true;
    j.bx1 = -1;
    j.tt = -1;
    histFill(j);
  }

  Jelly *freeSlot()
  {
    for (int i = 0; i < MAXJ; i++)
      if (!jel[i].alive) return &jel[i];
    return nullptr;
  }

  // New target for a resident: the least occupied tube (a bit of distance cost, a bit of luck), a free vertical slot.
  void pickTarget(Jelly &j, int excl)
  {
    int occ[NT] = {0, 0, 0, 0, 0, 0};
    float oy[NT] = {-1, -1, -1, -1, -1, -1};
    for (int i = 0; i < MAXJ; i++)
    {
      const Jelly &q = jel[i];
      if (!q.alive || &q == &j || q.leaving || q.tt < 0) continue;
      occ[q.tt]++;
      oy[q.tt] = q.ty;
    }
    const int cur = tubeOf(j.x);
    int best = -1;
    float bs = 1e9f;
    for (int t = 0; t < NT; t++)
    {
      if (t == excl) continue;
      float sc = occ[t] * 100.0f + abs(t - cur) * 9.0f + (t == j.home && !j.temp ? -60.0f : 0) + rnd() * 22;
      if (sc < bs) { bs = sc; best = t; }
    }
    if (best < 0) best = (cur + 1) % NT;
    const float lo = yLo(j.r), hi = yHi(j.r), mid = 0.5f * (lo + hi);
    float ty;
    if (oy[best] >= 0) ty = oy[best] < mid ? rr(mid + 14, hi) : rr(lo, mid - 14);
    else ty = rr(lo, hi);
    const float xl = xLim(j.r);
    j.tt = (int8_t)best;
    j.tx = tubeCx(best) + rr(-xl, xl);
    j.ty = clampf(ty, lo, hi);
    j.dwell = rr(26, 50);
    j.trav = 0;
    j.arrived = false;
  }

  // A spot in tube t, in the half of the tube the other occupant (if any) does not use.
  void setSpot(Jelly &j, int t)
  {
    float oy = -1;
    for (int i = 0; i < MAXJ; i++)
    {
      const Jelly &q = jel[i];
      if (q.alive && &q != &j && !q.leaving && q.tt == t) oy = q.ty;
    }
    const float lo = yLo(j.r), hi = yHi(j.r), mid = 0.5f * (lo + hi), xl = xLim(j.r);
    float ty = oy < 0 ? rr(lo, hi) : (oy < mid ? rr(mid + 14, hi) : rr(lo, mid - 14));
    j.tt = (int8_t)t;
    j.tx = tubeCx(t) + rr(-xl, xl);
    j.ty = clampf(ty, lo, hi);
    j.trav = 0;
    j.arrived = false;
  }

  // Two neighbours swap tubes (they pass each other in different halves of the screen).
  bool trySwap(Jelly &a)
  {
    const int ta = a.tt;
    for (int pass = 0; pass < 2; pass++)
    {
      int tb = ta + ((pass == (rnd() < 0.5f)) ? 1 : -1);
      if (tb < 0 || tb >= NT) continue;
      for (int i = 0; i < MAXJ; i++)
      {
        Jelly &b = jel[i];
        if (!b.alive || b.temp || b.leaving || &b == &a || b.tt != tb || !b.arrived || b.home != tb || a.home != ta) continue;
        // a goes to tb; b to ta; opposite vertical halves
        const float lo = yLo(a.r), hi = yHi(a.r), mid = 0.5f * (lo + hi);
        a.tt = (int8_t)tb; a.home = (int8_t)tb;
        b.tt = (int8_t)ta; b.home = (int8_t)ta;
        a.tx = tubeCx(tb) + rr(-xLim(a.r), xLim(a.r));
        a.ty = clampf(rr(lo, mid - 10), yLo(a.r), yHi(a.r));
        b.tx = tubeCx(ta) + rr(-xLim(b.r), xLim(b.r));
        b.ty = clampf(rr(yLo(b.r) + 0.5f * (yHi(b.r) - yLo(b.r)) + 10, yHi(b.r)), yLo(b.r), yHi(b.r));
        a.dwell = rr(26, 50); b.dwell = rr(26, 50);
        a.trav = b.trav = 0; a.arrived = b.arrived = false;
        return true;
      }
    }
    return false;
  }

  // A small school of three arrives at tube k (k < 0: random), meets there, and leaves over the top.
  void school(int k, bool now)
  {
    if (k < 0) // the emptiest tube (a school already on its way counts a lot), a bit of luck
    {
      float occ[NT] = {0, 0, 0, 0, 0, 0};
      for (int i = 0; i < MAXJ; i++)
        if (jel[i].alive && !jel[i].leaving && jel[i].tt >= 0) occ[jel[i].tt] += jel[i].temp ? 10.0f : 1.0f;
      float bs = 1e9f;
      for (int t = 0; t < NT; t++)
      {
        float sc = occ[t] * 10 + rnd() * 12;
        if (sc < bs) { bs = sc; k = t; }
      }
    }
    for (int i = 0; i < MAXJ; i++) // make room
      if (jel[i].alive && !jel[i].temp && jel[i].tt == k)
      {
        Jelly &q = jel[i];
        int a = k > 0 && (k == NT - 1 || rnd() < 0.5f) ? k - 1 : k + 1;
        setSpot(q, a);
        q.dwell = 24; // outlasts the school, then it goes home
      }
    float ys[3] = {72, 122, 172};
    for (int i = 2; i > 0; i--) { int q = (int)(rnd() * (i + 1)); if (q > i) q = i; float tmp = ys[i]; ys[i] = ys[q]; ys[q] = tmp; }
    const float xs[3] = {-20, 0, 20};
    int idx[3] = {0, 1, 3};
    for (int i = 2; i > 0; i--) { int q = (int)(rnd() * (i + 1)); if (q > i) q = i; int tmp = idx[i]; idx[i] = idx[q]; idx[q] = tmp; }
    for (int mm = 0; mm < 3; mm++)
    {
      Jelly *jp = freeSlot();
      if (!jp) return;
      makeJ(*jp, !now, now);
      Jelly &j = *jp;
      j.r = rr(26, 40);
      j.per = 2.8f + j.r * 0.03f;
      j.depth = 0.55f + 0.45f * j.r / 54;
      j.tx = tubeCx(k) + xs[mm] + rr(-5, 5);
      j.ty = ys[mm];
      j.tt = (int8_t)k;
      j.dwell = 4;
      for (int c = 0; c < 3; c++) j.col[c] = COLS[idx[mm]][c];
      j.temp = true;
      if (now) { j.x = j.tx + rr(-6, 6); j.y = j.ty + rr(-8, 8); j.arrived = true; }
      else { j.x = j.tx + rr(-30, 30); j.y = TH + 0.75f * j.r + 10 + mm * 12; }
      histFill(j);
    }
  }

  // LED weight of tube i for a medusa: 1 - smoothstep(0, R, d); d = distance to the middle of the tube (vertical
  // distance counts a third), R = 1.25 tube pitches.
  float wOf(const Jelly &j, int i) const
  {
    float dx = j.x - tubeCx(i), dy = (j.y - TH / 2.0f) * 0.35f;
    float t = sqrtf(dx * dx + dy * dy) * (1.0f / (1.25f * PITCH));
    return t >= 1 ? 0 : 1 - t * t * (3 - 2 * t);
  }

  void killBoxes(Jelly &j)
  {
    if (j.bx1 >= j.bx0) markBox(j.bx0, j.by0, j.bx1, j.by1);
    if (j.hOn) markBox(j.hx - j.hR, j.hy - j.hR, j.hx + j.hR, j.hy + j.hR);
    j.bx1 = -1;
    j.hOn = false;
  }

  // Trail offset: where the medusa was `tau` seconds ago, relative to now (px).
  void trail(const Jelly &j, float tau, float &ox, float &oy) const
  {
    const float want = ht[hh] - tau;
    int n = 0;
    while (n + 1 < hn && ht[(hh - n + HN) % HN] > want) n++;
    const int pa = (hh - n + HN) % HN, pb = (pa + 1) % HN;
    float f = 0;
    if (n > 0)
    {
      float span = ht[pb] - ht[pa];
      f = span > 1e-4f ? clampf((want - ht[pa]) / span, 0, 1) : 1;
    }
    float xa = j.trX[pa] * 0.25f, ya = j.trY[pa] * 0.25f;
    float xb = j.trX[pb] * 0.25f, yb = j.trY[pb] * 0.25f;
    ox = xa + (xb - xa) * f - j.x;
    oy = ya + (yb - ya) * f - j.y;
  }

  void simulate(float dt, float t)
  {
    if (dt > 0)
    {
      hh = (hh + 1) % HN;
      if (hn < HN) hn++;
      float prev = ht[(hh + HN - 1) % HN];
      ht[hh] = hn > 1 ? prev + dt : 0;
      if (ht[hh] > 1000)
        for (int n = 0; n < HN; n++) ht[n] -= 900;
    }
    const float decay = expf(-0.8f * dt);
    for (int i = 0; i < MAXJ; i++)
    {
      Jelly &j = jel[i];
      if (!j.alive) continue;
      const float r = j.r;
      // ---- target bookkeeping
      if (!j.leaving)
      {
        float dx = j.tx - j.x, dy = j.ty - j.y;
        j.trav += dt;
        if (!j.arrived && fabsf(dx) < 24 && fabsf(dy) < 30) j.arrived = true;
        if (j.arrived && !j.temp && j.trav > 10) // wander inside the tube: a new spot every ~10 s
        {
          const float xl = xLim(r), lo = yLo(r), hi = yHi(r);
          j.tx = tubeCx(j.tt) + rr(-xl, xl);
          j.ty = clampf(j.ty + rr(-0.45f, 0.45f) * (hi - lo), lo, hi);
          j.trav = 0;
        }
        if (j.temp && j.trav > 16) { j.arrived = true; j.dwell = 0; } // a school never stays long
        if (j.arrived)
        {
          j.dwell -= dt;
          if (j.dwell <= 0)
          {
            if (j.temp)
            {
              j.leaving = true;
              j.tx = j.x + (i % 3 - 1) * 70.0f;
              j.ty = -4 * r - 40;
            }
            else if (rnd() < 0.5f || !trySwap(j)) pickTarget(j, -1);
          }
        }
        else if (!j.arrived && j.trav > 70) pickTarget(j, -1);
      }
      // ---- heading: towards the aim point, upright bell -> thrust is never downwards; turns smoothly
      {
        float dx = j.tx - j.x, dy = (j.ty - 8) - j.y;
        float lim = 1.0f + 0.5f * clampf(dy / 80, 0, 1) - 0.2f * clampf(-dy / 80, 0, 1); // flatter when above the target
        float want = clampf(atan2f(dx * 0.6f, fmaxf_(-dy + 10, 30)), -lim, lim);
        float turn = 0.8f * dt, da = want - j.hd;
        j.hd += clampf(da, -turn, turn);
      }
      // ---- pulse: contraction (bell squeezes, thrust = the squeeze), then a long glide while the bell reopens
      j.ph += dt / j.per;
      if (j.ph >= 1) j.ph -= floorf(j.ph);
      const float sN = sOf(j.ph);
      float dS = sN - j.s;
      j.s = sN;
      if (dS > 0 && j.ph < PC)
      {
        float dx = j.tx - j.x, dy = j.ty - j.y;
        float dist = sqrtf(dx * dx + dy * dy);
        float pw = j.leaving ? 1.8f : clampf(dist / 70, 0.4f, 1.8f);
        if (!j.leaving && dy > 15 && fabsf(dx) < 25) pw = 0.25f; // below the target: just sink
        float v0 = 52 * (0.8f + 0.2f * r / 54) * pw;
        j.vx += sinf(j.hd) * v0 * dS;
        j.vy -= cosf(j.hd) * v0 * dS;
      }
      // ---- soft repulsion between medusae
      for (int q = 0; q < MAXJ; q++)
      {
        if (q == i || !jel[q].alive) continue;
        const Jelly &o = jel[q];
        float ddx = j.x - o.x, ddy = j.y - o.y, d = sqrtf(ddx * ddx + ddy * ddy * 0.8f);
        float Rs = (r + o.r) * 0.95f + 40;
        if (d >= Rs || d < 1e-3f) continue;
        float f = (1 - d / Rs);
        f = f * f * 55 * dt / d;
        j.vx += ddx * f;
        j.vy += ddy * f * 0.6f;
      }
      j.vx *= decay;
      j.vy *= decay;
      j.x += j.vx * dt;
      // slow passive sinking, faster (bell relaxed) while the target is well below
      j.y += (j.vy + 5 + 14 * clampf((j.ty - j.y) / 60, 0, 1) * (j.leaving ? 0 : 1)) * dt;
      if (!j.temp)
      {
        j.x = clampf(j.x, 25, CW - 25);
        j.y = clampf(j.y, 0.5f * r, TH + 0.3f * r);
      }
      j.flare = fmaxf_(0, j.flare - dt * 0.7f);
      j.a = fminf_(1, j.a + dt * 0.8f);
      if (j.leaving && j.y < -2.8f * r - 12)
      {
        killBoxes(j);
        j.alive = false;
        continue;
      }
      if (dt > 0)
      {
        j.trX[hh] = q4(j.x);
        j.trY[hh] = q4(j.y);
      }
      // ---- trailing tentacles / arms: where the body was a moment ago
      for (int m = 1; m <= NSEG; m++) trail(j, 0.1f * m, j.toX[m], j.toY[m]);
      for (int m = 1; m <= 8; m++) trail(j, 0.075f * m, j.aoX[m], j.aoY[m]);
    }
    for (int i = 0; i < NM; i++)
    {
      Mote &m = mo[i];
      float p = m.p * (6.2832f / 256.0f);
      m.x += (m.vx * (1 / 16.0f) + 3 * sinf(t * 0.4f + p)) * dt;
      m.y += (m.vy * (1 / 16.0f) + 2 * cosf(t * 0.3f + p)) * dt;
      m.e *= expf(-dt * 1.8f);
      if (m.x < 0) m.x += CW;
      if (m.x >= CW) m.x -= CW;
      if (m.y < 0) m.y += TH;
      if (m.y >= TH) m.y -= TH;
    }
  }

  void meetings(float dt)
  {
    for (int i = 0; i < NT; i++) cd[i] = fmaxf_(0, cd[i] - dt);
    cdAll = fmaxf_(0, cdAll - dt);
    for (int j = 0; j < MAXJ; j++)
      for (int i = 0; i < NT; i++) W[j][i] = jel[j].alive ? wOf(jel[j], i) : 0;
    // two medusae that come close: a bloom at their middle (cooldown per tube)
    for (int a = 0; a < MAXJ; a++)
    {
      Jelly &p = jel[a];
      if (!p.alive || p.a < 0.7f || p.leaving) continue;
      for (int b = a + 1; b < MAXJ; b++)
      {
        Jelly &q = jel[b];
        if (!q.alive || q.a < 0.7f || q.leaving) continue;
        float dx = p.x - q.x, dy = p.y - q.y;
        float lim = (p.r + q.r) * 0.62f + 6; // the bells overlap clearly
        if (dx * dx + dy * dy > lim * lim) continue;
        float mx = 0.5f * (p.x + q.x), my = 0.5f * (p.y + q.y);
        int ti = tubeOf(mx);
        if (cd[ti] > 0 || cdAll > 0) continue;
        Bloom *bl_ = nullptr;
        for (int k = 0; k < MAXB; k++)
          if (!bl[k].alive) { bl_ = &bl[k]; break; }
        if (!bl_) continue;
        float col[3], mxc = 0;
        for (int c = 0; c < 3; c++) { col[c] = 0.5f * (p.col[c] + q.col[c]); if (col[c] > mxc) mxc = col[c]; }
        memset(bl_, 0, sizeof(*bl_));
        for (int c = 0; c < 3; c++) bl_->col[c] = col[c] / mxc * 0.85f + 0.15f;
        bl_->x = mx; bl_->y = my; bl_->alive = true; bl_->prevRr = -1;
        p.flare = 1; q.flare = 1;
        cd[ti] = 12;
        cdAll = 7;
      }
    }
    for (int k = 0; k < MAXB; k++)
    {
      Bloom &b = bl[k];
      if (!b.alive) continue;
      b.t += dt;
      // ring excitation of plankton: where the front is now, strength follows the bloom envelope
      float u = b.t / BLOOM_LIFE;
      float omu = 1 - u, rr_ = BLOOM_R0 + BLOOM_RMAX * (1 - omu * omu);
      float att = clampf(b.t / 0.18f, 0, 1);
      float env = att * att * (3 - 2 * att) * powf(clampf(omu, 0, 1), 1.7f);
      float lo = rr_ - 12, hi = rr_ + 12;
      lo *= lo; hi *= hi;
      for (int i = 0; i < NM; i++)
      {
        Mote &m = mo[i];
        float dx = m.x - b.x, dy = m.y - b.y, d2 = dx * dx + dy * dy;
        if (d2 > lo && d2 < hi && env > m.e)
        {
          m.e = env;
          for (int c = 0; c < 3; c++) m.ec[c] = (uint8_t)(clampf(b.col[c], 0, 1) * 255);
        }
      }
    }
  }

  void setLeds(JellyEffect &fx, float t);
};

// ======================================================================== lifecycle

static void buildLuts()
{
  for (int i = 0; i < 256; i++)
  {
    float s = sqrtf(i / 255.0f);
    SQ256[i] = (uint8_t)(s * 255 + 0.5f);
    QL256[i] = (uint8_t)((1 - s) * 255 + 0.5f);
  }
  for (int m = 1; m < 9; m++) TAL[m] = 0.55f * powf(1 - (m - 0.5f) / 8.0f, 0.9f); // fades out at the tip: no invisible tail to repaint
}

void JellyEffect::onStart()
{
  m = (Mem *)calloc(1, sizeof(Mem));
  if (!m)
  {
    Serial.println("Jelly: out of memory");
    return;
  }
  Serial.printf("Jelly: state block %u bytes\n", (unsigned)sizeof(Mem));
  Mem &M = *m;
  buildLuts();
  M.lastMs = millis();
  M.lastCol = -1;
  M.hn = 1;
  for (int k = 0; k < NT; k++) // one medusa per tube
  {
    Jelly &j = M.jel[k];
    M.makeJ(j, false, false);
    int tube = k;
    j.tt = j.home = (int8_t)tube;
    float xl = Mem::xLim(j.r), lo = Mem::yLo(j.r), hi = Mem::yHi(j.r);
    j.tx = tubeCx(tube) + rr(-xl, xl);
    j.ty = rr(lo, hi);
    j.x = j.tx + rr(-6, 6);
    j.y = j.ty + rr(-10, 10);
    j.dwell = rr(6, 36);
    j.arrived = true;
    M.histFill(j);
  }
  for (int i = 0; i < NM; i++)
  {
    Mote &q = M.mo[i];
    q.x = rr(0, CW); q.y = rr(0, TH);
    q.vx = (int8_t)(rr(-4, 4) * 16); q.vy = (int8_t)(rr(-4, 2) * 16);
    q.p = (uint8_t)(rr(0, 255));
    q.f = (uint8_t)(rnd() * 255);
    q.e = 0;
    q.ec[0] = q.ec[1] = q.ec[2] = 255;
    q.dx = -1000;
  }
  M.tSchool = rr(14, 24);
  M.full = true;

  TFT_eSprite *sp = frameSprite(tfts);
  void *buf = sp ? sp->getPointer() : nullptr;
  uint32_t words = buf ? (uint32_t)TW * TH * (sp->getColorDepth() == 16 ? 1 : 0.5f) : 0;
  M.scratchOwned = buf == nullptr;
  if (!buf)
  {
    words = 6144;
    buf = malloc(words * 2);
    if (!buf) { free(m); m = nullptr; return; }
  }
  M.core[0].scratch = (uint16_t *)buf;
  if (!M.scratchOwned && par::start())
  {
    M.core[0].scratchWords = words / 2;
    M.core[1].scratch = (uint16_t *)buf + words / 2;
    M.core[1].scratchWords = words / 2;
  }
  else
    M.core[0].scratchWords = words;
}

void JellyEffect::onStop()
{
  if (m)
  {
    if (m->scratchOwned) free(m->core[0].scratch);
    free(m);
    m = nullptr;
  }
  clearLeds();
}

void JellyEffect::onBrightnessChanged()
{
  if (m) m->full = true;
}

// ======================================================================== LEDs

void JellyEffect::Mem::setLeds(JellyEffect &fx, float t)
{
  for (int i = 0; i < NT; i++)
  {
    float x[3] = {0, 0, 0};
    for (int k = 0; k < MAXJ; k++)
    {
      const Jelly &j = jel[k];
      if (!j.alive || W[k][i] <= 0) continue;
      float w = W[k][i] * (0.75f + 0.25f * j.s) * j.depth * (1 + j.flare * 0.8f) * j.a;
      for (int c = 0; c < 3; c++) x[c] += j.col[c] * w;
    }
    for (int k = 0; k < MAXB; k++)
    {
      const Bloom &b = bl[k];
      if (!b.alive) continue;
      float u = 1 - fabsf(b.x - tubeCx(i)) / 190;
      if (u <= 0 || b.env <= 0) continue;
      float w = u * sqrtf(u) * b.env;
      for (int c = 0; c < 3; c++) x[c] += b.col[c] * w;
    }
    float amb = 0.7f + 0.3f * sinf(t * 0.4f + i);
    fx.setLed(i, 1 - expf(-1.7f * x[0]), 1 - expf(-1.7f * x[1]) + 0.03f * amb, 1 - expf(-1.7f * x[2]) + 0.06f * amb);
  }
}

// ======================================================================== step

namespace
{
inline int q565(const uint8_t *c) { return ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3); }
inline bool onTubes(int x0, int x1)
{
  for (int t = 0; t < NT; t++)
    if (x1 >= t * PITCH && x0 <= t * PITCH + TW - 1) return true;
  return false;
}

// Geometry of one medusa for this step: render parameters, polylines (tentacles, ribs, highlight) and body box.
void prepare(Jelly &j, float t)
{
  const float s = j.s, r = j.r;
  j.cx = j.x; j.cy = j.y;
  j.bw = r * (1 - 0.2f * s);
  j.bh = r * (0.70f + 0.17f * s);
  j.al = j.a * j.depth * (1 + j.flare * 0.8f);
  const float al = j.al, bw = j.bw, bh = j.bh, cx = j.cx, cy = j.cy;
  j.ibw = 1 / bw; j.ibh = 1 / bh; j.ibw2 = j.ibw * j.ibw; j.ibh2 = j.ibh * j.ibh;
  float mn = fminf_(bw, bh);
  float e = 1.8f / mn;
  j.lo2 = (1 - e) * (1 - e); j.hi2 = (1 + e) * (1 + e);
  float ei = 1.4f / mn;
  j.loI2 = (0.62f - ei) * (0.62f - ei); j.hiI2 = (0.62f + ei) * (0.62f + ei);
  float Rg = 1.1f * bw;
  j.invRg2 = 255.0f / (Rg * Rg);
  for (int c = 0; c < 3; c++)
  {
    j.Ck[c] = (int)(j.col[c] * ONE);
    j.Lk[c] = (int)((j.col[c] * 0.8f + 0.2f) * ONE);
  }
  j.aF0 = (int)(fminf_(1, 0.42f * al) * 256);
  j.aF1 = (int)(fminf_(1, 0.10f * al) * 256);
  j.aIn = (int)(fminf_(1, 0.30f * al * (0.8f + 0.5f * s)) * 256);
  j.aRim = (int)(fminf_(1, al * (0.78f + 0.4f * s)) * 256); // the rim glows up with every contraction

  // skirt anchors
  j.sk[0] = cy;
  for (int k = 0; k < 7; k++) j.sk[k + 1] = cy + sinf(t * 3 + k + j.sd) * 1.2f;

  // body box candidates: bell
  float bx0 = cx - bw - 3, bx1 = cx + bw + 3, by0 = cy - bh - 3, by1 = cy + 0.2f * r + 4;
  if (!onTubes((int)(bx0 - 40), (int)(bx1 + 40))) // bell and tentacles are all in the gaps / outside
  {
    j.bx1 = -1;
    return;
  }
  Pt *P = j.pts;
  const float sw = 0.6f + r / 54;
  // tentacles
  for (int k = 0; k < NTENT; k++)
  {
    float x0 = cx - bw * 0.85f + bw * 1.7f * k / 6;
    float len = r * (1.6f + 0.4f * sinf(j.sd + k * 2.1f)), seg = len / 8;
    P[k * TPTS] = {q4(x0), q4(cy + 2)};
    for (int mm = 1; mm <= NSEG; mm++)
    {
      const float cl = mm * seg * 0.8f;
      float nx = x0 + sinf(t * 1.8f - mm * 0.55f + k * 1.3f + j.sd) * mm * 1.1f * sw + clampf(j.toX[mm] * 0.85f, -cl, cl);
      float ny = cy + 2 + mm * seg * (1 - 0.12f * s) + clampf(j.toY[mm] * 0.35f, -0.4f * cl, cl);
      P[k * TPTS + mm] = {q4(nx), q4(ny)};
      if (nx - 3 < bx0) bx0 = nx - 3;
      if (nx + 3 > bx1) bx1 = nx + 3;
      if (ny + 3 > by1) by1 = ny + 3;
    }
  }
  // oral arms
  for (int k = 0; k < NARM; k++)
  {
    float x0 = cx + (k - 1) * bw * 0.3f;
    float len = r * (1.3f + 0.2f * k), seg = len / 8;
    P[OFF_ARM + k * APTS] = {q4(x0), q4(cy + 4)};
    for (int mm = 1; mm <= 8; mm++)
    {
      const float cl = mm * seg * 0.8f;
      float nx = x0 + sinf(t * 1.4f - mm * 0.7f + k * 2 + j.sd) * mm * 1.4f * sw + clampf(j.aoX[mm] * 0.7f, -cl, cl);
      float ny = cy + 4 + mm * seg + clampf(j.aoY[mm] * 0.3f, -0.4f * cl, cl);
      P[OFF_ARM + k * APTS + mm] = {q4(nx), q4(ny)};
      if (nx - 3.5f < bx0) bx0 = nx - 3.5f;
      if (nx + 3.5f > bx1) bx1 = nx + 3.5f;
      if (ny + 3.5f > by1) by1 = ny + 3.5f;
    }
  }
  // ribs: quadratic from the apex to the skirt, the first 12 % are hidden under the rim
  for (int k = 1; k <= NRIB; k++)
  {
    float x1 = cx + bw - 2 * bw * k / 7;
    float ax = cx, ay = cy - bh * 0.96f, qx = (cx + x1) / 2 + (x1 - cx) * 0.25f, qy = cy - bh * 0.5f;
    for (int i = 0; i < RPTS; i++)
    {
      float u = 0.12f + 0.88f * i / (RPTS - 1), v = 1 - u;
      P[OFF_RIB + (k - 1) * RPTS + i] = {q4(v * v * ax + 2 * u * v * qx + u * u * x1), q4(v * v * ay + 2 * u * v * qy + u * u * cy)};
    }
  }
  // highlight arc
  for (int i = 0; i < HPTS; i++)
  {
    float a = PI_F * (1.05f + 0.9f * i / (HPTS - 1));
    P[OFF_HL + i] = {q4(cx + cosf(a) * bw * 0.42f), q4(cy - bh * 0.22f + sinf(a) * bh * 0.28f)};
  }
  j.bx0 = (int16_t)floori(bx0); j.bx1 = (int16_t)(int)(bx1 + 1);
  j.by0 = (int16_t)floori(by0); j.by1 = (int16_t)(int)(by1 + 1);
}
} // namespace

void JellyEffect::step()
{
  if (!m) return;
  Mem &M = *m;
  uint32_t now = millis();
  float real = (now - M.lastMs) / 1000.0f;
  M.lastMs = now;
  if (real > 0.2f) real = 0.2f;
  float dt = M.frozen ? 0.0f : real * speedPct() / 100.0f;
  M.time += dt;
  if (M.time > 3000.0f) M.time -= 3000.0f;
  const float t = M.time;
  DE::phaseName(0, "sim+mark"); DE::phaseName(1, "pixels pushed"); DE::phaseName(6, "composite+shade");
  uint32_t pt0 = micros();

  M.simulate(dt, t);
  M.meetings(dt);
  M.tSchool -= dt;
  if (M.tSchool < 0)
  {
    M.school(-1, false);
    M.tSchool = rr(20, 34);
  }
  M.setLeds(*this, t);

  // ---- medusae: geometry, body boxes, snapped halos
  for (int i = 0; i < MAXJ; i++)
  {
    Jelly &j = M.jel[i];
    if (!j.alive) continue;
    if (j.bx1 >= j.bx0) M.markBox(j.bx0, j.by0, j.bx1, j.by1);
    prepare(j, t);
    if (j.bx1 >= j.bx0) M.markBox(j.bx0, j.by0, j.bx1, j.by1);
    int hq = (int)(fminf_(1, 0.16f * j.al) * 255);
    int hR = (int)(1.9f * j.r);
    if (!j.hOn || hR != j.hR || abs(hq - j.hq) >= 3 || fabsf(j.x - j.hx) > 10 || fabsf(j.y - j.hy) > 10)
    {
      if (j.hOn) M.markBox(j.hx - j.hR, j.hy - j.hR, j.hx + j.hR, j.hy + j.hR);
      j.hx = (int16_t)floori(j.x); j.hy = (int16_t)floori(j.y); j.hR = (int16_t)hR; j.hq = (uint8_t)hq;
      j.hOn = hq > 0;
      for (int c = 0; c < 3; c++) j.hk[c] = (int)(j.col[c] * ONE * hq);
      if (j.hOn) M.markBox(j.hx - hR, j.hy - hR, j.hx + hR, j.hy + hR);
    }
  }

  // ---- plankton
  for (int i = 0; i < NM; i++)
  {
    Mote &q = M.mo[i];
    int ix = (int)q.x, iy = (int)q.y;
    uint8_t col[3];
    int sz = 1;
    if (!onTubes(ix, ix + 1))
    {
      col[0] = col[1] = col[2] = 0;
    }
    else
    {
      float p = q.p * (6.2832f / 256.0f), f = 0.6f + q.f * (1.8f / 255.0f);
      float tw = 0.6f + 0.4f * sinf(t * f + p);
      float r = 0.05f * tw, g = 0.14f * tw, b = 0.22f * tw;
      for (int k = 0; k < MAXJ; k++)
      {
        const Jelly &j = M.jel[k];
        if (!j.alive) continue;
        float dx = q.x - j.x, dy = q.y - j.y, R = j.r * 2.4f;
        float d2 = dx * dx + dy * dy;
        if (d2 >= R * R) continue;
        float d = d2 * rsq(d2 + 1e-4f) / R;
        float u = 1 - d;
        float w = u * u * (0.6f + 0.4f * j.s) * j.a * 1.1f;
        r += j.col[0] * w; g += j.col[1] * w; b += j.col[2] * w;
      }
      r += q.ec[0] * (1 / 255.0f) * q.e; g += q.ec[1] * (1 / 255.0f) * q.e; b += q.ec[2] * (1 / 255.0f) * q.e;
      if (r + g + b > 0.9f) sz = 2;
      col[0] = (uint8_t)(clampf(r, 0, 1) * 255); col[1] = (uint8_t)(clampf(g, 0, 1) * 255); col[2] = (uint8_t)(clampf(b, 0, 1) * 255);
    }
    if (ix != q.dx || iy != q.dy || sz != q.sz || q565(col) != q565(q.col))
    {
      if (q.dx > -100) M.markBox(q.dx, q.dy, q.dx + q.sz - 1, q.dy + q.sz - 1);
      q.dx = (int16_t)ix; q.dy = (int16_t)iy; q.sz = (uint8_t)sz;
      memcpy(q.col, col, 3);
      M.markBox(ix, iy, ix + sz - 1, iy + sz - 1);
    }
  }

  // ---- blooms: soft attack, ring decelerating (ease-out), long smooth fade
  for (int k = 0; k < MAXB; k++)
  {
    Bloom &b = M.bl[k];
    if (!b.alive) continue;
    const float u = b.t / BLOOM_LIFE;
    const bool dead = u >= 1;
    const float omu = clampf(1 - u, 0, 1);
    const float e = 1 - omu * omu;
    const float rrN = BLOOM_R0 + BLOOM_RMAX * e, rr2N = 0.66f * rrN;
    const float att = clampf(b.t / 0.18f, 0, 1);
    const float env = att * att * (3 - 2 * att) * powf(omu, 1.7f);
    const float hw1 = 1.8f + 1.7f * e, hw2 = 3.4f + 2.2f * e;
    const float m1 = hw1 + 2.5f, m2 = hw2 + 2.5f;
    float lo = b.prevRr < 0 ? rrN : fminf_(b.prevRr, rrN), hi = b.prevRr < 0 ? rrN : fmaxf_(b.prevRr, rrN);
    M.markAnnulus(b.x, b.y, lo - m1, hi + m1);
    M.markAnnulus(b.x, b.y, lo * 0.66f - m2, hi * 0.66f + m2);
    const float ag = dead ? 0 : 0.5f * clampf(b.t / 0.3f, 0, 1) * omu * omu * omu * sqrtf(omu);
    const uint8_t gq = (uint8_t)(clampf(ag, 0, 1) * 255);
    if (b.prevRr < 0 || gq == 0 || abs((int)gq - (int)b.gq) >= 2)
    {
      if (gq != b.gq || b.prevRr < 0)
      {
        b.gq = gq;
        for (int c = 0; c < 3; c++) b.hk[c] = (int)(b.col[c] * ONE * gq);
        M.markBox((int)b.x - 80, (int)b.y - 80, (int)b.x + 80, (int)b.y + 80);
      }
    }
    b.prevRr = rrN;
    b.rr = rrN; b.rr2 = rr2N; b.hw1 = hw1; b.hw2 = hw2; b.env = env;
    b.a1 = (int)(clampf(0.85f * env, 0, 1) * 256);
    b.a2 = (int)(clampf(0.45f * env, 0, 1) * 256);
    for (int c = 0; c < 3; c++) b.Ck[c] = (int)(clampf(b.col[c], 0, 1) * ONE);
    if (dead) b.alive = false;
  }

  if (M.full)
  {
    for (int t2 = 0; t2 < NT; t2++)
      for (int r = 0; r < TROWS; r++) M.mask[t2][r] = (1u << TCOLS) - 1;
    M.full = false;
  }
  DE::phaseAdd(0, micros() - pt0);
  drawFrame();
#ifdef JELLY_STATS
  if (++M.frames % 100 == 0)
  {
    int alive = 0;
    for (int i = 0; i < MAXJ; i++) alive += M.jel[i].alive;
    Serial.printf("Jelly stats: %u px/frame, jellies %d\n", (unsigned)(M.pxCount / 100), alive);
    M.pxCount = 0;
  }
#endif
}

void JellyEffect::drawFrame()
{
  Mem &M = *m;
  M.fs.init(brightness(), nightRed());
  for (uint8_t t = 0; t < NT; t++)
  {
    bool any = false;
    for (int r = 0; r < TROWS; r++) any |= M.mask[t][r] != 0;
    if (!any) continue;
    flushTube(t);
    memset(M.mask[t], 0, sizeof(M.mask[t]));
  }
  execRuns();
}

struct JellyEffect::Job { JellyEffect *self; Core *k; };

void JellyEffect::coreJob(void *p)
{
  Job *j = (Job *)p;
  Mem &M = *j->self->m;
  Core &K = *j->k;
  if (!K.scratchWords) return;
  for (;;)
  {
    int i = __sync_fetch_and_add(&M.nextRun, 1);
    if (i >= M.nruns) break;
    const Mem::Run &r = M.runs[i];
    j->self->renderRun(K, r.t, r.x0, r.y0 * 8, r.w, r.h8 * 8);
  }
}

void JellyEffect::execRuns()
{
  Mem &M = *m;
  if (!M.nruns) return;
  M.nextRun = 0;
  Job j0 = {this, &M.core[0]}, j1 = {this, &M.core[1]};
  memset(M.core[0].ph, 0, sizeof(M.core[0].ph));
  memset(M.core[1].ph, 0, sizeof(M.core[1].ph));
  if (M.core[1].scratchWords)
    par::run2(coreJob, &j1, coreJob, &j0);
  else
    coreJob(&j0);
  for (int i = 0; i < 8; i++)
    DE::phaseAdd(i, M.core[0].ph[i] + M.core[1].ph[i]);
  M.nruns = 0;
}

// Turn the tile mask of one tube into runs (horizontal spans merged vertically).
void JellyEffect::flushTube(uint8_t t)
{
  Mem &M = *m;
  struct Sp { uint8_t a, b, y0; bool used; };
  Sp prev[10], cur[10];
  int np = 0;
  for (int ty = 0; ty <= TROWS; ty++)
  {
    int nc = 0;
    uint32_t bits = ty < TROWS ? M.mask[t][ty] : 0;
    while (bits && nc < 9)
    {
      int a = __builtin_ctz(bits);
      int len = __builtin_ctz(~(bits >> a));
      int b = a + len - 1;
      bits &= ~(((1u << len) - 1) << a);
      uint8_t y0 = ty;
      for (int i = 0; i < np; i++)
        if (!prev[i].used && prev[i].a == a && prev[i].b == b && ty - prev[i].y0 < 12)
        {
          y0 = prev[i].y0;
          prev[i].used = true;
          break;
        }
      cur[nc++] = {(uint8_t)a, (uint8_t)b, y0, false};
    }
    for (int i = 0; i < np; i++)
      if (!prev[i].used)
      {
        int px0 = prev[i].a * 8, px1 = (prev[i].b + 1) * 8;
        if (px1 > TW) px1 = TW;
        if (M.nruns >= 96) execRuns();
        M.runs[M.nruns++] = {t, (uint8_t)px0, prev[i].y0, (uint8_t)(px1 - px0), (uint8_t)(ty - prev[i].y0)};
      }
    memcpy(prev, cur, nc * sizeof(Sp));
    np = nc;
  }
}

// ======================================================================== rendering

namespace
{
// Region of one run in canvas coordinates: x in [cx0, cx0 + w), y in [y0, y0 + h); planes are (r, g, b) uint16 x 3 per pixel.
struct Region { uint16_t *A; int cx0, y0, w, h; };

// Anti-aliased round-capped line, additive.
void drawSeg(const Region &R, float ax, float ay, float bx, float by, float hw, float a256, const int *K)
{
  const float lim = hw + 0.5f;
  int xa = imax(R.cx0, floori(fminf_(ax, bx) - lim)), xb = imin(R.cx0 + R.w - 1, floori(fmaxf_(ax, bx) + lim));
  int ya = imax(R.y0, floori(fminf_(ay, by) - lim)), yb = imin(R.y0 + R.h - 1, floori(fmaxf_(ay, by) + lim));
  if (xb < xa || yb < ya) return;
  const float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
  const float il2 = l2 > 1e-4f ? 1.0f / l2 : 0;
  const float lim2 = lim * lim;
  for (int py = ya; py <= yb; py++)
  {
    const float qy = py + 0.5f - ay;
    uint16_t *row = R.A + ((py - R.y0) * R.w - R.cx0) * 3;
    for (int px = xa; px <= xb; px++)
    {
      const float qx = px + 0.5f - ax;
      float tt = (qx * vx + qy * vy) * il2;
      tt = tt < 0 ? 0 : (tt > 1 ? 1 : tt);
      const float ex = qx - vx * tt, ey = qy - vy * tt;
      const float d2 = ex * ex + ey * ey;
      if (d2 >= lim2) continue;
      float cov = lim - d2 * rsq(d2 + 1e-6f);
      if (cov > 1) cov = 1;
      const int a = (int)(cov * a256);
      uint16_t *p = row + px * 3;
      p[0] += (K[0] * a) >> 8; p[1] += (K[1] * a) >> 8; p[2] += (K[2] * a) >> 8;
    }
  }
}

// Linear radial glow around an integer centre: colour * (1 - d/rad), hk = colour * alpha(0..255) * ONE.
void drawGlow(const Region &R, int hx, int hy, int rad, const int *hk)
{
  const int xa = imax(R.cx0, hx - rad), xb = imin(R.cx0 + R.w - 1, hx + rad);
  const int ya = imax(R.y0, hy - rad), yb = imin(R.y0 + R.h - 1, hy + rad);
  if (xb < xa || yb < ya) return;
  const int rad2 = rad * rad;
  const int iR = (int)(255.0f * 65536.0f / (float)rad2);
  for (int py = ya; py <= yb; py++)
  {
    const int dy = py - hy, dy2 = dy * dy;
    if (dy2 >= rad2) continue;
    const int hw = (int)sqrtf((float)(rad2 - dy2));
    const int x0 = imax(xa, hx - hw), x1 = imin(xb, hx + hw);
    uint16_t *row = R.A + ((py - R.y0) * R.w - R.cx0) * 3;
    for (int px = x0; px <= x1; px++)
    {
      const int dx = px - hx;
      const int q = QL256[(unsigned)((dx * dx + dy2) * (int64_t)iR >> 16) & 255];
      uint16_t *p = row + px * 3;
      p[0] += (hk[0] * q) >> 16; p[1] += (hk[1] * q) >> 16; p[2] += (hk[2] * q) >> 16;
    }
  }
}

// Dome, rim, inner ring and the short scalloped skirt of one medusa.
void drawBell(const Region &R, const Jelly &j)
{
  const float cx = j.cx, cy = j.cy, bw = j.bw, bh = j.bh;
  const int ya = imax(R.y0, floori(cy - bh - 2.5f)), yb = imin(R.y0 + R.h - 1, floori(cy + 0.2f * j.r + 4));
  const int xa = imax(R.cx0, floori(cx - bw - 2.5f)), xb = imin(R.cx0 + R.w - 1, floori(cx + bw + 2.5f));
  if (xb < xa || yb < ya) return;
  const int *Ck = j.Ck, *Lk = j.Lk;
  const float hi2 = j.hi2, lo2 = j.lo2;
  const float gcy = cy - 0.2f * bh;
  const float seg = 2 * bw / 7, iseg = 1.0f / seg;
  const float yc = cy + 0.2f * j.r * (1 - 0.5f * j.s);
  for (int py = ya; py <= yb; py++)
  {
    const float dy = py + 0.5f - cy;
    uint16_t *row = R.A + ((py - R.y0) * R.w - R.cx0) * 3;
    if (dy <= 0)
    {
      const float v = dy * j.ibh, v2 = v * v;
      if (v2 >= hi2) continue;
      float ur = sqrtf(hi2 - v2) * bw; // half width at this row
      const int x0 = imax(xa, floori(cx - ur)), x1 = imin(xb, floori(cx + ur));
      const float fy = py + 0.5f - gcy, fy2 = fy * fy;
      for (int px = x0; px <= x1; px++)
      {
        const float dx = px + 0.5f - cx, u = dx * j.ibw;
        const float r2 = u * u + v2;
        if (r2 >= hi2) continue;
        float covF = 1, covRim = 0, covIn = 0;
        bool band = r2 > lo2, bandI = r2 > j.loI2 && r2 < j.hiI2;
        if (band || bandI)
        {
          const float rho = r2 * rsq(r2);
          const float g2 = u * u * j.ibw2 + v2 * j.ibh2;
          const float inv = rho * rsq(g2 + 1e-9f);
          if (band)
          {
            const float d = (rho - 1) * inv;
            covF = clampf(0.5f - d, 0, 1);
            covRim = clampf(1.5f - fabsf(d), 0, 1);
          }
          if (bandI)
            covIn = clampf(1.0f - fabsf((rho - 0.62f) * inv), 0, 1);
        }
        int aSum = 0;
        if (covF > 0)
        {
          int idx = (int)((dx * dx + fy2) * j.invRg2);
          if (idx > 255) idx = 255;
          const int f = SQ256[idx];
          aSum = (int)(((j.aF0 << 8) - (j.aF0 - j.aF1) * f) * covF) >> 8;
        }
        aSum += (int)(j.aIn * covIn);
        const int aR = (int)(j.aRim * covRim);
        uint16_t *p = row + px * 3;
        p[0] += (Ck[0] * aSum + Lk[0] * aR) >> 8;
        p[1] += (Ck[1] * aSum + Lk[1] * aR) >> 8;
        p[2] += (Ck[2] * aSum + Lk[2] * aR) >> 8;
      }
    }
    else
    {
      if (dy > 0.2f * j.r + 4) continue;
      const float fy = py + 0.5f - gcy, fy2 = fy * fy;
      for (int px = xa; px <= xb; px++)
      {
        const float dx = px + 0.5f - cx;
        float sx = cx + bw - (px + 0.5f); // distance from the right end, along the skirt
        if (sx < 0 || sx > 2 * bw) continue;
        int k = (int)(sx * iseg);
        if (k > 6) k = 6;
        const float u = sx * iseg - k, v = 1 - u;
        const float y0s = j.sk[k], y1s = j.sk[k + 1];
        const float yb_ = v * v * y0s + 2 * u * v * yc + u * u * y1s;
        float cov = yb_ - py;
        if (cov <= 0) continue;
        if (cov > 1) cov = 1;
        int idx = (int)((dx * dx + fy2) * j.invRg2);
        if (idx > 255) idx = 255;
        const int f = SQ256[idx];
        const int aSum = (int)(((j.aF0 << 8) - (j.aF0 - j.aF1) * f) * cov) >> 8;
        uint16_t *p = row + px * 3;
        p[0] += (Ck[0] * aSum) >> 8; p[1] += (Ck[1] * aSum) >> 8; p[2] += (Ck[2] * aSum) >> 8;
      }
    }
  }
}

void drawBody(const Region &R, const Jelly &j)
{
  drawBell(R, j);
  const Pt *P = j.pts;
  const float al = j.al;
  // ribs
  {
    const float a = fminf_(1, 0.22f * al) * 256;
    for (int k = 0; k < NRIB; k++)
      for (int i = 1; i < RPTS; i++)
      {
        const Pt &p0 = P[OFF_RIB + k * RPTS + i - 1], &p1 = P[OFF_RIB + k * RPTS + i];
        drawSeg(R, p0.x * 0.25f, p0.y * 0.25f, p1.x * 0.25f, p1.y * 0.25f, 0.5f, a, j.Ck);
      }
  }
  // highlight arc
  {
    const float a = fminf_(1, 0.7f * al) * 256;
    for (int i = 1; i < HPTS; i++)
    {
      const Pt &p0 = P[OFF_HL + i - 1], &p1 = P[OFF_HL + i];
      drawSeg(R, p0.x * 0.25f, p0.y * 0.25f, p1.x * 0.25f, p1.y * 0.25f, 1.1f, a, j.Lk);
    }
  }
  // tentacles
  for (int k = 0; k < NTENT; k++)
    for (int mm = 1; mm <= NSEG; mm++)
    {
      const Pt &p0 = P[k * TPTS + mm - 1], &p1 = P[k * TPTS + mm];
      drawSeg(R, p0.x * 0.25f, p0.y * 0.25f, p1.x * 0.25f, p1.y * 0.25f, (mm < 4 ? 0.65f : 0.5f) * (0.9f + 0.002f * j.r * 2), fminf_(1, TAL[mm] * al) * 256, j.Ck);
    }
  // oral arms (light colour)
  for (int k = 0; k < NARM; k++)
    for (int mm = 1; mm <= 8; mm++)
    {
      const Pt &p0 = P[OFF_ARM + k * APTS + mm - 1], &p1 = P[OFF_ARM + k * APTS + mm];
      drawSeg(R, p0.x * 0.25f, p0.y * 0.25f, p1.x * 0.25f, p1.y * 0.25f, 1.2f * (1 - mm / 12.0f), fminf_(1, 0.5f * al * (1 - mm / 9.0f)) * 256, j.Lk);
    }
}

void drawRings(const Region &R, const Bloom &b)
{
  // ring 1: radius rr, half width hw1; ring 2 (an echo): radius rr2, half width hw2; soft (smoothstep) edges
  const float r1 = b.rr, r2 = b.rr2;
  const float o1 = r1 + b.hw1, i1 = fmaxf_(0, r1 - b.hw1), o2 = r2 + b.hw2, i2 = fmaxf_(0, r2 - b.hw2);
  const float o1s = o1 * o1, i1s = i1 * i1, o2s = o2 * o2, i2s = i2 * i2;
  const float ih1 = 1.0f / b.hw1, ih2 = 1.0f / b.hw2;
  const int ya = R.y0, yb = R.y0 + R.h - 1;
  const int *K = b.Ck;
  for (int py = ya; py <= yb; py++)
  {
    const float dy = py + 0.5f - b.y, dy2 = dy * dy;
    uint16_t *row = R.A + ((py - R.y0) * R.w - R.cx0) * 3;
    for (int px = R.cx0; px < R.cx0 + R.w; px++)
    {
      const float dx = px + 0.5f - b.x, d2 = dx * dx + dy2;
      float a = 0;
      if (d2 > i1s && d2 < o1s)
      {
        const float c = 1 - fabsf(d2 * rsq(d2 + 1e-6f) - r1) * ih1;
        if (c > 0) a += c * c * (3 - 2 * c) * b.a1;
      }
      if (d2 > i2s && d2 < o2s)
      {
        const float c = 1 - fabsf(d2 * rsq(d2 + 1e-6f) - r2) * ih2;
        if (c > 0) a += c * c * (3 - 2 * c) * b.a2;
      }
      const int ai = (int)a;
      if (!ai) continue;
      uint16_t *p = row + px * 3;
      p[0] += (K[0] * ai) >> 8; p[1] += (K[1] * ai) >> 8; p[2] += (K[2] * ai) >> 8;
    }
  }
}
} // namespace

void JellyEffect::renderRun(Core &K, uint8_t t, int x0, int y0, int w, int h)
{
  Mem &M = *m;
  const int cx0 = t * PITCH + x0;
  int maxRows = K.scratchWords / (w * 3);
  if (maxRows < 1) return;
  if (h > maxRows)
  {
    renderRun(K, t, x0, y0, w, maxRows);
    renderRun(K, t, x0, y0 + maxRows, w, h - maxRows);
    return;
  }
  uint32_t q0 = micros();
  Region R = {K.scratch, cx0, y0, w, h};
  const int cx1 = cx0 + w - 1, y1 = y0 + h - 1;
  // background: deep blue gradient (#000208 -> #00040f)
  for (int j = 0; j < h; j++)
  {
    const float f = (y0 + j) / (float)(TH - 1);
    const uint16_t g = (uint16_t)((2 + 2 * f) * (ONE / 255.0f)), b = (uint16_t)((8 + 7 * f) * (ONE / 255.0f));
    uint16_t *row = R.A + j * w * 3;
    for (int i = 0; i < w; i++) { row[i * 3] = 0; row[i * 3 + 1] = g; row[i * 3 + 2] = b; }
  }
  // halos
  for (int i = 0; i < MAXJ; i++)
  {
    const Jelly &j = M.jel[i];
    if (!j.alive || !j.hOn) continue;
    if (j.hx + j.hR < cx0 || j.hx - j.hR > cx1 || j.hy + j.hR < y0 || j.hy - j.hR > y1) continue;
    drawGlow(R, j.hx, j.hy, j.hR, j.hk);
  }
  for (int k = 0; k < MAXB; k++)
  {
    const Bloom &b = M.bl[k];
    if (!b.alive || !b.gq) continue;
    int bx = (int)b.x, by = (int)b.y;
    if (bx + 80 < cx0 || bx - 80 > cx1 || by + 80 < y0 || by - 80 > y1) continue;
    drawGlow(R, bx, by, 80, b.hk);
  }
  // plankton
  for (int i = 0; i < NM; i++)
  {
    const Mote &q = M.mo[i];
    if (q.dx < -100 || q.dx > cx1 || q.dx + q.sz - 1 < cx0 || q.dy > y1 || q.dy + q.sz - 1 < y0) continue;
    const int r = q.col[0] * (ONE / 255.0f) * 1.0f, g = q.col[1] * (ONE / 255.0f) * 1.0f, b = q.col[2] * (ONE / 255.0f) * 1.0f;
    for (int yy = q.dy; yy < q.dy + q.sz; yy++)
    {
      if (yy < y0 || yy > y1) continue;
      for (int xx = q.dx; xx < q.dx + q.sz; xx++)
      {
        if (xx < cx0 || xx > cx1) continue;
        uint16_t *p = R.A + ((yy - y0) * w + (xx - cx0)) * 3;
        p[0] += r; p[1] += g; p[2] += b;
      }
    }
  }
  // medusae
  for (int i = 0; i < MAXJ; i++)
  {
    const Jelly &j = M.jel[i];
    if (!j.alive || j.bx1 < j.bx0) continue;
    if (j.bx1 < cx0 || j.bx0 > cx1 || j.by1 < y0 || j.by0 > y1) continue;
    drawBody(R, j);
  }
  // blooms
  for (int k = 0; k < MAXB; k++)
  {
    const Bloom &b = M.bl[k];
    if (!b.alive || b.env <= 0) continue;
    // does the run touch the rings? nearest / farthest distance of the run to the centre
    const float dxn = fmaxf_(0, fmaxf_(cx0 - b.x, b.x - (cx1 + 1))), dyn = fmaxf_(0, fmaxf_(y0 - b.y, b.y - (y1 + 1)));
    const float dxf = fmaxf_(fabsf(b.x - cx0), fabsf(b.x - (cx1 + 1))), dyf = fmaxf_(fabsf(b.y - y0), fabsf(b.y - (y1 + 1)));
    const float lo = b.rr2 - b.hw2 - 0.5f, hi = b.rr + b.hw1 + 0.5f;
    if (dxn * dxn + dyn * dyn > hi * hi || dxf * dxf + dyf * dyf < (lo > 0 ? lo * lo : 0)) continue;
    drawRings(R, b);
  }
  uint32_t q1 = micros();
  K.ph[0] += q1 - q0;
  // ---- shade in place (bytes swapped like the sprite stores them); the 3-plane input is read ahead of the output
  {
    const FastShade &fs = M.fs;
    uint16_t *in = R.A, *out = R.A;
    for (int j = 0; j < h; j++)
      for (int i = 0; i < w; i++, in += 3)
      {
        int r = in[0], g = in[1], b = in[2];
        if (r > ONE - 1) r = ONE - 1;
        if (g > ONE - 1) g = ONE - 1;
        if (b > ONE - 1) b = ONE - 1;
        uint16_t c = fs.shadeI((r * 31) >> 3, (g * 63) >> 3, (b * 31) >> 3, x0 + i, y0 + j);
        *out++ = (c << 8) | (c >> 8);
      }
  }
  K.ph[6] += micros() - q1;
  K.ph[1] += w * h;
  // ---- push
  uint32_t pp = micros();
  {
    par::Lock lk;
    bool swap = tfts->getSwapBytes();
    tfts->setSwapBytes(false);
    selectScreen(t);
    tfts->pushImage(x0, y0, w, h, R.A);
    tfts->setSwapBytes(swap);
  }
  K.ph[DE::PH_PUSH] += micros() - pp;
#ifdef JELLY_STATS
  M.pxCount += w * h;
#endif
}

float JellyEffect::probe(int k) const
{
  if (!m) return -1e9f;
  if (k == 900) { m->frozen = true; return 0; }
  if (k == 901) { m->frozen = false; return 0; }
  if (k == 902) { m->full = true; return 0; }
  if (k == 100)
  {
    int n = 0;
    for (int i = 0; i < MAXB; i++) n += m->bl[i].alive;
    return (float)n;
  }
  if (k < 0 || k >= 4 * MAXJ) return -1e9f;
  const Jelly &j = m->jel[k % MAXJ];
  if (!j.alive) return -1e9f;
  switch (k / MAXJ)
  {
    case 0: return j.x;
    case 1: return j.y;
    case 2: return j.vx;
    default: return j.vy;
  }
}
