#include "NeonClockFace.h"
#include <math.h>
#include <string.h>

// Segment bits: a=top, b=top right, c=bottom right, d=bottom, e=bottom left, f=top left, g=middle
static const uint8_t SEGMENTS[11] = {
    0b0111111, // 0
    0b0000110, // 1
    0b1011011, // 2
    0b1001111, // 3
    0b1100110, // 4
    0b1101101, // 5
    0b1111101, // 6
    0b0000111, // 7
    0b1111111, // 8
    0b1101111, // 9
    0b0000000, // blank
};

// Base neon color (warm orange, like a nixie tube) and the weekend accent (pink neon gas)
static const uint16_t BASE = DisplayEffect::rgb(255, 110, 20);
static const uint16_t BASE_HOT = DisplayEffect::rgb(255, 210, 150);
static const uint16_t PINK = DisplayEffect::rgb(255, 40, 150);
static const uint16_t PINK_HOT = DisplayEffect::rgb(255, 190, 225);
static const int16_t BIG_T = 14, BIG_G = 3;

// Tube letters on a 4 x 6 grid: pairs of digits "xy" are points of a polyline, '|' lifts the pen.
// Corners are chamfered, so the letters look like bent glass tubes.
struct TubeGlyph
{
  char ch;
  const char *path;
};
static const TubeGlyph TUBE_FONT[] = {
    {'0', "103041453616050110"},
    {'1', "112026"},
    {'2', "01103041420646"},
    {'3', "01103041423313|334445361605"},
    {'4', "36300444"},
    {'5', "4000033344453606"},
    {'6', "30100105163645443303"},
    {'7', "00404116"},
    {'8', "103041423313020110|1304051636454433"},
    {'9', "43130201103041453616"},
    {'A', "060110304146|0343"},
    {'B', "003041423303|334445360600"},
    {'C', "4130100105163645"},
    {'D', "00304145360600"},
    {'E', "40000646|0333"},
    {'F', "400006|0333"},
    {'G', "41301001051636454323"},
    {'H', "0006|4046|0343"},
    {'I', "2026|1030|1636"},
    {'J', "4045361605"},
    {'L', "000646"},
    {'M', "0600234046"},
    {'N', "06004640"},
    {'O', "103041453616050110"},
    {'P', "06003041423303"},
    {'R', "06003041423303|2346"},
    {'S', "413010010213334445361605"},
    {'T', "0040|2026"},
    {'U', "000516364540"},
    {'V', "002640"},
    {'W', "0006234640"},
    {'Y', "002340|2326"},
};

static const char *tubeGlyph(char ch)
{
  for (uint8_t i = 0; i < sizeof(TUBE_FONT) / sizeof(TUBE_FONT[0]); i++)
    if (TUBE_FONT[i].ch == ch)
      return TUBE_FONT[i].path;
  return nullptr;
}

void NeonClockFace::makeTone(Tone &t, uint16_t base, uint16_t hot)
{
  t.core = dim(base);
  t.hot = dim(hot);              // whitish center of the tube
  t.glow1 = dimLevel(base, 115); // 45 %
  t.glow2 = dimLevel(base, 41);  // 16 %
  t.ghost = dimLevel(base, 18);  // 7 %
  t.past = dimLevel(base, 153);   // calendar: a day already gone, unlit tube at 60 %
  t.halo = dimLevel(base, 77);    // ... and the glow around a coming day's tubes (30 %: glows, digits stay apart)
}

void NeonClockFace::onPalette()
{
  makeTone(tone_main, BASE, BASE_HOT);
  makeTone(tone_weekend, PINK, PINK_HOT);
}

void NeonClockFace::drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y)
{
  drawSegDigit(gfx, digit, {x, y, DIGIT_W, DIGIT_H, BIG_T, BIG_G}, {6, 3, -5}, tone_main);
}

void NeonClockFace::drawColon(TFT_eSPI &gfx)
{
  drawGlowCircle(gfx, COLON_X, COLON_Y1, 7, tone_main);
  drawGlowCircle(gfx, COLON_X, COLON_Y2, 7, tone_main);
}

