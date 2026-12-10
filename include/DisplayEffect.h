#ifndef DISPLAY_EFFECT_H
#define DISPLAY_EFFECT_H

/*
 * Base class for full screen display effects (Matrix rain, Warp, Waves, Odometer clock, ...).
 *
 * The six displays are treated as one wide virtual canvas. Between two physical displays there is
 * an invisible gap of GAP_PX pixels, so motion that crosses from one tube to the next looks continuous:
 *
 *   screen 0 (leftmost) | gap | screen 1 | gap | ... | screen 5 (rightmost)
 *   canvas x: 0..134      135..215 216..350 ...  (GAP_PX = 81)
 *
 * An effect implements step() (called every stepMs()) and draws only what changed.
 * Colors must go through dim() so the screen brightness (menu / night dimming) is respected.
 */

#include <Arduino.h>
#include "GLOBAL_DEFINES.h"
#include "TFTs.h"


class DisplayEffect
{
public:
  virtual ~DisplayEffect() {}

  virtual const char *name() const = 0; // short label for the menu (max ~9 chars, font 4)

  void begin(TFTs *tfts_) { tfts = tfts_; }
  void start();
  void stop();
  bool isActive() const { return active; }
  // Variant (colour theme) of the item, 0..itemVariantCount()-1 (Items.h). Set before start(); the app restarts the
  // item to change it. Items with variants read variant() in onStart() / onPalette().
  void setVariant(uint8_t v) { variant_ = v; }
  uint8_t variant() const { return variant_; }
  void loop(); // call every main loop; runs step() when it is due
  // ---- Backlight LEDs (6 x RGB, one facing backwards behind each display) ----
  // An item that wants to drive the LEDs overrides drivesLeds() (-> true) and paints them from step() (or onStart):
  // setLed(tube, r, g, b) with 0..1 per channel, tube 0 = leftmost; clearLeds() = all dark. The app multiplies the
  // frame by the master level (day / night, on / off) and crossfades; the item paints colours only, never brightness
  // levels of its own choosing beyond the colour itself. Items that do not paint get a static colour from
  // itemBacklight(mode, idx, variant) (Items.h).
  static const uint8_t NUM_LEDS = 6;
  struct LedFrame
  {
    float c[6][3];
  };
  virtual bool drivesLeds() const { return false; }
  const LedFrame &ledFrame() const { return leds_; }
  // Test hook (simulator tests only): an item-specific probe value, k = 0.. ; Rocket: k=0 canvas x of the guest (-1e9 = none), k=1 its kind (0 bolide, 1 satellite), k=2 live drawing pieces.
  virtual float probe(int k) const { (void)k; return -1e9f; }
  // Test hook (simulator tests only). Rocket: cmd 1 = send a guest now (a = kind, b = y), cmd 2 = freeze it at canvas x = a, beacon lit.
  virtual void testCmd(int cmd, float a, float b) { (void)cmd; (void)a; (void)b; }

  // Frame statistics of the running effect (for the crash report page): average step time and frame rate.
  struct Stats
  {
    const char *name;
    uint32_t step_us_avg; // exponential average of step() duration
    uint32_t frame_us_avg; // exponential average of the time between two steps
    uint32_t frames;
    // phase profile (averages, us per step): index PH_PUSH is the SPI push, others are named by the effect
    uint32_t ph_us_avg[8];
    const char *ph_name[8];
  };
  static Stats stats;
  static const int PH_PUSH = 7;
  static uint32_t ph_cur[8]; // accumulated during the running step
  static void phaseAdd(int i, uint32_t us) { ph_cur[i] += us; }
  static void phaseName(int i, const char *n) { stats.ph_name[i] = n; }

  // Canvas geometry
  static const int16_t SCREEN_W = 135;
  static const int16_t SCREEN_H = 240;
  // Physical gap between two tubes, measured on the real clock (16.11.2026): active area 14.9 mm wide
  // (= 135 px, 0.11 mm/px), gap between active areas ~14.8 mm, tube pitch ~30 mm -> one screen width.
  // The preview / sandbox draws the tubes with this gap (sim_gap), so it looks like the clock.
  static const int16_t GAP_PHYS_PX = 135;
  // Gap used by the effects' virtual canvas. Smaller than the physical one on purpose: the eye
  // "shortens" the path across a dark gap, so a full-size gap makes lines look broken. Tune GAP_PCT.
  static const int16_t GAP_PCT = 60;
  static const int16_t GAP_PX = GAP_PHYS_PX * GAP_PCT / 100; // 81
  static const int16_t PITCH = SCREEN_W + GAP_PX;
  static const int16_t CANVAS_W = NUM_DIGITS * SCREEN_W + (NUM_DIGITS - 1) * GAP_PX;
  static const int16_t CANVAS_H = SCREEN_H;

