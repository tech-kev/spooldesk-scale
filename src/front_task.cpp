// Front-Task: einziger Besitzer des I²C-Busses, also von NFC-Leser UND Display. Dadurch können sich Lesen und
// Anzeigen nicht gegenseitig stören, ganz ohne Sperren.
#include <Adafruit_PN532.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "diag.h"
#include "screen.h"
#include "shared.h"
#include "tag_tracker.h"
#include "view.h"

namespace {
constexpr uint32_t kPollIdleMs = 150;
constexpr uint32_t kPollTagMs = 250;
constexpr uint32_t kHealthMs = 5000;
constexpr uint32_t kRedrawMs = 80;
constexpr uint32_t kNfcLatestMs = 15000;  // so lange wartet der NFC-Leser höchstens auf das WLAN
constexpr uint32_t kNfcAfterWifiMs = 3000;  // erst steht die Anzeige (z. B. der Kopplungscode), dann kommt der NFC-Leser
constexpr int kNfcMaxBlocks = 2;  // so oft darf der NFC-Leser den Bus blockieren, dann bleibt er bis zum Neustart aus
constexpr uint32_t kRefreshMs = 20000;  // Display ab und zu komplett neu, falls es eine Störung abbekommen hat

Adafruit_SSD1306 oled(128, 64, &Wire, -1, 400000, 100000);
Adafruit_PN532 nfc(PIN_PN532_IRQ, PIN_PN532_RESET, &Wire);

bool startOled() { return oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, false, false); }

// Display und NFC-Leser teilen sich den Bus. In Ruhe sind beide Leitungen high. Hält ein Teilnehmer eine davon fest,
// dauert jeder Zugriff rund eine Sekunde, deshalb vorher nachsehen.
bool busIdle() {
  for (int i = 0; i < 50; ++i) {
    if (digitalRead(PIN_SDA) == HIGH && digitalRead(PIN_SCL) == HIGH) return true;
    delay(1);
  }
  return false;
}

std::string nfcLog;

// Merkt sich je Schritt Dauer und Zustand der Leitungen. false = Bus blockiert
bool note(uint8_t step, const char* what, uint32_t since, bool ok) {
  diag::step(diag::Front, step);
  char b[64];
  snprintf(b, sizeof(b), "%s=%d %ums sda%d scl%d; ", what, ok, static_cast<unsigned>(millis() - since),
           digitalRead(PIN_SDA), digitalRead(PIN_SCL));
  if (nfcLog.size() < 600) nfcLog += b;
  esp_task_wdt_reset();
  return busIdle();
}

// Ablauf und Pause wie bei FilaMan: Direkt nach dem Aufwecken verträgt der PN532 keinen weiteren Befehl.
bool startNfc() {
  uint32_t t = millis();
  diag::step(diag::Front, 10);
  const bool begun = nfc.begin();
  if (!note(11, "begin", t, begun) || !begun) return false;
  delay(1000);
  if (!note(12, "pause", t, true)) return false;
  t = millis();
  const uint32_t version = nfc.getFirmwareVersion();
  if (!note(13, "version", t, version != 0) || version == 0) return false;
  t = millis();
  const bool sam = nfc.SAMConfig();
  return note(14, "sam", t, sam);
}

void startBus() {
  pinMode(PIN_SDA, INPUT_PULLUP);
  pinMode(PIN_SCL, INPUT_PULLUP);
  delay(2);
  // Hängt ein Teilnehmer mitten in einer Übertragung, hält er SDA fest, auch über einen Neustart hinweg. Neun Takte
  // und ein Stopp lösen ihn.
  if (digitalRead(PIN_SDA) == LOW && digitalRead(PIN_SCL) == HIGH) {
    pinMode(PIN_SCL, OUTPUT_OPEN_DRAIN);
    for (int i = 0; i < 9; ++i) {
      digitalWrite(PIN_SCL, LOW);
      delayMicroseconds(6);
      digitalWrite(PIN_SCL, HIGH);
      delayMicroseconds(6);
    }
    pinMode(PIN_SDA, OUTPUT_OPEN_DRAIN);
    digitalWrite(PIN_SDA, LOW);
    delayMicroseconds(6);
    digitalWrite(PIN_SDA, HIGH);
    delayMicroseconds(6);
  }
  Wire.begin(PIN_SDA, PIN_SCL, 100000);
}

// Hält der PN532 den Takt fest, hilft nur sein Reset-Eingang (falls angeschlossen) oder Strom weg
void recoverBus() {
  Wire.end();
  digitalWrite(PIN_PN532_RESET, LOW);
  delay(20);
  digitalWrite(PIN_PN532_RESET, HIGH);
  delay(50);
  startBus();
}
}  // namespace

