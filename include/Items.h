#ifndef ITEMS_H
#define ITEMS_H

/*
 * The single registry of clock faces and effects.
 *
 * Shared by the firmware (main.cpp) and the browser simulator (sim/), so a new face or effect added here
 * appears everywhere: on the clock, in the menu, in the web remote and in the web preview.
 * To add an item: write the class, include its header in Items.cpp, add its name and a `case` below.
 */

#include "DisplayEffect.h"

extern const char *const FACE_NAMES[];
extern const char *const EFFECT_NAMES[];
extern const uint8_t NUM_FACES;
extern const uint8_t NUM_EFFECTS;
const uint8_t FACE_VFD = 2;             // index of "VFD" in FACE_NAMES (variants Cyan / Red)
const uint8_t FACE_PIXEL = 5;           // index of "Pixel" in FACE_NAMES
const uint8_t PIXEL_CUSTOM_VARIANT = 3; // its "Custom" variant (PixelFace::CUSTOM_VARIANT): hue from UiState::pixel_hue
// Does the item in this variant have an adjustable hue (the menu "Hue" item)? Only Pixel Custom.
bool itemHasHue(uint8_t mode, uint8_t idx, uint8_t variant);

// Variants (colour themes) of an item: count >= 1 (1 = no choice, the menu / remote show no variant level).
// Names are short labels (menu font, ~9 chars). A class with variants declares
//   static const char *const VARIANTS[]; static const uint8_t NUM_VARIANTS;
// and is mapped in itemVariantCount / itemVariantName (Items.cpp).
uint8_t itemVariantCount(uint8_t mode, uint8_t idx);
const char *itemVariantName(uint8_t mode, uint8_t idx, uint8_t v);
// 2-3 colours that characterise variant v (0xRRGGBB, full brightness, not night-tinted), for swatches next to the name.
// Returns the count 0..3 (0 = item without variants / v out of range). A class declares
//   static uint8_t variantSwatches(uint8_t v, uint32_t out[3]);
uint8_t itemVariantSwatches(uint8_t mode, uint8_t idx, uint8_t v, uint32_t out[3]);

// Static backlight colour (0xRRGGBB, full brightness; the master level scales it) of an item that does not paint its
// own LEDs (DisplayEffect::drivesLeds()). 0 = LEDs dark. Faces get a colour here (hue x relative strength);
// every effect paints its own LEDs. Same signature in firmware and simulator.
uint32_t itemBacklight(uint8_t mode, uint8_t idx, uint8_t variant);

// Creates (on the heap) the item `idx` of `mode` (UI_MODE_FACES / UI_MODE_EFFECTS), nullptr if unknown.
DisplayEffect *createItem(uint8_t mode, uint8_t idx);

#endif // ITEMS_H
