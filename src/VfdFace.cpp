#include "VfdFace.h"
#include <stdio.h>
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

// Weekday annunciators, Monday first
static const char *const WD_LABELS[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};

const char *const VfdFace::VARIANTS[] = {"Cyan", "Red"};
const uint8_t VfdFace::NUM_VARIANTS = sizeof(VARIANTS) / sizeof(VARIANTS[0]);

// Base VFD phosphor color (cyan-teal)
static const uint16_t BASE = DisplayEffect::rgb(60, 255, 210);
// Weekend accent: amber phosphor (multi-colour VFD annunciators)
static const uint16_t AMBER = DisplayEffect::rgb(255, 165, 45);
// Red variant (owner: a real deep red, not red-orange; black field): pure red segments, the glow the same red at its
// lower levels, a dark red mesh over the lit segments only, unlit segments a very dark red, the weekend amber.
static const uint32_t RED_CORE_24 = 0xFF0000, RED_MESH_24 = 0x5A0000;
static const uint16_t RED_CORE = DisplayEffect::rgb(0xFF, 0x00, 0x00), RED_MESH = DisplayEffect::rgb(0x5A, 0x00, 0x00);

uint8_t VfdFace::variantSwatches(uint8_t v, uint32_t out[3])
{
  if (v == V_RED)
  {
    out[0] = RED_CORE_24, out[1] = 0xFFA52D, out[2] = RED_MESH_24;
    return 3;
  }
  out[0] = 0x3CFFD2, out[1] = 0xFFA52D, out[2] = 0x0F5A4A;
  return 3;
}

uint32_t VfdFace::backlightColor(uint8_t v) { return v == V_RED ? 0xFF0000 : 0x30FFD0; }
static const int16_t SLANT_DEN = 8; // italic slant: x shifts by dy / 8 (~7 degrees)
static const int16_t MESH = 4;      // pitch of the grid mesh in pixels
static const int16_t BIG_T = 14, BIG_G = 2;
static const int16_t BAR_SEGS = 20; // seconds bar segments

static inline int16_t imin(int16_t a, int16_t b) { return a < b ? a : b; }
static inline int16_t imax(int16_t a, int16_t b) { return a > b ? a : b; }

// First multiple of MESH that is >= v
static inline int16_t meshStart(int16_t v)
{
  int16_t r = ((v % MESH) + MESH) % MESH;
  return r ? v + (MESH - r) : v;
}

// Range [lo, hi] of coordinate `a` where a convex polygon crosses the line b == v.
static bool polySpan(const int16_t *a, const int16_t *b, uint8_t n, int16_t v, int16_t &lo, int16_t &hi)
{
  lo = INT16_MAX;
  hi = INT16_MIN;
  for (uint8_t i = 0; i < n; i++)
  {
    uint8_t j = (i + 1) % n;
    int16_t b0 = b[i], b1 = b[j];
    if ((v < b0 && v < b1) || (v > b0 && v > b1))
      continue;
    int16_t a0 = a[i], a1 = a[j];
    if (b0 == b1)
    {
      lo = imin(lo, imin(a0, a1));
      hi = imax(hi, imax(a0, a1));
    }
    else
    {
      int16_t c = a0 + (int32_t)(v - b0) * (a1 - a0) / (b1 - b0);
      lo = imin(lo, c);
      hi = imax(hi, c);
    }
  }
  return lo <= hi;
}

// Convex polygon as a triangle fan
static void fillPoly(TFT_eSPI &gfx, const int16_t *px, const int16_t *py, uint8_t n, uint16_t color)
{
  for (uint8_t i = 1; i + 1 < n; i++)
    gfx.fillTriangle(px[0], py[0], px[i], py[i], px[i + 1], py[i + 1], color);
}

