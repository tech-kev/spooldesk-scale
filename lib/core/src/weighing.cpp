#include "weighing.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kStableIn = 1.5f;    // Schwankung im Fenster, ab der "stabil" beginnt
constexpr float kStableOut = 3.0f;   // … und ab der es wieder endet
constexpr float kJump = 3.0f;        // ab dieser Abweichung folgt die Anzeige sofort
constexpr float kBootLoad = 50.0f;   // so viel mehr als beim letzten Nullpunkt: Es liegt schon etwas auf
constexpr float kZeroBand = 5.0f;    // Drift, die automatisch ausgeglichen wird
constexpr uint32_t kZeroAfterMs = 3000;
constexpr uint32_t kJobTimeoutMs = 6000;
constexpr uint32_t kBootWaitMs = 8000;  // danach auch mit unruhigem Sensor weitermachen
constexpr uint32_t kFaultMs = 2000;
constexpr double kMinCalCounts = 2000;  // weniger Unterschied heißt: Es liegt kein Gewicht auf
}  // namespace

bool Weighing::plausible(int32_t raw) {
  // Anschläge des 24-Bit-Wandlers und "alle Bits 1" (Chip ging mitten im Lesen schlafen) sind keine Messwerte
  return raw != 0x7FFFFF && raw != -0x800000 && raw != -1;
}

void Weighing::begin(float factor, bool calibrated, int32_t savedOffset, bool autoZero) {
  *this = Weighing();
  factor_ = (std::isfinite(factor) && std::fabs(factor) > 0.01f) ? factor : 430.0f;
  calibrated_ = calibrated;
  savedOffset_ = savedOffset;
  hasSaved_ = savedOffset != 0;
  offset_ = savedOffset;
  autoZero_ = autoZero;
}

void Weighing::resetWindow() {
  winCount_ = winPos_ = 0;
  stable_ = false;
  zeroCandidate_ = false;
}

void Weighing::setOffset(double raw, bool forceSave) {
  offset_ = raw;
  zeroed_ = true;
  // Flash schonen: kleine Drift nicht jedes Mal speichern
  if (forceSave || !hasSaved_ || std::fabs((raw - savedOffset_) / factor_) > 5.0) {
    savedOffset_ = raw;
    hasSaved_ = true;
    offsetDirty_ = true;
  }
}

bool Weighing::takeOffsetDirty() {
  const bool d = offsetDirty_;
  offsetDirty_ = false;
  return d;
}

bool Weighing::fault(uint32_t ms) const { return ms - lastSampleMs_ > kFaultMs; }

bool Weighing::startTare(uint32_t ms) {
  if (busy()) return false;
  job_ = Job::Tare;
  outcome_ = Outcome::Busy;
  jobStart_ = ms;
  jobSamples_ = 0;
  return true;
}

bool Weighing::startCalibration(uint32_t ms, float grams) {
  if (busy() || !(grams >= 20.0f && grams <= 10000.0f)) return false;
  job_ = Job::Calibrate;
  outcome_ = Outcome::Busy;
  jobStart_ = ms;
  jobSamples_ = 0;
  jobGrams_ = grams;
  return true;
}

Weighing::Outcome Weighing::takeOutcome() {
  if (outcome_ == Outcome::Busy || outcome_ == Outcome::None) return Outcome::None;
  const Outcome o = outcome_;
  outcome_ = Outcome::None;
  return o;
}

void Weighing::tick(uint32_t ms) {
  if (busy() && ms - jobStart_ > kJobTimeoutMs) {
    outcome_ = fault(ms) ? Outcome::NoSensor : Outcome::Unsteady;
    job_ = Job::None;
  }
  if (fault(ms)) stable_ = false;
}

void Weighing::updateShown() {
  // Hysterese gegen Springen zwischen zwei Werten
  if (std::fabs(grams_ - shown_) > 0.7f) shown_ = static_cast<int>(std::lround(grams_));
  if (std::fabs(grams_) < 0.7f) shown_ = 0;
}

