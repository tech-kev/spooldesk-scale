// Front-Task: einziger Besitzer des I²C-Busses, also von NFC-Leser UND Display. Dadurch können sich Lesen und
// Anzeigen nicht gegenseitig stören, ganz ohne Sperren.
#include <Adafruit_PN532.h>
#include <Adafruit_SSD1306.h>
#include <Wire.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "diag.h"
#include "pn532_link.h"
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
constexpr uint8_t kNfcRetries = 4;  // Suchversuche je Abfrage, ohne Tag rund 40 ms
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

// Jeder Befehl an den PN532 läuft hierüber, siehe pn532_link.h: nie ein Befehl auf eine ungelesene Antwort
pn532::Gate gate;
uint8_t frame[64];  // größer als jede Antwort, die die Waage anfordert. Zu viel lesen schadet nicht.

bool nfcReady() {
  if (Wire.requestFrom(static_cast<uint8_t>(PN532_I2C_ADDRESS), static_cast<uint8_t>(1)) != 1) return false;
  return Wire.read() == PN532_I2C_READY;
}

size_t nfcRead() {
  const size_t n = Wire.requestFrom(static_cast<uint8_t>(PN532_I2C_ADDRESS), static_cast<uint8_t>(sizeof(frame)));
  for (size_t i = 0; i < n; ++i) frame[i] = Wire.read();
  return n;
}

// false = der PN532 liefert ständig neue Rahmen, dann besser keinen Befehl schicken
bool nfcSettle() {
  const uint32_t start = millis();
  while (millis() - start < 2 * pn532::Gate::kBusyMs) {
    switch (gate.next(millis(), nfcReady())) {
      case pn532::Gate::Action::Send:
        return true;
      case pn532::Gate::Action::Drain: {
        const size_t n = nfcRead();
        const bool ack = pn532::isAck(frame, n);
        gate.drained(ack, millis());
        if (nfcLog.size() < 600) nfcLog += ack ? "drain ack; " : "drain; ";
        break;
      }
      case pn532::Gate::Action::Wait:
        delay(5);
        break;
    }
  }
  return false;
}

// Schickt einen Befehl und liest die Antwort ganz nach frame. Liefert die gelesene Länge, 0 = keine Antwort
size_t nfcCommand(uint8_t* cmd, uint8_t len, uint16_t timeout = 100) {
  if (!nfcSettle()) return 0;
  gate.sent(millis());
  if (!nfc.sendCommandCheckAck(cmd, len, timeout)) return 0;
  const size_t n = nfcRead();
  gate.answered();
  return n;
}

bool nfcVersion() {
  uint8_t cmd[] = {PN532_COMMAND_GETFIRMWAREVERSION};
  const uint8_t* data = nullptr;
  size_t len = 0;
  return pn532::payload(frame, nfcCommand(cmd, sizeof(cmd)), cmd[0], data, len) && len == 4;
}

bool nfcCall(uint8_t* cmd, uint8_t len) {
  const uint8_t* data = nullptr;
  size_t n = 0;
  return pn532::payload(frame, nfcCommand(cmd, len), cmd[0], data, n);
}

// Sucht einmal nach einem Tag. Mit begrenzten Versuchen antwortet der PN532 immer, bevor die Waage aufgibt, und
// sucht nicht unbemerkt weiter. -1 = keine Antwort, 0 = kein Tag, 1 = Tag
int nfcPoll(uint8_t* uid, size_t& len) {
  uint8_t cmd[] = {PN532_COMMAND_INLISTPASSIVETARGET, 1, PN532_MIFARE_ISO14443A};
  const size_t n = nfcCommand(cmd, sizeof(cmd), 250);
  if (!n) return -1;
  if (pn532::targetUid(frame, n, uid, len)) return 1;
  const uint8_t* data = nullptr;
  size_t l = 0;
  return pn532::payload(frame, n, cmd[0], data, l) ? 0 : -1;
}

// Pause nach dem Aufwecken wie bei FilaMan: Sie steckt in nfcSettle(), denn ob begin() die Antwort auf SAMConfig
// gelesen hat, verrät es nicht.
bool startNfc() {
  uint32_t t = millis();
  diag::step(diag::Front, 10);
  // Der PN532 lief über einen Neustart des ESP32 hinweg weiter, von vorher kann noch eine Antwort bereitliegen
  bool ok = nfcSettle();
  if (ok) {
    gate.sent(millis());
    ok = nfc.begin();
  }
  if (!note(11, "begin", t, ok) || !ok) return false;
  t = millis();
  ok = nfcVersion();
  if (!note(13, "version", t, ok) || !ok) return false;
  t = millis();
  uint8_t sam[] = {PN532_COMMAND_SAMCONFIGURATION, 0x01, 0x14, 0x01};
  ok = nfcCall(sam, sizeof(sam));
  if (!note(14, "sam", t, ok) || !ok) return false;
  t = millis();
  uint8_t retries[] = {PN532_COMMAND_RFCONFIGURATION, 5, 0xFF, 0x01, kNfcRetries};
  ok = nfcCall(retries, sizeof(retries));
  return note(15, "retries", t, ok) && ok;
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

// Hält der PN532 den Takt fest, hilft nur sein Reset-Eingang oder Strom weg. Auf der Waage ist der Reset-Eingang nicht
// angeschlossen, das Umschalten schadet aber nicht.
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
      uint8_t uid[10];
      size_t len = 0;
      const int hit = nfcPoll(uid, len);
      ms = millis();
      lastPoll = ms;
      if (hit == 1 && TagTracker::usable(uid, len)) tracker.seen(ms, uid, len);
      else tracker.missed(ms);
      if (hit >= 0) lastHealth = ms;  // Leser antwortet
    }

    if (nfcStarted && oledOk && blocks < kNfcMaxBlocks && ms - lastHealth >= kHealthMs) {
      lastHealth = ms;
      if (nfcOk && nfcVersion()) {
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
