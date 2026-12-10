#include "WarpEffect.h"

void WarpEffect::onStart()
{
  cur = 0;
  for (uint8_t b = 0; b < 2; b++)
    for (uint8_t i = 0; i < NUM_STARS; i++)
    {
      recs[b][i].screen = -1;
      recs[b][i].line = false;
    }
  buildColors();
  for (uint8_t i = 0; i < NUM_STARS; i++)
    spawnStar(stars[i], true);
}

void WarpEffect::onBrightnessChanged()
{
  // Every star is redrawn each step, so new colors take effect on the next step.
  buildColors();
}

void WarpEffect::buildColors()
{
  // White with a slight blue tint, from faint (far) to full (close)
  for (uint8_t k = 0; k < COLOR_LEVELS; k++)
  {
    uint16_t level = k * (256 / COLOR_LEVELS) + (256 / COLOR_LEVELS - 1);
    uint8_t r = (190 * level) / 255;
    uint8_t g = (215 * level) / 255;
    uint8_t b = (255 * level) / 255;
    colors[k] = dim(rgb(r, g, b));
  }
}

void WarpEffect::spawnStar(Star &s, bool initial)
{
  // Avoid stars right on the axis: they would hang in the center (a gap) for a long time.
  do
  {
    s.x = random(-X_RANGE, X_RANGE + 1);
    s.y = random(-Y_RANGE, Y_RANGE + 1);
  } while (abs(s.x) < X_RANGE / 12 && abs(s.y) < Y_RANGE / 12);
  // On start spread the depth so the field is full at once; later spawn far away.
  s.z = initial ? random(Z_MIN * 4, Z_MAX + 1) : Z_MAX - random(0, 64);
  s.speed = random(SPEED_MIN, SPEED_MAX + 1);
  s.has_prev = false;
  s.psx = 0;
  s.psy = 0;
}

bool WarpEffect::project(const Star &s, int16_t &sx, int16_t &sy)
{
  if (s.z <= Z_MIN)
    return false;
  int32_t px = CENTER_X + ((int32_t)s.x * FOCAL) / (int32_t)s.z;
  int32_t py = CENTER_Y + ((int32_t)s.y * FOCAL) / (int32_t)s.z;
  if (px < 0 || px >= CANVAS_W || py < 0 || py >= CANVAS_H)
    return false;
  sx = px;
  sy = py;
  return true;
}

void WarpEffect::buildRecord(const Star &s, int16_t sx, int16_t sy, DrawRec &r) const
{
  r.screen = -1;
  r.line = false;

  uint8_t scr;
  int16_t lx;
  if (!canvasToScreen(sx, scr, lx))
    return; // in a gap between two tubes

  // Brightness by depth (quadratic: stars brighten quickly once they come closer)
  int32_t z = s.z;
  int32_t level = 255 - (215 * z * z) / ((int32_t)Z_MAX * Z_MAX);
  if (level < 0)
    level = 0;
  if (level > 255)
    level = 255;
  r.color = colors[level * COLOR_LEVELS / 256];

  // Head size by depth: 1x1, 2x2, 3x3
  int16_t size = (z < 110) ? 3 : (z < 300) ? 2 : 1;
  int16_t half = (size - 1) / 2;
  int16_t x0 = lx - half;
  int16_t y0 = sy - half;
  int16_t x1 = x0 + size - 1;
  int16_t y1 = y0 + size - 1;
  if (x0 < 0)
    x0 = 0;
  if (y0 < 0)
    y0 = 0;
  if (x1 > SCREEN_W - 1)
    x1 = SCREEN_W - 1;
  if (y1 > SCREEN_H - 1)
    y1 = SCREEN_H - 1;
  r.screen = scr;
  r.rx = x0;
  r.ry = y0;
  r.w = x1 - x0 + 1;
  r.h = y1 - y0 + 1;

  // Streak from the previous position, only if both end points are on the same screen
  if (!s.has_prev)
    return;
  int16_t dx = sx - s.psx;
  int16_t dy = sy - s.psy;
  int16_t m = max(abs(dx), abs(dy));
  if (m < STREAK_MIN)
    return;
  uint8_t pscr;
  int16_t plx;
  if (!canvasToScreen(s.psx, pscr, plx) || pscr != scr || s.psy < 0 || s.psy >= SCREEN_H)
    return;
  if (m > STREAK_MAX)
  {
    dx = (int32_t)dx * STREAK_MAX / m;
    dy = (int32_t)dy * STREAK_MAX / m;
  }
  // The shortened tail lies on the segment between two on-screen points, so it is on screen too.
  int16_t tx = lx - dx;
  int16_t ty = sy - dy;
  if (tx < 0 || tx >= SCREEN_W || ty < 0 || ty >= SCREEN_H)
    return;
  r.line = true;
  r.x0 = tx;
  r.y0 = ty;
  r.x1 = lx;
  r.y1 = sy;
}

