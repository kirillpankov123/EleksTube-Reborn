#include "ClockFaceBase.h"
#include "FrameSprite.h"
#include "Clock.h"

extern Clock uclock;

static const char *const MONTHS[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                       "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
static const char *const WEEKDAYS[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

const char *ClockFaceBase::monthName(uint8_t m) { return MONTHS[(m >= 1 && m <= 12) ? m - 1 : 0]; }
static const char *const WEEK_LABELS[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
const char *ClockFaceBase::weekListLabel(uint8_t i) { return WEEK_LABELS[i < 7 ? i : 0]; }
const char *ClockFaceBase::weekdayName(uint8_t wd) { return WEEKDAYS[(wd >= 1 && wd <= 7) ? wd - 1 : 0]; }

uint8_t ClockFaceBase::daysInMonth(uint16_t y, uint8_t m)
{
  static const uint8_t D[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
    return 29;
  return D[(m >= 1 && m <= 12) ? m - 1 : 0];
}


uint8_t ClockFaceBase::slotTube(uint8_t layout, uint8_t slot)
{
  // [layout][slot] -> tube; slots: info L, H tens, H ones, M tens, M ones, info R
  static const uint8_t MAP[LAYOUT_NUM][NUM_DIGITS] = {
      {0, 1, 2, 3, 4, 5}, // SIDES [L][H][H][M][M][R]
      {0, 2, 3, 4, 5, 1}, // LEFT  [L][R][H][H][M][M]
      {4, 0, 1, 2, 3, 5}, // RIGHT [H][H][M][M][L][R]
  };
  return MAP[layout < LAYOUT_NUM ? layout : LAYOUT_SIDES][slot < NUM_DIGITS ? slot : 0];
}

uint8_t ClockFaceBase::wantedLayout()
{
  return ui.layout < LAYOUT_NUM ? ui.layout : LAYOUT_SIDES;
}

bool ClockFaceBase::syncLayout()
{
  const uint8_t l = wantedLayout();
  if (l == layout_)
    return false;
  layout_ = l;
  onRelayout();
  redrawAll(); // a permutation: every tube gets new content
  return true;
}

void ClockFaceBase::onStart()
{
  onPalette();
  layout_ = wantedLayout();
  sprite = frameSprite(tfts); // the shared frame, allocated once (FrameSprite.h)
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    shown_key[s] = keyFor(s);
    renderTube(s);
  }
}

void ClockFaceBase::onStop()
{
  sprite = nullptr; // the frame stays allocated for the next face or the menu
}

void ClockFaceBase::onBrightnessChanged()
{
  onPalette();
  redrawAll();
}

void ClockFaceBase::redrawAll()
{
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    shown_key[s] = keyFor(s);
    renderTube(s);
  }
}

void ClockFaceBase::step()
{
  if (syncLayout())
  {
    return;
  }
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    uint16_t k = keyFor(s);
    if (k == shown_key[s])
      continue;
    shown_key[s] = k;
    renderTube(s);
  }
}

// A value that changes exactly when the slot needs a redraw.
uint16_t ClockFaceBase::keyFor(uint8_t slot)
{
  uint8_t v;
  switch (slot)
  {
  case 1:
    v = uclock.getHoursTens();
    return v > 9 ? BLANK : v;
  case 2:
    return uclock.getHoursOnes();
  case 3:
    return uclock.getMinutesTens();
  case 4:
    return uclock.getMinutesOnes();
  default:
  {
    uint8_t kind = (slot == SLOT_INFO_L) ? ui.info_left : ui.info_right;
    switch (kind)
    {
    case INFO_DATE:
      return (kind << 12) | (uclock.getMonth() << 5) | uclock.getDay();
    case INFO_CALENDAR:
      return (kind << 12) | (uclock.getMonth() << 5) | uclock.getDay();
    case INFO_WEEKDAY:
    case INFO_WEEKLIST:
      return (kind << 12) | uclock.getWeekday();
    case INFO_SECONDS:
      return (kind << 12) | uclock.getSecond();
    default:
      return kind << 12;
    }
  }
  }
}

ClockFaceBase::InfoData ClockFaceBase::infoFor(uint8_t slot)
{
  InfoData d;
  d.kind = (slot == SLOT_INFO_L) ? ui.info_left : ui.info_right;
  d.left = (slot == SLOT_INFO_L);
  d.day = uclock.getDay();
  d.month = uclock.getMonth();
  d.weekday = uclock.getWeekday();
  d.second = uclock.getSecond();
  d.hour24 = uclock.getHour24();
  d.minute = uclock.getMinute();
  d.year = uclock.getYear();
  d.days_in_month = daysInMonth(d.year, d.month);
  // weekday of the 1st: go back (day - 1) days from today
  uint8_t today_col = weekListIndex(d.weekday);
  d.first_col = (uint8_t)((today_col + 35 - (d.day - 1) % 7) % 7);
  return d;
}

void ClockFaceBase::drawInfoPreview(TFT_eSPI &gfx, uint8_t kind, bool left)
{
  onPalette();
  uint8_t screen = left ? 0 : NUM_DIGITS - 1;
  InfoData d = infoFor(screen);
  d.kind = kind;
  drawBackground(gfx, screen);
  drawInfo(gfx, d);
  gfx.setTextSize(1);
  gfx.setTextDatum(TL_DATUM);
}

void ClockFaceBase::drawDigitPreview(TFT_eSPI &gfx, uint8_t screen, uint8_t digit)
{
  onPalette();
  drawBackground(gfx, screen);
  bool right = (screen == 1 || screen == 3);
  drawDigit(gfx, digit, right ? X_RIGHT : X_LEFT, DIGIT_Y);
  if (screen == 2)
    drawColon(gfx);
  gfx.setTextSize(1);
  gfx.setTextDatum(TL_DATUM);
}

void ClockFaceBase::renderTube(uint8_t slot)
{
  const uint8_t tube = tubeOf(slot);
  selectScreen(tube);
  bool use_sprite = (sprite != nullptr && sprite->created());
  TFT_eSPI &gfx = use_sprite ? (TFT_eSPI &)*sprite : (TFT_eSPI &)*tfts;
  if (use_sprite)
    sprite->fillSprite(TFT_BLACK);
  else
    tfts->fillScreen(TFT_BLACK);

  drawBackground(gfx, slot);
  switch (slot)
  {
  case 1:
    drawDigit(gfx, (uint8_t)shown_key[1], X_RIGHT, DIGIT_Y);
    break;
  case 2:
    drawDigit(gfx, (uint8_t)shown_key[2], X_LEFT, DIGIT_Y);
    drawColon(gfx);
    break;
  case 3:
    drawDigit(gfx, (uint8_t)shown_key[3], X_RIGHT, DIGIT_Y);
    break;
  case 4:
    drawDigit(gfx, (uint8_t)shown_key[4], X_LEFT, DIGIT_Y);
    break;
  default:
    drawInfo(gfx, infoFor(slot));
    break;
  }
  // restore text state that faces may have changed
  gfx.setTextSize(1);
  gfx.setTextDatum(TL_DATUM);

  if (use_sprite)
    sprite->pushSprite(0, 0);
}
