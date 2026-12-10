#ifndef SIM_PRINT_H
#define SIM_PRINT_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "WString.h"

#define DEC 10
#define HEX 16

class Print
{
public:
  virtual ~Print() {}
  virtual size_t write(uint8_t) = 0;
  virtual size_t write(const uint8_t *buf, size_t n)
  {
    size_t k = 0;
    while (n--)
      k += write(*buf++);
    return k;
  }
  size_t write(const char *s) { return s ? write((const uint8_t *)s, strlen(s)) : 0; }
  size_t print(const char *s) { return write(s); }
  size_t print(const String &s) { return write(s.c_str()); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(long v, int base = DEC) { char b[24]; snprintf(b, sizeof(b), base == HEX ? "%lx" : "%ld", v); return write(b); }
  size_t print(int v, int base = DEC) { return print((long)v, base); }
  size_t print(unsigned long v, int base = DEC) { char b[24]; snprintf(b, sizeof(b), base == HEX ? "%lx" : "%lu", v); return write(b); }
  size_t print(unsigned int v, int base = DEC) { return print((unsigned long)v, base); }
  size_t print(double v, int digits = 2) { char b[48]; snprintf(b, sizeof(b), "%.*f", digits, v); return write(b); }
  size_t println() { return write("\n"); }
  template <typename T> size_t println(T v) { size_t n = print(v); return n + println(); }
};
#endif
