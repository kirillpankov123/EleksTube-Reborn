#include "CrtFace.h"

// 5x7 terminal font, one byte per row, bit 4 = leftmost column
static const uint8_t FONT_DIGITS[10][7] = {
    {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110}, // 0 (slashed, terminal style)
    {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}, // 1
    {0b01110, 0b10001, 0b00001, 0b00010, 0b00100, 0b01000, 0b11111}, // 2
    {0b11111, 0b00010, 0b00100, 0b00010, 0b00001, 0b10001, 0b01110}, // 3
    {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010}, // 4
    {0b11111, 0b10000, 0b11110, 0b00001, 0b00001, 0b10001, 0b01110}, // 5
    {0b00110, 0b01000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110}, // 6
    {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000}, // 7
    {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110}, // 8
    {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00010, 0b01100}, // 9
};

static const uint8_t FONT_ALPHA[26][7] = {
    {0b01110, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}, // A
    {0b11110, 0b10001, 0b10001, 0b11110, 0b10001, 0b10001, 0b11110}, // B
    {0b01110, 0b10001, 0b10000, 0b10000, 0b10000, 0b10001, 0b01110}, // C
    {0b11100, 0b10010, 0b10001, 0b10001, 0b10001, 0b10010, 0b11100}, // D
    {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b11111}, // E
    {0b11111, 0b10000, 0b10000, 0b11110, 0b10000, 0b10000, 0b10000}, // F
    {0b01110, 0b10001, 0b10000, 0b10111, 0b10001, 0b10001, 0b01111}, // G
    {0b10001, 0b10001, 0b10001, 0b11111, 0b10001, 0b10001, 0b10001}, // H
    {0b01110, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110}, // I
    {0b00111, 0b00010, 0b00010, 0b00010, 0b00010, 0b10010, 0b01100}, // J
    {0b10001, 0b10010, 0b10100, 0b11000, 0b10100, 0b10010, 0b10001}, // K
    {0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b11111}, // L
    {0b10001, 0b11011, 0b10101, 0b10101, 0b10001, 0b10001, 0b10001}, // M
    {0b10001, 0b10001, 0b11001, 0b10101, 0b10011, 0b10001, 0b10001}, // N
    {0b01110, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}, // O
    {0b11110, 0b10001, 0b10001, 0b11110, 0b10000, 0b10000, 0b10000}, // P
    {0b01110, 0b10001, 0b10001, 0b10001, 0b10101, 0b10010, 0b01101}, // Q
    {0b11110, 0b10001, 0b10001, 0b11110, 0b10100, 0b10010, 0b10001}, // R
    {0b01111, 0b10000, 0b10000, 0b01110, 0b00001, 0b00001, 0b11110}, // S
    {0b11111, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100, 0b00100}, // T
    {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01110}, // U
    {0b10001, 0b10001, 0b10001, 0b10001, 0b10001, 0b01010, 0b00100}, // V
    {0b10001, 0b10001, 0b10001, 0b10101, 0b10101, 0b10101, 0b01010}, // W
    {0b10001, 0b10001, 0b01010, 0b00100, 0b01010, 0b10001, 0b10001}, // X
    {0b10001, 0b10001, 0b10001, 0b01010, 0b00100, 0b00100, 0b00100}, // Y
    {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b10000, 0b11111}, // Z
};

static const uint8_t FONT_SYMBOLS[6][7] = {
    {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000}, // space
    {0b01000, 0b00100, 0b00010, 0b00001, 0b00010, 0b00100, 0b01000}, // >
    {0b01110, 0b01000, 0b01000, 0b01000, 0b01000, 0b01000, 0b01110}, // [
    {0b01110, 0b00010, 0b00010, 0b00010, 0b00010, 0b00010, 0b01110}, // ]
    {0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b00000, 0b11111}, // _
    {0b00000, 0b01100, 0b01100, 0b00000, 0b01100, 0b01100, 0b00000}, // :
};

