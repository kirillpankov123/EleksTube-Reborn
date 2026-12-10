#ifndef MENU_VIEW_H
#define MENU_VIEW_H

/*
 * On-screen menu, drawn across all six tubes. Hardware independent: the firmware (main.cpp) and the
 * browser simulator (sim/) fill a MenuValues struct, menuBuildPage() turns it into a MenuPage descriptor
 * and MenuView draws it.
 *
 *   tube:    0           1          2            3          4          5
 *         [buttons]  [section]  [options]  [preview]  [preview]   [about]
 *   - buttons: what A B C D do right now (first, so it is read first)
 *   - section: group, position "3/12", icon, title, progress dots
 *   - options: all choices as a radio list (current one highlighted) or a big value with a scale
 *   - about:   what the current choice does
 *   - preview: live result where it makes sense (side panel of the face, local time, LED colour, ...)
 *
 * The draw code works with logical slots (0 section, 1 options, 2 about, 3-4 preview, 5 buttons);
 * show() maps them to the physical tubes above.
 * Every tube is rendered into one 135x240 sprite and pushed only if its pixels changed.
 */

#include <Arduino.h>
#include "TFTs.h"

// One menu page per menu item (same order as the Menu::states, WPS replaces web setup).
enum MenuPageId : uint8_t
{
  MP_MODE = 0,
  MP_VARIANT, // Palette: variant (colour theme) of the current face / effect, only listed when it has more than one
  MP_PIXEL_HUE, // Hue of the Pixel "Custom" variant, only listed while it is chosen
  MP_BRIGHTNESS,
  MP_INFO_LEFT,
  MP_INFO_RIGHT,
  MP_LAYOUT, // where the two side panels sit: Left / Sides / Right
  MP_NIGHT_RED,
  MP_PATTERN,
  MP_COLOR,
  MP_INTENSITY,
  MP_HOUR_FORMAT,
  MP_LEADING_ZERO,
  MP_TIME_ZONE,
  MP_WEB_SETUP,
  MP_WPS,
  MP_NUM_PAGES
};

enum MenuIcon : uint8_t
{
  MI_MODE,
  MI_PALETTE,
  MI_SUN,
  MI_TUBE_LEFT,
  MI_TUBE_RIGHT,
  MI_LAYOUT,
  MI_MOON,
  MI_PATTERN,
  MI_COLOR,
  MI_INTENSITY,
  MI_CLOCK,
  MI_ZERO,
  MI_GLOBE,
  MI_WIFI,
};

// Small glyph next to a button label: tells the kind of action at a glance.
enum MenuKeyIcon : uint8_t
{
  KI_NONE,
  KI_LEFT,  // previous item
  KI_RIGHT, // next item
  KI_UP,    // previous option of a list
  KI_DOWN,  // next option of a list
  KI_MINUS, // less
  KI_PLUS,  // more
  KI_OPEN,  // open the item / start
  KI_DONE,  // finish editing
  KI_BACK,  // back to the list
  KI_EXIT,  // close the menu
};

enum MenuControl : uint8_t
{
  MC_LIST,   // options[] with selected
  MC_VALUE,  // value text + scale
  MC_ACTION, // a single action (start web setup / WPS)
};

enum MenuScale : uint8_t
{
  MS_BAR,    // filled bar vmin..vmax
  MS_STEPS,  // one segment per step
  MS_CENTER, // centered scale with a marker (UTC offset)
  MS_HUE,    // colour swatch + spectrum strip (backlight colour phase; Pixel hue: the strip from PixelFace::hueStrip)
  MS_LADDER, // the value as a ladder of steps, each drawn at its own level, marker at the current (brightness)
};

enum MenuPreview : uint8_t
{
  MV_NONE,
  MV_ITEM,    // the face / effect that the selected mode shows
  MV_VARIANT, // the face in the chosen variant (minutes on tubes 3 and 4), or the effect's name + variant name
  MV_FACE,    // the current clock face: the minutes, as they look at the chosen brightness
  MV_INFO,    // side panel drawn by the current clock face + position map
  MV_LAYOUT,  // map of the six tubes: where the digits and the two panels sit
  MV_NIGHT,   // 24 h dial with the night window
  MV_LEDS,    // six backlight LEDs showing the pattern
  MV_GLOW,    // backlight colour at the current intensity
  MV_TIME,    // HH on tube 3, MM on tube 4
  MV_NETWORK, // how to reach the setup page
};

