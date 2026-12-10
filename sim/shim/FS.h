// No file system in the simulator: just enough types for TFT_eSPI (smooth fonts) and TFTs.h to compile.
#ifndef SIM_FS_H
#define SIM_FS_H
#include <stdint.h>
#include <stddef.h>
#include "WString.h"
namespace fs
{
enum SeekMode { SeekSet = 0, SeekCur = 1, SeekEnd = 2 };
class File
{
public:
  operator bool() const { return false; }
  size_t read(uint8_t *, size_t) { return 0; }
  int read() { return -1; }
  bool seek(uint32_t, SeekMode = SeekSet) { return false; }
  size_t position() const { return 0; }
  size_t size() const { return 0; }
  int available() { return 0; }
  void close() {}
  const char *name() const { return ""; }
};
class FS
{
public:
  File open(const char *, const char * = "r") { return File(); }
  File open(const String &, const char * = "r") { return File(); }
  bool exists(const char *) { return false; }
  bool exists(const String &) { return false; }
  bool begin(bool = false, const char * = "", uint8_t = 5, const char * = "") { return false; }
};
}
#endif