static const uint8_t *glyphFor(char c)
{
  if (c >= '0' && c <= '9')
    return FONT_DIGITS[c - '0'];
  if (c >= 'A' && c <= 'Z')
    return FONT_ALPHA[c - 'A'];
  if (c >= 'a' && c <= 'z')
    return FONT_ALPHA[c - 'a'];
  switch (c)
  {
  case '>':
    return FONT_SYMBOLS[1];
  case '[':
    return FONT_SYMBOLS[2];
  case ']':
    return FONT_SYMBOLS[3];
  case '_':
    return FONT_SYMBOLS[4];
  case ':':
    return FONT_SYMBOLS[5];
  default:
    return FONT_SYMBOLS[0];
  }
}

// Week strip, Monday first
static const char WEEK_LETTERS[8] = "MTWTFSS";

// Base phosphor color (P1 green)
static const uint16_t BASE = DisplayEffect::rgb(60, 255, 90);
// Weekend accent: amber phosphor (P3)
static const uint16_t AMBER = DisplayEffect::rgb(255, 170, 30);
// Big digit: 5x7 cells of 18x27 px = 90x189, centered in the 96x196 box
static const int16_t BIG_CW = 18, BIG_CH = 27;
static const int16_t SCANLINE_PERIOD = 3; // every 3rd row is dark

void CrtFace::onPalette()
{
  col_core = dim(BASE);
  col_bloom1 = dimLevel(BASE, 64); // 25 %
  col_bloom2 = dimLevel(BASE, 24); // 9 %
  col_dim = dimLevel(BASE, 105);   // 41 %: prompts, brackets, inactive letters
  col_faint = dimLevel(BASE, 30);  // 12 %: empty progress cells
  col_glass = dimLevel(BASE, 8);   // 3 %: faint glow of the tube glass
  // Amber (P3) phosphor for the weekend. At night tint() turns both sets red and the hue is lost,
  // so the weekend is always also set apart by layout (gaps / separators), never by hue only.
  col_acore = dim(AMBER);
  col_abloom1 = dimLevel(AMBER, 64);
  col_abloom2 = dimLevel(AMBER, 24);
  col_adim = dimLevel(AMBER, 105);
  col_afaint = dimLevel(AMBER, 28);
  // calendar: past days readable at ~60 % on a dim burnt-in cell
  past_g = dimLevel(BASE, 150);
  past_a = dimLevel(AMBER, 150);
  fill_g = dimLevel(BASE, 40);
  fill_a = dimLevel(AMBER, 36);
}

void CrtFace::drawBackground(TFT_eSPI &gfx, uint8_t screen)
{
  // Faintly lit screen glass with rounded corners (acts as a subtle vignette)
  (void)screen;
  gfx.fillRoundRect(2, 2, SCREEN_W - 4, SCREEN_H - 4, 18, col_glass);
}

void CrtFace::drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y)
{
  if (digit <= 9)
  {
    char c = '0' + digit;
    const int16_t gx = x + (DIGIT_W - 5 * BIG_CW) / 2;
    const int16_t gy = y + (DIGIT_H - 7 * BIG_CH) / 2;
    drawGlyph(gfx, c, gx, gy, BIG_CW, BIG_CH, 6, col_bloom2);
    drawGlyph(gfx, c, gx, gy, BIG_CW, BIG_CH, 3, col_bloom1);
    drawGlyph(gfx, c, gx, gy, BIG_CW, BIG_CH, 0, col_core);
  }
  scanlines(gfx, 0, 0, SCREEN_W, SCREEN_H);
}

void CrtFace::drawColon(TFT_eSPI &gfx)
{
  // Two square "pixels"
  const int16_t s = 15, b = 3;
  drawBloomRect(gfx, COLON_X - s / 2, COLON_Y1 - s / 2, s, s, b);
  drawBloomRect(gfx, COLON_X - s / 2, COLON_Y2 - s / 2, s, s, b);
  const int16_t m = s / 2 + 2 * b + 1;
  int16_t w = m * 2 + 1;
  if (COLON_X - m + w > SCREEN_W)
    w = SCREEN_W - (COLON_X - m);
  scanlines(gfx, COLON_X - m, COLON_Y1 - m, w, 2 * m + 1);
  scanlines(gfx, COLON_X - m, COLON_Y2 - m, w, 2 * m + 1);
}

