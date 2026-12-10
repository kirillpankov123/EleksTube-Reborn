#pragma GCC optimize("O2") // effects are float-heavy; the project default is -Os
#include "FireEffect.h"
#include "FrameSprite.h"
#include "FastShade.h"
#include "DmaBands.h"
#include <math.h>

namespace
{
const int TW = DisplayEffect::SCREEN_W; // 135
const int TH = DisplayEffect::SCREEN_H; // 240
const int NB = (TW + 1) / 2;            // 68 blocks per row
const int QS = 6;                       // q grid spacing, px
const int QW = TW / QS + 2;             // 24 nodes across
const int QH = TH / QS + 2;             // 42 nodes down
const int MAXS = 40;                    // sparks
const float HLIM = 1.45f;               // flames below h = HLIM * H(x) only (beyond it needs n > 0.8, glow < 2 LSB)
const float LUT_V0 = -0.17f;               // heat -> colour LUT: v from LUT_V0, 256 steps per unit
const float LUT_K = 256.0f;
const int LUT_N = 400;                    // up to v = 1.39 (palette is saturated beyond 1.34)
const int SUB = 4;                        // heat is evaluated every SUB block rows (2 SUB px), interpolated between
const double TWRAP = 25600.0;           // shift of 25600 is a multiple of 256 for every octave (1, 2.03, 4.1)

inline int ifloor(float x) { int i = (int)x; return x < (float)i ? i - 1 : i; }
inline float fadef(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
inline float smoothf(float a, float b, float x)
{
  float t = (x - a) / (b - a);
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  return t * t * (3.0f - 2.0f * t);
}
inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
inline uint16_t swp(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

#ifdef PR1_SIMULATOR
uint32_t g_noise = 0;
#define NCOUNT(n) (g_noise += (n))
#else
#define NCOUNT(n) ((void)0)
#endif

struct Spark
{
  float x, y, vx, vy, age, max, ph;
};
} // namespace

struct FireEffect::Work
{
  uint8_t P[512];
  float qg[QH][QW];     // warp noise on a 6 px grid (one tube)
  float qrow[QW];       // qg interpolated to the current block row
  float va[NB], vb[NB]; // heat of two evaluated block rows (4 px apart)
  // heat -> final pixels (swapped RGB565, dither, tint, level and black cut baked in): per heat step 4 groups
  // (block position mod 4 in x and y) of 4 pixels (row 0: left, right; row 1: left, right). Rebuilt when the level changes.
  uint16_t lut[LUT_N][16];
  int lutKey = -1;
  float hlim[NB];       // flames below this height only
  float invH[NB];       // 1 / H(x)
  uint8_t qx[NB];       // q grid node index and fraction per block column
  float qf[NB];
  Spark sp[MAXS];
  uint8_t ns = 0;
  int16_t prevX[MAXS], prevY[MAXS]; // spark pixels drawn last frame (canvas), to erase
  uint8_t nprev = 0;
  int16_t prevTop[6]; // first lit row of every tube last frame
  // spark boxes above the pushed band of one tube: pixels copied out of the frame (the frame is reused by the next tube)
  struct Tile { int16_t x, y, w, h; uint16_t off; };
  Tile tiles[2 * MAXS];
  uint16_t tpx[2 * MAXS * 25];
  uint8_t ntiles = 0;
  float sparkAcc = 0;
  float eng[6];  // flame energy of the tube in this frame (mean heat of its lower part), 0..~0.5
  float es[6];   // the same, smoothed (backlight)
  float time = 0;
  // per frame offsets (double only here, once per frame)
  float tqx, tqy, tny, tcy, tcoal, tsp;
  // statistics (simulator)
  uint32_t frames = 0, bytes = 0, rowsPushed = 0, blocks = 0, stepUs = 0;
};

// ---------------------------------------------------------------------------------------------------- noise
static inline float noiseRow(const uint8_t *P, float x, int yi, float v)
{
  int xi = ifloor(x);
  float u = fadef(x - (float)xi);
  int p0 = P[xi & 255], p1 = P[(xi + 1) & 255];
  float a = P[(p0 + yi) & 255], b = P[(p1 + yi) & 255], c = P[(p0 + yi + 1) & 255], e = P[(p1 + yi + 1) & 255];
  float l0 = a + (b - a) * u, l1 = c + (e - c) * u;
  return (l0 + (l1 - l0) * v) * (1.0f / 255.0f);
}
static inline float noise2(const uint8_t *P, float x, float y)
{
  NCOUNT(1);
  int yi = ifloor(y);
  return noiseRow(P, x, yi, fadef(y - (float)yi));
}
static inline float fbm(const uint8_t *P, float x, float y)
{
  return (noise2(P, x, y) * 0.5f + noise2(P, x * 2.03f, y * 2.03f) * 0.25f + noise2(P, x * 4.1f, y * 4.1f) * 0.125f) *
         (1.0f / 0.875f);
}

// black -> deep red -> orange -> yellow -> warm white (smoothstep between the stops), as in the mockup
static void firePal(float v, float &r, float &g, float &b)
{
  static const float S[6][4] = {{0, 0, 0, 0},         {0.18f, 0.32f, 0.02f, 0.0f}, {0.42f, 0.85f, 0.20f, 0.01f},
                                {0.66f, 1.0f, 0.55f, 0.08f}, {0.86f, 1.0f, 0.82f, 0.30f}, {1.0f, 1.0f, 0.96f, 0.72f}};
  if (v <= 0) { r = g = b = 0; return; }
  int i = 1;
  while (i < 5 && v > S[i][0]) i++;
  float t = (v - S[i - 1][0]) / (S[i][0] - S[i - 1][0]);
  t = t < 0 ? 0 : (t > 1 ? 1 : t);
  float u = t * t * (3.0f - 2.0f * t);
  r = mixf(S[i - 1][1], S[i][1], u);
  g = mixf(S[i - 1][2], S[i][2], u);
  b = mixf(S[i - 1][3], S[i][3], u);
}

// Colour of one 2x2 block from its heat v. by = block's top row (tube), cx = canvas x of the block.
static inline void blockColor(const uint8_t *P, float tcoal, float v, int by, int cx,
                              float &r, float &g, float &b)
{
  float body = smoothf(0.15f, 0.38f, v);
  r = g = b = 0;
  if (body > 0)
  {
    float vv = (v - 0.12f) * 0.82f;
    firePal(vv < 0 ? 0 : (vv > 1 ? 1 : vv), r, g, b);
    r *= body; g *= body; b *= body;
  }
  float glow = smoothf(-0.15f, 0.12f, v) * (1.0f - body) * 0.20f;
  r += glow;
  g += glow * 0.12f;
  if (by > TH - 12)
  {
    float coal = smoothf(TH - 12, TH - 1, (float)by) * (0.55f + 0.45f * noise2(P, cx * 0.07f, tcoal));
    float cr = coal * 0.95f, cg = coal * 0.26f, cb = coal * 0.02f;
    if (cr > r) r = cr;
    if (cg > g) g = cg;
    if (cb > b) b = cb;
  }
}

template <class WK> static void rebuildLut(WK &W, const FastShade &fs)
{
  for (int k = 0; k < LUT_N; k++)
  {
    float r, g, b;
    blockColor(W.P, 0, LUT_V0 + (k + 0.5f) / LUT_K, 0, 0, r, g, b); // by = 0: no coal bed
    for (int grp = 0; grp < 4; grp++)
      for (int j = 0; j < 4; j++)
        W.lut[k][grp * 4 + j] = swp(fs.shade(r, g, b, ((grp & 1) << 1) + (j & 1), ((grp >> 1) << 1) + (j >> 1)));
  }
}

// ---------------------------------------------------------------------------------------------------- lifecycle
void FireEffect::onStart()
{
  w = (Work *)calloc(1, sizeof(Work));
  if (!w)
    return;
  uint8_t p[256];
  for (int i = 0; i < 256; i++) p[i] = i;
  for (int i = 255; i > 0; i--)
  {
    int j = random(0, i + 1);
    uint8_t t = p[i]; p[i] = p[j]; p[j] = t;
  }
  for (int i = 0; i < 512; i++) w->P[i] = p[i & 255];
  for (int i = 0; i < 6; i++) w->prevTop[i] = TH;
  for (int i = 0; i < NB; i++)
  {
    int bx = i * 2;
    w->qx[i] = bx / QS;
    w->qf[i] = (float)(bx % QS) / QS;
  }
  last_ms = millis();
  Serial.printf("Fire: work area %u bytes\n", (unsigned)sizeof(Work));
}

void FireEffect::onStop()
{
  free(w);
  w = nullptr;
}

// ---------------------------------------------------------------------------------------------------- backlight
// Light model: the LED behind a display is lit by the flames on that tube. Energy = mean heat of the lower part of the
// screen (the flames' base), smoothed over ~0.15 s. Strong energy -> bright, yellow-orange; weak -> dim, deep red
// (an ember, never off, never cold); a little noise moves both the hue along yellow-orange-red and the strength, so
// the light flickers like the fire. Green never exceeds red.
void FireEffect::updateLeds(float dt)
{
  Work &W = *w;
  float k = 1.0f - expf(-dt / 0.15f);
  for (int t = 0; t < NUM_DIGITS; t++)
  {
    W.es[t] += (W.eng[t] - W.es[t]) * k;
    float E = W.es[t] * (1.0f / 0.44f);
    E = E < 0 ? 0 : (E > 1 ? 1 : E);
    float fl = noise2(W.P, t * 3.7f + 11.0f, W.time * 5.0f) - 0.5f; // -0.5..0.5, fast
    float fs = noise2(W.P, t * 5.3f + 29.0f, W.time * 1.7f) - 0.5f; // slower swell
    float h = E + (fl * 0.7f + fs * 0.5f) * (0.35f + E);
    h = h < 0 ? 0 : (h > 1 ? 1 : h);
    float I = (0.14f + 0.86f * smoothf(0.0f, 1.0f, E)) * (1.0f + fl * 0.5f + fs * 0.3f);
    float r = (0.55f + 0.45f * smoothf(0.0f, 0.35f, h)) * I;
    float g = (0.03f + 0.47f * powf(h, 1.3f)) * I;
    float b = 0.05f * h * h * I;
    setLed(t, r, g < r ? g : r, b);
  }
}

// ---------------------------------------------------------------------------------------------------- step
void FireEffect::step()
{
  phaseName(0, "sparks sim"); phaseName(1, "col+q noise"); phaseName(2, "block rows"); phaseName(3, "sparks draw");
  if (!w)
    return;
  uint32_t t_start = micros();
  Work &W = *w;
  const uint8_t *P = W.P;

  // ---- time (sim time advances by dt * speed, like the mockup) and spark physics
  uint32_t now = millis();
  float dt = (now - last_ms) * 0.001f;
  last_ms = now;
  if (dt > 0.2f) dt = 0.2f;
  dt *= speedPct() * 0.01f;
  W.time += dt;
  const float time = W.time;
  {
    double T = W.time;
    W.tqx = (float)fmod(T * 0.05, TWRAP);
    W.tqy = (float)fmod(T * 0.35, TWRAP);
    W.tny = (float)fmod(T * 1.55, TWRAP);
    W.tcy = (float)fmod(T * 0.22, TWRAP);
    W.tcoal = (float)fmod(T * 0.5, TWRAP);
    W.tsp = (float)fmod(T * 0.7, TWRAP);
  }

  // remember what was drawn last frame (for erasing), then move the sparks
  uint32_t pt0 = micros();
  W.nprev = 0;
  for (int i = 0; i < W.ns; i++)
  {
    W.prevX[W.nprev] = (int16_t)floorf(W.sp[i].x + 0.5f);
    W.prevY[W.nprev] = (int16_t)floorf(W.sp[i].y + 0.5f);
    W.nprev++;
  }
  W.sparkAcc += dt * 9.0f;
  while (W.sparkAcc >= 1.0f)
  {
    W.sparkAcc -= 1.0f;
    if (W.ns >= MAXS)
      continue;
    Spark &s = W.sp[W.ns++];
    s.x = 20.0f + random(0, 10000) * 0.0001f * (CANVAS_W - 40);
    s.y = TH - 40 - random(0, 10000) * 0.0001f * 30.0f;
    s.vx = (random(0, 10000) * 0.0001f - 0.5f) * 10.0f;
    s.vy = -(28.0f + random(0, 10000) * 0.0001f * 38.0f);
    s.age = 0;
    s.max = 2.2f + random(0, 10000) * 0.0001f * 2.5f;
    s.ph = random(0, 10000) * 0.01f;
  }
  {
    float dvx = expf(-0.6931472f * dt), dvy = expf(-0.19845094f * dt); // 0.5^dt, 0.82^dt
    int k = 0;
    for (int i = 0; i < W.ns; i++)
    {
      Spark s = W.sp[i];
      s.age += dt;
      s.vx += (noise2(P, s.ph, W.tsp) - 0.5f) * 60.0f * dt;
      s.vx *= dvx;
      s.vy *= dvy;
      s.x += s.vx * dt;
      s.y += s.vy * dt;
      if (s.age < s.max && s.y > -6.0f)
        W.sp[k++] = s;
    }
    W.ns = k;
  }
  // spark colour terms (per spark, once)
  float sa[MAXS], su[MAXS];
  for (int i = 0; i < W.ns; i++)
  {
    float u = W.sp[i].age / W.sp[i].max;
    su[i] = u;
    sa[i] = smoothf(0, 0.25f, W.sp[i].age) * (1.0f - smoothf(0.55f, 1.0f, u));
  }

  phaseAdd(0, micros() - pt0);
  const uint8_t level = brightness();
  const bool night = nightRed();
  FastShade fs;
  fs.init(level, night);
  if (w->lutKey != (level | (night ? 256 : 0)))
  {
    rebuildLut(*w, fs);
    w->lutKey = level | (night ? 256 : 0);
  }
  TFT_eSprite *spr = frameSprite(tfts);
  if (!spr || !spr->getPointer())
    return;
  uint16_t *buf = (uint16_t *)spr->getPointer();

  // per frame row constants of the column strength noise
  float cyv[3];
  int cyi[3];
  {
    static const float M[3] = {1.0f, 2.03f, 4.1f};
    for (int o = 0; o < 3; o++)
    {
      float y = W.tcy * M[o];
      cyi[o] = ifloor(y);
      cyv[o] = fadef(y - (float)cyi[o]);
    }
  }

  uint32_t bytes = 0, rows = 0, blocks = 0;

  // Pipeline: tube t is rendered into the frame while tube t-1 (rendered before) is pushed from the same frame by
  // DMA, band by band (DmaBands.h). Stage NUM_DIGITS only pushes the last tube.
  dmab::Job job;
  int pendTop = TH; // first row to push of the tube rendered last (even)
  for (int t = 0; t <= NUM_DIGITS; t++)
  {
    if (t > 0)
    {
      uint32_t pp = micros();
      selectScreen(t - 1);
      job.begin(tfts, buf, TW, pendTop, TH);
      job.issue();
      phaseAdd(PH_PUSH, micros() - pp);
    }
    if (t == NUM_DIGITS)
    {
      uint32_t pp = micros();
      job.finish();
      for (int i = 0; i < W.ntiles; i++)
      {
        const Work::Tile &tl = W.tiles[i];
        tfts->pushImage(tl.x, tl.y, tl.w, tl.h, W.tpx + tl.off);
      }
      job.endWrite();
      phaseAdd(PH_PUSH, micros() - pp);
      break;
    }
    const int x0 = t * PITCH;

    uint32_t pt1 = micros();
    // ---- column strength per block column -> height limit
    float hmax = 0;
    for (int i = 0; i < NB; i++)
    {
      float x = (x0 + i * 2) * 0.016f + 3.1f;
      float col = (noiseRow(P, x, cyi[0], cyv[0]) * 0.5f + noiseRow(P, x * 2.03f, cyi[1], cyv[1]) * 0.25f +
                   noiseRow(P, x * 4.1f, cyi[2], cyv[2]) * 0.125f) * (1.0f / 0.875f);
      NCOUNT(3);
      float H = 38.0f + 120.0f * col * col;
      W.invH[i] = 1.0f / H;
      W.hlim[i] = HLIM * H;
      if (W.hlim[i] > hmax) hmax = W.hlim[i];
    }
    int ytop = TH - (int)ceilf(hmax);
    if (ytop > TH - 12) ytop = TH - 12;
    if (ytop < 0) ytop = 0;
    ytop &= ~15; // bands of 16 rows (rows above the flames are skipped anyway)

    // ---- warp noise q on the 6 px grid, only the rows that are needed
    const int gyMax = (TH - ytop) / QS + 1;
    for (int gy = 0; gy <= gyMax; gy++)
      for (int gx = 0; gx < QW; gx++)
        W.qg[gy][gx] = fbm(P, (x0 + gx * QS) * 0.012f + W.tqx, gy * QS * 0.008f - W.tqy);

    uint32_t pt2 = micros();
    phaseAdd(1, pt2 - pt1);
    // ---- block rows, top to bottom. The heat v is evaluated on every second block row (4 px) and averaged for
    // the row in between (v changes slowly with y: 1 - h/H is linear, the noise stretches vertically); the colour
    // comes from a LUT of v (blockColor without the coal bed).
    int firstNZ = TH;
    float engSum = 0;
    int engN = 0;
    float *Va = W.va, *Vb = W.vb;
    auto evalV = [&](int by, float *V) {
      const int h = TH - by;
      {
        int gy = h / QS;
        float fy = (float)(h % QS) / QS;
        for (int gx = 0; gx < QW; gx++) W.qrow[gx] = W.qg[gy][gx] + (W.qg[gy + 1][gx] - W.qg[gy][gx]) * fy;
      }
      int ni[3];
      float nv[3];
      {
        static const float M[3] = {1.0f, 2.03f, 4.1f};
        float y = h * 0.013f - W.tny;
        for (int o = 0; o < 3; o++)
        {
          float yy = y * M[o];
          ni[o] = ifloor(yy);
          nv[o] = fadef(yy - (float)ni[o]);
        }
      }
      const float hf = (float)h;
      for (int i = 0; i < NB; i++)
      {
        if (hf > W.hlim[i] + 2.0f * SUB)
        {
          V[i] = -9.0f;
          continue;
        }
        const int cx = x0 + i * 2;
        float q = W.qrow[W.qx[i]] + (W.qrow[W.qx[i] + 1] - W.qrow[W.qx[i]]) * W.qf[i];
        float xn = cx * 0.040f + q * 1.6f;
        float n = (noiseRow(P, xn, ni[0], nv[0]) * 0.5f + noiseRow(P, xn * 2.03f, ni[1], nv[1]) * 0.25f +
                   noiseRow(P, xn * 4.1f, ni[2], nv[2]) * 0.125f) * (1.0f / 0.875f);
        V[i] = 1.0f - hf * W.invH[i] + (n - 0.5f) * 1.05f;
        NCOUNT(3);
      }
    };
    uint32_t pw = 0; // time spent in the DMA pipeline inside the block row loop
    evalV(ytop, Va);
    for (int by4 = ytop; by4 < TH; by4 += 2 * SUB)
    {
      if (t > 0 && (by4 & 15) == 0)
      {
        uint32_t pp = micros();
        job.pump(by4 + 16); // rows of the previous tube we are about to overwrite are pushed
        pw += micros() - pp;
      }
      if (by4 >= TH - 104)
      { // backlight energy: heat of the lower 104 rows, sampled every 3rd block column and every 8th row
        for (int i = 0; i < NB; i += 3)
        {
          float hv = (Va[i] - 0.12f) * (1.0f / 0.9f);
          if (hv > 0) engSum += hv > 1.0f ? 1.0f : hv;
        }
        engN += (NB + 2) / 3;
      }
      if (by4 + 2 * SUB < TH) evalV(by4 + 2 * SUB, Vb);
      else memcpy(Vb, Va, sizeof(float) * NB);
      for (int sub = 0; sub < SUB; sub++)
      {
        const int by = by4 + sub * 2;
        if (by >= TH) break;
        const int h = TH - by;
        uint16_t *r0 = buf + by * TW, *r1 = r0 + TW;
        memset(r0, 0, TW * 4); // both rows (stride TW)
        const float hf = (float)h;
        const bool coalRow = by > TH - 12;
        uint16_t nz = 0;
        for (int i = 0; i < NB; i++)
        {
          if (hf > W.hlim[i])
            continue;
          const int bx = i * 2;
          const float v = sub ? Va[i] + (Vb[i] - Va[i]) * (sub * (1.0f / SUB)) : Va[i];
          blocks++;
          if (coalRow)
          {
            float r, g, b;
            blockColor(P, W.tcoal, v, by, x0 + bx, r, g, b);
            uint16_t c0 = fs.shade(r, g, b, bx, by), c1 = fs.shade(r, g, b, bx, by + 1);
            r0[bx] = swp(c0);
            r1[bx] = swp(c1);
            nz |= c0 | c1;
            if (bx + 1 < TW)
            {
              c0 = fs.shade(r, g, b, bx + 1, by);
              c1 = fs.shade(r, g, b, bx + 1, by + 1);
              r0[bx + 1] = swp(c0);
              r1[bx + 1] = swp(c1);
              nz |= c0 | c1;
            }
            continue;
          }
          int k = (int)((v - LUT_V0) * LUT_K);
          if (k < 0) continue;
          if (k >= LUT_N) k = LUT_N - 1;
          const uint16_t *e = W.lut[k] + ((((by >> 1) & 1) << 1) | ((bx >> 1) & 1)) * 4;
          const uint16_t p0 = e[0], p1 = e[1], p2 = e[2], p3 = e[3];
          const uint16_t any4 = p0 | p1 | p2 | p3;
          if (!any4) continue;
          r0[bx] = p0;
          r1[bx] = p2;
          if (bx + 1 < TW)
          {
            r0[bx + 1] = p1;
            r1[bx + 1] = p3;
          }
          nz |= any4;
        }
        if (nz && firstNZ == TH)
          firstNZ = by;
      }
      float *tmp = Va; Va = Vb; Vb = tmp;
    }
    W.eng[t] = engN ? engSum / engN : 0.0f;
    uint32_t pt3 = micros();
    phaseAdd(2, pt3 - pt2 - pw);
    phaseAdd(PH_PUSH, pw);
    if (t > 0)
    {
      uint32_t pp = micros();
      job.finish(); // the previous tube is on its screen: its spark boxes, then the frame is ours alone
      for (int i = 0; i < W.ntiles; i++)
      {
        const Work::Tile &tl = W.tiles[i];
        tfts->pushImage(tl.x, tl.y, tl.w, tl.h, W.tpx + tl.off);
      }
      job.endWrite();
      phaseAdd(PH_PUSH, micros() - pp);
      pt3 = micros();
    }
    int pushTop = firstNZ < W.prevTop[t] ? firstNZ : W.prevTop[t];
    W.prevTop[t] = firstNZ;
    pushTop &= ~1;
    if (pushTop < ytop)
      memset(buf + pushTop * TW, 0, (ytop - pushTop) * TW * 2);

    // ---- sparks of this tube (float colour on top of the flame colour), boxes above the pushed band
    struct Box { int16_t x, y, y0, y1; };
    Box boxes[2 * MAXS];
    int nbox = 0;
    int lsx[MAXS], lsy[MAXS], lk[MAXS], nl = 0;
    for (int i = 0; i < W.ns; i++)
    {
      if (sa[i] <= 0) continue;
      float lx = W.sp[i].x - x0;
      if (lx < -3 || lx > TW + 3) continue;
      lsx[nl] = (int)floorf(lx + 0.5f);
      lsy[nl] = (int)floorf(W.sp[i].y + 0.5f);
      lk[nl] = i;
      nl++;
    }
    for (int i = 0; i < nl; i++) boxes[nbox++] = {(int16_t)lsx[i], (int16_t)lsy[i], 0, 0};
    for (int i = 0; i < W.nprev; i++)
    {
      int lx = W.prevX[i] - x0;
      if (lx < -3 || lx > TW + 3) continue;
      boxes[nbox++] = {(int16_t)lx, W.prevY[i], 0, 0};
    }
    // black out the boxes' part above pushTop
    for (int i = 0; i < nbox; i++)
    {
      int ya = boxes[i].y - 2, yb = boxes[i].y + 2;
      if (ya < 0) ya = 0;
      if (yb > pushTop - 1) yb = pushTop - 1;
      boxes[i].y0 = ya;
      boxes[i].y1 = yb;
      if (yb < ya) continue;
      int xa = boxes[i].x - 2, xb = boxes[i].x + 2;
      if (xa < 0) xa = 0;
      if (xb > TW - 1) xb = TW - 1;
      for (int y = ya; y <= yb; y++)
        for (int x = xa; x <= xb; x++) buf[y * TW + x] = 0;
    }
    // draw the current sparks
    for (int s = 0; s < nl; s++)
      for (int yy = -2; yy <= 2; yy++)
        for (int xx = -2; xx <= 2; xx++)
        {
          int px = lsx[s] + xx, py = lsy[s] + yy;
          if (px < 0 || px >= TW || py < 0 || py >= TH) continue;
          if (xx * xx + yy * yy >= 5) continue; // k <= 0
          // sum of all sparks covering this pixel
          float er = 0, eg = 0, eb = 0;
          for (int j = 0; j < nl; j++)
          {
            int dx = px - lsx[j], dy = py - lsy[j];
            if (dx < -2 || dx > 2 || dy < -2 || dy > 2) continue;
            float k = 1.0f - (dx * dx + dy * dy) * 0.2f;
            if (k <= 0) continue;
            k *= sa[lk[j]];
            float u = su[lk[j]];
            er += k;
            eg += k * mixf(0.25f, 0.85f, 1.0f - u);
            eb += k * 0.15f * (1.0f - u);
          }
          // base flame colour of the block under the pixel
          float r = 0, g = 0, b = 0;
          int by = py & ~1, bi = px >> 1;
          if (by >= ytop && (float)(TH - by) <= W.hlim[bi])
          {
            // recompute this block (rare: a few blocks per spark)
            int h = TH - by, cx = x0 + bi * 2;
            int gy = h / QS;
            float fy = (float)(h % QS) / QS;
            int gx = W.qx[bi];
            float q0 = W.qg[gy][gx] + (W.qg[gy + 1][gx] - W.qg[gy][gx]) * fy;
            float q1 = W.qg[gy][gx + 1] + (W.qg[gy + 1][gx + 1] - W.qg[gy][gx + 1]) * fy;
            float q = q0 + (q1 - q0) * W.qf[bi];
            float xn = cx * 0.040f + q * 1.6f, y = h * 0.013f - W.tny;
            float n = (noise2(P, xn, y) * 0.5f + noise2(P, xn * 2.03f, y * 2.03f) * 0.25f +
                       noise2(P, xn * 4.1f, y * 4.1f) * 0.125f) * (1.0f / 0.875f);
            float v = 1.0f - (float)h * W.invH[bi] + (n - 0.5f) * 1.05f;
            blockColor(P, W.tcoal, v, by, cx, r, g, b);
          }
          buf[py * TW + px] = swp(shadePixel(r + er, g + eg, b + eb, px, py, level, night));
        }

    // copy the boxes out of the frame (they are pushed after the tube's DMA, from the next stage)
    W.ntiles = 0;
    {
      uint16_t off = 0;
      for (int i = 0; i < nbox; i++)
      {
        if (boxes[i].y1 < boxes[i].y0) continue;
        int xa = boxes[i].x - 2, xb = boxes[i].x + 2;
        if (xa < 0) xa = 0;
        if (xb > TW - 1) xb = TW - 1;
        if (xb < xa) continue;
        int bw = xb - xa + 1, bh = boxes[i].y1 - boxes[i].y0 + 1;
        W.tiles[W.ntiles++] = {(int16_t)xa, boxes[i].y0, (int16_t)bw, (int16_t)bh, off};
        for (int y = 0; y < bh; y++)
          memcpy(W.tpx + off + y * bw, buf + (boxes[i].y0 + y) * TW + xa, bw * 2);
        off += bw * bh;
        bytes += bw * bh * 2;
      }
    }
    if (pushTop < TH)
    {
      bytes += (TH - pushTop) * TW * 2;
      rows += TH - pushTop;
    }
    pendTop = pushTop;
    uint32_t pt4 = micros();
    phaseAdd(3, pt4 - pt3);
  }

  updateLeds(dt);
  W.frames++;
  W.bytes += bytes;
  W.rowsPushed += rows;
  W.blocks += blocks;
  W.stepUs += micros() - t_start;
  (void)time;
#ifdef PR1_SIMULATOR
  if (W.frames % 100 == 0)
  {
    Serial.printf("Fire: %u frames, avg %u bytes/frame (%u rows/tube), %u blocks/frame, %u noise/frame\n", (unsigned)W.frames,
                  (unsigned)(W.bytes / W.frames), (unsigned)(W.rowsPushed / W.frames / NUM_DIGITS),
                  (unsigned)(W.blocks / W.frames), (unsigned)(g_noise / W.frames));
  }
#endif
}
