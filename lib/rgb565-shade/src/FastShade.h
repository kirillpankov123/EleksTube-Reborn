#ifndef FAST_SHADE_H
#define FAST_SHADE_H

/*
 * Integer / LUT version of DisplayEffect::shadePixel (no Arduino dependencies, so tests/shade_check.cpp can
 * compare it with the float reference on the host).
 *
 * Pipeline (same as the float one): 4x4 Bayer dither -> RGB565 -> night tint -> level scale -> black cut
 * (r5<=1 && g6<=2 && b5<=1 -> 0). Differences to the float version: the colour is truncated to 1/256 of an
 * RGB565 step before dithering (at most 1 LSB difference, in practice almost never).
 *
 * Use: FastShade fs; fs.init(level, night); then per pixel either
 *   fs.shade(r, g, b, x, y)               float colour 0..1 (clamped here), or
 *   fs.shadeI(ir, ig, ib, x, y)           pre-scaled ints: ir = r * 31 * 256, ig = g * 63 * 256, ib = b * 31 * 256
 *                                         (use FastShade::R_ONE / G_ONE / B_ONE); values must be in 0..ONE.
 */

#include <stdint.h>

struct FastShade
{
  static const int R_ONE = 31 * 256, G_ONE = 63 * 256, B_ONE = 31 * 256;

  uint8_t lr[32], lg[64], lb[32]; // channel value after dither -> value after the level scale
  bool night = false;

  void init(uint8_t level, bool night_red)
  {
    night = night_red;
    for (int i = 0; i < 32; i++)
    {
      lr[i] = (uint8_t)((i * level + 127) / 255);
      lb[i] = lr[i];
    }
    for (int i = 0; i < 64; i++)
      lg[i] = (uint8_t)((i * level + 127) / 255);
  }

  // Bayer 4x4 dither plus the rounding half, in 1/256 steps: (B + 0.5) * 16 - 128 + 128 = 16 B + 8
  static inline int dither(int x, int y)
  {
    static const int16_t D[16] = {8, 136, 40, 168, 200, 72, 232, 104, 56, 184, 24, 152, 248, 120, 216, 88};
    return D[((y & 3) << 2) | (x & 3)];
  }

  inline uint16_t shadeI(int ir, int ig, int ib, int x, int y) const
  {
    const int d = dither(x, y);
    int r5 = (ir + d) >> 8, g6 = (ig + d) >> 8, b5 = (ib + d) >> 8;
    r5 = r5 < 0 ? 0 : r5 > 31 ? 31 : r5;
    g6 = g6 < 0 ? 0 : g6 > 63 ? 63 : g6;
    b5 = b5 < 0 ? 0 : b5 > 31 ? 31 : b5;
    uint32_t r, g, b;
    if (night)
    {
      uint32_t y8 = (((uint32_t)r5 << 3) * 77 + ((uint32_t)g6 << 2) * 150 + ((uint32_t)b5 << 3) * 29) >> 8;
      r = lr[y8 >> 3]; g = 0; b = 0;
    }
    else
    {
      r = lr[r5]; g = lg[g6]; b = lb[b5];
    }
    if (r <= 1 && g <= 2 && b <= 1)
      return 0;
    return (uint16_t)((r << 11) | (g << 5) | b);
  }

  inline uint16_t shade(float r, float g, float b, int x, int y) const
  {
    r = r < 0 ? 0 : r > 1 ? 1 : r;
    g = g < 0 ? 0 : g > 1 ? 1 : g;
    b = b < 0 ? 0 : b > 1 ? 1 : b;
    return shadeI((int)(r * (float)R_ONE), (int)(g * (float)G_ONE), (int)(b * (float)B_ONE), x, y);
  }
};

#endif