void CrtFace::drawInfo(TFT_eSPI &gfx, const InfoData &info)
{
  switch (info.kind)
  {
  case INFO_DATE:
  {
    // Prompt-like lines, values right aligned:
    //   >  15
    //     NOV
    //   - - - -
    //    2026   (dim, small)
    const int16_t cw = 5, ch = 7, right = 124;
    char day[3] = {0, 0, 0};
    if (info.day >= 10)
    {
      day[0] = '0' + info.day / 10;
      day[1] = '0' + info.day % 10;
    }
    else
    {
      day[0] = '0' + info.day;
    }
    const char *month = monthName(info.month);
    drawText(gfx, ">", 12, 30, cw, ch, 0, col_dim);
    drawText(gfx, day, right - textWidth(day, cw), 30, cw, ch, 1, col_core);
    drawText(gfx, month, right - textWidth(month, cw), 104, cw, ch, 1, col_core);
    drawDashes(gfx, 12, 172, right - 12, col_faint);
    char year[5];
    uint16_t y = info.year;
    for (int8_t i = 3; i >= 0; i--, y /= 10)
      year[i] = '0' + y % 10;
    year[4] = 0;
    drawText(gfx, year, right - textWidth(year, 3), 186, 3, 4, 0, col_dim);
    break;
  }
  case INFO_WEEKLIST:
  {
    // Terminal listing of the week: "> TUE" for today (bright, with bloom), the other days dim.
    // Saturday/Sunday come after a dashed separator, in amber.
    const int16_t cw = 3, ch = 3, pitch = 6 * cw; // 18 x 21 px per character
    const int16_t row = 29, gap = 14;
    const int16_t y0 = (SCREEN_H - (6 * row + gap + 7 * ch)) / 2;
    const uint8_t today = weekListIndex(info.weekday);
    static const uint8_t ORDER[7] = {2, 3, 4, 5, 6, 7, 1}; // Monday first, as TimeLib weekday numbers
    const int16_t tw = textWidth("> MON", cw);
    const int16_t x0 = (SCREEN_W - tw) / 2;
    for (uint8_t i = 0; i < 7; i++)
    {
      const bool we = isWeekendIndex(i);
      int16_t y = y0 + i * row + (we ? gap : 0);
      const char *name = weekdayName(ORDER[i]);
      if (i == today)
      {
        drawText(gfx, ">", x0, y, cw, ch, 0, we ? col_acore : col_core, we);
        drawText(gfx, name, x0 + 2 * pitch, y, cw, ch, 1, we ? col_acore : col_core, we);
      }
      else
      {
        drawText(gfx, name, x0 + 2 * pitch, y, cw, ch, 0, we ? col_adim : col_dim, we);
      }
    }
    // separator in the middle of the space between FRI and SAT
    const int16_t fri_bottom = y0 + 4 * row + 7 * ch;
    const int16_t sat_top = y0 + 5 * row + gap;
    drawDashes(gfx, x0, (fri_bottom + sat_top) / 2 - 1, tw, col_adim);
    break;
  }
  case INFO_WEEKDAY:
  {
    // "[MON]" with dim brackets, a week strip below with the current day in inverse video (weekend in amber,
    // after a small gap), and the ISO week number at the bottom.
    const uint8_t current = weekListIndex(info.weekday);
    const bool today_we = isWeekendIndex(current);
    const int16_t cw = 4, ch = 6, pitch = 6 * cw;
    const int16_t x0 = (SCREEN_W - textWidth("[MON]", cw)) / 2, y0 = 40;
    drawText(gfx, "[", x0, y0, cw, ch, 0, col_dim);
    drawText(gfx, weekdayName(info.weekday), x0 + pitch, y0, cw, ch, 1, today_we ? col_acore : col_core, today_we);
    drawText(gfx, "]", x0 + 4 * pitch, y0, cw, ch, 0, col_dim);

    const int16_t scw = 2, sch = 3, spitch = 16, sgap = 8;
    const int16_t sw = 6 * spitch + sgap + 5 * scw;
    const int16_t sx0 = (SCREEN_W - sw) / 2, sy = 120;
    for (uint8_t i = 0; i < 7; i++)
    {
      const bool we = isWeekendIndex(i);
      int16_t lx = sx0 + i * spitch + (we ? sgap : 0);
      if (i == current)
      {
        // inverse video block: bloom, bright block, black letter
        drawBloomRect(gfx, lx - 3, sy - 3, 5 * scw + 6, 7 * sch + 6, 1, we);
        drawGlyph(gfx, WEEK_LETTERS[i], lx, sy, scw, sch, 0, TFT_BLACK);
      }
      else
      {
        drawGlyph(gfx, WEEK_LETTERS[i], lx, sy, scw, sch, 0, we ? col_adim : col_dim);
      }
    }

    char wk[6] = {'W', 'K', ' ', 0, 0, 0};
    uint8_t w = isoWeek(info);
    wk[3] = '0' + w / 10;
    wk[4] = '0' + w % 10;
    const int16_t wcw = 3, wch = 4;
    drawDashes(gfx, sx0, 168, sw, col_faint);
    drawText(gfx, wk, (SCREEN_W - textWidth(wk, wcw)) / 2, 182, wcw, wch, 0, col_dim);
    break;
  }
  case INFO_SECONDS:
  {
    // Vertical text progress bar: a column of 20 cells (3 s each) filling from the bottom,
    // empty cells shown as shaded blocks, quarter ticks on both sides, the seconds value below
    const int16_t cells = 20, cell_w = 36, cell_h = 6, pitch = 8, top = 16;
    const int16_t cx = (SCREEN_W - cell_w) / 2;
    const int16_t bottom = top + cells * pitch; // 176
    const int16_t lit = (int16_t)info.second * cells / 60 + 1;
    for (int16_t q = 0; q <= 4; q++)
    {
      int16_t ty = bottom - q * (cells / 4) * pitch - (pitch - cell_h) / 2;
      int16_t len = (q % 2 == 0) ? 10 : 6;
      gfx.fillRect(cx - 9 - len, ty - 1, len, 2, col_dim);
      gfx.fillRect(cx + cell_w + 9, ty - 1, len, 2, col_dim);
    }
    for (int16_t i = lit; i < cells; i++)
      gfx.fillRect(cx, bottom - (i + 1) * pitch, cell_w, cell_h, col_faint);
    for (int16_t i = 0; i < lit; i++)
      gfx.fillRect(cx - 4, bottom - (i + 1) * pitch - 4, cell_w + 8, cell_h + 8, col_bloom2);
    for (int16_t i = 0; i < lit; i++)
      gfx.fillRect(cx - 2, bottom - (i + 1) * pitch - 2, cell_w + 4, cell_h + 4, col_bloom1);
    for (int16_t i = 0; i < lit; i++)
      gfx.fillRect(cx, bottom - (i + 1) * pitch, cell_w, cell_h, col_core);

    char sec[3] = {(char)('0' + info.second / 10), (char)('0' + info.second % 10), 0};
    const int16_t ncw = 4, nch = 5;
    drawText(gfx, sec, (SCREEN_W - textWidth(sec, ncw)) / 2, bottom + 16, ncw, nch, 1, col_core);
    break;
  }
  case INFO_CALENDAR:
    drawCalendar(gfx, info);
    break;
  default: // INFO_OFF: empty screen
    break;
  }
  scanlines(gfx, 0, 0, SCREEN_W, SCREEN_H);
}

