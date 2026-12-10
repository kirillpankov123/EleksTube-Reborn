#pragma GCC optimize("O2", "reciprocal-math", "no-math-errno")
#include "SnowEffect.h"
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

// Population over the whole canvas (kinds: 0 tiny soft dot, 1 small star, 2 medium dendrite, 3 large dendrite)
#ifndef SNOW_N_TINY
#define SNOW_N_TINY 70
#define SNOW_N_SMALL 30
#define SNOW_N_MED 12
#define SNOW_N_LARGE 6
#endif
constexpr int N_TINY = SNOW_N_TINY, N_SMALL = SNOW_N_SMALL, N_MED = SNOW_N_MED, N_LARGE = SNOW_N_LARGE;
constexpr int N_FLAKES = N_TINY + N_SMALL + N_MED + N_LARGE;

// Designs: 6 large, 6 medium, 6 small
constexpr int NDL = 6, NDM = 6, NDS = 6, ND = NDL + NDM + NDS;
constexpr uint8_t DIAM[ND] = {24, 26, 28, 30, 32, 32, 12, 14, 15, 16, 17, 18, 3, 4, 4, 5, 5, 5};
constexpr int mask_sum(int i) { return i >= ND ? 0 : (DIAM[i] + 2) * (DIAM[i] + 2) + mask_sum(i + 1); }
constexpr int mask_bytes() { return mask_sum(0); }

inline float rnd() { return (float)random(0, 1000000) / 1000000.0f; }
inline float rr(float a, float b) { return a + (b - a) * rnd(); }
inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int floori(float x) { int t = (int)x; return (float)t > x ? t - 1 : t; }
inline float smooth01(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }

struct Design { uint8_t side; uint16_t off; };

struct Flake
{
  float x, y;           // world position without sway
  float vy, par;        // fall speed px/s, wind response (parallax)
  float swAmp, swW, swPh;
  float ang, angV;      // rotation (rad, kept in [0, 60 deg)), rad/s
  float dx, dy;         // drawn centre (with sway)
  float cs, sn;         // cos / sin of ang
  int16_t bx0, by0, bx1, by1; // last drawn box (canvas, inclusive); bx1 < bx0 = nothing yet
  uint8_t kind, design, L, T, R;
};

struct Seg { float x0, y0, x1, y1, w; };
constexpr int MAX_SEG = 160;

// 1/16 steps of tint: colour = luma * (rk, gk, bk); T = 0 near white, T = 255 far bluish
uint8_t TK_R[16], TK_G[16];
} // namespace

struct SnowEffect::Core
{
  uint16_t *scratch;
  uint32_t scratchWords;
  uint32_t ph[8];
};

struct SnowEffect::Mem
{
  float time;
  uint32_t lastMs;
  // wind
  float windV, nextGust, gustT, gustDur, gustDir, gustPeak;
  bool inGust;
  bool full;
  bool scratchOwned;
  int nf;
  Design des[ND];
  Flake fl[N_FLAKES];
  uint32_t mask[NT][TROWS];
  struct Run { uint8_t t; uint8_t x0, y0, w, h8; };
  Run runs[96];
  int nruns;
  volatile int nextRun;
  FastShade fs;
  Core core[2];
  uint8_t pool[mask_bytes()];

