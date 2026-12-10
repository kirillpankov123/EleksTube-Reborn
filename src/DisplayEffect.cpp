#pragma GCC optimize("O2") // effects are float-heavy; the project default is -Os
#include "DisplayEffect.h"
#include "UiState.h"
#include "FastShade.h"

uint16_t DisplayEffect::speedPct() { return ui.effect_speed; }

DisplayEffect::Stats DisplayEffect::stats = {nullptr, 0, 0, 0, {0}, {nullptr}};
uint32_t DisplayEffect::ph_cur[8] = {0};

// Integer/LUT pipeline (FastShade.h, checked against the float reference by tests/shade_check.cpp). The LUTs are
// rebuilt only when the level or night mode changes.
uint16_t DisplayEffect::shadePixel(float r, float g, float b, int x, int y, uint8_t level, bool night_red)
{
  static FastShade fs;
  static int cached = -1;
  const int key = level | (night_red ? 256 : 0);
  if (key != cached)
  {
    fs.init(level, night_red);
    cached = key;
  }
  return fs.shade(r, g, b, x, y);
}

uint16_t DisplayEffect::scaleColor(uint16_t c, uint8_t level)
{
  if (level == 255)
    return c;
  uint32_t r = (c >> 11) & 0x1F;
  uint32_t g = (c >> 5) & 0x3F;
  uint32_t b = c & 0x1F;
  r = (r * level + 127) / 255;
  g = (g * level + 127) / 255;
  b = (b * level + 127) / 255;
  return (r << 11) | (g << 5) | b;
}

// Implemented in main.cpp: night red option is on and it is night time now.
bool uiNightRedActive();

bool DisplayEffect::nightRed() const { return uiNightRedActive(); }

// Implemented in main.cpp: screen level 0..255 right now (night level inside the night window, whether night red is on
// or not; else the given day level).
uint8_t uiScreenLevel(uint8_t day_level);

uint8_t DisplayEffect::brightness() const { return uiScreenLevel(tfts->dimming); }

uint8_t DisplayEffect::lumaOf(uint16_t c)
{
  // Perceived brightness (luma) of the color, 0..255; very dark parts are lifted so they stay visible.
  uint32_t r = ((c >> 11) & 0x1F) << 3;
  uint32_t g = ((c >> 5) & 0x3F) << 2;
  uint32_t b = (c & 0x1F) << 3;
  uint32_t y = (r * 77 + g * 150 + b * 29) >> 8; // 0..255
  if (y > 0 && y < 24)
    y = 24; // keep very dark parts (ghost segments, glow) visible
  return (uint8_t)y;
}

uint16_t DisplayEffect::toNightRed(uint16_t c)
{
  // Perceived brightness (luma) of the color, shown as pure red.
  return (uint16_t)((lumaOf(c) >> 3) << 11);
}

void DisplayEffect::start()
{
  if (tfts == nullptr || active)
    return;
  tfts->chip_select.setAll();
  tfts->fillScreen(TFT_BLACK);
  selected_screen = -1;
  last_brightness = brightness();
  last_night_red = nightRed();
  active = true;
  onStart();
  last_step_ms = millis();
  Serial.printf("Effect \"%s\" started\n", name());
}

void DisplayEffect::stop()
{
  if (!active)
    return;
  active = false;
  onStop();
  tfts->chip_select.setAll();
  tfts->fillScreen(TFT_BLACK);
  selected_screen = -1;
  Serial.printf("Effect \"%s\" stopped\n", name());
}

void DisplayEffect::loop()
{
  if (!active || !tfts->isEnabled())
    return;
  bool nr = nightRed();
  if (brightness() != last_brightness || nr != last_night_red)
  {
    last_brightness = brightness();
    last_night_red = nr;
    onBrightnessChanged();
  }
  uint32_t now = millis();
  if (now - last_step_ms < stepMs())
    return;
  // frame statistics: how long a step takes and how often it runs (exponential averages, 1/16 weight)
  uint32_t t0 = micros();
  if (stats.name != name())
  {
    stats = {name(), 0, 0, 0, {0}, {nullptr}};
    memset(ph_cur, 0, sizeof(ph_cur));
  }
  else if (stats.frames > 0)
  {
    uint32_t frame_us = (now - last_step_ms) * 1000;
    stats.frame_us_avg = stats.frame_us_avg ? (stats.frame_us_avg * 15 + frame_us) / 16 : frame_us;
  }
  last_step_ms = now;
  memset(ph_cur, 0, sizeof(ph_cur));
  step();
  uint32_t step_us = micros() - t0;
  stats.step_us_avg = stats.step_us_avg ? (stats.step_us_avg * 15 + step_us) / 16 : step_us;
  for (int i = 0; i < 8; i++)
    stats.ph_us_avg[i] = stats.frames ? (stats.ph_us_avg[i] * 15 + ph_cur[i]) / 16 : ph_cur[i];
  stats.frames++;
}

uint8_t DisplayEffect::screenToDigit(uint8_t screen) const
{
  // screen 0 = leftmost display (hours tens), regardless of the digit numbering of the hardware
  return (HOURS_TENS > SECONDS_ONES) ? (HOURS_TENS - screen) : (HOURS_TENS + screen);
}

void DisplayEffect::selectScreen(uint8_t screen)
{
  // Note: something else (e.g. the clock code) may have changed the chip select meanwhile,
  // so the cache is only trusted inside one effect run.
  if (screen == selected_screen)
    return;
  tfts->chip_select.setDigit(screenToDigit(screen));
  selected_screen = screen;
}

void DisplayEffect::clearAllScreens()
{
  tfts->chip_select.setAll();
  tfts->fillScreen(TFT_BLACK);
  selected_screen = -1;
}

bool DisplayEffect::canvasToScreen(int16_t cx, uint8_t &screen, int16_t &lx)
{
  if (cx < 0 || cx >= CANVAS_W)
    return false;
  screen = cx / PITCH;
  lx = cx - screen * PITCH;
  return lx < SCREEN_W;
}
