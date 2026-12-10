#ifndef DMA_BANDS_H
#define DMA_BANDS_H

/*
 * Band pipeline for the six tubes (one SPI bus, 74HC595 chip select).
 *
 * The effect renders a whole tube into the shared 135 x 240 frame (FrameSprite), then pushes it band by band
 * (BAND rows) with DMA while it already renders the NEXT tube into the same memory, top to bottom: a band of the
 * next tube is only written after the DMA of the same rows of the previous tube is over (Job::pump).
 * Rules this relies on:
 *  - the chip select (74HC595) is set to the tube BEFORE Job::begin() and stays until Job::finish(): never switch
 *    the screen while a DMA is in flight (finish() waits first);
 *  - the pixels in the buffer are already in panel byte order (as in the sprite), they are sent as they are;
 *  - a band starts at an even row, so the DMA source is 4-byte aligned;
 *  - nothing else may use the SPI bus between begin() and finish().
 * The simulator has no DMA: the same calls push synchronously, the picture is identical.
 */

#include "TFTs.h"

namespace dmab
{
const int BAND = 16; // rows per DMA transfer (4320 bytes)

inline bool ready(TFT_eSPI *t)
{
#ifdef PR1_SIMULATOR
  (void)t;
  return false;
#else
  static bool tried = false;
  if (!tried)
  {
    tried = true;
    if (!t->DMA_Enabled)
      t->initDMA();
  }
  return t->DMA_Enabled;
#endif
}

struct Job
{
  TFT_eSPI *t = nullptr;
  const uint16_t *buf = nullptr;
  int w = 0, y = 0, end = 0;
  bool dma = false;
  bool swap = false;

  // Start pushing rows [top, end) of buf (one tube; its chip select is already set). top must be even.
  void begin(TFT_eSPI *t_, const uint16_t *buf_, int w_, int top, int end_)
  {
    t = t_; buf = buf_; w = w_; y = top; end = end_;
    dma = ready(t);
    swap = t->getSwapBytes();
    t->setSwapBytes(false);
    t->startWrite();
#ifndef PR1_SIMULATOR
    if (dma && end > top)
      t->setAddrWindow(0, top, w, end - top); // one window, the bands are chained into it
#endif
  }
  // Queue the next band: with DMA this returns as soon as it is queued (blocks only when 3 are in the air).
  void issue()
  {
    if (y >= end) return;
    int y1 = (y / BAND + 1) * BAND;
    if (y1 > end) y1 = end;
#ifndef PR1_SIMULATOR
    if (dma)
      t->pushPixelsDMAq(buf + y * w, (uint32_t)(y1 - y) * w);
    else
#endif
      t->pushImage(0, y, w, y1 - y, (uint16_t *)(buf + y * w));
    y = y1;
  }
  void waitPending(int keep)
  {
#ifndef PR1_SIMULATOR
    if (dma) t->dmaWaitPending((uint8_t)keep);
#else
    (void)keep;
#endif
  }
  // Before the caller overwrites rows [.., r) of the buffer (r is a multiple of BAND): they are pushed and out of the
  // DMA; two more bands (rows >= r) are queued and keep running while the caller renders.
  void pump(int r)
  {
    while (y < end && y < r + 2 * BAND) issue();
    waitPending(y > r ? (y - r + BAND - 1) / BAND : 0);
  }
  // Push everything that is left and wait for the end. The chip select may be switched afterwards.
  void finish()
  {
    while (y < end) issue();
    waitPending(0);
  }
  void endWrite()
  {
    t->endWrite();
    t->setSwapBytes(swap);
  }
};
} // namespace dmab

#endif // DMA_BANDS_H
