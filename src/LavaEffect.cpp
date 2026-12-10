#pragma GCC optimize("O2", "reciprocal-math", "no-math-errno") // float-heavy; project default is -Os. Division by a constant becomes a multiply.
#include "LavaEffect.h"

const char *const LavaEffect::VARIANTS[] = {"Classic", "Blue", "Emerald", "Sunset", "Pearl", "Toxic", "Candy"};
const uint8_t LavaEffect::NUM_VARIANTS = sizeof(VARIANTS) / sizeof(VARIANTS[0]);

#ifndef LAVA_DROP_SCALE
#define LAVA_DROP_SCALE 1.5f // drop radius multiplier on the base 11..17 px (owner 16.11.2026: bigger drops; 2x fills the tube)
#endif
#include "FastShade.h"
#include "FrameSprite.h"
#include "Parallel.h"
#include <math.h>
#include <string.h>

// ---------------------------------------------------------------- colour schemes (variants)
// liquid, wax, lit wax (also the glow tint around a drop). Everything else (physics, cone, glint, edge) is shared.
// Black level: the darkest liquid (top of the tube, side of the cone) is about 0.36 x LIQ; a dominant channel there
// must be >= ~0.3 (3+ LSB of RGB565) or the liquid must be exactly 0 (Toxic) - 1-2 LSB steps at 50 % brightness.
struct LavaScheme
{
  float liq[3], wax[3], lit[3];
};
// Contrast rule (16.11.2026, owner: yellow liquid + red wax was invisible live, the panel washes it out):
// luma(liquid) <= ~0.6 * luma(wax) (Classic, the approved look, is 0.6); bright liquids never work on these panels.
static const LavaScheme SCHEMES[] = {
    {{0.42f, 0.08f, 0.52f}, {0.94f, 0.16f, 0.04f}, {1.00f, 0.52f, 0.10f}}, // Classic: violet liquid, red-orange wax
    {{0.06f, 0.16f, 0.54f}, {1.00f, 0.42f, 0.04f}, {1.00f, 0.80f, 0.30f}}, // Blue: blue liquid, amber wax
    {{0.03f, 0.30f, 0.25f}, {0.88f, 0.10f, 0.36f}, {1.00f, 0.42f, 0.60f}}, // Emerald: emerald liquid, pink wax
    {{0.40f, 0.03f, 0.05f}, {1.00f, 0.58f, 0.00f}, {1.00f, 0.86f, 0.25f}}, // Sunset: deep red liquid, golden-orange wax (dark yellow turns olive)
    {{0.03f, 0.08f, 0.40f}, {0.84f, 0.88f, 0.96f}, {1.00f, 0.98f, 0.90f}}, // Pearl: deep blue liquid, pearl wax
    {{0.00f, 0.00f, 0.00f}, {0.20f, 0.90f, 0.12f}, {0.72f, 1.00f, 0.30f}}, // Toxic: black liquid, green wax
    {{0.22f, 0.05f, 0.58f}, {1.00f, 0.10f, 0.48f}, {1.00f, 0.50f, 0.76f}}, // Candy: violet liquid, hot pink wax
};
static const uint8_t NUM_SCHEMES = sizeof(SCHEMES) / sizeof(SCHEMES[0]);
static float LIQ[3], WAX[3], LIT[3]; // the active scheme, copied in onStart()

static const int TW = 135, TH = 240;
static const int GCOLS = 19, GROWS = 34; // noise grid: 8 px nodes, row j is at y = 8 j - 8

