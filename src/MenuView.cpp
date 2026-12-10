#include "MenuView.h"
#include "FrameSprite.h"
#include "UiState.h"
#include "Items.h"
#include "ClockFaceBase.h"
#include "PixelFace.h"

// ---------------------------------------------------------------- palette (RGB565, before brightness / night tint)
static constexpr uint16_t RGB(uint8_t r, uint8_t g, uint8_t b)
{
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
static const uint16_t C_BG = RGB(0, 0, 0); // true black: RGB(4,6,10) was 1 LSB of G/B, visible on these panels and it snapped on at >= 50 % brightness
static const uint16_t C_CARD = RGB(20, 24, 33);
static const uint16_t C_LINE = RGB(38, 44, 58);
static const uint16_t C_GHOST = RGB(24, 28, 38);
static const uint16_t C_FAINT = RGB(64, 72, 90);
static const uint16_t C_MUTED = RGB(128, 137, 156);
static const uint16_t C_SOFT = RGB(196, 202, 215);
static const uint16_t C_TEXT = RGB(244, 246, 250);
static const uint16_t C_ACCENT = RGB(255, 148, 50);
static const uint16_t C_INK = RGB(26, 12, 2);
static const uint16_t C_NIGHT = RGB(235, 50, 38);

static const int16_t TW = 135, TH = 240;
static const int16_t MX = 10; // side margin

#define F_LABEL (&FreeSans9pt7b)
#define F_LABEL_B (&FreeSansBold9pt7b)
#define F_BODY (&FreeSans12pt7b)
#define F_BODY_B (&FreeSansBold12pt7b)
#define F_BIG (&FreeSansBold18pt7b)
#define F_HUGE (&FreeSansBold24pt7b)

// ---------------------------------------------------------------- texts
static const char *const PAGE_TITLES[MP_NUM_PAGES] = {
    "Mode", "Palette", "Hue", "Brightness", "Left tube", "Right tube", "Layout", "Night red", "Pattern", "Colour",
    "Intensity", "12/24 hour", "Leading 0", "Time zone", "Web setup", "WPS"};

const char *menuPageTitle(MenuPageId id) { return id < MP_NUM_PAGES ? PAGE_TITLES[id] : ""; }

static const char *const INFO_ABOUT[INFO_NUM_KINDS] = {
    "The tube stays dark.",
    "Day of the month and the month.",
    "The day of the week.",
    "Seconds of the running minute.",
    "All seven days, today highlighted.",
    "The whole month, today highlighted."};

static const char *const LAYOUT_ABOUT[LAYOUT_NUM] = {
    "Panels on the outer tubes, the time in the middle.",
    "Both panels on the left, the time on tubes 3-6.",
    "Both panels on the right, the time on tubes 1-4."};

static const char *const PATTERN_ABOUT[] = {
    "Backlight LEDs off.",
    "Cycles through test colours.",
    "One steady colour, set in Colour.",
    "Colours flow along the tubes.",
    "Pulses in the chosen colour.",
    "Slow fade in and out.",
    "Follows the face or effect. Level: web remote."};

uint32_t menuPhaseToRgb(uint16_t phase)
{
  auto ch = [](uint16_t p) -> uint8_t
  {
    p %= 768;
    if (p <= 255)
      return p;
    if (p <= 511)
      return 511 - p;
    return 0;
  };
  return ((uint32_t)ch(phase) << 16) | ((uint32_t)ch(phase + 256) << 8) | ch(phase + 512);
}

static void formatOffset(char *buf, size_t n, int32_t s)
{
  if (s == 0)
  {
    snprintf(buf, n, "0:00");
    return;
  }
  int32_t a = s < 0 ? -s : s;
  snprintf(buf, n, "%c%d:%02d", s < 0 ? '-' : '+', (int)(a / 3600), (int)((a % 3600) / 60));
}

// ---------------------------------------------------------------- night window presets
static const uint8_t NIGHT_FROM[MENU_NIGHT_PRESETS] = {0, 21, 22, 23, 0, 0};
static const uint8_t NIGHT_TO[MENU_NIGHT_PRESETS] = {0, 7, 7, 7, 7, 8};
static const char *const NIGHT_LABEL[MENU_NIGHT_PRESETS] = {"Off", "21 - 07", "22 - 07", "23 - 07", "00 - 07", "00 - 08"};

static int8_t nightPreset(const MenuValues &v) // -1 = custom window
{
  if (!v.night_red)
    return 0;
  for (uint8_t i = 1; i < MENU_NIGHT_PRESETS; i++)
    if (NIGHT_FROM[i] == v.night_from && NIGHT_TO[i] == v.night_to)
      return i;
  return -1;
}

uint8_t menuNightCount(const MenuValues &v) { return MENU_NIGHT_PRESETS + (nightPreset(v) < 0 ? 1 : 0); }

uint8_t menuNightIndex(const MenuValues &v)
{
  int8_t i = nightPreset(v);
  return i < 0 ? MENU_NIGHT_PRESETS : (uint8_t)i;
}

void menuNightApply(uint8_t idx, bool &on, uint8_t &from, uint8_t &to)
{
  if (idx >= MENU_NIGHT_PRESETS)
    return; // the custom window stays as it is
  on = idx != 0;
  if (on)
  {
    from = NIGHT_FROM[idx];
    to = NIGHT_TO[idx];
  }
}

bool menuPatternHidden(const char *name) { return name != nullptr && strcmp(name, "Test") == 0; }

static void listKeys(MenuPage &p)
{
  uint8_t n = p.num_options;
  if (n == 0)
    return;
  if (n == 2)
  {
    p.keys[0] = p.keys[2] = "Switch";
    p.key_sub[0] = p.key_sub[2] = p.options[(p.selected + 1) % 2];
  }
  else
  {
    p.keys[0] = "Up";
    p.key_sub[0] = p.options[(p.selected + n - 1) % n];
    p.keys[2] = "Down";
    p.key_sub[2] = p.options[(p.selected + 1) % n];
  }
  if (p.key_prev) // windowed long list: the neighbours may be outside the window
  {
    p.key_sub[0] = p.key_prev;
    p.key_sub[2] = p.key_next;
  }
}

void menuBuildPage(MenuPageId id, uint8_t index, uint8_t count, MenuPageId prev, MenuPageId next, bool editing,
                   const MenuValues &v, MenuPage &p)
{
  p = MenuPage();
  p.id = id;
  p.index = index;
  p.count = count;
  p.title = menuPageTitle(id);
  p.editing = editing;

  switch (id)
  {
  case MP_MODE:
    p.group = "DISPLAY";
    p.icon = MI_MODE;
    p.options[0] = "Clock";
    p.options[1] = "Effects";
    p.num_options = 2;
    p.selected = v.ui_mode ? 1 : 0;
    p.about_head = p.options[p.selected];
    snprintf(p.about, sizeof(p.about), "%s Outside the menu B and C switch the %s.",
             v.ui_mode ? "Full-screen animations." : "Clock faces drawn in code.", v.ui_mode ? "effect" : "face");
    p.preview = MV_ITEM;
    p.item_kind = v.ui_mode ? "EFFECT" : "CLOCK FACE";
    if (v.ui_mode)
    {
      p.item_pos = v.effect < NUM_EFFECTS ? v.effect : 0;
      p.item_count = NUM_EFFECTS;
      p.item_name = EFFECT_NAMES[p.item_pos];
    }
    else
    {
      p.item_pos = v.face < NUM_FACES ? v.face : 0;
      p.item_count = NUM_FACES;
      p.item_name = FACE_NAMES[p.item_pos];
    }
    break;

  case MP_VARIANT:
  {
    bool fx = v.ui_mode != 0;
    uint8_t idx = fx ? v.effect : v.face;
    uint8_t n = itemVariantCount(v.ui_mode, idx);
    uint8_t cur = fx ? v.effect_variant : v.face_variant;
    if (cur >= n)
      cur = 0;
    p.group = fx ? "EFFECT" : "CLOCK FACE";
    p.icon = MI_PALETTE;
    p.num_options = n < 8 ? n : 8;
    // more than 8 variants (Pixel has 15): show a window of 8 that follows the current one
    p.list_first = 0;
    if (n > 8)
    {
      int first = (int)cur - 3;
      if (first < 0) first = 0;
      if (first > n - 8) first = n - 8;
      p.list_first = (uint8_t)first;
      p.list_total = n;
      p.key_prev = itemVariantName(v.ui_mode, idx, (uint8_t)((cur + n - 1) % n));
      p.key_next = itemVariantName(v.ui_mode, idx, (uint8_t)((cur + 1) % n));
    }
    for (uint8_t i = 0; i < p.num_options; i++)
    {
      p.options[i] = itemVariantName(v.ui_mode, idx, p.list_first + i);
      p.nswatch[i] = itemVariantSwatches(v.ui_mode, idx, p.list_first + i, p.swatch[i]);
    }
    p.selected = cur - p.list_first;
    p.about_head = itemVariantName(v.ui_mode, idx, cur);
    snprintf(p.about, sizeof(p.about), "Colour theme of the %s. Remembered for each %s.",
             fx ? EFFECT_NAMES[idx < NUM_EFFECTS ? idx : 0] : FACE_NAMES[idx < NUM_FACES ? idx : 0],
             fx ? "effect" : "face");
    p.preview = MV_VARIANT;
    p.face = v.face < NUM_FACES ? v.face : 0;
    p.variant = cur;
    p.time_m = v.minute;
    p.item_kind = fx ? "EFFECT" : "CLOCK FACE";
    p.item_name = fx ? EFFECT_NAMES[idx < NUM_EFFECTS ? idx : 0] : FACE_NAMES[idx < NUM_FACES ? idx : 0];
    p.item_pos = cur;
    p.item_count = n;
    p.note_variant_name = itemVariantName(v.ui_mode, idx, cur);
    break;
  }

  case MP_PIXEL_HUE:
  {
    // Pixel Custom: one hue, the face derives every other colour from it. Live preview: the minutes in that hue.
    const uint16_t h = v.pixel_hue % 360;
    p.group = "CLOCK FACE";
    p.icon = MI_PALETTE;
    p.control = MC_VALUE;
    p.scale = MS_HUE;
    p.pixel_strip = true;
    p.v = h;
    p.vmin = 0;
    p.vmax = 359;
    uint32_t sw[3];
    PixelFace::variantSwatches(PixelFace::CUSTOM_VARIANT, sw);
    p.color_rgb = sw[0];
    snprintf(p.value, sizeof(p.value), "%u", h);
    p.about_head = "Custom hue";
    snprintf(p.about, sizeof(p.about), "Main colour of Pixel Custom. Shadow, weekend and grid follow from it.");
    p.preview = MV_VARIANT;
    p.face = FACE_PIXEL;
    p.variant = PixelFace::CUSTOM_VARIANT;
    p.time_m = v.minute;
    p.item_kind = "CLOCK FACE";
    p.item_name = FACE_NAMES[FACE_PIXEL];
    p.keys[0] = "Hue";
    p.key_sub[0] = "-15";
    p.keys[2] = "Hue";
    p.key_sub[2] = "+15";
    break;
  }

  case MP_BRIGHTNESS:
    p.group = "DISPLAY";
    p.icon = MI_SUN;
    p.control = MC_VALUE;
    p.v = v.brightness_pct;
    p.vmin = 10;
    p.vmax = 100;
    snprintf(p.value, sizeof(p.value), "%u %%", v.brightness_pct);
    p.scale = MS_LADDER;
    p.about_head = "All tubes";
    snprintf(p.about, sizeof(p.about), "Brightness of the six screens. Night red has its own level.");
    p.preview = MV_FACE;
    p.face = v.face < NUM_FACES ? v.face : 0;
    p.variant = v.face_variant;
    p.time_m = v.minute;
    p.keys[0] = "Less";
    p.key_sub[0] = "-10 %";
    p.keys[2] = "More";
    p.key_sub[2] = "+10 %";
    break;

  case MP_INFO_LEFT:
  case MP_INFO_RIGHT:
  {
    bool left = (id == MP_INFO_LEFT);
    uint8_t kind = left ? v.info_left : v.info_right;
    if (kind >= INFO_NUM_KINDS)
      kind = INFO_OFF;
    p.group = "CLOCK FACE";
    p.icon = left ? MI_TUBE_LEFT : MI_TUBE_RIGHT;
    for (uint8_t k = 0; k < INFO_NUM_KINDS && k < 8; k++)
      p.options[k] = UiState::infoName(k);
    p.num_options = INFO_NUM_KINDS;
    p.selected = kind;
    p.about_head = UiState::infoName(kind);
    snprintf(p.about, sizeof(p.about), "%s", INFO_ABOUT[kind]);
    p.preview = MV_INFO;
    p.face = v.face < NUM_FACES ? v.face : 0;
    p.variant = v.face_variant;
    p.info_kind = kind;
    p.info_left = left;
    p.layout = v.layout < LAYOUT_NUM ? v.layout : LAYOUT_SIDES;
    break;
  }

  case MP_LAYOUT:
  {
    uint8_t l = v.layout < LAYOUT_NUM ? v.layout : LAYOUT_SIDES;
    p.group = "CLOCK FACE";
    p.icon = MI_LAYOUT;
    for (uint8_t k = 0; k < LAYOUT_NUM; k++)
      p.options[k] = UiState::layoutName(UiState::layoutAt(k)); // menu order Left / Sides / Right
    p.num_options = LAYOUT_NUM;
    p.selected = UiState::layoutPos(l);
    p.about_head = UiState::layoutName(l);
    snprintf(p.about, sizeof(p.about), "%s", LAYOUT_ABOUT[l]);
    p.preview = MV_LAYOUT;
    p.layout = l;
    break;
  }

  case MP_NIGHT_RED:
  {
    p.group = "CLOCK FACE";
    p.icon = MI_MOON;
    static char custom[12];
    snprintf(custom, sizeof(custom), "%02u - %02u", v.night_from, v.night_to);
    p.num_options = menuNightCount(v);
    for (uint8_t i = 0; i < p.num_options && i < 8; i++)
      p.options[i] = i < MENU_NIGHT_PRESETS ? NIGHT_LABEL[i] : custom;
    p.selected = menuNightIndex(v);
    p.about_head = v.night_red ? "Red at night" : "Off";
    if (v.night_red)
      snprintf(p.about, sizeof(p.about), "Clock faces turn red from %02u:00 to %02u:00. Easy on the eyes in the dark.",
               v.night_from, v.night_to);
    else
      snprintf(p.about, sizeof(p.about), "Clock faces keep their colours at night.");
    p.preview = MV_NIGHT;
    p.night_from = v.night_from;
    p.night_to = v.night_to;
    p.hour24 = v.hour24;
    p.night_on = v.night_red;
    p.night_active = v.night_active;
    break;
  }

  case MP_PATTERN:
    p.group = "BACKLIGHT";
    p.icon = MI_PATTERN;
    p.num_options = 0;
    for (uint8_t i = 0; i < v.num_patterns && i < 8; i++)
    {
      const char *name = v.pattern_names[i] ? v.pattern_names[i] : "?";
      if (menuPatternHidden(name) && i != v.pattern)
        continue; // "Test" is a diagnostic: listed only while it is active
      if (i == v.pattern)
        p.selected = p.num_options;
      p.options[p.num_options++] = name;
    }
    p.about_head = p.num_options ? p.options[p.selected] : "";
    snprintf(p.about, sizeof(p.about), "%s",
             v.pattern < sizeof(PATTERN_ABOUT) / sizeof(PATTERN_ABOUT[0]) ? PATTERN_ABOUT[v.pattern] : "");
    p.preview = MV_LEDS;
    p.pattern = v.pattern;
    p.color_rgb = menuPhaseToRgb(v.color_phase);
    p.intensity = v.intensity;
    break;

  case MP_COLOR:
    p.group = "BACKLIGHT";
    p.icon = MI_COLOR;
    p.control = MC_VALUE;
    p.scale = MS_HUE;
    p.v = v.color_phase % 768;
    p.vmin = 0;
    p.vmax = 767;
    p.color_rgb = menuPhaseToRgb(v.color_phase);
    snprintf(p.value, sizeof(p.value), "#%06lX", (unsigned long)p.color_rgb);
    p.about_head = "LED colour";
    snprintf(p.about, sizeof(p.about), "Used by the Constant, Pulse and Breath patterns.");
    p.preview = MV_GLOW;
    p.intensity = v.intensity;
    p.keys[0] = "Hue";
    p.key_sub[0] = "back";
    p.keys[2] = "Hue";
    p.key_sub[2] = "forward";
    break;

  case MP_INTENSITY:
    p.group = "BACKLIGHT";
    p.icon = MI_INTENSITY;
    p.control = MC_VALUE;
    p.scale = MS_STEPS;
    p.v = v.intensity;
    p.vmin = 0;
    p.vmax = 7;
    snprintf(p.value, sizeof(p.value), "%u", v.intensity);
    p.unit = "of 7";
    p.scale_lo = "0";
    p.scale_hi = "7";
    p.about_head = "LED level";
    snprintf(p.about, sizeof(p.about), "How bright the backlight LEDs glow, from 0 (off) to 7.");
    p.preview = MV_GLOW;
    p.color_rgb = menuPhaseToRgb(v.color_phase);
    p.intensity = v.intensity;
    p.keys[0] = "Dimmer";
    p.key_sub[0] = "-1";
    p.keys[2] = "Brighter";
    p.key_sub[2] = "+1";
    break;

  case MP_HOUR_FORMAT:
  {
    p.group = "TIME";
    p.icon = MI_CLOCK;
    p.options[0] = "24 hour";
    p.options[1] = "12 hour";
    p.num_options = 2;
    p.selected = v.twelve_hour ? 1 : 0;
    p.about_head = p.options[p.selected];
    snprintf(p.about, sizeof(p.about), "%s", v.twelve_hour ? "Hours run from 1 to 12." : "Hours run from 0 to 23.");
    p.preview = MV_TIME;
    uint8_t h = v.twelve_hour ? (v.hour24 % 12 == 0 ? 12 : v.hour24 % 12) : v.hour24;
    p.time_h = h;
    p.time_m = v.minute;
    p.time_blank_tens = v.blank_zero && h < 10;
    p.time_caption = "NOW";
    p.time_suffix = v.twelve_hour ? (v.hour24 < 12 ? "AM" : "PM") : nullptr;
    break;
  }

  case MP_LEADING_ZERO:
  {
    p.group = "TIME";
    p.icon = MI_ZERO;
    p.options[0] = "Show";
    p.options[1] = "Hide";
    p.num_options = 2;
    p.selected = v.blank_zero ? 1 : 0;
    p.about_head = v.blank_zero ? "Hidden" : "Shown";
    snprintf(p.about, sizeof(p.about), "%s",
             v.blank_zero ? "The first tube stays dark for hours below 10: 7:05."
                          : "Hours below 10 keep their zero: 07:05.");
    p.preview = MV_TIME;
    uint8_t h = v.twelve_hour ? (v.hour24 % 12 == 0 ? 12 : v.hour24 % 12) : v.hour24;
    if (h < 10)
    {
      p.time_h = h;
      p.time_m = v.minute;
      p.time_caption = "NOW";
    }
    else
    {
      p.time_h = 7;
      p.time_m = 5;
      p.time_caption = "EXAMPLE";
    }
    p.time_blank_tens = v.blank_zero;
    break;
  }

  case MP_TIME_ZONE:
  {
    p.group = "TIME";
    p.icon = MI_GLOBE;
    p.control = MC_VALUE;
    p.scale = MS_CENTER;
    p.v = (int16_t)(v.utc_offset_s / 60);
    p.vmin = -720;
    p.vmax = 720;
    formatOffset(p.value, sizeof(p.value), v.utc_offset_s);
    p.unit = "UTC offset";
    p.scale_lo = "-12";
    p.scale_mid = "0";
    p.scale_hi = "+12";
    p.about_head = "UTC offset";
    snprintf(p.about, sizeof(p.about), "Steps of 15 minutes. Hold B or C to move fast. Usually set by itself online.");
    p.preview = MV_TIME;
    p.time_h = v.twelve_hour ? (v.hour24 % 12 == 0 ? 12 : v.hour24 % 12) : v.hour24;
    p.time_m = v.minute;
    p.time_blank_tens = v.blank_zero && p.time_h < 10;
    p.time_caption = "LOCAL TIME";
    p.time_suffix = v.twelve_hour ? (v.hour24 < 12 ? "AM" : "PM") : nullptr;
    p.keys[0] = "Earlier";
    p.key_sub[0] = "-15 min";
    p.keys[2] = "Later";
    p.key_sub[2] = "+15 min";
    break;
  }

  case MP_WEB_SETUP:
    p.group = "NETWORK";
    p.icon = MI_WIFI;
    p.control = MC_ACTION;
    snprintf(p.value, sizeof(p.value), "A");
    p.about_head = "Web page";
    snprintf(p.about, sizeof(p.about), "Wi-Fi and MQTT settings in a browser. Restarts when you save.");
    p.preview = MV_NETWORK;
    p.net_name = v.device_name;
    p.keys[0] = "Start";
    p.key_sub[0] = "setup";
    break;

  case MP_WPS:
  default:
    p.group = "NETWORK";
    p.icon = MI_WIFI;
    p.control = MC_ACTION;
    snprintf(p.value, sizeof(p.value), "A");
    p.about_head = "Wi-Fi WPS";
    snprintf(p.about, sizeof(p.about), "Press A, then the WPS button on your router.");
    p.keys[0] = "Start";
    p.key_sub[0] = "WPS";
    break;
  }
  if (p.control == MC_LIST)
    listKeys(p);

  // Buttons: the page filled keys[0]/keys[2] with its "less"/"more" change. They live on B/C while editing;
  // on the list level B/C browse the items and A opens the item.
  const char *less = p.keys[0], *less_sub = p.key_sub[0];
  const char *more = p.keys[2], *more_sub = p.key_sub[2];
  for (uint8_t i = 0; i < 4; i++)
  {
    p.keys[i] = nullptr;
    p.key_sub[i] = nullptr;
    p.key_icon[i] = KI_NONE;
  }
  if (p.control == MC_ACTION)
  {
    p.keys[0] = less;
    p.key_sub[0] = less_sub;
    p.key_icon[0] = KI_OPEN;
    p.key_accent = 1 << 0;
  }
  else if (editing)
  {
    bool list = (p.control == MC_LIST);
    p.keys[0] = "Done";
    p.key_sub[0] = "back to list";
    p.key_icon[0] = KI_DONE;
    p.keys[1] = less;
    p.key_sub[1] = less_sub;
    p.key_icon[1] = list ? KI_UP : KI_MINUS;
    p.keys[2] = more;
    p.key_sub[2] = more_sub;
    p.key_icon[2] = list ? KI_DOWN : KI_PLUS;
    p.keys[3] = "Back";
    p.key_sub[3] = "to list";
    p.key_icon[3] = KI_BACK;
    p.key_accent = (1 << 1) | (1 << 2);
    return;
  }
  else
  {
    p.keys[0] = "Open";
    p.key_sub[0] = p.title;
    p.key_icon[0] = KI_OPEN;
    p.key_accent = 1 << 0;
  }
  p.keys[1] = "Prev";
  p.key_sub[1] = menuPageTitle(prev);
  p.key_icon[1] = KI_LEFT;
  p.keys[2] = "Next";
  p.key_sub[2] = menuPageTitle(next);
  p.key_icon[2] = KI_RIGHT;
  p.keys[3] = "Exit";
  p.key_sub[3] = "and save";
  p.key_icon[3] = KI_EXIT;
}

// ---------------------------------------------------------------- view
uint16_t MenuView::col(uint16_t c) const
{
  if (red)
  {
    uint32_t r = ((c >> 11) & 0x1F) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
    uint32_t y = (r * 77 + g * 150 + b * 29) >> 8; // perceived brightness, shown as pure red
    c = (uint16_t)((y >> 3) << 11);
  }
  return DisplayEffect::scaleColor(c, level);
}

uint16_t MenuView::col24(uint32_t rgb) const
{
  return col(RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF));
}

