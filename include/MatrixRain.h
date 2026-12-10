#ifndef MATRIX_RAIN_H
#define MATRIX_RAIN_H

/*
 * "Digital rain" (Matrix style) display effect.
 * The six displays are treated as one wide canvas: character columns flow across all screens.
 * Only the cells that change are redrawn each step, so the effect is cheap on the shared SPI bus.
 */

#include "DisplayEffect.h"

class MatrixRain : public DisplayEffect
{
public:
  const char *name() const override { return "Matrix"; }
  // Backlight: faint green following the amount of rain on every tube.
  bool drivesLeds() const override { return true; }

protected:
  uint16_t stepMs() const override { return (uint16_t)max(15, (int)(STEP_MS * 100 / speedPct())); } // one cell per tick
  void onStart() override;
  void onBrightnessChanged() override { updatePalette(); }
  void step() override;

private:
  static const uint8_t CHAR_W = 9;   // cell width in pixels (font 2)
  static const uint8_t CHAR_H = 16;  // cell height in pixels (font 2)
  static const uint8_t FONT = 2;     // TFT_eSPI built-in font 2 (16 px)
  static const uint8_t MAX_COLS_PER_SCREEN = 16;
  static const uint8_t MAX_ROWS = 16;
  static const uint8_t MAX_COLS = MAX_COLS_PER_SCREEN * NUM_DIGITS;
  static const uint16_t STEP_MS = 70;          // animation tick
  static const uint8_t GLITCHES_PER_SCREEN = 3; // random characters changed inside trails each tick
  static const uint8_t BASE_LEVEL = 153;        // rain colors at 60 % (of 255) before screen brightness

  struct Column
  {
    int16_t head;   // row of the leading (white) character; may be negative (not yet visible)
    uint8_t length; // trail length in rows
    uint8_t period; // ticks between moves (1 = fastest)
    uint8_t tick;   // tick counter
  };

  uint8_t cols_per_screen = 0;
  uint8_t rows = 0;
  uint8_t num_cols = 0;
  uint16_t color_head = 0, color_bright = 0, color_mid = 0, color_dim = 0;
  Column cols[MAX_COLS];
  char cells[MAX_COLS][MAX_ROWS]; // character currently shown in every cell (0 = empty)

  float led_i[NUM_DIGITS] = {};
  void updateLeds();
  void updatePalette();
  void resetColumn(uint8_t c, bool initial);
  void drawCell(uint8_t c, int16_t row, char ch, uint16_t color);
  void eraseCell(uint8_t c, int16_t row);
  static char randomChar();
};

#endif // MATRIX_RAIN_H
