#pragma GCC optimize("O2", "reciprocal-math", "no-math-errno") // float-heavy; project default is -Os. Division by a constant becomes a multiply.
#include "RocketEffect.h"
#include "FrameSprite.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "FastShade.h"
#include "Parallel.h"

typedef DisplayEffect DE;

// The ESP32 has no FPU square root (libm sqrtf: ~100 cycles): reciprocal square root estimate + 2 Newton steps (~20 cycles,
// relative error 5e-6, plenty for pixel coverage and lighting). 0 for x <= 0.
static inline float fsqrt(float x)
{
  if (x <= 1e-12f) return 0;
  union { float f; uint32_t i; } u;
  u.f = x;
  u.i = 0x5f3759dfu - (u.i >> 1);
  float y = u.f;
  y = y * (1.5f - 0.5f * x * y * y);
  y = y * (1.5f - 0.5f * x * y * y);
  return x * y;
}
#define sqrtf(x) fsqrt(x)
// fminf / fmaxf / floorf / ceilf are libm calls on the ESP32 (no instructions for them): plain compares and casts instead
static inline float fminf_(float a, float b) { return a < b ? a : b; }
static inline float fmaxf_(float a, float b) { return a > b ? a : b; }
static inline float floorf_(float x) { float t = (float)(int)x; return t > x ? t - 1.0f : t; }
static inline float ceilf_(float x) { float t = (float)(int)x; return t < x ? t + 1.0f : t; }
#define fminf fminf_
#define fmaxf fmaxf_
#define floorf floorf_
#define ceilf ceilf_

namespace
{
constexpr int TW = DE::SCREEN_W;   // 135
constexpr int TH = DE::SCREEN_H;   // 240
constexpr int NT = 6;
constexpr int PITCH = DE::PITCH;   // 216
constexpr int CW = DE::CANVAS_W;   // 1215

constexpr float X_BACK = 2 * PITCH + 58, X_FWD_MIN = 2 * PITCH + 82, X_FWD_MAX = 2 * PITCH + 89;
constexpr float FLY_SPEED = 160;

constexpr int MAX_WP = 40, MAX_XK = 16, MAX_ROCKS = 18, MAX_PEND = 8, N_STARS = 157, MAX_PART = 270;
constexpr int TCOLS = 17, TROWS = 30; // 8x8 tiles per tube
constexpr float PI_F = 3.14159265f;

inline float rnd() { return (float)random(0, 1000000) / 1000000.0f; }
inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothf(float a, float b, float x)
{
  float t = clampf((x - a) / (b - a), 0, 1);
  return t * t * (3 - 2 * t);
}
inline float fadef(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
inline float cov(float sd) { return clampf(sd + 0.5f, 0.0f, 1.0f); } // signed distance (px, + inside) -> coverage

struct WP { float t, y, v; };
struct XK { float t, x; bool boost; };
struct Rock
{
  float x, y, r, vx, rot, vr, tone;
  int16_t bx0, by0, bx1, by1; // last drawn box (canvas); bx1 < bx0 = nothing drawn yet
  uint8_t n, nc, verts[10], ca[8], cd[8], cs[8];
};
struct Pend { Rock rock; float launch; };

// ---- guest: every now and then a satellite or a big bolide crosses the screens (taking turns).
// One piece of its drawing: a hard disc (kind 0, radius vx), a soft stamp with linear falloff (kind 1, radius vx) or a
// pixel-aligned rectangle (kind 2). All are additive; colour is premultiplied by alpha (0..255). Trail pieces and sparks
// keep their own simulation state in the same struct. The box is what the piece painted last frame (dirty tiles).
struct GPart
{
  float x, y, vx, vy, age, life;
  int16_t bx0, by0, bx1, by1, rx, ry;
  uint8_t kind, rw, rh, cr, cg, cb;
};
constexpr int G_FX = 10, G_TR = 56, G_SP = 150, G_ALL = G_FX + G_TR + G_SP;
// The guest's backlight reaches further than half the tube pitch (screen + gap): weight = 1 - smoothstep(0, R, distance from
// the tube's screen centre). With R = 1.25 pitch: object over a tube centre -> that tube 100 %, the neighbours ~10 %;
// object in the middle of a gap -> both neighbours ~65 %. (The exhaust and every other light keep their own kernels.)
constexpr float GUEST_LED_R = 1.25f * PITCH;
struct Guest
{
  bool on, hold, beaconOn; // hold / beaconOn: test hooks (frozen position, beacon always lit)
  bool lit; // satellite: beacon lit this frame
  float glint, cr, sr; // satellite: panel glint 0..1, cos / sin of the rotation
  uint8_t kind; // 0 = bolide, 1 = satellite
  float x, y, vx, rot, vr, seed, acc, burst, eacc;
  int ntr, nsp, nfx;
  int16_t sx0, sy0, sx1, sy1; // box of the satellite body (sx1 < sx0 = none)
  GPart fx[G_FX], tr[G_TR], sp[G_SP];
};
struct Star { float x; uint8_t y, ly, L, b, tw, lv; int16_t lx; };
struct Part { float x, y, vx; uint16_t age; int8_t vy; uint8_t hot0, maxq, ph, r8; };
struct PartD { uint8_t hot8, a8; };

const float STAR_SPEED[3] = {10, 32, 85};

// 3/4 stop colour gradients (0..255)
const float BODY_POS[4] = {0, 0.35f, 0.75f, 1};
const float BODY_COL[4][3] = {{255, 255, 255}, {227, 231, 238}, {155, 163, 176}, {93, 100, 112}};
const float FIN_POS[3] = {0, 0.5f, 1};
const float FIN_COL[3][3] = {{255, 90, 67}, {199, 32, 28}, {125, 16, 18}};
const float NZ_COL[3][3] = {{154, 161, 173}, {75, 80, 90}, {36, 39, 45}};
const float RED_COL[3][3] = {{255, 106, 80}, {212, 42, 34}, {122, 20, 17}};
const float GLASS_COL[3][3] = {{201, 246, 255}, {57, 196, 238}, {11, 76, 116}};

void grad(float g, int n, const float *pos, const float (*col)[3], float *o)
{
  g = clampf(g, 0, 1);
  int k = 0;
  while (k < n - 2 && g > pos[k + 1])
    k++;
  float t = (g - pos[k]) / (pos[k + 1] - pos[k]);
  for (int c = 0; c < 3; c++)
    o[c] = mixf(col[k][c], col[k + 1][c], t) * (1.0f / 255.0f);
}

inline void over(float *p, float r, float g, float b, float a)
{
  float ia = 1 - a;
  p[0] = p[0] * ia + r * a;
  p[1] = p[1] * ia + g * a;
  p[2] = p[2] * ia + b * a;
}
inline void addc(float *p, float r, float g, float b, float a)
{
  p[0] += r * a;
  p[1] += g * a;
  p[2] += b * a;
}

struct Flame { float L, h, c0[3], a0, c1[3]; };
} // namespace

// Everything one core needs to render a run (the rest of Mem is read only while the runs are rendered).
struct RocketEffect::Core
{
  float acc[2 * TW * 3];
  uint16_t starCand[N_STARS];
  uint8_t starV[N_STARS];
  uint16_t partCand[MAX_PART];
  uint8_t rockCand[MAX_ROCKS];
  uint8_t gCand[G_ALL];
  int ngc;
  uint16_t *scratch;
  uint32_t scratchWords;
  uint32_t ph[8]; // phase times of this core (us)
};

struct RocketEffect::Mem
{
  // ---- simulation
  float time, extraTimer, guestTimer;
  int8_t guestPick; // kind chosen for the next guest (-1 = not yet), kept while the planner looks for room
  uint8_t guestNext;
  Guest g;
  uint32_t gRnd;
  uint8_t lutLin[256], lutP08[65], lutP06[65];
  float ledE[6]; // smoothed exhaust light of every tube (0..1)
  float led[6][3]; // backlight colour of every tube (0..1), filled by computeLeds()
  uint32_t lastMs;
  uint8_t P[256];
  WP wps[MAX_WP];
  int nw;
  XK xks[MAX_XK];
  int nx;
  Pend pend[MAX_PEND];
  int np;
  Rock rocks[MAX_ROCKS];
  int nr;
  Star stars[N_STARS];
  Part parts[MAX_PART];
  PartD pd[MAX_PART];
  int npart;
  float rx, ry, rvy, rang, rboost, fl;
  int16_t sbx0, sby0, sbx1, sby1; // ship box drawn last
  // ---- rendering
  uint32_t mask[NT][TROWS];
  bool full;
  uint8_t gIn[256], gMid[256];
  uint8_t noseLut[110];
  Core core[2];
  bool scratchOwned;
  // runs of the frame, rendered by both cores (taken one by one with an atomic counter)
  struct Run { uint8_t t; uint8_t x0, y0, w, h8; }; // x0 in px / 1 (<=134), y0 in tiles, h8 = height in tiles
  Run runs[96];
  int nruns;
  volatile int nextRun;
  float sc, ss; // ship rotation
  Flame flames[3];
  // ---- statistics / test
#ifdef PR1_SIMULATOR
  uint32_t statFrames, statBytes, statPix, statShade, statRuns;
#endif

  // ---- noise
  float noise1(float x) const
  {
    int i = (int)floorf(x);
    float f = x - i;
    float a = P[i & 255] / 255.0f, b = P[(i + 1) & 255] / 255.0f;
    return a + (b - a) * fadef(f);
  }
  float noise2(float x, float y) const
  {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float xf = x - xi, yf = y - yi;
    float a = P[(P[xi & 255] + yi) & 255], b = P[(P[(xi + 1) & 255] + yi) & 255];
    float c = P[(P[xi & 255] + yi + 1) & 255], e = P[(P[(xi + 1) & 255] + yi + 1) & 255];
    float u = fadef(xf), v = fadef(yf);
    return ((a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + e * u) * v) / 255.0f;
  }

