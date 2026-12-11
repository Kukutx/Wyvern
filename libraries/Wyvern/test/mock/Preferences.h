#pragma once
// 模拟 ESP32 的 Preferences（NVS）：按键名存字节块。
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

namespace mock {
inline std::map<std::string, std::vector<uint8_t> >& nvs() {
  static std::map<std::string, std::vector<uint8_t> > m;
  return m;
}
inline int& nvsWrites() {
  static int n = 0;
  return n;
}
inline void resetNvs() {
  nvs().clear();
  nvsWrites() = 0;
}
}  // namespace mock

class Preferences {
 public:
  bool begin(const char* name, bool readOnly = false) {
    ns_ = name;
    (void)readOnly;
    return true;
  }
  size_t getBytesLength(const char* key) {
    auto it = mock::nvs().find(ns_ + "/" + key);
    return it == mock::nvs().end() ? 0 : it->second.size();
  }
  size_t getBytes(const char* key, void* buf, size_t len) {
    auto it = mock::nvs().find(ns_ + "/" + key);
    if (it == mock::nvs().end() || it->second.size() > len) return 0;
    memcpy(buf, it->second.data(), it->second.size());
    return it->second.size();
  }
  size_t putBytes(const char* key, const void* buf, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(buf);
    mock::nvs()[ns_ + "/" + key] = std::vector<uint8_t>(p, p + len);
    mock::nvsWrites()++;
    return len;
  }
  bool remove(const char* key) { return mock::nvs().erase(ns_ + "/" + key) > 0; }

 private:
  std::string ns_;
};