  // ------------------------------------------------------------------ flake shapes
  // Grow one arm: a stem (angle `ang`, length `len`) with symmetric side branches at +-60 degrees; recursion shrinks them.
  static void addSeg(Seg *s, int &n, float x0, float y0, float x1, float y1, float w)
  {
    if (n < MAX_SEG) s[n++] = {x0, y0, x1, y1, w};
  }
  static void growBranch(Seg *s, int &n, float x, float y, float ang, float len, float w, int depth, int maxD, float wMin, float base)
  {
    float x1 = x + cosf(ang) * len, y1 = y + sinf(ang) * len;
    addSeg(s, n, x, y, x1, y1, w);
    if (depth >= maxD) return;
    int nb = depth == 0 ? 2 + (int)(rnd() * (len > 11 ? 2.6f : 1.6f)) : (depth == 1 ? 1 + (int)(rnd() * 1.6f) : 1);
    float dw = w * 0.64f > wMin ? w * 0.64f : wMin;
    for (int i = 0; i < nb; i++)
    {
      float t = depth == 0 ? 0.30f + 0.58f * ((i + 0.2f + 0.6f * rnd()) / nb) : 0.35f + 0.45f * ((i + 0.2f + 0.6f * rnd()) / nb);
      float bl = len * (0.55f * (1 - t) + 0.10f) * rr(0.8f, 1.2f);
      if (depth > 0) bl *= 0.9f;
      float cap = 0.5f * (base + t * len); // longer and the branch runs into the neighbour arm's branch (they meet at s = rho)
      if (bl > cap) bl = cap;
      if (bl < 1.0f) continue;
      float bx = x + (x1 - x) * t, by = y + (y1 - y) * t;
      growBranch(s, n, bx, by, ang + PI_F / 3, bl, dw, depth + 1, maxD, wMin, 0);
      growBranch(s, n, bx, by, ang - PI_F / 3, bl, dw, depth + 1, maxD, wMin, 0);
    }
    if (depth == 0 && rnd() < 0.35f) // forked tip
    {
      float fl2 = len * rr(0.14f, 0.24f);
      addSeg(s, n, x1, y1, x1 + cosf(ang + PI_F / 3) * fl2, y1 + sinf(ang + PI_F / 3) * fl2, dw);
      addSeg(s, n, x1, y1, x1 + cosf(ang - PI_F / 3) * fl2, y1 + sinf(ang - PI_F / 3) * fl2, dw);
    }
  }

  // Design `d` into pool at des[d].off. `big` is scratch memory (>= 21 KB) for the supersampled bitmap and segments.
  void makeDesign(int d, uint8_t *big)
  {
    const int diam = DIAM[d];
    const int side = diam + 2;
    const int H = side * 4;
    const bool isLarge = d < NDL, isMed = d >= NDL && d < NDL + NDM;
    Seg *segs = (Seg *)(big + H * H);
    segs = (Seg *)(((uintptr_t)segs + 3) & ~3u);
    int n = 0;
    const float R = diam * 0.5f; // radius in px the flake must fill
    float rc = 0; // hexagonal plate radius
    bool ring = false;
    float w0, wMin;
    int maxD;
    if (isLarge) { w0 = 1.1f + diam * 0.011f; wMin = 0.72f; maxD = diam >= 28 ? 3 : (rnd() < 0.5f ? 3 : 2); rc = R * rr(0.07f, 0.14f); }
    else if (isMed) { w0 = 0.95f; wMin = 0.72f; maxD = 2; rc = rnd() < 0.5f ? R * rr(0.10f, 0.16f) : 0; }
    else { w0 = 0.85f; wMin = 0.85f; maxD = 0; rc = 0; }
    ring = rc > 1.6f && rnd() < 0.45f;
    float r0 = rc * 0.7f;
    float len = R - r0;
    growBranch(segs, n, r0, 0, 0, len, w0, 0, maxD, wMin, r0);
    // fit exactly into the mask: scale coordinates (not widths) so the farthest point is R
    float maxr = 0.1f;
    for (int i = 0; i < n; i++)
    {
      float a = sqrtf(segs[i].x1 * segs[i].x1 + segs[i].y1 * segs[i].y1) + segs[i].w * 0.5f;
      float b = sqrtf(segs[i].x0 * segs[i].x0 + segs[i].y0 * segs[i].y0) + segs[i].w * 0.5f;
      if (a > maxr) maxr = a;
      if (b > maxr) maxr = b;
    }
    float sc = (R + 0.3f) / maxr;
    for (int i = 0; i < n; i++) { segs[i].x0 *= sc; segs[i].y0 *= sc; segs[i].x1 *= sc; segs[i].y1 *= sc; }
    rc *= sc;

    memset(big, 0, H * H);
    const float cx = H * 0.5f, cy = H * 0.5f;
    for (int k = 0; k < 6; k++)
    {
      float ca = cosf(k * PI_F / 3), sa = sinf(k * PI_F / 3);
      for (int i = 0; i < n; i++)
      {
        const Seg &g = segs[i];
        float ax = cx + (g.x0 * ca - g.y0 * sa) * 4, ay = cy + (g.x0 * sa + g.y0 * ca) * 4;
        float bx = cx + (g.x1 * ca - g.y1 * sa) * 4, by = cy + (g.x1 * sa + g.y1 * ca) * 4;
        float hw = g.w * 2.0f; // half width in hires px
        int xa = imax(0, (int)(fminf(ax, bx) - hw - 1)), xb = imin(H - 1, (int)(fmaxf(ax, bx) + hw + 1));
        int ya = imax(0, (int)(fminf(ay, by) - hw - 1)), yb = imin(H - 1, (int)(fmaxf(ay, by) + hw + 1));
        float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy;
        float il2 = l2 > 1e-6f ? 1.0f / l2 : 0;
        float hw2 = hw * hw;
        for (int y = ya; y <= yb; y++)
          for (int x = xa; x <= xb; x++)
          {
            float px = x + 0.5f - ax, py = y + 0.5f - ay;
            float t = clampf((px * vx + py * vy) * il2, 0, 1);
            float ex = px - vx * t, ey = py - vy * t;
            if (ex * ex + ey * ey <= hw2) big[y * H + x] = 1;
          }
      }
    }
    if (rc > 1.0f) // hexagonal plate (solid or ring), corners on the arms
    {
      float ro = rc * 4, ri = ring ? ro * 0.55f : -1;
      const float k30 = 0.8660254f;
      float nxs[3], nys[3];
      for (int k = 0; k < 3; k++) { nxs[k] = cosf(PI_F / 6 + k * PI_F / 3); nys[k] = sinf(PI_F / 6 + k * PI_F / 3); }
      int ext = (int)(ro + 2);
      for (int y = imax(0, (int)cy - ext); y <= imin(H - 1, (int)cy + ext); y++)
        for (int x = imax(0, (int)cx - ext); x <= imin(H - 1, (int)cx + ext); x++)
        {
          float px = x + 0.5f - cx, py = y + 0.5f - cy;
          bool in = true, inI = ri > 0;
          for (int k = 0; k < 3; k++)
          {
            float p = fabsf(px * nxs[k] + py * nys[k]);
            if (p > ro * k30) in = false;
            if (p > ri * k30) inI = false;
          }
          if (in && !inI) big[y * H + x] = 1;
        }
    }
    uint8_t *out = pool + des[d].off;
    for (int y = 0; y < side; y++)
      for (int x = 0; x < side; x++)
      {
        int c = 0;
        for (int j = 0; j < 4; j++)
        {
          const uint8_t *row = big + (y * 4 + j) * H + x * 4;
          c += row[0] + row[1] + row[2] + row[3];
        }
        out[y * side + x] = (uint8_t)((c * 255 + 8) >> 4);
      }
  }