void NeonClockFace::drawInfo(TFT_eSPI &gfx, const InfoData &info)
{
  switch (info.kind)
  {
  case INFO_DATE:
    drawDate(gfx, info);
    break;
  case INFO_WEEKDAY:
    drawWeekday(gfx, info);
    break;
  case INFO_SECONDS:
    drawSeconds(gfx, info);
    break;
  case INFO_WEEKLIST:
    drawWeekList(gfx, info);
    break;
  case INFO_CALENDAR:
    drawCalendar(gfx, info);
    break;
  default: // INFO_OFF
    break;
  }
}

void NeonClockFace::drawDate(TFT_eSPI &gfx, const InfoData &info)
{
  // Day of month as two segment digits, the month bent from tubes below
  const int16_t w = 52, h = 100, gap = 9;
  const int16_t x0 = (SCREEN_W - (2 * w + gap)) / 2;
  const Glow glow = {4, 2, -3};
  drawSegDigit(gfx, info.day / 10, {x0, 26, w, h, 9, 2}, glow, tone_main);
  drawSegDigit(gfx, info.day % 10, {(int16_t)(x0 + w + gap), 26, w, h, 9, 2}, glow, tone_main);
  drawTubeText(gfx, monthName(info.month), SCREEN_W / 2, 178, 28, 6, 11, 2, {4, 2, -2}, tone_main, true);
}

void NeonClockFace::drawWeekday(TFT_eSPI &gfx, const InfoData &info)
{
  // Three tube letters stacked vertically; pink on Saturday / Sunday
  const Tone &t = isWeekendIndex(weekListIndex(info.weekday)) ? tone_weekend : tone_main;
  const char *name = weekdayName(info.weekday);
  char letter[2] = {0, 0};
  for (uint8_t i = 0; i < 3; i++)
  {
    letter[0] = name[i];
    drawTubeText(gfx, letter, SCREEN_W / 2, 44 + i * 76, 40, 9, 0, 3, {5, 2, -2}, t, true);
  }
}

void NeonClockFace::drawSeconds(TFT_eSPI &gfx, const InfoData &info)
{
  // Calm progress bar: grows by 1/60 every second, restarts every minute.
  // Short tube ticks at 15 / 30 / 45 s light up once the bar has passed them.
  const Tone &t = tone_main;
  const int16_t bx = 60, bw = 15, by = 22, bh = 196;
  const int16_t fill = (int16_t)((info.second + 1) * bh / 60);
  for (uint8_t q = 15; q < 60; q += 15)
  {
    const int16_t ty = by + bh - q * bh / 60;
    const bool on = info.second + 1 >= q;
    for (int8_t side = -1; side <= 1; side += 2)
    {
      const int16_t xa = side < 0 ? bx - 20 : bx + bw + 9, xb = xa + 11;
      if (on)
      {
        drawTube(gfx, xa, ty, xb, ty, 4, t.glow2);
        drawTube(gfx, xa, ty, xb, ty, 2, t.glow1);
        drawTube(gfx, xa, ty, xb, ty, 1, t.core);
      }
      else
        drawTube(gfx, xa, ty, xb, ty, 1, t.ghost);
    }
  }
  gfx.fillRoundRect(bx, by, bw, bh, bw / 2, t.ghost);
  if (fill > 0)
  {
    const int16_t fy = by + bh - fill;
    gfx.fillRoundRect(bx - 4, fy - 4, bw + 8, fill + 8, (bw + 8) / 2, t.glow2);
    gfx.fillRoundRect(bx - 2, fy - 2, bw + 4, fill + 4, (bw + 4) / 2, t.glow1);
    gfx.fillRoundRect(bx, fy, bw, fill, bw / 2, t.core);
    if (fill > 8)
      gfx.fillRoundRect(bx + 4, fy + 4, bw - 8, fill - 8, (bw - 8) / 2, t.hot);
  }
}

