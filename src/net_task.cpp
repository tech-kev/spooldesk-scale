// Netz-Task: WLAN, Verbindung zu SpoolDesk, kleine Webseite, Updates. Darf blockieren, ohne dass Wiegen oder
// Anzeige etwas davon merken.
#include <ArduinoJson.h>
#include <Update.h>
#include <WebServer.h>
#include <WebSocketsClient.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_system.h>
#include <esp_wifi.h>

#include <memory>

#include "config.h"
#include "diag.h"
#include "marker.h"
#include "ota.h"
#include "page.h"
#include "session.h"
#include "shared.h"
#include "store.h"
#include "wifi_retry.h"

namespace {
constexpr uint32_t kPortalAfterMs = 120000;     // so lange nach dem Start auf das bekannte WLAN warten
constexpr uint32_t kPortalSeconds = 180;
constexpr uint32_t kGiveUpMs = 35UL * 60000;    // länger als Messungen aufgehoben werden
constexpr uint32_t kOfflineCodeMs = 30000;
constexpr uint32_t kCodeMs = 120000;
constexpr int kCodeTries = 5;

// Der WebServer des Arduino-Kerns bedient nur eine Verbindung zur Zeit und wartet bis zu 5 s, wenn ein Client sich
// verbindet, aber nichts schickt (Browser öffnen gern solche Verbindungen auf Vorrat). Wartet schon der nächste, ist
// nach kurzer Zeit Schluss.
class PoliteWebServer : public WebServer {
 public:
  using WebServer::WebServer;
  void poll() {
    handleClient();
    if (_currentStatus == HC_WAIT_READ && millis() - _statusChange > kSilentMs && !_currentClient.available() &&
        _server.hasClient()) {
      _currentClient = WiFiClient();
      _currentStatus = HC_NONE;
    }
  }

