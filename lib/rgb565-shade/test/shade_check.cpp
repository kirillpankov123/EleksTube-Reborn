// Host check: FastShade (integer/LUT) against the float reference (verbatim copy of DisplayEffect::shadePixel).
// Build and run:  c++ -O2 -std=c++17 -Isrc test/shade_check.cpp (in _lib/embedded/rgb565-shade) -o /tmp/shade_check && /tmp/shade_check
#include "FastShade.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static uint16_t ref(float r, float g, float b, int x, int y, uint8_t level, bool night_red)
{
  static const int8_t BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
  const float dz = (BAYER[((y & 3) << 2) | (x & 3)] + 0.5f) / 16.0f - 0.5f;
  auto q = [dz](float v, int maxv) {
    int i = (int)lroundf((v < 0 ? 0 : v > 1 ? 1 : v) * maxv + dz);
    return i < 0 ? 0 : i > maxv ? maxv : i;
  };
  uint32_t r5 = q(r, 31), g6 = q(g, 63), b5 = q(b, 31);
  if (night_red)
  {
    uint32_t y8 = ((r5 << 3) * 77 + (g6 << 2) * 150 + (b5 << 3) * 29) >> 8;
    r5 = y8 >> 3; g6 = 0; b5 = 0;
  }
  r5 = (r5 * level + 127) / 255;
  g6 = (g6 * level + 127) / 255;
  b5 = (b5 * level + 127) / 255;
  if (r5 <= 1 && g6 <= 2 && b5 <= 1)
    return 0;
  return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

int main()
{
  srand(1);
  long n = 0, diff = 0, big = 0, maxd = 0;
  const uint8_t levels[] = {255, 200, 128, 60, 20, 1};
  FastShade fs[2][6];
  for (int ni = 0; ni < 2; ni++)
    for (int li = 0; li < 6; li++) fs[ni][li].init(levels[li], ni);
  for (long it = 0; it < 4000000; it++)
  {
    auto rf = [] { int k = rand() % 8; return k == 0 ? -0.2f : k == 1 ? 1.3f : rand() / (float)RAND_MAX; };
    float r = rf(), g = rf(), b = rf();
    if (it % 5 == 0) { r *= 0.15f; g *= 0.15f; b *= 0.15f; }
    int x = rand() % 135, y = rand() % 240, ni = rand() & 1, li = rand() % 6;
    uint16_t a = ref(r, g, b, x, y, levels[li], ni), c = fs[ni][li].shade(r, g, b, x, y);
    n++;
    if (a != c)
    {
      diff++;
      int dr = abs(((a >> 11) & 31) - ((c >> 11) & 31)), dg = abs(((a >> 5) & 63) - ((c >> 5) & 63)), db = abs((a & 31) - (c & 31));
      int d = dr > dg ? dr : dg; d = d > db ? d : db;
      if (d > maxd) maxd = d;
      if (d > 1) { big++; if (big < 5) printf("big diff %04x vs %04x (%f %f %f) lvl %d night %d\n", a, c, r, g, b, levels[li], ni); }
    }
  }
  printf("%ld samples, %ld differ (%.4f%%), max channel diff %ld, >1 LSB: %ld\n", n, diff, 100.0 * diff / n, maxd, big);
  return big ? 1 : 0;
}