void frontTask(void*) {
  esp_task_wdt_add(nullptr);
  diag::step(diag::Front, 1);
  startBus();
  diag::step(diag::Front, 2);
  bool oledOk = busIdle() && startOled();
  diag::step(diag::Front, 3);
  const std::string crash = diag::crashed() ? diag::resetReason() : "";
  if (oledOk) {
    ViewInput boot;
    boot.safeMode = gSafeMode;
    boot.crash = crash;
    drawView(oled, buildView(boot));
    oled.display();
  }
  diag::step(diag::Front, 4);
  // Wie bei FilaMan erst nach dem WLAN: Beide ziehen beim Start viel Strom, zusammen kann das zu viel sein
  bool nfcStarted = false;
  bool nfcOk = false;
  uint32_t resets = 0, wifiSince = 0, lastRecover = 0;
  int blocks = 0;
  int failures = 0;

  TagTracker tracker;
  View last;
  bool drawn = false;
  uint32_t lastPoll = 0, lastHealth = 0, lastDraw = 0, lastRefresh = 0;

  for (;;) {
    esp_task_wdt_reset();
    uint32_t ms = millis();

    if (!busIdle()) {
      // Nichts anfassen, sonst steht hier alles. Wiegen, WLAN und SpoolDesk laufen in den anderen Tasks weiter.
      if (nfcOk || oledOk) {
        if (nfcStarted) ++blocks;
        note(20, "blockiert", ms, false);
        lastRecover = ms - kHealthMs;
      }
      nfcOk = oledOk = false;
    }
    if (!oledOk && ms - lastRecover >= kHealthMs) {
      recoverBus();
      if (busIdle()) {
        note(21, "frei", ms, true);
        oledOk = startOled();
        drawn = false;
        lastHealth = millis();
      }
      lastRecover = ms = millis();
    }

    if (!nfcStarted && !gSafeMode && oledOk) {
      const NetSnap n = gNet.get();
      if ((n.wifi || n.portal) && !wifiSince) wifiSince = ms;
      if ((wifiSince && ms - wifiSince > kNfcAfterWifiMs) || ms > kNfcLatestMs) {
        nfcStarted = true;
        nfcOk = startNfc();
        if (!busIdle()) {
          ++blocks;
          oledOk = false;
          lastRecover = millis() - kHealthMs;
        }
        diag::step(diag::Front, 5);
        lastHealth = ms = millis();
      }
    }

    if (nfcOk && ms - lastPoll >= (tracker.present() ? kPollTagMs : kPollIdleMs)) {
      // Der Treiber kopiert so viele Bytes, wie das Längenfeld der Antwort behauptet (bei Störungen bis 255).
      static uint8_t uid[256];
      uint8_t len = 0;
      const bool hit = nfc.readPassiveTargetID(PN532_MIFARE_ISO14443A, uid, &len, 250);
      ms = millis();
      lastPoll = ms;
      if (hit && TagTracker::usable(uid, len)) tracker.seen(ms, uid, len);
      else tracker.missed(ms);
      if (hit) lastHealth = ms;  // Leser lebt offensichtlich
    }

    if (nfcStarted && oledOk && blocks < kNfcMaxBlocks && ms - lastHealth >= kHealthMs) {
      lastHealth = ms;
      if (nfcOk && nfc.getFirmwareVersion() != 0) {
        failures = 0;
      } else if (!nfcOk || ++failures >= 2) {
        if (failures >= 4) {
          recoverBus();
          oledOk = startOled();
          drawn = false;
        }
        ++failures;
        nfcOk = startNfc();
        diag::step(diag::Front, 5);
        ++resets;
        if (!busIdle()) {
          ++blocks;
          nfcOk = oledOk = false;
          lastRecover = millis() - kHealthMs;
        }
        if (nfcOk) failures = 0;
      }
      ms = millis();
    }
    if (!nfcOk) tracker.missed(ms);

    TagSnap t;
    t.present = tracker.present();
    t.uid = tracker.uid();
    t.place = tracker.place();
    t.nfcOk = nfcStarted ? nfcOk : oledOk;  // vor dem NFC-Start zählt nur, ob der Bus frei ist
    t.resets = resets;
    t.log = nfcLog;
    gTag.set(t);

    if (oledOk && ms - lastDraw >= kRedrawMs && busIdle()) {
      lastDraw = ms;
      const WeightSnap w = gWeight.get();
      const NetSnap n = gNet.get();
      ViewInput in;
      in.shown = w.shown;
      in.ready = w.ready;
      in.stable = w.stable;
      in.scaleFault = w.fault;
      in.calibrated = w.calibrated;
      in.taring = w.busy;
      in.tag = t.present;
      in.place = t.place;
      in.nfcOk = t.nfcOk;
      in.wifi = n.wifi;
      in.server = n.server;
      in.paired = n.paired;
      in.portal = n.portal;
      in.portalName = PORTAL_NAME;
      in.ip = n.ip;
      in.code = n.code;
      in.otaPct = n.otaPct;
      in.notice = n.notice;
      in.show = n.show;
      in.prompt = n.prompt;
      in.measured = n.measured;
      in.safeMode = gSafeMode;
      in.crash = crash;
      const View v = buildView(in);
      if (!drawn || !(v == last) || ms - lastRefresh >= kRefreshMs) {
        drawView(oled, v);
        oled.display();
        last = v;
        drawn = true;
        lastRefresh = ms;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