// Grid mesh clipped to a convex polygon (horizontal + vertical lines every MESH pixels)
static void meshPoly(TFT_eSPI &gfx, const int16_t *px, const int16_t *py, uint8_t n, uint16_t color)
{
  int16_t x0 = px[0], x1 = px[0], y0 = py[0], y1 = py[0];
  for (uint8_t i = 1; i < n; i++)
  {
    x0 = imin(x0, px[i]);
    x1 = imax(x1, px[i]);
    y0 = imin(y0, py[i]);
    y1 = imax(y1, py[i]);
  }
  int16_t lo, hi;
  for (int16_t y = meshStart(y0); y <= y1; y += MESH)
    if (polySpan(px, py, n, y, lo, hi))
      gfx.drawFastHLine(lo, y, hi - lo + 1, color);
  for (int16_t x = meshStart(x0); x <= x1; x += MESH)
    if (polySpan(py, px, n, x, lo, hi))
      gfx.drawFastVLine(x, lo, hi - lo + 1, color);
}

// Black mesh over a rectangle (used over text, whose pixels are not known as a polygon)
static void meshRect(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t w, int16_t h)
{
  for (int16_t yy = meshStart(y); yy < y + h; yy += MESH)
    gfx.drawFastHLine(x, yy, w, TFT_BLACK);
  for (int16_t xx = meshStart(x); xx < x + w; xx += MESH)
    gfx.drawFastVLine(xx, y, h, TFT_BLACK);
}

// Horizontal hexagon from x0 to x1 (pointed ends) around yc, half thickness ht
static void hexH(int16_t x0, int16_t x1, int16_t yc, int16_t ht, int16_t *px, int16_t *py)
{
  px[0] = x0;      py[0] = yc;
  px[1] = x0 + ht; py[1] = yc - ht;
  px[2] = x1 - ht; py[2] = yc - ht;
  px[3] = x1;      py[3] = yc;
  px[4] = x1 - ht; py[4] = yc + ht;
  px[5] = x0 + ht; py[5] = yc + ht;
}

// Vertical hexagon from y0 to y1 (pointed ends) around xc, half thickness ht
static void hexV(int16_t xc, int16_t y0, int16_t y1, int16_t ht, int16_t *px, int16_t *py)
{
  px[0] = xc;      py[0] = y0;
  px[1] = xc + ht; py[1] = y0 + ht;
  px[2] = xc + ht; py[2] = y1 - ht;
  px[3] = xc;      py[3] = y1;
  px[4] = xc - ht; py[4] = y1 - ht;
  px[5] = xc - ht; py[5] = y0 + ht;
}

// Italic shear: points above base_y move right
static void shear(int16_t *px, const int16_t *py, uint8_t n, int16_t base_y)
{
  for (uint8_t i = 0; i < n; i++)
    px[i] += (base_y - py[i]) / SLANT_DEN;
}

void VfdFace::makeInk(Ink &ink, uint16_t base, uint8_t level, uint16_t glow, uint16_t mesh)
{
  auto lv = [&](uint16_t l) { return dimLevel(base, (uint8_t)(l * level / 255)); };
  auto lc = [&](uint16_t c, uint16_t l) { return dimLevel(c, (uint8_t)(l * level / 255)); };
  ink.core = lv(255);
  ink.mesh = mesh ? lc(mesh, 255) : lv(95); // 37 %: mesh lines over lit segments (Red: the deep red mesh)
  ink.glow1 = glow ? lc(glow, 70) : lv(70); // 27 %
  ink.glow2 = glow ? lc(glow, 30) : lv(28); // 11 %
  ink.ghost = dimLevel(base, 20);      // 8 %: unlit segments (not scaled: ghosts stay ghosts)
  ink.ghost_text = dimLevel(base, 36); // 14 %: unlit annunciators (thin strokes need a bit more)
  ink.scale = lv(90);                  // 35 %: scale labels, quiet text
}