uint16_t MenuView::trueCol24(uint32_t rgb) const
{
  return DisplayEffect::scaleColor(RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF), level);
}

bool MenuView::open()
{
  if (tfts == nullptr)
    return false;
  sprite = frameSprite(tfts); // the shared frame (the face is stopped while the menu is open)
  for (uint8_t t = 0; t < 6; t++)
    shown_hash[t] = 0;
  tfts->chip_select.setAll();
  tfts->fillScreen(TFT_BLACK);
  is_open = true;
  return true;
}

void MenuView::close()
{
  sprite = nullptr; // the shared frame stays allocated
  is_open = false;
}

void MenuView::selectTube(uint8_t tube)
{
  // tube 0 = leftmost display, regardless of the hardware's digit numbering
  uint8_t digit = (HOURS_TENS > SECONDS_ONES) ? (HOURS_TENS - tube) : (HOURS_TENS + tube);
  tfts->chip_select.setDigit(digit);
}

void MenuView::show(const MenuPage &p, uint8_t lvl, bool red_, uint8_t mask)
{
  if (!is_open)
    return;
  if (lvl == 0)
    lvl = 1;
  if (lvl != level || red_ != red)
  {
    level = lvl;
    red = red_;
    mask = ALL_TUBES;
  }
  bool use_sprite = sprite != nullptr && sprite->created();
  static const uint8_t SLOT[6] = {5, 0, 1, 3, 4, 2}; // physical tube -> logical slot: buttons, section, value, previews, about
  for (uint8_t t = 0; t < 6; t++)
  {
    if (!(mask & (1 << t)))
      continue;
    if (!use_sprite)
    {
      selectTube(t);
      tfts->fillScreen(col(C_BG));
      renderTube(*tfts, p, SLOT[t]);
      continue;
    }
    sprite->fillSprite(col(C_BG));
    renderTube(*sprite, p, SLOT[t]);
    // FNV-1a over the pixels: push only tubes whose picture changed
    const uint8_t *buf = (const uint8_t *)sprite->getPointer();
    size_t len = (size_t)TW * TH * (sprite->getColorDepth() == 16 ? 2 : 1);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i += 4)
      h = (h ^ (buf[i] | (buf[i + 1] << 8) | (buf[i + 2] << 16) | ((uint32_t)buf[i + 3] << 24))) * 16777619u;
    if (h == 0)
      h = 1;
    if (h == shown_hash[t])
      continue;
    shown_hash[t] = h;
    selectTube(t);
    sprite->pushSprite(0, 0);
  }
  tfts->chip_select.setAll();
}