// Wide bold terminal digit for the calendar (7 x 17 px): the 5x7 font with its outer columns 2 px wide and the inner
// ones 1 px wide but smeared 1 px to the right, so every stroke is 2 px and the counters stay open; rows 2 px high,
// the top / middle / bottom bar rows 3 px (a scanline takes one, two stay lit).
static void crtCalDigit(TFT_eSPI &gfx, uint8_t d, int16_t x, int16_t y, uint16_t color)
{
  static const uint8_t COL_X[5] = {0, 2, 3, 4, 5};
  static const uint8_t ROW_Y[7] = {0, 3, 5, 7, 10, 12, 14}, ROW_H[7] = {3, 2, 2, 3, 2, 2, 3};
  for (uint8_t r = 0; r < 7; r++)
    for (uint8_t c = 0; c < 5; c++)
      if (FONT_DIGITS[d][r] & (0x10 >> c))
        gfx.fillRect(x + COL_X[c], y + ROW_Y[r], 2, ROW_H[r], color);
}

// Day number (no leading zero) centered in the CAL_NUM_W box at x
static void crtCalNumber(TFT_eSPI &gfx, uint8_t day, int16_t x, int16_t y, uint16_t color)
{
  if (day >= 10)
  {
    crtCalDigit(gfx, day / 10, x, y, color);
    crtCalDigit(gfx, day % 10, x + 8, y, color);
  }
  else
    crtCalDigit(gfx, day, x + 4, y, color);
}

