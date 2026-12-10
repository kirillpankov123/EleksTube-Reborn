#ifndef ROCKET_EFFECT_H
#define ROCKET_EFFECT_H

/*
 * "Rocket" display effect, ported from the browser mockup (section "rocket").
 *
 * The rocket sits on tube 3 (index 2), nose to the right. Stars fly to the left in three parallax layers
 * (faster during a burn), asteroids come in from the right and the exhaust cools into smoke over the two
 * left tubes. The rocket flies straight sloped lines and only swerves when a rock comes along its line: the
 * path is planned 25 s ahead and every dodge has a rock scheduled for it, so no rock ever hits.
 *
 * Everything is computed analytically per pixel (no bitmaps): rocket = implicit shapes in the rocket's own
 * frame, rocks = lumpy polygons with radial light and craters, exhaust = additive soft splats. Only the
 * 8x8 tiles that changed (old and new bounding boxes of every object) are rendered, in strips of two rows
 * with float accumulation, through shadePixel() (the mockup's colour pipeline), and pushed as one address
 * window per run of tiles. The shared frame sprite's memory is used as the scratch bitmap.
 */

#include "DisplayEffect.h"

class RocketEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Rocket"; }
  // Backlight: exhaust light on the tubes under the flame and trail, plus the light of the guest, a satellite or a big bolide taking turns (see RocketEffect.cpp).
  bool drivesLeds() const override { return true; }
  float probe(int k) const override;
  void testCmd(int cmd, float a, float b) override;

protected:
  uint16_t stepMs() const override { return 40; } // 25 fps like the mockup; dt is measured, so speed stays right
  void onStart() override;
  void onStop() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  struct Mem; // all state, one block (~16 KB), allocated in onStart()
  Mem *m = nullptr;

  void drawFrame();
  struct Core;
  struct Job;
  void flushTube(uint8_t tube);
  void execRuns();
  static void coreJob(void *p);
  void renderRun(Core &k, uint8_t tube, int x0, int y0, int w, int h);
};

#endif
