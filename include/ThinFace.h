#ifndef THIN_FACE_H
#define THIN_FACE_H

/*
 * "Thin": elegant, minimal, airy. Geometric numerals (straight lines and circular arcs) drawn with thin
 * anti-aliased ice-blue strokes and one very faint glow layer, no background. Calm, ideal for night.
 * Info tubes:
 *   DATE     - medium thin digits, hairline, letter-spaced month, the year quiet below
 *   WEEKDAY  - letter-spaced name between two hairlines, a row of seven week dots underneath
 *   SECONDS  - a thin ring that closes during the minute (seconds small in its center, quarter ticks outside)
 *   WEEKLIST - quiet list MO..SU, today bright with a marker line, SA/SU warm after a hairline gap
 *   CALENDAR - letter-spaced month + year, initials, grid of days: past days painted on faint pills,
 *              today inside a thin bright stadium, weekend warm
 * Weekend accent = a soft warm white. At night everything turns red, so the weekend is set apart by a lower
 * level plus the layout gap.
 */

#include "ClockFaceBase.h"

class ThinFace : public ClockFaceBase
{
public:
  const char *name() const override { return "Thin"; }

protected:
  void onPalette() override;
  void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) override;
  void drawColon(TFT_eSPI &gfx) override;
  void drawInfo(TFT_eSPI &gfx, const InfoData &info) override;

private:
  uint16_t col_core = 0, col_glow = 0, col_soft = 0, col_line = 0, col_track = 0;
  uint16_t col_dim = 0;                                          // non-current list entries, past day numbers
  uint16_t col_past = 0;                                         // calendar: past day numbers
  uint16_t wkd_core = 0, wkd_soft = 0, wkd_dim = 0, wkd_past = 0; // weekend accent at the same levels

  // Glyph with its top left corner at ox,oy, uniform scale (60 x 120 grid units -> 60*s x 120*s px), or a taller
  // scale_y (> 0) for condensed numerals. glow_w = 0 draws no glow layer.
  void drawThinDigit(TFT_eSPI &gfx, uint8_t digit, float ox, float oy, float scale, float glow_w, float core_w,
                     uint16_t color, float scale_y = 0);
  void drawSpaced(TFT_eSPI &gfx, const char *text, int16_t cx, int16_t cy, uint8_t font, int16_t spacing,
                  uint16_t color);
  void drawDate(TFT_eSPI &gfx, const InfoData &info);
  void drawWeekday(TFT_eSPI &gfx, const InfoData &info);
  void drawWeekList(TFT_eSPI &gfx, const InfoData &info);
  void drawSecondsRing(TFT_eSPI &gfx, const InfoData &info);
  void drawCalendar(TFT_eSPI &gfx, const InfoData &info);

  uint16_t faint(uint16_t rgb565, uint8_t level) const;
  uint32_t bgFor(TFT_eSPI &gfx) const;
};

#endif // THIN_FACE_H
