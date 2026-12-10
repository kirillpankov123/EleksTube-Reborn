#include "UiState.h"
#include <Preferences.h>
#include "Items.h"

UiState ui;

static const char *NVS_NAMESPACE = "pr1ui";

void UiState::load()
{
  Preferences p;
  if (!p.begin(NVS_NAMESPACE, true))
    return; // nothing stored yet -> defaults
  mode = p.getUChar("mode", mode);
  face = p.getUChar("face", face);
  effect = p.getUChar("fx", effect);
  info_left = p.getUChar("infoL", info_left);
  info_right = p.getUChar("infoR", info_right);
  layout = p.getUChar("layout", layout);
  night_red = p.getBool("nightR", night_red);
  night_from = p.getUChar("nFrom", night_from) % 24;
  night_to = p.getUChar("nTo", night_to) % 24;
  brightness = p.getUChar("bri", 0);    // 0 = not stored yet (older firmware), see migrate()
  night_level = p.getUChar("nLvlA", 0); // absolute night level; 0 = only the old relative one exists
  legacy_night_rel = p.getUChar("nLvl", 100);
  effect_speed = constrain(p.getUShort("fxSpd", 100), 25, 300);
  backlight = p.getBool("blOn", backlight);
  bl_level = min<uint8_t>(p.getUChar("blLvl", bl_level), 100);
  bl_night = min<uint8_t>(p.getUChar("blNgt", bl_night), 100);
  bl_ambient_init = p.getBool("blInit", false);
  pixel_hue = p.getUShort("pxhue", pixel_hue) % 360;
  // Variants: one byte per item ("fv" faces, "ev" effects); a missing key (older firmware) = all 0.
  if (p.getBytesLength("fv") == sizeof(face_variant))
    p.getBytes("fv", face_variant, sizeof(face_variant));
  if (p.getBytesLength("ev") == sizeof(effect_variant))
    p.getBytes("ev", effect_variant, sizeof(effect_variant));
  p.end();
  if (mode > UI_MODE_EFFECTS)
    mode = UI_MODE_FACES;
  // an item removed from the firmware (Flip, Storm, Eyes): back to the first one; a shifted index just shows its
  // neighbour, and variantOf() drops a variant the item does not have
  if (face >= NUM_FACES)
    face = 0;
  if (effect >= NUM_EFFECTS)
    effect = 0;
  if (info_left >= INFO_NUM_KINDS)
    info_left = INFO_DATE;
  if (info_right >= INFO_NUM_KINDS)
    info_right = INFO_WEEKLIST;
  if (layout >= LAYOUT_NUM)
    layout = LAYOUT_SIDES;
}

void UiState::migrate(uint8_t current_pct)
{
  bool changed = false;
  if (brightness == 0)
  {
    brightness = constrain(current_pct, 10, 100);
    changed = true;
  }
  if (night_level == 0)
  {
    night_level = constrain((uint16_t)legacy_night_rel * brightness / 100, 10, 100); // same look as before
    changed = true;
  }
  brightness = constrain(brightness, 10, 100);
  night_level = constrain(night_level, 10, 100);
  if (changed)
    save();
}

void UiState::save()
{
  Preferences p;
  if (!p.begin(NVS_NAMESPACE, false))
    return;
  // putUChar only writes when the value changed, so this is cheap for the flash.
  p.putUChar("mode", mode);
  p.putUChar("face", face);
  p.putUChar("fx", effect);
  p.putUChar("infoL", info_left);
  p.putUChar("infoR", info_right);
  p.putUChar("layout", layout);
  p.putBool("nightR", night_red);
  p.putUChar("nFrom", night_from);
  p.putUChar("nTo", night_to);
  p.putUChar("bri", brightness);
  p.putUChar("nLvlA", night_level);
  p.putUShort("fxSpd", effect_speed);
  p.putBool("blOn", backlight);
  p.putUChar("blLvl", bl_level);
  p.putUChar("blNgt", bl_night);
  p.putBool("blInit", bl_ambient_init);
  p.putUShort("pxhue", pixel_hue);
  // putBytes rewrites the blob only when it differs (Preferences compares), like the putU* calls.
  p.putBytes("fv", face_variant, sizeof(face_variant));
  p.putBytes("ev", effect_variant, sizeof(effect_variant));
  p.end();
}

uint16_t UiState::hueStep(uint16_t h, int dir)
{
  return (uint16_t)(((int)(h % 360) + (dir > 0 ? 15 : -15) + 360) % 360);
}

void UiState::setPixelHue(int h)
{
  pixel_hue = (uint16_t)(((h % 360) + 360) % 360);
  mode = UI_MODE_FACES;
  face = FACE_PIXEL;
  setVariantOf(UI_MODE_FACES, FACE_PIXEL, PIXEL_CUSTOM_VARIANT);
}

uint8_t UiState::variantOf(uint8_t m, uint8_t idx) const
{
  if (idx >= MAX_ITEMS)
    return 0;
  uint8_t v = m == UI_MODE_FACES ? face_variant[idx] : effect_variant[idx];
  uint8_t n = itemVariantCount(m, idx);
  return v < n ? v : 0;
}

void UiState::setVariantOf(uint8_t m, uint8_t idx, uint8_t v)
{
  if (idx >= MAX_ITEMS)
    return;
  (m == UI_MODE_FACES ? face_variant : effect_variant)[idx] = v;
}

const char *UiState::infoName(uint8_t kind)
{
  switch (kind)
  {
  case INFO_OFF:
    return "Off";
  case INFO_DATE:
    return "Date";
  case INFO_WEEKDAY:
    return "Weekday";
  case INFO_SECONDS:
    return "Seconds";
  case INFO_CALENDAR:
    return "Calendar";
  case INFO_WEEKLIST:
    return "Week";
  default:
    return "?";
  }
}

static const uint8_t LAYOUT_ORDER[LAYOUT_NUM] = {LAYOUT_LEFT, LAYOUT_SIDES, LAYOUT_RIGHT};

uint8_t UiState::layoutAt(uint8_t pos) { return LAYOUT_ORDER[pos < LAYOUT_NUM ? pos : 0]; }

uint8_t UiState::layoutPos(uint8_t layout)
{
  for (uint8_t k = 0; k < LAYOUT_NUM; k++)
    if (LAYOUT_ORDER[k] == layout)
      return k;
  return layoutPos(LAYOUT_SIDES);
}

uint8_t UiState::layoutStep(uint8_t layout, int dir)
{
  return layoutAt((layoutPos(layout) + LAYOUT_NUM + (dir > 0 ? 1 : -1)) % LAYOUT_NUM);
}

const char *UiState::layoutName(uint8_t l)
{
  switch (l)
  {
  case LAYOUT_LEFT:
    return "Left";
  case LAYOUT_RIGHT:
    return "Right";
  default:
    return "Sides";
  }
}
