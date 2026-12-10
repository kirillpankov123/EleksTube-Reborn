#include "FrameSprite.h"

TFT_eSprite *frameSprite(TFT_eSPI *tft)
{
  static TFT_eSprite *frame = nullptr;
  if (frame == nullptr && tft != nullptr)
  {
    frame = new TFT_eSprite(tft);
    frame->setColorDepth(16);
    if (frame->createSprite(135, 240) == nullptr)
    {
      frame->setColorDepth(8); // not enough contiguous RAM: half the memory with 8 bit colours
      frame->createSprite(135, 240);
    }
  }
  return frame;
}