 private:
  static constexpr uint32_t kSilentMs = 300;
};

PoliteWebServer web(80);
WebSocketsClient ws;
store::Server server;
String deviceId;

bool wsStarted = false;
bool otaBusy = false;
Command otaJob;
bool otaWanted = false;
uint32_t restartAt = 0;  // 0 = kein Neustart geplant
NetSnap snap;

String code;
int codeTries = 0;
uint32_t codeUntil = 0;
uint32_t lastOnline = 0;

void newCode() {
  char buf[7];
  snprintf(buf, sizeof(buf), "%06u", static_cast<unsigned>(esp_random() % 1000000));
  code = buf;
  codeTries = 0;
}

void scheduleRestart(uint32_t inMs) {
  restartAt = millis() + inMs;
  if (!restartAt) restartAt = 1;
}

void onCommand(const Command& c);
Session session([](const std::string& s) { return ws.sendTXT(s.c_str(), s.size()); }, onCommand);

void onCommand(const Command& c) {
  ScaleCommand s{};
  strlcpy(s.id, c.id.c_str(), sizeof(s.id));
  if (c.id.size() >= sizeof(s.id)) return session.result(c.id, false, "Die Befehlsnummer ist zu lang.");
  switch (c.kind) {
    case Command::Kind::Tare:
    case Command::Kind::CalZero: s.kind = ScaleCommand::Kind::Tare; break;
    case Command::Kind::CalWeight:
      s.kind = ScaleCommand::Kind::CalWeight;
      s.grams = c.grams;
      break;
    case Command::Kind::AutoZero:
      s.kind = ScaleCommand::Kind::AutoZero;
      s.on = c.on;
      break;
    case Command::Kind::Reboot:
      session.result(c.id, true);
      snap.notice = "Neustart";
      return scheduleRestart(800);
    case Command::Kind::Ota:
      if (otaBusy || otaWanted) return session.result(c.id, false, "Es läuft schon ein Update.");
      if (c.path.rfind("/device/firmware/", 0) != 0) return session.result(c.id, false, "Der Update-Pfad ist ungültig.");
      otaJob = c;
      otaWanted = true;
      return;
  }
  if (xQueueSend(gScaleCommands, &s, 0) != pdTRUE) session.result(c.id, false, "Die Waage ist gerade beschäftigt.");
}

// --- SpoolDesk ---------------------------------------------------------------------------------------------------

DeviceInfo info;

void startSocket() {
  if (wsStarted) ws.disconnect();
  wsStarted = false;
  std::string host;
  uint16_t port;
  if (!server.token.length() || !parseHttpUrl(server.url.c_str(), host, port)) return;
  ws.begin(host.c_str(), port, "/device/ws", "");
  const String auth = "Authorization: Bearer " + server.token;
  ws.setExtraHeaders(auth.c_str());
  ws.setReconnectInterval(3000);
  ws.enableHeartbeat(15000, 5000, 2);
  wsStarted = true;
}

void onSocket(WStype_t type, uint8_t* payload, size_t len) {
  const uint32_t ms = millis();
  if (type == WStype_CONNECTED) {
    info.ip = WiFi.localIP().toString().c_str();
    if (info.ota.empty()) info.ota = ota::takeReport().c_str();
    session.setInfo(info);
    session.connected(ms);
  } else if (type == WStype_DISCONNECTED) {
    session.disconnected();
  } else if (type == WStype_TEXT) {
    const bool before = session.online();
    session.text(ms, reinterpret_cast<const char*>(payload), len);
    if (!before && session.online()) {
      ota::confirm();
      info.ota.clear();
      codeUntil = 0;
    }
  }
}

void feedSession(uint32_t ms) {
  static uint32_t place = 0;
  const TagSnap t = gTag.get();
  const WeightSnap w = gWeight.get();
  DeviceStatus s;
  s.uptimeS = ms / 1000;
  s.heap = ESP.getFreeHeap();
  s.rssi = WiFi.RSSI();
  s.nfcOk = t.nfcOk;
  s.nfcResets = t.resets;
  s.scaleOk = w.ready && !w.fault;
  s.scaleErrors = w.badSamples;
  s.calibrated = w.calibrated;
  s.autoZero = w.autoZero;
  session.setStatus(s);
  if (w.ready && !w.fault) session.weight(ms, w.shown, w.stable);
  if (t.present) session.tagPlaced(ms, place = t.place, t.uid);
  else session.tagGone(ms, place);
  ScaleResult r;
  while (xQueueReceive(gScaleResults, &r, 0) == pdTRUE) session.result(r.id, r.ok, r.err);
  session.tick(ms);
}

void runOta() {
  otaWanted = false;
  otaBusy = true;
  snap.otaPct = 0;
  gNet.set(snap);
  std::string host;
  uint16_t port = 80;
  parseHttpUrl(server.url.c_str(), host, port);
  const String url = String("http://") + host.c_str() + ":" + port + otaJob.path.c_str();
  const String err = ota::install(url, server.token, otaJob.version.c_str(), otaJob.size, otaJob.sha256.c_str(),
                                  [](int pct) {
                                    gNetBeat = millis();
                                    snap.otaPct = pct;
                                    gNet.set(snap);
                                    if (pct % 2 == 0) session.otaProgress(pct);
                                    ws.loop();  // Pings von SpoolDesk weiter beantworten
                                  });
  session.result(otaJob.id, !err.length(), err.c_str());
  otaBusy = false;
  snap.otaPct = -1;
  if (!err.length()) {
    snap.notice = "Neustart";
    scheduleRestart(800);
  }
}

// --- Webseite der Waage --------------------------------------------------------------------------------------------

void reply(int status, const JsonDocument& d) {
  String out;
  serializeJson(d, out);
  web.send(status, "application/json", out);
}

void fail(int status, const char* text) {
  JsonDocument d;
  d["ok"] = false;
  d["err"] = text;
  reply(status, d);
}

// Nur gültig, solange der Code auf dem Display steht
bool checkCode(const String& given) {
  if (!snap.code.empty() && given == code) {
    codeTries = 0;
    return true;
  }
  delay(300);
  if (++codeTries >= kCodeTries) newCode();
  return false;
}

void handleInfo() {
  JsonDocument d;
  const WeightSnap w = gWeight.get();
  const TagSnap t = gTag.get();
  d["ok"] = true;
  d["id"] = deviceId;
  d["fw"] = FW_VERSION;
  d["protocol"] = kProtocolVersion;
  d["paired"] = server.token.length() > 0;
  d["online"] = session.online();
  d["server"] = server.url;
  d["g"] = w.shown;
  d["scale"] = w.ready && !w.fault;
  d["cal"] = w.calibrated;
  d["nfc"] = t.nfcOk;
  d["rssi"] = WiFi.RSSI();
  d["up"] = millis() / 1000;
  d["reset"] = diag::resetReason();
  d["crash"] = diag::report();
  d["safe"] = gSafeMode;
  d["heap"] = ESP.getFreeHeap();
  d["heap_min"] = ESP.getMinFreeHeap();
  d["raw_bad"] = w.badSamples;
  d["nfc_resets"] = t.resets;
  d["nfc_log"] = t.log;
  d["tag"] = t.present ? t.uid : "";
  d["place"] = t.place;
  reply(200, d);
}

void handleCode() {
  codeUntil = millis() + kCodeMs;
  if (!codeUntil) codeUntil = 1;
  JsonDocument d;
  d["ok"] = true;
  reply(200, d);
}

void handlePair() {
  JsonDocument in;
  if (deserializeJson(in, web.arg("plain"))) return fail(400, "Die Anfrage ist ungültig.");
  if (!checkCode(in["code"] | "")) return fail(403, "Der Code stimmt nicht.");
  store::Server s;
  s.url = in["url"] | "";
  s.token = in["token"] | "";
  std::string host;
  uint16_t port;
  if (!parseHttpUrl(s.url.c_str(), host, port)) return fail(400, "Die Adresse muss mit http:// beginnen.");
  if (!isHex(s.token.c_str(), 64)) return fail(400, "Der Schlüssel ist ungültig.");
  if (!store::saveServer(s)) return fail(500, "Speichern fehlgeschlagen.");
  server = s;
  newCode();
  codeUntil = 0;
  lastOnline = millis();
  JsonDocument d;
  d["ok"] = true;
  d["id"] = deviceId;
  d["fw"] = FW_VERSION;
  reply(200, d);
  startSocket();
}

struct Upload {
  bool allowed = false;
  String error;
  MarkerScanner scan;
};
std::unique_ptr<Upload> up;

void handleUploadData() {
  HTTPUpload& u = web.upload();
  gNetBeat = millis();
  if (u.status == UPLOAD_FILE_START) {
    up.reset(new Upload);
    up->allowed = checkCode(web.arg("code"));
    if (!up->allowed) up->error = "Der Code stimmt nicht.";
    else if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) up->error = Update.errorString();
    snap.otaPct = up->error.length() ? -1 : 0;
  } else if (!up || up->error.length()) {
    return;
  } else if (u.status == UPLOAD_FILE_WRITE) {
    up->scan.feed(u.buf, u.currentSize);
    if (Update.write(u.buf, u.currentSize) != u.currentSize) up->error = Update.errorString();
    snap.otaPct = static_cast<int>(min<size_t>(99, u.totalSize / 13000));  // Größe ist vorab unbekannt
  } else if (u.status == UPLOAD_FILE_END) {
    if (!up->scan.found()) up->error = "Die Datei ist keine Waagen-Firmware.";
    else up->error = ota::activate(up->scan.version().c_str());
  } else {
    up->error = "Der Upload wurde abgebrochen.";
  }
  if (up->error.length()) {
    if (Update.isRunning()) Update.abort();
    snap.otaPct = -1;
  }
  gNet.set(snap);
}

