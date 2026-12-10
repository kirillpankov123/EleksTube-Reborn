#ifndef PIXEL_FACE_H
#define PIXEL_FACE_H

/*
 * "Pixel": chunky 8-bit game style. Every tube is ONE pixel panel of 12 px tiles from edge to edge:
 * unlit tiles are a barely visible navy, lit tiles are cyan with a small glint and a darker bevel and cast
 * a magenta drop shadow. Big digits are 8x16 tile glyphs aligned to the panel grid.
 * Side tubes use the same 12 px tiles (11 x 20 panel): date (3x5 digits + month + a month progress row),
 * stacked weekday letters with a week marker column, a game style XP bar that fills during the minute,
 * a week "level map" and a month grid of tall day tiles. The weekend is pink and set apart by a gap
 * (or by outline/fill shapes) so it stays readable in night red too.
 * Layout and redraw logic live in ClockFaceBase.
 */

#include "ClockFaceBase.h"

// (variants: Classic, Red, Green, Custom; see Items.h)
class PixelFace : public ClockFaceBase
{
public:
  static const char *const VARIANTS[]; // colour themes, see Items.h
  static const uint8_t NUM_VARIANTS;
  // 2-3 characteristic colours of variant v (0xRRGGBB, full brightness), for menus / the remote. Returns the count.
  static uint8_t variantSwatches(uint8_t v, uint32_t out[3]);
  // Backlight colour of variant v (0xRRGGBB, full strength): the saturated main tile colour; see itemBacklight (Items.cpp).
  static uint32_t backlightColor(uint8_t v);
  // Colour c (RGB565) as variant v shows it by day (Red: its luma in red; the others: as is, from their palette).
  static uint16_t hueTint(uint8_t v, uint16_t c);
  static const uint8_t CUSTOM_VARIANT = 3; // "Custom": the hue family at UiState::pixel_hue
  static uint16_t customHue();             // Custom hue on the colour wheel, 0..359 (HSV degrees)
  // Main tile colour (0xRRGGBB) of Custom at wheel hue i * 15 (i = 0..23), cached: the strip of the menu "Hue" page.
  static uint32_t hueStrip(uint8_t i);
  // Hue family model (PixelFace.cpp): colour of `role` (0 main, 1 glint, 2 bevel, 3 shadow, 4 grid, 5 frame, 6 weekend,
  // 7 weekend bevel) for main hue `hue` (OKLCH degrees), tile lightness capped at lcap (<= 0: the Custom cap), as
  // 0xRRGGBB. For tests.
  static uint32_t modelColor(float hue, float lcap, uint8_t role);
  const char *name() const override { return "Pixel"; }

protected:
  void onPalette() override;
  void drawBackground(TFT_eSPI &gfx, uint8_t screen) override;
  void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) override;
  void drawColon(TFT_eSPI &gfx) override;
  void drawInfo(TFT_eSPI &gfx, const InfoData &info) override;

private:
  uint16_t col_main = 0, col_bevel = 0, col_half = 0, col_hi = 0, col_shadow = 0, col_off = 0, col_frame = 0;
  // Drop shadow of a tile (TILE wide, h tall) at x,y.
  void shadowTile(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t h);
  // weekend accent (pink): lit tile, bevel, half lit, frame
  uint16_t col_wmain = 0, col_wbevel = 0, col_whalf = 0, col_wframe = 0;

  // One lit tile, top left at x,y (pink weekend variant if `weekend`).
  void drawTile(TFT_eSPI &gfx, int16_t x, int16_t y, bool weekend = false);
  // A small lit tile (t x t px at x,y) with the big tile's bevel, glint and drop shadow scaled down
  // A bitmap glyph (rows, bit (w-1) = left column) placed on the grid: drop shadow, then lit tiles.
  void drawGlyph(TFT_eSPI &gfx, const uint8_t *rows, uint8_t w, uint8_t h, int16_t x, int16_t y);
  // Glyph on the side tube panel, position in tile columns/rows.
  void drawInfoGlyph(TFT_eSPI &gfx, const uint8_t *rows, uint8_t w, uint8_t h, int16_t col, int16_t row);
  // Side panel tile at (col, row), `rows` grid rows tall: 0 = coming (outline), 1 = passed (half lit), 2 = today (lit, with shadow).
  void drawStateTile(TFT_eSPI &gfx, int16_t col, int16_t row, uint8_t state, bool weekend, uint8_t rows = 1);
  // Day number 1..31 as 3x5 digits (two digits in columns 2-4 / 6-8, one digit centered) starting at `row`.
  void drawInfoNumber(TFT_eSPI &gfx, uint8_t n, int16_t row);
  // Three 3x5 letters across the panel (columns 0-2, 4-6, 8-10) starting at `row`.
  void drawInfoWord(TFT_eSPI &gfx, const char *w, int16_t row);
};

#endif // PIXEL_FACE_H
