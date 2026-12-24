#pragma once
#include <Arduino.h>

// Dauerhafte Einstellungen (NVS). Kalibrierwert und WLAN-Zugang liegen an derselben Stelle wie bei FilaMan und
// bleiben beim Umstieg erhalten.
namespace store {
struct Scale {
  float factor = 430.0f;
  bool calibrated = false;
  int32_t offset = 0;
  bool autoZero = true;
};
Scale loadScale();
void saveFactor(float factor);
void saveOffset(int32_t offset);
void saveAutoZero(bool on);

struct Server {
  String url, token;
};
Server loadServer();
bool saveServer(const Server& s);

uint32_t nextBoot();  // zählt jeden Start, macht Mess-IDs eindeutig
}  // namespace store