void handleUploadDone() {
  snap.otaPct = -1;
  if (!up) return fail(400, "Es kam keine Datei an.");
  const String err = up->error;
  const bool allowed = up->allowed;
  up.reset();
  if (err.length()) return fail(allowed ? 400 : 403, err.c_str());
  JsonDocument d;
  d["ok"] = true;
  reply(200, d);
  snap.notice = "Neustart";
  scheduleRestart(1000);
}

void startWeb() {
  web.on("/", HTTP_GET, [] { web.send_P(200, "text/html; charset=utf-8", kPage); });
  web.on("/info", HTTP_GET, handleInfo);
  web.on("/code", HTTP_POST, handleCode);
  web.on("/pair", HTTP_POST, handlePair);
  web.on("/update", HTTP_POST, handleUploadDone, handleUploadData);
  web.onNotFound([] { fail(404, "Nicht gefunden."); });
  web.begin();
}

// --- WLAN ----------------------------------------------------------------------------------------------------------

bool haveCredentials() {
  wifi_config_t c{};
  return esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK && c.sta.ssid[0] != 0;
}

// Kommt nie zurück: Danach startet die Waage immer sauber neu
[[noreturn]] void runPortal() {
  web.stop();
  snap.portal = true;
  snap.wifi = snap.server = false;
  gNet.set(snap);
  WiFiManager wm;
  wm.setDebugOutput(false);
  wm.setTitle("SpoolDesk-Waage");
  wm.setConfigPortalBlocking(false);
  wm.setConfigPortalTimeout(kPortalSeconds);
  wm.setAPClientCheck(true);  // nicht abbrechen, während jemand gerade das Passwort eintippt
  std::vector<const char*> menu = {"wifi", "exit"};
  wm.setMenu(menu);
  wm.startConfigPortal(PORTAL_NAME);
  while (!wm.process() && wm.getConfigPortalActive()) {
    gNetBeat = millis();
    delay(5);
  }
  snap.portal = false;
  snap.notice = "Neustart";
  gNet.set(snap);
  delay(1000);
  ESP.restart();
  for (;;) delay(1000);
}

