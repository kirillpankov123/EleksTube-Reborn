#ifndef CLOCK_FACE_BASE_H
#define CLOCK_FACE_BASE_H

/*
 * Base class for code-drawn clock faces.
 *
 * Six logical slots, always drawn the same way (no seconds digits):
 *   slot:   0        1          2              3          4          5
 *         [info L] [H tens]  [H ones   :]   [M tens]   [M ones]   [info R]
 * - big digits live in a DIGIT_W x DIGIT_H box; in slots 1 and 3 the box is pushed to the RIGHT edge
 *   (x = X_RIGHT), in slots 2 and 4 to the LEFT edge (x = X_LEFT), so HH and MM read as pairs
 * - the colon is drawn at the right edge of slot 2 (center x = COLON_X, dots at COLON_Y1 / COLON_Y2)
 * - slots 0 and 5 show an info panel (date / weekday / seconds / off - chosen in the menu, see UiState)
 * The base maps the slots to the physical tubes (UiState::layout, FaceLayout): SIDES = slot n on tube n,
 * LEFT = [L][R][H][H][M][M], RIGHT = [H][H][M][M][L][R].
 * A face draws in slot terms only; drawBackground() gets the slot too. Anything a face pushes itself goes
 * through selectSlot().
 *
 * The base class owns the off-screen sprite (135 x 240), decides which tube must be redrawn (only when
 * its content changes, digits switch instantly) and pushes it. A face only implements the drawing:
 *   onPalette()      - (re)compute colors with dim()/dimLevel() (called on start, brightness or night change)
 *   drawBackground() - optional per-tube background (grid, scanlines, ...), drawn first
 *   drawDigit()      - one big digit (0..9, BLANK = blanked leading zero: draw "off" state only)
 *   drawColon()      - the two colon dots
 *   drawInfo()       - a side tube, in the face's own style
 * All drawing goes to `gfx` (the sprite, or the display itself as a fallback) in local tube coordinates.
 */

#include "DisplayEffect.h"
#include "UiState.h"

class ClockFaceBase : public DisplayEffect
{
public:
  static const uint8_t BLANK = 10;

  // Big digit box
  static const int16_t DIGIT_W = 96;
  static const int16_t DIGIT_H = 196;
  static const int16_t DIGIT_Y = 22;
  static const int16_t X_RIGHT = SCREEN_W - DIGIT_W - 6; // 33
  static const int16_t X_LEFT = 6;
  // Colon on tube 2
  static const int16_t COLON_X = (X_LEFT + DIGIT_W + SCREEN_W) / 2 + 1; // ~119
  static const int16_t COLON_Y1 = DIGIT_Y + DIGIT_H * 32 / 100;
  static const int16_t COLON_Y2 = DIGIT_Y + DIGIT_H * 68 / 100;

  // Logical slots
  static const uint8_t SLOT_INFO_L = 0;
  static const uint8_t SLOT_INFO_R = NUM_DIGITS - 1;
  // Physical tube of `slot` in `layout` (FaceLayout).
  static uint8_t slotTube(uint8_t layout, uint8_t slot);

  struct InfoData
  {
    uint8_t kind;    // InfoKind from UiState.h
    bool left;       // true = slot 0 (left panel), false = slot 5 (right panel)
    uint8_t day;     // 1..31
    uint8_t month;   // 1..12
    uint8_t weekday; // 1 = Sunday .. 7 = Saturday
    uint8_t second;  // 0..59
    uint8_t hour24;  // 0..23
    uint8_t minute;  // 0..59
    uint16_t year;   // e.g. 2026
    uint8_t days_in_month;  // 28..31
    uint8_t first_col;      // column (0 = Monday .. 6 = Sunday) of the 1st of the month, for INFO_CALENDAR
  };

