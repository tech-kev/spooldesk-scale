#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// Sucht in einem Firmware-Image, das stückweise ankommt, die Kennung "SDSCALE1;fw=<version>;".
class MarkerScanner {
 public:
  void feed(const uint8_t* data, size_t len);
  bool found() const { return !version_.empty(); }
  const std::string& version() const { return version_; }

 private:
  size_t match_ = 0;
  std::string candidate_, version_;
};

// Zerlegt "http://host[:port]" (alles nach dem Host wird ignoriert). false bei allem anderen.
bool parseHttpUrl(const std::string& url, std::string& host, uint16_t& port);
bool isHex(const std::string& s, size_t len);