void VfdFace::onPalette()
{
  // night red: one night look for every variant (like Pixel): the red phosphor through the luma-preserving night tint
  // would come out darker than the night look of Cyan, which the night level is tuned for
  const bool red = variant() == V_RED && !nightRed();
  const uint16_t base = red ? RED_CORE : BASE, glow = 0, mesh = red ? RED_MESH : 0;
  makeInk(ink_main, base, 255, glow, mesh);
  makeInk(ink_past, base, 185, glow, mesh);
  makeInk(ink_cal_past, base, 155, glow, mesh); // ~60 %: calendar days already gone, quieter but readable
  if (red)
  {
    // pure red has a third of the cyan's light: the unlit segments a little higher so they stay a very dark red
    ink_main.ghost = ink_past.ghost = ink_cal_past.ghost = dimLevel(base, 28);
    ink_main.ghost_text = ink_past.ghost_text = ink_cal_past.ghost_text = dimLevel(base, 44);
  }
  if (nightRed())
  {
    // all phosphors turn the same red at night: the weekend is set apart by a lower level (plus the layout gap)
    makeInk(ink_wkd, base, 205, glow, mesh);
    makeInk(ink_past_wkd, base, 120, glow, mesh);
    makeInk(ink_cal_past_wkd, base, 125, glow, mesh);
  }
  else
  {
    makeInk(ink_wkd, AMBER, 255);
    makeInk(ink_past_wkd, AMBER, 185);
    makeInk(ink_cal_past_wkd, AMBER, 155);
  }
}

void VfdFace::drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y)
{
  drawSegDigit(gfx, digit, {x, y, DIGIT_W, DIGIT_H, BIG_T, BIG_G}, {4, 2}, ink_main);
}

void VfdFace::drawColon(TFT_eSPI &gfx)
{
  // Dots follow the italic slant of the digits (shift relative to the digit middle)
  const int16_t mid = DIGIT_Y + DIGIT_H / 2;
  drawDot(gfx, COLON_X + (mid - COLON_Y1) / SLANT_DEN, COLON_Y1);
  drawDot(gfx, COLON_X + (mid - COLON_Y2) / SLANT_DEN, COLON_Y2);
}

void VfdFace::drawInfo(TFT_eSPI &gfx, const InfoData &info)
{
  switch (info.kind)
  {
  case INFO_DATE:
    drawDate(gfx, info);
    break;
  case INFO_WEEKLIST:
    drawWeekdays(gfx, info);
    break;
  case INFO_WEEKDAY:
    drawWeekdayName(gfx, info);
    break;
  case INFO_SECONDS:
    drawSecondsBar(gfx, info);
    break;
  case INFO_CALENDAR:
    drawCalendar(gfx, info);
    break;
  default: // INFO_OFF
    break;
  }
}

void VfdFace::segmentPoly(uint8_t seg, const DigitGeom &d, int16_t grow, Poly &p)
{
  const int16_t uw = d.w - d.h / SLANT_DEN; // upright width before the shear
  const int16_t ht = d.t / 2 + grow;
  const int16_t L = d.x + d.t / 2, R = d.x + uw - d.t / 2;
  const int16_t T = d.y + d.t / 2, M = d.y + d.h / 2, B = d.y + d.h - d.t / 2;
  const int16_t g = d.g - grow;
  switch (seg)
  {
  case 0: // a
    hexH(L + g, R - g, T, ht, p.x, p.y);
    break;
  case 1: // b
    hexV(R, T + g, M - g, ht, p.x, p.y);
    break;
  case 2: // c
    hexV(R, M + g, B - g, ht, p.x, p.y);
    break;
  case 3: // d
    hexH(L + g, R - g, B, ht, p.x, p.y);
    break;
  case 4: // e
    hexV(L, M + g, B - g, ht, p.x, p.y);
    break;
  case 5: // f
    hexV(L, T + g, M - g, ht, p.x, p.y);
    break;
  default: // g
    hexH(L + g, R - g, M, ht, p.x, p.y);
    break;
  }
  p.n = 6;
  shear(p.x, p.y, p.n, d.y + d.h);
}

