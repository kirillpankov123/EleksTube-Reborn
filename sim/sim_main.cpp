/*
 * PR1 browser simulator (WebAssembly).
 *
 * Runs the REAL firmware drawing code (faces, effects, DisplayEffect/ClockFaceBase, TFT_eSPI with its
 * fonts and sprites) in the browser. Only the hardware is replaced:
 *   - SPI bus + DC pin  -> an ST7789 emulator that decodes CASET/RASET/RAMWR into six framebuffers
 *   - ChipSelect        -> which of the six emulated displays receive the bytes
 *   - Clock             -> time pushed in from JavaScript (sim/shim/Clock.h)
 *   - Arduino runtime   -> millis(), random(), ... (below)
 * JavaScript reads the framebuffers (RGB565, 135x240 each) and paints them on a canvas.
 */

#include <emscripten.h>
#include <emscripten/emscripten.h>
#include "GLOBAL_DEFINES.h"
#include "TFTs.h"
#include "Clock.h"
#include "UiState.h"
#include "Items.h"
#include "PixelFace.h"
#include <Preferences.h>
#include "DisplayEffect.h"
#include "MenuView.h"
#include "Ambient.h"

// ---------------------------------------------------------------- Arduino runtime
SimSerial Serial;
SPIClass SPI;
fs::FS LittleFS;

size_t SimSerial::write(uint8_t c)
{
  putchar(c);
  return 1;
}
int SimSerial::printf(const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  int n = vprintf(fmt, ap);
  va_end(ap);
  return n;
}

uint32_t millis() { return (uint32_t)emscripten_get_now(); }
uint32_t micros() { return (uint32_t)(emscripten_get_now() * 1000.0); }
void delay(uint32_t) {}
void delayMicroseconds(uint32_t) {}
void yield() {}

static uint32_t rng_state = 0x12345678;
uint32_t esp_random()
{
  // xorshift32
  uint32_t x = rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rng_state = x;
  return x;
}
void randomSeed(unsigned long seed) { rng_state = seed ? (uint32_t)seed : 1; }
long random(long howbig) { return howbig <= 0 ? 0 : (long)(esp_random() % (uint32_t)howbig); }
long random(long howsmall, long howbig) { return howsmall >= howbig ? howsmall : howsmall + random(howbig - howsmall); }
extern "C" char *ultoa(unsigned long v, char *str, int base)
{
  char tmp[34];
  int i = 0;
  if (base < 2 || base > 36)
    base = 10;
  do
  {
    int d = v % base;
    tmp[i++] = d < 10 ? '0' + d : 'a' + d - 10;
    v /= base;
  } while (v);
  int j = 0;
  while (i)
    str[j++] = tmp[--i];
  str[j] = 0;
  return str;
}
extern "C" char *ltoa(long v, char *str, int base)
{
  if (v < 0 && base == 10)
  {
    str[0] = '-';
    ultoa((unsigned long)(-v), str + 1, base);
    return str;
  }
  return ultoa((unsigned long)v, str, base);
}
extern "C" char *itoa(int v, char *str, int base) { return ltoa(v, str, base); }