// ---------------------------------------------------------------- text helpers
// Font nullptr = the built-in 16 px font 2 (narrow fallback for texts that do not fit).
static void setFont(TFT_eSPI &g, const GFXfont *f)
{
  if (f)
    g.setFreeFont(f);
  else
    g.setTextFont(2);
}

static void drawText(TFT_eSPI &g, const char *s, int16_t x, int16_t y, const GFXfont *f, uint16_t c, uint8_t datum)
{
  setFont(g, f);
  g.setTextColor(c);
  g.setTextDatum(datum);
  g.drawString(s, x, y);
}

// First font (a, then b) that fits `maxw`, else font 2.
static const GFXfont *fitFont(TFT_eSPI &g, const char *s, int16_t maxw, const GFXfont *a, const GFXfont *b = nullptr)
{
  g.setFreeFont(a);
  if (g.textWidth(s) <= maxw)
    return a;
  if (b)
  {
    g.setFreeFont(b);
    if (g.textWidth(s) <= maxw)
      return b;
  }
  return nullptr;
}

// Word-wrapped text, left aligned, baselines from y. Returns the number of lines drawn.
static uint8_t drawWrapped(TFT_eSPI &g, const char *s, int16_t x, int16_t y, int16_t w, int16_t lh,
                           const GFXfont *f, uint16_t c, uint8_t max_lines)
{
  g.setFreeFont(f);
  g.setTextColor(c);
  g.setTextDatum(L_BASELINE);
  char line[48], test[48];
  line[0] = 0;
  uint8_t lines = 0;
  const char *p = s;
  while (*p && lines < max_lines)
  {
    while (*p == ' ')
      p++;
    const char *e = p;
    while (*e && *e != ' ')
      e++;
    size_t wl = e - p;
    if (wl == 0)
      break;
    if (line[0])
      snprintf(test, sizeof(test), "%s %.*s", line, (int)wl, p);
    else
      snprintf(test, sizeof(test), "%.*s", (int)wl, p);
    if (line[0] && g.textWidth(test) > w)
    {
      g.drawString(line, x, y + lines * lh);
      lines++;
      line[0] = 0;
      continue; // retry the word on a new line
    }
    strncpy(line, test, sizeof(line) - 1);
    line[sizeof(line) - 1] = 0;
    p = e;
  }
  if (line[0] && lines < max_lines)
  {
    g.drawString(line, x, y + lines * lh);
    lines++;
  }
  return lines;
}

