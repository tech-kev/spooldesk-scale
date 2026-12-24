#pragma once
#include <Arduino.h>

#include <functional>

#include "boot_policy.h"

// Updates mit Prüfung und automatischem Zurück zur alten Version (docs/PROTOKOLL.md, Abschnitt Update).
namespace ota {
BootMode bootCheck();         // ganz am Anfang von setup(), nach diag::bootCheck()
void confirm();               // neue Firmware läuft: nicht mehr zurückrollen
void tick(uint32_t ms);       // rollt nach 10 Minuten ohne Bestätigung zurück
bool pending();
String takeReport();          // "", "ok" oder "rolled_back" für das nächste hello

// Lädt, prüft und aktiviert. Leerer Rückgabewert = Erfolg, danach neu starten.
String install(const String& url, const String& token, const String& version, uint32_t size, const String& sha256,
               const std::function<void(int)>& progress);
void markPending(const String& version);
String activate(const String& version);  // schließt ein geschriebenes Image ab, leer = Erfolg
}  // namespace ota
