#ifndef LED_MATRIX_FACE_H
#define LED_MATRIX_FACE_H

/*
 * "LED": scoreboard style. Every big digit is a 5x7 matrix of round LEDs (lit = bright core with a soft
 * glow, unlit = very faint, so the panel grid stays visible). The side tubes are a finer 13x24 LED panel
 * showing the date, weekday or a seconds column in the same style.
 * Layout and redraw logic live in ClockFaceBase.
 */

#include "ClockFaceBase.h"

class LedMatrixFace : public ClockFaceBase
{
public:
  const char *name() const override { return "LED"; }

protected:
  void onPalette() override;
  void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) override;
  void drawColon(TFT_eSPI &gfx) override;
  void drawInfo(TFT_eSPI &gfx, const InfoData &info) override;

private:
  // Geometry of a matrix of LEDs: first LED center, pitch, size and glow radii.
  struct MatrixGeom
  {
    int16_t x0, y0;    // center of the top left LED
    int16_t px, py;    // pitch
    uint8_t cols, rows;
    int16_t r;         // LED radius
    int16_t outer;     // outer glow radius
    int16_t inner;     // inner glow radius
    int16_t hot;       // radius of the whitish center
  };

  static const uint8_t PANEL_COLS = 13;
  static const uint8_t PANEL_ROWS = 24;

  // All shades of one LED color, already dimmed (brightness / night red)
  struct Tone
  {
    uint16_t hot, core, glow1, glow2, off, track, past;
  };
  Tone tone_main = {}, tone_weekend = {}; // red-orange LEDs, amber LEDs for Saturday / Sunday

  void makeTone(Tone &t, uint16_t base, uint16_t hot);
  // lit[row] bit c = LED in column c is on; track (optional) marks unlit LEDs drawn slightly brighter;
  // alt (optional) marks LEDs of the weekend color.
  void drawMatrix(TFT_eSPI &gfx, const MatrixGeom &m, const uint16_t *lit, const uint16_t *track,
                  const uint16_t *alt = nullptr);
  static void putGlyph(uint16_t *rows, uint8_t max_rows, const uint8_t *glyph, uint8_t w, uint8_t h,
                       int8_t col, int8_t row);
  // Fine dot-matrix text (small square/round dots at `pitch`, optional glow around each dot).
  // font 0 = 5x7, font 1 = tiny 5-row letters. x,y = top left. Returns the width in pixels.
  static int16_t dotTextWidth(const char *text, uint8_t font, int16_t pitch);
  void drawDotText(TFT_eSPI &gfx, const char *text, uint8_t font, int16_t x, int16_t y, int16_t pitch,
                   uint16_t color, uint16_t glow);
  void drawLed(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t r, const Tone &t, bool lit);
  // One square dot of the fine matrices (d x d px at x,y): lit = core with a 1 px glow, else unlit

  void drawWeekList(TFT_eSPI &gfx, const InfoData &info);
  void drawCalendar(TFT_eSPI &gfx, const InfoData &info);
};

#endif // LED_MATRIX_FACE_H
