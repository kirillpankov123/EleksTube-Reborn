#include "PixelFace.h"

const char *const PixelFace::VARIANTS[] = {"Classic", "Red", "Green", "Custom"};
const uint8_t PixelFace::NUM_VARIANTS = sizeof(VARIANTS) / sizeof(VARIANTS[0]);
#include <string.h>
#include <math.h>

// 8x16 chunky digit font with 2 px strokes, one byte per row, bit 7 = left column. Index 10 = blank.
static const uint8_t DIGITS_8X16[11][16] = {
    {0x3C, 0x7E, 0xE7, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xE7, 0x7E, 0x3C}, // 0
    {0x18, 0x38, 0x78, 0xD8, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x7E}, // 1
    {0x3C, 0x7E, 0xE7, 0xC3, 0x03, 0x07, 0x0E, 0x1C, 0x38, 0x70, 0xE0, 0xC0, 0xC0, 0xC0, 0xFF, 0xFF}, // 2
    {0x3C, 0x7E, 0xE7, 0xC3, 0x03, 0x03, 0x07, 0x1E, 0x1E, 0x07, 0x03, 0x03, 0xC3, 0xE7, 0x7E, 0x3C}, // 3
    {0x06, 0x0E, 0x1E, 0x36, 0x66, 0xC6, 0xC6, 0xC6, 0xC6, 0xFF, 0xFF, 0x06, 0x06, 0x06, 0x06, 0x06}, // 4
    {0xFF, 0xFF, 0xC0, 0xC0, 0xC0, 0xFC, 0xFE, 0x07, 0x03, 0x03, 0x03, 0x03, 0xC3, 0xE7, 0x7E, 0x3C}, // 5
    {0x3C, 0x7E, 0xE6, 0xC0, 0xC0, 0xDC, 0xFE, 0xE7, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xE7, 0x7E, 0x3C}, // 6
    {0xFF, 0xFF, 0x03, 0x06, 0x06, 0x0C, 0x0C, 0x18, 0x18, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30}, // 7
    {0x3C, 0x7E, 0xE7, 0xC3, 0xC3, 0xC3, 0xE7, 0x7E, 0x7E, 0xE7, 0xC3, 0xC3, 0xC3, 0xE7, 0x7E, 0x3C}, // 8
    {0x3C, 0x7E, 0xE7, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xE7, 0x7F, 0x3B, 0x03, 0x03, 0x67, 0x7E, 0x3C}, // 9
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // blank
};

// Palette (one: the Classic set). Classic = retro: cyan tiles, white glint, deep cyan bevel, magenta drop shadow,
// navy grid, blue frame, pink weekend. Unlit tiles are drawn at 34/255 of GRID: the dominant channel of GRID is
// >= ~170 so the result is >= 3 LSB of RGB565 (no 1-2 LSB steps at 50 % brightness).
// Red is NOT a separate palette: it is the Classic set run through the night transform (every colour -> its luma,
// drawn in red; see toNightRed / hueTint), so tile, glint, bevel, shadow, grid, frame and the weekend keep exactly the
// brightness relations of Classic at night. Red in daytime = Classic at night at full brightness.
// Green and Custom are the hue family (hueFamily below, its own model, not derived from PAL): Green at a fixed dark
// green, Custom at the hue the owner picks (UiState::pixel_hue, menu "Hue" / remote "pixel_hue"). At night every variant draws PAL in night red.
struct PixelPalette
{
  uint8_t main[3], glint[3], bevel[3], shadow[3], grid[3], frame[3], weekend[3], weekendBevel[3];
};
static const PixelPalette PAL = {{130, 235, 255}, {240, 255, 255}, {30, 140, 200}, {190, 30, 150},
                                 {40, 60, 170},   {80, 100, 235},  {255, 130, 215}, {170, 40, 140}};

