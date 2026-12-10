// Tiny Arduino String: enough for TFT_eSPI's String overloads.
#ifndef SIM_WSTRING_H
#define SIM_WSTRING_H
#include <string>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

class String
{
public:
  String(const char *s = "") : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  explicit String(char c) : s_(1, c) {}
  explicit String(int v) : s_(std::to_string(v)) {}
  explicit String(unsigned int v) : s_(std::to_string(v)) {}
  explicit String(long v) : s_(std::to_string(v)) {}
  explicit String(unsigned long v) : s_(std::to_string(v)) {}
  explicit String(double v, unsigned char decimals = 2)
  {
    char b[48];
    snprintf(b, sizeof(b), "%.*f", decimals, v);
    s_ = b;
  }
  const char *c_str() const { return s_.c_str(); }
  unsigned int length() const { return (unsigned int)s_.size(); }
  void toCharArray(char *buf, unsigned int size, unsigned int index = 0) const
  {
    if (!size)
      return;
    strncpy(buf, s_.c_str() + (index < s_.size() ? index : s_.size()), size - 1);
    buf[size - 1] = 0;
  }
  void getBytes(unsigned char *buf, unsigned int size, unsigned int index = 0) const { toCharArray((char *)buf, size, index); }
  char charAt(unsigned int i) const { return i < s_.size() ? s_[i] : 0; }
  char operator[](unsigned int i) const { return charAt(i); }
  String &operator+=(const String &o) { s_ += o.s_; return *this; }
  String &operator+=(const char *o) { s_ += o; return *this; }
  String &operator+=(char c) { s_ += c; return *this; }
  friend String operator+(const String &a, const String &b) { return String(a.s_ + b.s_); }
  bool operator==(const String &o) const { return s_ == o.s_; }
  bool operator==(const char *o) const { return s_ == o; }
  int indexOf(char c) const { auto p = s_.find(c); return p == std::string::npos ? -1 : (int)p; }
  String substring(unsigned int a, unsigned int b) const { return String(s_.substr(a, b - a)); }
  String substring(unsigned int a) const { return String(s_.substr(a)); }
  long toInt() const { return atol(s_.c_str()); }

private:
  std::string s_;
};
#endif
