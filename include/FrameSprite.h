#ifndef FRAME_SPRITE_H
#define FRAME_SPRITE_H

/*
 * One 135 x 240 off-screen frame for whoever draws the tubes right now: a clock face or the menu (never both:
 * the face is stopped while the menu is open). Allocated once, on the first call, and never freed.
 *
 * Why: freeing and re-allocating 65 KB on every face switch worked until TLS (~40 KB) and the diagnostic web
 * server joined the heap; then the freed hole got fragmented and the sprite silently fell back to 8 bit colours
 * (measured 16.11.2026: largest free block 63.5 KB < 64.8 KB). Call it early in setup() to take the block first.
 */

#include "TFT_eSPI.h"

TFT_eSprite *frameSprite(TFT_eSPI *tft);

#endif // FRAME_SPRITE_H
