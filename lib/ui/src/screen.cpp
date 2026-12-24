#include "screen.h"

#include <cmath>

namespace {
constexpr int kW = 128, kH = 64;

void put(Adafruit_GFX& g, const std::string& s, int x, int y, int size) {
  g.setTextSize(size);
  g.setCursor(x, y);
  for (char c : s) g.write(static_cast<uint8_t>(c));
}

void center(Adafruit_GFX& g, const std::string& s, int y, int size) {
  const int w = static_cast<int>(s.size()) * 6 * size - size;
  put(g, s, (kW - w) / 2, y, size);
}

// Gewicht groß, "g" etwas kleiner daneben
void weight(Adafruit_GFX& g, const std::string& big, int y, int size) {
  const std::string num = big.substr(0, big.find(' '));
  const int unit = size - 1;
  const int w = static_cast<int>(num.size()) * 6 * size + 5 * unit;
  const int x = (kW - w) / 2;
  put(g, num, x, y, size);
  put(g, "g", x + static_cast<int>(num.size()) * 6 * size, y + 7 * (size - unit), unit);
}

void icons(Adafruit_GFX& g, const View& v) {
  // WLAN: Punkt mit drei Bögen, SpoolDesk: Punkt im Kreis; durchgestrichen, wenn es fehlt
  const int wx = 101, wy = 12;
  g.fillRect(wx - 1, wy - 1, 2, 2, 1);
  for (int r : {4, 7, 10}) {
    for (int a = 45; a <= 135; a += 3) {
      const float rad = a * 3.14159265f / 180;
      g.drawPixel(wx + static_cast<int>(std::lround(r * std::cos(rad))),
                  wy - static_cast<int>(std::lround(r * std::sin(rad))), 1);
    }
  }
  if (!v.wifi) g.drawLine(wx - 8, wy, wx + 8, wy - 11, 1);
  const int cx = 119, cy = 7;
  g.drawCircle(cx, cy, 5, 1);
  if (v.server) g.fillCircle(cx, cy, 2, 1);
  else g.drawLine(cx - 5, cy + 5, cx + 5, cy - 5, 1);
}

void lines(Adafruit_GFX& g, const View& v, int y1, int y2) {
  if (!v.l1.empty()) center(g, fit(toCp437(v.l1), 21), y1, 1);
  if (!v.l2.empty()) center(g, fit(toCp437(v.l2), 21), y2, 1);
}
}  // namespace

void drawView(Adafruit_GFX& g, const View& v) {
  g.fillScreen(0);
  g.setTextColor(1);
  g.setTextWrap(false);
  g.cp437(true);
  const std::string title = toCp437(v.title);

  switch (v.mode) {
    case View::Mode::Weight:
      put(g, fit(title, 15), 0, 4, 1);
      icons(g, v);
      if (v.l1.empty()) {
        weight(g, v.big, 27, 4);
      } else {
        weight(g, v.big, 22, 3);
        lines(g, v, 53, 0);
      }
      break;
    case View::Mode::Spool:
      if (title.size() <= 7) put(g, title, 0, 0, 2);
      else put(g, fit(title, 15), 0, 4, 1);
      icons(g, v);
      weight(g, v.big, 18, 3);
      lines(g, v, 45, 56);
      break;
    case View::Mode::Text:
      icons(g, v);
      if (title.size() <= 10) center(g, title, 20, 2);
      else center(g, fit(title, 21), 24, 1);
      lines(g, v, 42, 54);
      break;
    case View::Mode::Code:
      put(g, fit(title, 15), 0, 4, 1);
      icons(g, v);
      center(g, v.big, 22, 3);
      lines(g, v, 54, 0);
      break;
    case View::Mode::Progress:
      center(g, title, 0, 2);
      g.drawRoundRect(4, 24, 120, 14, 4, 1);
      g.fillRoundRect(6, 26, 116 * (v.pct < 3 ? 3 : (v.pct > 100 ? 100 : v.pct)) / 100, 10, 3, 1);
      center(g, std::to_string(v.pct) + " %", 42, 1);
      lines(g, v, 54, 0);
      break;
  }
}
