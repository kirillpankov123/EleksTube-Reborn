#include "LedMatrixFace.h"
#include <string.h>

// 5x7 digit font, one byte per row, bit 4 = left column. Index 10 = blank.
static const uint8_t DIGITS_5X7[11][7] = {
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}, // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, // 2
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}, // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}, // 5
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}, // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, // 8
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}, // 9
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // blank
};

// 5x7 letters (weekday names), same bit order as the digits.
static const char LETTER_CHARS[] = "ABCDEFGHIJLMNOPRSTUVWY";
static const uint8_t LETTERS_5X7[][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // A
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, // B
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, // C
    {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}, // D
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, // E
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, // F
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // H
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, // I
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}, // J
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, // L
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, // M
    {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}, // N
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // O
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, // S
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // U
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, // V
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, // W
    {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04}, // Y
};

// Tiny variable width letters, 5 rows high (month names). Bit (w-1) = left column.
struct TinyGlyph
{
  char ch;
  uint8_t w;
  uint8_t rows[5];
};
static const TinyGlyph TINY_FONT[] = {
    {'A', 3, {0b010, 0b101, 0b111, 0b101, 0b101}},
    {'B', 3, {0b110, 0b101, 0b110, 0b101, 0b110}},
    {'C', 3, {0b011, 0b100, 0b100, 0b100, 0b011}},
    {'D', 3, {0b110, 0b101, 0b101, 0b101, 0b110}},
    {'E', 3, {0b111, 0b100, 0b110, 0b100, 0b111}},
    {'F', 3, {0b111, 0b100, 0b110, 0b100, 0b100}},
    {'G', 3, {0b011, 0b100, 0b101, 0b101, 0b011}},
    {'H', 3, {0b101, 0b101, 0b111, 0b101, 0b101}},
    {'I', 3, {0b111, 0b010, 0b010, 0b010, 0b111}},
    {'J', 3, {0b001, 0b001, 0b001, 0b101, 0b010}},
    {'L', 3, {0b100, 0b100, 0b100, 0b100, 0b111}},
    {'M', 5, {0b10001, 0b11011, 0b10101, 0b10001, 0b10001}},
    {'N', 4, {0b1001, 0b1101, 0b1011, 0b1001, 0b1001}},
    {'O', 3, {0b010, 0b101, 0b101, 0b101, 0b010}},
    {'P', 3, {0b110, 0b101, 0b110, 0b100, 0b100}},
    {'R', 3, {0b110, 0b101, 0b110, 0b101, 0b101}},
    {'S', 3, {0b011, 0b100, 0b010, 0b001, 0b110}},
    {'T', 3, {0b111, 0b010, 0b010, 0b010, 0b010}},
    {'U', 3, {0b101, 0b101, 0b101, 0b101, 0b111}},
    {'V', 3, {0b101, 0b101, 0b101, 0b101, 0b010}},
    {'W', 5, {0b10001, 0b10001, 0b10101, 0b10101, 0b01010}},
    {'Y', 3, {0b101, 0b101, 0b010, 0b010, 0b010}},
};

static const uint8_t *letter5x7(char ch)
{
  if (ch == 0)
    return nullptr;
  const char *p = strchr(LETTER_CHARS, ch);
  return p ? LETTERS_5X7[p - LETTER_CHARS] : nullptr;
}

static const TinyGlyph *tinyGlyph(char ch)
{
  for (uint8_t i = 0; i < sizeof(TINY_FONT) / sizeof(TINY_FONT[0]); i++)
    if (TINY_FONT[i].ch == ch)
      return &TINY_FONT[i];
  return nullptr;
}

static const uint8_t *glyph5x7(char ch)
{
  if (ch >= '0' && ch <= '9')
    return DIGITS_5X7[ch - '0'];
  return letter5x7(ch);
}

// Classic red-orange LED color and the whitish center of a lit LED; amber LEDs mark the weekend
static const uint16_t BASE = DisplayEffect::rgb(255, 72, 20);
static const uint16_t HOT = DisplayEffect::rgb(255, 200, 150);
static const uint16_t AMBER = DisplayEffect::rgb(255, 176, 0);
static const uint16_t AMBER_HOT = DisplayEffect::rgb(255, 235, 170);

// Big digit LEDs: pitch and radius (the panel layout is defined next to drawDigit)
static const int16_t BIG_PX = 19, BIG_PY = 28, BIG_R = 7;
// Side panel: 13x24 LEDs, pitch 10
static const int16_t PANEL_X0 = 7, PANEL_Y0 = 5, PANEL_PITCH = 10;

