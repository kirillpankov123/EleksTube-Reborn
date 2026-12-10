#include "ThinFace.h"
#include <stdio.h>

namespace
{
  // ---- Vector glyphs ---------------------------------------------------------------------------
  // Design grid: 60 units wide, 120 units tall, scaled uniformly (arcs stay circular).
  // LINE: x1, y1, x2, y2
  // ARC:  cx, cy, rx, ry, a0, a1 (degrees, 0 = right, increasing clockwise on screen, a1 > a0)
  enum StrokeKind : uint8_t
  {
    LINE = 0,
    ARC = 1,
  };

  struct Stroke
  {
    uint8_t kind;
    int16_t v[6];
  };

  struct Glyph
  {
    const Stroke *strokes;
    uint8_t count;
  };

  // Geometric numerals: radius-30 semicircles, circles and straight lines.
  const Stroke T0[] = {{ARC, {30, 30, 30, 30, 180, 360}}, {LINE, {60, 30, 60, 90}},
                       {ARC, {30, 90, 30, 30, 0, 180}}, {LINE, {0, 90, 0, 30}}};
  const Stroke T1[] = {{LINE, {16, 14, 30, 0}}, {LINE, {30, 0, 30, 120}}};
  const Stroke T2[] = {{ARC, {30, 30, 30, 30, 180, 405}}, {LINE, {51, 51, 0, 120}}, {LINE, {0, 120, 60, 120}}};
  const Stroke T3[] = {{ARC, {30, 30, 27, 27, 200, 450}}, {ARC, {30, 89, 31, 31, 270, 520}}};
  const Stroke T4[] = {{LINE, {42, 0, 0, 84}}, {LINE, {0, 84, 60, 84}}, {LINE, {42, 0, 42, 120}}};
  const Stroke T5[] = {{LINE, {58, 0, 8, 0}}, {LINE, {8, 0, 7, 67}}, {ARC, {30, 86, 30, 30, 220, 510}}};
  const Stroke T6[] = {{ARC, {30, 90, 30, 30, 0, 360}}, {ARC, {60, 90, 60, 90, 180, 252}}};
  const Stroke T7[] = {{LINE, {0, 0, 60, 0}}, {LINE, {60, 0, 22, 120}}};
  const Stroke T8[] = {{ARC, {30, 28, 28, 28, 0, 360}}, {ARC, {30, 88, 32, 32, 0, 360}}};
  const Stroke T9[] = {{ARC, {30, 30, 30, 30, 0, 360}}, {ARC, {0, 30, 60, 90, 0, 72}}};

#define GLYPH(s) {s, (uint8_t)(sizeof(s) / sizeof(s[0]))}
  const Glyph GLYPHS[10] = {GLYPH(T0), GLYPH(T1), GLYPH(T2), GLYPH(T3), GLYPH(T4),
                            GLYPH(T5), GLYPH(T6), GLYPH(T7), GLYPH(T8), GLYPH(T9)};
#undef GLYPH

  const float DEG2RAD = 0.01745329252f;

  // Stroke all paths of a glyph with round-capped anti-aliased lines (arcs as short chords).
  // sy = vertical scale (0: same as s); a taller sy makes the numerals condensed (arcs turn elliptical)
  void strokeGlyph(TFT_eSPI &gfx, uint8_t digit, float ox, float oy, float s, float width, uint16_t color,
                   uint32_t bg, float sy = 0)
  {
    if (sy <= 0)
      sy = s;
    const Glyph &g = GLYPHS[digit];
    for (uint8_t i = 0; i < g.count; i++)
    {
      const Stroke &st = g.strokes[i];
      if (st.kind == LINE)
      {
        gfx.drawWideLine(ox + st.v[0] * s, oy + st.v[1] * sy, ox + st.v[2] * s, oy + st.v[3] * sy, width, color, bg);
        continue;
      }
      int16_t span = st.v[5] - st.v[4];
      int16_t segs = (span + 7) / 8; // ~8 degrees per chord: thin strokes show facets earlier
      if (segs < 2)
        segs = 2;
      float px = 0, py = 0;
      for (int16_t k = 0; k <= segs; k++)
      {
        float a = (st.v[4] + (float)span * k / segs) * DEG2RAD;
        float x = ox + (st.v[0] + st.v[2] * cosf(a)) * s;
        float y = oy + (st.v[1] + st.v[3] * sinf(a)) * sy;
        if (k > 0)
          gfx.drawWideLine(px, py, x, y, width, color, bg);
        px = x;
        py = y;
      }
    }
  }

