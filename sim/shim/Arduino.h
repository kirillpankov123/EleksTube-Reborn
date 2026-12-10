// Minimal Arduino API for the browser simulator (Emscripten). Only what the faces, effects and TFT_eSPI use.
#ifndef SIM_ARDUINO_H
#define SIM_ARDUINO_H

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <stdarg.h>
#ifdef __cplusplus
#include <algorithm>
#include <cmath>
#include <cstdlib>
using std::abs;
using std::max;
using std::min;
#endif

#include "pgmspace.h"

typedef uint8_t byte;
typedef bool boolean;

#define HIGH 1
#define LOW 0
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define PI 3.1415926535897932384626433832795
#define HALF_PI 1.5707963267948966192313216916398
#define TWO_PI 6.283185307179586476925286766559
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105
#define constrain(amt, low, high) ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#define radians(deg) ((deg) * DEG_TO_RAD)
#define degrees(rad) ((rad) * RAD_TO_DEG)
#define sq(x) ((x) * (x))
#define bitRead(value, bit) (((value) >> (bit)) & 0x01)
#define IRAM_ATTR
#define _BV(b) (1UL << (b))

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void yield();
void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);
long random(long howbig);
long random(long howsmall, long howbig);
void randomSeed(unsigned long seed);
uint32_t esp_random();
long map(long x, long in_min, long in_max, long out_min, long out_max);
#define digitalPinToBitMask(pin) (1UL << ((pin) & 31))

#ifdef __cplusplus
extern "C" {
#endif
char *ltoa(long value, char *str, int base);
char *ultoa(unsigned long value, char *str, int base);
char *itoa(int value, char *str, int base);
#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#include "WString.h"
#include "Print.h"

class SimSerial : public Print
{
public:
  void begin(unsigned long) {}
  size_t write(uint8_t c) override;
  using Print::write;
  int printf(const char *fmt, ...);
};
extern SimSerial Serial;
#endif

#endif