  // ---- horizontal plan
  static float easeSlide(float u) { return 0.5f - 0.5f * cosf(PI_F * u); }
  float xAt(float t) const
  {
    int k = 0;
    while (k < nx - 2 && xks[k + 1].t <= t)
      k++;
    const XK &a = xks[k];
    const XK &b = (k + 1 < nx) ? xks[k + 1] : a;
    float d = (b.t - a.t);
    if (d == 0) d = 1;
    float u = clampf((t - a.t) / d, 0, 1);
    return a.x + (b.x - a.x) * easeSlide(u);
  }
  float boostAt(float t) const
  {
    for (int k = 1; k < nx; k++)
    {
      if (!xks[k].boost) continue;
      float t0 = xks[k - 1].t - 0.25f, t1 = xks[k].t + 0.2f;
      if (t >= t0 && t <= t1)
        return sinf(PI_F * clampf((t - t0) / (t1 - t0), 0, 1));
    }
    return 0;
  }
  void planX(float tm)
  {
    while (xks[nx - 1].t < tm + 25 && nx < MAX_XK)
    {
      XK prev = xks[nx - 1];
      if (prev.boost) xks[nx++] = {prev.t + 8 + rnd() * 4, X_BACK, false};
      else xks[nx++] = {prev.t + 2.6f + rnd() * 0.8f, X_FWD_MIN + rnd() * (X_FWD_MAX - X_FWD_MIN), true};
    }
    while (nx > 3 && xks[1].t < tm - 1)
    {
      memmove(&xks[0], &xks[1], (nx - 1) * sizeof(XK));
      nx--;
    }
  }

  // ---- vertical plan
  float pathY(float t) const
  {
    int k = 0;
    while (k < nw - 2 && wps[k + 1].t <= t)
      k++;
    const WP &a = wps[k];
    const WP &b = (k + 1 < nw) ? wps[k + 1] : a;
    float d = b.t - a.t;
    if (d == 0) d = 1;
    if (t <= a.t) return a.y + a.v * (t - a.t);
    if (t >= b.t) return b.y + b.v * (t - b.t);
    float u = (t - a.t) / d, u2 = u * u, u3 = u2 * u;
    return (2 * u3 - 3 * u2 + 1) * a.y + (u3 - 2 * u2 + u) * d * a.v + (-2 * u3 + 3 * u2) * b.y + (u3 - u2) * d * b.v;
  }
  void pathAt(float t, float &y, float &vy) const
  {
    y = pathY(t);
    vy = (pathY(t + 0.02f) - pathY(t - 0.02f)) / 0.04f;
  }
  static float noseAngle(float vy, float boost) { return clampf(atan2f(vy, FLY_SPEED * (1 + 0.4f * boost)), -0.32f, 0.32f); }
  static float hullGap(float ax, float ay, float r, float x, float y, float ang)
  {
    float dx = ax - x, dy = ay - y, c = cosf(ang), s = sinf(ang);
    float lx = dx * c + dy * s, ly = -dx * s + dy * c;
    if (lx > 46 + r || lx < -42 - r) return 1e9f;
    return fabsf(ly) - (lx < -14 ? 24 : 10) - r;
  }
  bool clearPass(const Rock &a, float launch, float margin) const
  {
    float tIn = launch + (a.x - (X_FWD_MAX + 46 + a.r)) / -a.vx, tOut = launch + (a.x - (X_BACK - 42 - a.r)) / -a.vx;
    if (tOut > wps[nw - 1].t || tOut > xks[nx - 1].t) return false;
    for (float t = tIn; t <= tOut; t += 0.03f)
    {
      float py, pvy;
      pathAt(t, py, pvy);
      if (hullGap(a.x + a.vx * (t - launch), a.y, a.r, xAt(t), py, noseAngle(pvy, boostAt(t))) < margin) return false;
    }
    return true;
  }
  WP cruiseTo(const WP &prev, float dur) const
  {
    return {prev.t + dur, clampf(prev.y + prev.v * dur, 36, TH - 36), prev.v};
  }
  Rock makeRock(float lane)
  {
    Rock a;
    memset(&a, 0, sizeof(a));
    float r = 7 + rnd() * 15;
    a.n = 7 + (int)(rnd() * 4);
    for (int i = 0; i < a.n; i++) a.verts[i] = (uint8_t)(rnd() * 255.0f);
    a.nc = 4 + (int)(rnd() * 4);
    for (int i = 0; i < a.nc; i++)
    {
      a.ca[i] = (uint8_t)(rnd() * 255.0f);
      a.cd[i] = (uint8_t)(rnd() * 255.0f);
      a.cs[i] = (uint8_t)(rnd() * 255.0f);
    }
    a.r = r;
    a.y = lane >= 0 ? lane : r + 8 + rnd() * (TH - 2 * r - 16);
    a.x = CW + r + 10;
    a.vx = -(70 + rnd() * 70) * (1.2f - r / 40);
    a.rot = rnd() * 6.28f;
    a.vr = (rnd() - 0.5f) * 1.6f;
    a.tone = 0.85f + rnd() * 0.3f;
    a.bx0 = 0; a.bx1 = -1;
    return a;
  }
  static float vertR(const Rock &a, int i) { return 0.62f + a.verts[i] * (0.5f / 255.0f); }

  void planAhead(float tm)
  {
    planX(tm);
    int guard = 0;
    while (wps[nw - 1].t < tm + 25 && guard++ < 50 && nw + 4 < MAX_WP)
    {
      WP c1 = cruiseTo(wps[nw - 1], 2 + rnd() * 2);
      wps[nw++] = c1;
      float r = 9 + rnd() * 12;
      float dir = c1.y < 95 ? 1 : c1.y > TH - 95 ? -1 : (rnd() < 0.5f ? -1 : 1);
      float y = clampf(c1.y + dir * (r + 42 + rnd() * 18), 36, TH - 36);
      if (fabsf(y - c1.y) < r + 38) continue;
      float s0 = 8 + rnd() * 6, ahead = y + dir * s0 * 9;
      float slope = (rnd() < 0.25f || ahead < 40 || ahead > TH - 40) ? 0 : dir * s0;
      WP dodge = {c1.t + 1.9f + rnd() * 0.5f, y, slope};
      wps[nw++] = dodge;
      wps[nw++] = cruiseTo(dodge, 2.5f + rnd() * 3);
      Rock rock = makeRock(clampf(c1.y + (rnd() - 0.5f) * 6, r + 6, TH - r - 6));
      rock.r = r;
      rock.vx = -(120 + rnd() * 40);
      float launch = dodge.t + 0.1f - (rock.x - xAt(dodge.t + 0.1f)) / -rock.vx;
      if (launch >= tm && np < MAX_PEND && clearPass(rock, launch, 12))
      {
        pend[np].rock = rock;
        pend[np].launch = launch;
        np++;
      }
      else
        nw -= 2;
    }
    while (nw > 3 && wps[1].t < tm - 1)
    {
      memmove(&wps[0], &wps[1], (nw - 1) * sizeof(WP));
      nw--;
    }
  }

  void initSim()
  {
    time = 0;
    for (int i = 0; i < 256; i++) P[i] = i;
    for (int i = 255; i > 0; i--)
    {
      int j = random(0, i + 1);
      uint8_t t = P[i]; P[i] = P[j]; P[j] = t;
    }
    rx = X_FWD_MIN; ry = TH / 2; rvy = 0; rang = 0; rboost = 0; fl = 25;
    wps[0] = {0, (float)TH / 2, 7.0f * (rnd() < 0.5f ? -1 : 1)};
    nw = 1;
    xks[0] = {0, X_FWD_MIN, true};
    nx = 1;
    np = 0; nr = 0; npart = 0;
    extraTimer = 1.5f;
    guestTimer = 8.0f + rnd() * 10;
    guestPick = -1; guestNext = 0; gRnd = 12345;
    memset(&g, 0, sizeof(g));
    g.sx1 = -1;
    for (int i = 0; i < 6; i++) ledE[i] = 0;
    static const int cnt[3] = {90, 45, 22};
    static const float b0[3] = {0.22f, 0.40f, 0.65f}, b1[3] = {0.42f, 0.70f, 1.0f};
    int k = 0;
    for (int L = 0; L < 3; L++)
      for (int i = 0; i < cnt[L]; i++, k++)
      {
        Star &s = stars[k];
        s.x = rnd() * CW;
        s.y = (uint8_t)(rnd() * TH);
        s.L = L;
        s.b = (uint8_t)(mixf(b0[L], b1[L], rnd()) * 255.0f);
        s.tw = (uint8_t)(rnd() * 255.0f);
        s.lx = INT16_MIN; s.ly = 0; s.lv = 0;
      }
    sbx0 = 0; sbx1 = -1;
    full = false;
    memset(mask, 0, sizeof(mask));
  }

  void updateDerived(int i)
  {
    const Part &p = parts[i];
    float age = p.age / 8192.0f, mx = 3.2f + p.maxq * (1.2f / 255.0f), u = age / mx;
    float hot0 = p.hot0 / 255.0f;
    float hot = smoothf(0.45f + 0.35f * hot0, 0, age);
    float a = smoothf(0, 0.05f, age) * (1 - smoothf(0.4f, 1, u));
    float r = 2.2f + 6.5f * (u > 0 ? expf(0.6f * logf(u)) : 0.0f);
    parts[i].r8 = (uint8_t)clampf(r * 24 + 0.5f, 0, 255);
    pd[i].hot8 = (uint8_t)(hot * 255 + 0.5f);
    pd[i].a8 = (uint8_t)(a * 255 + 0.5f);
  }

