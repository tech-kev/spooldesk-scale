#include "ota.h"

#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#include <algorithm>
#include <memory>

#include "config.h"
#include "diag.h"
#include "marker.h"

// Kennung im Image: verhindert, dass eine fremde Datei als Waagen-Firmware installiert wird. bootCheck() gibt sie aus,
// sonst entfernt der Linker sie als unbenutzt (scripts/release.py prüft, dass sie da ist).
const char kFirmwareMarker[] = "SDSCALE1;fw=" FW_VERSION ";";

// Überschreibt die schwache Funktion des Arduino-Kerns: Das Image gilt erst nach confirm() als gut.
extern "C" bool verifyRollbackLater() { return true; }

namespace {
constexpr char kNs[] = "sdota";
constexpr uint32_t kConfirmMs = 10UL * 60 * 1000;
constexpr uint32_t kSettledMs = 30UL * 1000;
constexpr uint8_t kMaxTries = 3;

bool pending_ = false;
String report_;

void clearPending() {
  Preferences p;
  if (p.begin(kNs, false)) {
    p.putBool("pending", false);
    p.putUChar("tries", 0);
    p.end();
  }
  pending_ = false;
}

void rollback() {
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  esp_app_desc_t desc;
  Preferences p;
  if (p.begin(kNs, false)) {
    p.putBool("pending", false);
    p.putBool("rolled", true);
    p.end();
  }
  pending_ = false;
  if (other && esp_ota_get_partition_description(other, &desc) == ESP_OK && esp_ota_set_boot_partition(other) == ESP_OK) {
    ESP.restart();
  }
}
}  // namespace

namespace ota {

BootMode bootCheck() {
  Serial.println(kFirmwareMarker);
  Preferences p;
  if (!p.begin(kNs, false)) return BootMode::Normal;
  // Früh abgestürzte Starts selbst zählen, statt beim ersten Absturz vom Bootloader zurückgerollt zu werden: Ein
  // einzelner Aussetzer schadet dann nicht, und im Notbetrieb lässt sich die Ursache auslesen.
  uint32_t starts = p.getUInt("starts", 0);
  if (esp_reset_reason() == ESP_RST_SW) starts = 0;  // gewollter Neustart
  p.putUInt("starts", ++starts);
  esp_ota_mark_app_valid_cancel_rollback();
  const BootMode mode = bootMode(starts);
  if (mode == BootMode::Rollback) {
    p.putUInt("starts", 0);
    p.end();
    rollback();
    return BootMode::Safe;  // es gibt keine andere Firmware
  }
  const bool pend = p.getBool("pending", false);
  const String ver = p.isKey("ver") ? p.getString("ver", "") : String();
  const uint8_t tries = p.getUChar("tries", 0);
  if (p.getBool("rolled", false)) {
    report_ = "rolled_back";
    p.putBool("rolled", false);
  }
  if (!pend) {
    p.end();
    return mode;
  }
  if (ver.length() && ver != FW_VERSION) {  // Bootloader hat schon selbst zurückgerollt
    p.putBool("pending", false);
    p.end();
    report_ = "rolled_back";
    return mode;
  }
  p.putUChar("tries", tries + 1);
  p.end();
  pending_ = true;
  if (tries >= kMaxTries) rollback();
  return mode;
}

void confirm() {
  esp_ota_mark_app_valid_cancel_rollback();
  if (!pending_) return;
  clearPending();
}

void tick(uint32_t ms) {
  // Ab hier gilt der Start als gelungen
  static bool settled = false;
  if (!settled && ms > kSettledMs) {
    settled = true;
    esp_ota_mark_app_valid_cancel_rollback();
    Preferences p;
    if (p.begin(kNs, false)) {
      p.putUInt("starts", 0);
      p.end();
    }
    diag::settled();
  }
  if (pending_ && ms > kConfirmMs) rollback();
}

bool pending() { return pending_; }

String takeReport() {
  if (pending_) return "ok";  // kommt das bei SpoolDesk an, hat das Update geklappt
  const String r = report_;
  report_ = "";
  return r;
}

String activate(const String& version) {
  // Vor dem Aktivieren merken: Auch nach einem Stromausfall genau jetzt greift der Weg zurück
  markPending(version);
  if (Update.end(true)) return "";
  clearPending();
  return String("Aktivieren fehlgeschlagen: ") + Update.errorString();
}

void markPending(const String& version) {
  Preferences p;
  if (p.begin(kNs, false)) {
    p.putString("ver", version);
    p.putUChar("tries", 0);
    p.putBool("pending", true);
    p.end();
  }
}

String install(const String& url, const String& token, const String& version, uint32_t size, const String& sha256,
               const std::function<void(int)>& progress) {
  if (size < 100000 || sha256.length() != 64 || !version.length()) return "Die Angaben zum Update sind unvollständig.";
  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (!target || size > target->size) return "Die Firmware ist zu groß für die Waage.";

  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(10000);
  http.setReuse(false);
  if (!http.begin(client, url)) return "Die Update-Adresse ist ungültig.";
  http.addHeader("Authorization", "Bearer " + token);
  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    return "Der Download ist fehlgeschlagen (Code " + String(code) + ").";
  }
  if (http.getSize() != static_cast<int>(size)) {
    http.end();
    return "Die Dateigröße stimmt nicht.";
  }
  if (!Update.begin(size, U_FLASH)) {
    http.end();
    return String("Der Speicher ließ sich nicht vorbereiten: ") + Update.errorString();
  }

  constexpr size_t kChunk = 2048;
  std::unique_ptr<uint8_t[]> buf(new uint8_t[kChunk]);
  MarkerScanner scan;
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts_ret(&sha, 0);

  uint32_t done = 0, lastData = millis();
  int lastPct = -1;
  String error;
  WiFiClient* stream = http.getStreamPtr();
  while (done < size) {
    const size_t want = std::min<size_t>(kChunk, size - done);
    const int avail = stream->available();
    if (avail <= 0) {
      if (millis() - lastData > 15000 || !client.connected()) {
        error = "Die Verbindung ist beim Download abgerissen.";
        break;
      }
      delay(5);
      continue;
    }
    const int n = stream->read(buf.get(), std::min<size_t>(want, avail));
    if (n <= 0) continue;
    lastData = millis();
    mbedtls_sha256_update_ret(&sha, buf.get(), n);
    scan.feed(buf.get(), n);
    if (Update.write(buf.get(), n) != static_cast<size_t>(n)) {
      error = String("Schreiben fehlgeschlagen: ") + Update.errorString();
      break;
    }
    done += n;
    const int pct = static_cast<int>(static_cast<uint64_t>(done) * 100 / size);
    if (pct != lastPct) {
      lastPct = pct;
      progress(pct);
    }
  }
  http.end();
  uint8_t digest[32];
  mbedtls_sha256_finish_ret(&sha, digest);
  mbedtls_sha256_free(&sha);

  if (!error.length()) {
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    if (!sha256.equalsIgnoreCase(hex)) error = "Die Prüfsumme stimmt nicht, das Update wurde verworfen.";
    else if (scan.version() != version.c_str()) error = "Die Datei ist keine passende Waagen-Firmware.";
  }
  if (error.length()) {
    Update.abort();
    return error;
  }
  return activate(version);
}

}  // namespace ota