  // RGB565 helpers
  static uint16_t scaleColor(uint16_t rgb565, uint8_t level255); // level 255 = unchanged
  static uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }

protected:
  TFTs *tfts = nullptr;

  void setLed(uint8_t tube, float r, float g, float b)
  {
    if (tube >= NUM_LEDS)
      return;
    leds_.c[tube][0] = r < 0 ? 0 : (r > 1 ? 1 : r);
    leds_.c[tube][1] = g < 0 ? 0 : (g > 1 ? 1 : g);
    leds_.c[tube][2] = b < 0 ? 0 : (b > 1 ? 1 : b);
  }
  void clearLeds()
  {
    for (uint8_t t = 0; t < NUM_LEDS; t++)
      leds_.c[t][0] = leds_.c[t][1] = leds_.c[t][2] = 0;
  }

  virtual uint16_t stepMs() const = 0;    // animation tick
  // Effect speed in % (25..300, UiState::effect_speed, set from the web remote). Effects scale their motion per
  // step by it; an effect that only draws a little per step may shorten its tick instead (MatrixRain).
  static uint16_t speedPct();
  virtual void onStart() {}               // screens are already black when this is called
  virtual void onStop() {}                // free buffers here
  virtual void onBrightnessChanged() {}   // screen brightness (day/night level) or night red mode changed while running
  virtual void step() = 0;                // draw one animation step

  // Screen brightness 0..255 (the night level inside the night window, with or without night red).
  uint8_t brightness() const;
  // Final color for drawing: night red tint (if active) + screen brightness. ALWAYS draw through these.
  uint16_t dim(uint16_t rgb565) const { return scaleColor(tint(rgb565), brightness()); }
  // Float colour (0..1 per channel) -> final RGB565 for pixel (x, y), exactly like the browser mockups
  // (the browser mockup, put()): 4x4 ordered dither into RGB565, night tint, screen brightness, and
  // anything left at 1-2 LSB becomes true black (these panels glow visibly at such values). Pass the brightness
  // once per frame (brightness()) to keep the per-pixel cost low.
  static uint16_t shadePixel(float r, float g, float b, int x, int y, uint8_t level, bool night_red);
  // Same, with an extra level 0..255 on top (e.g. glow layers at 45 %: dimLevel(c, 115)).
  uint16_t dimLevel(uint16_t rgb565, uint8_t level) const
  {
    return scaleColor(tint(rgb565), (uint16_t)brightness() * level / 255);
  }
  // Night red mode: every color becomes red with the same perceived brightness.
  bool nightRed() const;
  uint16_t tint(uint16_t rgb565) const { return nightRed() ? toNightRed(rgb565) : rgb565; }
  static uint16_t toNightRed(uint16_t rgb565);
  static uint8_t lumaOf(uint16_t rgb565); // luma 0..255 (very dark lifted to 24), the value toNightRed shows as red

  // Select one physical display for drawing (screen 0 = leftmost tube).
  void selectScreen(uint8_t screen);
  // Clear all six displays at once (and forget the cached screen selection).
  void clearAllScreens();
  // Call after touching tfts->chip_select directly, so the next selectScreen() really switches.
  void invalidateScreenCache() { selected_screen = -1; }
  // Map a canvas x to (screen, local x). Returns false if x is in a gap or outside the canvas.
  static bool canvasToScreen(int16_t cx, uint8_t &screen, int16_t &lx);
  uint8_t screenToDigit(uint8_t screen) const;

private:
  LedFrame leds_ = {};
  bool active = false;
  uint8_t variant_ = 0;
  uint32_t last_step_ms = 0;
  uint8_t last_brightness = 0;
  bool last_night_red = false;
  int8_t selected_screen = -1;
};

#endif // DISPLAY_EFFECT_H
