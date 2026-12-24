#include "session.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdlib>

namespace {
constexpr int kMinGrams = 5;                 // darunter liegt nur ein loser Tag auf
constexpr uint32_t kSettleMs = 800;          // so lange nach dem Auflegen mindestens warten
constexpr uint32_t kFirstStableMs = 300;     // stabil heißt schon ca. 1 s ruhig, das hier ist ein kleiner Puffer
constexpr uint32_t kAgainStableMs = 2000;    // spätere Korrektur nur, wenn es wirklich ruhig bleibt
constexpr int kAgainDelta = 2;
constexpr uint32_t kMaxPerPlace = 6;
constexpr uint32_t kResendMs = 3000;
constexpr uint32_t kKeepMs = 30UL * 60 * 1000;
constexpr size_t kOutboxMax = 16;
constexpr uint32_t kWeightEveryMs = 250;
constexpr uint32_t kStatusEveryMs = 15000;

std::string dump(const JsonDocument& doc) {
  std::string out;
  serializeJson(doc, out);
  return out;
}

std::string str(JsonVariantConst v) { return v.is<const char*>() ? std::string(v.as<const char*>()) : std::string(); }
}  // namespace

void Session::connected(uint32_t ms) {
  socket_ = true;
  online_ = false;
  weightSent_ = false;
  statusSentMs_ = ms;
  for (auto& m : outbox_) m.sent = false;
  sendHello();
}

void Session::disconnected() {
  socket_ = online_ = false;
  show_.active = prompt_.active = false;
}

void Session::sendHello() {
  JsonDocument d;
  d["t"] = "hello";
  d["v"] = kProtocolVersion;
  d["id"] = info_.id;
  d["fw"] = info_.fw;
  d["boot"] = info_.boot;
  d["reset"] = info_.reset;
  d["ip"] = info_.ip;
  d["rssi"] = status_.rssi;
  d["nfc"] = status_.nfcOk;
  d["scale"] = status_.scaleOk;
  d["cal"] = status_.calibrated;
  d["auto_zero"] = status_.autoZero;
  d["ota"] = info_.ota;
  sentHealth_ = health();
  send_(dump(d));
}

void Session::sendTag() {
  JsonDocument d;
  d["t"] = "tag";
  d["uid"] = uid_;
  d["place"] = place_;
  send_(dump(d));
}

int Session::health() const {
  return (status_.nfcOk ? 1 : 0) | (status_.scaleOk ? 2 : 0) | (status_.calibrated ? 4 : 0) | (status_.autoZero ? 8 : 0);
}

void Session::sendStatus(uint32_t ms) {
  statusSentMs_ = ms;
  sentHealth_ = health();
  JsonDocument d;
  d["t"] = "status";
  d["up"] = status_.uptimeS;
  d["heap"] = status_.heap;
  d["rssi"] = status_.rssi;
  d["nfc"] = status_.nfcOk;
  d["nfc_resets"] = status_.nfcResets;
  d["scale"] = status_.scaleOk;
  d["scale_errors"] = status_.scaleErrors;
  d["cal"] = status_.calibrated;
  d["auto_zero"] = status_.autoZero;
  send_(dump(d));
}

void Session::text(uint32_t ms, const char* data, size_t len) {
  JsonDocument d;
  if (deserializeJson(d, data, len) || !d.is<JsonObject>()) return;
  const std::string t = str(d["t"]);

  if (t == "welcome") {
    online_ = true;
    if (tag_) sendTag();
    tick(ms);
  } else if (t == "ack") {
    const std::string id = str(d["id"]);
    outbox_.erase(std::remove_if(outbox_.begin(), outbox_.end(), [&](const Measure& m) { return m.id == id; }),
                  outbox_.end());
  } else if (t == "show") {
    if (!tag_ || d["place"].as<uint32_t>() != place_) return;  // Tag ist schon weg oder ein anderer
    show_ = Shown{str(d["kind"]), str(d["title"]), str(d["l1"]), str(d["l2"]), true, place_, 0};
  } else if (t == "prompt") {
    const uint32_t ttl = std::min<uint32_t>(d["ttl"].as<uint32_t>(), 600);
    prompt_ = Shown{"prompt", str(d["title"]), str(d["l1"]), str(d["l2"]), ttl > 0, 0, ms + ttl * 1000};
  } else if (t == "cmd") {
    const std::string name = str(d["name"]);
    Command c{};
    c.id = str(d["id"]);
    if (c.id.empty()) return;
    if (name == "tare") c.kind = Command::Kind::Tare;
    else if (name == "cal_zero") c.kind = Command::Kind::CalZero;
    else if (name == "cal_weight") {
      c.kind = Command::Kind::CalWeight;
      c.grams = d["g"].as<float>();
    } else if (name == "auto_zero") {
      c.kind = Command::Kind::AutoZero;
      c.on = d["on"].as<bool>();
    } else if (name == "reboot") c.kind = Command::Kind::Reboot;
    else if (name == "ota") {
      c.kind = Command::Kind::Ota;
      c.version = str(d["version"]);
      c.path = str(d["path"]);
      c.sha256 = str(d["sha256"]);
      c.size = d["size"].as<uint32_t>();
    } else if (name == "measure") {
      if (!tag_) return result(c.id, false, "Es liegt kein Tag auf der Waage.");
      measured_ = false;
      measuresHere_ = 0;
      result(c.id, true);
      return checkMeasure(ms);
    } else {
      return result(c.id, false, "Diese Firmware kennt den Befehl nicht. Bitte die Waage aktualisieren.");
    }
    onCommand_(c);
  }
}

