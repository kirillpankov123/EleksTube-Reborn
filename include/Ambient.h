#ifndef AMBIENT_H
#define AMBIENT_H

/*
 * "Ambient" layer of the RGB backlights (6 x WS2812, one facing backwards behind each display).
 *
 * Pure logic, no hardware: the firmware (main.cpp -> Backlights) and the browser simulator (sim/) run the very same code.
 *
 *   colour of every LED  = item colour (painted by the item every frame, or the item's static base colour)
 *   brightness           = master level in % (day level, or night level inside the night window), 0 = dark
 *   on / off             = backlight switch of the remote
 *
 * Everything is smoothed (~300 ms to settle) so switching an item, the level or the switch never jumps; an item that
 * paints its LEDs every frame (DisplayEffect::drivesLeds()) bypasses the colour smoothing, the master level is still
 * smoothed. Colours are 0..1 per channel (perceptual, like the display colours), the master level is a perceptual
 * percentage: output light = colour * (level/100)^2.2, quantised to 8 bit. A non-zero light never rounds to 0
 * (minimum step 1), so low levels stay on and do not flicker; they only get coarse (step 1/255 of the full light).
 * All tube numbers: 0 = leftmost tube (screen order); Ambient::ledIndex(t) is the hardware pixel of that tube.
 */

#include <stdint.h>
#include "DisplayEffect.h"

class Ambient
{
public:
  static const uint8_t N = DisplayEffect::NUM_LEDS;

  // Hardware pixel (index in the NeoPixel string) behind display t.
  static uint8_t ledIndex(uint8_t t);
  // Perceptual level 0..1 -> light 0..1 (gamma 2.2).
  static float levelToLight(float level01);
  // colour channel 0..1 and light 0..1 -> 8 bit LED value (min step 1 for any non-zero input).
  static uint8_t encode(float colour01, float light01);

  // Advance to time `now` (ms) and compute the 8-bit frame (tube order). The target comes from the running item:
  // its painted LEDs if it drives them, else itemBacklight(mode, idx, variant). Returns true if the frame changed.
  bool update(uint32_t now, DisplayEffect *item, uint8_t mode, uint8_t idx, uint8_t variant, uint8_t level_pct, bool on);

  // Last computed frame, tube t: 0xRRGGBB (8-bit LED values, i.e. linear light; the preview applies ^(1/2.2) to show it).
  uint32_t led(uint8_t t) const { return t < N ? pack(out_[t]) : 0; }
  const uint8_t (*frame() const)[3] { return out_; }
  static uint32_t pack(const uint8_t c[3]) { return ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2]; }

  // Simulator / tests only: use this static colour (0xRRGGBB) instead of itemBacklight(); -1 = off.
  void setTestBase(int32_t rgb) { test_base_ = rgb; }

private:
  float col_[N][3] = {};   // smoothed colour
  float level_ = 0;        // smoothed perceptual level 0..1
  uint8_t out_[N][3] = {};
  uint32_t last_ms_ = 0;
  bool inited_ = false;
  int32_t test_base_ = -1;
};

#endif // AMBIENT_H
