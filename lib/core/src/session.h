#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

constexpr int kProtocolVersion = 1;

struct DeviceInfo {
  std::string id, fw, reset, ip, ota;
  uint32_t boot = 0;
};

struct DeviceStatus {
  uint32_t uptimeS = 0, heap = 0, nfcResets = 0, scaleErrors = 0;
  int rssi = 0;
  bool nfcOk = false, scaleOk = false, calibrated = false, autoZero = true;
};

struct Command {
  enum class Kind : uint8_t { Tare, CalZero, CalWeight, AutoZero, Ota, Reboot };
  Kind kind;
  std::string id;
  float grams = 0;
  bool on = false;
  std::string version, path, sha256;
  uint32_t size = 0;
};

// Text von SpoolDesk zum aufliegenden Tag bzw. eine Aufforderung
struct Shown {
  std::string kind, title, l1, l2;
  bool active = false;
  uint32_t place = 0;
  uint32_t untilMs = 0;
};

// Protokoll Version 1 (docs/PROTOKOLL.md). Kennt weder WLAN noch Hardware; läuft nur in der Netz-Task.
class Session {
 public:
  using Send = std::function<bool(const std::string&)>;
  using OnCommand = std::function<void(const Command&)>;

  Session(Send send, OnCommand onCommand) : send_(std::move(send)), onCommand_(std::move(onCommand)) {}

  void setInfo(const DeviceInfo& info) { info_ = info; }
  void setStatus(const DeviceStatus& s) { status_ = s; }

  void connected(uint32_t ms);
  void disconnected();
  void text(uint32_t ms, const char* data, size_t len);

  void tagPlaced(uint32_t ms, uint32_t place, const std::string& uid);
  void tagGone(uint32_t ms, uint32_t place);
  void weight(uint32_t ms, int grams, bool stable);
  void tick(uint32_t ms);

  void result(const std::string& id, bool ok, const std::string& err = "");
  void otaProgress(int pct);

  bool online() const { return online_; }
  size_t pendingMeasures() const { return outbox_.size(); }
  bool measuredThisPlace() const { return measured_; }
  // Für die Anzeige; leer, wenn nichts (mehr) gilt
  Shown show(uint32_t ms) const;
  Shown prompt(uint32_t ms) const;

 private:
  struct Measure {
    std::string id, uid;
    uint32_t place, createdMs, sentMs;
    int grams;
    bool sent;
  };

  void sendHello();
  void sendTag();
  void sendStatus(uint32_t ms);
  int health() const;
  void sendMeasure(uint32_t ms, Measure& m);
  void checkMeasure(uint32_t ms);
  void queueMeasure(uint32_t ms);

  Send send_;
  OnCommand onCommand_;
  DeviceInfo info_;
  DeviceStatus status_;
  bool socket_ = false, online_ = false;
  int sentHealth_ = 0;

  bool tag_ = false;
  std::string uid_;
  uint32_t place_ = 0, placedMs_ = 0;

  int grams_ = 0;
  bool stable_ = false;
  uint32_t stableSince_ = 0;
  bool weightKnown_ = false;
  int sentGrams_ = 0;
  bool sentStable_ = false, weightSent_ = false;
  uint32_t weightSentMs_ = 0, statusSentMs_ = 0;

  bool measured_ = false;
  int measuredGrams_ = 0;
  uint32_t measureNo_ = 0, measuresHere_ = 0;
  std::vector<Measure> outbox_;

  Shown show_, prompt_;
};