void VfdFace::drawSegDigit(TFT_eSPI &gfx, uint8_t digit, const DigitGeom &d, const Glow &glow, const Ink &ink,
                           bool mesh, bool ghosts)
{
  uint8_t mask = SEGMENTS[digit > 9 ? 10 : digit];
  Poly p;
  // 1) faint unlit segments, 2) outer glow, 3) inner glow, 4) core, 5) mesh on top of the core
  if (ghosts)
    for (uint8_t s = 0; s < 7; s++)
      if (!(mask & (1 << s)))
      {
        segmentPoly(s, d, 0, p);
        fillPoly(gfx, p.x, p.y, p.n, ink.ghost);
      }
  if (glow.outer > 0)
    for (uint8_t s = 0; s < 7; s++)
      if (mask & (1 << s))
      {
        segmentPoly(s, d, glow.outer, p);
        fillPoly(gfx, p.x, p.y, p.n, ink.glow2);
      }
  if (glow.inner > 0)
    for (uint8_t s = 0; s < 7; s++)
      if (mask & (1 << s))
      {
        segmentPoly(s, d, glow.inner, p);
        fillPoly(gfx, p.x, p.y, p.n, ink.glow1);
      }
  for (uint8_t s = 0; s < 7; s++)
    if (mask & (1 << s))
    {
      segmentPoly(s, d, 0, p);
      fillPoly(gfx, p.x, p.y, p.n, ink.core);
      if (mesh)
        meshPoly(gfx, p.x, p.y, p.n, ink.mesh);
    }
}

void VfdFace::drawLitPoly(TFT_eSPI &gfx, const Poly &core, const Poly &inner, const Poly &outer, const Ink &ink)
{
  fillPoly(gfx, outer.x, outer.y, outer.n, ink.glow2);
  fillPoly(gfx, inner.x, inner.y, inner.n, ink.glow1);
  fillPoly(gfx, core.x, core.y, core.n, ink.core);
  meshPoly(gfx, core.x, core.y, core.n, ink.mesh);
}

// Slanted rectangle (parallelogram) centered at cx,cy, half sizes hw,hh; sheared around cy
static void slantRect(int16_t cx, int16_t cy, int16_t hw, int16_t hh, int16_t *px, int16_t *py)
{
  px[0] = cx - hw; py[0] = cy - hh;
  px[1] = cx + hw; py[1] = cy - hh;
  px[2] = cx + hw; py[2] = cy + hh;
  px[3] = cx - hw; py[3] = cy + hh;
  shear(px, py, 4, cy);
}

void VfdFace::drawDot(TFT_eSPI &gfx, int16_t cx, int16_t cy)
{
  // Small slanted rectangle (parallelogram), like a VFD colon element
  const int16_t hw = 5, hh = 6;
  Poly layer[3]; // core, inner glow, outer glow
  const int16_t grow[3] = {0, 2, 4};
  for (uint8_t i = 0; i < 3; i++)
  {
    layer[i].n = 4;
    slantRect(cx, cy, hw + grow[i], hh + grow[i], layer[i].x, layer[i].y);
  }
  drawLitPoly(gfx, layer[0], layer[1], layer[2], ink_main);
}

void VfdFace::drawVfdText(TFT_eSPI &gfx, const char *text, int16_t cx, int16_t cy, uint8_t font, uint8_t size,
                          bool lit, const Ink &ink, bool mesh)
{
  gfx.setTextDatum(MC_DATUM);
  gfx.setTextSize(size);
  if (!lit)
  {
    gfx.setTextColor(ink.ghost_text);
    gfx.drawString(text, cx, cy, font);
  }
  else
  {
    const int16_t o = size; // glow offset grows with the text size
    gfx.setTextColor(ink.glow2);
    for (int8_t dx = -1; dx <= 1; dx++)
      for (int8_t dy = -1; dy <= 1; dy++)
        if (dx || dy)
          gfx.drawString(text, cx + dx * o, cy + dy * o, font);
    gfx.setTextColor(ink.core);
    gfx.drawString(text, cx, cy, font);
    if (mesh)
    {
      // grid mesh over the text block
      int16_t w = gfx.textWidth(text, font) + 2 * o + 2;
      int16_t h = gfx.fontHeight(font) + 2 * o + 2;
      meshRect(gfx, cx - w / 2, cy - h / 2, w, h);
    }
  }
  gfx.setTextSize(1);
  gfx.setTextDatum(TL_DATUM);
}

