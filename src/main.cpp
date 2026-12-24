#include <Arduino.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "diag.h"
#include "ota.h"
#include "shared.h"

// Drei Tasks, klare Zuständigkeit:
//   scale  – HX711 und Gewichtslogik
//   front  – I²C: NFC-Leser und Display
//   net    – WLAN, SpoolDesk, Update, kleine Webseite
// Wiegen und Anzeige laufen weiter, egal was im Netz passiert.

Guarded<WeightSnap> gWeight;
Guarded<TagSnap> gTag;
Guarded<NetSnap> gNet;
QueueHandle_t gScaleCommands;
QueueHandle_t gScaleResults;
volatile uint32_t gNetBeat = 0;
bool gSafeMode = false;

void setup() {
  Serial.begin(115200);
  Serial.println("\nSpoolDesk-Waage");
  diag::bootCheck();
  gSafeMode = ota::bootCheck() != BootMode::Normal;
  if (gSafeMode) Serial.println("Notbetrieb: ohne NFC-Leser und Waagensensor");
  diag::step(diag::Main, 1);

  gScaleCommands = xQueueCreate(4, sizeof(ScaleCommand));
  gScaleResults = xQueueCreate(8, sizeof(ScaleResult));
  esp_task_wdt_init(60, true);  // ein blockierter I²C-Bus bremst jeden Zugriff auf rund 1 s

  if (!gSafeMode) xTaskCreatePinnedToCore(scaleTask, "scale", 6144, nullptr, 3, nullptr, 1);
  xTaskCreatePinnedToCore(frontTask, "front", 8192, nullptr, 2, nullptr, 1);
  xTaskCreatePinnedToCore(netTask, "net", 12288, nullptr, 1, nullptr, 0);
  diag::step(diag::Main, 2);
}

void loop() {
  // Letztes Netz: Hängt die Netz-Task trotz aller Zeitlimits, hilft nur ein Neustart
  delay(1000);
  const uint32_t beat = gNetBeat;
  if (beat != 0 && millis() - beat > 120000) {
    Serial.println("Netz-Task hängt, Neustart");
    ESP.restart();
  }
  ota::tick(millis());
}
