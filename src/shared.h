#pragma once
#include <Arduino.h>

#include <mutex>
#include <string>

#include "session.h"

// Tasks tauschen nur Kopien aus. Niemand greift direkt auf Daten einer anderen Task zu.
template <class T>
class Guarded {
 public:
  void set(const T& v) {
    std::lock_guard<std::mutex> l(m_);
    v_ = v;
  }
  T get() {
    std::lock_guard<std::mutex> l(m_);
    return v_;
  }

 private:
  std::mutex m_;
  T v_{};
};

struct WeightSnap {
  int shown = 0;
  bool ready = false, stable = false, fault = false, calibrated = false, busy = false, autoZero = true;
  uint32_t badSamples = 0;
};

struct TagSnap {
  bool present = false, nfcOk = false;
  std::string uid;
  uint32_t place = 0, resets = 0;
  std::string log;  // Verlauf des letzten NFC-Starts, für /info
};

struct NetSnap {
  bool wifi = false, server = false, paired = false, portal = false, measured = false;
  std::string ip, code, notice;
  int otaPct = -1;
  Shown show, prompt;
};

struct ScaleCommand {
  enum class Kind : uint8_t { Tare, CalWeight, AutoZero } kind;
  char id[24];  // leer = nicht über SpoolDesk ausgelöst
  float grams;
  bool on;
};

struct ScaleResult {
  char id[24];
  bool ok;
  const char* err;
};

extern Guarded<WeightSnap> gWeight;
extern Guarded<TagSnap> gTag;
extern Guarded<NetSnap> gNet;
extern QueueHandle_t gScaleCommands;
extern QueueHandle_t gScaleResults;
extern bool gSafeMode;               // steht vor dem Start der Tasks fest
extern volatile uint32_t gNetBeat;  // Lebenszeichen der Netz-Task

void scaleTask(void*);
void frontTask(void*);
void netTask(void*);