  void makeDesigns(uint8_t *big)
  {
    int off = 0;
    for (int d = 0; d < ND; d++)
    {
      des[d].side = DIAM[d] + 2;
      des[d].off = off;
      off += des[d].side * des[d].side;
    }
    for (int d = 0; d < ND; d++) makeDesign(d, big);
  }

  // ------------------------------------------------------------------ flakes
  void initFlake(Flake &f, int kind, bool prefill)
  {
    memset(&f, 0, sizeof(f));
    f.kind = kind;
    f.bx1 = -1;
    float d = rnd(); // depth 0 far .. 1 near
    switch (kind)
    {
    case 0:
      f.design = d > 0.6f ? 1 : 0; // dot radius 1.0 / 1.5
      f.L = (uint8_t)(48 + 70 * d);
      f.T = (uint8_t)(255 - 50 * d);
      f.vy = 6 + 6 * d;
      f.par = 0.2f + 0.2f * d;
      f.swAmp = rr(0.6f, 1.6f);
      f.R = 2;
      break;
    case 1:
      f.design = NDL + NDM + (int)(rnd() * NDS);
      f.L = (uint8_t)(105 + 60 * d);
      f.T = (uint8_t)(190 - 80 * d);
      f.vy = 10 + 7 * d;
      f.par = 0.4f + 0.15f * d;
      f.swAmp = rr(1.2f, 3.0f);
      break;
    case 2:
    {
      f.design = NDL + (int)(rnd() * NDM);
      d = (DIAM[f.design] - 12) / 6.0f * 0.7f + 0.3f * d;
      f.L = (uint8_t)(170 + 50 * d);
      f.T = (uint8_t)(110 - 60 * d);
      f.vy = 14 + 8 * d;
      f.par = 0.6f + 0.2f * d;
      f.swAmp = rr(2.0f, 4.5f);
      f.angV = rr(0.05f, 0.14f) * (rnd() < 0.5f ? -1 : 1);
      break;
    }
    default:
      f.design = (int)(rnd() * NDL);
      d = (DIAM[f.design] - 24) / 8.0f * 0.7f + 0.3f * d;
      f.L = (uint8_t)(225 + 30 * d);
      f.T = (uint8_t)(40 - 36 * d);
      f.vy = 18 + 12 * d;
      f.par = 0.9f + 0.3f * d;
      f.swAmp = rr(3.0f, 6.0f);
      f.angV = rr(0.05f, 0.16f) * (rnd() < 0.5f ? -1 : 1);
      break;
    }
    if (kind > 0) f.R = (des[f.design].side + 1) / 2 + 1;
    f.swW = 2 * PI_F / rr(3.0f, 7.0f);
    f.swPh = rr(0, 2 * PI_F);
    f.ang = rr(0, PI_F / 3);
    f.x = rr(-f.R, CW + f.R);
    f.y = prefill ? rr(-f.R, TH + f.R) : -f.R - 1.0f - rr(0, 10);
    f.vy *= rr(0.9f, 1.1f);
  }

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