void Session::result(const std::string& id, bool ok, const std::string& err) {
  if (!socket_) return;
  JsonDocument d;
  d["t"] = "result";
  d["id"] = id;
  d["ok"] = ok;
  if (!ok) d["err"] = err;
  send_(dump(d));
}

void Session::otaProgress(int pct) {
  if (!socket_) return;
  JsonDocument d;
  d["t"] = "ota";
  d["pct"] = pct;
  send_(dump(d));
}

void Session::tagPlaced(uint32_t ms, uint32_t place, const std::string& uid) {
  if (tag_ && place == place_) return;
  if (tag_) tagGone(ms, place_);
  tag_ = true;
  uid_ = uid;
  place_ = place;
  placedMs_ = ms;
  measured_ = false;
  measuresHere_ = 0;
  show_.active = false;
  if (online_) sendTag();
}

void Session::tagGone(uint32_t, uint32_t place) {
  if (!tag_ || place != place_) return;
  tag_ = false;
  show_.active = false;
  if (!online_) return;
  JsonDocument d;
  d["t"] = "tag_gone";
  d["place"] = place;
  send_(dump(d));
}

void Session::weight(uint32_t ms, int grams, bool stable) {
  if (stable && (!stable_ || !weightKnown_)) stableSince_ = ms;
  grams_ = grams;
  stable_ = stable;
  weightKnown_ = true;
}

void Session::queueMeasure(uint32_t ms) {
  measured_ = true;
  measuredGrams_ = grams_;
  ++measuresHere_;
  // Je Tag zählt nur die letzte Messung
  outbox_.erase(std::remove_if(outbox_.begin(), outbox_.end(), [&](const Measure& m) { return m.uid == uid_; }),
                outbox_.end());
  if (outbox_.size() >= kOutboxMax) outbox_.erase(outbox_.begin());
  const std::string id = std::to_string(info_.boot) + "-" + std::to_string(++measureNo_);
  outbox_.push_back(Measure{id, uid_, place_, ms, 0, grams_, false});
}

void Session::checkMeasure(uint32_t ms) {
  if (!tag_ || !weightKnown_ || !stable_ || !status_.calibrated || grams_ < kMinGrams) return;
  if (ms - placedMs_ < kSettleMs) return;
  const uint32_t quiet = ms - stableSince_;
  if (!measured_) {
    if (quiet >= kFirstStableMs) queueMeasure(ms);
  } else if (std::abs(grams_ - measuredGrams_) >= kAgainDelta && quiet >= kAgainStableMs &&
             measuresHere_ < kMaxPerPlace) {
    queueMeasure(ms);
  }
}

void Session::sendMeasure(uint32_t ms, Measure& m) {
  JsonDocument d;
  d["t"] = "measure";
  d["id"] = m.id;
  d["place"] = m.place;
  d["uid"] = m.uid;
  d["g"] = m.grams;
  d["age"] = (ms - m.createdMs) / 1000;
  if (send_(dump(d))) {
    m.sent = true;
    m.sentMs = ms;
  }
}

void Session::tick(uint32_t ms) {
  checkMeasure(ms);
  outbox_.erase(std::remove_if(outbox_.begin(), outbox_.end(),
                               [&](const Measure& m) { return ms - m.createdMs > kKeepMs; }),
                outbox_.end());
  if (prompt_.active && static_cast<int32_t>(ms - prompt_.untilMs) >= 0) prompt_.active = false;
  if (!online_) return;

  if (weightKnown_ && (!weightSent_ || ((grams_ != sentGrams_ || stable_ != sentStable_) &&
                                        ms - weightSentMs_ >= kWeightEveryMs))) {
    JsonDocument d;
    d["t"] = "weight";
    d["g"] = grams_;
    d["stable"] = stable_;
    if (send_(dump(d))) {
      weightSent_ = true;
      sentGrams_ = grams_;
      sentStable_ = stable_;
      weightSentMs_ = ms;
    }
  }
  for (auto& m : outbox_) {
    if (!m.sent || ms - m.sentMs >= kResendMs) sendMeasure(ms, m);
  }
  // Störungen und ihr Ende sofort melden, sonst zeigt SpoolDesk bis zu 15 s einen alten Zustand
  if (ms - statusSentMs_ >= kStatusEveryMs || health() != sentHealth_) sendStatus(ms);
}

Shown Session::show(uint32_t) const { return show_.active ? show_ : Shown{}; }

Shown Session::prompt(uint32_t ms) const {
  return prompt_.active && static_cast<int32_t>(ms - prompt_.untilMs) < 0 ? prompt_ : Shown{};
}