// Common top row of every tube: small caps label, optional right label, hairline.
void MenuView::header(TFT_eSPI &g, const char *left, const char *right)
{
  drawText(g, left, MX, 24, F_LABEL, col(C_MUTED), L_BASELINE);
  if (right)
    drawText(g, right, TW - MX, 24, F_LABEL, col(C_MUTED), R_BASELINE);
  g.drawFastHLine(MX, 33, TW - 2 * MX, col(C_LINE));
}

// ---------------------------------------------------------------- tubes
void MenuView::renderTube(TFT_eSPI &g, const MenuPage &p, uint8_t tube)
{
  switch (tube)
  {
  case 0:
    drawSection(g, p);
    break;
  case 1:
    drawControl(g, p);
    if (p.editing) // the item is open: B/C change this tube
    {
      g.drawRoundRect(0, 0, TW, TH, 10, col(C_ACCENT));
      g.drawRoundRect(1, 1, TW - 2, TH - 2, 9, col(C_ACCENT));
    }
    break;
  case 2:
    drawAbout(g, p);
    break;
  case 3:
  case 4:
    drawPreview(g, p, tube);
    break;
  default:
    drawKeys(g, p);
    break;
  }
  g.setTextSize(1);
  g.setTextDatum(TL_DATUM);
  g.setFreeFont(nullptr);
}

void MenuView::drawSection(TFT_eSPI &g, const MenuPage &p)
{
  char pos[8];
  snprintf(pos, sizeof(pos), "%u/%u", p.index, p.count);
  header(g, "MENU", pos);

  const int16_t cx = TW / 2;
  g.fillSmoothCircle(cx, 82, 36, col(C_CARD), col(C_BG));
  drawIcon(g, p.icon, cx, 82);

  drawText(g, p.group, cx, 142, F_LABEL, col(C_MUTED), C_BASELINE);

  // Title: one line, or two lines split at the space if it does not fit
  const int16_t maxw = TW - 8;
  g.setFreeFont(F_BODY_B);
  const char *sp = strchr(p.title, ' ');
  if (g.textWidth(p.title) <= maxw || sp == nullptr)
  {
    drawText(g, p.title, cx, 170, fitFont(g, p.title, maxw, F_BODY_B, F_LABEL_B), col(C_TEXT), C_BASELINE);
    if (p.subtitle)
      drawText(g, p.subtitle, cx, 194, F_LABEL, col(C_ACCENT), C_BASELINE);
  }
  else
  {
    char a[24];
    snprintf(a, sizeof(a), "%.*s", (int)(sp - p.title), p.title);
    drawText(g, a, cx, 170, F_BODY_B, col(C_TEXT), C_BASELINE);
    drawText(g, sp + 1, cx, 195, F_BODY_B, col(C_TEXT), C_BASELINE);
  }

  // progress dots
  if (p.count > 1)
  {
    int16_t step = (TW - 2 * MX - 6) / (p.count - 1);
    if (step > 9)
      step = 9;
    int16_t x0 = cx - step * (p.count - 1) / 2;
    for (uint8_t i = 0; i < p.count; i++)
    {
      bool cur = (i + 1 == p.index);
      g.fillSmoothCircle(x0 + i * step, 224, cur ? 3 : 2, col(cur ? C_ACCENT : C_FAINT), col(C_BG));
    }
  }
}