  static const char *monthName(uint8_t month);     // "JAN".."DEC"
  static const char *weekdayName(uint8_t weekday); // "SUN".."SAT"
  // Week list helpers (Monday first): label "MO".."SU" for list index 0..6, and the list index of today.
  static const char *weekListLabel(uint8_t idx);
  static uint8_t weekListIndex(uint8_t weekday) { return (weekday + 5) % 7; } // 2 = Monday -> 0, 1 = Sunday -> 6
  static bool isWeekendIndex(uint8_t idx) { return idx >= 5; }                  // list index 5 = SA, 6 = SU
  static uint8_t daysInMonth(uint16_t year, uint8_t month);
  // INFO_CALENDAR grid: 7 columns (Monday first) x calendarRows() rows; cell (row, col) -> day 1..31 or 0 = empty
  static uint8_t calendarRows(const InfoData &d) { return (d.first_col + d.days_in_month + 6) / 7; }
  static uint8_t calendarDay(const InfoData &d, uint8_t row, uint8_t col)
  {
    int16_t day = row * 7 + col - d.first_col + 1;
    return (day >= 1 && day <= d.days_in_month) ? day : 0;
  }
  // INFO_CALENDAR layout shared by the faces (from the owner-approved Flip calendar): the grid fills the whole tube.
  // 7 number boxes CAL_NUM_W wide (two 7 px digits + 1 px) on a CAL_PITCH grid (>= 4 px between numbers), CAL_WKD_EXTRA
  // more before Saturday so the weekend is set apart by space too (night red makes every colour the same).
  static const int16_t CAL_PITCH = 19, CAL_NUM_W = 15, CAL_WKD_EXTRA = 2;
  static const int16_t CAL_X0 = (SCREEN_W - (6 * CAL_PITCH + CAL_NUM_W + CAL_WKD_EXTRA)) / 2; // 2
  // Left x of the number box of column c (0 = Monday)
  static int16_t calendarColX(uint8_t c) { return CAL_X0 + c * CAL_PITCH + (c >= 5 ? CAL_WKD_EXTRA : 0); }
  // x of the divider in the middle of the gap between Friday and Saturday
  static int16_t calendarDividerX() { return (calendarColX(4) + CAL_NUM_W + calendarColX(5)) / 2; }
  // Top y of week row r: `rows` rows of height cell_h spread over y0..y1 (the last row ends at y1), at most
  // max_pitch apart (4-row months stay centered instead of drifting apart)
  static int16_t calendarRowY(uint8_t rows, uint8_t r, int16_t y0, int16_t y1, int16_t cell_h, int16_t max_pitch = 44)
  {
    int16_t pitch = rows > 1 ? (y1 - y0 - cell_h) / (rows - 1) : 0;
    if (pitch > max_pitch)
      pitch = max_pitch;
    const int16_t used = (rows - 1) * pitch + cell_h;
    return y0 + (y1 - y0 - used) / 2 + r * pitch;
  }

  // Menu preview: draw a side panel of `kind` in this face's style into gfx (135 x 240, local coordinates).
  // Works without start(); begin() must have been called (the palette uses the screen brightness).
  void drawInfoPreview(TFT_eSPI &gfx, uint8_t kind, bool left);
  // One big-digit tube (screen 1..4) showing `digit`, for menu previews (no sprite of its own needed).
  void drawDigitPreview(TFT_eSPI &gfx, uint8_t screen, uint8_t digit);

protected:
  uint16_t stepMs() const override { return 200; }
  void onStart() override;
  void onStop() override;
  void onBrightnessChanged() override;
  void step() override;

  virtual void onPalette() = 0;
  virtual void drawBackground(TFT_eSPI &gfx, uint8_t screen) {}
  virtual void drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y) = 0; // box DIGIT_W x DIGIT_H at x,y
  virtual void drawColon(TFT_eSPI &gfx) = 0;
  virtual void drawInfo(TFT_eSPI &gfx, const InfoData &info) = 0;

  static uint8_t wantedLayout();
  // Apply a changed layout: every tube is redrawn in its new place. Returns true if it changed.
  bool syncLayout();
  // Called by syncLayout() before the full redraw, for faces that keep per-slot animation state.
  virtual void onRelayout() {}
  uint8_t layout() const { return layout_; }
  uint8_t tubeOf(uint8_t slot) const { return slotTube(layout_, slot); }
  void selectSlot(uint8_t slot) { selectScreen(tubeOf(slot)); }

  // Force a redraw of all tubes (e.g. after a palette change).
  void redrawAll();

  // The shared frame, what each slot currently shows, the
  // value it should show, and a full redraw of one slot (on its physical tube). A face that animates overrides step() and stepMs().
  TFT_eSprite *sprite = nullptr;
  uint16_t shown_key[NUM_DIGITS];
  uint16_t keyFor(uint8_t slot);
  void renderTube(uint8_t slot);

private:
  InfoData infoFor(uint8_t slot);
  uint8_t layout_ = LAYOUT_SIDES;
};

#endif // CLOCK_FACE_BASE_H
