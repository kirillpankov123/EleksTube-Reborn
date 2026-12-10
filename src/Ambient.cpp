#include "Ambient.h"
#include "Items.h"
#include <math.h>

uint8_t Ambient::ledIndex(uint8_t t)
{
  // Same rule as DisplayEffect::screenToDigit: the pixel numbers line up with the digit defines.
  return (HOURS_TENS > SECONDS_ONES) ? (HOURS_TENS - t) : (HOURS_TENS + t);
}

float Ambient::levelToLight(float p)
{
  if (p <= 0)
    return 0;
  if (p >= 1)
    return 1;
  return powf(p, 2.2f);
}

uint8_t Ambient::encode(float c, float light)
{
  if (c <= 0 || light <= 0)
    return 0;
  if (c > 1)
    c = 1;
  int v = (int)(c * light * 255.0f + 0.5f);
  if (v == 0 && c > 0.004f)
    v = 1; // minimum step: a non-zero light never drops to 0
  return (uint8_t)v;
}

static float approach(float cur, float target, float a)
{
  float d = target - cur;
  if (fabsf(d) < 0.004f)
    return target; // snap, so the fade really ends (and off is exactly 0)
  return cur + d * a;
}

bool Ambient::update(uint32_t now, DisplayEffect *item, uint8_t mode, uint8_t idx, uint8_t variant, uint8_t level_pct,
                     bool on)
{
  // Target frame.
  float tgt[N][3];
  bool paints = item != nullptr && item->drivesLeds();
  if (paints)
  {
    const DisplayEffect::LedFrame &f = item->ledFrame();
    for (uint8_t t = 0; t < N; t++)
      for (uint8_t k = 0; k < 3; k++)
        tgt[t][k] = f.c[t][k];
  }
  else
  {
    uint32_t base = test_base_ >= 0 ? (uint32_t)test_base_ : itemBacklight(mode, idx, variant);
    for (uint8_t t = 0; t < N; t++)
    {
      tgt[t][0] = ((base >> 16) & 0xFF) / 255.0f;
      tgt[t][1] = ((base >> 8) & 0xFF) / 255.0f;
      tgt[t][2] = (base & 0xFF) / 255.0f;
    }
  }
  float lvl_t = on ? (level_pct > 100 ? 1.0f : level_pct / 100.0f) : 0.0f;

  // Smoothing: exponential, time constant 100 ms (~95 % after 300 ms).
  float a = 1.0f;
  if (inited_)
  {
    uint32_t dt = now - last_ms_;
    a = dt >= 1000 ? 1.0f : 1.0f - expf(-(float)dt / 100.0f);
  }
  last_ms_ = now;
  inited_ = true;
  level_ = approach(level_, lvl_t, a);
  float light = levelToLight(level_);

  uint8_t nxt[N][3];
  for (uint8_t t = 0; t < N; t++)
    for (uint8_t k = 0; k < 3; k++)
    {
      col_[t][k] = paints ? tgt[t][k] : approach(col_[t][k], tgt[t][k], a);
      nxt[t][k] = encode(col_[t][k], light);
    }
  bool changed = false;
  for (uint8_t t = 0; t < N; t++)
    for (uint8_t k = 0; k < 3; k++)
    {
      changed |= nxt[t][k] != out_[t][k];
      out_[t][k] = nxt[t][k];
    }
  return changed;
}
