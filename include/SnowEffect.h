#ifndef SNOW_EFFECT_H
#define SNOW_EFFECT_H

/*
 * "Snow" display effect (New Year screensaver): a slow snowfall over all six tubes as one continuous world.
 *
 * Flakes live at different depths: far ones are dim, bluish, slow soft dots or tiny 6-ray stars, near ones are big,
 * bright, faster and tumble slowly. The shapes of the medium and large flakes are generated at start by a small
 * recursive grower: one dendrite arm (a stem with side branches at +-60 degrees, whose own branches shrink with
 * recursion depth, optional hexagonal plate / ring in the middle and forked tips), copied six times at 60 degrees,
 * rasterised 4x supersampled into an 8 bit alpha mask. At draw time every flake samples its mask bilinearly (sub
 * pixel position, rotation), so slow motion is smooth. A global wind gust sometimes pushes everything to one side
 * (near flakes more: parallax). Nothing piles up: a flake leaving the bottom comes back at the top.
 *
 * Rendering follows RocketEffect: 8x8 dirty tiles per tube (old and new box of each flake), merged into runs, each run
 * composited into a (luma, tint) strip in the frame sprite's memory, shaded with FastShade and pushed; the runs are
 * shared between both cores.
 */

#include "DisplayEffect.h"

class SnowEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Snow"; }
  // Backlight: very faint cold blue, a little brighter during a wind gust.
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return 40; }
  void onStart() override;
  void onStop() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  struct Mem; // all state, one block (~16 KB), allocated in onStart()
  Mem *m = nullptr;

  struct Core;
  struct Job;
  void drawFrame();
  void flushTube(uint8_t tube);
  void execRuns();
  static void coreJob(void *p);
  void renderRun(Core &k, uint8_t tube, int x0, int y0, int w, int h);
};

#endif
