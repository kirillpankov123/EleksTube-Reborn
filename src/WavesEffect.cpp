#include "WavesEffect.h"

int16_t WavesEffect::sin_lut[WavesEffect::SIN_SIZE];
bool WavesEffect::sin_lut_ready = false;

// Background grid (full brightness, scaled by dim())
static const int16_t GRID_FAINT_Y1 = 60;
static const int16_t GRID_FAINT_Y2 = 180;
static const uint8_t GRID_DOT_STEP = 4; // dotted lines: one pixel every 4

void WavesEffect::initSinLut()
{
  if (sin_lut_ready)
    return;
  for (uint16_t i = 0; i < SIN_SIZE; i++)
    sin_lut[i] = (int16_t)lroundf(32767.0f * sinf(2.0f * PI * i / SIN_SIZE));
  sin_lut_ready = true;
}

// Phase increment per pixel for a given wavelength in canvas pixels (2^32 = one period)
static uint32_t phasePerPixel(float wavelength_px)
{
  return (uint32_t)(4294967296.0f / wavelength_px);
}

// Phase increment per step for a period given in steps
static uint32_t phasePerSteps(float steps)
{
  return (uint32_t)(4294967296.0f / steps);
}

void WavesEffect::initWaves()
{
  // wavelength (px), speed (px/step, + = to the right), harmonic wavelength/speed,
  // amplitude base/var, harmonic amplitude, breathing periods (steps at 50 ms)
  struct Params
  {
    uint16_t color;
    float lambda, speed, lambda2, speed2;
    int16_t amp_base, amp_var, amp2;
    float breath_steps, breath2_steps;
  };
  static const Params params[NUM_WAVES] = {
      {rgb(0, 255, 255), 520.0f, 3.0f, 260.0f, -1.5f, 55, 25, 18, 180.0f, 260.0f},  // cyan
      {rgb(255, 0, 200), 380.0f, -2.0f, 190.0f, 2.5f, 40, 20, 14, 220.0f, 140.0f},  // magenta
      {rgb(255, 170, 0), 700.0f, 4.5f, 350.0f, -1.0f, 70, 18, 22, 300.0f, 200.0f}}; // orange

  for (uint8_t i = 0; i < NUM_WAVES; i++)
  {
    const Params &p = params[i];
    Wave &w = waves[i];
    w.color = p.color;
    w.k = phasePerPixel(p.lambda);
    // y = sin(phase + x * k): the wave moves right when the phase decreases
    w.speed = -(int32_t)(p.speed * (float)w.k);
    w.phase = (uint32_t)random(0, 0x7FFFFFFF) << 1;
    w.k2 = phasePerPixel(p.lambda2);
    w.speed2 = -(int32_t)(p.speed2 * (float)w.k2);
    w.phase2 = (uint32_t)random(0, 0x7FFFFFFF) << 1;
    w.amp_base = p.amp_base;
    w.amp_var = p.amp_var;
    w.amp2_max = p.amp2;
    w.breath_inc = phasePerSteps(p.breath_steps);
    w.breath2_inc = phasePerSteps(p.breath2_steps);
    w.breath = (uint32_t)random(0, 0x7FFFFFFF) << 1;
    w.breath2 = (uint32_t)random(0, 0x7FFFFFFF) << 1;
  }
}

void WavesEffect::updateColors()
{
  for (uint8_t i = 0; i < NUM_WAVES; i++)
    wave_color[i] = dim(waves[i].color);
  grid_color = dim(rgb(0, 24, 72));
  grid_color_faint = dim(rgb(0, 12, 40));
}

void WavesEffect::resetSegments()
{
  memset(old_lo, EMPTY_LO, sizeof(old_lo));
  memset(old_hi, 0, sizeof(old_hi));
}

uint16_t WavesEffect::backgroundColor(int16_t lx, int16_t y) const
{
  if (y == CENTER_Y)
    return grid_color;
  if ((y == GRID_FAINT_Y1 || y == GRID_FAINT_Y2) && (lx % GRID_DOT_STEP) == 0)
    return grid_color_faint;
  return TFT_BLACK;
}

void WavesEffect::drawGrid()
{
  tfts->drawFastHLine(0, CENTER_Y, SCREEN_W, grid_color);
  for (int16_t x = 0; x < SCREEN_W; x += GRID_DOT_STEP)
  {
    tfts->drawPixel(x, GRID_FAINT_Y1, grid_color_faint);
    tfts->drawPixel(x, GRID_FAINT_Y2, grid_color_faint);
  }
}

void WavesEffect::clearAllScreens()
{
  // Clear screen by screen through selectScreen() so its chip select cache stays valid.
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    selectScreen(s);
    tfts->fillScreen(TFT_BLACK);
    drawGrid();
  }
}

void WavesEffect::onStart()
{
  initSinLut();
  initWaves();
  updateColors();
  resetSegments();
  // Screens are already black: only the grid is needed.
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    selectScreen(s);
    drawGrid();
  }
  Serial.printf("Waves: %d waves over %d columns\n", NUM_WAVES, NUM_COLS);
}

void WavesEffect::onBrightnessChanged()
{
  updateColors();
  clearAllScreens();
  resetSegments(); // next step draws all waves from scratch
}

int16_t WavesEffect::waveY(const Wave &w, int32_t a1, int32_t a2, int16_t cx) const
{
  uint32_t ucx = (uint32_t)(int32_t)cx; // modular arithmetic also works for cx = -1
  int32_t v = (a1 * isin(w.phase + ucx * w.k) + a2 * isin(w.phase2 + ucx * w.k2)) >> 15;
  int16_t y = CENTER_Y - v;
  if (y < 0)
    y = 0;
  if (y > SCREEN_H - 2)
    y = SCREEN_H - 2;
  return y;
}

