#ifndef UI_STATE_H
#define UI_STATE_H

/*
 * Persistent state of the custom UI (separate NVS namespace "pr1ui", the stock StoredConfig is not touched):
 * which mode is shown (clock faces or effects), the selected item of each mode and the content of the
 * two side tubes of the clock face.
 */

#include <Arduino.h>

enum UiMode : uint8_t
{
  UI_MODE_FACES = 0,
  UI_MODE_EFFECTS = 1,
};

// Content of a side tube (leftmost / rightmost display) of the clock face.
enum InfoKind : uint8_t
{
  INFO_OFF = 0,
  INFO_DATE,     // day of month + month
  INFO_WEEKDAY,  // weekday, letters stacked vertically
  INFO_SECONDS,  // calm progress bar that grows during the minute
  INFO_WEEKLIST, // all seven days listed (Monday first), today highlighted, Saturday/Sunday set apart
  INFO_CALENDAR, // the whole month as a grid (Monday first): past days filled, today highlighted, weekend set apart
  INFO_NUM_KINDS
};

// Where the two side panels of the clock face sit (the four digits take the other four tubes, in order):
//   SIDES [L][H][H][M][M][R]   LEFT [L][R][H][H][M][M]   RIGHT [H][H][M][M][L][R]
enum FaceLayout : uint8_t
{
  LAYOUT_SIDES = 0,
  LAYOUT_LEFT = 1,
  LAYOUT_RIGHT = 2,
  LAYOUT_NUM
};

struct UiState
{
  uint8_t mode = UI_MODE_FACES;
  uint8_t face = 0;   // index of the clock face
  uint8_t effect = 0; // index of the effect
  uint8_t info_left = INFO_DATE;
  uint8_t info_right = INFO_WEEKLIST;
  uint8_t layout = LAYOUT_SIDES; // FaceLayout: where the side panels sit
  bool night_red = true;     // clock faces turn red during the night window
  uint8_t night_from = 0;    // night window start hour (0..23)
  uint8_t night_to = 7;      // night window end hour (0..23), exclusive; from > to wraps over midnight
  uint8_t brightness = 60;   // screen brightness in % of the maximum (10..100), the last value set by menu or remote
  uint8_t night_level = 30;  // screen brightness inside the night window in % of the MAXIMUM (10..100), independent of
                             // `brightness` and of night_red (red only recolours)
  uint16_t effect_speed = 100; // speed of the effects in % (25..300): each effect scales its motion per step by it
  // Backlight LEDs ("ambient" layer, Ambient.h): switch + master level in % for day and for the night window
  bool backlight = true;     // default ON; with no item colour designed yet the LEDs stay dark anyway
  uint8_t bl_level = 60;     // day level 0..100 (perceptual: gamma 2.2 in Ambient)
  uint8_t bl_night = 15;     // night level 0..100, used inside the night window (night_from..night_to), independent of night_red
  bool night_force = false;  // debug: night right now (night levels; night red regardless of night_red), not saved
  // Remembered variant (colour theme) per face / per effect. Fixed size, generous; use variantOf() so the value is
  // clamped to what the item offers (Items.h itemVariantCount).
  static const uint8_t MAX_ITEMS = 16;
  uint8_t face_variant[MAX_ITEMS] = {};
  uint8_t effect_variant[MAX_ITEMS] = {};
  uint8_t variantOf(uint8_t mode, uint8_t idx) const; // stored variant of an item, clamped to its count
  void setVariantOf(uint8_t mode, uint8_t idx, uint8_t v);

  // Pixel "Custom" variant: hue on the colour wheel (HSV degrees 0..359), NVS key "pxhue"; menu "Hue" steps 15 deg.
  uint16_t pixel_hue = 280;
  static uint16_t hueStep(uint16_t h, int dir); // +-15 deg (wraps)
  // Remote {"pixel_hue": n}: set the hue (wrapped into 0..359) and show Pixel in its Custom variant.
  void setPixelHue(int h);

  bool bl_ambient_init = false; // one-time: the stock backlight pattern was switched to "Auto" (Backlights::automatic)

  void load();
  void save();
  // One-time migration of older settings: brightness used to live in the stock day/night levels and the night level
  // was relative to the day brightness. `current_pct` = brightness the stock code has just applied.
  void migrate(uint8_t current_pct);

  // Backlight master level in % right now (night level inside the night window or when night is forced; 0 if off).
  uint8_t backlightLevel(uint8_t hour24) const
  {
    if (!backlight)
      return 0;
    return nightActive(hour24) ? bl_night : bl_level;
  }

  // Is hour24 inside the night window? (from == to: never; from > to: wraps over midnight, e.g. 22 -> 7)
  bool inNightWindow(uint8_t hour24) const
  {
    if (night_from == night_to)
      return false;
    if (night_from < night_to)
      return hour24 >= night_from && hour24 < night_to;
    return hour24 >= night_from || hour24 < night_to;
  }
  // Night right now (by the schedule, or forced for debugging): the night screen level and the LED night level apply,
  // whatever night_red says and in both modes. Night red is a separate, faces-only recolouring (below).
  bool nightActive(uint8_t hour24) const { return night_force || inNightWindow(hour24); }
  // Screen level 0..255 right now: night_level at night, else `day_level` (the current day dimming, tfts.dimming).
  uint8_t screenLevel(uint8_t hour24, uint8_t day_level) const
  {
    uint8_t b = nightActive(hour24) ? (uint8_t)(((uint16_t)night_level * 255 + 50) / 100) : day_level;
    return b ? b : 1;
  }
  // Night red is drawn right now: clock faces only, forced (debug) or enabled and inside the window.
  bool nightRedActive(uint8_t hour24) const
  {
    if (mode != UI_MODE_FACES)
      return false;
    return night_force || (night_red && inNightWindow(hour24));
  }

  static const char *infoName(uint8_t kind);
  static const char *layoutName(uint8_t layout); // "Sides" / "Left" / "Right"
  // Order of the layouts in the menu: Left / Sides / Right (both panels left, one each side, both right). The stored
  // values (NVS, remote) stay FaceLayout; only showing and stepping use this order.
  static uint8_t layoutAt(uint8_t pos);     // menu position -> FaceLayout
  static uint8_t layoutPos(uint8_t layout); // FaceLayout -> menu position
  static uint8_t layoutStep(uint8_t layout, int dir); // next / previous layout in menu order (wraps)

private:
  uint8_t legacy_night_rel = 100;
};

extern UiState ui;

#endif // UI_STATE_H
