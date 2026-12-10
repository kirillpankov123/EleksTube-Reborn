// In-memory Preferences for the simulator: namespaces live as long as the module (sim_nvs_clear wipes them), so the
// UiState save/load round trip can be tested. begin(ns, readOnly) fails for a namespace never written, like on the ESP32.
#ifndef SIM_PREFERENCES_H
#define SIM_PREFERENCES_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>
class Preferences
{
  typedef std::map<std::string, std::vector<uint8_t>> Ns;
  static std::map<std::string, Ns> &store()
  {
    static std::map<std::string, Ns> s;
    return s;
  }
  Ns *ns_ = nullptr;
  bool ro_ = true;
  template <typename T> T get(const char *k, T d)
  {
    if (!ns_)
      return d;
    auto it = ns_->find(k);
    if (it == ns_->end() || it->second.size() != sizeof(T))
      return d;
    T v;
    memcpy(&v, it->second.data(), sizeof(T));
    return v;
  }
  size_t put(const char *k, const void *p, size_t n)
  {
    if (!ns_ || ro_)
      return 0;
    (*ns_)[k].assign((const uint8_t *)p, (const uint8_t *)p + n);
    return n;
  }

public:
  static void simClear() { store().clear(); }
  bool begin(const char *name, bool readOnly = false)
  {
    auto it = store().find(name);
    if (it == store().end())
    {
      if (readOnly)
        return false;
      it = store().emplace(name, Ns()).first;
    }
    ns_ = &it->second;
    ro_ = readOnly;
    return true;
  }
  void end() { ns_ = nullptr; }
  uint8_t getUChar(const char *k, uint8_t d = 0) { return get<uint8_t>(k, d); }
  bool getBool(const char *k, bool d = false) { return get<uint8_t>(k, d ? 1 : 0) != 0; }
  uint16_t getUShort(const char *k, uint16_t d = 0) { return get<uint16_t>(k, d); }
  size_t putUChar(const char *k, uint8_t v) { return put(k, &v, 1); }
  size_t putUShort(const char *k, uint16_t v) { return put(k, &v, 2); }
  size_t putBool(const char *k, bool v)
  {
    uint8_t b = v ? 1 : 0;
    return put(k, &b, 1);
  }
  size_t getBytesLength(const char *k)
  {
    if (!ns_)
      return 0;
    auto it = ns_->find(k);
    return it == ns_->end() ? 0 : it->second.size();
  }
  size_t getBytes(const char *k, void *buf, size_t n)
  {
    if (!ns_)
      return 0;
    auto it = ns_->find(k);
    if (it == ns_->end() || it->second.size() > n)
      return 0;
    memcpy(buf, it->second.data(), it->second.size());
    return it->second.size();
  }
  size_t putBytes(const char *k, const void *p, size_t n) { return put(k, p, n); }
};
#endif
