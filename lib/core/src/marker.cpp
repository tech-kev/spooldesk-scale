#include "marker.h"

#include <cctype>

namespace {
constexpr char kPrefix[] = "SDSCALE1;fw=";
constexpr size_t kPrefixLen = sizeof(kPrefix) - 1;
constexpr size_t kMaxVersion = 24;
}  // namespace

void MarkerScanner::feed(const uint8_t* data, size_t len) {
  for (size_t i = 0; i < len && version_.empty(); ++i) {
    const char c = static_cast<char>(data[i]);
    if (match_ == kPrefixLen) {
      if (c == ';' && !candidate_.empty()) {
        version_ = candidate_;
        return;
      }
      if ((std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-') && candidate_.size() < kMaxVersion) {
        candidate_ += c;
        continue;
      }
      match_ = 0;
      candidate_.clear();
    }
    // Das erste Zeichen kommt im Rest der Kennung an Position 1 vor ("SDS"), sonst reicht ein Neustart bei 0
    if (c == kPrefix[match_]) ++match_;
    else if (match_ == 3 && c == 'D') match_ = 2;
    else match_ = c == kPrefix[0] ? 1 : 0;
  }
}

bool parseHttpUrl(const std::string& url, std::string& host, uint16_t& port) {
  constexpr char kScheme[] = "http://";
  if (url.size() > 128 || url.compare(0, sizeof(kScheme) - 1, kScheme) != 0) return false;
  std::string rest = url.substr(sizeof(kScheme) - 1);
  rest = rest.substr(0, rest.find('/'));
  const size_t colon = rest.find(':');
  host = rest.substr(0, colon);
  port = 80;
  if (host.empty()) return false;
  for (char c : host) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') return false;
  }
  if (colon != std::string::npos) {
    const std::string p = rest.substr(colon + 1);
    if (p.empty() || p.size() > 5) return false;
    long n = 0;
    for (char c : p) {
      if (!std::isdigit(static_cast<unsigned char>(c))) return false;
      n = n * 10 + (c - '0');
    }
    if (n < 1 || n > 65535) return false;
    port = static_cast<uint16_t>(n);
  }
  return true;
}

bool isHex(const std::string& s, size_t len) {
  if (s.size() != len) return false;
  for (char c : s) {
    if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}