  void stepSim(float dt)
  {
    const float tm = time;
    float warp = 1 + 0.7f * boostAt(tm);
    for (Star &s : stars)
    {
      s.x -= STAR_SPEED[s.L] * warp * dt;
      if (s.x < -8) { s.x += CW + 16; s.y = (uint8_t)(rnd() * TH); }
    }
    uint32_t pt = micros();
    planAhead(tm);
    DE::phaseAdd(2, micros() - pt);
    for (int i = np - 1; i >= 0; i--)
      if (pend[i].launch <= tm)
      {
        Rock q = pend[i].rock;
        q.x += q.vx * (tm - pend[i].launch);
        if (nr < MAX_ROCKS) rocks[nr++] = q;
        memmove(&pend[i], &pend[i + 1], (np - 1 - i) * sizeof(Pend));
        np--;
      }
    extraTimer -= dt;
    if (extraTimer <= 0)
    {
      extraTimer = 0.7f + rnd() * 1.1f;
      Rock a = makeRock(-1);
      if (nr < MAX_ROCKS && clearPass(a, tm, 22)) rocks[nr++] = a;
    }
    guestSim(dt, tm);
    int w = 0;
    for (int i = 0; i < nr; i++)
    {
      Rock &a = rocks[i];
      a.x += a.vx * dt;
      a.rot += a.vr * dt;
      if (a.x > -40.0f) rocks[w++] = a;
    }
    nr = w;
    float py, pvy;
    pathAt(tm, py, pvy);
    ry = py; rvy = pvy; rx = xAt(tm); rboost = boostAt(tm);
    rang += (noseAngle(rvy, rboost) - rang) * fminf(1.0f, dt * 10);
    const float ang = rang, B = rboost;
    float nxp = rx - 40 * cosf(ang), nyp = ry - 40 * sinf(ang);
    float emit = (70 + 90 * B) * dt;
    for (int i = 0; i < emit + (rnd() < fmodf(emit, 1.0f) ? 1 : 0); i++)
    {
      if (npart >= MAX_PART) break;
      Part &p = parts[npart];
      p.x = nxp - rnd() * 6;
      p.y = nyp + (rnd() - 0.5f) * (3 + 3 * B);
      p.vx = -(120 + 70 * B + rnd() * 30);
      p.vy = (int8_t)lroundf((rnd() - 0.5f) * 8 * 30);
      p.age = 0;
      p.maxq = (uint8_t)(rnd() * 255.0f);
      p.ph = (uint8_t)(rnd() * 255.0f);
      p.hot0 = (uint8_t)(B * 255 + 0.5f);
      npart++;
      updateDerived(npart - 1);
    }
    float decay = powf(0.85f, dt), tn = tm * 0.8f;
    int pw = 0;
    for (int i = 0; i < npart; i++)
    {
      Part p = parts[i];
      float age = p.age / 8192.0f + dt, mx = 3.2f + p.maxq * (1.2f / 255.0f);
      p.x += p.vx * dt;
      p.y += (p.vy / 30.0f) * dt + (noise2(p.ph * (100.0f / 256.0f), tn) - 0.5f) * 6 * dt;
      p.vx *= decay;
      p.age = (uint16_t)clampf(age * 8192.0f + 0.5f, 0, 65535);
      if (age < mx && p.x > -20)
      {
        parts[pw] = p;
        updateDerived(pw);
        pw++;
      }
    }
    npart = pw;
    fl = (25 + 5 * noise1(tm * 7)) * (1 + 0.9f * B);
  }

  // ---- backlight: light on the tubes from what is on their screens
  // exhaust: every particle lights the tubes near it by (a * (0.1 + hot)) with a horizontal kernel (1 at the screen
  // centre, 0 at 130 px), the flame itself at the nozzle too; the sum goes through 1 - exp(-s / 16) and flickers with
  // the flame (warm orange). Guest: see guestLeds().
  static float tubeKernel(float dx, float reach)
  {
    float u = 1.0f - fabsf(dx) / reach;
    return u <= 0 ? 0.0f : u * u;
  }
  void computeLeds(float dt)
  {
    float sum[6] = {0, 0, 0, 0, 0, 0};
    for (int i = 0; i < npart; i++)
    {
      const Part &p = parts[i];
      float wgt = pd[i].a8 * (1.0f / 255.0f) * (0.04f + pd[i].hot8 * (1.0f / 255.0f)) * (p.r8 * (1.0f / 120.0f) > 1.0f ? 1.0f : p.r8 * (1.0f / 120.0f));
      if (wgt < 0.002f) continue;
      int t0 = (int)(p.x / PITCH);
      for (int t = t0 - 1; t <= t0 + 1; t++)
        if (t >= 0 && t < NT) sum[t] += wgt * tubeKernel(p.x - (t * PITCH + TW * 0.5f), 130.0f);
    }
    {
      float nx = rx - 40 * sc_(rang);
      float fw = 2.2f * (fl * (1.0f / 25.0f)) * (1.0f + 0.8f * rboost);
      int t0 = (int)(nx / PITCH);
      for (int t = t0 - 1; t <= t0 + 1; t++)
        if (t >= 0 && t < NT) sum[t] += fw * tubeKernel(nx - (t * PITCH + TW * 0.5f), 130.0f);
    }
    float k = 1.0f - expf(-dt / 0.06f);
    for (int t = 0; t < NT; t++)
    {
      float e = 1.0f - expf(-sum[t] * (1.0f / 16.0f));
      ledE[t] += (e - ledE[t]) * k;
      float flick = 0.80f + 0.40f * noise1(time * 17.0f + t * 9.0f);
      float I = ledE[t] * 0.8f * flick;
      led[t][0] = 1.0f * I;
      led[t][1] = (0.30f + 0.22f * rboost) * I;
      led[t][2] = 0.05f * I;
    }
    guestLeds();
  }
  static float sc_(float a) { return cosf(a); }

  // ======================================================================== guest (satellite / bolide)
  float grnd() { gRnd = gRnd * 1664525u + 1013904223u; return (gRnd >> 8) * (1.0f / 16777216.0f); }
  static float lutAt(const uint8_t *t, float w)
  {
    float f = clampf(w, 0, 1) * 64.0f;
    int i = (int)f;
    if (i > 63) i = 63;
    return (t[i] + (t[i + 1] - t[i]) * (f - i)) * (1.0f / 255.0f);
  }
  // bolide palette by age: white -> yellow -> orange -> red -> dark (mock FIRE), 0..1 per channel
  static void fire(float u, float *o)
  {
    static const float P[5] = {0, 0.16f, 0.48f, 0.78f, 1};
    static const float C[5][3] = {{255, 250, 215}, {255, 226, 120}, {255, 135, 28}, {205, 42, 8}, {90, 10, 2}};
    grad(u, 5, P, C, o);
  }
  static int roundi(float v) { return (int)floorf(v + 0.5f); }
  void gSet(GPart &p, uint8_t kind, float x, float y, float r, const float *c, float a)
  { // disc / stamp
    p.kind = kind; p.x = x; p.y = y; p.vx = r;
    p.cr = (uint8_t)clampf(c[0] * a * 255 + 0.5f, 0, 255); p.cg = (uint8_t)clampf(c[1] * a * 255 + 0.5f, 0, 255); p.cb = (uint8_t)clampf(c[2] * a * 255 + 0.5f, 0, 255);
    float e = r + 1.5f;
    p.bx0 = (int16_t)floorf(x - e); p.bx1 = (int16_t)ceilf(x + e); p.by0 = (int16_t)floorf(y - e); p.by1 = (int16_t)ceilf(y + e);
  }
  void gRect(GPart &p, float x, float y, int w, int h, const float *c, float a)
  {
    p.kind = 2; p.rx = (int16_t)roundi(x); p.ry = (int16_t)roundi(y); p.rw = (uint8_t)w; p.rh = (uint8_t)h;
    p.cr = (uint8_t)clampf(c[0] * a * 255 + 0.5f, 0, 255); p.cg = (uint8_t)clampf(c[1] * a * 255 + 0.5f, 0, 255); p.cb = (uint8_t)clampf(c[2] * a * 255 + 0.5f, 0, 255);
    p.bx0 = p.rx; p.bx1 = p.rx + w - 1; p.by0 = p.ry; p.by1 = p.ry + h - 1;
  }
  GPart *gNew(GPart *arr, int &n, int cap) { if (n >= cap) return nullptr; GPart &p = arr[n++]; memset(&p, 0, sizeof(p)); p.bx1 = -1; return &p; }
  void gCross(float x, float y, int lx, int ly, const float *c, float a)
  {
    if (a < 0.01f) return;
    GPart *p = gNew(g.fx, g.nfx, G_FX);
    if (p) gRect(*p, x - lx, y, 2 * lx + 1, 1, c, a);
    p = gNew(g.fx, g.nfx, G_FX);
    if (p) gRect(*p, x, y - ly, 1, 2 * ly + 1, c, a);
  }

