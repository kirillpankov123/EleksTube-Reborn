#ifndef CRT_FACE_H
#define CRT_FACE_H

/*
 * "CRT": old green phosphor terminal monitor.
 * Big digits are enlarged 5x7 terminal characters (built from filled cells) with a soft phosphor bloom,
 * a faint rounded "glass" background and horizontal scanlines over everything.
 * Side tubes: prompt-like date ("> 15" / "NOV" / year), "[MON]" with a week strip and the week number,
 * a vertical cell progress bar, a terminal week listing and a `cal`-like month grid.
 * Saturday/Sunday are set apart with a gap and amber phosphor (at night everything turns red, the gaps remain).
 */

#include "ClockFaceBase.h"

class CrtFace : public ClockFaceBase
{
public:
  const char *name() const override { return "CRT"; }

protected:
  void onPalette() override;
  void drawBackground(TFT_eSPI &gfx, uint8_t screen) override;
  void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) override;
  void drawColon(TFT_eSPI &gfx) override;
  void drawInfo(TFT_eSPI &gfx, const InfoData &info) override;

private:
  uint16_t col_core = 0, col_bloom1 = 0, col_bloom2 = 0, col_dim = 0, col_faint = 0, col_glass = 0;
  // amber phosphor accent for the weekend, same levels as the green set
  uint16_t col_acore = 0, col_abloom1 = 0, col_abloom2 = 0, col_adim = 0, col_afaint = 0;
  uint16_t past_g = 0, past_a = 0, fill_g = 0, fill_a = 0; // calendar: past numbers and their burnt-in cells

  void drawGlyph(TFT_eSPI &gfx, char c, int16_t x, int16_t y, int16_t cw, int16_t ch, int16_t grow, uint16_t color);
  void drawText(TFT_eSPI &gfx, const char *text, int16_t x, int16_t y, int16_t cw, int16_t ch, int16_t bloom,
                uint16_t color, bool amber = false);
  void drawBloomRect(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, int16_t h, int16_t bloom, bool amber = false);
  void drawDashes(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, uint16_t color);
  void drawCalendar(TFT_eSPI &gfx, const InfoData &info);
  void scanlines(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, int16_t h);
  static int16_t textWidth(const char *text, int16_t cw);
  static uint8_t isoWeek(const InfoData &info);
};

#endif // CRT_FACE_H