  // Thin stadium outline (the shape of the big zero): arcs of radius r around cx, cy -/+ half_len
  void drawStadium(TFT_eSPI &gfx, float cx, float cy, float r, float half_len, float width, uint16_t color,
                   uint32_t bg)
  {
    const int16_t segs = 12; // 15 degrees per chord
    for (uint8_t half = 0; half < 2; half++)
    {
      const float acy = half ? cy + half_len : cy - half_len, a0 = half ? 0.0f : 180.0f;
      float px = 0, py = 0;
      for (int16_t k = 0; k <= segs; k++)
      {
        float a = (a0 + 180.0f * k / segs) * DEG2RAD;
        float x = cx + r * cosf(a), y = acy + r * sinf(a);
        if (k > 0)
          gfx.drawWideLine(px, py, x, y, width, color, bg);
        px = x;
        py = y;
      }
    }
    gfx.drawWideLine(cx - r, cy - half_len, cx - r, cy + half_len, width, color, bg);
    gfx.drawWideLine(cx + r, cy - half_len, cx + r, cy + half_len, width, color, bg);
  }

  // Cool ice blue / soft white
  const uint16_t ICE = DisplayEffect::rgb(185, 220, 255);
  const uint16_t ICE_WHITE = DisplayEffect::rgb(205, 230, 255);
  // Weekend accent: soft warm white (apricot), same perceived brightness as the ice white
  const uint16_t WARM = DisplayEffect::rgb(255, 186, 130);

  const char *const MONTH_FULL[12] = {"JANUARY", "FEBRUARY", "MARCH",     "APRIL",   "MAY",      "JUNE",
                                      "JULY",    "AUGUST",   "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};

  // Seven positions across the tube (Monday first) with a wider gap before the weekend: x center of index i
  int16_t weekX(uint8_t i, int16_t pitch, int16_t wkd_extra)
  {
    const int16_t total = 6 * pitch + wkd_extra;
    int16_t x = (ClockFaceBase::SCREEN_W - total) / 2 + i * pitch;
    return i >= 5 ? x + wkd_extra : x;
  }

  const float BIG_SCALE = 1.2f; // 72 x 144 px glyph inside the 96 x 196 box: generous air around it
}

void ThinFace::onPalette()
{
  col_core = dim(ICE_WHITE);
  col_soft = dimLevel(ICE_WHITE, 170); // secondary text
  col_line = dimLevel(ICE, 70);        // hairlines
  col_glow = dimLevel(ICE, 34);        // very subtle glow
  col_track = faint(ICE, 22);          // barely visible ring track
  col_dim = dimLevel(ICE_WHITE, 135);  // quiet entries
  col_past = dimLevel(ICE_WHITE, 160); // calendar: days already gone (thinner too), ~60 %
  if (nightRed())
  {
    // every color turns the same red at night: the weekend is set apart by a lower level (and the layout gaps)
    wkd_core = dimLevel(ICE_WHITE, 190);
    wkd_soft = dimLevel(ICE_WHITE, 130);
    wkd_dim = dimLevel(ICE_WHITE, 100);
    wkd_past = dimLevel(ICE_WHITE, 120);
  }
  else
  {
    wkd_core = dim(WARM);
    wkd_soft = dimLevel(WARM, 170);
    wkd_dim = dimLevel(WARM, 115);
    wkd_past = dimLevel(WARM, 160);
  }
}

void ThinFace::drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y)
{
  if (digit > 9)
    return; // blanked leading zero: nothing at all
  const float gw = 60 * BIG_SCALE, gh = 120 * BIG_SCALE;
  drawThinDigit(gfx, digit, x + (DIGIT_W - gw) / 2, y + (DIGIT_H - gh) / 2, BIG_SCALE, 8.0f, 3.0f, col_core);
}

void ThinFace::drawColon(TFT_eSPI &gfx)
{
  const uint32_t bg = bgFor(gfx);
  gfx.fillSmoothCircle(COLON_X, COLON_Y1, 6, col_glow, bg);
  gfx.fillSmoothCircle(COLON_X, COLON_Y2, 6, col_glow, bg);
  gfx.fillSmoothCircle(COLON_X, COLON_Y1, 3, col_core, bg);
  gfx.fillSmoothCircle(COLON_X, COLON_Y2, 3, col_core, bg);
}