  void guestInit(int kind, float x, float y, float vx)
  {
    memset(&g, 0, sizeof(g));
    g.on = true; g.kind = (uint8_t)kind; g.x = x; g.y = y; g.vx = vx; g.sx1 = -1;
    g.seed = rnd() * 100;
    g.burst = 0.5f;
    if (kind == 1)
    {
      g.rot = rnd() * 3.14f;
      g.vr = (0.28f + 0.14f * rnd()) * (rnd() < 0.5f ? -1 : 1);
    }
  }
  // The planner: start only if the planned rocket path (and every dodge) stays clear of the head and of the whole tail.
  bool guestTry(float tm)
  {
    const bool sat = guestPick == 1;
    const float rr = sat ? 26.0f : 16.0f, margin = sat ? 10.0f : 18.0f; // bolide: 2x the base size (radius 8, margin 14 + 4)
    static const float CHK_B[3] = {0, 80, 180}, CHK_S[2] = {0, 20};
    const int nch = sat ? 2 : 3;
    float y = 24 + rnd() * (TH - 48);
    float x = sat ? CW + 40.0f : CW + 14.0f, vx = sat ? -92.0f * (0.9f + 0.2f * rnd()) : -265.0f;
    for (int i = 0; i < nch; i++)
    {
      float k = sat ? CHK_S[i] : CHK_B[i];
      Rock a;
      memset(&a, 0, sizeof(a));
      a.x = x + k; a.y = y; a.r = fmaxf(rr, k > 0 ? 5.0f : rr); a.vx = vx;
      if (!clearPass(a, tm, margin)) return false;
    }
    guestInit(guestPick, x, y, vx);
    return true;
  }
  void guestSim(float dt, float tm)
  {
    if (!g.on)
    {
      guestTimer -= dt;
      if (guestTimer > 0) return;
      if (guestPick < 0) guestPick = (rnd() < 0.8f) ? guestNext : 1 - guestNext; // mostly taking turns
      if (guestTry(tm))
      {
        guestNext = 1 - guestPick;
        guestPick = -1;
        guestTimer = 22 + rnd() * 18;
      }
      else
        guestTimer = 0.4f; // the plan does not leave room for it right now: try again shortly
      if (!g.on) return;
    }
    if (!g.hold)
    {
      g.x += g.vx * dt;
      if (g.kind == 1) g.rot += g.vr * dt;
      if (g.x < (g.kind == 1 ? -80.0f : -260.0f))
      {
        g.on = false; g.ntr = g.nsp = g.nfx = 0; g.sx1 = -1;
        return;
      }
      if (g.kind == 0) bolideSim(dt);
    }
    if (g.kind == 1) satBuild(tm); else bolideBuild(tm);
  }
  // ---- bolide (2x): trail of hard discs, sparks, hot head
  void bolideSim(float dt)
  {
    const float S = 2;
    g.acc += -g.vx * dt;
    while (g.acc >= 2.2f)
    {
      g.acc -= 2.2f;
      GPart *p = gNew(g.tr, g.ntr, G_TR);
      if (!p) break;
      p->x = g.x + g.acc; p->y = g.y + (rnd() * 1.2f - 0.6f) * S; p->life = (0.26f + 0.08f * rnd()) * (1 + 0.35f * (S - 1));
    }
    g.eacc += 75 * S * dt;
    while (g.eacc >= 1)
    {
      g.eacc -= 1;
      GPart *p = gNew(g.sp, g.nsp, G_SP);
      if (!p) break;
      p->x = g.x + (2 + 28 * rnd()) * S; p->y = g.y + (rnd() * 4 - 2) * S; p->vx = (-10 + 50 * rnd()) * S; p->vy = (-38 + 76 * rnd()) * S;
      p->life = 0.35f + 0.75f * rnd();
    }
    g.burst -= dt;
    if (g.burst <= 0)
    {
      g.burst = 0.6f + 0.7f * rnd();
      for (int k = 0; k < 6 * (int)S; k++)
      {
        GPart *p = gNew(g.sp, g.nsp, G_SP);
        if (!p) break;
        p->x = g.x + 4 * S; p->y = g.y; p->vx = (-20 + 130 * rnd()) * S; p->vy = (-95 + 190 * rnd()) * S; p->life = 0.5f + 0.7f * rnd();
      }
    }
    int w = 0;
    for (int i = 0; i < g.ntr; i++)
    {
      g.tr[i].age += dt;
      if (g.tr[i].age < g.tr[i].life) g.tr[w++] = g.tr[i];
    }
    g.ntr = w;
    const float d = expf(-1.514f * dt); // 0.22^dt
    w = 0;
    for (int i = 0; i < g.nsp; i++)
    {
      GPart &p = g.sp[i];
      p.age += dt; p.x += p.vx * dt; p.y += p.vy * dt; p.vx *= d; p.vy *= d;
      if (p.age < p.life) g.sp[w++] = p;
    }
    g.nsp = w;
  }
  void bolideBuild(float tm)
  {
    const float S = 2, fl = 0.82f + 0.34f * noise1(tm * 21 + g.seed);
    float c[3];
    const float aFl = fminf(1.0f, fl + 0.1f);
    for (int i = 0; i < g.ntr; i++)
    { // short sharp trail: hard discs, narrowing, colour by age
      GPart &p = g.tr[i];
      float u = p.age / p.life, w = 1 - u;
      float a = clampf(lutAt(lutP08, w) * (0.8f + 0.4f * noise1(p.x * 0.08f + tm * 16)) * aFl, 0, 1);
      fire(u, c);
      gSet(p, 0, p.x, p.y, (0.7f + 2.9f * lutAt(lutP06, w)) * S, c, a);
    }
    for (int i = 0; i < g.nsp; i++)
    {
      GPart &p = g.sp[i];
      float u = p.age / p.life, a = (1 - u) * (0.6f + 0.4f * grnd());
      fire(u * 0.9f + 0.1f, c);
      gRect(p, p.x - p.vx * 0.025f, p.y - p.vy * 0.025f, (int)(2 * S), (int)S, c, a);
    }
    g.nfx = 0;
    static const float HALO[3] = {1.0f, 140.0f / 255, 40.0f / 255}, RIM[3] = {1.0f, 205.0f / 255, 95.0f / 255}, CORE[3] = {1.0f, 253.0f / 255, 235.0f / 255};
    GPart *p = gNew(g.fx, g.nfx, G_FX);
    if (p) gSet(*p, 1, g.x, g.y, 9 * S, HALO, 0.20f * fl);
    p = gNew(g.fx, g.nfx, G_FX);
    if (p) gSet(*p, 0, g.x, g.y, 3.8f * S * (0.92f + 0.12f * fl), RIM, 0.85f);
    p = gNew(g.fx, g.nfx, G_FX);
    if (p) gSet(*p, 0, g.x, g.y, 2.5f * S, CORE, 1.0f);
  }
  // ---- satellite: opaque body drawn per pixel in renderRun, beacon and panel glint are additive pieces
  void satBuild(float tm)
  {
    g.cr = cosf(g.rot); g.sr = sinf(g.rot);
    const float c = g.cr, s = g.sr;
    float bx = g.x + s * 10.5f, by = g.y - c * 10.5f;
    float m = fmodf(tm + g.seed, 1.5f);
    g.lit = g.beaconOn || m < 0.11f || (m > 0.25f && m < 0.34f);
    float gv = cosf(2 * (g.rot - 0.8f));
    g.glint = gv > 0.05f ? expf(80.0f * logf(gv)) : 0.0f;
    g.nfx = 0;
    static const float RED[3] = {1, 50.0f / 255, 35.0f / 255}, PINK[3] = {1, 190.0f / 255, 170.0f / 255}, XR[3] = {1, 120.0f / 255, 100.0f / 255}, DIM[3] = {150.0f / 255, 25.0f / 255, 20.0f / 255};
    static const float BL[3] = {200.0f / 255, 225.0f / 255, 1}, WH[3] = {235.0f / 255, 245.0f / 255, 1};
    GPart *p;
    if (g.lit)
    {
      if ((p = gNew(g.fx, g.nfx, G_FX))) gSet(*p, 1, bx, by, 7, RED, 0.7f);
      if ((p = gNew(g.fx, g.nfx, G_FX))) gSet(*p, 0, bx, by, 1.4f, PINK, 1.0f);
      gCross(bx, by, 5, 5, XR, 0.55f);
    }
    else if ((p = gNew(g.fx, g.nfx, G_FX))) gRect(*p, bx, by, 1, 1, DIM, 0.7f);
    if (g.glint > 0.02f)
    {
      float gx = g.x + c * 16, gy = g.y + s * 16;
      if ((p = gNew(g.fx, g.nfx, G_FX))) gSet(*p, 1, gx, gy, 6, BL, 0.55f * g.glint);
      gCross(gx, gy, (int)(9 * g.glint + 1), (int)(9 * g.glint + 1), WH, 0.9f * g.glint);
    }
    g.sx0 = (int16_t)floorf(g.x - 28); g.sx1 = (int16_t)ceilf(g.x + 28); g.sy0 = (int16_t)floorf(g.y - 28); g.sy1 = (int16_t)ceilf(g.y + 28);
  }
  // Backlight of the guest, see GUEST_LED_R.
  static float guestWeight(float d)
  {
    float u = fabsf(d) * (1.0f / GUEST_LED_R);
    return u >= 1 ? 0.0f : 1.0f - u * u * (3 - 2 * u);
  }
  void guestLeds()
  {
    if (!g.on) return;
    float sx[2], col[2][3], k[2];
    int ns = 0;
    if (g.kind == 0)
    { // warm flicker, a second weaker source on the trail
      float f = clampf(0.62f + 0.55f * noise1(time * 15 + g.seed), 0, 1.1f);
      sx[0] = g.x; col[0][0] = 1.0f; col[0][1] = 0.52f; col[0][2] = 0.12f; k[0] = f;
      sx[1] = g.x + 90; col[1][0] = 1.0f; col[1][1] = 0.32f; col[1][2] = 0.06f; k[1] = 0.3f * f;
      ns = 2;
    }
    else
    { // red on every beacon flash, cold white on a panel glint
      sx[0] = g.x; col[0][0] = 1.0f; col[0][1] = 0.16f; col[0][2] = 0.10f; k[0] = g.lit ? 0.85f : 0.0f;
      sx[1] = g.x; col[1][0] = 0.7f; col[1][1] = 0.85f; col[1][2] = 1.0f; k[1] = 0.7f * g.glint;
      ns = 2;
    }
    for (int t = 0; t < NT; t++)
      for (int i = 0; i < ns; i++)
      {
        float f = guestWeight(sx[i] - (t * PITCH + TW * 0.5f)) * k[i];
        if (f <= 0) continue;
        led[t][0] += col[i][0] * f; led[t][1] += col[i][1] * f; led[t][2] += col[i][2] * f;
      }
  }