// A small field of 7-seg digits (thin segments, no mesh) centered at cx, top at y. Unlit = ghosts only.
void VfdFace::drawSmallNumber(TFT_eSPI &gfx, uint16_t value, uint8_t digits, int16_t cx, int16_t y, int16_t w,
                              int16_t h, const Ink &ink, bool lit)
{
  const int16_t gap = imax(2, w / 5), t = imax(2, h / 8);
  int16_t x = cx - (digits * w + (digits - 1) * gap) / 2;
  uint16_t div = 1;
  for (uint8_t i = 1; i < digits; i++)
    div *= 10;
  for (uint8_t i = 0; i < digits; i++, div /= 10)
  {
    uint8_t dg = lit ? (value / div) % 10 : BLANK;
    drawSegDigit(gfx, dg, {x, y, w, h, t, 1}, {(int8_t)(h >= 20 ? 2 : 1), 0}, ink, false);
    x += w + gap;
  }
}

void VfdFace::drawDate(TFT_eSPI &gfx, const InfoData &info)
{
  // Day of month as two small slanted segment digits, month annunciator, the year as tiny digits below
  const int16_t w = 50, h = 92, gap = 8, y = 24;
  int16_t x0 = (SCREEN_W - (2 * w + gap)) / 2;
  const Glow small_glow = {3, 1};
  drawSegDigit(gfx, info.day / 10, {x0, y, w, h, 8, 2}, small_glow, ink_main);
  drawSegDigit(gfx, info.day % 10, {(int16_t)(x0 + w + gap), y, w, h, 8, 2}, small_glow, ink_main);
  drawVfdText(gfx, monthName(info.month), SCREEN_W / 2, 158, 4, 2, true, ink_main);
  drawSmallNumber(gfx, info.year, 4, SCREEN_W / 2, 196, 16, 26, ink_past, true);
}

// Seven slanted pips (Monday first, small gap before the weekend), x center of pip i
static const int16_t PIP_W = 13, PIP_GAP = 4, PIP_WKD_GAP = 9;
static int16_t pipX(uint8_t i)
{
  const int16_t total = 7 * PIP_W + 5 * PIP_GAP + PIP_WKD_GAP;
  int16_t x = (ClockFaceBase::SCREEN_W - total) / 2 + i * (PIP_W + PIP_GAP);
  if (i >= 5)
    x += PIP_WKD_GAP - PIP_GAP;
  return x + PIP_W / 2;
}

void VfdFace::drawWeekdayName(TFT_eSPI &gfx, const InfoData &info)
{
  // Today's name, letters stacked vertically (amber on the weekend), a row of week pips underneath
  const uint8_t today = weekListIndex(info.weekday);
  const Ink &ink = isWeekendIndex(today) ? ink_wkd : ink_main;
  const char *name = weekdayName(info.weekday);
  char letter[2] = {0, 0};
  for (uint8_t i = 0; i < 3; i++)
  {
    letter[0] = name[i];
    drawVfdText(gfx, letter, SCREEN_W / 2, 40 + i * 62, 4, 2, true, ink);
  }
  const int16_t cy = 222;
  Poly core, inner, outer;
  core.n = inner.n = outer.n = 4;
  for (uint8_t i = 0; i < 7; i++)
  {
    const Ink &pi = isWeekendIndex(i) ? ink_wkd : ink_main;
    int16_t cx = pipX(i);
    slantRect(cx, cy, PIP_W / 2, 3, core.x, core.y);
    if (i == today)
    {
      slantRect(cx, cy, PIP_W / 2 + 1, 4, inner.x, inner.y);
      slantRect(cx, cy, PIP_W / 2 + 3, 6, outer.x, outer.y);
      drawLitPoly(gfx, core, inner, outer, pi);
    }
    else
    {
      fillPoly(gfx, core.x, core.y, 4, pi.ghost_text);
    }
  }
}

