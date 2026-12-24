#include "tag_tracker.h"

#include <cstdio>

std::string TagTracker::format(const uint8_t* uid, size_t len) {
  std::string out;
  char part[4];
  for (size_t i = 0; i < len; ++i) {
    std::snprintf(part, sizeof(part), "%x", uid[i]);  // bewusst ohne führende Null, siehe docs/PROTOKOLL.md
    if (i) out += ':';
    out += part;
  }
  return out;
}

bool TagTracker::usable(const uint8_t* uid, size_t len) {
  if (len != 4 && len != 7 && len != 10) return false;
  if (len == 4 && uid[0] == 0x08) return false;  // zufällige UID (Handys, Bankkarten): bei jedem Auflegen anders
  return true;
}

TagTracker::Event TagTracker::seen(uint32_t ms, const uint8_t* uid, size_t len) {
  if (!usable(uid, len)) return missed(ms);
  const std::string id = format(uid, len);
  if (present_ && id == uid_) {
    lastSeen_ = ms;
    misses_ = 0;
    other_.clear();
    return Event::None;
  }
  // Jeder neue Tag muss zweimal gleich gelesen werden: Der Treiber erkennt gestörte Antworten nicht zuverlässig
  if (other_ != id) {
    other_ = id;
    return Event::None;
  }
  present_ = true;
  uid_ = id;
  other_.clear();
  lastSeen_ = ms;
  misses_ = 0;
  ++place_;
  return Event::Placed;
}

TagTracker::Event TagTracker::missed(uint32_t ms) {
  if (!present_) return Event::None;
  ++misses_;
  if (misses_ < kGoneMisses || ms - lastSeen_ < kGoneMs) return Event::None;
  present_ = false;
  uid_.clear();
  other_.clear();
  return Event::Gone;
}
