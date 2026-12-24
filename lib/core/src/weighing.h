#pragma once
#include <cstdint>

// Gewichtslogik ohne Hardware: Ausreißerfilter, Stabilitätserkennung, Tarieren, Kalibrieren, Nullpunkt-Nachführung.
// Bekommt Rohwerte des HX711 und die aktuelle Zeit, läuft komplett in der Wiege-Task.
class Weighing {
 public:
  enum class Job : uint8_t { None, Tare, Calibrate };
  enum class Outcome : uint8_t { None, Busy, Ok, Unsteady, TooLight, NoSensor };

  // savedOffset: Nullpunkt vom letzten Mal (0 = unbekannt). Liegt beim Einschalten schon etwas auf, gilt er weiter.
  void begin(float factor, bool calibrated, int32_t savedOffset, bool autoZero);
  void addSample(uint32_t ms, int32_t raw, bool tagPresent);
  void tick(uint32_t ms);  // auch ohne neue Werte aufrufen (Zeitüberschreitungen)

  bool startTare(uint32_t ms);
  bool startCalibration(uint32_t ms, float grams);
  Outcome takeOutcome();  // liefert ein fertiges Ergebnis genau einmal
  bool busy() const { return job_ != Job::None; }

  bool ready() const { return zeroed_; }
  bool fault(uint32_t ms) const;
  bool stable() const { return stable_; }
  uint32_t stableSince() const { return stableSince_; }
  float grams() const { return grams_; }
  int shown() const { return shown_; }  // ganze Gramm mit Hysterese, darf negativ sein
  float factor() const { return factor_; }
  bool calibrated() const { return calibrated_; }
  int32_t offset() const { return static_cast<int32_t>(offset_); }
  bool takeOffsetDirty();  // true, wenn der Nullpunkt gespeichert werden sollte
  uint32_t badSamples() const { return badSamples_; }
  void setAutoZero(bool on) { autoZero_ = on; }
  bool autoZero() const { return autoZero_; }

  static bool plausible(int32_t raw);

 private:
  static constexpr int kMedian = 5;
  static constexpr int kWindow = 10;
  static constexpr uint32_t kWindowStepMs = 70;

  float toGrams(double raw) const { return static_cast<float>((raw - offset_) / factor_); }
  void setOffset(double raw, bool forceSave);
  void resetWindow();
  void updateShown();

  float factor_ = 430.0f;
  bool calibrated_ = false;
  bool autoZero_ = true;
  double offset_ = 0;
  double savedOffset_ = 0;
  bool hasSaved_ = false;
  bool offsetDirty_ = false;
  bool zeroed_ = false;
  uint32_t waitingSince_ = 0;

  int32_t rawRing_[kMedian] = {};
  int rawCount_ = 0, rawPos_ = 0;
  double window_[kWindow] = {};
  uint32_t lastWindowMs_ = 0;
  int winCount_ = 0, winPos_ = 0;

  double level_ = 0;  // geglätteter Rohwert
  float grams_ = 0;
  int shown_ = 0;
  bool stable_ = false;
  uint32_t stableSince_ = 0;
  uint32_t lastSampleMs_ = 0;
  uint32_t zeroCandidateSince_ = 0;
  bool zeroCandidate_ = false;

  Job job_ = Job::None;
  Outcome outcome_ = Outcome::None;
  uint32_t jobStart_ = 0;
  int jobSamples_ = 0;
  float jobGrams_ = 0;
  uint32_t badSamples_ = 0;
};