  // Opaque body of the satellite (rows sy .. sy + n - 1 of a run starting at canvas x cx0, width w): panels with grid and gold
  // border, body with foil band, antenna and dish, all as shapes in the satellite's own frame.
  void satRows(float *A, int sy, int n, int cx0, int w) const
  {
    const float c = g.cr, s = g.sr;
    for (int j = 0; j < n; j++)
    {
      const float dyw = sy + j + 0.5f - g.y;
      if (dyw > 28 || dyw < -28) continue;
      int xs = (int)floorf(g.x - 28), xe = (int)ceilf(g.x + 28);
      if (xs < cx0) xs = cx0;
      if (xe > cx0 + w - 1) xe = cx0 + w - 1;
      float *row = A + j * w * 3;
      for (int px = xs; px <= xe; px++)
      {
        const float dxw = px + 0.5f - g.x, lx = dxw * c + dyw * s, ly = -dxw * s + dyw * c, alx = fabsf(lx), aly = fabsf(ly);
        if (alx > 27.5f || ly < -12 || ly > 6) continue;
        float *q = row + (px - cx0) * 3;
        if (alx > 4.4f && aly < 5.5f)
        { // solar panel (mirrored), x 7..26, y -4..4
          float sd = fminf(fminf(alx - 7, 26 - alx), fminf(ly + 4, 4 - ly));
          float cv = cov(sd);
          if (cv > 0)
          {
            float t = clampf((ly + 4) * 0.125f, 0, 1);
            over(q, mixf(53, 20, t) * (1.0f / 255), mixf(88, 36, t) * (1.0f / 255), mixf(159, 75, t) * (1.0f / 255), cv);
            float kf = (alx - 11) * 0.25f;
            int ki = (int)(kf + (kf < 0 ? -0.5f : 0.5f));
            if (ki < 0) ki = 0; else if (ki > 3) ki = 3;
            float gm = fmaxf(cov(0.3f - fabsf(alx - (11 + 4 * ki))), cov(0.3f - aly)) * 0.40f * cv;
            if (gm > 0) over(q, 150.0f / 255, 185.0f / 255, 1.0f, gm);
          }
          float bs = cov(0.4f - fabsf(sd)) * 0.85f;
          if (bs > 0 && alx > 6.4f && alx < 26.6f) over(q, 205.0f / 255, 170.0f / 255, 80.0f / 255, bs);
        }
        if (alx > 4.4f && alx < 8.6f && aly < 1.3f)
        { // strut
          float cv = cov(fminf(fminf(alx - 5, 8 - alx), 0.7f - aly));
          if (cv > 0) over(q, 106.0f / 255, 112.0f / 255, 124.0f / 255, cv);
        }
        if (alx < 6.6f && aly < 5.6f)
        {
          float cv = cov(fminf(6 - alx, 5 - aly));
          if (cv > 0)
          { // body: diagonal gradient (-6,-5) -> (6,5)
            float t = clampf(((lx + 6) * 12 + (ly + 5) * 10) * (1.0f / 244), 0, 1), r_, g_, b_;
            if (t < 0.55f) { float u = t * (1.0f / 0.55f); r_ = mixf(223, 139, u); g_ = mixf(227, 145, u); b_ = mixf(234, 157, u); }
            else { float u = (t - 0.55f) * (1.0f / 0.45f); r_ = mixf(139, 74, u); g_ = mixf(145, 79, u); b_ = mixf(157, 89, u); }
            over(q, r_ * (1.0f / 255), g_ * (1.0f / 255), b_ * (1.0f / 255), cv);
          }
          float cb = cov(fminf(6 - alx, fminf(ly - 1.5f, 3.7f - ly))) * 0.9f; // gold foil band
          if (cb > 0) over(q, 214.0f / 255, 172.0f / 255, 70.0f / 255, cb);
        }
        if (alx < 1.2f && ly < -4.5f && ly > -9.6f)
        { // antenna
          float cv = cov(fminf(0.45f - alx, fminf(ly + 9, -5 - ly)));
          if (cv > 0) over(q, 139.0f / 255, 145.0f / 255, 157.0f / 255, cv);
        }
        if (alx < 2.6f && ly < -9 && ly > -12)
        { // dish: upper half disc, centre (0, -9.5) r 2
          float dd = sqrtf(lx * lx + (ly + 9.5f) * (ly + 9.5f));
          float cv = cov(fminf(2 - dd, -9.5f - ly));
          if (cv > 0) over(q, 191.0f / 255, 196.0f / 255, 205.0f / 255, cv);
        }
      }
    }
  }
  const GPart &gp(int i) const { return i < G_FX ? g.fx[i] : (i < G_FX + G_TR ? g.tr[i - G_FX] : g.sp[i - G_FX - G_TR]); }
  void guestMarkOld()
  {
    for (int i = 0; i < g.nfx; i++) markBox(g.fx[i].bx0, g.fx[i].by0, g.fx[i].bx1, g.fx[i].by1);
    for (int i = 0; i < g.ntr; i++) markBox(g.tr[i].bx0, g.tr[i].by0, g.tr[i].bx1, g.tr[i].by1);
    for (int i = 0; i < g.nsp; i++) markBox(g.sp[i].bx0, g.sp[i].by0, g.sp[i].bx1, g.sp[i].by1);
    markBox(g.sx0, g.sy0, g.sx1, g.sy1);
  }
  void guestMarkNew() { if (g.on) guestMarkOld(); }
  void testCmd(int cmd, float a, float b)
  {
    if (cmd == 1) guestInit((int)a, a > 0.5f ? CW + 40.0f : CW + 14.0f, b, a > 0.5f ? -92.0f : -265.0f);
    if (cmd == 2 && g.on) { g.hold = true; g.beaconOn = true; g.x = a; if (g.kind == 1) satBuild(time); else bolideBuild(time); }
  }

  // ---- dirty tiles
  void markBox(int x0, int y0, int x1, int y1)
  {
    if (x1 < x0 || y1 < y0 || y1 < 0 || y0 >= TH) return;
    int ya = y0 < 0 ? 0 : y0, yb = y1 >= TH ? TH - 1 : y1;
    for (int t = 0; t < NT; t++)
    {
      int tx0 = t * PITCH;
      int a = (x0 > tx0 ? x0 : tx0) - tx0, b = (x1 < tx0 + TW - 1 ? x1 : tx0 + TW - 1) - tx0;
      if (a > b) continue;
      uint32_t bits = ((1u << ((b >> 3) - (a >> 3) + 1)) - 1) << (a >> 3);
      for (int ty = ya >> 3; ty <= (yb >> 3); ty++) mask[t][ty] |= bits;
    }
  }
  static float rockExtent(const Rock &a) { return a.r * 1.12f + 1.5f; }
  static float rockReach(const Rock &a) { return rockExtent(a); }
  void markRockOld(const Rock &a) { markBox(a.bx0, a.by0, a.bx1, a.by1); }
  void markRockNew(Rock &a)
  {
    float e = rockReach(a);
    a.bx0 = (int16_t)floorf(a.x - e); a.bx1 = (int16_t)ceilf(a.x + e);
    a.by0 = (int16_t)floorf(a.y - e); a.by1 = (int16_t)ceilf(a.y + e);
    markBox(a.bx0, a.by0, a.bx1, a.by1);
  }
  void markPart(int i)
  {
    const Part &p = parts[i];
    float r = parts[i].r8 / 24.0f + 1;
    markBox((int)floorf(p.x - r), (int)floorf(p.y - r), (int)ceilf(p.x + r), (int)ceilf(p.y + r));
  }
  static int starX0(const Star &s) { return s.L < 2 ? (int)s.x : (int)floorf(s.x); }
  static int starX1(const Star &s, int fx) { return s.L < 2 ? fx : fx + 6; }
  uint8_t starValue(const Star &s) const
  {
    float tw = 0.85f + 0.15f * sinf(time * 2 + s.tw * (10.0f / 256.0f));
    return (uint8_t)lroundf(255 * (s.b / 255.0f) * tw);
  }
  void shipBox(int &x0, int &y0, int &x1, int &y1) const
  {
    float c = cosf(rang), s = sinf(rang);
    float xl = -38 - fl * 1.25f - 2, xh = 46, yl = -25, yh = 25;
    float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
    for (int i = 0; i < 4; i++)
    {
      float lx = (i & 1) ? xh : xl, ly = (i & 2) ? yh : yl;
      float wx = rx + lx * c - ly * s, wy = ry + lx * s + ly * c;
      mnx = fminf(mnx, wx); mxx = fmaxf(mxx, wx); mny = fminf(mny, wy); mxy = fmaxf(mxy, wy);
    }
    x0 = (int)floorf(mnx) - 1; x1 = (int)ceilf(mxx) + 1; y0 = (int)floorf(mny) - 1; y1 = (int)ceilf(mxy) + 1;
  }