void MenuView::drawControl(TFT_eSPI &g, const MenuPage &p)
{
  uint16_t bg = col(C_BG);
  if (p.control == MC_LIST)
  {
    header(g, p.editing ? "EDITING" : "OPTIONS");
    uint8_t n = p.num_options ? p.num_options : 1;
    int16_t area = TH - 46 - 8;
    int16_t rh = area / n;
    if (rh > 38)
      rh = 38;
    int16_t y0 = 46 + (area - rh * n) / 2;
    // one text size for the whole list: 12 pt if every option fits in bold, else 9 pt
    bool large = true;
    const int16_t SW = 6, SG = 2; // colour squares: size, gap
    g.setFreeFont(F_BODY_B);
    for (uint8_t i = 0; i < p.num_options; i++)
    {
      // text starts at x = 30; squares end 11 px from the right edge; keep 4 px between text and squares
      int16_t room = TW - 30 - (p.nswatch[i] ? 11 + 4 + p.nswatch[i] * SW + (p.nswatch[i] - 1) * SG + 8 : 8); // +8: bold glyphs overhang textWidth
      if (g.textWidth(p.options[i]) > room)
        large = false;
    }
    for (uint8_t i = 0; i < p.num_options; i++)
    {
      int16_t y = y0 + i * rh, cy = y + rh / 2;
      bool sel = (i == p.selected);
      if (sel)
      {
        int16_t bh = rh - 4;
        g.fillSmoothRoundRect(6, y + 2, TW - 12, bh, bh / 2 < 10 ? bh / 2 : 10, col(C_ACCENT), bg);
        g.fillSmoothCircle(18, cy, 5, col(C_INK), col(C_ACCENT));
        g.fillSmoothCircle(18, cy, 2, col(C_ACCENT), col(C_INK));
      }
      else
      {
        g.fillSmoothCircle(18, cy, 5, col(C_FAINT), bg);
        g.fillSmoothCircle(18, cy, 3, bg, col(C_FAINT));
      }
      const GFXfont *f = large ? (sel ? F_BODY_B : F_BODY) : (sel ? F_LABEL_B : F_LABEL);
      int16_t base = cy + (large ? 8 : 6);
      drawText(g, p.options[i], 30, base, f, col(sel ? C_INK : C_SOFT), L_BASELINE);
      if (p.nswatch[i])
      { // colour squares at the right edge; col24 = same brightness / night path as the rest of the menu.
        // As many as fit after the name (long names like "Phosphor" keep at least one).
        g.setFreeFont(f);
        int16_t free_w = TW - 11 - (30 + g.textWidth(p.options[i]) + 4);
        uint8_t ns = p.nswatch[i];
        while (ns > 1 && ns * SW + (ns - 1) * SG > free_w)
          ns--;
        int16_t sx = TW - 11 - ns * SW - (ns - 1) * SG;
        for (uint8_t k = 0; k < ns; k++)
        {
          int16_t x = sx + k * (SW + SG);
          g.fillRect(x - 1, cy - SW / 2 - 1, SW + 2, SW + 2, col(sel ? C_INK : C_FAINT)); // 1 px frame keeps dark colours visible
          g.fillRect(x, cy - SW / 2, SW, SW, col24(p.swatch[i][k]));
        }
      }
    }
    if (p.list_total > p.num_options)
    { // more above / below the window: small arrows at the right edge of the header line
      uint16_t c = col(C_SOFT);
      if (p.list_first > 0)
        g.fillTriangle(TW - 14, 40, TW - 8, 40, TW - 11, 35, c);
      if (p.list_first + p.num_options < p.list_total)
        g.fillTriangle(TW - 14, TH - 9, TW - 8, TH - 9, TW - 11, TH - 4, c);
    }
    return;
  }

  if (p.control == MC_ACTION)
  {
    header(g, "ACTION");
    int16_t cx = TW / 2, cy = 104;
    g.fillSmoothCircle(cx, cy, 40, col(C_ACCENT), bg);
    g.fillSmoothCircle(cx, cy, 35, bg, col(C_ACCENT));
    g.fillTriangle(cx - 10, cy - 17, cx - 10, cy + 17, cx + 19, cy, col(C_ACCENT));
    drawText(g, "Press", cx, 178, F_BODY, col(C_MUTED), C_BASELINE);
    drawText(g, p.value, cx, 206, F_BODY_B, col(C_TEXT), C_BASELINE);
    return;
  }

  // MC_VALUE
  header(g, p.editing ? "EDITING" : "VALUE");
  int16_t cx = TW / 2;
  if (p.scale == MS_LADDER)
  {
    // The value on top, then every step (vmax at the top, step 10) drawn as white at that level, so the ladder is
    // both the control and the sample; a triangle points at the current step.
    drawText(g, p.value, cx, 72, F_BIG, col(C_TEXT), C_BASELINE);
    const int16_t top = 86, row = 15;
    for (int16_t i = 0, val = p.vmax; val >= p.vmin && i < 10; i++, val -= 10)
    {
      int16_t y = top + i * row, cy = y + 6;
      bool cur = (val == p.v);
      if (cur)
        g.fillTriangle(3, cy - 5, 3, cy + 5, 10, cy, col(C_ACCENT));
      char lbl[5];
      snprintf(lbl, sizeof(lbl), "%d", val);
      drawText(g, lbl, 41, y + 11, cur ? F_LABEL_B : F_LABEL, col(cur ? C_TEXT : C_MUTED), R_BASELINE);
      g.fillSmoothRoundRect(46, y + 1, TW - MX - 46, 11, 4,
                            DisplayEffect::scaleColor(red ? 0xF800 : 0xFFFF, (uint8_t)((val * 255 + 50) / 100)), bg);
    }
    return;
  }
  if (p.scale == MS_HUE)
  {
    g.fillSmoothCircle(cx, 100, 38, col(C_LINE), bg);
    g.fillSmoothCircle(cx, 100, 34, trueCol24(p.color_rgb), col(C_LINE));
    drawText(g, p.value, cx, 162, F_LABEL_B, col(C_SOFT), C_BASELINE);
  }
  else
  {
    const GFXfont *f = fitFont(g, p.value, TW - 8, F_HUGE, F_BIG);
    drawText(g, p.value, cx, 116, f, col(C_TEXT), C_BASELINE);
    if (p.unit)
      drawText(g, p.unit, cx, 146, F_LABEL, col(C_MUTED), C_BASELINE);
  }

  const int16_t sx = 14, sw = TW - 28, sy = p.scale == MS_HUE ? 194 : 182;
  int32_t span = p.vmax - p.vmin;
  if (span <= 0)
    span = 1;
  int16_t vx = sx + (int32_t)(p.v - p.vmin) * sw / span;
  switch (p.scale)
  {
  case MS_BAR:
    g.fillSmoothRoundRect(sx, sy - 5, sw, 10, 5, col(C_LINE), bg);
    if (vx - sx >= 10)
      g.fillSmoothRoundRect(sx, sy - 5, vx - sx, 10, 5, col(C_ACCENT), col(C_LINE));
    break;
  case MS_STEPS:
  {
    int16_t n = span + 1, gap = 3;
    int16_t w = (sw - (n - 1) * gap) / n;
    int16_t x = sx + (sw - (n * w + (n - 1) * gap)) / 2;
    for (int16_t i = 0; i < n; i++)
    {
      int16_t h = 6 + i * 18 / (n > 1 ? n - 1 : 1);
      g.fillRoundRect(x + i * (w + gap), sy + 6 - h, w, h, 2, col(i <= p.v - p.vmin ? C_ACCENT : C_LINE));
    }
    break;
  }
  case MS_CENTER:
  {
    int16_t mid = sx + sw / 2;
    g.fillRect(sx, sy - 1, sw, 3, col(C_LINE));
    g.fillRect(mid - 1, sy - 8, 2, 17, col(C_FAINT));
    for (int8_t k = -12; k <= 12; k += 6)
      if (k != 0)
        g.fillRect(sx + (k + 12) * sw / 24, sy - 4, 1, 9, col(C_FAINT));
    if (vx != mid)
      g.fillRect(vx < mid ? vx : mid, sy - 1, vx < mid ? mid - vx : vx - mid, 3, col(C_ACCENT));
    g.fillSmoothCircle(vx, sy, 7, col(C_ACCENT), bg);
    break;
  }
  case MS_HUE:
  {
    for (int16_t x = 0; x < sw; x++)
      g.drawFastVLine(sx + x, sy - 6, 12,
                      trueCol24(p.pixel_strip ? PixelFace::hueStrip((uint8_t)((uint32_t)x * 24 / sw))
                                              : menuPhaseToRgb((uint32_t)x * 768 / sw)));
    g.fillTriangle(vx - 6, sy - 16, vx + 6, sy - 16, vx, sy - 8, col(C_TEXT));
    g.drawRect(vx - 2, sy - 8, 5, 16, col(C_TEXT));
    break;
  }
  }
  if (p.scale_lo)
    drawText(g, p.scale_lo, sx, sy + 28, F_LABEL, col(C_MUTED), L_BASELINE);
  if (p.scale_mid)
    drawText(g, p.scale_mid, sx + sw / 2, sy + 28, F_LABEL, col(C_MUTED), C_BASELINE);
  if (p.scale_hi)
    drawText(g, p.scale_hi, sx + sw, sy + 28, F_LABEL, col(C_MUTED), R_BASELINE);
}

void MenuView::drawAbout(TFT_eSPI &g, const MenuPage &p)
{
  header(g, "ABOUT");
  const GFXfont *f = fitFont(g, p.about_head, TW - 2 * MX, F_BODY_B, F_LABEL_B);
  drawText(g, p.about_head, MX, 68, f, col(C_ACCENT), L_BASELINE);
  drawWrapped(g, p.about, MX, 100, TW - 2 * MX, 22, F_LABEL, col(C_SOFT), 6);
}

void MenuView::drawGlow(TFT_eSPI &g, int16_t cx, int16_t cy, int16_t r, uint16_t c)
{
  uint16_t bg = col(C_BG);
  // soft halo: rings blended from the background towards the colour
  for (int16_t i = 0; i < 6; i++)
  {
    int16_t rr = r - i * (r / 3) / 6;
    uint8_t a = 20 + i * 18;
    g.fillCircle(cx, cy, rr, g.alphaBlend(a, c, bg));
  }
  g.fillSmoothCircle(cx, cy, r * 2 / 3, c, g.alphaBlend(110, c, bg));
}