void NeonClockFace::drawWeekList(TFT_eSPI &gfx, const InfoData &info)
{
  // All seven days, Monday first. Today: glowing dot + lit tube label; the others are dim unlit tubes.
  // Saturday / Sunday sit apart below a short pink tube, in pink.
  const uint8_t today = weekListIndex(info.weekday);
  const int16_t dot_x = 28, label_x = 86;
  for (uint8_t i = 0; i < 7; i++)
  {
    const bool weekend = isWeekendIndex(i);
    const Tone &t = weekend ? tone_weekend : tone_main;
    const int16_t y = weekend ? 189 + (i - 5) * 29 : 24 + i * 28;
    if (i == today)
    {
      drawGlowCircle(gfx, dot_x, y, 6, t);
      drawTubeText(gfx, weekListLabel(i), label_x, y, 16, 3, 7, 1, {3, 1, 0}, t, true);
    }
    else
    {
      gfx.fillCircle(dot_x, y, 4, t.glow2);
      drawTubeText(gfx, weekListLabel(i), label_x, y, 16, 3, 7, 1, {0, 0, 0}, t, false, t.glow1);
    }
  }
  // divider between the work week and the weekend
  drawTube(gfx, 24, 162, SCREEN_W - 24, 162, 1, tone_weekend.glow2);
}

// Calendar day digits: upright 7-seg, 7 x 18 px, 2 px tube segments meeting only at the corners (separate tubes like
// the big digits). Segment rectangles {x, y, w, h}, bit order a..g as in SEGMENTS.
static const int8_t CAL_SEG[7][4] = {{1, 0, 5, 2}, {5, 2, 2, 6}, {5, 10, 2, 6}, {1, 16, 5, 2},
                                     {0, 10, 2, 6}, {0, 2, 2, 6}, {1, 8, 5, 2}};
static const int16_t CAL_DW = 7, CAL_DH = 18;

void NeonClockFace::drawCalDay(TFT_eSPI &gfx, uint8_t day, int16_t cx, int16_t y, uint16_t core, uint16_t glow)
{
  // Day number centered at cx (no leading zero), top at y. Glyphs laid out by their ink: a 1 lights only its right
  // segments (2 px wide), so it takes 2 px instead of 7 and "11" / "21" do not fall apart. 1 px between digits
  // (2 px next to a 1). No ghosts of the unlit segments: at this size they make a 1 look like an 8.
  // glow != 0: a 1 px halo around the lit tubes.
  uint8_t dg[2], n = 0;
  if (day >= 10)
    dg[n++] = day / 10;
  dg[n++] = day % 10;
  int16_t ink_w = 0, dx[2];
  for (uint8_t i = 0; i < n; i++)
  {
    if (i > 0)
      ink_w += (dg[i] == 1 || dg[i - 1] == 1) ? 2 : 1;
    dx[i] = ink_w - (dg[i] == 1 ? CAL_DW - 2 : 0); // a 1's ink is its right 2 px
    ink_w += dg[i] == 1 ? 2 : CAL_DW;
  }
  const int16_t left = cx - ink_w / 2;
  for (uint8_t pass = glow ? 0 : 1; pass < 2; pass++)
  {
    const int16_t grow = pass == 0 ? 1 : 0;
    const uint16_t color = pass == 0 ? glow : core;
    for (uint8_t i = 0; i < n; i++)
      for (uint8_t sg = 0; sg < 7; sg++)
        if (SEGMENTS[dg[i]] & (1 << sg))
          gfx.fillRect(left + dx[i] + CAL_SEG[sg][0] - grow, y + CAL_SEG[sg][1] - grow, CAL_SEG[sg][2] + 2 * grow,
                       CAL_SEG[sg][3] + 2 * grow, color);
  }
}