bool WarpEffect::sameGeometry(const DrawRec &a, const DrawRec &b)
{
  return !a.line && !b.line && a.screen == b.screen && a.rx == b.rx && a.ry == b.ry && a.w == b.w &&
         a.h == b.h;
}

void WarpEffect::step()
{
  DrawRec *old_recs = recs[cur];
  DrawRec *new_recs = recs[cur ^ 1];

  // 1. Move all stars and compute what to draw (no SPI traffic here)
  for (uint8_t i = 0; i < NUM_STARS; i++)
  {
    Star &s = stars[i];
    int16_t dz = (int16_t)max(1, (int)s.speed * (int)speedPct() / 100); // effect speed scales the flight
    s.z = (s.z > Z_MIN + dz) ? s.z - dz : 0;

    int16_t sx = 0, sy = 0;
    bool on_canvas = project(s, sx, sy);
    if (!on_canvas)
    {
      spawnStar(s, false);
      on_canvas = project(s, sx, sy);
    }

    if (on_canvas)
      buildRecord(s, sx, sy, new_recs[i]);
    else
    {
      new_recs[i].screen = -1;
      new_recs[i].line = false;
    }

    s.has_prev = on_canvas;
    s.psx = sx;
    s.psy = sy;
  }

  // 2. Screen by screen: erase everything of the last step first, then draw the new frame.
  //    Erasing first keeps one star's erase from punching a hole into another star.
  for (uint8_t scr = 0; scr < NUM_DIGITS; scr++)
  {
    bool selected = false;

    for (uint8_t i = 0; i < NUM_STARS; i++)
    {
      const DrawRec &o = old_recs[i];
      if (o.screen != scr || sameGeometry(o, new_recs[i]))
        continue; // unchanged dots are simply overdrawn below
      if (!selected)
      {
        selectScreen(scr);
        selected = true;
      }
      if (o.line)
        tfts->drawLine(o.x0, o.y0, o.x1, o.y1, TFT_BLACK);
      tfts->fillRect(o.rx, o.ry, o.w, o.h, TFT_BLACK);
    }

    for (uint8_t i = 0; i < NUM_STARS; i++)
    {
      const DrawRec &n = new_recs[i];
      if (n.screen != scr)
        continue;
      if (!selected)
      {
        selectScreen(scr);
        selected = true;
      }
      if (n.line)
        tfts->drawLine(n.x0, n.y0, n.x1, n.y1, n.color);
      tfts->fillRect(n.rx, n.ry, n.w, n.h, n.color);
    }
  }

  // backlight: near (big) stars on a tube light it; far ones barely
  float e[NUM_DIGITS] = {};
  for (uint8_t i = 0; i < NUM_STARS; i++)
  {
    const DrawRec &n = new_recs[i];
    if (n.screen < 0 || n.screen >= NUM_DIGITS)
      continue;
    e[n.screen] += n.w >= 3 ? 1.0f : (n.w == 2 ? 0.3f : 0.06f);
  }
  for (uint8_t t = 0; t < NUM_DIGITS; t++)
  {
    float target = 0.05f + 0.30f * (e[t] > 4.0f ? 1.0f : e[t] * 0.25f);
    led_i[t] += (target - led_i[t]) * 0.15f;
    setLed(t, 0.62f * led_i[t], 0.78f * led_i[t], 1.0f * led_i[t]);
  }
  cur ^= 1;
}
