#ifndef JELLY_EFFECT_H
#define JELLY_EFFECT_H

/*
 * Motion: every medusa pulses (contraction = the bell squeezes and thrusts, then a long glide with exponential
 * slow-down while the bell reopens); the heading turns smoothly towards a target point in a target tube. Targets are
 * spread evenly over the six tubes (least occupied tube first), medusae push each other apart softly, tentacles trail
 * the body history. Blooms rise softly, the ring decelerates (ease-out) and fades.
 *
 * "Jelly" display effect (deep water, luminous medusae) with backlight LEDs. Port of the DEEP scene of
 * the browser mockup.
 *
 * Medusae drift over all six tubes as one continuous world: a bell (dome with ribs, bright rim, inner ring, a short
 * scalloped skirt), 7 trailing tentacles and 3 short oral arms; they move by pulses (fast contraction thrusts up,
 * slow settle). Plankton specks drift around and light up in a medusa's colour when it is near. Every medusa also
 * has a faint round halo. When two or more medusae meet over one tube (and every 22-38 s a small school of three is
 * released), a "bloom" happens: a ring of light runs across the screen, plankton on the ring flares, the medusae
 * flare and the LED flashes the mixed colour.
 *
 * LEDs: the colour of tube i is the sum of the medusae colours weighted by the distance to the centre of that screen
 * (max in the middle, none beyond ~1.5 screens; a medusa in the gap lights both neighbours weakly) plus the bloom.
 *
 * Rendering follows RocketEffect / SnowEffect: 8x8 dirty tiles per tube, merged into runs, each run composited
 * additively in 11 bit per channel in the frame sprite's memory, shaded with FastShade and pushed; the runs are shared
 * between both cores. The big faint halos are snapped (position / alpha) so they are repainted only a few times a
 * second, the bodies (bell + tentacles, one box per medusa) every step.
 */

#include "DisplayEffect.h"

class JellyEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Jelly"; }
  bool drivesLeds() const override { return true; }
  // Test hook: k = 0..13 x, 14..27 y, 28..41 vx, 42..55 vy of medusa k (-1e9 = not alive); 100 = live blooms;
  // 900 freeze / 901 unfreeze the animation (dt = 0), 902 repaint everything at the next step.
  float probe(int k) const override;

protected:
  uint16_t stepMs() const override { return 50; } // slow, smooth motion: 20 fps is enough, the bigger bodies repaint more pixels
  void onStart() override;
  void onStop() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  struct Mem; // all state, one block (~15 KB), allocated in onStart()
  Mem *m = nullptr;

  struct Core;
  struct Job;
  void drawFrame();
  void flushTube(uint8_t tube);
  void execRuns();
  static void coreJob(void *p);
  void renderRun(Core &k, uint8_t tube, int x0, int y0, int w, int h);
};

#endif // JELLY_EFFECT_H