void LedMatrixFace::makeTone(Tone &t, uint16_t base, uint16_t hot)
{
  t.core = dim(base);
  t.hot = dim(hot);
  t.glow1 = dimLevel(base, 96); // 38 %
  t.glow2 = dimLevel(base, 36); // 14 %
  t.track = dimLevel(base, 48); // seconds column background, dim labels
  t.off = dimLevel(base, 9);    // unlit LED, ~3.5 % (brighter ones glare on the IPS and hurt readability)
  t.past = dimLevel(base, 150); // ~60 % power: calendar days already gone, quiet labels (still readable)
}

void LedMatrixFace::onPalette()
{
  makeTone(tone_main, BASE, HOT);
  makeTone(tone_weekend, AMBER, AMBER_HOT);
}

// Digit tubes are ONE LED panel of 7 x 9 LEDs (pitch BIG_PX x BIG_PY) from edge to edge, the 5x7 digit sits
// in it flush to the inner side of its pair:
//   pushed right (tubes 1/3): columns at x = 13 + k*19 (k = 0..6), digit in columns 2..6
//   pushed left  (tubes 2/4): columns at x =  8 + k*19 (k = 0..6), digit in columns 0..4, colon in column 6
//   rows at y = 8 + r*28 (r = 0..8), digit in rows 1..7
static const int16_t TUBE_COLS = 7, TUBE_ROWS = 9;
static const int16_t TUBE_X0_RIGHT = 13, TUBE_X0_LEFT = 8, TUBE_Y0 = 8;

void LedMatrixFace::drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y)
{
  (void)y;
  const bool pushed_right = (x == X_RIGHT);
  uint16_t lit[TUBE_ROWS] = {0};
  putGlyph(lit, TUBE_ROWS, DIGITS_5X7[digit > 9 ? 10 : digit], 5, 7, pushed_right ? 2 : 0, 1);
  const MatrixGeom m = {pushed_right ? TUBE_X0_RIGHT : TUBE_X0_LEFT, TUBE_Y0, BIG_PX, BIG_PY, TUBE_COLS, TUBE_ROWS,
                        BIG_R, BIG_R + 4, BIG_R + 2, 3};
  drawMatrix(gfx, m, lit, nullptr);
}

void LedMatrixFace::drawColon(TFT_eSPI &gfx)
{
  // Tube 2: two lit LEDs in panel column 6, aligned with digit rows 2 and 4 (panel rows 3 and 5).
  // The unlit LEDs of that column are already part of the panel drawn by drawDigit().
  const uint16_t lit[2] = {1, 1};
  const MatrixGeom m = {(int16_t)(TUBE_X0_LEFT + 6 * BIG_PX), (int16_t)(TUBE_Y0 + 3 * BIG_PY), 0, 2 * BIG_PY, 1, 2,
                        BIG_R, BIG_R + 4, BIG_R + 2, 3};
  drawMatrix(gfx, m, lit, nullptr);
}