void ThinFace::drawInfo(TFT_eSPI &gfx, const InfoData &info)
{
  switch (info.kind)
  {
  case INFO_DATE:
    drawDate(gfx, info);
    break;
  case INFO_WEEKLIST:
    drawWeekList(gfx, info);
    break;
  case INFO_WEEKDAY:
    drawWeekday(gfx, info);
    break;
  case INFO_SECONDS:
    drawSecondsRing(gfx, info);
    break;
  case INFO_CALENDAR:
    drawCalendar(gfx, info);
    break;
  default: // INFO_OFF
    break;
  }
}

void ThinFace::drawThinDigit(TFT_eSPI &gfx, uint8_t digit, float ox, float oy, float scale, float glow_w,
                             float core_w, uint16_t color, float scale_y)
{
  if (digit > 9)
    return;
  const uint32_t bg = bgFor(gfx);
  if (glow_w > 0)
    strokeGlyph(gfx, digit, ox, oy, scale, glow_w, col_glow, bg, scale_y);
  strokeGlyph(gfx, digit, ox, oy, scale, core_w, color, bg, scale_y);
}

void ThinFace::drawDate(TFT_eSPI &gfx, const InfoData &info)
{
  // Day in medium thin digits (no leading zero), a short hairline, the month small and letter-spaced,
  // the year very quiet below.
  const float s = 0.6f, gw = 60 * s, gap = 14, y = 46;
  if (info.day >= 10)
  {
    float x0 = (SCREEN_W - (2 * gw + gap)) / 2;
    drawThinDigit(gfx, info.day / 10, x0, y, s, 6.0f, 2.2f, col_core);
    drawThinDigit(gfx, info.day % 10, x0 + gw + gap, y, s, 6.0f, 2.2f, col_core);
  }
  else
  {
    drawThinDigit(gfx, info.day, (SCREEN_W - gw) / 2, y, s, 6.0f, 2.2f, col_core);
  }
  gfx.drawFastHLine(SCREEN_W / 2 - 20, 144, 41, col_line);
  drawSpaced(gfx, monthName(info.month), SCREEN_W / 2, 168, 2, 7, col_soft);
  char yr[6];
  snprintf(yr, sizeof(yr), "%u", (unsigned)info.year);
  drawSpaced(gfx, yr, SCREEN_W / 2, 192, 2, 5, col_line);
}

void ThinFace::drawWeekday(TFT_eSPI &gfx, const InfoData &info)
{
  // Letter-spaced weekday in the vertical center, framed by two short hairlines (warm on the weekend),
  // and a row of seven small dots below: where we are in the week.
  const int16_t cy = SCREEN_H / 2 - 10;
  const uint8_t today = weekListIndex(info.weekday);
  const bool wkd = isWeekendIndex(today);
  gfx.drawFastHLine(SCREEN_W / 2 - 24, cy - 30, 49, col_line);
  gfx.drawFastHLine(SCREEN_W / 2 - 24, cy + 30, 49, col_line);
  drawSpaced(gfx, weekdayName(info.weekday), SCREEN_W / 2, cy, 4, 8, wkd ? wkd_core : col_core);

  const uint32_t bg = bgFor(gfx);
  const int16_t dy = cy + 62;
  for (uint8_t i = 0; i < 7; i++)
  {
    const int16_t x = weekX(i, 15, 6);
    const bool we = isWeekendIndex(i);
    if (i == today)
    {
      gfx.fillSmoothCircle(x, dy, 6, col_glow, bg);
      gfx.fillSmoothCircle(x, dy, 4, we ? wkd_core : col_core, bg);
    }
    else
    {
      gfx.fillSmoothCircle(x, dy, 3, we ? wkd_dim : col_line, bg);
    }
  }
}