static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline float smoothf(float a, float b, float x)
{
  float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
// 1/x for x >= 1 (magic constant + 2 Newton steps, error ~2e-4): no division in the per pixel loop
static inline float rcp(float x)
{
  union { float f; uint32_t i; } u;
  u.f = x;
  u.i = 0x7EF311C7u - u.i;
  float y = u.f;
  y = y * (2.0f - x * y);
  y = y * (2.0f - x * y);
  return y;
}
static uint32_t pack24f(const float *c)
{
  uint32_t r = 0;
  for (uint8_t i = 0; i < 3; i++)
    r = (r << 8) | (uint32_t)(clampf(c[i], 0.0f, 1.0f) * 255.0f + 0.5f);
  return r;
}

// wax, liquid, lit wax
uint8_t LavaEffect::variantSwatches(uint8_t v, uint32_t out[3])
{
  const LavaScheme &S = SCHEMES[v < NUM_SCHEMES ? v : 0];
  out[0] = pack24f(S.wax);
  out[1] = pack24f(S.liq);
  out[2] = pack24f(S.lit);
  return 3;
}

static float frand(float a, float b) { return a + (b - a) * (random(0, 10000) / 10000.0f); }

// ---------------------------------------------------------------- noise (as in the mockup)
static uint8_t gP[256];
static inline float fade(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
static float noise1(float x)
{
  int i = (int)floorf(x);
  float f = x - i, a = gP[i & 255] / 255.0f, b = gP[(i + 1) & 255] / 255.0f;
  return a + (b - a) * fade(f);
}
static float noise2(float x, float y)
{
  int xi = (int)floorf(x), yi = (int)floorf(y);
  float xf = x - xi, yf = y - yi;
  float a = gP[(gP[xi & 255] + yi) & 255], b = gP[(gP[(xi + 1) & 255] + yi) & 255];
  float c = gP[(gP[xi & 255] + yi + 1) & 255], e = gP[(gP[(xi + 1) & 255] + yi + 1) & 255];
  float u = fade(xf), v = fade(yf);
  return ((a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + e * u) * v) / 255.0f;
}

// ---------------------------------------------------------------- work buffers (~14 KB)
static const int NC = TW / 2 + 2;   // 69 node columns (x = 0, 2 .. 136)
static const int NR = TH / 4 + 1;   // 61 node rows (y = 0, 4 .. 240)
static const int TCOLS = 17, TROWS = 30;
static const int RUN_NODES = TCOLS * 4 + 2; // nodes across the widest run of tiles (a tile is 4 nodes)
static const int RING = 3;          // node rows alive at once (a tile row needs 3)

// Scratch of one core: everything a tube needs while it is computed. Two of them live in the frame memory (the effect
// shades into small run buffers and does not use the frame), so two tubes can be computed at the same time.
struct LavaEffect::Ctx
{
  float Cx[NC];
  uint8_t grid[GROWS][GCOLS]; // low frequency wobble noise, 0..255
  float ring[RING][NC][7];  // per node: field f, liquid colour (3), wax colour (3) of the rows being processed
  uint16_t qring[RING][NC]; // final node colour quantised to RGB565 (for hashing)
  uint8_t qf[RING][NC];     // (f - 0.55) * 12 clamped to 0..8 (for hashing: edge movement)
  bool eval[NC];
  // circles of the drops of the current tube
  int nc;
  float cx[DROPS * 3], cy[DROPS * 3], r2[DROPS * 3], cut[DROPS * 3], kx[DROPS * 3], ky[DROPS * 3], rx[DROPS * 3], ry[DROPS * 3];
  float T[RUN_NODES][7];    // node values at one pixel row of a run
  uint16_t run[8 * TW];     // shaded pixels of one run (8 rows, packed), panel byte order
};

struct LavaEffect::Work
{
  float lv[NR];            // pow(y / TH, 1.4) at the node rows
  float Ey[TH + 16];       // exp(y / 6), y = -5 .. TH + 10
  float xn2[NC], glintx[NC];
  uint8_t hash[NUM_DIGITS][TCOLS * TROWS];
#ifdef PR1_SIMULATOR
  uint32_t nodes, evals, px, bytes, frames, nodesF, evalsF, pxF, bytesF;
#endif
};

void LavaEffect::onStart()
{
  {
    uint8_t v = variant();
    const LavaScheme &S = SCHEMES[v < NUM_SCHEMES ? v : 0];
    memcpy(LIQ, S.liq, sizeof(LIQ));
    memcpy(WAX, S.wax, sizeof(WAX));
    memcpy(LIT, S.lit, sizeof(LIT));
  }
  w = (Work *)malloc(sizeof(Work));
  if (!w)
    return;
  memset(w, 0, sizeof(Work));
  // scratch of the two cores: in the frame memory (free while an effect runs), else one set on the heap
  {
    TFT_eSprite *spr = frameSprite(tfts);
    uint8_t *mem = spr ? (uint8_t *)spr->getPointer() : nullptr;
    size_t size = mem ? (size_t)spr->width() * spr->height() * (spr->getColorDepth() == 16 ? 2 : 1) : 0;
    c0 = c1 = nullptr;
    if (mem && size >= sizeof(Ctx))
    {
      c0 = (Ctx *)mem;
      if (size >= 2 * sizeof(Ctx))
        c1 = c0 + 1;
    }
    else
    {
      ctxHeap = (Ctx *)malloc(sizeof(Ctx));
      c0 = ctxHeap;
    }
    if (c1 && !par::start())
      c1 = nullptr;
    if (!c0)
    {
      free(w);
      w = nullptr;
      return;
    }
  }
  uint8_t p[256];
  for (int i = 0; i < 256; i++)
    p[i] = i;
  for (int i = 255; i > 0; i--)
  {
    int j = random(0, i + 1);
    uint8_t t = p[i]; p[i] = p[j]; p[j] = t;
  }
  memcpy(gP, p, 256);
  for (int j = 0; j < NR; j++)
    w->lv[j] = powf(4 * j / (float)TH, 1.4f);
  for (int y = -5; y < TH + 11; y++)
    w->Ey[y + 5] = expf(y / 6.0f);
  for (int i = 0; i < NC; i++)
  {
    float xn = (2 * i - TW / 2.0f) / (TW / 2.0f);
    w->xn2[i] = xn * xn;
    w->glintx[i] = smoothf(7, 10, 2 * i) * smoothf(14, 10, 2 * i);
  }
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
  {
    lampPh[t] = frand(0, 100);
    needFull[t] = true;
    for (uint8_t k = 0; k < DROPS; k++)
    {
      Drop &b = drops[t][k];
      float x = frand(30, 105), y = frand(50, 210);
      b.hx = b.tx = x;
      b.hy = b.ty = y;
      b.r = frand(11, 17) * LAVA_DROP_SCALE;
      b.vy = 0;
      b.T = frand(0, 1);
      b.ph = frand(0, 100);
      b.heat = frand(0.8f, 1.3f);
    }
  }
  for (uint8_t t = 0; t < NUM_DIGITS; t++) ledI[t] = 0.15f;
  simT = 0;
  lastMs = millis();
  frameNo = 0;
  first = 0;
}

void LavaEffect::onStop()
{
  free(w);
  w = nullptr;
  free(ctxHeap);
  ctxHeap = nullptr;
  c0 = c1 = nullptr;
}

void LavaEffect::onBrightnessChanged()
{
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
    needFull[t] = true;
}

// ---------------------------------------------------------------- simulation (stepLava of the mockup)
void LavaEffect::stepDrops(float dt)
{
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
    for (uint8_t k = 0; k < DROPS; k++)
    {
      Drop &b = drops[t][k];
      // warmed by the bulb at the bottom, cooled mostly at the top, barely on the way: a warm drop rises all the
      // way up, cools, sinks back, rests in the pool and warms again
      float heat = (b.hy > 205 ? 0.20f : b.hy < 75 ? -0.13f : -0.012f) * b.heat;
      b.T = clampf(b.T + heat * dt, 0, 1);
      b.vy += -(b.T - 0.55f) * 11 * dt;
      b.vy *= powf(0.5f, dt);
      b.vy = clampf(b.vy, -9, 7);
      b.hy += b.vy * dt;
      b.hx += (noise1(simT * 0.05f + b.ph) - 0.5f) * 3.5f * dt;
      if (b.hy > TH - 8) { b.hy = TH - 8; b.vy = 0; }
      if (b.hy < b.r * 0.8f)
      {
        b.hy = b.r * 0.8f;
        b.vy = b.vy > 0 ? b.vy : 0;
        float T2 = b.T - 0.15f * dt;
        b.T = T2 > 0 ? T2 : 0;
      }
      b.hx = clampf(b.hx, b.r * 0.9f, TW - b.r * 0.9f);
      // the tail trails the head by a distance that grows with speed (viscous drag): a rising drop is a teardrop
      float kk = 1 - expf(-dt * 0.8f);
      b.tx += (b.hx - b.tx) * kk;
      b.ty += (b.hy - b.vy * 3.2f - b.ty) * kk;
      float dx = b.tx - b.hx, dy = b.ty - b.hy, dist = sqrtf(dx * dx + dy * dy), maxd = b.r * 2.4f;
      if (dist > maxd)
      {
        b.tx = b.hx + dx / dist * maxd;
        b.ty = b.hy + dy / dist * maxd;
      }
    }
}

// ---------------------------------------------------------------- backlight
// Owner's rule (17.11.2026): the bigger a blob and the higher it has risen in the lamp, the brighter the LED of that lamp.
// Per lamp: S = sum over its drops of r^2 * height factor (0 in the pool, y >= 205, up to 1 near the top, y <= 50, smooth);
// I = 0.15 + 0.85 * min(1, S / 500), smoothed with ~1.5 s (the drops are slow). Colour: the scheme's lit wax, blended a
// little toward the liquid colour when the lamp is dim (so a dim lamp looks like the liquid, a bright one like hot wax).
void LavaEffect::updateLeds(float dt)
{
  float liq[3] = {LIQ[0], LIQ[1], LIQ[2]};
  float mx = liq[0] > liq[1] ? (liq[0] > liq[2] ? liq[0] : liq[2]) : (liq[1] > liq[2] ? liq[1] : liq[2]);
  if (mx < 0.05f)
    for (int k = 0; k < 3; k++) liq[k] = WAX[k], mx = 1.0f; // black liquid (Toxic): the wax colour
  for (int k = 0; k < 3; k++) liq[k] /= mx;
  float a = 1.0f - expf(-dt / 1.5f);
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
  {
    float S = 0;
    for (uint8_t k = 0; k < DROPS; k++)
      S += drops[t][k].r * drops[t][k].r * smoothf(205.0f, 50.0f, drops[t][k].hy);
    float target = 0.15f + 0.85f * clampf(S / 500.0f, 0, 1);
    ledI[t] += (target - ledI[t]) * a;
    float m = smoothf(0.15f, 0.6f, ledI[t]); // 0 dim -> liquid colour, 1 -> lit wax
    float I = ledI[t];
    setLed(t, mixf(liq[0], LIT[0], m * 0.85f + 0.15f) * I, mixf(liq[1], LIT[1], m * 0.85f + 0.15f) * I,
           mixf(liq[2], LIT[2], m * 0.85f + 0.15f) * I);
  }
}

// ---------------------------------------------------------------- one node row: the whole colour model at y = 2 j
void LavaEffect::computeRow(Ctx &C, uint8_t tube, int j)
{
  Work &W = *w;
  const int y = 4 * j;
  const float lv = W.lv[j];
  const float lvk = 0.42f + 0.58f * lv;
  const float glintK = 0.06f + 0.12f * lv;
  const float shadeK = 0.78f + 0.22f * lv;
  const float waxLitK = 0.5f + 0.5f * lv;
  float(*out)[7] = C.ring[j % RING];
  uint16_t *qo = C.qring[j % RING];
  uint8_t *qf = C.qf[j % RING];

  // which nodes can see a drop (reach 2.8 r around the circles) or the pool; the others are plain liquid
  memset(C.eval, 0, sizeof(C.eval));
  int act[DROPS * 3], na = 0;
  int alo[DROPS * 3], ahi[DROPS * 3]; // node columns each active circle reaches (outside them its tail is dropped, like in y)
  if (y >= 208)
    memset(C.eval, 1, sizeof(C.eval));
  for (int c = 0; c < C.nc; c++)
  {
    float dy = y - C.cy[c];
    if (dy >= C.ry[c] || dy <= -C.ry[c])
      continue;
    int i0 = (int)((C.cx[c] - C.rx[c]) * 0.5f), i1 = (int)((C.cx[c] + C.rx[c]) * 0.5f) + 1;
    if (i0 < 0) i0 = 0;
    if (i1 > NC - 1) i1 = NC - 1;
    alo[na] = i0; ahi[na] = i1;
    act[na++] = c;
    for (int i = i0; i <= i1; i++)
      C.eval[i] = true;
  }
  if (y >= 208) // pool rows: all circles that matter near the pool
  {
    na = 0;
    for (int c = 0; c < C.nc; c++)
    {
      float dy = y - C.cy[c];
      if (dy < C.ry[c] && dy > -C.ry[c])
      {
        int i0 = (int)((C.cx[c] - C.rx[c]) * 0.5f), i1 = (int)((C.cx[c] + C.rx[c]) * 0.5f) + 1;
        alo[na] = i0 < 0 ? 0 : i0; ahi[na] = i1 > NC - 1 ? NC - 1 : i1;
        act[na++] = c;
      }
    }
  }
  float B[3][DROPS * 3];
  const float *ey[3];
  uint8_t *grow[3][2];
  float wy[3];
  for (int s = 0; s < 3; s++)
  {
    int ys = y + (s == 1 ? -5 : s == 2 ? 5 : 0);
    ey[s] = &W.Ey[ys + 5];
    float gy = (ys + 8) * 0.125f;
    int jj = (int)gy;
    wy[s] = gy - jj;
    grow[s][0] = C.grid[jj];
    grow[s][1] = C.grid[jj + 1 < GROWS ? jj + 1 : jj];
    for (int a = 0; a < na; a++)
    {
      int c = act[a];
      float dy = ys - C.cy[c];
      B[s][a] = dy * dy * C.ky[c] + 1.0f;
    }
  }
  static const float NFX[4] = {0.0f, 0.25f, 0.5f, 0.75f};
  auto field = [&](int i, int s) -> float {
    float f = *ey[s] * C.Cx[i];
    float x = 2.0f * i;
    for (int a = 0; a < na; a++)
    {
      if (i < alo[a] || i > ahi[a]) continue;
      int c = act[a];
      float dx = x - C.cx[c];
      float v = C.r2[c] * rcp(dx * dx * C.kx[c] + B[s][a]) - C.cut[c];
      if (v > 0) f += v; // the kernel reaches exactly 0 at the reach R: no step where a circle's reach ends
    }
    int gi = i >> 2;
    float fx = NFX[i & 3];
    float n0 = mixf(grow[s][0][gi], grow[s][0][gi + 1], fx), n1 = mixf(grow[s][1][gi], grow[s][1][gi + 1], fx);
    return f * (1.0f + 0.16f * (mixf(n0, n1, wy[s]) * (1.0f / 255.0f) - 0.5f));
  };

  for (int i = 0; i < NC; i++)
  {
    const float cone = 1.0f - 0.38f * W.xn2[i] * (0.4f + 0.6f * lv);
    const float lq = lvk * cone;
    float r, g, b, f = 0, a = 0, wr, wg, wb;
    const float glint = W.glintx[i] * glintK;
    const float lr = LIQ[0] * lq + glint, lg = LIQ[1] * lq + glint, lb = LIQ[2] * lq + glint;
    const float k = shadeK * (0.9f + 0.1f * cone);
    wr = WAX[0] * k; wg = WAX[1] * k; wb = WAX[2] * k;
    r = lr; g = lg; b = lb;
    if (C.eval[i])
    {
      f = field(i, 0);
      a = smoothf(0.93f, 1.07f, f);
      const float halo = smoothf(0.6f, 0.98f, f) * (1 - a) * 0.2f;
      r += halo * LIT[0] * lv; g += halo * LIT[1] * lv; b += halo * LIT[2] * lv;
      if (f > 0.7f)
      {
        // lighting from the field slope; the field is capped, so a drop saturates inside (no dots at the centres)
        float fu = fminf(field(i, 1), 2.2f), fd = fminf(field(i, 2), 2.2f);
        float below = clampf(0.5f + 0.9f * (fu - fd) / (fminf(f, 2.2f) + 1.0f), 0, 1);
        float rim = smoothf(1.35f, 1.0f, f) * 0.3f;
        float tc = fminf(1.0f, 0.22f + 0.55f * below * waxLitK + rim);
        wr = mixf(WAX[0], LIT[0], tc) * k; wg = mixf(WAX[1], LIT[1], tc) * k; wb = mixf(WAX[2], LIT[2], tc) * k;
        r = mixf(r, wr, a); g = mixf(g, wg, a); b = mixf(b, wb, a);
      }
#ifdef PR1_SIMULATOR
      W.evalsF++;
#endif
    }
    out[i][0] = f; out[i][1] = lr; out[i][2] = lg; out[i][3] = lb; out[i][4] = wr; out[i][5] = wg; out[i][6] = wb;
    int r5 = (int)(clampf(r, 0, 1) * 31 + 0.5f), g6 = (int)(clampf(g, 0, 1) * 63 + 0.5f), b5 = (int)(clampf(b, 0, 1) * 31 + 0.5f);
    qo[i] = (uint16_t)((r5 << 11) | (g6 << 5) | b5);
    qf[i] = (uint8_t)(clampf((f - 0.55f) * 12.0f, 0.0f, 8.0f)); // edge band only: f 0.55..1.2
  }
#ifdef PR1_SIMULATOR
  W.nodesF += NC;
#endif
}

// ---------------------------------------------------------------- one tube: nodes -> tile hashes -> changed tiles
void LavaEffect::updateTube(Ctx &C, uint8_t t, bool full)
{
  Work &W = *w;
  const uint8_t level = brightness();
  const bool night = nightRed();
  const float ph = lampPh[t];
  FastShade fs;
  fs.init(level, night);

  uint32_t u0 = micros();
  // circles of the drops, with the reach inside which they can matter
  C.nc = 0;
  for (uint8_t k = 0; k < DROPS; k++)
  {
    const Drop &d = drops[t][k];
    float flat = smoothf(55, 12, d.hy);
    float sx = 1 - 0.28f * flat, sy = 1 + 0.25f * flat;
    float R = 2.8f * d.r + 2.0f;
    float mx = (d.hx + d.tx) * 0.5f, my = (d.hy + d.ty) * 0.5f;
    const float cxs[3] = {d.hx, mx, d.tx}, cys[3] = {d.hy, my, d.ty}, rs[3] = {d.r, d.r * 0.72f, d.r * 0.55f};
    for (int c = 0; c < 3; c++)
    {
      int n = C.nc++;
      // r^2/(d^2+1) minus its value at the reach, rescaled so an isolated circle still has f = r^2/(r^2+1) at d = r
      // (same size and edge as before); a hard cut there left notches where big drops come close
      float rr = rs[c] * rs[c], at_r = rr / (rr + 1), at_R = rr / (R * R + 1), k = at_r / (at_r - at_R);
      C.cx[n] = cxs[c]; C.cy[n] = cys[c]; C.r2[n] = rr * k; C.cut[n] = at_R * k;
      C.kx[n] = sx * sx; C.ky[n] = sy * sy;
      C.rx[n] = R / sx; C.ry[n] = R;
    }
  }
  // pool surface term per node column
  for (int i = 0; i < NC; i++)
  {
    float x = 2.0f * i;
    float surf = (TH - 14) + 2.5f * sinf(x * 0.06f + simT * 0.12f + ph) + 1.5f * sinf(x * 0.15f - simT * 0.09f);
    C.Cx[i] = expf(-surf / 6.0f);
  }
  // wobble noise on an 8 px grid
  for (int j = 0; j < GROWS; j++)
    for (int i = 0; i < GCOLS; i++)
      C.grid[j][i] = (uint8_t)(noise2(i * 8 * 0.03f + ph, (j * 8 - 8) * 0.026f - simT * 0.07f) * 255.0f + 0.5f);

  phaseAdd(1, micros() - u0);
  uint32_t uc = 0, uh = 0, us = 0, uu;
  uu = micros();
  for (int j = 0; j < 3; j++)
    computeRow(C, t, j);
  uc += micros() - uu;
  uint8_t *hashes = W.hash[t];
  for (int ty = 0; ty < TROWS; ty++)
  {
    uu = micros();
    if (ty > 0)
      for (int j = 2 * ty + 1; j <= 2 * ty + 2; j++)
        computeRow(C, t, j);
    uint32_t uu2 = micros();
    uc += uu2 - uu;
    bool ch[TCOLS];
    bool any = false;
    for (int tx = 0; tx < TCOLS; tx++)
    {
      uint32_t h = 2166136261u;
      for (int r = 0; r < 3; r++)
      {
        const uint16_t *q = C.qring[(2 * ty + r) % RING] + 4 * tx;
        const uint8_t *qf = C.qf[(2 * ty + r) % RING] + 4 * tx;
        for (int c = 0; c < 5; c++)
          h = (((h ^ q[c]) * 16777619u) ^ qf[c]) * 16777619u;
      }
      uint8_t h16 = (uint8_t)((h ^ (h >> 8) ^ (h >> 16) ^ (h >> 24)) & 0xFF);
      ch[tx] = full || h16 != hashes[ty * TCOLS + tx];
      hashes[ty * TCOLS + tx] = h16;
      any |= ch[tx];
    }
    uh += micros() - uu2;
    if (!any)
      continue;
    // runs of changed tiles: shade at full resolution (bilinear between the nodes), push
    for (int tx = 0; tx < TCOLS;)
    {
      if (!ch[tx]) { tx++; continue; }
      int e = tx;
      while (e < TCOLS && ch[e]) e++;
      uint32_t uu3 = micros();
      int x0 = tx * 8, x1 = e * 8 > TW ? TW : e * 8, y0 = ty * 8, y1 = y0 + 8;
      const int i0 = x0 >> 1, i1 = ((x1 - 1) >> 1) + 1;
      for (int y = y0; y < y1; y++)
      {
        int j = y >> 2;
        const float wf = (y & 3) * 0.25f;
        const float(*ra)[7] = C.ring[j % RING], (*rb)[7] = C.ring[(j + 1) % RING];
        const float lvy = W.lv[j] + (W.lv[j + 1] - W.lv[j]) * wf;
        // node values at this pixel row (the pixel rows are on the nodes or half way between two node rows)
        float(*T)[7] = C.T;
        for (int i = i0; i <= i1; i++)
          for (int k = 0; k < 7; k++)
            T[i - i0][k] = ra[i][k] + (rb[i][k] - ra[i][k]) * wf;
        for (int x = x0; x < x1; x++)
        {
          const float *n0 = T[(x >> 1) - i0];
          float c[7];
          if (x & 1)
          {
            const float *n1 = n0 + 7;
            for (int k = 0; k < 7; k++) c[k] = 0.5f * (n0[k] + n1[k]);
          }
          else
            for (int k = 0; k < 7; k++) c[k] = n0[k];
          // the wax edge is decided per pixel from the interpolated (smooth) field: stays crisp at 2 px nodes
          const float f = c[0];
          const float a = smoothf(0.93f, 1.07f, f);
          const float halo = smoothf(0.6f, 0.98f, f) * (1 - a) * 0.2f * lvy;
          const float r = mixf(c[1] + halo * LIT[0], c[4], a), g = mixf(c[2] + halo * LIT[1], c[5], a),
                      b = mixf(c[3] + halo * LIT[2], c[6], a);
          uint16_t px = fs.shade(r, g, b, x, y);
          C.run[(y - y0) * (x1 - x0) + (x - x0)] = (uint16_t)((px >> 8) | (px << 8));
        }
      }
      uint32_t up = micros();
      us += up - uu3;
      {
        par::Lock lk; // one core at a time on the SPI bus and the chip select
        const bool sw = tfts->getSwapBytes();
        tfts->setSwapBytes(false);
        selectScreen(t);
        tfts->pushImage(x0, y0, x1 - x0, 8, C.run);
        tfts->setSwapBytes(sw);
      }
      phaseAdd(PH_PUSH, micros() - up);
#ifdef PR1_SIMULATOR
      W.pxF += (uint32_t)(x1 - x0) * 8;
      W.bytesF += (uint32_t)(x1 - x0) * 16;
#endif
      tx = e;
    }
  }
  phaseAdd(2, uc);
  phaseAdd(3, uh);
  phaseAdd(4, us);
}

void LavaEffect::runTube(void *p)
{
  TubeJob *j = (TubeJob *)p;
  j->self->updateTube(*j->c, j->t, j->full);
}

void LavaEffect::step()
{
  if (!w)
    return;
  phaseName(0, "drops sim"); phaseName(1, "tube prep"); phaseName(2, "node rows"); phaseName(3, "tile hashes"); phaseName(4, "shade runs");
  uint32_t t0 = micros();
  float dt = (t0 / 1000 - lastMs) * 0.001f;
  lastMs = t0 / 1000;
  if (dt > 0.2f)
    dt = 0.2f;
  dt *= speedPct() / 100.0f;
  simT += dt;
  stepDrops(dt);
  updateLeds(dt);
  phaseAdd(0, micros() - t0);
#ifdef PR1_SIMULATOR
  w->nodesF = w->evalsF = w->pxF = w->bytesF = 0;
#endif
  // Tubes in turn, starting where the last step stopped; one full redraw (start, brightness) per step.
  // Two tubes at a time, one per core (par::run2); the second core only when its scratch exists.
  int fullBudget = 1;
  uint8_t done = 0, n = 0;
  while (n < NUM_DIGITS)
  {
    TubeJob jobs[2];
    int cnt = 0;
    const int maxJobs = c1 ? 2 : 1;
    while (n < NUM_DIGITS && cnt < maxJobs)
    {
      uint8_t t = (first + n) % NUM_DIGITS;
      n++;
      bool full = false;
      if (needFull[t])
      {
        if (fullBudget-- <= 0)
          continue;
        needFull[t] = false;
        full = true;
      }
      jobs[cnt].self = this;
      jobs[cnt].c = cnt ? c1 : c0;
      jobs[cnt].t = t;
      jobs[cnt].full = full;
      cnt++;
    }
    if (!cnt)
      break;
    if (cnt == 2)
      par::run2(runTube, &jobs[1], runTube, &jobs[0]);
    else
      runTube(&jobs[0]);
    done += cnt;
    if (micros() - t0 > BUDGET_US)
      break;
  }
  phaseAdd(5, done * 1000); // shown as ms: number of tubes refreshed in this step
  phaseName(5, "tubes done (1 ms = 1)");
  first = (first + (done ? done : 1)) % NUM_DIGITS;
  frameNo++;
#ifdef PR1_SIMULATOR
  w->nodes += w->nodesF; w->evals += w->evalsF; w->px += w->pxF; w->bytes += w->bytesF;
  if (++w->frames % 100 == 0)
  {
    Serial.printf("Lava: per frame avg %u nodes, %u field evals, %u px shaded, %u SPI bytes\n", w->nodes / 100,
                  w->evals / 100, w->px / 100, w->bytes / 100);
    w->nodes = w->evals = w->px = w->bytes = 0;
  }
#endif
}