void LedMatrixFace::drawInfo(TFT_eSPI &gfx, const InfoData &info)
{
  const MatrixGeom panel = {PANEL_X0, PANEL_Y0, PANEL_PITCH, PANEL_PITCH, PANEL_COLS, PANEL_ROWS,
                            3, 5, 4, 1};
  uint16_t lit[PANEL_ROWS] = {0};
  uint16_t track[PANEL_ROWS] = {0};
  uint16_t alt[PANEL_ROWS] = {0};
  const uint8_t today = weekListIndex(info.weekday);

  switch (info.kind)
  {
  case INFO_DATE:
  {
    // Day of month in the 5x7 digit font, month name in tiny letters below, and a row of seven
    // weekday LEDs at the bottom (Monday first, today lit, the weekend pair amber)
    putGlyph(lit, PANEL_ROWS, DIGITS_5X7[(info.day / 10) % 10], 5, 7, 1, 3);
    putGlyph(lit, PANEL_ROWS, DIGITS_5X7[info.day % 10], 5, 7, 7, 3);
    const char *name = monthName(info.month);
    int8_t width = -1;
    for (uint8_t i = 0; i < 3; i++)
    {
      const TinyGlyph *g = tinyGlyph(name[i]);
      width += (g ? g->w : 3) + 1;
    }
    int8_t col = (PANEL_COLS - width) / 2;
    for (uint8_t i = 0; i < 3; i++)
    {
      const TinyGlyph *g = tinyGlyph(name[i]);
      uint8_t w = g ? g->w : 3;
      if (g)
        putGlyph(lit, PANEL_ROWS, g->rows, w, 5, col, 13);
      col += w + 1;
    }
    const uint8_t row = 20;
    for (uint8_t i = 0; i < 7; i++)
    {
      const uint16_t bit = 1u << (i * 2);
      track[row] |= bit;
      if (isWeekendIndex(i))
        alt[row] |= bit;
      if (i == today)
        lit[row] |= bit;
    }
    drawMatrix(gfx, panel, lit, track, alt);
    break;
  }
  case INFO_WEEKLIST:
    drawWeekList(gfx, info);
    break;
  case INFO_CALENDAR:
    drawCalendar(gfx, info);
    break;
  case INFO_WEEKDAY:
  {
    // Three 5x7 letters stacked vertically, amber on Saturday / Sunday
    const char *name = weekdayName(info.weekday);
    for (uint8_t i = 0; i < 3; i++)
    {
      const uint8_t *g = letter5x7(name[i]);
      if (g)
        putGlyph(lit, PANEL_ROWS, g, 5, 7, (PANEL_COLS - 5) / 2, i * 8);
    }
    if (isWeekendIndex(today))
      memset(alt, 0xFF, sizeof(alt));
    drawMatrix(gfx, panel, lit, nullptr, alt);
    break;
  }
  case INFO_SECONDS:
  {
    // Column of 3 x 20 = 60 LEDs, one more lights up every second, filling from the bottom.
    // Tick LEDs on both sides mark 15 / 30 / 45 / 60 s and light up when the column reaches them.
    const uint8_t col0 = (PANEL_COLS - 3) / 2, row_bottom = 21;
    uint8_t n = info.second + 1;
    for (uint8_t k = 0; k < 60; k++)
    {
      uint8_t row = row_bottom - k / 3;
      uint16_t bit = 1u << (col0 + k % 3);
      track[row] |= bit;
      if (k < n)
        lit[row] |= bit;
    }
    for (uint8_t q = 1; q <= 4; q++)
    {
      const uint8_t row = row_bottom + 1 - q * 5;
      const uint16_t bits = (1u << (col0 - 2)) | (1u << (col0 + 4));
      track[row] |= bits;
      if (n >= q * 15)
        lit[row] |= bits;
    }
    drawMatrix(gfx, panel, lit, track);
    break;
  }
  default: // INFO_OFF: just the dark panel
    drawMatrix(gfx, panel, lit, nullptr);
    break;
  }
}

void LedMatrixFace::drawLed(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t r, const Tone &t, bool lit)
{
  if (lit)
  {
    gfx.fillCircle(x, y, r + 6, t.glow2);
    gfx.fillCircle(x, y, r + 3, t.glow1);
    gfx.fillCircle(x, y, r, t.core);
    gfx.fillCircle(x, y, r / 2, t.hot);
  }
  else
    gfx.fillCircle(x, y, r, t.off);
}

void LedMatrixFace::drawWeekList(TFT_eSPI &gfx, const InfoData &info)
{
  // Indicator panel like on real devices: one round LED per day with its label in fine dot-matrix letters.
  // Saturday / Sunday are amber LEDs and sit apart, below a dotted divider.
  const uint8_t today = weekListIndex(info.weekday);
  const int16_t lx = 40, tx = 68, pitch = 3, r = 9;
  for (uint8_t i = 0; i < 7; i++)
  {
    const bool weekend = isWeekendIndex(i);
    const Tone &t = weekend ? tone_weekend : tone_main;
    const int16_t y = weekend ? 183 + (i - 5) * 29 : 25 + i * 28;
    drawLed(gfx, lx, y, r, t, i == today);
    if (i == today)
      drawDotText(gfx, weekListLabel(i), 0, tx, y - 10, pitch, t.core, t.glow2);
    else
      drawDotText(gfx, weekListLabel(i), 0, tx, y - 10, pitch, t.glow1, 0);
  }
  for (int16_t x = 22; x <= SCREEN_W - 22; x += 6)
    gfx.fillRect(x, 155, 2, 2, tone_weekend.track);
}

// 3x5 LED digits for the calendar: bit 2 = left column. Drawn as 2 x 3 px LEDs on a 2 x 4 px grid (6 x 19 px):
// the rows stay apart like on a matrix panel, a number of two digits fits the 15 px number box.
static const uint8_t DIGITS_3X5[10][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};
static const int16_t CAL_DW = 6, CAL_DH = 19, CAL_DGAP = 2, CAL_ROW = 4, CAL_LED_H = 3;