void VfdFace::drawWeekdays(TFT_eSPI &gfx, const InfoData &info)
{
  // All seven annunciators stacked, the current one lit with a pointer, the others faint.
  // Saturday / Sunday: amber phosphor, after a gap with a thin divider.
  const uint8_t current = weekListIndex(info.weekday);
  const int16_t pitch = 28, wkd_gap = 14;
  const int16_t y0 = (SCREEN_H - (6 * pitch + wkd_gap)) / 2 + 1;
  const int16_t label_x = 80, arrow_x = 34;
  for (uint8_t i = 0; i < 7; i++)
  {
    int16_t cy = y0 + i * pitch + (isWeekendIndex(i) ? wkd_gap : 0);
    bool lit = (i == current);
    const Ink &ink = isWeekendIndex(i) ? ink_wkd : ink_main;
    if (lit)
    {
      gfx.fillTriangle(arrow_x - 2, cy - 9, arrow_x - 2, cy + 9, arrow_x + 11, cy, ink.glow2);
      gfx.fillTriangle(arrow_x, cy - 6, arrow_x, cy + 6, arrow_x + 8, cy, ink.core);
    }
    else
    {
      gfx.fillTriangle(arrow_x, cy - 6, arrow_x, cy + 6, arrow_x + 8, cy, ink.ghost);
    }
    drawVfdText(gfx, WD_LABELS[i], label_x, cy, 4, 1, lit, ink);
  }
  // thin divider in the gap before the weekend
  const int16_t dy = y0 + 4 * pitch + (pitch + wkd_gap) / 2;
  int16_t px[6], py[6];
  hexH(arrow_x - 2, SCREEN_W - 22, dy, 1, px, py);
  fillPoly(gfx, px, py, 6, ink_wkd.ghost_text);
}

void VfdFace::drawSecondsBar(TFT_eSPI &gfx, const InfoData &info)
{
  // 20 stacked slanted segments, lighting up from the bottom during the minute (1 segment = 3 s)
  const Ink &k = ink_main;
  const int16_t seg_w = 46, ht = 3, pitch = 10, top = 20;
  const int16_t base_y = top + BAR_SEGS * pitch; // 220
  // bar on the inner side, scale labels on the outer side of the clock
  const int16_t bar_x = info.left ? 40 : 24; // upright left edge at the bottom
  const int16_t label_x = info.left ? 20 : bar_x + seg_w + 14;
  const int16_t lit = (int16_t)info.second * BAR_SEGS / 60 + 1;

  Poly p[BAR_SEGS];
  for (int16_t i = 0; i < BAR_SEGS; i++)
  {
    int16_t yc = base_y - i * pitch - pitch / 2;
    hexH(bar_x, bar_x + seg_w, yc, ht, p[i].x, p[i].y);
    p[i].n = 6;
    shear(p[i].x, p[i].y, 6, base_y);
  }
  for (int16_t i = lit; i < BAR_SEGS; i++)
    fillPoly(gfx, p[i].x, p[i].y, 6, k.ghost);
  Poly g;
  for (int16_t i = 0; i < lit; i++)
  {
    int16_t yc = base_y - i * pitch - pitch / 2;
    hexH(bar_x - 3, bar_x + seg_w + 3, yc, ht + 3, g.x, g.y);
    shear(g.x, g.y, 6, base_y);
    fillPoly(gfx, g.x, g.y, 6, k.glow2);
  }
  for (int16_t i = 0; i < lit; i++)
  {
    int16_t yc = base_y - i * pitch - pitch / 2;
    hexH(bar_x - 1, bar_x + seg_w + 1, yc, ht + 1, g.x, g.y);
    shear(g.x, g.y, 6, base_y);
    fillPoly(gfx, g.x, g.y, 6, k.glow1);
  }
  for (int16_t i = 0; i < lit; i++)
  {
    fillPoly(gfx, p[i].x, p[i].y, 6, k.core);
    meshPoly(gfx, p[i].x, p[i].y, 6, k.mesh);
  }

  // Scale 0 / 15 / 30 / 45 / 60 at the group boundaries, following the slant; reached marks brighter
  static const char *const LABELS[5] = {"0", "15", "30", "45", "60"};
  gfx.setTextDatum(MC_DATUM);
  for (uint8_t m = 0; m < 5; m++)
  {
    int16_t y = base_y - m * (BAR_SEGS / 4) * pitch;
    int16_t x = label_x + (base_y - y) / SLANT_DEN;
    if (!info.left)
      x = imin(x, SCREEN_W - 9);
    gfx.setTextColor((m * 15 <= info.second) ? k.scale : k.ghost_text);
    gfx.drawString(LABELS[m], x, y, 2);
  }
  gfx.setTextDatum(TL_DATUM);
}