void NeonClockFace::drawCalendar(TFT_eSPI &gfx, const InfoData &info)
{
  // Month name in tubes, weekday initials, then the weeks as small neon 7-seg numbers (7 x 18 px, 2 px tubes with a
  // halo) spread over the whole tube on the shared calendar grid. Coming days glow, past days are unlit tubes at
  // ~60 %, today is a lit neon plate (hot center, glow around) with the number dark in it. The weekend glows pink
  // and sits apart, after a gap with a thin pink tube between (at night every gas is red).
  static const char INITIALS[] = "MTWTFSS";
  const uint8_t today_col = weekListIndex(info.weekday);
  drawTubeText(gfx, monthName(info.month), SCREEN_W / 2, 19, 20, 4, 8, 1, {3, 1, 0}, tone_main, true);

  // initials (8 x 12 px, 2 px strokes: the 1 px tube font drawn at 4 offsets): today's column lit, the rest at 60 %
  char letter[2] = {0, 0};
  for (uint8_t c = 0; c < 7; c++)
  {
    const Tone &t = isWeekendIndex(c) ? tone_weekend : tone_main;
    letter[0] = INITIALS[c];
    const int16_t cx = calendarColX(c) + CAL_NUM_W / 2;
    const bool lit = c == today_col;
    if (lit)
      for (uint8_t o = 0; o < 4; o++)
        drawTubeText(gfx, letter, cx + (o & 1), 45 + (o >> 1), 8, 2, 0, 1, {0, 0, 0}, t, false, t.glow2);
    for (uint8_t o = 0; o < 4; o++)
      drawTubeText(gfx, letter, cx + (o & 1), 45 + (o >> 1), 8, 2, 0, 0, {0, 0, 0}, t, false, lit ? t.core : t.past);
  }
  drawTube(gfx, calendarColX(0), 57, calendarColX(6) + CAL_NUM_W, 57, 0, tone_main.glow2);

  const uint8_t rows = calendarRows(info);
  const int16_t y0 = 64, y1 = SCREEN_H - 5; // today's plate reaches 3 px around the number, its glow 2 px more
  const int16_t dx = calendarDividerX();
  drawTube(gfx, dx, calendarRowY(rows, 0, y0, y1, CAL_DH) - 2, dx, calendarRowY(rows, rows - 1, y0, y1, CAL_DH) + CAL_DH + 1,
           0, tone_weekend.glow1);
  for (uint8_t r = 0; r < rows; r++)
    for (uint8_t c = 0; c < 7; c++)
    {
      const uint8_t day = calendarDay(info, r, c);
      if (day == 0)
        continue;
      const Tone &t = isWeekendIndex(c) ? tone_weekend : tone_main;
      const int16_t x = calendarColX(c), y = calendarRowY(rows, r, y0, y1, CAL_DH), cx = x + CAL_NUM_W / 2;
      if (day == info.day)
      {
        const int16_t px = x - 2, py = y - 3, pw = CAL_NUM_W + 4, ph = CAL_DH + 6;
        gfx.fillRoundRect(px - 2, py - 2, pw + 4, ph + 4, 7, t.glow2);
        gfx.fillRoundRect(px - 1, py - 1, pw + 2, ph + 2, 6, t.glow1);
        gfx.fillRoundRect(px, py, pw, ph, 5, t.core);
        gfx.fillRoundRect(px + 2, py + 2, pw - 4, ph - 4, 3, t.hot);
        drawCalDay(gfx, day, cx, y, TFT_BLACK, 0);
      }
      else if (day < info.day)
        drawCalDay(gfx, day, cx, y, t.past, 0);
      else
        drawCalDay(gfx, day, cx, y, t.core, t.halo);
    }
}

void NeonClockFace::drawSegDigit(TFT_eSPI &gfx, uint8_t digit, const DigitGeom &d, const Glow &glow, const Tone &t,
                                 bool ghost)
{
  uint8_t mask = SEGMENTS[digit > 9 ? 10 : digit];
  // 1) ghost of all unlit segments (like a real display), 2) outer glow, 3) inner glow, 4) core, 5) hot center
  if (ghost)
    for (uint8_t s = 0; s < 7; s++)
      if (!(mask & (1 << s)))
        drawSegment(gfx, s, d, 0, t.ghost);
  if (glow.outer > 0)
    for (uint8_t s = 0; s < 7; s++)
      if (mask & (1 << s))
        drawSegment(gfx, s, d, glow.outer, t.glow2);
  if (glow.inner > 0)
    for (uint8_t s = 0; s < 7; s++)
      if (mask & (1 << s))
        drawSegment(gfx, s, d, glow.inner, t.glow1);
  for (uint8_t s = 0; s < 7; s++)
    if (mask & (1 << s))
      drawSegment(gfx, s, d, 0, t.core);
  if (glow.hot < 0)
    for (uint8_t s = 0; s < 7; s++)
      if (mask & (1 << s))
        drawSegment(gfx, s, d, glow.hot, t.hot);
}

