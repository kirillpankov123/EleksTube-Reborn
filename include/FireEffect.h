#ifndef FIREEFFECT_H
#define FIREEFFECT_H

/*
 * "Fire" effect (campfire), a port of the approved browser mockup (the browser mockup, campfire).
 *
 * Model: heat v(x, h) = 1 - h / H(x) + (n - 0.5) * 1.05, where n is domain-warped value noise stretched vertically
 * (tongues) and H(x) a slow per-column strength (tongues of different heights, dark gaps). The whole strip is one
 * canvas (gaps included). Heat is computed per 2x2 block; v -> body (crisp edge) * palette + faint red glow + coal bed.
 * Sparks are born softly, cool from yellow to red and fade out; they are added in float before quantising.
 *
 * Device cost control:
 *  - per tube only the rows where flames can be are computed (per-column height limit from H(x));
 *  - only rows from the first lit row (this frame or last) down to the bottom are pushed to the tube;
 *  - the low-frequency warp noise q is evaluated on a 6 px grid and interpolated;
 *  - sparks above the pushed band are drawn as tiny boxes, their previous boxes are erased.
 * Work memory (~7 KB) is allocated in onStart() and freed in onStop().
 */

#include "DisplayEffect.h"

class FireEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Fire"; }
  // Backlight: per tube from the flame energy on its screen (heat of the lower part), see FireEffect::updateLeds().
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return 30; } // a frame takes longer than this on the clock: runs back to back
  void onStart() override;
  void onStop() override;
  void step() override;

private:
  struct Work; // all buffers, see FireEffect.cpp
  Work *w = nullptr;
  uint32_t last_ms = 0;
  void updateLeds(float dt);
};

#endif