// A short number in font 2 with tighter letter spacing (centered at cx, cy): two digits fit a 19 px column
// Calendar 7-seg digit, upright 7 x 18 px with 2 px segments (chamfered corners), slanted like the big digits.
// Upright segment rectangles {x, y, w, h}, bit order a..g as in SEGMENTS.
static const int8_t CAL_SEG[7][4] = {{1, 0, 5, 2}, {5, 2, 2, 6}, {5, 10, 2, 6}, {1, 16, 5, 2},
                                     {0, 10, 2, 6}, {0, 2, 2, 6}, {1, 8, 5, 2}};
static const int16_t CAL_DH = 18;

// Segment `s` grown by `grow` px, sheared like the big digits (x shifts by (rows above the base) / SLANT_DEN)
static void calSeg(TFT_eSPI &gfx, uint8_t s, int16_t x, int16_t y, int16_t grow, uint16_t color)
{
  const int16_t sx = CAL_SEG[s][0] - grow, sy = CAL_SEG[s][1] - grow;
  const int16_t sw = CAL_SEG[s][2] + 2 * grow, sh = CAL_SEG[s][3] + 2 * grow;
  for (int16_t r = sy; r < sy + sh; r++)
    gfx.fillRect(x + sx + (CAL_DH - 1 - r) / SLANT_DEN, y + r, sw, 1, color);
}

// Day number (no leading zero) in the CAL_NUM_W box at x: optional ghosts of the unlit segments, a 1 px glow, the core.
// glow / ghost = 0: none. The calendar draws no ghosts: at this size they turn a 1 into an 8 on the panel.
static void calNumber(TFT_eSPI &gfx, uint8_t day, int16_t x, int16_t y, uint16_t core, uint16_t glow, uint16_t ghost)
{
  int16_t dx[2];
  uint8_t dg[2], n = 0;
  // a 1 lights only its right segments: as the ones digit (or alone) it moves left, so "21" does not read "2 1"
  const int16_t one = (day % 10 == 1) ? 3 : 0;
  if (day >= 10)
  {
    dx[n] = x, dg[n++] = day / 10;
    dx[n] = x + 8 - one, dg[n++] = day % 10;
  }
  else
    dx[n] = x + 4 - one, dg[n++] = day;
  for (uint8_t pass = 0; pass < 3; pass++)
    for (uint8_t i = 0; i < n; i++)
      for (uint8_t sg = 0; sg < 7; sg++)
      {
        const bool on = SEGMENTS[dg[i]] & (1 << sg);
        if (pass == 0 && !on && ghost)
          calSeg(gfx, sg, dx[i], y, 0, ghost);
        else if (pass == 1 && on && glow)
          calSeg(gfx, sg, dx[i], y, 1, glow);
        else if (pass == 2 && on)
          calSeg(gfx, sg, dx[i], y, 0, core);
      }
}

