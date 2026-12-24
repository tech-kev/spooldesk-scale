#include "pn532_link.h"

#include <cstring>

namespace pn532 {

bool payload(const uint8_t* raw, size_t n, uint8_t command, const uint8_t*& data, size_t& len) {
  static const uint8_t kStart[] = {0x01, 0x00, 0x00, 0xff};
  if (n < 9 || memcmp(raw, kStart, sizeof(kStart)) != 0) return false;
  const uint8_t frameLen = raw[4];
  if (static_cast<uint8_t>(frameLen + raw[5]) != 0 || frameLen < 2) return false;
  if (n < 7u + frameLen) return false;  // Rahmen samt DCS muss ganz da sein
  if (raw[6] != 0xd5 || raw[7] != static_cast<uint8_t>(command + 1)) return false;
  uint8_t sum = 0;
  for (size_t i = 6; i < 7u + frameLen; ++i) sum += raw[i];  // TFI bis DCS ergibt 0
  if (sum != 0) return false;
  data = raw + 8;
  len = frameLen - 2;
  return true;
}

bool isAck(const uint8_t* raw, size_t n) {
  static const uint8_t kAck[] = {0x01, 0x00, 0x00, 0xff, 0x00, 0xff, 0x00};
  return n >= sizeof(kAck) && memcmp(raw, kAck, sizeof(kAck)) == 0;
}

bool targetUid(const uint8_t* raw, size_t n, uint8_t* uid, size_t& uidLen) {
  const uint8_t* d = nullptr;
  size_t len = 0;
  // Daten: Anzahl, Nummer, SENS_RES (2), SEL_RES, UID-Länge, UID
  if (!payload(raw, n, 0x4a, d, len) || len < 6 || d[0] != 1) return false;
  const size_t l = d[5];
  if (l == 0 || l > 10 || len < 6 + l) return false;
  memcpy(uid, d + 6, l);
  uidLen = l;
  return true;
}

Gate::Action Gate::next(uint32_t ms, bool ready) const {
  if (ready) return Action::Drain;
  if (open_ && ms - since_ < kBusyMs) return Action::Wait;
  return Action::Send;
}

void Gate::sent(uint32_t ms) {
  open_ = true;
  since_ = ms;
}

void Gate::drained(bool ack, uint32_t ms) {
  // Nach dem ACK kommt die eigentliche Antwort noch
  open_ = ack;
  since_ = ms;
}

}  // namespace pn532