void ThinFace::drawWeekList(TFT_eSPI &gfx, const InfoData &info)
{
  // Quiet list of the week: today in bright ice white with a thin marker line, the others soft.
  // Saturday / Sunday in the warm accent, after a wider gap with a short hairline.
  const uint8_t today = weekListIndex(info.weekday);
  const int16_t pitch = 29, wkd_gap = 14;
  const int16_t y0 = (SCREEN_H - (6 * pitch + wkd_gap)) / 2;
  for (uint8_t i = 0; i < 7; i++)
  {
    const bool we = isWeekendIndex(i);
    const int16_t y = y0 + i * pitch + (we ? wkd_gap : 0);
    if (i == today)
    {
      const uint16_t c = we ? wkd_core : col_core;
      gfx.drawFastHLine(18, y, 22, c);
      gfx.drawFastHLine(18, y + 1, 22, col_glow);
      drawSpaced(gfx, weekListLabel(i), 84, y, 4, 4, c);
    }
    else
    {
      drawSpaced(gfx, weekListLabel(i), 84, y, 2, 6, we ? wkd_dim : col_dim);
    }
  }
  // hairline in the gap before the weekend, under the labels
  gfx.drawFastHLine(84 - 12, y0 + 4 * pitch + (pitch + wkd_gap) / 2, 25, col_line);
}

void ThinFace::drawSecondsRing(TFT_eSPI &gfx, const InfoData &info)
{
  // A thin ring that grows clockwise from 12 o'clock, 6 degrees per second, over a barely visible track.
  // drawSmoothArc angles: 0 = 6 o'clock, clockwise; 12 o'clock = 180.
  // Layers blend against what is known to be under them (black, then the glow): clean anti-aliased edges.
  const int16_t cx = SCREEN_W / 2, cy = SCREEN_H / 2, r = 52, ir = 50; // 3 px stroke
  gfx.drawSmoothArc(cx, cy, r, ir, 0, 360, col_track, TFT_BLACK, false);

  // quarter ticks just outside the ring (12, 3, 6, 9 o'clock): the passed ones a bit brighter
  for (uint8_t q = 0; q < 4; q++)
  {
    const uint16_t c = (q * 15 <= info.second) ? col_line : col_track;
    const int16_t a = 8, b = 14; // from r + a to r + b
    switch (q)
    {
    case 0:
      gfx.drawFastVLine(cx, cy - r - b, b - a, c);
      break;
    case 1:
      gfx.drawFastHLine(cx + r + a, cy, b - a, c);
      break;
    case 2:
      gfx.drawFastVLine(cx, cy + r + a, b - a, c);
      break;
    default:
      gfx.drawFastHLine(cx - r - b, cy, b - a, c);
      break;
    }
  }

  uint16_t sweep = (info.second + 1) * 6;
  if (sweep >= 360)
  {
    gfx.drawSmoothArc(cx, cy, r + 2, ir - 2, 0, 360, col_glow, TFT_BLACK, false);
    gfx.drawSmoothArc(cx, cy, r, ir, 0, 360, col_core, col_glow, false);
  }
  else
  {
    uint16_t start = 180, end = 180 + sweep;
    if (end > 360)
      end -= 360;
    gfx.drawSmoothArc(cx, cy, r + 2, ir - 2, start, end, col_glow, TFT_BLACK, true);
    gfx.drawSmoothArc(cx, cy, r, ir, start, end, col_core, col_glow, true);
  }

  // The seconds value, small and quiet, in the center of the ring
  const float s = 0.3f, gw = 60 * s, gh = 120 * s, gap = 8;
  float x0 = cx - (2 * gw + gap) / 2, y0 = cy - gh / 2;
  drawThinDigit(gfx, info.second / 10, x0, y0, s, 0, 1.8f, col_soft);
  drawThinDigit(gfx, info.second % 10, x0 + gw + gap, y0, s, 0, 1.8f, col_soft);
}

