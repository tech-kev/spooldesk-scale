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
constexpr uint32_t kRefreshMs = 20000;  // Display ab und zu komplett neu, falls es eine Störung abbekommen hat

Adafruit_SSD1306 oled(128, 64, &Wire, -1, 400000, 100000);
Adafruit_PN532 nfc(PIN_PN532_IRQ, PIN_PN532_RESET, &Wire);

bool startOled() { return oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, false, false); }

bool startNfc() {
  esp_task_wdt_reset();
  diag::step(diag::Front, 10);
  if (!nfc.begin()) return false;
  diag::step(diag::Front, 11);
  if (nfc.getFirmwareVersion() == 0) return false;
  diag::step(diag::Front, 12);
  nfc.SAMConfig();
  // Ohne diese Grenze sucht der PN532 endlos weiter und jeder neue Befehl bricht den alten ab
  nfc.setPassiveActivationRetries(0x04);
  return true;
}

// Hängt ein Teilnehmer mitten in einer Übertragung, hält er SDA fest, auch über einen Neustart hinweg. Neun Takte und
// ein Stopp lösen ihn.
void startBus() {
  pinMode(PIN_SDA, INPUT_PULLUP);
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
  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  Wire.setTimeOut(60);
}

void recoverBus() {
  Wire.end();
  startBus();
}
}  // namespace

void frontTask(void*) {
  esp_task_wdt_add(nullptr);
  diag::step(diag::Front, 1);
  startBus();
  diag::step(diag::Front, 2);
  bool oledOk = startOled();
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
  uint32_t resets = 0;
  int failures = 0;

  TagTracker tracker;
  View last;
  bool drawn = false;
  uint32_t lastPoll = 0, lastHealth = 0, lastDraw = 0, lastRefresh = 0;

  for (;;) {
    esp_task_wdt_reset();
    uint32_t ms = millis();

    if (!nfcStarted && !gSafeMode) {
      const NetSnap n = gNet.get();
      if (n.wifi || n.portal || ms > kNfcLatestMs) {
        nfcStarted = true;
        nfcOk = startNfc();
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

    if (nfcStarted && ms - lastHealth >= kHealthMs) {
      lastHealth = ms;
      if (nfcOk && nfc.getFirmwareVersion() != 0) {
        failures = 0;
      } else if (!nfcOk || ++failures >= 2) {
        if (failures >= 4 || !oledOk) {
          recoverBus();
          oledOk = startOled();
          drawn = false;
        }
        ++failures;
        nfcOk = startNfc();
        diag::step(diag::Front, 5);
        ++resets;
        if (nfcOk) failures = 0;
      }
      ms = millis();
    }
    if (!nfcOk) tracker.missed(ms);

    TagSnap t;
    t.present = tracker.present();
    t.uid = tracker.uid();
    t.place = tracker.place();
    t.nfcOk = nfcOk || !nfcStarted;
    t.resets = resets;
    gTag.set(t);

    if (oledOk && ms - lastDraw >= kRedrawMs) {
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