// ---- One hue -> the whole palette ("hue family", owner 06.12.2026: "pick a hue, the other colours follow from it").
// Model "dark field, saturated tile" (owner 06.12.2026 after the first version: "the red variant has no red digits",
// "yellow-green has a light ugly field while the others are dark"). Computed in OKLCH (perceptual lightness L, chroma
// C, hue h), once per hue change, never per pixel; the 8-bit result goes through the same RGB565 shade pipeline as PAL.
//   main     the tile: the hue at (nearly) the largest chroma sRGB has for it. L = the hue's cusp lightness (where it is
//            most saturated), clamped to [MAIN_L_MIN, lcap]: blue/violet cusps (~0.45) are lifted to stay visible,
//            yellow/green/cyan cusps (0.87..0.97) are held down so they do not turn lemon / mint. C = the sRGB edge.
//   glint    a lighter, still coloured highlight of the tile (L + 0.13); bevel the darker edge (L - 0.17).
//   shadow   a dark saturated neighbour of the tile hue (hue - 40: red -> deep crimson, yellow -> brown-orange): the
//            Classic +130 (magenta under cyan) put a teal outline under red digits, which stopped reading as red.
//   weekend  + its bevel: hue + 130 at tile lightness (like Classic's pink weekend), so Saturday/Sunday stand apart.
//   frame    dark saturated tile hue (side panel bar frames).
//   grid     the unlit tiles / field: ALWAYS dark, the saturated hue at the lightness of the Classic navy grid (equal
//            luminance), NOT scaled to a bright channel: the old rule (strongest channel = Classic 170) turned
//            weak-chroma hues into grey that lit all three RGB565 channels, a visibly light field on yellow/green
//            (principle 29: the IPS panel lifts dark values; the field must be as dark as Classic's on every hue).
//   snap     channels under 16 -> 0 (the panel lifts them: #ff0800 shows salmon, #ff0000 red).
// It no longer reproduces Classic at the Classic hue (Classic and Red keep their hand-made PAL, pixel-for-pixel
// fixture in tests/fixtures/pixel_classic_red.json): that requirement forced the tile lightness to follow the hue cusp
// relative to cyan, which made yellow/green pastel and red pinkish.
namespace
{
const uint8_t NUM_ROLES = 8; // PixelPalette order: main, glint, bevel, shadow, grid, frame, weekend, weekendBevel
#ifndef PX_SHADOW_DH
#define PX_SHADOW_DH -40.0f
#endif
const float MAIN_L_MIN = 0.48f, MAIN_L_CAP = 0.88f; // tile lightness range (Custom); Green passes its own cap
const float MAIN_C = 1.0f; // tile chroma: on the sRGB edge. The panel lifts small channels (principle 29: gamma
                           // ~0.65), so 0.97 of the edge (#ff1c10 for red) already shows up as salmon on the tube
const float SHADOW_DH = PX_SHADOW_DH;
const float GLINT_DL = 0.13f, BEVEL_DL = -0.17f;
const float ACCENT_DH = 130.0f; // weekend hue shift (Classic: cyan tile, pink weekend), clearly apart from the tile
const float SHADOW_L = 0.45f, FRAME_L = 0.48f;
const uint8_t SNAP_BELOW = 16; // channels under this go to 0: the panel lifts them into a grey wash (principle 29)

float srgbToLin(uint8_t v)
{
  const float c = v / 255.0f;
  return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}
uint8_t linToSrgb(float x)
{
  x = x < 0 ? 0 : (x > 1 ? 1 : x);
  const float c = x <= 0.0031308f ? 12.92f * x : 1.055f * powf(x, 1.0f / 2.4f) - 0.055f;
  const float v = c * 255.0f + 0.5f;
  return v >= 255.0f ? 255 : (uint8_t)v;
}
void rgbToLch(const uint8_t *c, float &L, float &C, float &h)
{
  const float r = srgbToLin(c[0]), g = srgbToLin(c[1]), b = srgbToLin(c[2]);
  const float l = cbrtf(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
  const float m = cbrtf(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
  const float s = cbrtf(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
  L = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
  const float A = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
  const float B = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
  C = sqrtf(A * A + B * B);
  h = atan2f(B, A) * 57.29578f;
  if (h < 0)
    h += 360.0f;
}
void lchToLin(float L, float C, float h, float out[3])
{
  const float hr = h * 0.017453293f, A = C * cosf(hr), B = C * sinf(hr);
  float l = L + 0.3963377774f * A + 0.2158037573f * B, m = L - 0.1055613458f * A - 0.0638541728f * B,
        s = L - 0.0894841775f * A - 1.2914855480f * B;
  l = l * l * l, m = m * m * m, s = s * s * s;
  out[0] = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
  out[1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
  out[2] = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
}
bool inGamut(float L, float C, float h)
{
  float c[3];
  lchToLin(L, C, h, c);
  return c[0] >= -1e-4f && c[0] <= 1.0001f && c[1] >= -1e-4f && c[1] <= 1.0001f && c[2] >= -1e-4f && c[2] <= 1.0001f;
}
float maxChroma(float L, float h) // largest C at (L, h) inside sRGB
{
  float lo = 0, hi = 0.4f;
  for (uint8_t i = 0; i < 18; i++)
  {
    const float mid = (lo + hi) * 0.5f;
    (inGamut(L, mid, h) ? lo : hi) = mid;
  }
  return lo;
}
float cuspL(float h) // lightness (0.30..0.99, step 0.01) where hue h reaches its largest chroma
{
  float bestL = 0, bestC = 0;
  for (uint8_t i = 30; i < 100; i++)
  {
    const float c = maxChroma(i / 100.0f, h);
    if (c > bestC)
      bestC = c, bestL = i / 100.0f;
  }
  return bestL;
}
float wrapHue(float h)
{
  while (h >= 360.0f)
    h -= 360.0f;
  while (h < 0)
    h += 360.0f;
  return h;
}
float clampF(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
void lchTo8(float L, float C, float h, uint8_t *dst)
{
  float lin[3];
  lchToLin(L, C, h, lin);
  for (uint8_t i = 0; i < 3; i++)
    dst[i] = linToSrgb(lin[i]);
}
// role colour at (L, hue) with `frac` of the reachable chroma
void role(float L, float h, float frac, uint8_t *dst)
{
  h = wrapHue(h);
  L = clampF(L, 0.15f, 0.97f);
  lchTo8(L, frac * maxChroma(L, h), h, dst);
}
} // namespace

static_assert(sizeof(PixelPalette) == 8 * 3, "PixelPalette: 8 roles x RGB, in NUM_ROLES order");

// The palette of OKLCH hue `hue` with the tile lightness capped at `lcap` (<= 0: Custom's MAIN_L_CAP).
static void hueFamily(float hue, float lcap, PixelPalette &out)
{
  hue = wrapHue(hue);
  if (lcap <= 0)
    lcap = MAIN_L_CAP;
  const float Lm = clampF(cuspL(hue), MAIN_L_MIN < lcap ? MAIN_L_MIN : lcap, lcap);
  role(Lm, hue, MAIN_C, out.main);
  role(Lm + GLINT_DL, hue - 6, 0.85f, out.glint);
  role(Lm + BEVEL_DL, hue + 6, 0.95f, out.bevel);
  role(SHADOW_L, hue + SHADOW_DH, 0.90f, out.shadow);
  { // field: the saturated hue at the lightness (~luminance) of the Classic navy grid, so every hue's unlit tiles are
    // as dark as Classic's: after bgDarken only the hue's own channel keeps 1 LSB (or the field goes black)
    float gL, gC, gh;
    rgbToLch(PAL.grid, gL, gC, gh);
    role(gL, hue, 1.0f, out.grid);
  }
  role(FRAME_L, hue, 0.90f, out.frame);
  const float Lw = Lm > 0.70f ? Lm : 0.70f;
  role(Lw, hue + ACCENT_DH, MAIN_C, out.weekend);
  role(Lw + BEVEL_DL, hue + ACCENT_DH + 6, 0.95f, out.weekendBevel);
  uint8_t *c = out.main;
  for (uint8_t i = 0; i < 3 * NUM_ROLES; i++)
    if (c[i] < SNAP_BELOW)
      c[i] = 0;
}

uint32_t PixelFace::modelColor(float hue, float lcap, uint8_t role)
{
  PixelPalette p;
  hueFamily(hue, lcap, p);
  const uint8_t *c = (&p.main)[role < NUM_ROLES ? role : 0];
  return ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2];
}

enum : uint8_t
{
  V_CLASSIC = 0,
  V_RED = 1,
  V_GREEN = 2,
  V_CUSTOM = 3 // was Yellow until 06.12.2026: a stored 3 now opens Custom
};
static_assert(V_CUSTOM == PixelFace::CUSTOM_VARIANT, "Custom variant index");

// Green (owner 06.12.2026: "a dark, really saturated green"): the hue family at OKLCH hue 142 (the sRGB green
// primary: no red, no blue in the tile, which the blue-violet panel glow would turn teal) with the tile held at L 0.62
// (the Custom cap 0.84 gives a bright green; this is the deep one).
static const float GREEN_HUE = 142.0f, GREEN_LCAP = 0.62f;

// Custom: the hue is chosen on the familiar colour wheel (degrees, 0 red, 60 yellow, 120 green, 180 cyan, 240 blue,
// 300 magenta, like a hue picker on the remote), the model works in OKLCH. The six landmarks map to the OKLCH hues of
// those pure colours (29, 110, 142, 195, 264, 328), linear in between: an HSV wheel would squeeze 120..150 into 8 OKLCH
// degrees (two nearly equal greens 30 deg apart), piecewise-linear keeps every 30 deg step >= 16 OKLCH degrees.
static float wheelToOklchHue(uint16_t wheel)
{
  static float lm[6];
  static bool ready = false;
  if (!ready)
  {
    static const uint8_t PURE[6][3] = {{255, 0, 0}, {255, 255, 0}, {0, 255, 0}, {0, 255, 255}, {0, 0, 255}, {255, 0, 255}};
    for (uint8_t i = 0; i < 6; i++)
    {
      float L, C;
      rgbToLch(PURE[i], L, C, lm[i]);
    }
    ready = true;
  }
  wheel %= 360;
  const uint8_t i = wheel / 60;
  const float f = (wheel - i * 60) / 60.0f, a = lm[i];
  float b = lm[(i + 1) % 6];
  if (b < a)
    b += 360.0f;
  return wrapHue(a + (b - a) * f);
}

uint16_t PixelFace::customHue() { return ui.pixel_hue % 360; }

// Day palette of variant v (before the night transform): Classic and Red = PAL, Green / Custom = the hue family.
// Computed when the hue changes (Green once, Custom when UiState::pixel_hue changed), never per pixel.
static const PixelPalette &variantPalette(uint8_t v)
{
  if (v == V_GREEN)
  {
    static PixelPalette green;
    static bool ready = false;
    if (!ready)
      hueFamily(GREEN_HUE, GREEN_LCAP, green), ready = true;
    return green;
  }
  if (v == V_CUSTOM)
  {
    static PixelPalette custom;
    static int16_t for_hue = -1;
    const uint16_t h = PixelFace::customHue();
    if (for_hue != (int16_t)h)
      hueFamily(wheelToOklchHue(h), 0, custom), for_hue = h;
    return custom;
  }
  return PAL;
}

uint32_t PixelFace::hueStrip(uint8_t i)
{
  static uint32_t strip[24];
  static bool ready = false;
  if (!ready)
  {
    for (uint8_t k = 0; k < 24; k++)
      strip[k] = modelColor(wheelToOklchHue(k * 15), 0, 0);
    ready = true;
  }
  return strip[i % 24];
}

// Colour c (RGB565) as variant v shows it in daytime. Red: the night transform (luma of c as the red value). Classic,
// Green, Custom: as is (Green / Custom have their own palette).
uint16_t PixelFace::hueTint(uint8_t v, uint16_t c) { return v == V_RED ? toNightRed(c) : c; }

#define PCOL(a) DisplayEffect::rgb((a)[0], (a)[1], (a)[2])

static inline uint32_t pack24(const uint8_t *c) { return ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2]; }

static inline uint16_t pack565(uint32_t c) { return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F)); }

// Main tile, weekend accent and shadow, the way variant v shows them (full brightness, daytime).
uint8_t PixelFace::variantSwatches(uint8_t v, uint32_t out[3])
{
  if (v >= NUM_VARIANTS)
    v = V_CLASSIC;
  const PixelPalette &P = variantPalette(v);
  const uint8_t *src[3] = {P.main, P.weekend, P.shadow};
  for (uint8_t i = 0; i < 3; i++)
  {
    uint16_t c = hueTint(v, pack565(pack24(src[i])));
    out[i] = ((uint32_t)((c >> 11) & 0x1F) * 255 / 31) << 16 | ((uint32_t)((c >> 5) & 0x3F) * 255 / 63) << 8 |
             (uint32_t)(c & 0x1F) * 255 / 31;
  }
  return 3;
}

// Backlight: the main tile colour made more saturated (the LED shines on a plain surface, pale colours look white
// there): Classic, Green, Custom. Red: the hue itself, saturated.
uint32_t PixelFace::backlightColor(uint8_t v)
{
  switch (v)
  {
  case V_RED:
    return 0xFF2008;
  default:
    break;
  }
  const uint8_t *m = variantPalette(v < NUM_VARIANTS ? v : V_CLASSIC).main;
  float mx = m[0] > m[1] ? (m[0] > m[2] ? m[0] : m[2]) : (m[1] > m[2] ? m[1] : m[2]);
  if (mx < 1)
    return 0;
  float g = (m[0] + m[1] + m[2]) / (3.0f * mx);
  uint32_t out = 0;
  for (uint8_t k = 0; k < 3; k++)
  {
    float c = m[k] / mx;
    c = g + (c - g) * 1.6f;
    c = c < 0 ? 0 : (c > 1 ? 1 : c);
    out = (out << 8) | (uint32_t)(c * 255.0f + 0.5f);
  }
  return out;
}

// 3x5 font for the side tubes (bit 2 = left column): digits and the letters of month/weekday names.
static const uint8_t DIGITS_3X5[10][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};
static const char L35_CHARS[] = "ABCDEFGHIJLMNOPRSTUVWY";
static const uint8_t LETTERS_3X5[][5] = {
    {2, 5, 7, 5, 5}, // A
    {6, 5, 6, 5, 6}, // B
    {3, 4, 4, 4, 3}, // C
    {6, 5, 5, 5, 6}, // D
    {7, 4, 6, 4, 7}, // E
    {7, 4, 6, 4, 4}, // F
    {3, 4, 5, 5, 3}, // G
    {5, 5, 7, 5, 5}, // H
    {7, 2, 2, 2, 7}, // I
    {1, 1, 1, 5, 2}, // J
    {4, 4, 4, 4, 7}, // L
    {5, 7, 7, 5, 5}, // M
    {6, 5, 5, 5, 5}, // N
    {2, 5, 5, 5, 2}, // O
    {6, 5, 6, 4, 4}, // P
    {6, 5, 6, 5, 5}, // R
    {3, 4, 2, 1, 6}, // S
    {7, 2, 2, 2, 2}, // T
    {5, 5, 5, 5, 7}, // U
    {5, 5, 5, 5, 2}, // V
    {5, 5, 7, 7, 5}, // W
    {5, 5, 2, 2, 2}, // Y
};

static const uint8_t *letter3x5(char ch)
{
  if (ch == 0)
    return nullptr;
  const char *p = strchr(L35_CHARS, ch);
  return p ? LETTERS_3X5[p - L35_CHARS] : nullptr;
}

// ---- Grid ----
// Every tube is a panel of 12 px tiles. The digits are placed flush to the tube edge on the grid:
// tubes 1/3 (pushed right): digit at x = 135 - 96 = 39 -> grid offset 3; tubes 2/4 (pushed left): x = 0;
// side tubes: 11 tiles centered -> offset 1. Vertically all tubes start at 0 (20 rows), digits at row 2.
static const int16_t CELL = 12;
static const int16_t TILE = CELL - 1; // 1 px gap keeps the tile grid visible
static const int16_t BEVEL_PX = 2;
static const int16_t SHADOW_PX = 4;
static const int16_t DIGIT_X_R = 39;
static const int16_t DIGIT_X_L = 0;
static const int16_t DIGIT_Y0 = 2 * CELL; // 24
static const int16_t INFO_X0 = 1;

static int16_t gridOffsetX(uint8_t screen)
{
  switch (screen)
  {
  case 1:
  case 3:
    return DIGIT_X_R % CELL; // 3
  case 2:
  case 4:
    return DIGIT_X_L % CELL; // 0
  default:
    return INFO_X0;
  }
}

// Background (unlit grid, coloured field) 3x darker (owner 16.11.2026: "the grid should be there but almost
// invisible, about 3x darker for nearly every colour"). Plain /3 per channel, rounded: the faintest values become 0,
// so at low brightness the grid can vanish completely (1-2 LSB on these panels switch on as a step around 50 %
// brightness, measured on the PR1 panels) - accepted: "there, but almost invisible".
static uint16_t bgDarken(uint16_t c)
{
  uint16_t r = (((c >> 11) & 0x1F) + 1) / 3, g = (((c >> 5) & 0x3F) + 1) / 3, b = ((c & 0x1F) + 1) / 3;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

void PixelFace::onPalette()
{
  const uint8_t v = variant() < NUM_VARIANTS ? variant() : V_CLASSIC;
  const PixelPalette &P = nightRed() ? PAL : variantPalette(v); // one night red for all variants
  // Colour c shown at `lvl`/255 over black. At night every variant is the night red; by day Red applies the luma
  // transform, Classic / Green / Custom show their palette as is.
  auto shade = [&](const uint8_t *c, uint8_t lvl) -> uint16_t {
    const uint16_t col = PCOL(c);
    return scaleColor(nightRed() ? toNightRed(col) : hueTint(v, col), (uint16_t)brightness() * lvl / 255);
  };
  col_main = shade(P.main, 255);
  col_bevel = shade(P.bevel, 255);
  col_half = shade(P.main, 115);
  col_hi = shade(P.glint, 255);
  col_shadow = shade(P.shadow, 220);
  col_frame = shade(P.frame, 200);
  col_off = bgDarken(shade(P.grid, 34));
  // weekend accent (in night red only the brightness differs, so layout sets the weekend apart too)
  col_wmain = shade(P.weekend, 255);
  col_wbevel = shade(P.weekendBevel, 255);
  col_whalf = shade(P.weekend, 120);
  col_wframe = shade(P.weekend, 150);
}

void PixelFace::drawBackground(TFT_eSPI &gfx, uint8_t screen)
{
  // Unlit tiles over the whole tube (only tiles that fit completely).
  for (int16_t y = 0; y + TILE <= SCREEN_H; y += CELL)
    for (int16_t x = gridOffsetX(screen); x + TILE <= SCREEN_W; x += CELL)
      gfx.fillRect(x, y, TILE, TILE, col_off);
}

void PixelFace::shadowTile(TFT_eSPI &gfx, int16_t x, int16_t y, int16_t h)
{
  gfx.fillRect(x + SHADOW_PX, y + SHADOW_PX, TILE, h, col_shadow);
}

void PixelFace::drawTile(TFT_eSPI &gfx, int16_t x, int16_t y, bool weekend)
{
  const uint16_t bevel = weekend ? col_wbevel : col_bevel;
  gfx.fillRect(x, y, TILE, TILE, weekend ? col_wmain : col_main);
  gfx.fillRect(x, y + TILE - BEVEL_PX, TILE, BEVEL_PX, bevel);
  gfx.fillRect(x + TILE - BEVEL_PX, y, BEVEL_PX, TILE, bevel);
  gfx.fillRect(x + 1, y + 1, BEVEL_PX, BEVEL_PX, col_hi);
}

void PixelFace::drawGlyph(TFT_eSPI &gfx, const uint8_t *rows, uint8_t w, uint8_t h, int16_t x, int16_t y)
{
  // 1) drop shadow, 2) lit tiles (the unlit tiles are the background grid)
  for (uint8_t pass = 0; pass < 2; pass++)
    for (uint8_t gy = 0; gy < h; gy++)
      for (uint8_t gx = 0; gx < w; gx++)
      {
        if (!(rows[gy] & (1 << (w - 1 - gx))))
          continue;
        int16_t tx = x + gx * CELL, ty = y + gy * CELL;
        if (pass == 0)
          shadowTile(gfx, tx, ty, TILE);
        else
          drawTile(gfx, tx, ty);
      }
}

void PixelFace::drawInfoGlyph(TFT_eSPI &gfx, const uint8_t *rows, uint8_t w, uint8_t h, int16_t col, int16_t row)
{
  drawGlyph(gfx, rows, w, h, INFO_X0 + col * CELL, row * CELL);
}

void PixelFace::drawDigit(TFT_eSPI &gfx, uint8_t digit, int16_t x, int16_t y)
{
  (void)y;
  // Own grid aligned positions: flush right in tubes 1/3, flush left in tubes 2/4.
  int16_t gx = (x == X_RIGHT) ? DIGIT_X_R : DIGIT_X_L;
  drawGlyph(gfx, DIGITS_8X16[digit > 9 ? 10 : digit], 8, 16, gx, DIGIT_Y0);
}

void PixelFace::drawColon(TFT_eSPI &gfx)
{
  // Tube 2: digit in tile columns 0-7, column 8 free, colon = 2x2 tile blocks in columns 9-10,
  // aligned with digit rows 4-5 and 10-11.
  static const uint8_t DOT[2] = {0x03, 0x03};
  drawGlyph(gfx, DOT, 2, 2, DIGIT_X_L + 9 * CELL, DIGIT_Y0 + 4 * CELL);
  drawGlyph(gfx, DOT, 2, 2, DIGIT_X_L + 9 * CELL, DIGIT_Y0 + 10 * CELL);
}

void PixelFace::drawStateTile(TFT_eSPI &gfx, int16_t col, int16_t row, uint8_t state, bool weekend, uint8_t rows)
{
  // rows > 1: one tall tile spanning several grid rows (the 1 px grid gaps inside are filled)
  const int16_t tx = INFO_X0 + col * CELL, ty = row * CELL, th = (rows - 1) * CELL + TILE;
  switch (state)
  {
  case 2: // today: lit tile with drop shadow
  {
    const uint16_t bevel = weekend ? col_wbevel : col_bevel;
    shadowTile(gfx, tx, ty, th);
    gfx.fillRect(tx, ty, TILE, th, weekend ? col_wmain : col_main);
    gfx.fillRect(tx, ty + th - BEVEL_PX, TILE, BEVEL_PX, bevel);
    gfx.fillRect(tx + TILE - BEVEL_PX, ty, BEVEL_PX, th, bevel);
    gfx.fillRect(tx + 1, ty + 1, BEVEL_PX, BEVEL_PX, col_hi);
    break;
  }
  case 1: // passed: half lit, filled
    gfx.fillRect(tx, ty, TILE, th, weekend ? col_whalf : col_half);
    break;
  default: // coming: 2 px outline
  {
    uint16_t c = weekend ? col_wframe : col_frame;
    gfx.drawRect(tx, ty, TILE, th, c);
    gfx.drawRect(tx + 1, ty + 1, TILE - 2, th - 2, c);
    break;
  }
  }
}

void PixelFace::drawInfoNumber(TFT_eSPI &gfx, uint8_t n, int16_t row)
{
  if (n >= 10)
  {
    drawInfoGlyph(gfx, DIGITS_3X5[(n / 10) % 10], 3, 5, 2, row);
    drawInfoGlyph(gfx, DIGITS_3X5[n % 10], 3, 5, 6, row);
  }
  else
  {
    drawInfoGlyph(gfx, DIGITS_3X5[n], 3, 5, 4, row);
  }
}

void PixelFace::drawInfoWord(TFT_eSPI &gfx, const char *w, int16_t row)
{
  for (uint8_t i = 0; i < 3 && w[i]; i++)
  {
    const uint8_t *g = letter3x5(w[i]);
    if (g)
      drawInfoGlyph(gfx, g, 3, 5, i * 4, row); // columns 0-2, 4-6, 8-10
  }
}

void PixelFace::drawInfo(TFT_eSPI &gfx, const InfoData &info)
{
  // Side tube panel: 11 columns x 20 rows of 12 px tiles.
  switch (info.kind)
  {
  case INFO_DATE:
  {
    // Day (rows 4-8) over the month (rows 11-15), centered in the tube.
    drawInfoNumber(gfx, info.day, 4);
    drawInfoWord(gfx, monthName(info.month), 11);
    break;
  }
  case INFO_WEEKLIST:
  {
    // Top: today's name in 3x5 letters. Below: the week as bars (Monday first) like a game level map:
    // days already passed half lit, today lit (with shadow), coming days outlined.
    // Saturday/Sunday are pink (the 20-row grid has no room for an extra gap plus an empty bottom row).
    const uint8_t today = weekListIndex(info.weekday);
    drawInfoWord(gfx, weekdayName(info.weekday), 0);
    for (uint8_t d = 0; d < 7; d++)
    {
      const bool we = isWeekendIndex(d);
      const int16_t row = 6 + d * 2; // 6, 8, ... 18: the same step for every day, row 19 stays empty (weekend = pink)
      const int16_t c0 = 3, c1 = 7;
      for (int16_t c = c0; c <= c1; c++)
        drawStateTile(gfx, c, row, d < today ? 1 : (d == today ? 2 : 0), we);
    }
    break;
  }
  case INFO_WEEKDAY:
  {
    // Three letters stacked in the middle columns (rows 1-5, 8-12, 15-19) and a week
    // marker column on the outer edge: Monday..Friday, a gap, Saturday/Sunday.
    const uint8_t today = weekListIndex(info.weekday);
    const char *wd = weekdayName(info.weekday);
    for (uint8_t i = 0; i < 3; i++)
    {
      const uint8_t *g = letter3x5(wd[i]);
      if (g)
        drawInfoGlyph(gfx, g, 3, 5, 4, 1 + i * 7);
    }
    const int16_t col = info.left ? 0 : 10;
    for (int8_t d = 6; d >= 0; d--)
    {
      const bool we = isWeekendIndex(d);
      const int16_t row = 3 + d * 2 + (we ? 1 : 0); // 3, 5, 7, 9, 11 | 14, 16
      drawStateTile(gfx, col, row, d < today ? 1 : (d == today ? 2 : 0), we);
    }
    break;
  }
  case INFO_SECONDS:
  {
    // Game style XP bar: frame in columns 3-7 / rows 1-18 (rounded corners left out), inside 3 x 16 tiles
    // fills from the bottom during the minute; the next row lights dimmer when it is half way there.
    const int16_t c0 = 3, c1 = 7, r0 = 1, r1 = 18;
    const int16_t inside_rows = r1 - r0 - 1; // 16
    const uint16_t steps = (uint16_t)(info.second + 1) * inside_rows; // 0..960 in 1/60 row units
    const int16_t full = steps / 60;
    const bool half = (steps % 60) >= 30;
    for (uint8_t pass = 0; pass < 2; pass++)
      for (int16_t r = r0; r <= r1; r++)
        for (int16_t c = c0; c <= c1; c++)
        {
          bool edge_r = (r == r0 || r == r1);
          bool edge_c = (c == c0 || c == c1);
          if (edge_r && edge_c)
            continue;
          int16_t tx = INFO_X0 + c * CELL, ty = r * CELL;
          if (edge_r || edge_c)
          {
            if (pass == 0)
              shadowTile(gfx, tx, ty, TILE);
            else
              gfx.fillRect(tx, ty, TILE, TILE, col_frame);
            continue;
          }
          if (pass == 0)
            continue;
          int16_t level = r1 - 1 - r; // 0 = bottom row of the inside
          if (level < full)
            drawTile(gfx, tx, ty);
          else if (level == full && half)
            gfx.fillRect(tx, ty, TILE, TILE, col_half);
          // else: stays an unlit background tile
        }
    // quarter markers outside the frame (every 4 inside rows = 15 s): one tile on each side,
    // lit once the bar has passed it
    for (int16_t q = 1; q < 4; q++)
    {
      const int16_t row = r1 - q * 4;
      const uint8_t st = (full >= q * 4) ? 1 : 0;
      drawStateTile(gfx, c0 - 2, row, st, false);
      drawStateTile(gfx, c1 + 2, row, st, false);
    }
    break;
  }
  case INFO_CALENDAR:
  {
    // Month name (rows 1-5), the month as a grid of tiles (7 columns, Monday first, a gap before the pink
    // weekend columns; rows 7-12 for 6 weeks, fewer weeks centered) and today's number (rows 14-18):
    // days passed half lit, today lit with shadow, coming days outlined.
    drawInfoWord(gfx, monthName(info.month), 1);
    const uint8_t rows = calendarRows(info);
    const int16_t r0 = 7 + (6 - rows) / 2;
    // today first, so its drop shadow lies under the neighbours like in the glyphs
    for (uint8_t pass = 0; pass < 2; pass++)
      for (uint8_t r = 0; r < rows; r++)
        for (uint8_t c = 0; c < 7; c++)
        {
          uint8_t d = calendarDay(info, r, c);
          if (d == 0 || ((d == info.day) != (pass == 0)))
            continue;
          const bool we = isWeekendIndex(c);
          drawStateTile(gfx, 1 + c + (we ? 1 : 0), r0 + r, d < info.day ? 1 : (d == info.day ? 2 : 0), we);
        }
    if (info.day >= 10)
    {
      drawInfoGlyph(gfx, DIGITS_3X5[info.day / 10], 3, 5, 2, 14);
      drawInfoGlyph(gfx, DIGITS_3X5[info.day % 10], 3, 5, 6, 14);
    }
    else
      drawInfoGlyph(gfx, DIGITS_3X5[info.day % 10], 3, 5, 4, 14);
    break;
  }
  default: // INFO_OFF: just the panel
    break;
  }
}