void watchWifi(uint32_t ms) {
  static bool ever = false;
  static uint32_t lostSince = 0, lastJoin = 0, tries = 0;
  if (WiFi.status() == WL_CONNECTED) {
    ever = true;
    lostSince = 0;
    tries = 0;
    return;
  }
  if (!lostSince) lostSince = lastJoin = ms ? ms : 1;
  const uint32_t gone = ms - lostSince;
  if (!ever && gone > kPortalAfterMs) runPortal();
  if (gone > kGiveUpMs) ESP.restart();
  if (ms - lastJoin > rejoinDelayMs(tries)) {
    ++tries;
    lastJoin = ms;
    WiFi.disconnect();
    WiFi.begin();
  }
}

void updateSnap(uint32_t ms) {
  snap.wifi = WiFi.status() == WL_CONNECTED;
  snap.server = session.online();
  snap.paired = server.token.length() > 0;
  snap.measured = session.measuredThisPlace();
  snap.ip = snap.wifi ? WiFi.localIP().toString().c_str() : "";
  if (snap.server) lastOnline = ms;
  if (codeUntil && static_cast<int32_t>(ms - codeUntil) >= 0) {
    codeUntil = 0;
    newCode();
  }
  const bool showCode = snap.wifi && (codeUntil || !snap.paired || ms - lastOnline > kOfflineCodeMs);
  snap.code = showCode ? code.c_str() : "";
  snap.show = session.show(ms);
  snap.prompt = session.prompt(ms);
  gNet.set(snap);
}
}  // namespace

void netTask(void*) {
  gNetBeat = millis() | 1;
  diag::step(diag::Net, 1);
  server = store::loadServer();
  const uint32_t boot = store::nextBoot();

  delay(300);  // Display ist fertig aufgebaut, bevor das Funkmodul Strom zieht
  diag::step(diag::Net, 2);
  WiFi.setHostname("spooldesk-waage");
  WiFi.mode(WIFI_STA);
  diag::step(diag::Net, 3);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false);
  deviceId = WiFi.macAddress();
  deviceId.replace(":", "");
  deviceId.toLowerCase();
  newCode();
  if (!haveCredentials()) runPortal();
  WiFi.begin();
  diag::step(diag::Net, 4);

  info.id = deviceId.c_str();
  info.fw = FW_VERSION;
  info.reset = diag::resetReason();
  info.boot = boot;
  ws.onEvent(onSocket);
  bool started = false;

  for (;;) {
    const uint32_t ms = millis();
    gNetBeat = ms | 1;
    watchWifi(ms);
    if (WiFi.status() == WL_CONNECTED) {
      if (!started) {
        started = true;
        lastOnline = ms;
        diag::step(diag::Net, 5);
        startWeb();
        diag::step(diag::Net, 6);
        startSocket();
        diag::step(diag::Net, 7);
      }
      web.poll();
      if (wsStarted) ws.loop();
    } else if (session.online()) {
      ws.disconnect();
    }
    feedSession(millis());
    if (otaWanted) runOta();
    updateSnap(millis());
    if (restartAt && static_cast<int32_t>(millis() - restartAt) >= 0) {
      ws.disconnect();
      delay(100);
      ESP.restart();
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