// Month grid in the style of the unix `cal` command, over the whole tube:
//   DEC 2026
//   M  T  W  T  F    S  S
//   ...day numbers (wide bold 7x17 terminal digits with bloom)...
// Past days are "burnt in": dim filled cells with numbers at ~60 %. Today is an inverse video block with bloom.
// Coming days are bright numbers with a soft bloom. The weekend columns sit after a gap with a dashed rule, in amber.
void CrtFace::drawCalendar(TFT_eSPI &gfx, const InfoData &info)
{
  // header: month bright, year dim (smaller, bottom aligned)
  const int16_t hcw = 4, hch = 4, ycw = 2, ych = 2;
  char year[5];
  uint16_t yv = info.year;
  for (int8_t i = 3; i >= 0; i--, yv /= 10)
    year[i] = '0' + yv % 10;
  year[4] = 0;
  const char *month = monthName(info.month);
  const int16_t mw = textWidth(month, hcw), space = 3 * hcw;
  const int16_t hx = (SCREEN_W - (mw + space + textWidth(year, ycw))) / 2, hy = 6;
  drawText(gfx, month, hx, hy, hcw, hch, 1, col_core);
  drawText(gfx, year, hx + mw + space, hy + 7 * hch - 7 * ych, ycw, ych, 0, col_dim);

  const uint8_t today_col = weekListIndex(info.weekday);
  // weekday initials, today's column bright, the rest readable dim
  const int16_t ly = 42;
  for (uint8_t c = 0; c < 7; c++)
  {
    const bool we = isWeekendIndex(c);
    uint16_t col = (c == today_col) ? (we ? col_acore : col_core) : (we ? past_a : past_g);
    drawGlyph(gfx, WEEK_LETTERS[c], calendarColX(c) + (CAL_NUM_W - 10) / 2 + 1, ly, 2, 2, 0, col);
  }

  // grid: cells of 17 x 25 around the 15 x 17 numbers, spread down to the bottom of the tube
  const uint8_t rows = calendarRows(info);
  const int16_t y0 = 61, y1 = SCREEN_H - 3, ph = 25;
  // dashed rule in the gap before the weekend
  const int16_t dx = calendarDividerX();
  for (int16_t y = calendarRowY(rows, 0, y0, y1, ph); y < calendarRowY(rows, rows - 1, y0, y1, ph) + ph; y += 6)
    gfx.fillRect(dx - 1, y, 2, 3, col_afaint);
  for (uint8_t r = 0; r < rows; r++)
    for (uint8_t c = 0; c < 7; c++)
    {
      const uint8_t d = calendarDay(info, r, c);
      if (d == 0)
        continue;
      const bool we = isWeekendIndex(c);
      const int16_t x = calendarColX(c), y = calendarRowY(rows, r, y0, y1, ph);
      const int16_t ny = y + (ph - 17) / 2;
      if (d == info.day)
      {
        drawBloomRect(gfx, x - 1, y, CAL_NUM_W + 2, ph, 1, we);
        crtCalNumber(gfx, d, x, ny, TFT_BLACK);
      }
      else if (d < info.day)
      {
        gfx.fillRect(x - 1, y, CAL_NUM_W + 2, ph, we ? fill_a : fill_g);
        crtCalNumber(gfx, d, x, ny, we ? past_a : past_g);
      }
      else
      {
        // bloom: the number smeared 1 px up and down at a quarter level (not sideways: the 4 px between numbers stay
        // dark), then the core
        const uint16_t bl = we ? col_abloom1 : col_bloom1;
        crtCalNumber(gfx, d, x, ny - 1, bl);
        crtCalNumber(gfx, d, x, ny + 1, bl);
        crtCalNumber(gfx, d, x, ny, we ? col_acore : col_core);
      }
    }
}