  void initLuts()
  {
    for (int i = 0; i < 256; i++)
    {
      float d = sqrtf((i + 0.5f) / 256.0f);
      float in = d < 0.6f ? 1 - d / 0.6f : 0;
      float mid = d < 0.6f ? d / 0.6f : fmaxf(0.0f, 1 - (d - 0.6f) / 0.4f);
      gIn[i] = (uint8_t)(in * 255 + 0.5f);
      gMid[i] = (uint8_t)(mid * 255 + 0.5f);
    }
    // nose half height, lx 18..44 in steps of 0.25: cubic (18,-8.5) (30,-8.5) (38,-4) (44,0)
    for (int i = 0; i < 110; i++) noseLut[i] = 0;
    const int N = 105;
    uint8_t seen[110];
    memset(seen, 0, sizeof(seen));
    for (int s = 0; s <= 2000; s++)
    {
      float t = s / 2000.0f, u = 1 - t;
      float x = u * u * u * 18 + 3 * u * u * t * 30 + 3 * u * t * t * 38 + t * t * t * 44;
      float y = u * u * u * 8.5f + 3 * u * u * t * 8.5f + 3 * u * t * t * 4 + 0;
      int i = (int)lroundf((x - 18) * 4);
      if (i >= 0 && i < N) { noseLut[i] = (uint8_t)lroundf(y * 16); seen[i] = 1; }
    }
    for (int i = 1; i < N; i++)
      if (!seen[i]) noseLut[i] = noseLut[i - 1];
    for (int i = 0; i < 256; i++) lutLin[i] = (uint8_t)((1 - sqrtf((i + 0.5f) / 256.0f)) * 255 + 0.5f);
    for (int i = 0; i <= 64; i++)
    {
      float w = i / 64.0f;
      lutP08[i] = (uint8_t)(powf(w, 0.8f) * 255 + 0.5f);
      lutP06[i] = (uint8_t)(powf(w, 0.6f) * 255 + 0.5f);
    }
  }
  float bodyH(float lx) const
  {
    if (lx <= 18) return 8.5f;
    if (lx >= 44) return -1;
    float f = (lx - 18) * 4;
    int i = (int)f;
    float t = f - i;
    return mixf(noseLut[i], noseLut[i + 1], t) * (1.0f / 16.0f);
  }
};

// ======================================================================== lifecycle

void RocketEffect::onStart()
{
  m = (Mem *)calloc(1, sizeof(Mem));
  if (!m)
  {
    Serial.println("Rocket: out of memory");
    return;
  }
  Serial.printf("Rocket: state block %u bytes\n", (unsigned)sizeof(Mem));
  m->initSim();
  m->initLuts();
  m->lastMs = millis();
  TFT_eSprite *sp = frameSprite(tfts);
  void *buf = sp ? sp->getPointer() : nullptr;
  uint32_t words;
  if (buf)
    words = (uint32_t)TW * TH * (sp->getColorDepth() == 16 ? 1 : 0.5f); // 8 bit fallback: half
  else
  {
    words = 4096;
    buf = malloc(words * 2);
    if (!buf) { free(m); m = nullptr; return; }
    m->full = false;
  }
  m->scratchOwned = sp == nullptr || sp->getPointer() == nullptr;
  m->core[0].scratch = (uint16_t *)buf;
  if (!m->scratchOwned && par::start())
  {
    m->core[0].scratchWords = words / 2;
    m->core[1].scratch = (uint16_t *)buf + words / 2;
    m->core[1].scratchWords = words / 2;
  }
  else
    m->core[0].scratchWords = words;
}

void RocketEffect::onStop()
{
  if (m)
  {
    TFT_eSprite *sp = frameSprite(tfts);
    if (m->scratchOwned) free(m->core[0].scratch);
    free(m);
    m = nullptr;
  }
}

void RocketEffect::testCmd(int cmd, float a, float b)
{
  if (m) m->testCmd(cmd, a, b);
}

float RocketEffect::probe(int k) const
{
  if (!m || !m->g.on) return -1e9f;
  if (k == 0) return m->g.x;
  if (k == 1) return m->g.kind;
  if (k == 2) return (float)(m->g.nfx + m->g.ntr + m->g.nsp);
  return -1e9f;
}

void RocketEffect::onBrightnessChanged()
{
  if (m) m->full = true;
}

void RocketEffect::step()
{
  if (!m) return;
  Mem &M = *m;
  uint32_t now = millis();
  float real = (now - M.lastMs) / 1000.0f;
  M.lastMs = now;
  if (real > 0.2f) real = 0.2f;
  float dt = real * speedPct() / 100.0f;
  M.time += dt;
  DE::phaseName(0, "mark tiles"); DE::phaseName(1, "sim (no plan)"); DE::phaseName(2, "planAhead");
  DE::phaseName(3, "stars+exhaust"); DE::phaseName(4, "rocks"); DE::phaseName(5, "ship"); DE::phaseName(6, "to565+shade");
  uint32_t pt0 = micros();

  // 1. old boxes of everything that moves
  if (M.sbx1 >= M.sbx0) M.markBox(M.sbx0, M.sby0, M.sbx1, M.sby1);
  for (int i = 0; i < M.nr; i++) M.markRockOld(M.rocks[i]);
  for (int i = 0; i < M.npart; i++) M.markPart(i);
  M.guestMarkOld();
  uint32_t pt1 = micros();
  // 2. simulate
  M.stepSim(dt);
  uint32_t pt2 = micros();
  DE::phaseAdd(1, pt2 - pt1 - DE::ph_cur[2]);
  uint32_t pt3 = micros();
  // 3. new boxes
  {
    int x0, y0, x1, y1;
    M.shipBox(x0, y0, x1, y1);
    M.sbx0 = x0; M.sby0 = y0; M.sbx1 = x1; M.sby1 = y1;
    M.markBox(x0, y0, x1, y1);
  }
  for (int i = 0; i < M.nr; i++) M.markRockNew(M.rocks[i]);
  M.guestMarkNew();
  for (int i = 0; i < M.npart; i++) M.markPart(i);
  for (Star &s : M.stars)
  {
    int fx = Mem::starX0(s);
    uint8_t v = M.starValue(s);
    bool changed = (fx != s.lx) || (s.y != s.ly) || (abs((int)v - (int)s.lv) >= 4);
    if (!changed) continue;
    if (s.lx != INT16_MIN) M.markBox(s.lx, s.ly, Mem::starX1(s, s.lx), s.ly);
    M.markBox(fx, s.y, Mem::starX1(s, fx), s.y);
    s.lx = fx; s.ly = s.y; s.lv = v;
  }
  DE::phaseAdd(0, (pt1 - pt0) + (micros() - pt3));
  if (M.full)
  {
    for (int t = 0; t < NT; t++)
      for (int r = 0; r < TROWS; r++) M.mask[t][r] = (1u << TCOLS) - 1;
    M.full = false;
  }
  M.computeLeds(dt);
  for (int t = 0; t < NT; t++) setLed(t, M.led[t][0], M.led[t][1], M.led[t][2]);
  drawFrame();
}

void RocketEffect::drawFrame()
{
  Mem &M = *m;
  M.sc = cosf(M.rang);
  M.ss = sinf(M.rang);
  const float B = M.rboost, fl = M.fl;
  M.flames[0] = {fl * 1.25f, 8 + 2 * B, {255, 120, 30}, 0.85f, {255, 40, 0}};
  M.flames[1] = {fl * 0.85f, 5.5f + 1.5f * B, {255, 210, 90}, 0.95f, {255, 120, 20}};
  M.flames[2] = {fl * (0.42f + 0.2f * B), 3.2f + B, {220, 240, 255}, 1.0f, {120, 170, 255}};
#ifdef PR1_SIMULATOR
  M.statFrames++;
#endif
  for (uint8_t t = 0; t < NT; t++)
  {
    bool any = false;
    for (int r = 0; r < TROWS; r++) any |= M.mask[t][r] != 0;
    if (!any) continue;
    flushTube(t);
    memset(M.mask[t], 0, sizeof(M.mask[t]));
  }
  execRuns();
#ifdef PR1_SIMULATOR
  if (M.statFrames % 100 == 0)
  {
    Serial.printf("Rocket stats: %u frames, avg %u bytes/frame, %u runs, %u px rendered, %u shaded per frame\n", (unsigned)M.statFrames,
                  (unsigned)(M.statBytes / 100), (unsigned)(M.statRuns / 100), (unsigned)(M.statPix / 100), (unsigned)(M.statShade / 100));
    M.statBytes = M.statRuns = M.statPix = M.statShade = 0;
  }
#endif
}

struct RocketEffect::Job { RocketEffect *self; Core *k; };

void RocketEffect::coreJob(void *p)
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

// Render and push the queued runs: core 1 (this one) and the worker on core 0 take them one by one.
void RocketEffect::execRuns()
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

// Turn the tile mask of one tube into runs (horizontal spans merged vertically) and render each of them.
void RocketEffect::flushTube(uint8_t t)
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

void RocketEffect::renderRun(Core &K, uint8_t t, int x0, int y0, int w, int h)
{
  Mem &M = *m;
  const int cx0 = t * PITCH + x0;
  const uint8_t level = brightness();
  const bool night = nightRed();
  // chunk so that the rectangle fits the scratch bitmap
  int maxRows = K.scratchWords / w;
  if (h > maxRows)
  {
    renderRun(K, t, x0, y0, w, maxRows);
    renderRun(K, t, x0, y0 + maxRows, w, h - maxRows);
    return;
  }
  // ---- candidates
  int ns = 0, npc = 0, nrc = 0;
  for (int i = 0; i < N_STARS; i++)
  {
    const Star &s = M.stars[i];
    if (s.y < y0 || s.y >= y0 + h) continue;
    int fx = Mem::starX0(s), fx1 = Mem::starX1(s, fx);
    if (fx1 < cx0 || fx >= cx0 + w) continue;
    K.starCand[ns] = i;
    K.starV[ns++] = M.starValue(s);
  }
  for (int i = 0; i < M.npart; i++)
  {
    const Part &p = M.parts[i];
    float r = p.r8 / 24.0f;
    if (p.x + r < cx0 || p.x - r > cx0 + w || p.y + r < y0 || p.y - r > y0 + h || M.pd[i].a8 < 1) continue;
    K.partCand[npc++] = i;
  }
  for (int i = 0; i < M.nr; i++)
  {
    const Rock &a = M.rocks[i];
    float e = Mem::rockReach(a);
    if (a.x + e < cx0 || a.x - e > cx0 + w || a.y + e < y0 || a.y - e > y0 + h) continue;
    K.rockCand[nrc++] = i;
  }
  K.ngc = 0;
  {
    const Guest &G = M.g;
    const int n0[3] = {0, G_FX, G_FX + G_TR}, nn[3] = {G.nfx, G.ntr, G.nsp};
    for (int part = 0; part < 3; part++)
      for (int i = 0; i < nn[part]; i++)
      {
        const GPart &p = M.gp(n0[part] + i);
        if (p.bx1 < cx0 || p.bx0 >= cx0 + w || p.by1 < y0 || p.by0 >= y0 + h) continue;
        K.gCand[K.ngc++] = (uint8_t)(n0[part] + i);
      }
  }
  const bool satOn = M.g.on && M.g.kind == 1 && !(M.g.sx1 < cx0 || M.g.sx0 >= cx0 + w || M.g.sy1 < y0 || M.g.sy0 >= y0 + h);
  const bool shipOn = !(M.sbx1 < cx0 || M.sbx0 >= cx0 + w || M.sby1 < y0 || M.sby0 >= y0 + h);

  FastShade fs;
  fs.init(level, night);
  uint16_t *out = K.scratch;
  float *A = K.acc;
  for (int sy = y0; sy < y0 + h; sy += 2)
  {
    uint32_t q0 = micros();
    const int n = (y0 + h - sy) < 2 ? 1 : 2;
    // nothing reaches these rows (a dirty tile that only held an object that has moved away): black, no float work
    {
      bool touched = shipOn && !(sy + n - 1 < M.sby0 || sy > M.sby1);
      for (int k = 0; k < ns && !touched; k++)
      {
        int y = M.stars[K.starCand[k]].y;
        touched = y >= sy && y < sy + n;
      }
      for (int k = 0; k < npc && !touched; k++)
      {
        const Part &p = M.parts[K.partCand[k]];
        float r = p.r8 * (1.0f / 24.0f);
        touched = !(p.y + r <= sy || p.y - r >= sy + n);
      }
      touched = touched || (satOn && !(sy + n - 1 < M.g.sy0 || sy > M.g.sy1));
      for (int k = 0; k < K.ngc && !touched; k++)
      {
        const GPart &p = M.gp(K.gCand[k]);
        touched = !(p.by1 < sy || p.by0 >= sy + n);
      }
      for (int k = 0; k < nrc && !touched; k++)
      {
        const Rock &a = M.rocks[K.rockCand[k]];
        float e = Mem::rockReach(a);
        touched = !(a.y + e <= sy || a.y - e >= sy + n);
      }
      if (!touched)
      {
        memset(out + (sy - y0) * w, 0, w * n * sizeof(uint16_t));
        continue;
      }
    }
    memset(A, 0, w * n * 3 * sizeof(float));
    // ---- stars (first layer, over black)
    for (int k = 0; k < ns; k++)
    {
      const Star &s = M.stars[K.starCand[k]];
      if (s.y < sy || s.y >= sy + n) continue;
      float v = K.starV[k] * (1.0f / 255.0f);
      float *row = A + (s.y - sy) * w * 3;
      if (s.L < 2)
      {
        int px = (int)s.x - cx0;
        if (px < 0 || px >= w) continue;
        over(row + px * 3, v, v, fminf(1.0f, v + 20.0f / 255), 1);
      }
      else
      {
        const float len = 5 * (STAR_SPEED[2] / 85);
        int fx = (int)floorf(s.x);
        for (int px = fx; px <= fx + 5; px++)
        {
          int i = px - cx0;
          if (i < 0 || i >= w) continue;
          float c = fminf((float)px + 1, s.x + len) - fmaxf((float)px, s.x);
          if (c <= 0) continue;
          float g = clampf((px + 0.5f - s.x) / len, 0, 1), al = (1 - g) * c;
          over(row + i * 3, mixf(v, 160.0f / 255, g), mixf(v, 180.0f / 255, g), 1.0f, al);
        }
      }
    }
    // ---- exhaust: additive soft splats
    for (int k = 0; k < npc; k++)
    {
      int pi = K.partCand[k];
      const Part &p = M.parts[pi];
      float r = p.r8 * (1.0f / 24.0f);
      if (p.y + r <= sy || p.y - r >= sy + n) continue;
      float hot = M.pd[pi].hot8 * (1.0f / 255.0f), a = M.pd[pi].a8 * (1.0f / 255.0f);
      float cr = mixf(150, 255, hot) / 255, cg = mixf(165, 150, hot) / 255, cb = mixf(205, 60, hot) / 255;
      float wIn = (0.42f + 0.4f * hot) * a * (1.0f / 255), wMid = 0.16f * a * (1.0f / 255), ir2 = 1.0f / (r * r);
      for (int j = 0; j < n; j++)
      {
        float dy = sy + j + 0.5f - p.y, rem = r * r - dy * dy;
        if (rem <= 0) continue;
        float hx = sqrtf(rem);
        int xs = (int)ceilf(p.x - hx - 0.5f), xe = (int)floorf(p.x + hx - 0.5f);
        if (xs < cx0) xs = cx0;
        if (xe > cx0 + w - 1) xe = cx0 + w - 1;
        float *row = A + j * w * 3;
        for (int px = xs; px <= xe; px++)
        {
          float dx = px + 0.5f - p.x;
          int idx = (int)((dx * dx + dy * dy) * ir2 * 256.0f);
          if (idx > 255) continue;
          float al = wIn * M.gIn[idx] + wMid * M.gMid[idx];
          float *q = row + (px - cx0) * 3;
          q[0] += cr * al; q[1] += cg * al; q[2] += cb * al;
        }
      }
    }
    uint32_t q1 = micros();
    K.ph[3] += q1 - q0;
    // ---- rocks
    for (int k = 0; k < nrc; k++)
    {
      const Rock &a = M.rocks[K.rockCand[k]];
      float e = Mem::rockExtent(a), er = Mem::rockReach(a);
      if (a.y + er <= sy || a.y - er >= sy + n) continue;
      if (a.y + e <= sy || a.y - e >= sy + n) continue;
      const int nv = a.n;
      const float r = a.r;
      float vx[11], vy[11], enx[10], eny[10], eoff[10];
      {
        float al = 2 * PI_F / nv, ca = cosf(al), sa = sinf(al), c = 1, s = 0;
        for (int i = 0; i < nv; i++)
        {
          float rr = r * Mem::vertR(a, i);
          vx[i] = rr * c; vy[i] = rr * s;
          float nc2 = c * ca - s * sa;
          s = s * ca + c * sa;
          c = nc2;
        }
        vx[nv] = vx[0]; vy[nv] = vy[0];
        for (int i = 0; i < nv; i++)
        {
          float ex = vx[i + 1] - vx[i], ey = vy[i + 1] - vy[i], il = 1.0f / sqrtf(ex * ex + ey * ey);
          enx[i] = -ey * il; eny[i] = ex * il;
          eoff[i] = -(enx[i] * vx[i] + eny[i] * vy[i]);
        }
      }
      const float cr = cosf(a.rot), sr = sinf(a.rot), t0 = a.tone;
      // craters that can touch these rows (world position)
      struct Cr { float wx, wy, ux, uy, rad, rad2, rcx, rcy; };
      Cr crs[8];
      int ncr = 0;
      for (int i = 0; i < a.nc; i++)
      {
        float ang = a.ca[i] * (2 * PI_F / 256), d = (0.15f + a.cd[i] * (0.6f / 255)) * r, rad = (0.05f + a.cs[i] * (0.12f / 255)) * r;
        float lcx = cosf(ang) * d, lcy = sinf(ang) * d;
        Cr c;
        c.wx = a.x + lcx * cr - lcy * sr; c.wy = a.y + lcx * sr + lcy * cr;
        if (c.wy + rad * 1.5f + 1 < sy || c.wy - rad * 1.5f - 1 > sy + n) continue;
        float ex = cosf(ang), ey = sinf(ang); // ellipse axis in local frame -> world
        c.ux = ex * cr - ey * sr; c.uy = ex * sr + ey * cr;
        c.rad = rad; c.rad2 = (rad * 1.5f + 1) * (rad * 1.5f + 1);
        float rcx = lcx + 0.2f * rad, rcy = lcy + 0.2f * rad; // rim circle centre (local)
        c.rcx = rcx; c.rcy = rcy;
        crs[ncr++] = c;
      }
      const float ir = 1.0f / r, rmax2 = e * e;
      for (int j = 0; j < n; j++)
      {
        float dyw = sy + j + 0.5f - a.y;
        if (dyw > e || dyw < -e) continue;
        int xs = (int)floorf(a.x - e) , xe = (int)ceilf(a.x + e);
        if (xs < cx0) xs = cx0;
        if (xe > cx0 + w - 1) xe = cx0 + w - 1;
        float *row = A + j * w * 3;
        for (int px = xs; px <= xe; px++)
        {
          float dxw = px + 0.5f - a.x;
          if (dxw * dxw + dyw * dyw > rmax2) continue;
          float lx = dxw * cr + dyw * sr, ly = -dxw * sr + dyw * cr;
          // sector
          int kk = 0;
          for (int i = 0; i < nv; i++)
            if (vx[i] * ly - vy[i] * lx >= 0 && vx[i + 1] * ly - vy[i + 1] * lx < 0) { kk = i; break; }
          float cv = cov(enx[kk] * lx + eny[kk] * ly + eoff[kk]);
          if (cv <= 0) continue;
          // radial light from the upper left (rock frame, as the mockup fills it)
          float qx = lx * ir, qy = ly * ir;
          float B2 = 2 * (1.2075f - (qx * -0.45f + qy * -0.5f)), C2 = qx * qx + qy * qy - 1.3225f;
          float disc = B2 * B2 + 2.6f * C2;
          float wv = (B2 - sqrtf(disc > 0 ? disc : 0)) / 1.3f, sg = clampf(1 - wv, 0, 1);
          float cr0, cg0, cb0;
          if (sg < 0.45f) { float u = sg / 0.45f; cr0 = mixf(178 * t0, 98 * t0, u); cg0 = mixf(160 * t0, 86 * t0, u); cb0 = mixf(142 * t0, 76 * t0, u); }
          else if (sg < 0.85f) { float u = (sg - 0.45f) / 0.4f; cr0 = mixf(98 * t0, 34, u); cg0 = mixf(86 * t0, 29, u); cb0 = mixf(76 * t0, 26, u); }
          else { float u = (sg - 0.85f) / 0.15f; cr0 = mixf(34, 18, u); cg0 = mixf(29, 15, u); cb0 = mixf(26, 14, u); }
          cr0 = (float)(int)cr0 * (1.0f / 255); cg0 = (float)(int)cg0 * (1.0f / 255); cb0 = (float)(int)cb0 * (1.0f / 255);
          for (int i = 0; i < ncr; i++)
          {
            const Cr &c = crs[i];
            float ox = px + 0.5f - c.wx, oy = sy + j + 0.5f - c.wy;
            if (ox * ox + oy * oy > c.rad2) continue;
            float u = ox * c.ux + oy * c.uy, v = -ox * c.uy + oy * c.ux;
            float ee = sqrtf((u * u) / (c.rad * c.rad) + (v * v) / (c.rad * c.rad * 0.64f));
            float ce = cov((1 - ee) * c.rad * 0.8f) * 0.32f;
            if (ce > 0) { cr0 = cr0 * (1 - ce) + 25.0f / 255 * ce; cg0 = cg0 * (1 - ce) + 20.0f / 255 * ce; cb0 = cb0 * (1 - ce) + 17.0f / 255 * ce; }
            float rx2 = lx - c.rcx, ry2 = ly - c.rcy, rd = sqrtf(rx2 * rx2 + ry2 * ry2), dd = fabsf(rd - c.rad);
            if (dd < 0.85f)
            {
              float an = atan2f(ry2, rx2);
              if (an < 0) an += 2 * PI_F;
              if (an >= 3.4f && an <= 5.8f)
              {
                float cs2 = clampf(0.35f - dd + 0.5f, 0, 1) * 0.18f;
                cr0 = cr0 * (1 - cs2) + 210.0f / 255 * cs2; cg0 = cg0 * (1 - cs2) + 190.0f / 255 * cs2; cb0 = cb0 * (1 - cs2) + 170.0f / 255 * cs2;
              }
            }
          }
          over(row + (px - cx0) * 3, cr0, cg0, cb0, cv);
        }
      }
    }
    // ---- guest: satellite body (opaque), then the additive pieces (beacon, glint / trail, sparks, head)
    if (satOn) M.satRows(A, sy, n, cx0, w);
    for (int k = 0; k < K.ngc; k++)
    {
      const GPart &p = M.gp(K.gCand[k]);
      if (p.by1 < sy || p.by0 >= sy + n) continue;
      const float pr = p.cr * (1.0f / 255), pg = p.cg * (1.0f / 255), pb = p.cb * (1.0f / 255);
      for (int j = 0; j < n; j++)
      {
        const int y = sy + j;
        float *row = A + j * w * 3;
        if (p.kind == 2)
        {
          if (y < p.ry || y >= p.ry + p.rh) continue;
          int xs = p.rx > cx0 ? p.rx : cx0, xe = p.rx + p.rw - 1 < cx0 + w - 1 ? p.rx + p.rw - 1 : cx0 + w - 1;
          for (int px = xs; px <= xe; px++)
          {
            float *q = row + (px - cx0) * 3;
            q[0] += pr; q[1] += pg; q[2] += pb;
          }
          continue;
        }
        const float R = p.vx, dy = y + 0.5f - p.y, Ro = p.kind == 1 ? R : R + 0.75f, rem = Ro * Ro - dy * dy;
        if (rem <= 0) continue;
        const float hx = sqrtf(rem);
        int xs = (int)ceilf(p.x - hx - 0.5f), xe = (int)floorf(p.x + hx - 0.5f);
        if (xs < cx0) xs = cx0;
        if (xe > cx0 + w - 1) xe = cx0 + w - 1;
        if (p.kind == 1)
        { // soft stamp, linear falloff
          const float iR2 = 1.0f / (R * R);
          for (int px = xs; px <= xe; px++)
          {
            float dx = px + 0.5f - p.x;
            int idx = (int)((dx * dx + dy * dy) * iR2 * 256.0f);
            if (idx > 255) continue;
            float al = M.lutLin[idx] * (1.0f / 255);
            float *q = row + (px - cx0) * 3;
            q[0] += pr * al; q[1] += pg * al; q[2] += pb * al;
          }
        }
        else
        { // hard disc, antialiased edge only (no square root inside)
          const float ri = R - 0.75f, ri2 = ri > 0 ? ri * ri : -1.0f;
          for (int px = xs; px <= xe; px++)
          {
            float dx = px + 0.5f - p.x, d2 = dx * dx + dy * dy;
            float cv = d2 <= ri2 ? 1.0f : cov(R - sqrtf(d2));
            if (cv <= 0) continue;
            float *q = row + (px - cx0) * 3;
            q[0] += pr * cv; q[1] += pg * cv; q[2] += pb * cv;
          }
        }
      }
    }
    uint32_t q2 = micros();
    K.ph[4] += q2 - q1;
    // ---- the rocket
    if (shipOn)
    {
      const float c = M.sc, s = M.ss;
      int ya = sy, yb = sy + n;
      for (int j = 0; j < n; j++)
      {
        float dy = ya + j + 0.5f - M.ry;
        int xs = M.sbx0 < cx0 ? cx0 : M.sbx0, xe = M.sbx1 > cx0 + w - 1 ? cx0 + w - 1 : M.sbx1;
        if (ya + j < M.sby0 || ya + j > M.sby1) continue;
        // only the span of the row where the rocket's local box (|ly| <= 25.5, -140 <= lx <= 45.5) can be
        if (fabsf(s) > 0.002f)
        {
          float a0 = (dy * c - 25.5f) / s, a1 = (dy * c + 25.5f) / s;
          if (a0 > a1) { float t = a0; a0 = a1; a1 = t; }
          int lo = (int)ceilf(M.rx + a0 - 0.5f) - 1, hi = (int)floorf(M.rx + a1 - 0.5f) + 1;
          if (lo > xs) xs = lo;
          if (hi < xe) xe = hi;
        }
        {
          int hi = (int)floorf(M.rx + (45.5f - dy * s) / c - 0.5f) + 1;
          if (hi < xe) xe = hi;
        }
        float *row = A + j * w * 3;
        for (int px = xs; px <= xe; px++)
        {
          float dx = px + 0.5f - M.rx;
          float lx = dx * c + dy * s, ly = -dx * s + dy * c;
          float *q = row + (px - cx0) * 3;
          float aly = fabsf(ly);
          if (aly > 25.5f || lx > 45.5f || lx < -140) continue;
          float g3[3];
          // flame (additive, under everything)
          if (lx <= -36.5f && aly < 12)
          {
            for (int f = 0; f < 3; f++)
            {
              const Flame &F = M.flames[f];
              float d = -37 - lx;
              if (d < -0.5f || d > 1 + F.L) continue;
              if (d < 0) d = 0;
              float A2 = 1 + 0.1f * F.L, B3 = 1 + 0.55f * F.L, disc = B3 * B3 - A2 * d;
              float tt = (B3 - sqrtf(disc > 0 ? disc : 0)) / A2;
              float hh = F.h * (1 - tt) * (1 + 0.8f * tt);
              float cf = cov(fminf(hh - aly, -37 - lx));
              if (cf <= 0) continue;
              float g = clampf((-38 - lx) / F.L, 0, 1), al = F.a0 * (1 - g) * cf;
              addc(q, mixf(F.c0[0], F.c1[0], g) / 255, mixf(F.c0[1], F.c1[1], g) / 255, mixf(F.c0[2], F.c1[2], g) / 255, al);
            }
          }
          // fins
          if (lx > -41 && lx < -13 && aly > 7)
          {
            // leading edge (-40,-23) .. (-14,-8): x = -40 + 28t - 2t^2, y = -23 + 8t + 7t^2
            float tt = (28 - sqrtf(fmaxf(0.0f, 784 - 8 * (40 + lx)))) / 4;
            float yTop = -23 + 8 * tt + 7 * tt * tt, yBot;
            if (lx >= -27) yBot = -8;
            else
            {
              float t2 = (18 - sqrtf(fmaxf(0.0f, 324 + 20 * (27 + lx)))) / 10;
              yBot = -8 - 12 * t2 - 3 * t2 * t2;
            }
            float ay = -aly; // mirror the lower fin onto the upper one
            float cf = cov(fminf(ay - yTop, yBot - ay));
            if (cf > 0)
            {
              grad((ly + 22) / 44, 3, FIN_POS, FIN_COL, g3);
              over(q, g3[0], g3[1], g3[2], cf);
            }
          }
          // nozzle
          if (lx > -38.5f && lx < -30.5f && aly < 8)
          {
            float hh = lx < -31 ? 5.5f + (-31 - lx) / 7 * 2 : 5.5f;
            float cf = cov(fminf(hh - aly, fminf(lx + 38, -30.5f - lx)));
            if (cf > 0)
            {
              grad((ly + 8) / 16, 3, FIN_POS, NZ_COL, g3);
              over(q, g3[0], g3[1], g3[2], cf);
            }
          }
          // body
          float bh = M.bodyH(lx);
          if (bh > 0)
          {
            float xr = -33 + (ly / 8.5f) * (ly / 8.5f);
            float cb = cov(fminf(bh - aly, lx - xr));
            if (cb > 0)
            {
              grad((ly + 9) / 18, 4, BODY_POS, BODY_COL, g3);
              float rc = fmaxf(cov(fminf(lx + 10, -4 - lx)), cov(lx - 33));
              if (rc > 0)
              {
                float rg[3];
                grad((ly + 9) / 18, 3, FIN_POS, RED_COL, rg);
                for (int i = 0; i < 3; i++) g3[i] = g3[i] * (1 - rc) + rg[i] * rc;
              }
              over(q, g3[0], g3[1], g3[2], cb);
            }
          }
          // middle fin seen edge-on
          if (lx > -37.5f && lx < -13.5f && aly < 2)
          {
            float hh = lx > -30 ? 1.5f : 1.5f * (lx + 37) / 7;
            float cf = cov(fminf(hh - aly, lx > -14 ? -14 - lx : 99.0f));
            if (cf > 0) over(q, 143.0f / 255, 26.0f / 255, 23.0f / 255, cf);
          }
          // porthole
          {
            float ox = lx - 12, oy = ly + 0.5f, od2 = ox * ox + oy * oy;
            if (od2 < 33.64f)
            {
              float od = sqrtf(od2);
              float cf = cov(4.8f - od);
              if (cf > 0) over(q, 124.0f / 255, 133.0f / 255, 148.0f / 255, cf);
              cf = cov(3.6f - od);
              if (cf > 0)
              {
                // two circle gradient: (11,-2) r 0.5 -> (12,-0.5) r 4
                float px2 = lx - 11, py2 = ly + 2, dd = px2 * 1 + py2 * 1.5f + 0.5f * 3.5f;
                float Aq = -9, Cq = px2 * px2 + py2 * py2 - 0.25f;
                float di = dd * dd - Aq * Cq;
                float sg = (dd - sqrtf(di > 0 ? di : 0)) / Aq;
                float sg2 = (dd + sqrtf(di > 0 ? di : 0)) / Aq;
                sg = fmaxf(sg, sg2);
                grad(sg, 3, FIN_POS, GLASS_COL, g3);
                over(q, g3[0], g3[1], g3[2], cf);
              }
              float gl = sqrtf((lx - 10.8f) * (lx - 10.8f) + (ly + 2) * (ly + 2));
              cf = cov(1 - gl) * 0.9f;
              if (cf > 0) over(q, 1, 1, 1, cf);
            }
          }
        }
      }
      (void)yb;
    }
    uint32_t q3 = micros();
    K.ph[5] += q3 - q2;
    // ---- to RGB565 (swapped bytes, like the sprite stores them)
    for (int j = 0; j < n; j++)
    {
      const float *row = A + j * w * 3;
      uint16_t *o = out + (sy - y0 + j) * w;
      for (int i = 0; i < w; i++)
      {
        const float *q = row + i * 3;
        uint16_t c = 0;
        if (q[0] >= 0.03f || q[1] >= 0.03f || q[2] >= 0.03f)
        {
          c = fs.shade(q[0], q[1], q[2], x0 + i, sy + j);
#ifdef PR1_SIMULATOR
          M.statShade++;
#endif
        }
        o[i] = (c << 8) | (c >> 8);
      }
    }
    K.ph[6] += micros() - q3;
  }
  // ---- push the rectangle (contiguous, one address window)
  uint32_t pp = micros();
  {
    par::Lock lk; // one core at a time on the SPI bus and the chip select
    bool swap = tfts->getSwapBytes();
    tfts->setSwapBytes(false);
    selectScreen(t);
    tfts->pushImage(x0, y0, w, h, out);
    tfts->setSwapBytes(swap);
  }
  K.ph[DE::PH_PUSH] += micros() - pp;
#ifdef PR1_SIMULATOR
  M.statBytes += w * h * 2;
  M.statPix += w * h;
  M.statRuns++;
#endif
}
