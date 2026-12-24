#include "store.h"

#include <Preferences.h>

#include <cmath>

namespace {
constexpr char kScale[] = "scale";      // von FilaMan übernommen
constexpr char kOwn[] = "spooldesk";
}  // namespace

namespace store {

Scale loadScale() {
  Scale s;
  Preferences p;
  if (p.begin(kScale, true)) {
    if (p.isKey("cal_value")) {
      const float f = p.getFloat("cal_value", 0);
      if (std::isfinite(f) && std::fabs(f) > 0.01f) {
        s.factor = f;
        s.calibrated = true;
      }
    }
    p.end();
  }
  if (p.begin(kOwn, true)) {
    s.offset = p.getInt("offset", 0);
    s.autoZero = p.getBool("auto_zero", true);
    p.end();
  }
  return s;
}

void saveFactor(float factor) {
  Preferences p;
  if (p.begin(kScale, false)) {
    p.putFloat("cal_value", factor);
    p.end();
  }
}

void saveOffset(int32_t offset) {
  Preferences p;
  if (p.begin(kOwn, false)) {
    p.putInt("offset", offset);
    p.end();
  }
}

void saveAutoZero(bool on) {
  Preferences p;
  if (p.begin(kOwn, false)) {
    p.putBool("auto_zero", on);
    p.end();
  }
}

Server loadServer() {
  Server s;
  Preferences p;
  if (p.begin(kOwn, true)) {
    if (p.isKey("url")) s.url = p.getString("url", "");
    if (p.isKey("token")) s.token = p.getString("token", "");
    p.end();
  }
  return s;
}

bool saveServer(const Server& s) {
  Preferences p;
  if (!p.begin(kOwn, false)) return false;
  const bool ok = p.putString("url", s.url) == s.url.length() && p.putString("token", s.token) == s.token.length();
  p.end();
  return ok;
}

uint32_t nextBoot() {
  Preferences p;
  if (!p.begin(kOwn, false)) return 0;
  const uint32_t n = p.getUInt("boot", 0) + 1;
  p.putUInt("boot", n);
  p.end();
  return n;
}

}  // namespace store
