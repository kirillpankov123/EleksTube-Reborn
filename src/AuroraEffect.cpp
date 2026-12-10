#pragma GCC optimize("O2", "reciprocal-math", "no-math-errno") // float-heavy; project default is -Os
#include "AuroraEffect.h"
#include "FastShade.h"
#include "FrameSprite.h"
#include "Parallel.h"
#include <math.h>
#include <string.h>

static const int TW = 135, TH = 240;
static const int NC = 68;                 // node columns: x = 2 c, c = 0 .. 67 (x = 134 is the last pixel)
static const int TCOLS = 17, TROWS = 30;  // 8x8 tiles
static const int NL = 3;                  // curtains
static const int DOWN = 38;               // a curtain fades out this many px below its lower edge
static const int NSTAR = 190;
static const int TONE_N = 1024, TONE_S = 256; // tone map table: input 0..4 in 1/256 steps
static const int STAR_Q = 12;             // twinkle levels

static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline float smoothf(float a, float b, float x)
{
  float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
static float frand(float a, float b) { return a + (b - a) * (random(0, 10000) / 10000.0f); }

// ---------------------------------------------------------------- noise (as in the mockup)
static uint8_t gP[256];
static inline float fade(float t) { return t * t * t * (t * (t * 6 - 15) + 10); }
static float noise1(float x)
{
  int i = (int)floorf(x);
  float f = x - i, a = gP[i & 255] * (1.0f / 255.0f), b = gP[(i + 1) & 255] * (1.0f / 255.0f);
  return a + (b - a) * fade(f);
}

// ---------------------------------------------------------------- the three curtains (LAYERS of the mockup)
struct Layer
{
  float base, amp, h, f, sp, cb[3], ct[3], gain, seed;
};
static const Layer LAYERS[NL] = {
    {0.66f, 30, 130, 0.0042f, 0.07f, {0.12f, 1.0f, 0.38f}, {0.6f, 0.2f, 1.0f}, 1.0f, 3},
    {0.75f, 22, 95, 0.0066f, 0.10f, {0.0f, 0.95f, 0.78f}, {0.2f, 0.45f, 1.0f}, 0.8f, 11},
    {0.54f, 36, 105, 0.0033f, 0.05f, {0.7f, 0.2f, 1.0f}, {1.0f, 0.12f, 0.6f}, 0.62f, 21}};

struct ColP
{
  float e, h, invh, br; // lower edge y, height, 1/height, brightness (0 = layer absent here)
};

struct Star
{
  uint8_t x, y, big, r0, q, tb;
  float b, f, p;
};

// ---------------------------------------------------------------- memory
struct AuroraEffect::Ctx
{
  ColP cp[NL][NC];
  uint16_t nd[8][NC][3]; // tone mapped aurora colour at the nodes of one tile row, 0..65535
  uint16_t run[8 * TW];  // shaded pixels of one run, panel byte order
  uint32_t ovl[8 * TW];  // star overlay of one tile row: 0x00RRGGBB
};

struct AuroraEffect::Work
{
  float Iup[130];   // intensity above the lower edge by v = (edge - y) / height, 128 steps
  float Idn[41];    // intensity below the lower edge, exp(-d / 7)
  uint16_t tone[TONE_N];
  uint16_t sky[3][TH];   // sky gradient 0..65535
  uint8_t ridge[NUM_DIGITS][TW];
  uint8_t rmin[NUM_DIGITS][NC];
  uint8_t starStart[NUM_DIGITS + 1];
  Star star[NSTAR];
  uint16_t hash[NUM_DIGITS][TCOLS * TROWS];
#ifdef PR1_SIMULATOR
  uint32_t tiles, bytes, frames, tubes, uCols, uNodes, uHash, uShade, uPush;
#endif
};

void AuroraEffect::onStart()
{
  w = (Work *)malloc(sizeof(Work));
  if (!w)
    return;
  memset(w, 0, sizeof(Work));
#ifdef PR1_SIMULATOR
  Serial.printf("Aurora mem: Work %u B, Ctx %u B\n", (unsigned)sizeof(Work), (unsigned)sizeof(Ctx));
#endif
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
  // noise permutation
  uint8_t p[256];
  for (int i = 0; i < 256; i++)
    p[i] = i;
  for (int i = 255; i > 0; i--)
  {
    int j = random(0, i + 1);
    uint8_t t = p[i]; p[i] = p[j]; p[j] = t;
  }
  memcpy(gP, p, 256);
  // profile tables
  for (int i = 0; i < 129; i++)
  {
    float v = i / 128.0f;
    w->Iup[i] = powf(1.0f - v, 1.7f) * (1.0f + 0.9f * expf(-14.0f * v));
  }
  w->Iup[129] = 0;
  for (int i = 0; i < 41; i++)
    w->Idn[i] = expf(-i / 7.0f);
  for (int i = 0; i < TONE_N; i++)
    w->tone[i] = (uint16_t)((1.0f - expf(-1.2f * i / TONE_S)) * 65535.0f + 0.5f);
  for (int y = 0; y < TH; y++)
  {
    float k = y / (float)TH;
    w->sky[0][y] = (uint16_t)((0 + 4 * k) * 257);
    w->sky[1][y] = (uint16_t)((3 + 7 * k) * 257);
    w->sky[2][y] = (uint16_t)((10 + 10 * k) * 257);
  }
  // ridge: noise + pines, in world x, then cut into the tubes
  {
    const int CWW = CANVAS_W;
    float *rg = (float *)malloc(CWW * sizeof(float));
    if (rg)
    {
      for (int x = 0; x < CWW; x++)
        rg[x] = TH - 20 - 12 * noise1(x * 0.011f + 5) - 8 * noise1(x * 0.04f + 30);
      for (int k = 0; k < 90; k++)
      {
        float px = frand(0, CWW), h = frand(14, 34), ww = h * 0.28f;
        for (float dx = -ww; dx <= ww; dx += 1.0f)
        {
          int x = (int)floorf(px + dx + 0.5f);
          if (x < 0 || x >= CWW)
            continue;
          float v = TH - 18 - h * (1 - fabsf(dx) / ww) * (0.85f + 0.15f * sinf(dx * 1.7f));
          if (v < rg[x])
            rg[x] = v;
        }
      }
      for (int t = 0; t < NUM_DIGITS; t++)
      {
        for (int x = 0; x < TW; x++)
          w->ridge[t][x] = (uint8_t)clampf(rg[t * PITCH + x] + 0.5f, 0, 255);
        for (int c = 0; c < NC; c++)
        {
          int m = 255;
          for (int x = 2 * c - 2; x <= 2 * c + 2; x++)
          {
            int xx = x < 0 ? 0 : x > TW - 1 ? TW - 1 : x;
            if (w->ridge[t][xx] < m)
              m = w->ridge[t][xx];
          }
          w->rmin[t][c] = (uint8_t)m;
        }
      }
      free(rg);
    }
  }
  // stars (static positions; twinkle by quantised level), grouped by tube
  {
    int n = 0;
    for (int i = 0; i < NSTAR; i++)
    {
      float x = frand(0, CANVAS_W), y = frand(0, TH * 0.82f);
      Star &s = w->star[n];
      s.b = random(0, 100) < 8 ? 1.0f : frand(0.35f, 0.85f);
      s.f = frand(0.8f, 3);
      s.p = frand(0, 6.3f);
      s.big = random(0, 100) < 6;
      s.r0 = (uint8_t)(200 + (int)fmodf(s.p * 10, 55));
      s.q = 0;
      int tube = (int)x / PITCH, lx = (int)x - tube * PITCH;
      if (tube >= NUM_DIGITS || lx >= TW)
        continue; // fell into a gap: invisible
      s.x = (uint8_t)lx;
      s.y = (uint8_t)y;
      s.tb = (uint8_t)tube;
      n++;
    }
    for (int i = 1; i < n; i++) // insertion sort by tube
    {
      Star v = w->star[i];
      int j = i - 1;
      while (j >= 0 && w->star[j].tb > v.tb)
      {
        w->star[j + 1] = w->star[j];
        j--;
      }
      w->star[j + 1] = v;
    }
    for (int t = 0; t <= NUM_DIGITS; t++)
    {
      int k = 0;
      while (k < n && w->star[k].tb < t)
        k++;
      w->starStart[t] = k;
    }
  }
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
  {
    needFull[t] = true;
    tgt[t][0] = tgt[t][1] = tgt[t][2] = 0;
    ledS[t][0] = ledS[t][1] = ledS[t][2] = 0;
  }
  simT = 0;
  burstAge = 99;
  tBurst = 12;
  act = 0.8f;
  lastMs = millis();
  first = 0;
  clearLeds();
}

void AuroraEffect::onStop()
{
  free(w);
  w = nullptr;
  free(ctxHeap);
  ctxHeap = nullptr;
  c0 = c1 = nullptr;
}

void AuroraEffect::onBrightnessChanged()
{
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
    needFull[t] = true;
}

// ---------------------------------------------------------------- per node column parameters of the three curtains
void AuroraEffect::computeCols(Ctx &C, uint8_t tube)
{
  const float t = simT;
  const float x0 = (float)(tube * PITCH);
  for (int l = 0; l < NL; l++)
  {
    const Layer &L = LAYERS[l];
    for (int c = 0; c < NC; c++)
    {
      const float x = x0 + 2 * c;
      ColP &p = C.cp[l][c];
      const float pres = smoothf(0.28f, 0.62f, noise1(x * 0.0032f + t * 0.035f + L.seed * 5));
      if (pres < 0.004f)
      {
        p.br = 0;
        continue;
      }
      const float n1 = noise1(x * L.f + t * L.sp + L.seed), n2 = noise1(x * L.f * 2.3f - t * L.sp * 1.4f + L.seed * 2);
      p.e = L.base * TH + (n1 - 0.5f) * L.amp * 2 + (n2 - 0.5f) * L.amp * 0.6f + sinf(x * 0.006f + t * 0.12f + L.seed) * 10;
      const float rn = noise1(x * 0.07f + t * 0.25f + L.seed * 3);
      const float ray = fminf(1.0f, 0.35f + 0.65f * powf(rn, 1.6f) * 1.6f);
      p.h = L.h * (0.55f + 0.9f * noise1(x * 0.008f + t * 0.06f + L.seed * 7)) * (0.7f + 0.4f * act);
      p.invh = 1.0f / p.h;
      p.br = pres * ray * L.gain * act * (0.8f + 0.2f * sinf(t * 0.9f + x * 0.01f + L.seed));
    }
  }
}

// ---------------------------------------------------------------- aurora colour at the nodes of rows y0 .. y0 + 7
void AuroraEffect::evalRows(Ctx &C, int y0, uint32_t sum[3])
{
  const Work &W = *w;
  for (int c = 0; c < NC; c++)
  {
    float acc[8][3];
    memset(acc, 0, sizeof(acc));
    for (int l = 0; l < NL; l++)
    {
      const ColP &p = C.cp[l][c];
      if (p.br < 0.01f)
        continue;
      const Layer &L = LAYERS[l];
      const float e = p.e;
      int top = (int)floorf(e - p.h) + 1, bot = (int)floorf(e + DOWN);
      if (top < y0)
        top = y0;
      if (bot > y0 + 7)
        bot = y0 + 7;
      float dc[3] = {L.ct[0] - L.cb[0], L.ct[1] - L.cb[1], L.ct[2] - L.cb[2]};
      for (int y = top; y <= bot; y++)
      {
        float I, m;
        const float yf = (float)y;
        if (yf <= e)
        {
          float v = (e - yf) * p.invh, idx = v * 128.0f;
          int i = (int)idx;
          float f = idx - i;
          I = W.Iup[i] + (W.Iup[i + 1] - W.Iup[i]) * f;
          m = v * v * (3.0f - 2.0f * v);
        }
        else
        {
          float d = yf - e;
          int i = (int)d;
          float f = d - i;
          I = W.Idn[i] + (W.Idn[i + 1] - W.Idn[i]) * f;
          m = 0;
        }
        I *= p.br;
        float *a = acc[y - y0];
        a[0] += (L.cb[0] + dc[0] * m) * I;
        a[1] += (L.cb[1] + dc[1] * m) * I;
        a[2] += (L.cb[2] + dc[2] * m) * I;
      }
    }
    for (int r = 0; r < 8; r++)
      for (int k = 0; k < 3; k++)
      {
        int i = (int)(acc[r][k] * TONE_S);
        if (i >= TONE_N)
          i = TONE_N - 1;
        uint16_t v = W.tone[i];
        C.nd[r][c][k] = v;
        sum[k] += v;
      }
  }
}

static inline void addOv(uint32_t &o, int r, int g, int b)
{
  int R = ((o >> 16) & 255) + r, G = ((o >> 8) & 255) + g, B = (o & 255) + b;
  if (R > 255) R = 255;
  if (G > 255) G = 255;
  if (B > 255) B = 255;
  o = ((uint32_t)R << 16) | ((uint32_t)G << 8) | (uint32_t)B;
}

// ---------------------------------------------------------------- one tube: nodes -> tile hashes -> changed tiles
void AuroraEffect::updateTube(Ctx &C, uint8_t t, bool full)
{
  Work &W = *w;
  FastShade fs;
  fs.init(brightness(), nightRed());
  uint32_t u0 = micros();
  computeCols(C, t);
  phaseAdd(0, micros() - u0);
  uint32_t sum[3] = {0, 0, 0};
  uint32_t un = 0, uh = 0, us = 0, uu;
  const Star *st = W.star + W.starStart[t], *stEnd = W.star + W.starStart[t + 1];
  uint16_t *hashes = W.hash[t];
  const uint8_t *rid = W.ridge[t], *rmin = W.rmin[t];
  for (int ty = 0; ty < TROWS; ty++)
  {
    const int y0 = ty * 8;
    uu = micros();
    evalRows(C, y0, sum);
    uint32_t uu2 = micros();
    un += uu2 - uu;
    // overlay: stars (plus shape for the big ones)
    bool ov = false;
    auto lazyClear = [&]() {
      if (!ov)
      {
        memset(C.ovl, 0, sizeof(C.ovl));
        ov = true;
      }
    };
    for (const Star *s = st; s != stEnd; ++s)
    {
      if (!s->q || s->y + 1 < y0 || s->y - 1 > y0 + 7)
        continue;
      const int q = s->q, r = s->r0 * q / STAR_Q, g = 215 * q / STAR_Q, b = 255 * q / STAR_Q;
      auto put = [&](int x, int y) {
        if (x < 0 || x >= TW || y < y0 || y > y0 + 7)
          return;
        lazyClear();
        addOv(C.ovl[(y - y0) * TW + x], r, g, b);
      };
      put(s->x, s->y);
      if (s->big)
      {
        put(s->x - 1, s->y); put(s->x + 1, s->y); put(s->x, s->y - 1); put(s->x, s->y + 1);
      }
    }
    // tile hashes
    bool ch[TCOLS];
    bool any = false;
    for (int tx = 0; tx < TCOLS; tx++)
    {
      uint32_t h = 2166136261u;
      const int cA = 4 * tx, cB = 4 * tx + 4 < NC - 1 ? 4 * tx + 4 : NC - 1;
      for (int r = 0; r < 8; r++)
      {
        const int y = y0 + r;
        for (int c = cA; c <= cB; c++)
        {
          uint32_t q = 0;
          if (y < rmin[c])
          {
            const uint16_t *n = C.nd[r][c];
            q = ((uint32_t)(n[0] >> 11) << 11) | ((uint32_t)(n[1] >> 10) << 5) | (n[2] >> 11);
          }
          h = (h ^ q) * 16777619u;
        }
      }
      bool nz = false;
      if (ov)
      {
        const int xa = tx * 8, xb = xa + 8 > TW ? TW : xa + 8;
        for (int r = 0; r < 8; r++)
          for (int x = xa; x < xb; x++)
          {
            uint32_t o = C.ovl[r * TW + x];
            if (o)
            {
              nz = true;
              h = (h ^ o) * 16777619u;
            }
          }
      }
      uint16_t h16 = (uint16_t)(((h ^ (h >> 16)) & 0x7FFF) | (nz ? 0x8000 : 0));
      ch[tx] = full || h16 != hashes[ty * TCOLS + tx];
      hashes[ty * TCOLS + tx] = h16;
      any |= ch[tx];
    }
    uh += micros() - uu2;
    if (!any)
      continue;
    for (int tx = 0; tx < TCOLS;)
    {
      if (!ch[tx]) { tx++; continue; }
      int e = tx;
      while (e < TCOLS && ch[e]) e++;
      uint32_t uu3 = micros();
      const int x0 = tx * 8, x1 = e * 8 > TW ? TW : e * 8, rw = x1 - x0;
      for (int r = 0; r < 8; r++)
      {
        const int y = y0 + r;
        const uint16_t *nrow = &C.nd[r][0][0];
        const int sr = W.sky[0][y], sg = W.sky[1][y], sb = W.sky[2][y];
        uint16_t *out = C.run + r * rw;
        for (int x = x0; x < x1; x++)
        {
          uint16_t px;
          if (y >= rid[x])
            px = 0; // the ridge is black
          else
          {
            const uint16_t *a = nrow + 3 * (x >> 1);
            int cr, cg, cb;
            if (x & 1)
            {
              cr = (a[0] + a[3]) >> 1; cg = (a[1] + a[4]) >> 1; cb = (a[2] + a[5]) >> 1;
            }
            else
            {
              cr = a[0]; cg = a[1]; cb = a[2];
            }
            cr += sr; cg += sg; cb += sb;
            if (ov)
            {
              uint32_t o = C.ovl[r * TW + x];
              if (o)
              {
                cr += ((o >> 16) & 255) << 8; cg += ((o >> 8) & 255) << 8; cb += (o & 255) << 8;
              }
            }
            if (cr > 65535) cr = 65535;
            if (cg > 65535) cg = 65535;
            if (cb > 65535) cb = 65535;
            px = fs.shadeI((cr * 31) >> 8, (cg * 63) >> 8, (cb * 31) >> 8, x, y);
          }
          out[x - x0] = (uint16_t)((px >> 8) | (px << 8));
        }
      }
      uint32_t up = micros();
      us += up - uu3;
      {
        par::Lock lk; // one core at a time on the SPI bus and the chip select
        const bool sw = tfts->getSwapBytes();
        tfts->setSwapBytes(false);
        selectScreen(t);
        tfts->pushImage(x0, y0, rw, 8, C.run);
        tfts->setSwapBytes(sw);
      }
      phaseAdd(PH_PUSH, micros() - up);
#ifdef PR1_SIMULATOR
      W.tiles += e - tx;
      W.bytes += (uint32_t)rw * 16;
#endif
      tx = e;
    }
  }
#ifdef PR1_SIMULATOR
  W.uCols += 0; W.uNodes += un; W.uHash += uh; W.uShade += us;
#endif
  phaseAdd(1, un);
  phaseAdd(2, uh);
  phaseAdd(3, us);
  // LED target: mean aurora colour over the tube, hue kept, level through a soft knee
  {
    const float cnt = 65535.0f * NC * TH;
    float av[3] = {sum[0] / cnt, sum[1] / cnt, sum[2] / cnt};
    float m = fmaxf(av[0], fmaxf(av[1], av[2]));
    if (m < 0.004f)
      tgt[t][0] = tgt[t][1] = tgt[t][2] = 0;
    else
    {
      float lvl = 1.0f - expf(-5.5f * m), k = lvl / m;
      tgt[t][0] = av[0] * k; tgt[t][1] = av[1] * k; tgt[t][2] = av[2] * k;
    }
  }
}

void AuroraEffect::runTube(void *p)
{
  TubeJob *j = (TubeJob *)p;
  j->self->updateTube(*j->c, j->t, j->full);
}

void AuroraEffect::step()
{
  if (!w)
    return;
  phaseName(0, "cols"); phaseName(1, "node rows"); phaseName(2, "tile hashes"); phaseName(3, "shade runs");
  uint32_t t0 = micros();
  float dt = (t0 / 1000 - lastMs) * 0.001f;
  lastMs = t0 / 1000;
  if (dt > 0.2f)
    dt = 0.2f;
  dt *= speedPct() / 100.0f;
  simT += dt;
  // substorm every 26..42 s; activity
  burstAge += dt;
  tBurst -= dt;
  if (tBurst < 0)
  {
    burstAge = 0;
    tBurst = frand(26, 42);
  }
  act = 0.82f + 0.12f * sinf(simT * 0.11f) + 0.7f * powf(fmaxf(0.0f, sinf(3.14159265f * clampf(burstAge / 9, 0, 1))), 1.5f);
  // star twinkle levels (a changed level dirties the tile through the overlay hash)
  for (int i = 0; i < w->starStart[NUM_DIGITS]; i++)
  {
    Star &s = w->star[i];
    float a = s.b * (0.65f + 0.35f * sinf(simT * s.f + s.p));
    s.q = (uint8_t)(a * STAR_Q + 0.5f);
  }
  // Tubes in turn, starting where the last step stopped; up to two full redraws (start, brightness) per step.
  int fullBudget = 2;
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
  phaseAdd(4, done * 1000);
  phaseName(4, "tubes done (1 ms = 1)");
  first = (first + (done ? done : 1)) % NUM_DIGITS;
  // LEDs: smoothed target, gentle breathing
  const float k = fminf(1.0f, dt * 3.0f);
  for (uint8_t i = 0; i < NUM_DIGITS; i++)
  {
    float c[3];
    const float br = 0.88f + 0.12f * sinf(simT * 0.9f + i * 0.8f);
    for (int j = 0; j < 3; j++)
    {
      ledS[i][j] += (tgt[i][j] - ledS[i][j]) * k;
      c[j] = ledS[i][j] * br;
    }
    setLed(i, c[0], c[1], c[2]);
  }
#ifdef PR1_SIMULATOR
  if (++w->frames % 100 == 0)
  {
    Serial.printf("Aurora: per step avg %u tiles pushed, %u SPI bytes (simT %.1f act %.2f led0 %.2f %.2f %.2f)\n", w->tiles / 100,
                  w->bytes / 100, simT, act, ledS[0][0], ledS[0][1], ledS[0][2]);
    Serial.printf("Aurora sim us/step: nodes %u hash %u shade %u\n", w->uNodes / 100, w->uHash / 100, w->uShade / 100);
    w->tiles = w->bytes = w->uNodes = w->uHash = w->uShade = 0;
  }
#endif
}
