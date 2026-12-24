#pragma once
#include <string>

#include "session.h"

// Alles, was die Anzeige wissen muss. buildView entscheidet nach fester Rangfolge, was zu sehen ist – es gibt genau
// eine Stelle dafür und nur eine Task zeichnet.
struct ViewInput {
  // Waage
  int shown = 0;
  bool ready = false, stable = false, scaleFault = false, calibrated = true;
  bool taring = false;
  // Tag
  bool tag = false, nfcOk = true;
  uint32_t place = 0;
  // Netz
  bool wifi = false, server = false, paired = false, portal = false;
  std::string ip, code;       // code leer = nicht anzeigen
  std::string portalName;
  int otaPct = -1;            // >= 0: Update läuft
  std::string notice;         // kurze Meldung, z. B. "Neustart"
  Shown show, prompt;
  bool measured = false;
  bool safeMode = false;      // Notbetrieb nach mehreren Abstürzen
  std::string crash;          // Grund, solange der letzte Lauf abgestürzt ist
};

struct View {
  enum class Mode : uint8_t { Weight, Spool, Text, Code, Progress };
  Mode mode = Mode::Weight;
  std::string title, big, l1, l2;
  int pct = 0;
  bool wifi = false, server = false;
  bool alert = false;
  bool operator==(const View& o) const {
    return mode == o.mode && title == o.title && big == o.big && l1 == o.l1 && l2 == o.l2 && pct == o.pct &&
           wifi == o.wifi && server == o.server && alert == o.alert;
  }
};

View buildView(const ViewInput& in);

// UTF-8 → CP437 (eingebaute Schrift der Anzeige), Unbekanntes wird '?'
std::string toCp437(const std::string& utf8);
// kürzt auf n Zeichen (CP437), mit ".." am Ende
std::string fit(const std::string& cp437, size_t n);
