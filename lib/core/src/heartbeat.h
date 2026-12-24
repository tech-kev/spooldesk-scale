#pragma once
#include <cstdint>

// Lebenszeichen einer Task: beat ist ihr letzter millis()-Wert, 0 = noch nicht gestartet. Mit Vorzeichen rechnen: Ein
// Lebenszeichen aus derselben Millisekunde kann knapp vor `now` liegen (die Task setzt millis() | 1), ohne Vorzeichen
// sähe das wie 49 Tage Stillstand aus.
inline bool stalled(uint32_t now, uint32_t beat, uint32_t limitMs) {
  return beat != 0 && static_cast<int32_t>(now - beat) > static_cast<int32_t>(limitMs);
}