// Everything the menu shows, read from the clock (or the simulator's model).
struct MenuValues
{
  uint8_t ui_mode = 0; // UI_MODE_FACES / UI_MODE_EFFECTS
  uint8_t face = 0;
  uint8_t effect = 0;
  uint8_t face_variant = 0;   // chosen variant of the face / of the effect (clamped by menuBuildPage)
  uint16_t pixel_hue = 280;   // UiState::pixel_hue: hue of the Pixel Custom variant (colour wheel degrees)
  uint8_t effect_variant = 0;
  uint8_t brightness_pct = 60;
  uint8_t info_left = 1;
  uint8_t info_right = 4;
  uint8_t layout = 0; // FaceLayout (UiState.h)
  bool night_red = true;
  uint8_t night_from = 0;
  uint8_t night_to = 7;
  bool night_active = false; // night red is drawn right now
  uint8_t pattern = 0;
  uint8_t num_patterns = 0;
  const char *pattern_names[8] = {};
  uint16_t color_phase = 0; // 0..767
  uint8_t intensity = 7;    // 0..7
  bool twelve_hour = false;
  bool blank_zero = false;
  int32_t utc_offset_s = 0;
  uint8_t hour24 = 12; // local time now
  uint8_t minute = 0;
  const char *device_name = "";
};

struct MenuPage
{
  MenuPageId id = MP_MODE;
  uint8_t index = 1, count = 1; // position in the menu, 1-based
  const char *group = "";
  const char *title = "";
  const char *subtitle = nullptr;
  uint8_t icon = MI_MODE;

  uint8_t control = MC_LIST;
  const char *options[8] = {};
  uint8_t num_options = 0;
  uint32_t swatch[8][3] = {};   // optional colour squares right of each option (0xRRGGBB), nswatch[i] of them
  uint8_t nswatch[8] = {};
  uint8_t selected = 0;
  // long lists (more than 8 options): options[] is a window of the whole list starting at list_first;
  // list_total = whole length (0 = the list fits), wrap neighbours for the key hints in key_prev / key_next
  uint8_t list_first = 0, list_total = 0;
  const char *key_prev = nullptr, *key_next = nullptr;
  char value[12] = "";
  const char *unit = nullptr;
  int16_t v = 0, vmin = 0, vmax = 100;
  uint8_t scale = MS_BAR;
  const char *scale_lo = nullptr, *scale_mid = nullptr, *scale_hi = nullptr;

  const char *about_head = "";
  char about[112] = "";

  uint8_t preview = MV_NONE;
  uint8_t face = 0;         // MV_INFO / MV_FACE / MV_VARIANT: face that draws the panel
  uint8_t variant = 0;      // variant of that face (previews draw it in this colour theme)
  uint8_t info_kind = 0;    // MV_INFO
  bool info_left = true;    // MV_INFO
  uint8_t layout = 0;       // MV_INFO / MV_LAYOUT: FaceLayout
  const char *item_kind = ""; // MV_ITEM
  const char *item_name = "";
  const char *note_variant_name = ""; // MV_VARIANT (effect): the chosen variant's name
  uint8_t item_pos = 0, item_count = 0;
  uint32_t color_rgb = 0;   // MV_GLOW / MV_LEDS (0xRRGGBB)
  bool pixel_strip = false; // MS_HUE: the strip shows Pixel Custom main tiles over the wheel (PixelFace::hueStrip)
  uint8_t intensity = 7;    // MV_GLOW
  uint8_t pattern = 0;      // MV_LEDS
  uint8_t night_from = 0, night_to = 7, hour24 = 0; // MV_NIGHT
  bool night_on = false, night_active = false;
  uint8_t time_h = 0, time_m = 0; // MV_TIME
  bool time_blank_tens = false;
  const char *time_caption = "";
  const char *time_suffix = nullptr; // "AM" / "PM"
  const char *net_name = "";         // MV_NETWORK

