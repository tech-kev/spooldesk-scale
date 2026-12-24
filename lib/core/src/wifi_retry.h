#pragma once
#include <cstdint>

// Abstand bis zum nächsten eigenen Verbindungsversuch, solange das WLAN fehlt. attempt = eigene Versuche seit dem
// Verlust. Nach einem Stromausfall lehnt der Router die erste Anmeldung oft ab (Grund 202), und der Arduino-Kern
// versucht es dann nur einmal selbst. Erst kurz, dann länger, damit ein langsamer DHCP-Server nicht jedes Mal
// unterbrochen wird.
inline uint32_t rejoinDelayMs(uint32_t attempt) {
  return attempt >= 4 ? 60000 : 5000u << attempt;  // 5, 10, 20, 40, dann 60 s
}