void MenuView::drawPreview(TFT_eSPI &g, const MenuPage &p, uint8_t tube)
{
  uint16_t bg = col(C_BG);
  int16_t cx = TW / 2;
  switch (p.preview)
  {
  case MV_ITEM:
    if (tube != 3)
      return;
    header(g, "SHOWS");
    drawText(g, p.item_kind, cx, 96, F_LABEL, col(C_MUTED), C_BASELINE);
    drawText(g, p.item_name, cx, 136, fitFont(g, p.item_name, TW - 8, F_BIG, F_BODY_B), col(C_ACCENT), C_BASELINE);
    {
      char buf[12];
      snprintf(buf, sizeof(buf), "%u of %u", p.item_pos + 1, p.item_count);
      drawText(g, buf, cx, 166, F_LABEL, col(C_MUTED), C_BASELINE);
    }
    return;

  case MV_VARIANT:
  {
    if (p.item_kind[0] == 'C') // clock face: its minutes in the chosen variant, drawn by the face itself
    {
      DisplayEffect *e = createItem(UI_MODE_FACES, p.face);
      if (e == nullptr)
        return;
      e->begin(tfts);
      e->setVariant(p.variant);
      g.fillRect(0, 0, TW, TH, TFT_BLACK);
      if (tube == 3)
        static_cast<ClockFaceBase *>(e)->drawDigitPreview(g, 3, p.time_m / 10);
      else
        static_cast<ClockFaceBase *>(e)->drawDigitPreview(g, 4, p.time_m % 10);
      delete e;
      return;
    }
    // Effect: a full-screen animation cannot be drawn into one tube, so show what is chosen.
    if (tube != 3)
      return;
    header(g, "PALETTE");
    drawText(g, p.item_name, cx, 96, F_LABEL, col(C_MUTED), C_BASELINE);
    drawText(g, p.note_variant_name, cx, 136, fitFont(g, p.note_variant_name, TW - 8, F_BIG, F_BODY_B), col(C_ACCENT),
             C_BASELINE);
    {
      char buf[12];
      snprintf(buf, sizeof(buf), "%u of %u", p.item_pos + 1, p.item_count);
      drawText(g, buf, cx, 166, F_LABEL, col(C_MUTED), C_BASELINE);
    }
    return;
  }

  case MV_FACE:
  {
    // The minutes of the current clock face (tubes 3 and 4 of the face), drawn by the face itself, so this is
    // exactly how the clock will look at the chosen brightness and night mode.
    DisplayEffect *e = createItem(UI_MODE_FACES, p.face);
    if (e == nullptr)
      return;
    e->begin(tfts);
    e->setVariant(p.variant);
    g.fillRect(0, 0, TW, TH, TFT_BLACK);
    if (tube == 3)
      static_cast<ClockFaceBase *>(e)->drawDigitPreview(g, 3, p.time_m / 10);
    else
      static_cast<ClockFaceBase *>(e)->drawDigitPreview(g, 4, p.time_m % 10);
    delete e;
    return;
  }
    header(g, "SAMPLE");
    // White at each brightness step (10..100 %), drawn at that level rather than the current one,
    // with its value on the left; a triangle points at the current step.
    for (uint8_t i = 0; i < 10; i++)
    {
      uint8_t pct = 100 - i * 10;
      int16_t y = 42 + i * 19, cy = y + 8;
      bool cur = (pct == p.v);
      if (cur)
        g.fillTriangle(2, cy - 6, 2, cy + 6, 10, cy, col(C_ACCENT));
      char lbl[5];
      snprintf(lbl, sizeof(lbl), "%u", pct);
      drawText(g, lbl, 41, y + 13, cur ? F_LABEL_B : F_LABEL, col(cur ? C_TEXT : C_MUTED), R_BASELINE);
      g.fillSmoothRoundRect(46, y + 1, TW - MX - 46, 14, 4,
                            DisplayEffect::scaleColor(red ? 0xF800 : 0xFFFF, (uint8_t)((pct * 255 + 50) / 100)), bg);
    }
    return;

  case MV_INFO:
    if (tube == 3)
    {
      DisplayEffect *e = createItem(UI_MODE_FACES, p.face);
      if (e != nullptr)
      {
        e->begin(tfts);
        e->setVariant(p.variant);
        g.fillRect(0, 0, TW, TH, TFT_BLACK);
        static_cast<ClockFaceBase *>(e)->drawInfoPreview(g, p.info_kind, p.info_left); // all faces are ClockFaceBase
        delete e;
      }
      return;
    }
    header(g, "POSITION");
    {
      const int16_t w = 14, h = 30, gap = 5;
      int16_t x0 = (TW - (6 * w + 5 * gap)) / 2;
      // the tube this panel really sits on in the chosen layout
      uint8_t hi = ClockFaceBase::slotTube(p.layout, p.info_left ? ClockFaceBase::SLOT_INFO_L : ClockFaceBase::SLOT_INFO_R);
      for (uint8_t i = 0; i < 6; i++)
      {
        int16_t x = x0 + i * (w + gap);
        if (i == hi)
          g.fillSmoothRoundRect(x, 96, w, h, 3, col(C_ACCENT), bg);
        else
          g.fillSmoothRoundRect(x, 96, w, h, 3, col(C_LINE), bg);
      }
      int16_t ax = x0 + hi * (w + gap) + w / 2;
      g.fillTriangle(ax - 6, 140, ax + 6, 140, ax, 132, col(C_ACCENT));
      char nth[8];
      snprintf(nth, sizeof(nth), "Tube %u", hi + 1);
      drawText(g, hi == 0 ? "Leftmost" : hi == 5 ? "Rightmost" : nth, cx, 172, F_BODY_B, col(C_TEXT), C_BASELINE);
      drawText(g, hi == 0 || hi == 5 ? "tube" : "from the left", cx, 196, F_LABEL, col(C_MUTED), C_BASELINE);
    }
    return;

  case MV_LAYOUT:
  {
    if (tube != 3)
      return;
    header(g, "TUBES");
    // six tubes; the two panels filled (L / R), the digits as outlines with H H M M
    const int16_t w = 19, h = 46, gap = 3;
    const int16_t x0 = (TW - (6 * w + 5 * gap)) / 2, y0 = 92;
    static const char *const SLOT_LABEL[NUM_DIGITS] = {"L", "H", "H", "M", "M", "R"};
    for (uint8_t s = 0; s < NUM_DIGITS; s++)
    {
      const uint8_t t = ClockFaceBase::slotTube(p.layout, s);
      const int16_t x = x0 + t * (w + gap);
      const bool panel = (s == ClockFaceBase::SLOT_INFO_L || s == ClockFaceBase::SLOT_INFO_R);
      if (panel)
        g.fillSmoothRoundRect(x, y0, w, h, 3, col(C_ACCENT), bg);
      else
      {
        g.fillSmoothRoundRect(x, y0, w, h, 3, col(C_LINE), bg);
        g.fillSmoothRoundRect(x + 2, y0 + 2, w - 4, h - 4, 2, bg, col(C_LINE));
      }
      drawText(g, SLOT_LABEL[s], x + w / 2, y0 + h / 2 + 6, F_LABEL_B, panel ? col(C_INK) : col(C_MUTED), C_BASELINE);
    }
    drawText(g, "1  2  3  4  5  6", cx, y0 + h + 24, F_LABEL, col(C_MUTED), C_BASELINE);
    return;
  }

  case MV_NIGHT:
  {
    if (tube != 3)
      return;
    header(g, "NIGHT");
    int16_t cy = 116, r = 46;
    uint16_t ring = col(C_LINE);
    uint16_t win = col(p.night_on ? C_NIGHT : C_FAINT);
    g.drawSmoothArc(cx, cy, r, r - 9, 0, 360, ring, bg, false);
    if (p.night_from != p.night_to)
    {
      // 24 h dial, 0 h at the top. TFT_eSPI angles: 0 = 6 o'clock, clockwise.
      uint32_t a0 = (p.night_from * 15 + 180) % 360, a1 = (p.night_to * 15 + 180) % 360;
      if (a0 == a1)
        a1 = (a1 + 359) % 360;
      g.drawSmoothArc(cx, cy, r, r - 9, a0, a1, win, ring, true);
    }
    // current hour marker
    float ang = (p.hour24 * 15) * DEG_TO_RAD;
    g.fillSmoothCircle(cx + (int16_t)(sinf(ang) * (r + 1 - 5)), cy - (int16_t)(cosf(ang) * (r + 1 - 5)), 4,
                       col(C_TEXT), win);
    drawText(g, "0", cx, cy - r + 28, F_LABEL, col(C_MUTED), C_BASELINE);
    drawText(g, "12", cx, cy + r - 16, F_LABEL, col(C_MUTED), C_BASELINE);
    drawText(g, "6", cx + r - 20, cy + 6, F_LABEL, col(C_MUTED), C_BASELINE);
    drawText(g, "18", cx - r + 22, cy + 6, F_LABEL, col(C_MUTED), C_BASELINE);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02u:00 - %02u:00", p.night_from, p.night_to);
    drawText(g, buf, cx, 196, F_LABEL_B, col(C_TEXT), C_BASELINE);
    drawText(g, !p.night_on ? "off" : (p.night_active ? "active now" : "not now"), cx, 220, F_LABEL,
             col(p.night_active ? C_NIGHT : C_MUTED), C_BASELINE);
    return;
  }

  case MV_LEDS:
  {
    if (tube != 3)
      return;
    header(g, "LEDS");
    for (uint8_t i = 0; i < 6; i++)
    {
      uint32_t c = p.color_rgb;
      uint8_t a = 255;
      switch (p.pattern)
      {
      case 0: // dark
      case 6: // auto: colours come from the items (none designed yet), level from the remote
        a = 0;
        break;
      case 1: // test
        c = (i % 3 == 0) ? 0xFF0000 : (i % 3 == 1) ? 0x00FF00 : 0x0000FF;
        break;
      case 3: // rainbow
        c = menuPhaseToRgb(i * 128);
        break;
      case 4: // pulse
        a = 255 - abs(i - 2) * 70;
        break;
      case 5: // breath
        a = 60 + i * 39;
        break;
      default:
        break;
      }
      int16_t y = 56 + i * 31;
      if (a == 0)
      {
        g.fillSmoothCircle(cx, y, 10, col(C_LINE), bg);
        g.fillSmoothCircle(cx, y, 8, bg, col(C_LINE));
        continue;
      }
      uint16_t cc = g.alphaBlend(a, trueCol24(c), bg);
      g.fillSmoothCircle(cx, y, 14, g.alphaBlend(60, cc, bg), bg);
      g.fillSmoothCircle(cx, y, 9, cc, g.alphaBlend(60, cc, bg));
    }
    return;
  }

  case MV_GLOW:
  {
    if (tube != 3)
      return;
    header(g, "LEDS");
    // LED drive level: 0xFF >> (7 - intensity), shown on a gentler curve so low levels stay visible
    uint8_t a = 50 + (uint16_t)p.intensity * 205 / 7;
    drawGlow(g, cx, 120, 52, g.alphaBlend(a, trueCol24(p.color_rgb), bg));
    char buf[12];
    snprintf(buf, sizeof(buf), "level %u", p.intensity);
    drawText(g, buf, cx, 220, F_LABEL, col(C_MUTED), C_BASELINE);
    return;
  }

  case MV_TIME:
    drawTime(g, p, tube);
    return;

  case MV_NETWORK:
    if (tube != 3)
      return;
    header(g, "CONNECT");
    drawText(g, "1  Join Wi-Fi", MX, 66, F_LABEL, col(C_MUTED), L_BASELINE);
    {
      // network name, split after the '-' if it is too long for one line
      g.setFreeFont(F_LABEL_B);
      const char *dash = strchr(p.net_name, '-');
      if (g.textWidth(p.net_name) > TW - 2 * MX && dash != nullptr)
      {
        char a[24];
        snprintf(a, sizeof(a), "%.*s", (int)(dash - p.net_name + 1), p.net_name);
        drawText(g, a, MX, 90, F_LABEL_B, col(C_TEXT), L_BASELINE);
        drawText(g, dash + 1, MX, 110, F_LABEL_B, col(C_TEXT), L_BASELINE);
      }
      else
        drawText(g, p.net_name, MX, 92, fitFont(g, p.net_name, TW - 2 * MX, F_LABEL_B, F_LABEL), col(C_TEXT), L_BASELINE);
    }
    drawText(g, "2  Open", MX, 146, F_LABEL, col(C_MUTED), L_BASELINE);
    drawText(g, "192.168.4.1", MX, 170, F_LABEL_B, col(C_ACCENT), L_BASELINE);
    drawText(g, "in a browser", MX, 192, F_LABEL, col(C_MUTED), L_BASELINE);
    return;

  default:
    return;
  }
}

