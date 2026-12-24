#include "view.h"

namespace {
// SpoolDesk schickt den Rest einer Spule als Text "Rest 612 g" (docs/PROTOKOLL.md kennt dafür kein eigenes Feld)
bool restGrams(const std::string& s, std::string& grams) {
  static const std::string kPre = "Rest ", kPost = " g";
  if (s.size() <= kPre.size() + kPost.size() || s.compare(0, kPre.size(), kPre) != 0 ||
      s.compare(s.size() - kPost.size(), kPost.size(), kPost) != 0) {
    return false;
  }
  grams = s.substr(kPre.size(), s.size() - kPre.size() - kPost.size());
  const size_t first = grams[0] == '-' ? 1 : 0;
  if (first == grams.size()) return false;
  for (size_t i = first; i < grams.size(); ++i) {
    if (grams[i] < '0' || grams[i] > '9') return false;
  }
  return true;
}
}  // namespace

View buildView(const ViewInput& in) {
  View v;
  v.wifi = in.wifi;
  v.server = in.server;
  v.big = in.ready && !in.scaleFault ? std::to_string(in.shown) + " g" : "-- g";

  if (in.otaPct >= 0) {
    v.mode = View::Mode::Progress;
    v.title = "Update";
    v.pct = in.otaPct;
    v.l1 = "Nicht ausschalten";
    return v;
  }
  if (!in.notice.empty()) {
    v.mode = View::Mode::Text;
    v.title = in.notice;
    return v;
  }
  if (in.portal) {
    v.mode = View::Mode::Text;
    v.title = "WLAN einrichten";
    v.l1 = "Mit dem Handy verbinden:";
    v.l2 = in.portalName;
    return v;
  }
  if (in.scaleFault) {
    v.mode = View::Mode::Text;
    v.title = "Waagensensor";
    v.l1 = "antwortet nicht.";
    v.l2 = "Kabel prüfen";
    v.alert = true;
    return v;
  }
  if (in.taring) {
    v.mode = View::Mode::Text;
    v.title = "Einen Moment";
    v.l1 = "Waage nicht berühren";
    return v;
  }
  if (in.prompt.active) {
    v.mode = View::Mode::Text;
    v.title = in.prompt.title;
    v.l1 = in.prompt.l1;
    v.l2 = in.prompt.l2;
    return v;
  }
  if (!in.code.empty() && !in.tag) {
    v.mode = View::Mode::Code;
    v.title = in.paired ? "Neu koppeln" : "Koppeln";
    v.big = in.code;
    v.l1 = in.ip;
    return v;
  }
  if (in.safeMode) {
    v.mode = View::Mode::Text;
    v.title = "Notbetrieb";
    v.l1 = in.crash;
    v.l2 = in.wifi ? in.ip : "Kein WLAN";
    v.alert = true;
    return v;
  }
  if (!in.ready) {
    v.mode = View::Mode::Text;
    v.title = "Starte";
    v.l1 = "Waage nicht berühren";
    if (!in.crash.empty()) v.l2 = "Vorher: " + in.crash;
    return v;
  }
  if (in.tag) {
    v.mode = View::Mode::Spool;
    if (in.show.active && in.show.place == in.place) {
      v.title = in.show.title;
      v.l1 = in.show.l1;
      v.l2 = in.show.l2;
      v.alert = in.show.kind != "spool";
      // Restgewicht groß, das Gewicht auf der Waage klein darunter
      std::string rest;
      if (in.show.kind == "spool" && restGrams(in.show.l2, rest)) {
        v.l2 = "Waage " + v.big;
        v.big = rest + " g";
      }
    } else if (in.server) {
      v.title = "Tag erkannt";
      v.l1 = "Einen Moment";
    } else {
      v.title = "Tag erkannt";
      v.l1 = in.measured ? "Gewogen, wird gesendet," : "Keine Verbindung,";
      v.l2 = in.measured ? "sobald SpoolDesk da ist" : "wird nachgeholt";
    }
    return v;
  }
  if (!in.calibrated) v.l1 = "Bitte kalibrieren";
  else if (!in.wifi) v.l1 = "Kein WLAN";
  else if (!in.server) v.l1 = "SpoolDesk nicht da";
  else if (!in.nfcOk) v.l1 = "NFC-Leser gestört";
  v.title = "SpoolDesk";
  return v;
}

std::string toCp437(const std::string& in) {
  std::string out;
  for (size_t i = 0; i < in.size();) {
    const auto c = static_cast<unsigned char>(in[i]);
    uint32_t cp;
    size_t n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
    else { ++i; continue; }
    if (i + n > in.size()) break;
    for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(in[i + k]) & 0x3F);
    i += n;
    char o;
    switch (cp) {
      case 0xE4: o = '\x84'; break;  // ä
      case 0xF6: o = '\x94'; break;  // ö
      case 0xFC: o = '\x81'; break;  // ü
      case 0xC4: o = '\x8E'; break;  // Ä
      case 0xD6: o = '\x99'; break;  // Ö
      case 0xDC: o = '\x9A'; break;  // Ü
      case 0xDF: o = '\xE1'; break;  // ß
      case 0xE9: o = '\x82'; break;  // é
      case 0xE8: o = '\x8A'; break;  // è
      case 0xE0: o = '\x85'; break;  // à
      case 0xB0: o = '\xF8'; break;  // °
      case 0xB7: o = '\xFA'; break;  // ·
      case 0xD7: o = 'x'; break;     // ×
      case 0x2013: case 0x2014: o = '-'; break;
      default: o = cp >= 0x20 && cp < 0x7F ? static_cast<char>(cp) : '?';
    }
    out += o;
  }
  return out;
}

std::string fit(const std::string& s, size_t n) {
  if (s.size() <= n) return s;
  return n <= 2 ? s.substr(0, n) : s.substr(0, n - 2) + "..";
}