// solid: the row gaps are closed too (dark digit cut out of a lit block, where gaps would cut the strokes)
static void calDigit(TFT_eSPI &gfx, uint8_t d, int16_t x, int16_t y, uint16_t col, bool solid)
{
  for (uint8_t r = 0; r < 5; r++)
    for (uint8_t c = 0; c < 3;)
    {
      if (!(DIGITS_3X5[d][r] & (4 >> c)))
      {
        c++;
        continue;
      }
      uint8_t e = c; // horizontal neighbours merge into one bar, rows keep their dark gap
      while (e < 3 && (DIGITS_3X5[d][r] & (4 >> e)))
        e++;
      gfx.fillRect(x + c * 2, y + r * CAL_ROW, (e - c) * 2, (solid && r < 4) ? CAL_ROW : CAL_LED_H, col);
      c = e;
    }
}

// Day number centered in the CAL_NUM_W box at x (no leading zero)
static void calNumber(TFT_eSPI &gfx, uint8_t day, int16_t x, int16_t y, uint16_t col, bool solid = false)
{
  if (day >= 10)
  {
    const int16_t x0 = x + (ClockFaceBase::CAL_NUM_W - (2 * CAL_DW + CAL_DGAP)) / 2;
    calDigit(gfx, day / 10, x0, y, col, solid);
    calDigit(gfx, day % 10, x0 + CAL_DW + CAL_DGAP, y, col, solid);
  }
  else
    calDigit(gfx, day, x + (ClockFaceBase::CAL_NUM_W - CAL_DW) / 2, y, col, solid);
}

void LedMatrixFace::drawCalendar(TFT_eSPI &gfx, const InfoData &info)
{
  // The month on an LED panel, from edge to edge: month name and today's number in big dot-matrix letters, weekday
  // initials, then the weeks as LED numbers spread down to the bottom. Coming days fully lit, days already gone at
  // ~60 % power, today a fully lit block with the number dark in it. Weekend amber, after a gap with a dotted divider.
  static const char *const INITIALS[7] = {"M", "T", "W", "T", "F", "S", "S"};
  char day[3] = {(char)('0' + info.day / 10), (char)('0' + info.day % 10), 0};
  if (info.day < 10)
  {
    day[0] = day[1];
    day[1] = 0;
  }
  const char *month = monthName(info.month);
  const int16_t hp = 4, gap = 12;
  const int16_t wm = dotTextWidth(month, 0, hp), wd = dotTextWidth(day, 0, hp);
  const int16_t hx = (SCREEN_W - wm - gap - wd) / 2;
  drawDotText(gfx, month, 0, hx, 4, hp, tone_main.core, tone_main.glow2);
  drawDotText(gfx, day, 0, hx + wm + gap, 4, hp, tone_main.hot, tone_main.glow1);

  const uint8_t today_col = weekListIndex(info.weekday);
  for (uint8_t c = 0; c < 7; c++)
  {
    const Tone &t = isWeekendIndex(c) ? tone_weekend : tone_main;
    const int16_t w = dotTextWidth(INITIALS[c], 1, 3);
    drawDotText(gfx, INITIALS[c], 1, calendarColX(c) + (CAL_NUM_W - w) / 2 + 1, 40, 3,
                c == today_col ? t.hot : t.past, 0);
  }

  const uint8_t rows = calendarRows(info);
  const int16_t y0 = 59, y1 = SCREEN_H - 3, ph = 25; // cell = number + 3 px above and below (today's block)
  // dotted divider before the weekend, over the whole grid
  const int16_t dx = calendarDividerX();
  for (int16_t y = calendarRowY(rows, 0, y0, y1, ph) + 1; y < calendarRowY(rows, rows - 1, y0, y1, ph) + ph; y += 4)
    gfx.fillRect(dx - 1, y, 2, 2, tone_weekend.track);

  for (uint8_t r = 0; r < rows; r++)
    for (uint8_t c = 0; c < 7; c++)
    {
      const uint8_t d = calendarDay(info, r, c);
      if (d == 0)
        continue;
      const Tone &t = isWeekendIndex(c) ? tone_weekend : tone_main;
      const int16_t x = calendarColX(c), y = calendarRowY(rows, r, y0, y1, ph);
      if (d == info.day)
      {
        // fully lit block with a glow, the number dark in it
        gfx.fillRoundRect(x - 4, y - 2, CAL_NUM_W + 8, ph + 4, 5, t.glow2);
        gfx.fillRoundRect(x - 3, y - 1, CAL_NUM_W + 6, ph + 2, 4, t.glow1);
        gfx.fillRoundRect(x - 2, y, CAL_NUM_W + 4, ph, 3, t.core);
        calNumber(gfx, d, x, y + (ph - CAL_DH) / 2, TFT_BLACK, true);
      }
      else
        calNumber(gfx, d, x, y + (ph - CAL_DH) / 2, d < info.day ? t.past : t.core);
    }
}

