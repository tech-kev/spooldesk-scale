#pragma once
#include <Arduino.h>

// Absturzdiagnose: Jede Task merkt sich ihren letzten Schritt im RTC-Speicher, der einen Neustart übersteht. Beim
// nächsten Start entsteht daraus ein Bericht (NVS, zu sehen unter /info).
namespace diag {
enum Task : uint8_t { Main, Scale, Front, Net, kTasks };
void step(Task task, uint8_t step);
void bootCheck();         // ganz am Anfang von setup(), vor allen step()-Aufrufen
bool crashed();           // letzter Lauf endete mit Absturz, Watchdog oder Unterspannung
const char* resetReason();
String report();          // erster Absturz der letzten Serie, leer = keiner bekannt
void settled();           // Start gelungen, der nächste Absturz beginnt eine neue Serie
}  // namespace diag