void Weighing::addSample(uint32_t ms, int32_t raw, bool tagPresent) {
  if (!plausible(raw)) {
    ++badSamples_;
    tick(ms);
    return;
  }
  if (lastSampleMs_ != 0 && ms - lastSampleMs_ > kFaultMs) {  // Sensor war weg: alte Werte nicht mitmischen
    rawCount_ = rawPos_ = 0;
    resetWindow();
  }
  lastSampleMs_ = ms;

  rawRing_[rawPos_] = raw;
  rawPos_ = (rawPos_ + 1) % kMedian;
  if (rawCount_ < kMedian) ++rawCount_;
  if (rawCount_ < kMedian) {
    tick(ms);
    return;
  }
  // Manche HX711-Module liefern 80 statt 10 Werte/s. Fürs Fenster zählt die Zeit, nicht die Anzahl.
  if (winCount_ > 0 && ms - lastWindowMs_ < kWindowStepMs) {
    tick(ms);
    return;
  }
  lastWindowMs_ = ms;

  int32_t sorted[kMedian];
  std::copy(rawRing_, rawRing_ + kMedian, sorted);
  std::sort(sorted, sorted + kMedian);
  const double median = sorted[kMedian / 2];

  window_[winPos_] = median;
  winPos_ = (winPos_ + 1) % kWindow;
  if (winCount_ < kWindow) ++winCount_;

  double lo = window_[0], hi = window_[0], sum = 0;
  for (int i = 0; i < winCount_; ++i) {
    lo = std::min(lo, window_[i]);
    hi = std::max(hi, window_[i]);
    sum += window_[i];
  }
  const double mean = sum / winCount_;
  const float spread = static_cast<float>(std::fabs((hi - lo) / factor_));
  const bool wasStable = stable_;
  stable_ = winCount_ == kWindow && spread <= (wasStable ? kStableOut : kStableIn);
  if (stable_ && !wasStable) stableSince_ = ms;

  if (!zeroed_) {
    // Einschalten: nullen, außer es liegt offensichtlich schon etwas auf
    if (!waitingSince_) waitingSince_ = ms ? ms : 1;
    if (stable_ || (winCount_ == kWindow && ms - waitingSince_ > kBootWaitMs)) {
      const float load = hasSaved_ ? static_cast<float>((mean - savedOffset_) / factor_) : 0.0f;
      if (hasSaved_ && load > kBootLoad) {
        offset_ = savedOffset_;
        zeroed_ = true;
      } else {
        setOffset(mean, false);
      }
      level_ = mean;
    }
    grams_ = zeroed_ ? toGrams(level_) : 0.0f;
    updateShown();
    tick(ms);
    return;
  }

  if (busy()) {
    ++jobSamples_;
    // Nur Werte nach dem Befehl zählen (Median + Fenster einmal komplett neu gefüllt)
    if (stable_ && jobSamples_ >= kWindow + kMedian) {
      if (job_ == Job::Tare) {
        setOffset(mean, true);
        outcome_ = Outcome::Ok;
      } else if (std::fabs(mean - offset_) < kMinCalCounts) {
        outcome_ = Outcome::TooLight;
      } else {
        factor_ = static_cast<float>((mean - offset_) / jobGrams_);
        calibrated_ = true;
        outcome_ = Outcome::Ok;
      }
      job_ = Job::None;
      level_ = mean;
      zeroCandidate_ = false;
    }
  }

  const double target = stable_ ? mean : median;
  if (std::fabs((target - level_) / factor_) > kJump) level_ = target;
  else level_ += 0.35 * (target - level_);
  grams_ = toGrams(level_);

  // Nullpunkt nachführen: nur ohne Tag, stabil, und bei kleiner Drift oder dauerhaft negativem Gewicht
  const bool drift = std::fabs(grams_) > 0.2f && grams_ < kZeroBand;
  if (autoZero_ && !busy() && stable_ && !tagPresent && drift) {
    if (!zeroCandidate_) {
      zeroCandidate_ = true;
      zeroCandidateSince_ = ms;
    } else if (ms - zeroCandidateSince_ >= kZeroAfterMs) {
      setOffset(mean, false);
      level_ = mean;
      grams_ = 0;
      zeroCandidate_ = false;
    }
  } else {
    zeroCandidate_ = false;
  }
  updateShown();
  tick(ms);
}