void VfdFace::drawCalendar(TFT_eSPI &gfx, const InfoData &info)
{
  // Month annunciator + year (small 7-seg), weekday initials, then the weeks as slanted 7-seg numbers (7 x 18 px, 2 px
  // segments) over a row of bar segments, spread down to the bottom of the tube.
  // Coming days fully lit; past days at ~60 % with their bar lit (the month fills up); today a lit block with the
  // number dark in it. Weekend columns amber, after a gap with a ghost rule (night red makes every phosphor red).
  static const char *const INITIALS[7] = {"M", "T", "W", "T", "F", "S", "S"};
  const uint8_t today_col = weekListIndex(info.weekday);

  // header
  const int16_t hy = 18;
  drawVfdText(gfx, monthName(info.month), 36, hy, 4, 1, true, ink_main);
  drawSmallNumber(gfx, info.year, 4, 100, hy - 10, 10, 20, ink_past, true);

  // initials row (bold: drawn twice 1 px apart)
  gfx.setTextDatum(MC_DATUM);
  gfx.setTextSize(1);
  for (uint8_t c = 0; c < 7; c++)
  {
    const bool wkd = isWeekendIndex(c);
    const Ink &ink = c == today_col ? (wkd ? ink_wkd : ink_main) : (wkd ? ink_cal_past_wkd : ink_cal_past);
    gfx.setTextColor(ink.core);
    const int16_t cx = calendarColX(c) + CAL_NUM_W / 2 + 1;
    gfx.drawString(INITIALS[c], cx, 45, 2);
    gfx.drawString(INITIALS[c], cx + 1, 45, 2);
  }
  gfx.setTextDatum(TL_DATUM);
  int16_t px[6], py[6];
  hexH(calendarColX(0), calendarColX(6) + CAL_NUM_W, 56, 1, px, py);
  fillPoly(gfx, px, py, 6, ink_main.ghost_text);

  // grid: cell = number (18) + 3 px + bar (3), today's block reaches 3 px above the number
  const uint8_t rows = calendarRows(info);
  const int16_t y0 = 63, y1 = SCREEN_H - 2, ph = 24;
  {
    const int16_t dx = calendarDividerX();
    hexV(dx, calendarRowY(rows, 0, y0, y1, ph) - 3, calendarRowY(rows, rows - 1, y0, y1, ph) + ph, 1, px, py);
    fillPoly(gfx, px, py, 6, ink_wkd.ghost);
  }
  for (uint8_t r = 0; r < rows; r++)
    for (uint8_t c = 0; c < 7; c++)
    {
      const uint8_t day = calendarDay(info, r, c);
      const bool wkd = isWeekendIndex(c);
      const Ink &lit_ink = wkd ? ink_wkd : ink_main;
      const Ink &past_ink = wkd ? ink_cal_past_wkd : ink_cal_past;
      const int16_t x = calendarColX(c), y = calendarRowY(rows, r, y0, y1, ph);
      const int16_t cx = x + CAL_NUM_W / 2, by = y + ph - 2;
      Poly bar;
      bar.n = 6;
      hexH(cx - 7, cx + 7, by, 1, bar.x, bar.y);
      if (day == 0)
      {
        fillPoly(gfx, bar.x, bar.y, 6, lit_ink.ghost);
        continue;
      }
      if (day == info.day)
      {
        // lit block (solid, no mesh) with the number dark in it, bar lit like the past ones
        Poly core, inner, outer;
        core.n = inner.n = outer.n = 4;
        const int16_t hw = CAL_NUM_W / 2 + 2, hh = CAL_DH / 2 + 3, bcy = y + CAL_DH / 2;
        slantRect(cx + 1, bcy, hw, hh, core.x, core.y);
        slantRect(cx + 1, bcy, hw + 1, hh + 1, inner.x, inner.y);
        slantRect(cx + 1, bcy, hw + 2, hh + 2, outer.x, outer.y);
        fillPoly(gfx, outer.x, outer.y, 4, lit_ink.glow2);
        fillPoly(gfx, inner.x, inner.y, 4, lit_ink.glow1);
        fillPoly(gfx, core.x, core.y, 4, lit_ink.core);
        calNumber(gfx, day, x, y, TFT_BLACK, 0, 0);
        fillPoly(gfx, bar.x, bar.y, 6, lit_ink.core);
      }
      else if (day < info.day)
      {
        calNumber(gfx, day, x, y, past_ink.core, past_ink.glow2, 0);
        fillPoly(gfx, bar.x, bar.y, 6, past_ink.core);
      }
      else
      {
        calNumber(gfx, day, x, y, lit_ink.core, lit_ink.glow2, 0);
        fillPoly(gfx, bar.x, bar.y, 6, lit_ink.ghost_text);
      }
    }
}