void WavesEffect::step()
{
  // Current (breathing) amplitudes
  int32_t a1[NUM_WAVES], a2[NUM_WAVES];
  for (uint8_t i = 0; i < NUM_WAVES; i++)
  {
    const Wave &w = waves[i];
    a1[i] = w.amp_base + ((w.amp_var * (int32_t)isin(w.breath)) >> 15);
    a2[i] = (w.amp2_max * (int32_t)isin(w.breath2)) >> 15;
  }

  { // backlight: weight of a wave = how close it is to the bottom edge at the tube's centre column (smooth), colour mix
    static const float COL[NUM_WAVES][3] = {{0.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.78f}, {1.0f, 0.67f, 0.0f}};
    for (uint8_t s = 0; s < NUM_DIGITS; s++)
    {
      float r = 0, g = 0, b = 0, wsum = 0;
      for (uint8_t i = 0; i < NUM_WAVES; i++)
      {
        int16_t y = waveY(waves[i], a1[i], a2[i], s * PITCH + SCREEN_W / 2);
        float near = (float)y / SCREEN_H; // 0 top .. 1 bottom
        float wgt = near * near * near * near; // sharp: the lowest wave wins, no rainbow
        r += COL[i][0] * wgt; g += COL[i][1] * wgt; b += COL[i][2] * wgt; wsum += wgt;
      }
      float I = 0.10f + 0.30f * (wsum > 0.5f ? 1.0f : wsum / 0.5f);
      float k = wsum > 0.001f ? I / wsum : 0.0f;
      setLed(s, r * k, g * k, b * k);
    }
  }
  for (uint8_t s = 0; s < NUM_DIGITS; s++)
  {
    const int16_t cx0 = s * PITCH; // canvas x of local column 0
    int16_t yprev[NUM_WAVES];
    for (uint8_t i = 0; i < NUM_WAVES; i++)
      yprev[i] = waveY(waves[i], a1[i], a2[i], cx0 - 1);

    selectScreen(s);
    tfts->startWrite();

    for (int16_t lx = 0; lx < SCREEN_W; lx++)
    {
      const int16_t col = s * SCREEN_W + lx;
      uint8_t nlo[NUM_WAVES], nhi[NUM_WAVES];
      int16_t span_lo[NUM_WAVES], span_hi[NUM_WAVES];
      uint8_t spans = 0;

      for (uint8_t i = 0; i < NUM_WAVES; i++)
      {
        // New segment: vertical connection from the previous column's y to this y, 2 px thick
        int16_t y = waveY(waves[i], a1[i], a2[i], cx0 + lx);
        int16_t lo = min(yprev[i], y);
        int16_t hi = max(yprev[i], y) + 1;
        yprev[i] = y;
        nlo[i] = (uint8_t)lo;
        nhi[i] = (uint8_t)hi;

        uint8_t olo = old_lo[i][col];
        uint8_t ohi = old_hi[i][col];
        if (olo == nlo[i] && ohi == nhi[i])
          continue; // unchanged
        if (olo <= ohi) // something was drawn: rewrite the union of old and new
        {
          lo = min<int16_t>(lo, olo);
          hi = max<int16_t>(hi, ohi);
        }
        // insert sorted by lo
        uint8_t j = spans++;
        while (j > 0 && span_lo[j - 1] > lo)
        {
          span_lo[j] = span_lo[j - 1];
          span_hi[j] = span_hi[j - 1];
          j--;
        }
        span_lo[j] = lo;
        span_hi[j] = hi;
      }

      // Merge overlapping / adjacent spans and push each one as a 1 px wide window.
      // Pixels are composited from all new segments (wave 0 on top) and the grid, so
      // whatever the old segments covered is restored correctly.
      uint8_t k = 0;
      while (k < spans)
      {
        int16_t lo = span_lo[k];
        int16_t hi = span_hi[k];
        k++;
        while (k < spans && span_lo[k] <= hi + 1)
        {
          if (span_hi[k] > hi)
            hi = span_hi[k];
          k++;
        }
        int16_t len = hi - lo + 1;
        for (int16_t y = lo; y <= hi; y++)
        {
          uint16_t c;
          if (y >= nlo[0] && y <= nhi[0])
            c = wave_color[0];
          else if (y >= nlo[1] && y <= nhi[1])
            c = wave_color[1];
          else if (y >= nlo[2] && y <= nhi[2])
            c = wave_color[2];
          else
            c = backgroundColor(lx, y);
          col_buf[y - lo] = c;
        }
        tfts->setAddrWindow(lx, lo, 1, len);
        tfts->pushColors(col_buf, len, true);
      }

      for (uint8_t i = 0; i < NUM_WAVES; i++)
      {
        old_lo[i][col] = nlo[i];
        old_hi[i][col] = nhi[i];
      }
    }

    tfts->endWrite();
  }

  // Advance the animation
  for (uint8_t i = 0; i < NUM_WAVES; i++)
  {
    Wave &w = waves[i];
    const int64_t sp = speedPct(); // effect speed scales travel and breathing alike
    w.phase += (uint32_t)((int64_t)w.speed * sp / 100);
    w.phase2 += (uint32_t)((int64_t)w.speed2 * sp / 100);
    w.breath += (uint32_t)((int64_t)w.breath_inc * sp / 100);
    w.breath2 += (uint32_t)((int64_t)w.breath2_inc * sp / 100);
  }
}
