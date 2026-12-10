#ifndef NEON_CLOCK_FACE_H
#define NEON_CLOCK_FACE_H

/*
 * "Neon": seven-segment digits with glow and "ghost" segments, warm orange.
 * Reference implementation of a ClockFaceBase face (layout and redraw logic live in the base class).
 * Side panels use the same idiom: small segment digits and letters bent from glowing "tubes" (stroke font);
 * Saturday / Sunday are accented with a second neon gas color (pink).
 */

#include "ClockFaceBase.h"

class NeonClockFace : public ClockFaceBase
{
public:
  const char *name() const override { return "Neon"; }

protected:
  void onPalette() override;
  void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) override;
  void drawColon(TFT_eSPI &gfx) override;
  void drawInfo(TFT_eSPI &gfx, const InfoData &info) override;

private:
  struct DigitGeom
  {
    int16_t x, y, w, h, t, g; // box, segment thickness, gap between segments
  };
  struct Glow
  {
    int8_t outer, inner, hot; // how much bigger/smaller than the core each glow layer is
  };
  // All shades of one neon gas color, already dimmed (brightness / night red)
  struct Tone
  {
    uint16_t core, hot, glow1, glow2, ghost, past, halo;
  };

  Tone tone_main = {}, tone_weekend = {};

  void makeTone(Tone &t, uint16_t base, uint16_t hot);
  void drawSegDigit(TFT_eSPI &gfx, uint8_t digit, const DigitGeom &d, const Glow &glow, const Tone &t,
                    bool ghost = true);
  void drawSegment(TFT_eSPI &gfx, uint8_t seg, const DigitGeom &d, int16_t grow, uint16_t color);
  void drawGlowCircle(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t r, const Tone &t);
  // Letters / digits bent from tubes: centered at cx,cy, glyphs are 4 x 6 units drawn gw pixels wide and
  // 6 * sy pixels high, tube radius r. lit = glowing tube in tone t, otherwise a flat unlit tube in `flat`.
  void drawTubeText(TFT_eSPI &gfx, const char *text, int16_t cx, int16_t cy, int16_t gw, int16_t sy, int16_t gap,
                    int16_t r, const Glow &glow, const Tone &t, bool lit, uint16_t flat = 0);
  static void drawTube(TFT_eSPI &gfx, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t r, uint16_t color);

  void drawDate(TFT_eSPI &gfx, const InfoData &info);
  void drawWeekday(TFT_eSPI &gfx, const InfoData &info);
  void drawSeconds(TFT_eSPI &gfx, const InfoData &info);
  void drawWeekList(TFT_eSPI &gfx, const InfoData &info);
  void drawCalDay(TFT_eSPI &gfx, uint8_t day, int16_t cx, int16_t y, uint16_t core, uint16_t glow);
  void drawCalendar(TFT_eSPI &gfx, const InfoData &info);
};

#endif // NEON_CLOCK_FACE_H
