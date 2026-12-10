#include "MatrixRain.h"

// Full brightness colors (RGB565)
static const uint16_t COLOR_HEAD = 0xEFFD;   // almost white with a green tint
static const uint16_t COLOR_BRIGHT = 0x07E0; // pure green
static const uint16_t COLOR_MID = 0x0540;    // medium green
static const uint16_t COLOR_DIM = 0x0280;    // dark green

void MatrixRain::updatePalette()
{
  // Rain base level (60 %) combined with the current screen brightness.
  uint8_t level = (uint16_t)BASE_LEVEL * brightness() / 255;
  if (level == 0)
    level = 1;
  color_head = scaleColor(COLOR_HEAD, level);
  color_bright = scaleColor(COLOR_BRIGHT, level);
  color_mid = scaleColor(COLOR_MID, level);
  color_dim = scaleColor(COLOR_DIM, level);
}

void MatrixRain::onStart()
{
  updatePalette();
  cols_per_screen = min<uint8_t>(MAX_COLS_PER_SCREEN, SCREEN_W / CHAR_W);
  rows = min<uint8_t>(MAX_ROWS, SCREEN_H / CHAR_H);
  num_cols = cols_per_screen * NUM_DIGITS;

  memset(cells, 0, sizeof(cells));
  for (uint8_t c = 0; c < num_cols; c++)
    resetColumn(c, true);
}

void MatrixRain::resetColumn(uint8_t c, bool initial)
{
  Column &col = cols[c];
  col.length = random(4, rows + 4);
  col.period = random(2, 6); // move every 2..5 ticks
  col.tick = 0;
  // Start above the screen; on the first start spread columns out so the screen fills gradually.
  col.head = initial ? -(int16_t)random(0, rows * 2) : -(int16_t)random(0, rows);
}

char MatrixRain::randomChar()
{
  // Font 2 has ASCII only. Digits plus a few symbols and letters give a good "code" look.
  static const char charset[] = "0123456789ABCDEFZ$+-*/=<>:;!?#%&@";
  return charset[random(0, sizeof(charset) - 1)];
}

void MatrixRain::drawCell(uint8_t c, int16_t row, char ch, uint16_t color)
{
  if (row < 0 || row >= rows)
    return;
  int16_t x = (c % cols_per_screen) * CHAR_W;
  int16_t y = row * CHAR_H;
  // Glyphs of font 2 have different widths, so clear the whole cell first.
  tfts->fillRect(x, y, CHAR_W, CHAR_H, TFT_BLACK);
  tfts->setTextColor(color);
  tfts->drawChar(ch, x + 1, y, FONT);
  cells[c][row] = ch;
}

void MatrixRain::eraseCell(uint8_t c, int16_t row)
{
  if (row < 0 || row >= rows)
    return;
  if (cells[c][row] == 0)
    return;
  int16_t x = (c % cols_per_screen) * CHAR_W;
  tfts->fillRect(x, row * CHAR_H, CHAR_W, CHAR_H, TFT_BLACK);
  cells[c][row] = 0;
}

// Backlight: share of the cells of a tube that show a character (the rain's density), 0.04 + 0.5 * min(1, 2.5 * share).
void MatrixRain::updateLeds()
{
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    uint16_t n = 0;
    for (uint8_t c = s * cols_per_screen; c < (s + 1) * cols_per_screen; c++)
      for (uint8_t r = 0; r < rows; r++)
        n += cells[c][r] != 0;
    float share = (float)n / (cols_per_screen * rows);
    float target = 0.04f + 0.5f * (share * 2.5f > 1 ? 1.0f : share * 2.5f);
    led_i[s] += (target - led_i[s]) * 0.2f;
    setLed(s, 0.12f * led_i[s], 1.0f * led_i[s], 0.30f * led_i[s]);
  }
}

void MatrixRain::step()
{
  // Process screen by screen so the chip select is switched only six times per step.
  for (uint8_t screen = 0; screen < NUM_DIGITS; screen++)
  {
    selectScreen(screen);
    uint8_t first = screen * cols_per_screen;
    uint8_t last = first + cols_per_screen;

    for (uint8_t c = first; c < last; c++)
    {
      Column &col = cols[c];
      if (++col.tick < col.period)
        continue;
      col.tick = 0;

      // Recolor the trail behind the head, then draw the new head and erase the tail end.
      int16_t h = col.head;
      if (h >= 0 && h < rows && cells[c][h])
        drawCell(c, h, cells[c][h], color_bright);
      int16_t mid = h - col.length / 2;
      if (mid >= 0 && mid < rows && cells[c][mid])
        drawCell(c, mid, cells[c][mid], color_mid);
      int16_t dim_row = h - (col.length * 3) / 4;
      if (dim_row >= 0 && dim_row < rows && cells[c][dim_row])
        drawCell(c, dim_row, cells[c][dim_row], color_dim);

      col.head++;
      drawCell(c, col.head, randomChar(), color_head);
      eraseCell(c, col.head - col.length);

      if (col.head - col.length >= rows)
        resetColumn(c, false);
    }

    // A few random characters inside the visible trails change ("glitch") for a livelier look.
    for (uint8_t g = 0; g < GLITCHES_PER_SCREEN; g++)
    {
      uint8_t c = first + random(0, cols_per_screen);
      int16_t row = random(0, rows);
      if (cells[c][row] && row != cols[c].head)
        drawCell(c, row, randomChar(), color_mid);
    }
  }
  updateLeds();
}