  bool editing = false;        // editing level (B/C change the value) or list level (B/C browse)
  const char *keys[4] = {};    // A B C D, nullptr = not used
  const char *key_sub[4] = {}; // second, smaller line
  uint8_t key_accent = 0;      // bit i: key i is the main action right now (drawn filled)
  uint8_t key_icon[4] = {};    // MenuKeyIcon per key
};

const char *menuPageTitle(MenuPageId id);
// Backlight colour phase (0..767) -> 0xRRGGBB, same as Backlights::phaseToColor().
uint32_t menuPhaseToRgb(uint16_t phase);
// prev / next: neighbouring items (list level hints), editing: the item is open for changes.
void menuBuildPage(MenuPageId id, uint8_t index, uint8_t count, MenuPageId prev, MenuPageId next, bool editing,
                   const MenuValues &v, MenuPage &p);

// Night red window presets for the menu ("Off", "22-07", ...). A window that is not a preset shows up as
// an extra "custom" option at the end, so stepping through the list never loses it by surprise.
uint8_t menuNightCount(const MenuValues &v);                            // number of options incl. a custom one
uint8_t menuNightIndex(const MenuValues &v);                            // the option that matches now
void menuNightApply(uint8_t idx, bool &on, uint8_t &from, uint8_t &to); // idx of the presets (not custom)
const uint8_t MENU_NIGHT_PRESETS = 6;                                   // Off + 5 windows

// Backlight patterns offered in the menu: all but the "Test" pattern (a diagnostic).
bool menuPatternHidden(const char *name);

class MenuView
{
public:
  static const uint8_t ALL_TUBES = 0x3F;
  static const uint8_t PREVIEW_TUBES = (1 << 3) | (1 << 4); // physical tubes of the two preview slots

  void begin(TFTs *t) { tfts = t; }
  bool open();  // take the shared frame and clear the screens (the face/effect must be stopped before)
  void close(); // release the frame (screens keep the picture)
  bool isOpen() const { return is_open; }
  // Draw the page. level = screen brightness 0..255, red = night red tint. Only changed tubes are pushed.
  void show(const MenuPage &p, uint8_t level, bool red, uint8_t tube_mask = ALL_TUBES);

private:
  TFTs *tfts = nullptr;
  TFT_eSprite *sprite = nullptr;
  bool is_open = false;
  uint32_t shown_hash[6] = {};
  uint8_t level = 255;
  bool red = false;

  uint16_t col(uint16_t rgb565) const;
  uint16_t col24(uint32_t rgb) const;
  // A real colour (backlight swatches): brightness applies, the night red tint does not, so the colour stays readable.
  uint16_t trueCol24(uint32_t rgb) const;
  void selectTube(uint8_t tube);
  void renderTube(TFT_eSPI &g, const MenuPage &p, uint8_t tube);
  void header(TFT_eSPI &g, const char *left, const char *right = nullptr);
  void drawSection(TFT_eSPI &g, const MenuPage &p);
  void drawControl(TFT_eSPI &g, const MenuPage &p);
  void drawAbout(TFT_eSPI &g, const MenuPage &p);
  void drawPreview(TFT_eSPI &g, const MenuPage &p, uint8_t tube);
  void drawKeys(TFT_eSPI &g, const MenuPage &p);
  void drawKeyIcon(TFT_eSPI &g, uint8_t icon, int16_t cx, int16_t cy, uint16_t c, uint16_t bg);
  void drawIcon(TFT_eSPI &g, uint8_t icon, int16_t cx, int16_t cy);
  void drawSegDigit(TFT_eSPI &g, int16_t x, int16_t y, int16_t w, int16_t h, int16_t t, uint8_t digit, uint16_t on, uint16_t off);
  void drawTime(TFT_eSPI &g, const MenuPage &p, uint8_t tube);
  void drawGlow(TFT_eSPI &g, int16_t cx, int16_t cy, int16_t r, uint16_t c);
};

#endif // MENU_VIEW_H
