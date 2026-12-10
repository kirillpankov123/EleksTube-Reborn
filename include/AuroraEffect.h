#ifndef AURORAEFFECT_H
#define AURORAEFFECT_H

/*
 * "Aurora" - northern lights over a star field and a black ridge of pines, one world across the six tubes
 * (port of the approved mockup, the browser mockup, section AUR). It drives the six backlight LEDs.
 *
 * Model (as in the mockup): three curtains (green -> violet, teal -> blue, violet -> crimson). A curtain is a wavy
 * lower edge over the world x, a height, and rays (narrow bright stripes that slide sideways); the presence noise lets
 * it leave one tube and appear on another. A substorm every ~30 s brightens and lifts everything. Each LED = mean
 * aurora colour over its tube (hue kept, soft knee) with gentle breathing. (The meteor streak was removed.)
 *
 * Drawing by change detection (like Lava): the aurora colour (all three curtains, tone mapped) is evaluated on nodes
 * every 2 px in x and every pixel row in y, only inside the curtain's span (lower edge - height .. edge + 38 px), by
 * lookup tables for the vertical profile. A tube is cut into 8x8 tiles; a tile's hash is made of the quantised node
 * colours (+ the star overlay of the tile). Only tiles whose hash changed are shaded at full resolution
 * (x interpolated between the nodes, sky gradient, stars, ridge, FastShade) and pushed in runs. Stars and the
 * ridge are static data (twinkle = quantised levels, a changed level dirties its tile). A time budget per step skips
 * the remaining tubes, they catch up in the next step; two tubes at a time, one per core (par::run2).
 */

#include "DisplayEffect.h"

class AuroraEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Aurora"; }
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return 20; }
  void onStart() override;
  void onStop() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  static const uint32_t BUDGET_US = 45000; // stop starting new tubes after this long

  struct Work; // tables, stars, ridge, tile hashes (see .cpp)
  struct Ctx;  // scratch of one core
  struct TubeJob
  {
    AuroraEffect *self;
    Ctx *c;
    uint8_t t;
    bool full;
  };
  Ctx *c0 = nullptr, *c1 = nullptr, *ctxHeap = nullptr;
  Work *w = nullptr;

  float simT = 0, burstAge = 99, tBurst = 12, act = 0.8f;
  float tgt[NUM_DIGITS][3];
  float ledS[NUM_DIGITS][3];
  uint32_t lastMs = 0;
  uint8_t first = 0; // tube to start with in the next step
  bool needFull[NUM_DIGITS];

  void computeCols(Ctx &c, uint8_t tube);
  void evalRows(Ctx &c, int y0, uint32_t sum[3]);
  void updateTube(Ctx &c, uint8_t tube, bool full);
  static void runTube(void *p);
};

#endif // AURORAEFFECT_H