void ThinFace::drawCalendar(TFT_eSPI &gfx, const InfoData &info)
{
  // Minimal: the month letter-spaced, the initials, then the weeks in condensed thin numerals (6.3 x 16 px) spread down
  // to the bottom of the tube. No paint on past days: they are only thinner and quieter (~60 %). Today is the one
  // filled pill with its number cut out dark. Weekend in the warm accent, after a gap with a hairline.
  static const char *const INITIALS[7] = {"M", "T", "W", "T", "F", "S", "S"};
  const uint32_t bg = bgFor(gfx);
  const uint8_t today_col = weekListIndex(info.weekday);

  drawSpaced(gfx, MONTH_FULL[(info.month >= 1 && info.month <= 12) ? info.month - 1 : 0], SCREEN_W / 2, 14, 2,
             4, col_core);
  for (uint8_t c = 0; c < 7; c++)
  {
    const bool we = isWeekendIndex(c);
    uint16_t col = (c == today_col) ? (we ? wkd_core : col_core) : (we ? wkd_past : col_past);
    drawSpaced(gfx, INITIALS[c], calendarColX(c) + CAL_NUM_W / 2 + 1, 42, 2, 0, col);
  }

  const uint8_t rows = calendarRows(info);
  const int16_t y0 = 58, y1 = SCREEN_H - 2, ph = 24; // cell = number + 4 px above and below (today's pill)
  const float gs = 0.105f, gsy = 0.135f, gw = 60 * gs, gh = 120 * gsy, gg = 1.4f;
  {
    const int16_t dx = calendarDividerX();
    const int16_t ya = calendarRowY(rows, 0, y0, y1, ph) + 4, yb = calendarRowY(rows, rows - 1, y0, y1, ph) + ph - 4;
    gfx.drawFastVLine(dx, ya, yb - ya, col_line);
  }
  for (uint8_t r = 0; r < rows; r++)
    for (uint8_t c = 0; c < 7; c++)
    {
      const uint8_t day = calendarDay(info, r, c);
      if (day == 0)
        continue;
      const bool we = isWeekendIndex(c);
      const int16_t x = calendarColX(c), top = calendarRowY(rows, r, y0, y1, ph);
      const float cx = x + CAL_NUM_W / 2.0f, cy = top + ph / 2.0f;
      uint16_t col;
      float core_w;
      if (day == info.day)
      {
        // today: the cell itself glows (bright filled pill) and the number is cut out of it, dark
        const uint16_t fill = we ? wkd_core : col_core;
        gfx.fillSmoothRoundRect(x - 3, top - 1, CAL_NUM_W + 6, ph + 2, 9, col_glow, bg);
        gfx.fillSmoothRoundRect(x - 2, top, CAL_NUM_W + 4, ph, 8, fill, col_glow);
        col = TFT_BLACK;
        core_w = 2.1f;
      }
      else if (day < info.day)
      {
        col = we ? wkd_past : col_past;
        core_w = 1.4f;
      }
      else
      {
        col = we ? wkd_core : col_core;
        core_w = 1.9f;
      }
      if (day >= 10)
      {
        const float x0 = cx - (2 * gw + gg) / 2;
        drawThinDigit(gfx, day / 10, x0, cy - gh / 2, gs, 0, core_w, col, gsy);
        drawThinDigit(gfx, day % 10, x0 + gw + gg, cy - gh / 2, gs, 0, core_w, col, gsy);
      }
      else
        drawThinDigit(gfx, day, cx - gw / 2, cy - gh / 2, gs, 0, core_w, col, gsy);
    }
}

void ThinFace::drawSpaced(TFT_eSPI &gfx, const char *text, int16_t cx, int16_t cy, uint8_t font, int16_t spacing,
                          uint16_t color)
{
  char ch[2] = {0, 0};
  int16_t total = 0;
  uint8_t n = 0;
  for (const char *p = text; *p; p++, n++)
  {
    ch[0] = *p;
    total += gfx.textWidth(ch, font);
  }
  if (n > 1)
    total += spacing * (n - 1);

  gfx.setTextSize(1);
  gfx.setTextColor(color);
  gfx.setTextDatum(ML_DATUM);
  int16_t x = cx - total / 2;
  for (const char *p = text; *p; p++)
  {
    ch[0] = *p;
    gfx.drawString(ch, x, cy, font);
    x += gfx.textWidth(ch, font) + spacing;
  }
  gfx.setTextDatum(TL_DATUM);
}

// Like dimLevel(), but never rounds a dark detail away completely at low brightness.
uint16_t ThinFace::faint(uint16_t c, uint8_t level) const
{
  uint16_t v = dimLevel(c, level);
  if (v != 0 || brightness() == 0)
    return v;
  uint16_t t = tint(c);
  uint16_t r = (t >> 11) & 0x1F, g = (t >> 5) & 0x3F, b = t & 0x1F;
  if (r * 2 >= g && r >= b)
    return 1 << 11; // darkest red
  if (g >= b * 2)
    return 1 << 5; // darkest green
  return 1;        // darkest blue
}

// Background for anti-aliased edges: blend with what is already drawn when drawing into the sprite
// (lets the core blend into the glow); plain black when drawing straight to the display.
uint32_t ThinFace::bgFor(TFT_eSPI &gfx) const
{
  return (&gfx != static_cast<TFT_eSPI *>(tfts)) ? 0x00FFFFFF : TFT_BLACK;
}
