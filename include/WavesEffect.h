#ifndef WAVES_EFFECT_H
#define WAVES_EFFECT_H

/*
 * "Waves" display effect: three neon sine waves flowing horizontally across all six tubes.
 *
 * The waves are computed on the wide virtual canvas (including the invisible gaps between tubes),
 * so a wave leaving one tube enters the next one at the right phase. Every wave has its own
 * wavelength, speed and amplitude; the amplitude and a second harmonic slowly "breathe".
 *
 * Drawing is incremental: for every visible screen column the vertical segment drawn last time is
 * remembered per wave. Each step only the union of the old and the new segment is rewritten
 * (composited from all waves + the background grid), one small address window per span.
 */

#include "DisplayEffect.h"

class WavesEffect : public DisplayEffect
{
public:
  const char *name() const override { return "Waves"; }
  // Backlight: the wave nearest to the bottom of a tube (at its centre column) lights its LED in the wave's colour.
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return STEP_MS; }
  void onStart() override;
  void onBrightnessChanged() override;
  void step() override;

private:
  static const uint16_t STEP_MS = 50;
  static const uint8_t NUM_WAVES = 3;
  static const int16_t NUM_COLS = NUM_DIGITS * SCREEN_W; // visible columns of all screens
  static const int16_t CENTER_Y = SCREEN_H / 2;
  static const uint8_t EMPTY_LO = 255; // "nothing drawn" marker: lo > hi
  static const uint8_t SIN_BITS = 10;
  static const uint16_t SIN_SIZE = 1 << SIN_BITS;

  struct Wave
  {
    uint16_t color;       // full brightness RGB565
    uint32_t k;           // phase increment per canvas pixel (2^32 = one full period)
    int32_t speed;        // phase change per step (sign = direction)
    uint32_t phase;       // current phase of the fundamental
    uint32_t k2;          // second harmonic: phase increment per canvas pixel
    int32_t speed2;       // second harmonic: phase change per step
    uint32_t phase2;      // second harmonic: current phase
    int16_t amp_base;     // fundamental amplitude (pixels), center of the breathing
    int16_t amp_var;      // fundamental amplitude breathing depth (pixels)
    int16_t amp2_max;     // second harmonic peak amplitude (pixels)
    uint32_t breath_inc;  // breathing phase increment per step
    uint32_t breath2_inc; // harmonic breathing phase increment per step
    uint32_t breath;      // breathing phase (fundamental amplitude)
    uint32_t breath2;     // breathing phase (harmonic amplitude)
  };

  static int16_t sin_lut[SIN_SIZE]; // Q15 sine, one full period
  static bool sin_lut_ready;

  Wave waves[NUM_WAVES];
  uint16_t wave_color[NUM_WAVES]; // dimmed colors
  uint16_t grid_color = 0;
  uint16_t grid_color_faint = 0;

  // Segment drawn last time, per wave and visible column (lo > hi = nothing drawn)
  uint8_t old_lo[NUM_WAVES][NUM_COLS];
  uint8_t old_hi[NUM_WAVES][NUM_COLS];

  uint16_t col_buf[SCREEN_H]; // pixel colors of one span (pushed with byte swap)

  static void initSinLut();
  static inline int16_t isin(uint32_t phase) { return sin_lut[phase >> (32 - SIN_BITS)]; }

  void initWaves();
  void updateColors();
  void clearAllScreens();
  void drawGrid(); // on the currently selected screen
  void resetSegments();
  inline int16_t waveY(const Wave &w, int32_t a1, int32_t a2, int16_t cx) const;
  inline uint16_t backgroundColor(int16_t lx, int16_t y) const;
};

#endif // WAVES_EFFECT_H