void NeonClockFace::drawSegment(TFT_eSPI &gfx, uint8_t seg, const DigitGeom &d, int16_t grow, uint16_t color)
{
  int16_t x, y, w, h;
  const int16_t half = d.h / 2;
  const int16_t vlen = half - d.t / 2 - 2 * d.g;
  switch (seg)
  {
  case 0: // a
    x = d.x + d.t / 2 + d.g; y = d.y; w = d.w - d.t - 2 * d.g; h = d.t;
    break;
  case 1: // b
    x = d.x + d.w - d.t; y = d.y + d.t / 2 + d.g; w = d.t; h = vlen;
    break;
  case 2: // c
    x = d.x + d.w - d.t; y = d.y + half + d.g; w = d.t; h = vlen;
    break;
  case 3: // d
    x = d.x + d.t / 2 + d.g; y = d.y + d.h - d.t; w = d.w - d.t - 2 * d.g; h = d.t;
    break;
  case 4: // e
    x = d.x; y = d.y + half + d.g; w = d.t; h = vlen;
    break;
  case 5: // f
    x = d.x; y = d.y + d.t / 2 + d.g; w = d.t; h = vlen;
    break;
  default: // g
    x = d.x + d.t / 2 + d.g; y = d.y + half - d.t / 2; w = d.w - d.t - 2 * d.g; h = d.t;
    break;
  }
  x -= grow;
  y -= grow;
  w += 2 * grow;
  h += 2 * grow;
  if (w <= 0 || h <= 0)
    return;
  gfx.fillRoundRect(x, y, w, h, min(w, h) / 2, color);
}

void NeonClockFace::drawGlowCircle(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t r, const Tone &t)
{
  gfx.fillCircle(x, y, r + 6, t.glow2);
  gfx.fillCircle(x, y, r + 3, t.glow1);
  gfx.fillCircle(x, y, r, t.core);
  gfx.fillCircle(x, y, r / 2, t.hot);
}

void NeonClockFace::drawTube(TFT_eSPI &gfx, int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t r, uint16_t color)
{
  // A straight piece of tube: a capsule of radius r (r = 0: a 1 px line)
  if (r <= 0)
  {
    gfx.drawLine(x0, y0, x1, y1, color);
    return;
  }
  gfx.fillCircle(x0, y0, r, color);
  gfx.fillCircle(x1, y1, r, color);
  if (y0 == y1)
    gfx.fillRect(min(x0, x1), y0 - r, abs(x1 - x0) + 1, 2 * r + 1, color);
  else if (x0 == x1)
    gfx.fillRect(x0 - r, min(y0, y1), 2 * r + 1, abs(y1 - y0) + 1, color);
  else
  {
    const float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    const int16_t ox = (int16_t)lroundf(-dy * r / len), oy = (int16_t)lroundf(dx * r / len);
    gfx.fillTriangle(x0 + ox, y0 + oy, x1 + ox, y1 + oy, x1 - ox, y1 - oy, color);
    gfx.fillTriangle(x0 + ox, y0 + oy, x1 - ox, y1 - oy, x0 - ox, y0 - oy, color);
  }
}

void NeonClockFace::drawTubeText(TFT_eSPI &gfx, const char *text, int16_t cx, int16_t cy, int16_t gw, int16_t sy,
                                 int16_t gap, int16_t r, const Glow &glow, const Tone &t, bool lit, uint16_t flat)
{
  const int16_t n = strlen(text);
  if (n == 0)
    return;
  const int16_t total = n * gw + (n - 1) * gap;
  const int16_t left = cx - total / 2, top = cy - 3 * sy;
  // Layers like a real tube: outer glow, inner glow, core, hot center (each layer over all letters)
  const int16_t grow[4] = {glow.outer, glow.inner, 0, glow.hot};
  const uint16_t color[4] = {t.glow2, t.glow1, t.core, t.hot};
  for (uint8_t layer = 0; layer < 4; layer++)
  {
    if (layer != 2 && (!lit || grow[layer] == 0))
      continue;
    const int16_t rr = r + grow[layer];
    if (rr < 0)
      continue;
    const uint16_t c = lit ? color[layer] : flat;
    for (int16_t i = 0; i < n; i++)
    {
      const char *p = tubeGlyph(text[i]);
      if (p == nullptr)
        continue;
      const int16_t ox = left + i * (gw + gap);
      int16_t px = -1, py = -1;
      while (p[0] && p[1])
      {
        if (p[0] == '|')
        {
          px = -1;
          p++;
          continue;
        }
        const int16_t x = ox + (p[0] - '0') * gw / 4, y = top + (p[1] - '0') * sy;
        if (px >= 0)
          drawTube(gfx, px, py, x, y, rr, c);
        px = x;
        py = y;
        p += 2;
      }
    }
  }
}