static const uint8_t SEG_MASK[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

// Seven segment digit with rounded segments; digit > 9 = all segments off.
void MenuView::drawSegDigit(TFT_eSPI &g, int16_t x, int16_t y, int16_t w, int16_t h, int16_t t, uint8_t digit,
                            uint16_t on, uint16_t off)
{
  uint8_t m = digit <= 9 ? SEG_MASK[digit] : 0;
  const int16_t gp = 2, half = h / 2;
  struct R
  {
    int16_t x, y, w, h;
  } s[7] = {
      {(int16_t)(x + t / 2 + gp), y, (int16_t)(w - t - 2 * gp), t},                                       // a
      {(int16_t)(x + w - t), (int16_t)(y + t / 2 + gp), t, (int16_t)(half - t / 2 - 2 * gp)},             // b
      {(int16_t)(x + w - t), (int16_t)(y + half + gp), t, (int16_t)(half - t / 2 - 2 * gp)},              // c
      {(int16_t)(x + t / 2 + gp), (int16_t)(y + h - t), (int16_t)(w - t - 2 * gp), t},                    // d
      {x, (int16_t)(y + half + gp), t, (int16_t)(half - t / 2 - 2 * gp)},                                 // e
      {x, (int16_t)(y + t / 2 + gp), t, (int16_t)(half - t / 2 - 2 * gp)},                                // f
      {(int16_t)(x + t / 2 + gp), (int16_t)(y + half - t / 2), (int16_t)(w - t - 2 * gp), t},             // g
  };
  uint16_t bg = col(C_BG);
  for (uint8_t i = 0; i < 7; i++)
    g.fillSmoothRoundRect(s[i].x, s[i].y, s[i].w, s[i].h, t / 2, (m & (1 << i)) ? on : off, bg);
}

void MenuView::drawTime(TFT_eSPI &g, const MenuPage &p, uint8_t tube)
{
  uint16_t on = col(C_TEXT), off = col(C_GHOST);
  const int16_t w = 52, h = 108, t = 11, y = 62;
  if (tube == 3)
  {
    header(g, p.time_caption);
    uint8_t tens = p.time_h / 10, ones = p.time_h % 10;
    drawSegDigit(g, 10, y, w, h, t, p.time_blank_tens ? 10 : tens, on, off);
    drawSegDigit(g, TW - 10 - w, y, w, h, t, ones, on, off);
  }
  else
  {
    header(g, "");
    drawSegDigit(g, 10, y, w, h, t, p.time_m / 10, on, off);
    drawSegDigit(g, TW - 10 - w, y, w, h, t, p.time_m % 10, on, off);
    if (p.time_suffix)
      drawText(g, p.time_suffix, TW - MX, 214, F_BODY_B, col(C_ACCENT), R_BASELINE);
  }
}

void MenuView::drawKeyIcon(TFT_eSPI &g, uint8_t icon, int16_t cx, int16_t cy, uint16_t c, uint16_t bg)
{
  switch (icon)
  {
  case KI_LEFT:
    g.fillTriangle(cx - 5, cy, cx + 4, cy - 6, cx + 4, cy + 6, c);
    break;
  case KI_RIGHT:
    g.fillTriangle(cx + 5, cy, cx - 4, cy - 6, cx - 4, cy + 6, c);
    break;
  case KI_UP:
    g.fillTriangle(cx, cy - 5, cx - 6, cy + 4, cx + 6, cy + 4, c);
    break;
  case KI_DOWN:
    g.fillTriangle(cx, cy + 5, cx - 6, cy - 4, cx + 6, cy - 4, c);
    break;
  case KI_MINUS:
    g.fillRect(cx - 6, cy - 1, 13, 3, c);
    break;
  case KI_PLUS:
    g.fillRect(cx - 6, cy - 1, 13, 3, c);
    g.fillRect(cx - 1, cy - 6, 3, 13, c);
    break;
  case KI_OPEN: // arrow into the item
    g.fillRect(cx - 6, cy - 1, 7, 3, c);
    g.fillTriangle(cx + 6, cy, cx, cy - 6, cx, cy + 6, c);
    break;
  case KI_DONE: // check mark
    g.drawWideLine(cx - 6, cy, cx - 2, cy + 4, 2.5f, c, bg);
    g.drawWideLine(cx - 2, cy + 4, cx + 6, cy - 5, 2.5f, c, bg);
    break;
  case KI_BACK: // arrow back to the list
    g.fillRect(cx - 1, cy - 1, 7, 3, c);
    g.fillTriangle(cx - 6, cy, cx, cy - 6, cx, cy + 6, c);
    break;
  case KI_EXIT: // cross
    g.drawWideLine(cx - 5, cy - 5, cx + 5, cy + 5, 2.5f, c, bg);
    g.drawWideLine(cx - 5, cy + 5, cx + 5, cy - 5, 2.5f, c, bg);
    break;
  default:
    break;
  }
}

void MenuView::drawKeys(TFT_eSPI &g, const MenuPage &p)
{
  // Four rows, one per button, left to right on the clock. Each row: a big letter, a glyph telling the kind
  // of action, the action in bold and what it leads to. The main action(s) of the current level are filled.
  header(g, p.editing ? "ADJUST" : "NAVIGATE"); // what B/C do on this level
  static const char *const LETTER[4] = {"A", "B", "C", "D"};
  uint16_t bg = col(C_BG);
  for (uint8_t i = 0; i < 4; i++)
  {
    int16_t top = 40 + i * 50;
    if (i > 0)
      g.drawFastHLine(MX, top, TW - 2 * MX, col(C_GHOST));
    const int16_t ks = 34, kx = 4, ky = top + 8;
    bool used = p.keys[i] != nullptr;
    bool main_key = (p.key_accent >> i) & 1;
    uint16_t letter;
    if (!used)
    {
      g.drawSmoothRoundRect(kx, ky, 8, 7, ks, ks, col(C_LINE), bg);
      letter = col(C_FAINT);
    }
    else if (main_key)
    {
      g.fillSmoothRoundRect(kx, ky, ks, ks, 8, col(C_ACCENT), bg);
      letter = col(C_INK);
    }
    else
    {
      g.fillSmoothRoundRect(kx, ky, ks, ks, 8, col(C_FAINT), bg);
      g.fillSmoothRoundRect(kx + 2, ky + 2, ks - 4, ks - 4, 6, col(C_CARD), col(C_FAINT));
      letter = col(C_TEXT);
    }
    drawText(g, LETTER[i], kx + ks / 2, ky + ks / 2 + 8, F_BODY_B, letter, C_BASELINE);
    if (!used)
      continue;

    const int16_t ix = kx + ks + 11, tx = ix + 11, tw = TW - tx - 2;
    uint16_t icon_col = col(main_key ? C_ACCENT : C_SOFT);
    drawKeyIcon(g, p.key_icon[i], ix, top + 19, icon_col, bg);
    drawText(g, p.keys[i], tx, top + 25, fitFont(g, p.keys[i], tw, F_BODY_B, F_LABEL_B), col(C_TEXT), L_BASELINE);
    if (p.key_sub[i])
      drawText(g, p.key_sub[i], kx + ks + 4, top + 44, fitFont(g, p.key_sub[i], TW - kx - ks - 5, F_LABEL),
               col(C_SOFT), L_BASELINE);
  }
}

// ---------------------------------------------------------------- icons (about 56 x 56, centered at cx, cy)
void MenuView::drawIcon(TFT_eSPI &g, uint8_t icon, int16_t cx, int16_t cy)
{
  uint16_t a = col(C_ACCENT), bg = col(C_CARD), faint = col(C_FAINT);
  switch (icon)
  {
  case MI_MODE:
    for (uint8_t i = 0; i < 4; i++)
    {
      int16_t x = cx - 21 + (i % 2) * 23, y = cy - 21 + (i / 2) * 23;
      g.fillSmoothRoundRect(x, y, 19, 19, 5, i == 3 ? faint : a, bg);
    }
    break;
  case MI_PALETTE:
  {
    uint16_t soft = col(C_SOFT);
    g.fillSmoothCircle(cx - 10, cy + 8, 13, a, bg);
    g.fillSmoothCircle(cx + 10, cy + 8, 13, soft, bg);
    g.fillSmoothCircle(cx, cy - 11, 13, faint, bg);
    break;
  }
  case MI_SUN:
    g.fillSmoothCircle(cx, cy, 11, a, bg);
    for (uint8_t i = 0; i < 8; i++)
    {
      float ang = i * 45 * DEG_TO_RAD;
      float s = sinf(ang), c = cosf(ang);
      g.drawWideLine(cx + s * 17, cy - c * 17, cx + s * 24, cy - c * 24, 4, a, bg);
    }
    break;
  case MI_TUBE_LEFT:
  case MI_TUBE_RIGHT:
  {
    const int16_t w = 7, h = 24, gap = 3;
    int16_t x0 = cx - (6 * w + 5 * gap) / 2;
    uint8_t hi = icon == MI_TUBE_LEFT ? 0 : 5;
    for (uint8_t i = 0; i < 6; i++)
      g.fillSmoothRoundRect(x0 + i * (w + gap), cy - h / 2, w, h, 2, i == hi ? a : faint, bg);
    break;
  }
  case MI_LAYOUT:
  { // six tubes, the two panels moved together to one side, an arrow under them
    const int16_t w = 7, h = 24, gap = 3;
    int16_t x0 = cx - (6 * w + 5 * gap) / 2;
    for (uint8_t i = 0; i < 6; i++)
      g.fillSmoothRoundRect(x0 + i * (w + gap), cy - h / 2 - 4, w, h, 2, i >= 4 ? a : faint, bg);
    const int16_t ay = cy + h / 2 + 6;
    g.fillRect(x0, ay - 1, 6 * w + 5 * gap - 6, 3, a);
    g.fillTriangle(x0 + 6 * w + 5 * gap, ay, x0 + 6 * w + 5 * gap - 8, ay - 5, x0 + 6 * w + 5 * gap - 8, ay + 5, a);
    break;
  }
  case MI_MOON:
    g.fillSmoothCircle(cx - 2, cy + 2, 21, a, bg);
    g.fillSmoothCircle(cx + 9, cy - 7, 18, bg); // blend with what is below
    break;
  case MI_PATTERN:
    for (uint8_t i = 0; i < 5; i++)
    {
      float y = cy + sinf(i * 1.3f - 0.6f) * 11;
      g.fillSmoothCircle(cx - 24 + i * 12, (int16_t)y, 5, i % 2 ? faint : a, bg);
    }
    break;
  case MI_COLOR:
    for (uint8_t i = 0; i < 12; i++)
    {
      float ang = i * 30 * DEG_TO_RAD;
      g.fillSmoothCircle(cx + (int16_t)(sinf(ang) * 20), cy - (int16_t)(cosf(ang) * 20), 5,
                         col24(menuPhaseToRgb(i * 64)), bg);
    }
    break;
  case MI_INTENSITY:
    for (uint8_t i = 0; i < 5; i++)
    {
      int16_t h = 8 + i * 7;
      g.fillSmoothRoundRect(cx - 27 + i * 11, cy + 17 - h, 8, h, 2, i < 4 ? a : faint, bg);
    }
    break;
  case MI_CLOCK:
    g.drawSmoothArc(cx, cy, 24, 20, 0, 360, a, bg, false);
    g.drawWideLine(cx, cy, cx, cy - 14, 4, a, bg);
    g.drawWideLine(cx, cy, cx + 10, cy + 4, 4, a, bg);
    g.fillSmoothCircle(cx, cy, 3, a, bg);
    break;
  case MI_ZERO:
    drawText(g, "0", cx - 1, cy + 13, F_BIG, faint, R_BASELINE);
    drawText(g, "7", cx + 1, cy + 13, F_BIG, a, L_BASELINE);
    break;
  case MI_GLOBE:
    g.drawSmoothArc(cx, cy, 24, 21, 0, 360, a, bg, false);
    g.drawEllipse(cx, cy, 10, 22, a);
    g.drawEllipse(cx, cy, 11, 22, a);
    g.fillRect(cx - 22, cy - 1, 45, 2, a);
    g.fillRect(cx - 19, cy - 12, 39, 2, a);
    g.fillRect(cx - 19, cy + 11, 39, 2, a);
    break;
  case MI_WIFI:
  default:
    for (uint8_t i = 0; i < 3; i++)
    {
      int16_t r = 13 + i * 10;
      g.drawSmoothArc(cx, cy + 16, r, r - 5, 135, 225, a, bg, true);
    }
    g.fillSmoothCircle(cx, cy + 14, 4, a, bg);
    break;
  }
}