  void updateWind(float dt)
  {
    if (!inGust)
    {
      nextGust -= dt;
      if (nextGust <= 0)
      {
        inGust = true;
        gustT = 0;
        gustDur = rr(4.0f, 10.0f);
        gustDir = rnd() < 0.5f ? -1.0f : 1.0f;
        gustPeak = rr(14.0f, 24.0f);
      }
      windV = 0;
    }
    else
    {
      gustT += dt;
      float ramp = 1.8f;
      float env = smooth01(gustT / ramp) * smooth01((gustDur + ramp - gustT) / ramp);
      windV = gustDir * gustPeak * env;
      if (gustT >= gustDur + ramp)
      {
        inGust = false;
        nextGust = rr(20.0f, 60.0f);
        windV = 0;
      }
    }
  }
};

// ======================================================================== lifecycle

void SnowEffect::onStart()
{
  m = (Mem *)calloc(1, sizeof(Mem));
  if (!m)
  {
    Serial.println("Snow: out of memory");
    return;
  }
  Serial.printf("Snow: state block %u bytes\n", (unsigned)sizeof(Mem));
  Mem &M = *m;
  for (int i = 0; i < 16; i++)
  {
    float t = i / 15.0f;
    float r = 0.94f + (0.68f - 0.94f) * t, g = 0.97f + (0.80f - 0.97f) * t;
    TK_R[i] = (uint8_t)(r * 31 + 0.5f);
    TK_G[i] = (uint8_t)(g * 63 + 0.5f);
  }
  M.lastMs = millis();
  M.nextGust = rr(12.0f, 30.0f);
  TFT_eSprite *sp = frameSprite(tfts);
  void *buf = sp ? sp->getPointer() : nullptr;
  uint32_t words = buf ? (uint32_t)TW * TH * (sp->getColorDepth() == 16 ? 1 : 0.5f) : 0;
  // the supersampled bitmap of the biggest design (136 x 136) plus its segments need ~22 KB of scratch memory
  void *tmp = nullptr;
  uint8_t *big = (uint8_t *)buf;
  if (!buf || words * 2 < 24000)
  {
    tmp = malloc(24000);
    big = (uint8_t *)tmp;
    if (!tmp) { free(m); m = nullptr; return; }
  }
  M.makeDesigns(big);
  if (tmp) free(tmp);

  M.nf = N_FLAKES;
  int k = 0;
  for (int i = 0; i < N_TINY; i++) M.initFlake(M.fl[k++], 0, true);
  for (int i = 0; i < N_SMALL; i++) M.initFlake(M.fl[k++], 1, true);
  for (int i = 0; i < N_MED; i++) M.initFlake(M.fl[k++], 2, true);
  for (int i = 0; i < N_LARGE; i++) M.initFlake(M.fl[k++], 3, true);
#ifdef SNOW_SHEET // debug: every design once on a static grid, 1:1
  {
    int n = 0;
    for (int d = 0; d < ND; d++)
    {
      Flake &f = M.fl[n++];
      M.initFlake(f, d < NDL ? 3 : d < NDL + NDM ? 2 : 1, true);
      f.design = d;
      f.R = (M.des[d].side + 1) / 2 + 1;
      f.vy = 0; f.par = 0; f.swAmp = 0; f.angV = 0; f.ang = 0; f.L = 255; f.T = 0;
      int col = d < NDL ? d : d < NDL + NDM ? d - NDL : d - NDL - NDM;
      int rowc = d < NDL ? 0 : d < NDL + NDM ? 1 : 2;
      f.x = col * PITCH + 67;
      f.y = 40 + rowc * 80;
    }
    M.nf = n;
  }
#endif
  M.full = false;

  M.scratchOwned = buf == nullptr;
  if (!buf)
  {
    words = 4096;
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

void SnowEffect::onStop()
{
  if (m)
  {
    if (m->scratchOwned) free(m->core[0].scratch);
    free(m);
    m = nullptr;
  }
}

void SnowEffect::onBrightnessChanged()
{
  if (m) m->full = true;
}

void SnowEffect::step()
{
  if (!m) return;
  Mem &M = *m;
  uint32_t now = millis();
  float real = (now - M.lastMs) / 1000.0f;
  M.lastMs = now;
  if (real > 0.2f) real = 0.2f;
  float dt = real * speedPct() / 100.0f;
  M.time += dt;
  if (M.time > 100000.0f) M.time -= 100000.0f * 1.0f; // keep float phase precision (sway is periodic anyway)
  DE::phaseName(0, "sim+mark"); DE::phaseName(6, "composite+shade");
  uint32_t pt0 = micros();
  M.updateWind(dt);
  { // backlight: faint cold blue; the gust (wind speed / peak 24) adds a little, smoothly (the wind is already eased)
    float gust = fabsf(M.windV) * (1.0f / 24.0f);
    float I = 0.10f + 0.10f * (gust > 1 ? 1.0f : gust);
    for (int t = 0; t < NT; t++) setLed(t, 0.45f * I, 0.66f * I, 1.0f * I);
  }
  for (int i = 0; i < M.nf; i++)
  {
    Flake &f = M.fl[i];
    if (f.bx1 >= f.bx0) M.markBox(f.bx0, f.by0, f.bx1, f.by1);
    f.y += f.vy * dt;
    f.x += M.windV * f.par * dt;
    if (f.y - f.R > TH) // left the bottom: back at the top, somewhere else
    {
      f.y = -f.R - 1.0f - rr(0, 6);
      f.x = rr(-f.R, CW + f.R);
    }
    if (f.x > CW + f.R) f.x -= CW + 2 * f.R;
    else if (f.x < -f.R) f.x += CW + 2 * f.R;
    f.dx = f.x + (f.swAmp > 0 ? f.swAmp * sinf(f.swW * M.time + f.swPh) : 0);
    f.dy = f.y;
    if (f.kind > 0)
    {
      if (f.angV != 0)
      {
        f.ang += f.angV * dt;
        if (f.ang >= PI_F / 3) f.ang -= PI_F / 3;
        else if (f.ang < 0) f.ang += PI_F / 3;
      }
      f.cs = cosf(f.ang);
      f.sn = sinf(f.ang);
    }
    int ix = floori(f.dx), iy = floori(f.dy);
    f.bx0 = ix - f.R; f.bx1 = ix + f.R;
    f.by0 = iy - f.R; f.by1 = iy + f.R;
    M.markBox(f.bx0, f.by0, f.bx1, f.by1);
  }
  if (M.full)
  {
    for (int t = 0; t < NT; t++)
      for (int r = 0; r < TROWS; r++) M.mask[t][r] = (1u << TCOLS) - 1;
    M.full = false;
  }
  DE::phaseAdd(0, micros() - pt0);
  drawFrame();
}

void SnowEffect::drawFrame()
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

struct SnowEffect::Job { SnowEffect *self; Core *k; };

void SnowEffect::coreJob(void *p)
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

void SnowEffect::execRuns()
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
void SnowEffect::flushTube(uint8_t t)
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

void SnowEffect::renderRun(Core &K, uint8_t t, int x0, int y0, int w, int h)
{
  Mem &M = *m;
  const int cx0 = t * PITCH + x0;
  int maxRows = K.scratchWords / w;
  if (h > maxRows)
  {
    renderRun(K, t, x0, y0, w, maxRows);
    renderRun(K, t, x0, y0 + maxRows, w, h - maxRows);
    return;
  }
  uint32_t q0 = micros();
  uint16_t *A = K.scratch; // (luma << 8 | tint) per pixel; shaded in place afterwards
  memset(A, 0, (size_t)w * h * 2);
  for (int i = 0; i < M.nf; i++)
  {
    const Flake &f = M.fl[i];
    if (f.bx1 < cx0 || f.bx0 >= cx0 + w || f.by1 < y0 || f.by0 >= y0 + h) continue;
    const int pxa = imax(cx0, f.bx0), pxb = imin(cx0 + w - 1, f.bx1);
    const int pya = imax(y0, f.by0), pyb = imin(y0 + h - 1, f.by1);
    const uint16_t lt = f.T;
    if (f.kind == 0)
    {
      const float rad = f.design ? 1.5f : 1.0f, irad2 = 1.0f / (rad * rad);
      for (int py = pya; py <= pyb; py++)
      {
        float ddy = py + 0.5f - f.dy;
        uint16_t *row = A + (py - y0) * w - cx0;
        for (int px = pxa; px <= pxb; px++)
        {
          float ddx = px + 0.5f - f.dx;
          float q = 1.0f - (ddx * ddx + ddy * ddy) * irad2;
          if (q <= 0) continue;
          int L = (int)(q * q * (float)f.L);
          if (L > (row[px] >> 8)) row[px] = (L << 8) | lt;
        }
      }
      continue;
    }
    const Design &D = M.des[f.design];
    const uint8_t *mk = M.pool + D.off;
    const int S = D.side;
    const float hs = S * 0.5f - 0.5f;
    const int dU = (int)(f.cs * 65536.0f), dV = (int)(-f.sn * 65536.0f);
    const int Lm = f.L + 1;
    for (int py = pya; py <= pyb; py++)
    {
      float rx = pxa + 0.5f - f.dx, ry = py + 0.5f - f.dy;
      int U = (int)((f.cs * rx + f.sn * ry + hs + 2.0f) * 65536.0f);
      int V = (int)((-f.sn * rx + f.cs * ry + hs + 2.0f) * 65536.0f);
      uint16_t *row = A + (py - y0) * w - cx0;
      for (int px = pxa; px <= pxb; px++, U += dU, V += dV)
      {
        int ix = (U >> 16) - 2, iy = (V >> 16) - 2;
        if (ix < -1 || iy < -1 || ix >= S || iy >= S) continue;
        int fx = (U >> 8) & 255, fy = (V >> 8) & 255;
        int a00, a10, a01, a11;
        if (ix >= 0 && iy >= 0 && ix < S - 1 && iy < S - 1)
        {
          const uint8_t *q = mk + iy * S + ix;
          a00 = q[0]; a10 = q[1]; a01 = q[S]; a11 = q[S + 1];
        }
        else
        {
          a00 = (ix >= 0 && iy >= 0 && ix < S && iy < S) ? mk[iy * S + ix] : 0;
          a10 = (ix + 1 >= 0 && iy >= 0 && ix + 1 < S && iy < S) ? mk[iy * S + ix + 1] : 0;
          a01 = (ix >= 0 && iy + 1 >= 0 && ix < S && iy + 1 < S) ? mk[(iy + 1) * S + ix] : 0;
          a11 = (ix + 1 >= 0 && iy + 1 >= 0 && ix + 1 < S && iy + 1 < S) ? mk[(iy + 1) * S + ix + 1] : 0;
        }
        int a = ((a00 * (256 - fx) + a10 * fx) * (256 - fy) + (a01 * (256 - fx) + a11 * fx) * fy) >> 16;
        int L = (a * Lm) >> 8;
        if (L > (row[px] >> 8)) row[px] = (L << 8) | lt;
      }
    }
  }
  uint32_t q1 = micros();
  K.ph[0] += q1 - q0;
  // ---- shade in place (bytes swapped like the sprite stores them)
  {
    const FastShade &fs = M.fs;
    for (int j = 0; j < h; j++)
    {
      uint16_t *row = A + j * w;
      for (int i = 0; i < w; i++)
      {
        uint16_t v = row[i];
        uint16_t c = 0;
        int L = v >> 8;
        if (L)
        {
          int k = (v & 255) >> 4;
          c = fs.shadeI(L * TK_R[k], L * TK_G[k], L * 31, x0 + i, y0 + j);
        }
        row[i] = (c << 8) | (c >> 8);
      }
    }
  }
  K.ph[6] += micros() - q1;
  // ---- push
  uint32_t pp = micros();
  {
    par::Lock lk;
    bool swap = tfts->getSwapBytes();
    tfts->setSwapBytes(false);
    selectScreen(t);
    tfts->pushImage(x0, y0, w, h, A);
    tfts->setSwapBytes(swap);
  }
  K.ph[DE::PH_PUSH] += micros() - pp;
}
