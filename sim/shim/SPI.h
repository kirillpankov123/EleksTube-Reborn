// Fake SPI bus: every byte goes to the ST7789 emulator of the simulator (sim_main.cpp).
#ifndef SIM_SPI_H
#define SIM_SPI_H
#include <stdint.h>
#define MSBFIRST 1
#define LSBFIRST 0
#define SPI_MODE0 0
#define SPI_MODE1 1
#define SPI_MODE2 2
#define SPI_MODE3 3

void simSpiByte(uint8_t b);

struct SPISettings
{
  SPISettings() {}
  SPISettings(uint32_t, uint8_t, uint8_t) {}
};

class SPIClass
{
public:
  void begin(int8_t = -1, int8_t = -1, int8_t = -1, int8_t = -1) {}
  void end() {}
  void beginTransaction(SPISettings) {}
  void endTransaction() {}
  void setFrequency(uint32_t) {}
  void setHwCs(bool) {}
  uint8_t transfer(uint8_t b) { simSpiByte(b); return 0; }
  uint16_t transfer16(uint16_t w) { simSpiByte(w >> 8); simSpiByte(w & 0xFF); return 0; }
  uint32_t transfer32(uint32_t w) { transfer16(w >> 16); transfer16(w & 0xFFFF); return 0; }
  void write(uint8_t b) { simSpiByte(b); }
  void write16(uint16_t w) { transfer16(w); }
  void write32(uint32_t w) { transfer32(w); }
  void writeBytes(const uint8_t *d, uint32_t n) { while (n--) simSpiByte(*d++); }
};
extern SPIClass SPI;
#endif
