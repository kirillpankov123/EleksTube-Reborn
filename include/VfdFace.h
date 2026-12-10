#ifndef VFD_FACE_H
#define VFD_FACE_H

/*
 * "VFD": vacuum fluorescent display look (old car stereo / VCR).
 * Slanted seven-segment digits with hexagonal segments in cyan-teal, soft glow, faint unlit segments
 * and a fine grid mesh over the lit segments (the signature VFD look).
 * Side tubes:
 *   DATE     - small 7-seg day, month annunciator, tiny 7-seg year
 *   WEEKDAY  - weekday letters stacked, a row of seven week pips underneath (today lit, weekend amber)
 *   SECONDS  - segmented bar that fills during the minute, with a 0/15/30/45/60 scale
 *   WEEKLIST - MO..SU annunciators, today lit with a pointer, SA/SU in amber after a gap
 *   CALENDAR - month + tiny 7-seg year, initials, dot-matrix day numbers over bar segments: past days lit with
 *              their bar lit (the month fills up), today as a lit block with a dark number, weekend in amber
 * Weekend accent = amber phosphor (multi-colour VFDs). At night everything turns red, so the weekend is
 * set apart by a lower level plus the gap.
 * Variants: Cyan (the classic teal phosphor, variant 0) and Red (old car stereos: deep pure red segments and glow,
 * a dark red mesh on the lit segments, very dark red unlit segments, black field, amber weekend).
 */

#include "ClockFaceBase.h"

class VfdFace : public ClockFaceBase
{
public:
  static const char *const VARIANTS[]; // colour themes, see Items.h
  static const uint8_t NUM_VARIANTS;
  static const uint8_t V_CYAN = 0, V_RED = 1;
  // 2-3 characteristic colours of variant v (0xRRGGBB, full brightness), for menus / the remote. Returns the count.
  static uint8_t variantSwatches(uint8_t v, uint32_t out[3]);
  // Backlight colour of variant v (0xRRGGBB, full strength), see itemBacklight (Items.cpp).
  static uint32_t backlightColor(uint8_t v);
  const char *name() const override { return "VFD"; }

protected:
  void onPalette() override;
  void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) override;
  void drawColon(TFT_eSPI &gfx) override;
  void drawInfo(TFT_eSPI &gfx, const InfoData &info) override;

private:
  struct DigitGeom
  {
    int16_t x, y, w, h, t, g; // box (slant included), segment thickness, gap between segments
  };
  struct Glow
  {
    int8_t outer, inner; // how much bigger than the core each glow layer is
  };
  struct Poly
  {
    int16_t x[6];
    int16_t y[6];
    uint8_t n;
  };
  // One phosphor colour at all its levels
  struct Ink
  {
    uint16_t core, mesh, glow1, glow2, ghost, ghost_text, scale;
  };

  Ink ink_main = {};     // cyan
  Ink ink_wkd = {};      // amber (weekend)
  Ink ink_past = {};     // calendar: days already gone, cyan a bit lower
  Ink ink_past_wkd = {}; // same, weekend
  Ink ink_cal_past = {}, ink_cal_past_wkd = {}; // calendar: past day numbers at ~60 %

  // glow / mesh: their own colours (Red: a dark red mesh); 0 = from base like Cyan
  void makeInk(Ink &ink, uint16_t base, uint8_t level, uint16_t glow = 0, uint16_t mesh = 0);
  void drawSegDigit(TFT_eSPI &gfx, uint8_t digit, const DigitGeom &d, const Glow &glow, const Ink &ink,
                    bool mesh = true, bool ghosts = true);
  void segmentPoly(uint8_t seg, const DigitGeom &d, int16_t grow, Poly &p);
  void drawLitPoly(TFT_eSPI &gfx, const Poly &core, const Poly &inner, const Poly &outer, const Ink &ink);
  void drawDot(TFT_eSPI &gfx, int16_t cx, int16_t cy);
  void drawVfdText(TFT_eSPI &gfx, const char *text, int16_t cx, int16_t cy, uint8_t font, uint8_t size, bool lit,
                   const Ink &ink, bool mesh = true);
  void drawSmallNumber(TFT_eSPI &gfx, uint16_t value, uint8_t digits, int16_t cx, int16_t y, int16_t w, int16_t h,
                       const Ink &ink, bool lit);
  void drawDate(TFT_eSPI &gfx, const InfoData &info);
  void drawWeekdayName(TFT_eSPI &gfx, const InfoData &info);
  void drawSecondsBar(TFT_eSPI &gfx, const InfoData &info);
  void drawWeekdays(TFT_eSPI &gfx, const InfoData &info);
  void drawCalendar(TFT_eSPI &gfx, const InfoData &info);
};

#endif // VFD_FACE_H
