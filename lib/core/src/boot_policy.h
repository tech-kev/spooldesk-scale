#pragma once
#include <cstdint>

// Was tun, wenn die Firmware schon beim Start abstürzt? starts = Starts in Folge, die keine 30 Sekunden hielten,
// der aktuelle mitgezählt.
enum class BootMode : uint8_t {
  Normal,
  Safe,      // nur Anzeige, WLAN und Update, ohne NFC-Leser und Waagensensor
  Rollback,  // zurück zur vorherigen Firmware
};

inline BootMode bootMode(uint32_t starts) {
  if (starts <= 2) return BootMode::Normal;
  if (starts <= 5) return BootMode::Safe;
  return BootMode::Rollback;
}