// ISO 8601 week number (weeks start on Monday, week 1 contains the first Thursday)
uint8_t CrtFace::isoWeek(const InfoData &info)
{
  uint16_t doy = info.day;
  for (uint8_t m = 1; m < info.month; m++)
    doy += daysInMonth(info.year, m);
  const int16_t wd = weekListIndex(info.weekday) + 1; // 1 = Monday .. 7 = Sunday
  int16_t w = (doy - wd + 10) / 7;
  auto p = [](uint16_t y) { return (y + y / 4 - y / 100 + y / 400) % 7; };
  auto weeks = [&](uint16_t y) { return (p(y) == 4 || p(y - 1) == 3) ? 53 : 52; };
  if (w < 1)
    return weeks(info.year - 1);
  if (w > weeks(info.year))
    return 1;
  return w;
}

// Terminal style dashed rule: 4 px dashes, 3 px apart, 2 px thick
void CrtFace::drawDashes(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, uint16_t color)
{
  for (int16_t dx = 0; dx < w; dx += 7)
    gfx.fillRect(x + dx, y, (w - dx < 4) ? w - dx : 4, 2, color);
}

void CrtFace::drawGlyph(TFT_eSPI &gfx, char c, int16_t x, int16_t y, int16_t cw, int16_t ch, int16_t grow,
                        uint16_t color)
{
  // Each row is drawn as horizontal runs of set cells (fewer, larger rectangles)
  const uint8_t *g = glyphFor(c);
  for (uint8_t r = 0; r < 7; r++)
  {
    uint8_t bits = g[r];
    uint8_t col = 0;
    while (col < 5)
    {
      if (!(bits & (0x10 >> col)))
      {
        col++;
        continue;
      }
      uint8_t start = col;
      while (col < 5 && (bits & (0x10 >> col)))
        col++;
      gfx.fillRect(x + start * cw - grow, y + r * ch - grow, (col - start) * cw + 2 * grow, ch + 2 * grow, color);
    }
  }
}

void CrtFace::drawText(TFT_eSPI &gfx, const char *text, int16_t x, int16_t y, int16_t cw, int16_t ch, int16_t bloom,
                       uint16_t color, bool amber)
{
  // Character cell = 6 columns (5 + 1 spacing). All bloom layers first, so no bloom covers a neighbor's core.
  const int16_t pitch = 6 * cw;
  int16_t cx;
  if (bloom > 0)
  {
    cx = x;
    for (const char *p = text; *p; p++, cx += pitch)
      drawGlyph(gfx, *p, cx, y, cw, ch, 2 * bloom, amber ? col_abloom2 : col_bloom2);
    cx = x;
    for (const char *p = text; *p; p++, cx += pitch)
      drawGlyph(gfx, *p, cx, y, cw, ch, bloom, amber ? col_abloom1 : col_bloom1);
  }
  cx = x;
  for (const char *p = text; *p; p++, cx += pitch)
    drawGlyph(gfx, *p, cx, y, cw, ch, 0, color);
}

void CrtFace::drawBloomRect(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, int16_t h, int16_t bloom, bool amber)
{
  gfx.fillRect(x - 2 * bloom, y - 2 * bloom, w + 4 * bloom, h + 4 * bloom, amber ? col_abloom2 : col_bloom2);
  gfx.fillRect(x - bloom, y - bloom, w + 2 * bloom, h + 2 * bloom, amber ? col_abloom1 : col_bloom1);
  gfx.fillRect(x, y, w, h, amber ? col_acore : col_core);
}

void CrtFace::scanlines(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, int16_t h)
{
  // Fixed screen rows (y % 3 == 2), so overlapping calls always hit the same lines
  int16_t r = ((y % SCANLINE_PERIOD) + SCANLINE_PERIOD) % SCANLINE_PERIOD;
  int16_t yy = y + ((SCANLINE_PERIOD - 1) - r + SCANLINE_PERIOD) % SCANLINE_PERIOD;
  for (; yy < y + h; yy += SCANLINE_PERIOD)
    gfx.drawFastHLine(x, yy, w, TFT_BLACK);
}

int16_t CrtFace::textWidth(const char *text, int16_t cw)
{
  int16_t n = 0;
  while (text[n])
    n++;
  return n > 0 ? n * 6 * cw - cw : 0;
}