void LedMatrixFace::drawMatrix(TFT_eSPI &gfx, const MatrixGeom &m, const uint16_t *lit, const uint16_t *track,
                               const uint16_t *alt)
{
  // Passes: 0 outer glow, 1 inner glow, 2 unlit LEDs (on top of neighbor glow, like a real panel),
  // 3 lit core, 4 hot center
  for (uint8_t pass = 0; pass < 5; pass++)
  {
    for (uint8_t r = 0; r < m.rows; r++)
    {
      int16_t cy = m.y0 + r * m.py;
      for (uint8_t c = 0; c < m.cols; c++)
      {
        uint16_t bit = 1u << c;
        bool on = (lit[r] & bit) != 0;
        const Tone &t = (alt != nullptr && (alt[r] & bit)) ? tone_weekend : tone_main;
        int16_t cx = m.x0 + c * m.px;
        switch (pass)
        {
        case 0:
          if (on)
            gfx.fillCircle(cx, cy, m.outer, t.glow2);
          break;
        case 1:
          if (on)
            gfx.fillCircle(cx, cy, m.inner, t.glow1);
          break;
        case 2:
          if (!on)
            gfx.fillCircle(cx, cy, m.r, (track != nullptr && (track[r] & bit)) ? t.track : t.off);
          break;
        case 3:
          if (on)
            gfx.fillCircle(cx, cy, m.r, t.core);
          break;
        default:
          if (on)
            gfx.fillCircle(cx, cy, m.hot, t.hot);
          break;
        }
      }
    }
  }
}

int16_t LedMatrixFace::dotTextWidth(const char *text, uint8_t font, int16_t pitch)
{
  int16_t dots = -1;
  for (const char *p = text; *p; p++)
  {
    const TinyGlyph *g = (font == 1) ? tinyGlyph(*p) : nullptr;
    dots += ((font == 1) ? (g ? g->w : 3) : 5) + 1;
  }
  return dots <= 0 ? 0 : (dots - 1) * pitch + (pitch - 1);
}

void LedMatrixFace::drawDotText(TFT_eSPI &gfx, const char *text, uint8_t font, int16_t x, int16_t y, int16_t pitch,
                                uint16_t color, uint16_t glow)
{
  // Dots are (pitch - 1) px squares, slightly rounded from 4 px on; pass 0 = glow halo, pass 1 = dots
  const int16_t d = pitch - 1;
  for (uint8_t pass = (glow ? 0 : 1); pass < 2; pass++)
  {
    int16_t ox = x;
    for (const char *p = text; *p; p++)
    {
      uint8_t w = 5, h = 7;
      const uint8_t *rows = nullptr;
      if (font == 1)
      {
        const TinyGlyph *g = tinyGlyph(*p);
        w = g ? g->w : 3;
        h = 5;
        rows = g ? g->rows : nullptr;
      }
      else
        rows = glyph5x7(*p);
      if (rows != nullptr)
        for (uint8_t gy = 0; gy < h; gy++)
          for (uint8_t gx = 0; gx < w; gx++)
          {
            if (!(rows[gy] & (1 << (w - 1 - gx))))
              continue;
            const int16_t px = ox + gx * pitch, py = y + gy * pitch;
            if (pass == 0)
              gfx.fillRect(px - 1, py - 1, d + 2, d + 2, glow);
            else if (d >= 4)
              gfx.fillRoundRect(px, py, d, d, 1, color);
            else
              gfx.fillRect(px, py, d, d, color);
          }
      ox += (w + 1) * pitch;
    }
  }
}

void LedMatrixFace::putGlyph(uint16_t *rows, uint8_t max_rows, const uint8_t *glyph, uint8_t w, uint8_t h,
                             int8_t col, int8_t row)
{
  for (uint8_t gy = 0; gy < h; gy++)
  {
    int8_t ry = row + gy;
    if (ry < 0 || ry >= max_rows)
      continue;
    for (uint8_t gx = 0; gx < w; gx++)
    {
      int8_t cx = col + gx;
      if (cx < 0 || cx >= 16)
        continue;
      if (glyph[gy] & (1 << (w - 1 - gx)))
        rows[ry] |= (uint16_t)(1u << cx);
    }
  }
}
