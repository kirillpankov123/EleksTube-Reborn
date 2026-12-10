#include "Items.h"
#include "UiState.h"

#include "MatrixRain.h"
#include "WarpEffect.h"
#include "WavesEffect.h"
#include "FireEffect.h"
#include "LavaEffect.h"
#include "RocketEffect.h"
#include "SnowEffect.h"
#include "AuroraEffect.h"
#include "JellyEffect.h"
#include "NeonClockFace.h"
#include "LedMatrixFace.h"
#include "VfdFace.h"
#include "ThinFace.h"
#include "CrtFace.h"
#include "PixelFace.h"

const char *const FACE_NAMES[] = {"Neon", "LED", "VFD", "Thin", "CRT", "Pixel"};
const char *const EFFECT_NAMES[] = {"Matrix", "Warp", "Waves", "Rocket", "Lava", "Fire", "Snow", "Aurora", "Jelly"};
const uint8_t NUM_FACES = sizeof(FACE_NAMES) / sizeof(FACE_NAMES[0]);
const uint8_t NUM_EFFECTS = sizeof(EFFECT_NAMES) / sizeof(EFFECT_NAMES[0]);

uint8_t itemVariantCount(uint8_t mode, uint8_t idx)
{
  if (mode == UI_MODE_FACES && idx == FACE_PIXEL)
    return PixelFace::NUM_VARIANTS;
  if (mode == UI_MODE_FACES && idx == FACE_VFD)
    return VfdFace::NUM_VARIANTS;
  if (mode == UI_MODE_EFFECTS && idx == 4)
    return LavaEffect::NUM_VARIANTS;
  return 1;
}

const char *itemVariantName(uint8_t mode, uint8_t idx, uint8_t v)
{
  if (v >= itemVariantCount(mode, idx))
    return "";
  if (mode == UI_MODE_FACES && idx == FACE_PIXEL)
    return PixelFace::VARIANTS[v];
  if (mode == UI_MODE_FACES && idx == FACE_VFD)
    return VfdFace::VARIANTS[v];
  if (mode == UI_MODE_EFFECTS && idx == 4)
    return LavaEffect::VARIANTS[v];
  return "";
}

uint8_t itemVariantSwatches(uint8_t mode, uint8_t idx, uint8_t v, uint32_t out[3])
{
  if (v >= itemVariantCount(mode, idx))
    return 0;
  if (mode == UI_MODE_FACES && idx == FACE_PIXEL)
    return PixelFace::variantSwatches(v, out);
  if (mode == UI_MODE_FACES && idx == FACE_VFD)
    return VfdFace::variantSwatches(v, out);
  if (mode == UI_MODE_EFFECTS && idx == 4)
    return LavaEffect::variantSwatches(v, out);
  return 0;
}

static_assert(PIXEL_CUSTOM_VARIANT == PixelFace::CUSTOM_VARIANT, "Pixel Custom variant index");

bool itemHasHue(uint8_t mode, uint8_t idx, uint8_t variant)
{
  return mode == UI_MODE_FACES && idx == FACE_PIXEL && variant == PIXEL_CUSTOM_VARIANT;
}

DisplayEffect *createItem(uint8_t mode, uint8_t idx)
{
  if (mode == UI_MODE_FACES)
  {
    switch (idx)
    {
    case 0:
      return new NeonClockFace();
    case 1:
      return new LedMatrixFace();
    case 2:
      return new VfdFace();
    case 3:
      return new ThinFace();
    case 4:
      return new CrtFace();
    case FACE_PIXEL:
      return new PixelFace();
    }
  }
  else
  {
    switch (idx)
    {
    case 0:
      return new MatrixRain();
    case 1:
      return new WarpEffect();
    case 2:
      return new WavesEffect();
    case 3:
      return new RocketEffect();
    case 4:
      return new LavaEffect();
    case 5:
      return new FireEffect();
    case 6:
      return new SnowEffect();
    case 7:
      return new AuroraEffect();
    case 8:
      return new JellyEffect();
    }
  }
  return nullptr;
}

// Static backlight colour of the items that do not paint their own LEDs (the clock faces; every effect paints its LEDs
// from the scene, see DisplayEffect::drivesLeds()). 0xRRGGBB = hue x relative strength, the master level scales it.
// Rule: the LED repeats the face's main colour, saturated, at about half strength - a soft halo around the display that
// supports the screen. Where a face has no colour of its own to repeat, the LED is off.
static uint32_t blScale(uint32_t rgb, float k)
{
  uint32_t out = 0;
  for (int s = 16; s >= 0; s -= 8)
    out = (out << 8) | (uint32_t)(((rgb >> s) & 0xFF) * k + 0.5f);
  return out;
}

uint32_t itemBacklight(uint8_t mode, uint8_t idx, uint8_t variant)
{
  if (mode != UI_MODE_FACES)
    return 0;
  switch (idx)
  {
  case 0: // Neon: orange neon sign with pink accents -> warm orange-pink light, like a sign on a wall
    return blScale(0xFF4A18, 0.55f);
  case 1: // LED: red-orange dot matrix
    return blScale(0xFF2C0A, 0.50f);
  case FACE_VFD: // VFD: the variant's phosphor (cyan-teal / red-orange)
    return blScale(VfdFace::backlightColor(variant), 0.42f);
  case 3: // Thin: a hairline face on black, nothing to repeat -> off
    return 0;
  case 4: // CRT: green phosphor
    return blScale(0x30FF58, 0.42f);
  case FACE_PIXEL: // Pixel: the variant's main tile colour (Custom: of the current hue)
    return blScale(PixelFace::backlightColor(variant), 0.50f);
  }
  return 0;
}
