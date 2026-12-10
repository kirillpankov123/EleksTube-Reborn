#ifndef LAVAEFFECT_H
#define LAVAEFFECT_H

/*
 * "Lava" - a lava lamp, one lamp per tube (port of the approved mockup, the browser mockup).
 * Every tube holds 3 wax drops (head + lagging tail = teardrop, neck out of the pool) and a wax pool at the
 * bottom. Coloured liquid (see the variants / colour schemes) lit by a cone from below, wax, anti-aliased edge, glass glint.
 *
 * Drawing by change detection, not by geometry: each step the whole colour model (field, pool, glow, lighting,
 * wobble, cone) is evaluated on a coarse grid of nodes every 2 px (drops far from a node row are skipped, the
 * rest of the row is plain liquid). A tube is cut into 8x8 tiles; a tile's hash is made of the quantised colours
 * of the 5x5 nodes covering it. Only tiles whose hash changed are shaded at full resolution (bilinear between
 * the nodes, then DisplayEffect::shadePixel) and pushed, in runs of neighbouring tiles. So no stale pixels are
 * possible. A full redraw (start, brightness / night change) marks all tiles changed. A time budget per step
 * skips the remaining tubes (they catch up next step).
 */

#include "DisplayEffect.h"

// (variants: see Items.h)
class LavaEffect : public DisplayEffect
{
public:
  static const char *const VARIANTS[]; // colour themes, see Items.h
  static const uint8_t NUM_VARIANTS;
  // wax, liquid, lit wax of variant v (0xRRGGBB, full brightness). Returns the count.
  static uint8_t variantSwatches(uint8_t v, uint32_t out[3]);
  const char *name() const override { return "Lava"; }
  // Backlight: the bigger and the higher the blobs of a lamp, the brighter its LED (see updateLeds()).
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return 20; }
  void onStart() override;
  void onStop() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  static const uint8_t DROPS = 3;
  static const uint32_t BUDGET_US = 45000; // stop starting new tubes after this long

  struct Drop
  {
    float hx, hy, tx, ty, r, vy, T, ph, heat;
  };
  struct Work; // shared tables and tile hashes (see .cpp)
  struct Ctx;  // scratch of one core (two of them in the frame memory)
  struct TubeJob
  {
    LavaEffect *self;
    Ctx *c;
    uint8_t t;
    bool full;
  };
  Ctx *c0 = nullptr, *c1 = nullptr, *ctxHeap = nullptr;

  Drop drops[NUM_DIGITS][DROPS];
  float lampPh[NUM_DIGITS];
  Work *w = nullptr;
  float simT = 0;
  uint32_t lastMs = 0;
  uint32_t frameNo = 0;
  uint8_t first = 0; // tube to start with in the next step
  bool needFull[NUM_DIGITS];

  void stepDrops(float dt);
  void updateLeds(float dt);
  float ledI[NUM_DIGITS];
  void updateTube(Ctx &c, uint8_t tube, bool full);
  void computeRow(Ctx &c, uint8_t tube, int j);
  static void runTube(void *p);
};

#endif
