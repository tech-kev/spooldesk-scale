// Waage ohne Hardware: echte Gewichtslogik, echtes Protokoll und echte Anzeige, gesteuert über stdin.
//   Eingabe:  up | down | rx <json> | tag <uid> | gone | load <gramm> | jitter <gramm> | nfc 0|1 | paired 0|1
//             otaresult <id> <ok 0|1> <text> | otapct <n> | otareport <text> | shot <datei.pbm> | quit
//   Ausgabe:  tx <json> | ota <json> | reboot | shot <datei>
#include <Adafruit_GFX.h>
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <iostream>
#include <sstream>

#include "screen.h"
#include "session.h"
#include "view.h"
#include "weighing.h"

namespace {
uint32_t now() {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - t0).count()) + 1;
}
void out(const std::string& s) {
  std::fwrite(s.data(), 1, s.size(), stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}
void shot(const std::string& file, const View& v) {
  GFXcanvas1 c(128, 64);
  drawView(c, v);
  if (FILE* f = std::fopen(file.c_str(), "wb")) {
    std::fprintf(f, "P4\n128 64\n");
    std::fwrite(c.getBuffer(), 1, 128 / 8 * 64, f);
    std::fclose(f);
  }
  out("shot " + file);
}
}  // namespace

int main(int argc, char** argv) {
  const std::string fw = argc > 1 ? argv[1] : "1.0.0";
  const bool calibrated = !(argc > 2 && std::string(argv[2]) == "uncalibrated");
  bool socket = false, nfc = true, paired = true;
  int otaPct = -1;
  std::string notice, uid;
  uint32_t place = 0;
  bool tag = false;
  double load = 0, jitter = 0.1;
  uint32_t lastSample = 0, uptime = 0;
  constexpr float kFactor = 430.0f;

  Weighing w;
  w.begin(kFactor, calibrated, 0, true);
  std::deque<Command> jobs;
  std::string running;

  Session s([&](const std::string& m) { if (socket) out("tx " + m); return socket; },
            [&](const Command& c) {
              if (c.kind == Command::Kind::Ota) {
                std::ostringstream o;
                o << "ota {\"id\":\"" << c.id << "\",\"path\":\"" << c.path << "\",\"version\":\"" << c.version
                  << "\",\"size\":" << c.size << ",\"sha256\":\"" << c.sha256 << "\"}";
                out(o.str());
              } else if (c.kind == Command::Kind::Reboot) {
                s.result(c.id, true);
                out("reboot");
              } else {
                jobs.push_back(c);
              }
            });
  DeviceInfo info;
  info.id = "51de00000001";
  info.fw = fw;
  info.boot = static_cast<uint32_t>(std::chrono::system_clock::now().time_since_epoch().count() / 1000000000 % 100000000);
  info.reset = "Strom an";
  info.ip = "192.0.2.7";
  s.setInfo(info);

  std::string buf;
  for (;;) {
    pollfd p{0, POLLIN, 0};
    if (poll(&p, 1, 10) > 0) {
      char tmp[4096];
      const ssize_t n = read(0, tmp, sizeof(tmp));
      if (n <= 0) return 0;
      buf.append(tmp, static_cast<size_t>(n));
    }
    const uint32_t ms = now();
    if (ms - lastSample >= 100) {
      lastSample = ms;
      const double noise = jitter * (std::rand() / static_cast<double>(RAND_MAX) * 2 - 1);
      w.addSample(ms, static_cast<int32_t>(81234 + (load + noise) * kFactor), tag);
    }
    w.tick(ms);
    if (!w.busy() && !jobs.empty()) {
      const Command c = jobs.front();
      jobs.pop_front();
      if (c.kind == Command::Kind::AutoZero) {
        w.setAutoZero(c.on);
        s.result(c.id, true);
      } else if (c.kind == Command::Kind::CalWeight ? w.startCalibration(ms, c.grams) : w.startTare(ms)) {
        running = c.id;
      } else {
        s.result(c.id, false, "Das Kalibriergewicht muss zwischen 20 und 10000 g liegen.");
      }
    }
    const auto o = w.takeOutcome();
    if (o != Weighing::Outcome::None && !running.empty()) {
      s.result(running, o == Weighing::Outcome::Ok, "Das Gewicht wurde nicht ruhig.");
      running.clear();
    }

    DeviceStatus st;
    st.uptimeS = uptime = ms / 1000;
    st.heap = 180000;
    st.rssi = -58;
    st.nfcOk = nfc;
    st.scaleOk = w.ready();
    st.calibrated = w.calibrated();
    st.autoZero = w.autoZero();
    s.setStatus(st);
    if (w.ready()) s.weight(ms, w.shown(), w.stable() && !w.busy());

    for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) {
      const std::string line = buf.substr(0, nl);
      buf.erase(0, nl + 1);
      const size_t sp = line.find(' ');
      const std::string cmd = line.substr(0, sp), arg = sp == std::string::npos ? "" : line.substr(sp + 1);
      if (cmd == "up") { socket = true; s.connected(ms); info.ota.clear(); s.setInfo(info); }
      else if (cmd == "down") { socket = false; s.disconnected(); }
      else if (cmd == "rx") s.text(ms, arg.data(), arg.size());
      else if (cmd == "tag") { tag = true; uid = arg; s.tagPlaced(ms, ++place, uid); }
      else if (cmd == "gone") { tag = false; s.tagGone(ms, place); }
      else if (cmd == "load") load = std::atof(arg.c_str());
      else if (cmd == "jitter") jitter = std::atof(arg.c_str());
      else if (cmd == "nfc") nfc = arg == "1";
      else if (cmd == "paired") paired = arg == "1";
      else if (cmd == "otareport") { info.ota = arg; s.setInfo(info); }
      else if (cmd == "otapct") { otaPct = std::atoi(arg.c_str()); if (otaPct >= 0) s.otaProgress(otaPct); }
      else if (cmd == "otaresult") {
        std::istringstream i(arg);
        std::string id, text;
        int ok = 0;
        i >> id >> ok;
        std::getline(i >> std::ws, text);
        s.result(id, ok == 1, text);
      } else if (cmd == "shot") {
        ViewInput in;
        in.shown = w.shown();
        in.ready = w.ready();
        in.stable = w.stable();
        in.calibrated = w.calibrated();
        in.taring = w.busy();
        in.tag = tag;
        in.nfcOk = nfc;
        in.place = place;
        in.wifi = true;
        in.server = s.online();
        in.paired = paired;
        in.code = paired ? "" : "482913";
        in.ip = "192.168.0.157";
        in.otaPct = otaPct;
        in.show = s.show(ms);
        in.prompt = s.prompt(ms);
        in.measured = s.measuredThisPlace();
        shot(arg, buildView(in));
      } else if (cmd == "quit") return 0;
    }
    s.tick(ms);
  }
}