long map(long x, long in_min, long in_max, long out_min, long out_max)
{
  return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

// ---------------------------------------------------------------- ST7789 emulator
static const int W = DisplayEffect::SCREEN_W;  // 135
static const int H = DisplayEffect::SCREEN_H;  // 240
static const int COLSTART = 52, ROWSTART = 40; // CGRAM offsets TFT_eSPI uses for a 135x240 ST7789 (rotation 0)

static uint16_t fb[NUM_DIGITS][W * H];
static uint32_t fb_frame[NUM_DIGITS]; // incremented on every write, so JS repaints only changed screens
static uint8_t cs_mask = 0;           // bit s = screen s (0 = leftmost) receives the bus

static bool dc_data = true;
static uint8_t cmd = 0;
static int param_idx = 0;
static uint16_t xs = 0, xe = 0, ys = 0, ye = 0, cx = 0, cy = 0;
static uint8_t px_hi = 0;
static bool px_half = false;

void pinMode(uint8_t, uint8_t) {}
int digitalRead(uint8_t) { return 0; }
void digitalWrite(uint8_t pin, uint8_t val)
{
  if (pin == TFT_DC)
    dc_data = val != 0;
}

static void writePixel(uint16_t c)
{
  int x = (int)cx - COLSTART, y = (int)cy - ROWSTART;
  if (x >= 0 && x < W && y >= 0 && y < H && cs_mask)
  {
    for (int s = 0; s < NUM_DIGITS; s++)
      if (cs_mask & (1 << s))
      {
        fb[s][y * W + x] = c;
        fb_frame[s]++;
      }
  }
  if (++cx > xe)
  {
    cx = xs;
    if (++cy > ye)
      cy = ys;
  }
}

void simSpiByte(uint8_t b)
{
  if (!dc_data)
  {
    cmd = b;
    param_idx = 0;
    px_half = false;
    if (cmd == 0x2C) // RAMWR
    {
      cx = xs;
      cy = ys;
    }
    return;
  }
  switch (cmd)
  {
  case 0x2A: // CASET
    switch (param_idx++)
    {
    case 0: xs = (uint16_t)b << 8; break;
    case 1: xs |= b; break;
    case 2: xe = (uint16_t)b << 8; break;
    case 3: xe |= b; break;
    }
    break;
  case 0x2B: // RASET
    switch (param_idx++)
    {
    case 0: ys = (uint16_t)b << 8; break;
    case 1: ys |= b; break;
    case 2: ye = (uint16_t)b << 8; break;
    case 3: ye |= b; break;
    }
    break;
  case 0x2C: // RAMWR: 16 bit pixels, high byte first
    if (!px_half)
    {
      px_hi = b;
      px_half = true;
    }
    else
    {
      px_half = false;
      writePixel(((uint16_t)px_hi << 8) | b);
    }
    break;
  default:
    break; // init / MADCTL / ... parameters: ignored
  }
}

// ---------------------------------------------------------------- ChipSelect (six emulated displays)
static uint8_t digitToScreen(uint8_t digit)
{
  return (HOURS_TENS > SECONDS_ONES) ? (HOURS_TENS - digit) : (digit - HOURS_TENS);
}
void ChipSelect::begin() { clear(); }
void ChipSelect::update()
{
  cs_mask = 0;
  for (uint8_t d = 0; d < NUM_DIGITS; d++)
    if (digits_map & (1 << d))
      cs_mask |= 1 << digitToScreen(d);
}
void ChipSelect::setDigit(uint8_t digit, bool update_)
{
  digits_map = 1 << digit;
  if (update_)
    update();
}
void ChipSelect::setAll(bool update_)
{
  digits_map = all_on;
  if (update_)
    update();
}
void ChipSelect::clear(bool update_)
{
  digits_map = all_off;
  if (update_)
    update();
}
void ChipSelect::reclaimPins() {}
void ChipSelect::enableAllCSPins() {}
void ChipSelect::disableAllCSPins() {}

// ---------------------------------------------------------------- TFTs (only what the faces/effects need)
void TFTs::enableAllDisplays() { TFTsEnabled = true; }
void TFTs::disableAllDisplays() { TFTsEnabled = false; }

// ---------------------------------------------------------------- firmware globals
TFTs tfts;
Clock uclock;

bool uiNightRedActive() { return ui.nightRedActive(uclock.getHour24()); }
uint8_t uiScreenLevel(uint8_t day_level) { return ui.screenLevel(uclock.getHour24(), day_level); }

static DisplayEffect *current = nullptr;
static int cur_mode = -1, cur_idx = -1;

static void stopCurrent()
{
  if (current)
  {
    current->stop();
    delete current;
    current = nullptr;
  }
}

// ---------------------------------------------------------------- menu (same view as the firmware, fake model)
// Values the simulator does not otherwise have (backlights, UTC offset) live in a small fake model.
// Changes follow main.cpp's menu block.
static int sim_bri_pct = 60;
static MenuView menu_view;
static Ambient ambient;
static bool menu_on = false;
static int menu_page = 0; // index into MENU_PAGES
static bool menu_editing = false; // two levels like Menu.cpp: list (B/C browse) / editing (B/C change)
static uint32_t menu_last_refresh = 0;
static const MenuPageId MENU_PAGES[] = {MP_MODE, MP_VARIANT, MP_PIXEL_HUE, MP_BRIGHTNESS, MP_INFO_LEFT, MP_INFO_RIGHT, MP_LAYOUT, MP_NIGHT_RED,
                                        MP_PATTERN, MP_COLOR, MP_INTENSITY, MP_HOUR_FORMAT, MP_LEADING_ZERO,
                                        MP_TIME_ZONE, MP_WEB_SETUP};
static const int MENU_N = sizeof(MENU_PAGES) / sizeof(MENU_PAGES[0]);
// Palette (MP_VARIANT) is listed only while the current face/effect has more than one variant (Menu::isHidden).
static bool pageHidden(int i)
{
  const uint8_t idx = ui.mode ? ui.effect : ui.face;
  return (MENU_PAGES[i] == MP_VARIANT && itemVariantCount(ui.mode, idx) <= 1) ||
         (MENU_PAGES[i] == MP_PIXEL_HUE && !itemHasHue(ui.mode, idx, ui.variantOf(ui.mode, idx)));
}
static int pageStep(int i, int dir)
{
  for (int k = 0; k < MENU_N; k++)
  {
    i = (i + MENU_N + dir) % MENU_N;
    if (!pageHidden(i))
      break;
  }
  return i;
}
static int visibleCount()
{
  int n = 0;
  for (int i = 0; i < MENU_N; i++)
    n += !pageHidden(i);
  return n;
}
static int visibleIndex(int page) // 1-based
{
  int n = 0;
  for (int i = 0; i <= page; i++)
    n += !pageHidden(i);
  return n;
}
static const char *const FAKE_PATTERNS[] = {"Dark", "Test", "Constant", "Rainbow", "Pulse", "Breath", "Auto"};
static struct
{
  uint8_t pattern = 6;
  uint16_t color_phase = 96;
  uint8_t intensity = 5;
  int32_t utc = 3600; // fake UTC offset; the time from JavaScript is the local time at this offset
  int32_t utc_base = 3600;
} fake;

static uint8_t simLevel() { return uiScreenLevel(tfts.dimming); } // same as DisplayEffect::brightness()

static void menuRender(uint8_t mask)
{
  MenuValues v;
  v.ui_mode = ui.mode;
  v.face = ui.face;
  v.effect = ui.effect;
  v.face_variant = ui.variantOf(UI_MODE_FACES, ui.face);
  v.effect_variant = ui.variantOf(UI_MODE_EFFECTS, ui.effect);
  v.pixel_hue = ui.pixel_hue;
  v.brightness_pct = sim_bri_pct;
  v.info_left = ui.info_left;
  v.info_right = ui.info_right;
  v.layout = ui.layout;
  v.night_red = ui.night_red;
  v.night_from = ui.night_from;
  v.night_to = ui.night_to;
  v.night_active = uiNightRedActive();
  v.pattern = fake.pattern;
  v.num_patterns = 7;
  for (int i = 0; i < 7; i++)
    v.pattern_names[i] = FAKE_PATTERNS[i];
  v.color_phase = fake.color_phase;
  v.intensity = fake.intensity;
  v.twelve_hour = uclock.twelve_hour;
  v.blank_zero = uclock.blank_hours_zero;
  v.utc_offset_s = fake.utc;
  int32_t mins = ((int32_t)uclock.hour_ * 60 + uclock.minute_ + (fake.utc - fake.utc_base) / 60) % 1440;
  if (mins < 0)
    mins += 1440;
  v.hour24 = mins / 60;
  v.minute = mins % 60;
  v.device_name = "elekstube-a1b2c3";
  MenuPage p;
  menuBuildPage(MENU_PAGES[menu_page], visibleIndex(menu_page), visibleCount(), MENU_PAGES[pageStep(menu_page, -1)],
                MENU_PAGES[pageStep(menu_page, 1)], menu_editing, v, p);
  menu_view.show(p, simLevel(), uiNightRedActive(), mask);
}

static int32_t wrapOffset(int32_t o) // same wrap as main.cpp: past +12 h -> -12 h and back
{
  if (o > 43200)
    return -43200;
  if (o < -43200)
    return 43200;
  return o;
}

static void menuChange(int dir)
{
  switch (MENU_PAGES[menu_page])
  {
  case MP_MODE:
    ui.mode = ui.mode == UI_MODE_FACES ? UI_MODE_EFFECTS : UI_MODE_FACES;
    break;
  case MP_VARIANT:
  {
    uint8_t idx = ui.mode ? ui.effect : ui.face;
    uint8_t n = itemVariantCount(ui.mode, idx);
    ui.setVariantOf(ui.mode, idx, (ui.variantOf(ui.mode, idx) + n + (dir > 0 ? 1 : -1)) % n);
    break;
  }
  case MP_PIXEL_HUE:
    ui.pixel_hue = UiState::hueStep(ui.pixel_hue, dir);
    break;
  case MP_BRIGHTNESS:
    sim_bri_pct = constrain(((sim_bri_pct + 5) / 10) * 10 + dir * 10, 10, 100);
    tfts.dimming = (uint8_t)((sim_bri_pct * 255 + 50) / 100);
    break;
  case MP_INFO_LEFT:
    ui.info_left = (ui.info_left + INFO_NUM_KINDS + dir) % INFO_NUM_KINDS;
    break;
  case MP_INFO_RIGHT:
    ui.info_right = (ui.info_right + INFO_NUM_KINDS + dir) % INFO_NUM_KINDS;
    break;
  case MP_LAYOUT:
    ui.layout = UiState::layoutStep(ui.layout, dir);
    break;
  case MP_NIGHT_RED:
  {
    MenuValues nv;
    nv.night_red = ui.night_red;
    nv.night_from = ui.night_from;
    nv.night_to = ui.night_to;
    uint8_t n = menuNightCount(nv);
    menuNightApply((menuNightIndex(nv) + n + (dir > 0 ? 1 : -1)) % n, ui.night_red, ui.night_from, ui.night_to);
    break;
  }
  case MP_PATTERN:
    fake.pattern = (fake.pattern + 7 + dir) % 7;
    if (menuPatternHidden(FAKE_PATTERNS[fake.pattern]))
      fake.pattern = (fake.pattern + 7 + dir) % 7;
    break;
  case MP_COLOR:
    fake.color_phase = (fake.color_phase + 768 + dir * 16) % 768;
    break;
  case MP_INTENSITY:
    fake.intensity = (uint8_t)constrain((int)fake.intensity + dir, 0, 7);
    break;
  case MP_HOUR_FORMAT:
    uclock.twelve_hour = !uclock.twelve_hour;
    break;
  case MP_LEADING_ZERO:
    uclock.blank_hours_zero = !uclock.blank_hours_zero;
    break;
  case MP_TIME_ZONE:
    fake.utc = wrapOffset(fake.utc + dir * 900);
    break;
  default:
    break; // web setup: nothing to start in the simulator
  }
}

// Advance the LED layer (same call the clock makes every loop).
static void ledTick()
{
  ambient.update(millis(), current, cur_mode < 0 ? 0 : cur_mode, cur_idx < 0 ? 0 : cur_idx,
                 cur_mode < 0 ? 0 : ui.variantOf(cur_mode, cur_idx), ui.backlightLevel(uclock.getHour24()), ui.backlight);
}

// ---------------------------------------------------------------- API for JavaScript
extern "C"
{
  EMSCRIPTEN_KEEPALIVE void sim_init(uint32_t seed)
  {
    randomSeed(seed);
    tfts.chip_select.begin();
    tfts.init();
    tfts.enableAllDisplays();
    tfts.chip_select.setAll();
    tfts.fillScreen(TFT_BLACK);
    menu_view.begin(&tfts);
  }

  EMSCRIPTEN_KEEPALIVE void sim_set_time(int year, int month, int day, int weekday, int hour, int minute, int second)
  {
    uclock.time_set = true;
    uclock.year = year;
    uclock.month_ = month;
    uclock.day_ = day;
    uclock.weekday_ = weekday; // 1 = Sunday
    uclock.hour_ = hour;
    uclock.minute_ = minute;
    uclock.second_ = second;
  }

  // Everything that changes how items are drawn (same meaning as the MQTT state fields).
  // Effect speed in % (25..300), same as the "speed" field of the clock's state.
  EMSCRIPTEN_KEEPALIVE void sim_set_speed(int pct) { ui.effect_speed = (uint16_t)constrain(pct, 25, 300); }

  EMSCRIPTEN_KEEPALIVE void sim_set_config(int brightness_pct, int info_left, int info_right, int night_red,
                                           int night_from, int night_to, int night_level, int night_force,
                                           int twelve_hour, int blank_hours_zero)
  {
    brightness_pct = constrain(brightness_pct, 10, 100);
    sim_bri_pct = brightness_pct;
    tfts.dimming = (uint8_t)((brightness_pct * 255 + 50) / 100); // same as applyScreenBrightnessPct()
    ui.info_left = info_left < INFO_NUM_KINDS ? info_left : INFO_OFF;
    ui.info_right = info_right < INFO_NUM_KINDS ? info_right : INFO_OFF;
    ui.night_red = night_red != 0;
    ui.night_from = night_from % 24;
    ui.night_to = night_to % 24;
    ui.night_level = constrain(night_level, 10, 100);
    ui.night_force = night_force != 0;
    uclock.twelve_hour = twelve_hour != 0;
    uclock.blank_hours_zero = blank_hours_zero != 0;
  }

  // Where the side panels of the clock face sit (FaceLayout: 0 sides, 1 left, 2 right), same as the "layout" command.
  // A running face moves its tubes on the next step, like on the clock.
  EMSCRIPTEN_KEEPALIVE void sim_set_layout(int l) { ui.layout = (l >= 0 && l < LAYOUT_NUM) ? l : LAYOUT_SIDES; }
  EMSCRIPTEN_KEEPALIVE int sim_layout() { return ui.layout; }

  // Start item `idx` of `mode` (0 = clock faces, 1 = effects). Restarts it if `restart` or if it changed.
  EMSCRIPTEN_KEEPALIVE void sim_show(int mode, int idx, int restart)
  {
    if (menu_on)
    { // a new item closes the menu, like a remote command on the clock
      menu_view.close();
      menu_on = false;
      restart = 1;
    }
    if (!restart && mode == cur_mode && idx == cur_idx && current)
      return;
    stopCurrent();
    ui.mode = mode ? UI_MODE_EFFECTS : UI_MODE_FACES;
    if (mode)
      ui.effect = idx;
    else
      ui.face = idx;
    cur_mode = mode;
    cur_idx = idx;
    current = createItem(ui.mode, idx);
    if (current)
    {
      current->begin(&tfts);
      current->setVariant(ui.variantOf(ui.mode, idx)); // remembered variant of the item, clamped
      current->start();
    }
  }

  // Variant (colour theme) of the current item: remember it and restart the item in it (no-op if unchanged).
  EMSCRIPTEN_KEEPALIVE void sim_set_variant(int v)
  {
    if (cur_mode < 0)
      return;
    uint8_t n = itemVariantCount(cur_mode, cur_idx);
    uint8_t nv = (v >= 0 && v < n) ? v : 0;
    if (nv == ui.variantOf(cur_mode, cur_idx) && current)
      return;
    ui.setVariantOf(cur_mode, cur_idx, nv);
    sim_show(cur_mode, cur_idx, 1);
  }
  EMSCRIPTEN_KEEPALIVE int sim_variant() { return cur_mode < 0 ? 0 : ui.variantOf(cur_mode, cur_idx); }
  EMSCRIPTEN_KEEPALIVE int sim_variant_count(int mode, int idx) { return itemVariantCount(mode, idx); }
  EMSCRIPTEN_KEEPALIVE const char *sim_variant_name(int mode, int idx, int v) { return itemVariantName(mode, idx, v); }
  // Swatch colour k (0..2) of variant v of item (mode, idx) as 0xRRGGBB, -1 if there is none. Does not touch the running item.
  EMSCRIPTEN_KEEPALIVE int sim_item_variant_swatch(int mode, int idx, int v, int k)
  {
    uint32_t c[3];
    uint8_t n = (mode < 0 || idx < 0 || v < 0) ? 0 : itemVariantSwatches(mode, idx, v, c);
    return (k >= 0 && k < n) ? (int)c[k] : -1;
  }
  // Pixel hue family model: colour of role 0..7 for OKLCH hue `hue` (degrees), tile lightness cap lcap_milli/1000 (0: Custom).
  EMSCRIPTEN_KEEPALIVE int sim_pixel_model(float hue, int lcap_milli, int role) { return (int)PixelFace::modelColor(hue, lcap_milli / 1000.0f, role); }
  // Remote {"pixel_hue": h}: same UiState call as main.cpp, then the face restarts (Pixel in Custom).
  EMSCRIPTEN_KEEPALIVE void sim_pixel_hue(int h)
  {
    ui.setPixelHue(h);
    sim_show(UI_MODE_FACES, FACE_PIXEL, 1);
  }
  EMSCRIPTEN_KEEPALIVE int sim_pixel_hue_value() { return ui.pixel_hue; }
  // Web preview (the browser calls Module._sim_set_pixel_hue with the state's pixel_hue): mirror
  // the clock's hue WITHOUT the command's side effects (every state carries pixel_hue, also while another face runs, so
  // this must not switch to Pixel). Redraws only if Pixel is the running item. Before 06.12.2026 the hook did not
  // exist (only sim_pixel_hue), so the preview silently kept the default 280 (violet) whatever the clock said.
  EMSCRIPTEN_KEEPALIVE void sim_set_pixel_hue(int h)
  {
    const uint16_t nh = (uint16_t)(((h % 360) + 360) % 360);
    if (nh == ui.pixel_hue)
      return;
    ui.pixel_hue = nh;
    if (cur_mode == UI_MODE_FACES && cur_idx == FACE_PIXEL && current)
      sim_show(cur_mode, cur_idx, 1);
  }
  // NVS round trip (the Preferences shim keeps namespaces in memory): save, load, wipe everything stored.
  EMSCRIPTEN_KEEPALIVE void sim_ui_save() { ui.save(); }
  EMSCRIPTEN_KEEPALIVE void sim_ui_load() { ui.load(); }
  EMSCRIPTEN_KEEPALIVE void sim_ui_reset() { ui = UiState(); }
  EMSCRIPTEN_KEEPALIVE void sim_nvs_clear() { Preferences::simClear(); }
  // Same for the current item.
  EMSCRIPTEN_KEEPALIVE int sim_variant_swatch(int v, int k) { return cur_mode < 0 ? -1 : sim_item_variant_swatch(cur_mode, cur_idx, v, k); }

  // Side panels changed while a face is running: redraw from scratch (the real clock does the same).
  EMSCRIPTEN_KEEPALIVE void sim_restart() { sim_show(cur_mode, cur_idx, 1); }

  // ---- Backlight LEDs (Ambient layer, same code as the clock) ----
  // Switch + day level (0..100); the night level and window come from sim_set_config (night_level is the SCREEN night
  // level there, the LED night level is set separately by sim_set_backlight_night). Smoothed like on the clock: call
  // sim_tick for ~0.5 s of sim time to see the settled value.
  EMSCRIPTEN_KEEPALIVE void sim_set_backlight(int on, int level)
  {
    ui.backlight = on != 0;
    ui.bl_level = (uint8_t)constrain(level, 0, 100);
  }
  EMSCRIPTEN_KEEPALIVE void sim_set_backlight_night(int level) { ui.bl_night = (uint8_t)constrain(level, 0, 100); }
  // Test only: static colour (0xRRGGBB) for items that do not paint their LEDs, -1 = back to itemBacklight().
  EMSCRIPTEN_KEEPALIVE void sim_set_led_base(int rgb) { ambient.setTestBase(rgb); }
  // What LED t (0 = leftmost tube) shows: 0xRRGGBB, 8-bit LED values after the master level (linear light).
  EMSCRIPTEN_KEEPALIVE int sim_led(int t) { return (t >= 0 && t < Ambient::N) ? (int)ambient.led(t) : 0; }
  // Test hook: DisplayEffect::probe(k) of the running item (Rocket k=0: x of the guest, -1e9 = none).
  EMSCRIPTEN_KEEPALIVE float sim_probe(int k) { return current ? current->probe(k) : -1e9f; }
  EMSCRIPTEN_KEEPALIVE void sim_test(int cmd, float a, float b) { if (current) current->testCmd(cmd, a, b); }
  EMSCRIPTEN_KEEPALIVE int sim_led_level() { return ui.backlightLevel(uclock.getHour24()); }

  EMSCRIPTEN_KEEPALIVE void sim_tick()
  {
    ledTick();
    if (menu_on)
    { // live previews (seconds panel, local time) refresh like on the clock
      if (millis() - menu_last_refresh > 500)
      {
        menu_last_refresh = millis();
        menuRender(MenuView::PREVIEW_TUBES);
      }
      return;
    }
    if (current)
    {
      current->loop();
    }
  }

  EMSCRIPTEN_KEEPALIVE uint16_t *sim_fb(int screen) { return fb[screen % NUM_DIGITS]; }
  EMSCRIPTEN_KEEPALIVE uint32_t sim_frame(int screen) { return fb_frame[screen % NUM_DIGITS]; }
  EMSCRIPTEN_KEEPALIVE int sim_width() { return W; }
  EMSCRIPTEN_KEEPALIVE int sim_height() { return H; }
  // Physical gap between two tubes, in screen pixels: the preview draws the tubes this far apart.
  EMSCRIPTEN_KEEPALIVE int sim_gap() { return DisplayEffect::GAP_PHYS_PX; }
  EMSCRIPTEN_KEEPALIVE int sim_count(int mode) { return mode ? NUM_EFFECTS : NUM_FACES; }
  EMSCRIPTEN_KEEPALIVE const char *sim_name(int mode, int idx)
  {
    if (mode)
      return idx < NUM_EFFECTS ? EFFECT_NAMES[idx] : "";
    return idx < NUM_FACES ? FACE_NAMES[idx] : "";
  }
  EMSCRIPTEN_KEEPALIVE const char *sim_info_name(int kind) { return UiState::infoName(kind); }
  EMSCRIPTEN_KEEPALIVE const char *sim_build() { return __DATE__ " " __TIME__; }

  // ---- menu: open at a Menu::states value (1 = first item), same buttons as Menu.cpp:
  //   keys 0 = A (open menu / open item / back), 1 = B (previous / less), 2 = C (next / more), 3 = D (back / exit)
  EMSCRIPTEN_KEEPALIVE void sim_menu_open(int state)
  {
    int page = state <= 0 ? 0 : (state - 1) % MENU_N; // Menu::states value (same order as MENU_PAGES)
    if (pageHidden(page))
      page = pageStep(page, 1);
    if (!menu_on)
    {
      stopCurrent();
      menu_view.open();
      menu_on = true;
    }
    menu_page = page;
    menu_editing = false;
    menuRender(MenuView::ALL_TUBES);
  }

  EMSCRIPTEN_KEEPALIVE void sim_menu_close()
  {
    if (!menu_on)
      return;
    menu_view.close();
    menu_on = false;
    sim_show(ui.mode, ui.mode ? ui.effect : ui.face, 1); // like startCurrent() after the menu
  }

  EMSCRIPTEN_KEEPALIVE void sim_menu_key(int key)
  {
    if (!menu_on)
    {
      if (key == 0)
        sim_menu_open(1); // A opens the menu (B/C switch the face outside the menu: done in JavaScript)
      return;
    }
    bool action = MENU_PAGES[menu_page] == MP_WEB_SETUP;
    if (!menu_editing)
    {
      switch (key)
      {
      case 0:
        if (!action) // web setup: nothing to start in the simulator
          menu_editing = true;
        break;
      case 1:
        menu_page = pageStep(menu_page, -1);
        break;
      case 2:
        menu_page = pageStep(menu_page, 1);
        break;
      default:
        sim_menu_close();
        return;
      }
    }
    else
    {
      switch (key)
      {
      case 1:
        menuChange(-1);
        break;
      case 2:
        menuChange(+1);
        break;
      default: // A or D: back to the list
        menu_editing = false;
        break;
      }
    }
    menuRender(MenuView::ALL_TUBES);
  }

  EMSCRIPTEN_KEEPALIVE int sim_menu_editing() { return menu_on && menu_editing ? 1 : 0; }

  EMSCRIPTEN_KEEPALIVE int sim_menu_active() { return menu_on ? 1 : 0; }
  EMSCRIPTEN_KEEPALIVE int sim_menu_state() { return menu_on ? menu_page + 1 : 0; }

  // Current UI state as JSON (the menu may have changed it), same field names as the MQTT state.
  EMSCRIPTEN_KEEPALIVE const char *sim_state_json()
  {
    static char buf[560];
    snprintf(buf, sizeof(buf),
             "{\"mode\":\"%s\",\"face\":\"%s\",\"effect\":\"%s\",\"brightness\":%d,\"info_left\":%d,"
             "\"info_right\":%d,\"night_red\":%s,\"twelve_hour\":%s,\"blank_zero\":%s,\"variant\":%d,\"layout\":%d,"
             "\"pixel_hue\":%d}",
             ui.mode ? "effects" : "clock", FACE_NAMES[ui.face < NUM_FACES ? ui.face : 0],
             EFFECT_NAMES[ui.effect < NUM_EFFECTS ? ui.effect : 0], sim_bri_pct, ui.info_left, ui.info_right,
             ui.night_red ? "true" : "false", uclock.twelve_hour ? "true" : "false",
             uclock.blank_hours_zero ? "true" : "false", sim_variant(), ui.layout, ui.pixel_hue);
    return buf;
  }
}
