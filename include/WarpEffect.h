#ifndef WARP_EFFECT_H
#define WARP_EFFECT_H

/*
 * "Hyperspace" starfield warp.
 * Stars fly outward from the center of the whole 6-screen canvas with a perspective projection:
 * every star has a fixed (x, y) and a depth z that shrinks each step, so its projected position
 * center + (x, y) * FOCAL / z accelerates towards the edges. Close stars are brighter, bigger and
 * draw a short streak from their previous position.
 *
 * Drawing is incremental: per star the exact rectangle / line drawn in the previous step is
 * remembered and erased with black before the new one is drawn. The work is grouped by screen,
 * so the chip select (I2C expander on some boards) is switched at most six times per step.
 * Integer math only, no dynamic allocation.
 */

#include "DisplayEffect.h"

class WarpEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Warp"; }
  // Backlight: faint cool white, stronger when big (near) stars are on the tube.
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return 33; }
  void onStart() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  static const uint8_t NUM_STARS = 140;
  static const uint8_t COLOR_LEVELS = 16;

  // Projection: canvas offset = coordinate * FOCAL / z
  static const int16_t FOCAL = 128;
  static const int16_t Z_MAX = 1024; // spawn depth
  static const int16_t Z_MIN = 8;    // respawn when a star gets closer than this
  static const int16_t X_RANGE = 1800; // star x in -X_RANGE..X_RANGE (at Z_MAX: +-225 px)
  static const int16_t Y_RANGE = 390;  // same aspect ratio as the canvas half size (555 x 120)
  static const uint8_t SPEED_MIN = 10; // z decrease per step
  static const uint8_t SPEED_MAX = 20;
  static const int16_t STREAK_MIN = 3;  // projected movement (px) from which a streak is drawn
  static const int16_t STREAK_MAX = 28; // streaks longer than this are shortened
  static const int16_t CENTER_X = CANVAS_W / 2;
  static const int16_t CENTER_Y = CANVAS_H / 2;

  struct Star
  {
    int16_t x, y;      // position in star space
    uint16_t z;        // depth
    uint8_t speed;     // z decrease per step
    bool has_prev;     // psx/psy valid (star was on the canvas last step)
    int16_t psx, psy;  // previous projected canvas position
  };

  // What was (or will be) drawn for one star, in local screen coordinates
  struct DrawRec
  {
    int8_t screen;          // -1 = nothing drawn
    uint8_t rx, ry, w, h;   // head rectangle (already clipped)
    bool line;              // streak present
    uint8_t x0, y0, x1, y1; // streak end points
    uint16_t color;         // dimmed color (only used for drawing)
  };

  Star stars[NUM_STARS];
  DrawRec recs[2][NUM_STARS]; // [cur] = drawn last step, [cur ^ 1] = to draw now
  uint8_t cur = 0;
  float led_i[NUM_DIGITS] = {};
  uint16_t colors[COLOR_LEVELS]; // white-blue by depth level, already dimmed

  void buildColors();
  void spawnStar(Star &s, bool initial);
  static bool project(const Star &s, int16_t &sx, int16_t &sy);
  void buildRecord(const Star &s, int16_t sx, int16_t sy, DrawRec &r) const;
  static bool sameGeometry(const DrawRec &a, const DrawRec &b);
};

#endif // WARP_EFFECT_H
