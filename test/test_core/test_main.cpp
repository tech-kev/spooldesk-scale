#include <ArduinoJson.h>
#include <unity.h>

#include "marker.h"

#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "session.h"
#include "tag_tracker.h"
#include "view.h"
#include "boot_policy.h"
#include "heartbeat.h"
#include "wifi_retry.h"
#include "pn532_link.h"
#include "weighing.h"

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------- Wiegen
struct Bench {
  Weighing w;
  uint32_t ms = 1000;
  int32_t zero = 80000;
  float factor = 430;
  uint32_t step = 100;
  int noise = 60;  // ±0,14 g

  void boot(int32_t saved = 0, float cal = 430) { w.begin(cal, true, saved, true); }
  void run(float grams, uint32_t dur, bool tag = false) {
    for (uint32_t t = 0; t < dur; t += step) {
      ms += step;
      const int n = noise ? (std::rand() % (2 * noise + 1)) - noise : 0;
      w.addSample(ms, zero + static_cast<int32_t>(grams * factor) + n, tag);
    }
  }
};

void test_boot_zeroes_and_weighs() {
  Bench b;
  b.boot();
  TEST_ASSERT_FALSE(b.w.ready());
  b.run(0, 3000);
  TEST_ASSERT_TRUE(b.w.ready());
  TEST_ASSERT_EQUAL_INT(0, b.w.shown());
  b.run(812, 2500);
  TEST_ASSERT_TRUE(b.w.stable());
  TEST_ASSERT_INT_WITHIN(1, 812, b.w.shown());
}

void test_boot_with_spool_on_scale_uses_saved_zero() {
  Bench b;
  b.boot(80000);
  b.run(812, 3000);
  TEST_ASSERT_TRUE(b.w.ready());
  TEST_ASSERT_INT_WITHIN(1, 812, b.w.shown());
}

void test_boot_drift_is_zeroed() {
  Bench b;
  b.boot(80000);
  b.run(20, 3000);  // Drift seit dem letzten Mal
  TEST_ASSERT_EQUAL_INT(0, b.w.shown());
}

void test_spikes_never_reach_the_display() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  b.run(500, 2500);
  const int32_t bad[] = {0x7FFFFF, -1, -0x800000, 0, 8000000, -4000000};
  for (int32_t r : bad) {
    b.ms += 100;
    b.w.addSample(b.ms, r, false);
    TEST_ASSERT_INT_WITHIN(2, 500, b.w.shown());
    b.run(500, 500);
    TEST_ASSERT_INT_WITHIN(2, 500, b.w.shown());
  }
  TEST_ASSERT_EQUAL_UINT32(3, b.w.badSamples());
}

void test_removing_spool_never_shows_garbage() {
  // Der alte Fehler: "65535 g", nachdem die Spule heruntergenommen wurde
  Bench b;
  b.boot();
  b.run(0, 3000);
  b.run(900, 3000, true);
  for (int i = 0; i < 80; ++i) {
    b.run(-1.4f, 100);
    TEST_ASSERT_TRUE(b.w.shown() >= -2 && b.w.shown() <= 901);
  }
  TEST_ASSERT_EQUAL_INT(0, b.w.shown());
}

void test_not_stable_while_moving() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  for (int i = 0; i < 40; ++i) {
    b.run(200 + (i % 2 ? 12 : 0) + i * 3, 100);
    if (i > 4) TEST_ASSERT_FALSE(b.w.stable());
  }
}

void test_tare_waits_for_new_values() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  b.run(150, 3000);
  TEST_ASSERT_TRUE(b.w.startTare(b.ms));
  TEST_ASSERT_FALSE(b.w.startTare(b.ms));
  TEST_ASSERT_TRUE(Weighing::Outcome::None == b.w.takeOutcome());
  b.run(150, 2500);
  TEST_ASSERT_TRUE(Weighing::Outcome::Ok == b.w.takeOutcome());
  TEST_ASSERT_TRUE(Weighing::Outcome::None == b.w.takeOutcome());
  TEST_ASSERT_EQUAL_INT(0, b.w.shown());
  TEST_ASSERT_TRUE(b.w.takeOffsetDirty());
  b.run(650, 2500);
  TEST_ASSERT_INT_WITHIN(1, 500, b.w.shown());
}

void test_tare_fails_when_unsteady() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  b.w.startTare(b.ms);
  for (int i = 0; i < 70; ++i) b.run(i % 2 ? 100 : 0, 100);
  TEST_ASSERT_TRUE(Weighing::Outcome::Unsteady == b.w.takeOutcome());
}

void test_job_reports_missing_sensor() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  b.w.startTare(b.ms);
  b.w.tick(b.ms + 7000);
  TEST_ASSERT_TRUE(b.w.fault(b.ms + 7000));
  TEST_ASSERT_TRUE(Weighing::Outcome::NoSensor == b.w.takeOutcome());
}

void test_calibration() {
  Bench b;
  b.boot(0, 300);  // falscher Faktor
  b.run(0, 3000);
  b.w.startTare(b.ms);
  b.run(0, 2500);
  TEST_ASSERT_TRUE(Weighing::Outcome::Ok == b.w.takeOutcome());
  TEST_ASSERT_TRUE(b.w.startCalibration(b.ms, 500));
  b.run(500, 4000);
  TEST_ASSERT_TRUE(Weighing::Outcome::Ok == b.w.takeOutcome());
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 430.0f, b.w.factor());
  b.run(1000, 2500);
  TEST_ASSERT_INT_WITHIN(2, 1000, b.w.shown());
}

void test_noisy_sensor_does_not_block_boot() {
  Weighing w;
  w.begin(430.0f, true, 0, true);
  uint32_t ms = 100;
  for (int i = 0; i < 60; ++i, ms += 100) w.addSample(ms, 100000 + ((i / 5) % 2 ? 2150 : -2150), false);
  TEST_ASSERT_FALSE(w.ready());
  for (int i = 0; i < 60; ++i, ms += 100) w.addSample(ms, 100000 + ((i / 5) % 2 ? 2150 : -2150), false);
  TEST_ASSERT_TRUE(w.ready());
  TEST_ASSERT_INT_WITHIN(12, 0, w.shown());
}

void test_boot_policy() {
  TEST_ASSERT_TRUE(bootMode(1) == BootMode::Normal);
  TEST_ASSERT_TRUE(bootMode(2) == BootMode::Normal);
  TEST_ASSERT_TRUE(bootMode(3) == BootMode::Safe);
  TEST_ASSERT_TRUE(bootMode(5) == BootMode::Safe);
  TEST_ASSERT_TRUE(bootMode(6) == BootMode::Rollback);
}

void test_calibration_without_weight() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  TEST_ASSERT_FALSE(b.w.startCalibration(b.ms, 0));
  TEST_ASSERT_TRUE(b.w.startCalibration(b.ms, 500));
  b.run(0, 3000);
  TEST_ASSERT_TRUE(Weighing::Outcome::TooLight == b.w.takeOutcome());
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 430.0f, b.w.factor());
}

void test_heartbeat() {
  TEST_ASSERT_FALSE(stalled(5000, 0, 120000));         // Task noch nicht gestartet
  TEST_ASSERT_FALSE(stalled(8000, 8001, 120000));      // Lebenszeichen aus derselben Millisekunde (millis() | 1)
  TEST_ASSERT_FALSE(stalled(130000, 10001, 120000));
  TEST_ASSERT_TRUE(stalled(130002, 10001, 120000));
  TEST_ASSERT_FALSE(stalled(0x10, 0xFFFFFFF1u, 120000));  // millis() läuft nach 49 Tagen über
}

void test_wifi_rejoin_backs_off() {
  TEST_ASSERT_EQUAL_UINT32(5000, rejoinDelayMs(0));  // abgelehnte Anmeldung nach Stromausfall: gleich nochmal
  TEST_ASSERT_EQUAL_UINT32(10000, rejoinDelayMs(1));
  TEST_ASSERT_EQUAL_UINT32(40000, rejoinDelayMs(3));
  TEST_ASSERT_EQUAL_UINT32(60000, rejoinDelayMs(4));
  TEST_ASSERT_EQUAL_UINT32(60000, rejoinDelayMs(1000));
}

void test_auto_zero_only_without_tag() {
  Bench b;
  b.boot();
  b.run(0, 3000);
  b.run(3, 6000, true);  // Tag liegt auf: nicht wegnullen
  TEST_ASSERT_INT_WITHIN(1, 3, b.w.shown());
  b.run(3, 6000, false);
  TEST_ASSERT_EQUAL_INT(0, b.w.shown());
  b.run(-180, 6000, false);  // Schale nach dem Tarieren heruntergenommen
  TEST_ASSERT_EQUAL_INT(0, b.w.shown());
  b.run(20, 9000, false);  // echtes Gewicht bleibt
  TEST_ASSERT_INT_WITHIN(1, 200, b.w.shown());
}

void test_fast_converter() {
  Bench b;
  b.step = 13;  // 80 Werte/s
  b.boot();
  b.run(0, 3000);
  b.run(700, 300);
  b.run(700, 2500);
  TEST_ASSERT_TRUE(b.w.stable());
  TEST_ASSERT_INT_WITHIN(1, 700, b.w.shown());
}

// ---------------------------------------------------------------- Tags
const uint8_t A[] = {0x04, 0xa9, 0x9e, 0x3d, 0xc7, 0x2a, 0x81};
const uint8_t B[] = {0x04, 0x0b, 0xf5, 0x3d, 0xc7, 0x2a, 0x81};

void test_uid_format_matches_spoolman() {
  TEST_ASSERT_EQUAL_STRING("4:a9:9e:3d:c7:2a:81", TagTracker::format(A, 7).c_str());
  TEST_ASSERT_EQUAL_STRING("4:b:f5:3d:c7:2a:81", TagTracker::format(B, 7).c_str());
}

void test_tag_survives_missed_reads() {
  TagTracker t;
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.seen(0, B, 7));  // Störung
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.seen(0, A, 7));
  TEST_ASSERT_TRUE(TagTracker::Event::Placed == t.seen(0, A, 7));
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.missed(200));
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.missed(400));
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.missed(600));
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.seen(800, A, 7));
  TEST_ASSERT_EQUAL_UINT32(1, t.place());
  t.missed(1000);
  t.missed(1200);
  t.missed(1400);
  TEST_ASSERT_TRUE(TagTracker::Event::Gone == t.missed(1800));
  TEST_ASSERT_FALSE(t.present());
  t.seen(1900, A, 7);
  TEST_ASSERT_TRUE(TagTracker::Event::Placed == t.seen(2000, A, 7));
  TEST_ASSERT_EQUAL_UINT32(2, t.place());
}

void test_tag_change_and_random_uid() {
  TagTracker t;
  t.seen(0, A, 7);
  t.seen(50, A, 7);
  TEST_ASSERT_TRUE(TagTracker::Event::None == t.seen(100, B, 7));
  TEST_ASSERT_TRUE(TagTracker::Event::Placed == t.seen(200, B, 7));
  TEST_ASSERT_EQUAL_STRING("4:b:f5:3d:c7:2a:81", t.uid().c_str());
  TagTracker p;
  const uint8_t phone[] = {0x08, 1, 2, 3};
  TEST_ASSERT_TRUE(TagTracker::Event::None == p.seen(0, phone, 4));
}

// ---------------------------------------------------------------- NFC-Leser
// So auf der Waage mitgeschnitten (RDY-Byte vorneweg, danach Füllbytes)
const uint8_t kVersion[] = {0x01, 0x00, 0x00, 0xff, 0x06, 0xfa, 0xd5, 0x03, 0x32, 0x01, 0x06, 0x07, 0xe8, 0x00, 0x00};
const uint8_t kRfConfig[] = {0x01, 0x00, 0x00, 0xff, 0x02, 0xfe, 0xd5, 0x33, 0xf8, 0x00};
const uint8_t kNoTag[] = {0x01, 0x00, 0x00, 0xff, 0x03, 0xfd, 0xd5, 0x4b, 0x00, 0xe0, 0x00, 0xfe, 0xf7, 0x00};
const uint8_t kAck[] = {0x01, 0x00, 0x00, 0xff, 0x00, 0xff, 0x00};

std::vector<uint8_t> pn532Frame(uint8_t command, const std::vector<uint8_t>& data) {
  std::vector<uint8_t> f = {0x01, 0x00, 0x00, 0xff, static_cast<uint8_t>(data.size() + 2), 0, 0xd5,
                            static_cast<uint8_t>(command + 1)};
  f[5] = static_cast<uint8_t>(-f[4]);
  uint8_t sum = 0xd5 + f[7];
  for (uint8_t b : data) {
    f.push_back(b);
    sum += b;
  }
  f.push_back(static_cast<uint8_t>(-sum));
  f.push_back(0);
  return f;
}

void test_pn532_frames() {
  const uint8_t* data = nullptr;
  size_t len = 0;
  TEST_ASSERT_TRUE(pn532::payload(kVersion, sizeof(kVersion), 0x02, data, len));
  TEST_ASSERT_EQUAL_UINT(4, len);
  TEST_ASSERT_EQUAL_HEX8(0x32, data[0]);
  TEST_ASSERT_TRUE(pn532::payload(kRfConfig, sizeof(kRfConfig), 0x32, data, len));
  TEST_ASSERT_EQUAL_UINT(0, len);
  TEST_ASSERT_FALSE(pn532::payload(kRfConfig, sizeof(kRfConfig), 0x02, data, len));  // Antwort auf anderen Befehl
  TEST_ASSERT_FALSE(pn532::payload(kVersion, 10, 0x02, data, len));                   // abgeschnitten
  TEST_ASSERT_FALSE(pn532::payload(kAck, sizeof(kAck), 0x02, data, len));
  uint8_t bad[sizeof(kVersion)];
  memcpy(bad, kVersion, sizeof(bad));
  bad[9] ^= 0x10;  // Prüfsumme passt nicht mehr
  TEST_ASSERT_FALSE(pn532::payload(bad, sizeof(bad), 0x02, data, len));
  bad[9] ^= 0x10;
  bad[0] = 0x00;  // noch nicht bereit
  TEST_ASSERT_FALSE(pn532::payload(bad, sizeof(bad), 0x02, data, len));

  TEST_ASSERT_TRUE(pn532::isAck(kAck, sizeof(kAck)));
  TEST_ASSERT_FALSE(pn532::isAck(kNoTag, sizeof(kNoTag)));
}

void test_pn532_target_uid() {
  uint8_t uid[10];
  size_t len = 0;
  TEST_ASSERT_FALSE(pn532::targetUid(kNoTag, sizeof(kNoTag), uid, len));
  std::vector<uint8_t> d = {1, 1, 0x00, 0x44, 0x00, 7};
  d.insert(d.end(), A, A + 7);
  std::vector<uint8_t> f = pn532Frame(0x4a, d);
  TEST_ASSERT_TRUE(pn532::targetUid(f.data(), f.size(), uid, len));
  TEST_ASSERT_EQUAL_UINT(7, len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(A, uid, 7);
  // UID-Länge größer als der Rahmen hergibt
  d[5] = 9;
  f = pn532Frame(0x4a, d);
  TEST_ASSERT_FALSE(pn532::targetUid(f.data(), f.size(), uid, len));
}

void test_pn532_gate_never_sends_onto_an_unread_answer() {
  using A_ = pn532::Gate::Action;
  pn532::Gate g;
  TEST_ASSERT_TRUE(A_::Send == g.next(0, false));
  // Antwort von vor einem Neustart des ESP32: erst abholen
  TEST_ASSERT_TRUE(A_::Drain == g.next(0, true));
  g.drained(false, 0);
  TEST_ASSERT_TRUE(A_::Send == g.next(0, false));

  // Befehl ordentlich beantwortet
  g.sent(100);
  g.answered();
  TEST_ASSERT_TRUE(A_::Send == g.next(100, false));

  // Host hat aufgegeben, der PN532 arbeitet noch: warten, bis seine Antwort da ist, und sie abholen
  g.sent(1000);
  TEST_ASSERT_TRUE(A_::Wait == g.next(1300, false));
  TEST_ASSERT_TRUE(A_::Drain == g.next(1400, true));
  g.drained(true, 1400);  // nur das ACK, die Antwort kommt noch
  TEST_ASSERT_TRUE(A_::Wait == g.next(1500, false));
  TEST_ASSERT_TRUE(A_::Drain == g.next(1600, true));
  g.drained(false, 1600);
  TEST_ASSERT_TRUE(A_::Send == g.next(1600, false));

  // Kommt nie eine Antwort, hat der PN532 den Befehl nicht angenommen
  g.sent(5000);
  TEST_ASSERT_TRUE(A_::Wait == g.next(5000 + pn532::Gate::kBusyMs - 1, false));
  TEST_ASSERT_TRUE(A_::Send == g.next(5000 + pn532::Gate::kBusyMs, false));
}

// ---------------------------------------------------------------- Protokoll
struct Link {
  std::vector<std::string> out;
  std::vector<Command> cmds;
  bool up = true;
  Session s{[this](const std::string& m) { if (up) out.push_back(m); return up; },
            [this](const Command& c) { cmds.push_back(c); }};
  uint32_t ms = 10000;

  Link() {
    DeviceInfo i;
    i.id = "abc";
    i.fw = "1.0.0";
    i.boot = 7;
    s.setInfo(i);
    DeviceStatus st;
    st.calibrated = true;
    s.setStatus(st);
  }
  void rx(const std::string& m) { s.text(ms, m.data(), m.size()); }
  void online() { s.connected(ms); rx("{\"t\":\"welcome\",\"v\":1}"); }
  void run(int g, bool stable, uint32_t dur) {
    for (uint32_t t = 0; t < dur; t += 50) { ms += 50; s.weight(ms, g, stable); s.tick(ms); }
  }
  std::vector<JsonDocument> of(const char* type) {
    std::vector<JsonDocument> r;
    for (auto& m : out) { JsonDocument d; deserializeJson(d, m); if (d["t"] == type) r.push_back(d); }
    return r;
  }
};

void test_hello_first_then_nothing_until_welcome() {
  Link l;
  l.s.tagPlaced(l.ms, 1, "4:a");
  l.s.connected(l.ms);
  l.run(500, true, 3000);
  TEST_ASSERT_EQUAL_size_t(1, l.out.size());
  TEST_ASSERT_EQUAL_size_t(1, l.of("hello").size());
  TEST_ASSERT_EQUAL_INT(1, l.of("hello")[0]["v"].as<int>());
  l.rx("{\"t\":\"welcome\",\"v\":1}");
  TEST_ASSERT_EQUAL_size_t(1, l.of("tag").size());
  TEST_ASSERT_EQUAL_size_t(1, l.of("measure").size());
}

void test_measure_repeats_until_ack() {
  Link l;
  l.online();
  l.s.tagPlaced(l.ms, 1, "4:a");
  l.run(640, false, 2000);
  TEST_ASSERT_EQUAL_size_t(0, l.of("measure").size());
  l.run(812, true, 1500);
  TEST_ASSERT_EQUAL_size_t(1, l.of("measure").size());
  l.run(812, true, 3000);
  auto m = l.of("measure");
  TEST_ASSERT_EQUAL_size_t(2, m.size());
  TEST_ASSERT_EQUAL_STRING(m[0]["id"], m[1]["id"]);
  TEST_ASSERT_EQUAL_INT(812, m[1]["g"].as<int>());
  l.rx(std::string("{\"t\":\"ack\",\"id\":\"") + m[0]["id"].as<std::string>() + "\"}");
  l.run(812, true, 10000);
  TEST_ASSERT_EQUAL_size_t(2, l.of("measure").size());
  TEST_ASSERT_EQUAL_size_t(0, l.s.pendingMeasures());
}

void test_offline_measure_is_delivered_later() {
  Link l;
  l.s.tagPlaced(l.ms, 1, "4:a");
  l.run(300, true, 2000);
  l.s.tagGone(l.ms, 1);
  l.run(0, true, 60000);
  l.s.tagPlaced(l.ms, 2, "4:b");
  l.run(700, true, 2000);
  TEST_ASSERT_EQUAL_size_t(0, l.out.size());
  l.online();
  l.s.tick(l.ms);
  auto m = l.of("measure");
  TEST_ASSERT_EQUAL_size_t(2, m.size());
  TEST_ASSERT_EQUAL_STRING("4:a", m[0]["uid"]);
  TEST_ASSERT_GREATER_OR_EQUAL_INT(60, m[0]["age"].as<int>());
  TEST_ASSERT_EQUAL_STRING("4:b", m[1]["uid"]);
}

void test_correction_and_loose_tag() {
  Link l;
  l.online();
  l.s.tagPlaced(l.ms, 1, "4:a");
  l.run(1, true, 5000);  // nur der Tag
  TEST_ASSERT_EQUAL_size_t(0, l.of("measure").size());
  l.run(930, false, 500);
  l.run(930, true, 1000);  // Hand lag noch drauf
  l.run(850, false, 500);
  l.run(850, true, 1000);
  TEST_ASSERT_EQUAL_INT(930, l.of("measure").back()["g"].as<int>());
  l.run(850, true, 1500);
  TEST_ASSERT_EQUAL_INT(850, l.of("measure").back()["g"].as<int>());
  TEST_ASSERT_EQUAL_size_t(1, l.s.pendingMeasures());
}

void test_uncalibrated_never_measures() {
  Link l;
  l.s.setStatus(DeviceStatus{});
  l.online();
  l.s.tagPlaced(l.ms, 1, "4:a");
  l.run(500, true, 5000);
  TEST_ASSERT_EQUAL_size_t(0, l.of("measure").size());
}

void test_show_only_for_current_place() {
  Link l;
  l.online();
  l.s.tagPlaced(l.ms, 4, "4:a");
  l.rx("{\"t\":\"show\",\"place\":3,\"kind\":\"spool\",\"title\":\"#9\"}");
  TEST_ASSERT_FALSE(l.s.show(l.ms).active);
  l.rx("{\"t\":\"show\",\"place\":4,\"kind\":\"spool\",\"title\":\"#25\",\"l1\":\"PLA\"}");
  TEST_ASSERT_EQUAL_STRING("#25", l.s.show(l.ms).title.c_str());
  l.s.tagGone(l.ms, 4);
  TEST_ASSERT_FALSE(l.s.show(l.ms).active);
  TEST_ASSERT_EQUAL_size_t(1, l.of("tag_gone").size());
}

void test_prompt_expires() {
  Link l;
  l.online();
  l.rx("{\"t\":\"prompt\",\"title\":\"Tag auflegen\",\"ttl\":2}");
  TEST_ASSERT_TRUE(l.s.prompt(l.ms).active);
  l.run(0, true, 2100);
  TEST_ASSERT_FALSE(l.s.prompt(l.ms).active);
}

void test_commands() {
  Link l;
  l.online();
  l.rx("{\"t\":\"cmd\",\"id\":\"c1\",\"name\":\"tare\"}");
  l.rx("{\"t\":\"cmd\",\"id\":\"c2\",\"name\":\"cal_weight\",\"g\":500}");
  l.rx("{\"t\":\"cmd\",\"id\":\"c3\",\"name\":\"ota\",\"version\":\"1.1.0\",\"path\":\"/device/firmware/x.bin\","
       "\"size\":1000,\"sha256\":\"ab\"}");
  TEST_ASSERT_EQUAL_size_t(3, l.cmds.size());
  TEST_ASSERT_EQUAL_FLOAT(500, l.cmds[1].grams);
  TEST_ASSERT_EQUAL_UINT32(1000, l.cmds[2].size);
  l.rx("{\"t\":\"cmd\",\"id\":\"c4\",\"name\":\"tanzen\"}");
  l.rx("{\"t\":\"cmd\",\"id\":\"c5\",\"name\":\"measure\"}");
  auto r = l.of("result");
  TEST_ASSERT_EQUAL_size_t(2, r.size());
  TEST_ASSERT_FALSE(r[0]["ok"].as<bool>());
  TEST_ASSERT_FALSE(r[1]["ok"].as<bool>());
}

void test_garbage_is_ignored() {
  Link l;
  l.online();
  for (const char* m : {"", "{", "[]", "42", "{\"t\":5}", "{\"t\":\"show\"}", "{\"t\":\"cmd\"}", "{\"x\":1}"}) l.rx(m);
  TEST_ASSERT_TRUE(l.s.online());
  TEST_ASSERT_EQUAL_size_t(0, l.cmds.size());
}

void test_weight_is_rate_limited() {
  Link l;
  l.online();
  l.out.clear();
  for (int i = 0; i < 40; ++i) l.run(i * 10, false, 50);  // 2 s lang ständig neue Werte
  TEST_ASSERT_LESS_OR_EQUAL_size_t(9, l.of("weight").size());
  l.run(390, true, 1000);
  TEST_ASSERT_EQUAL_INT(390, l.of("weight").back()["g"].as<int>());
  TEST_ASSERT_TRUE(l.of("weight").back()["stable"].as<bool>());
}

void test_status_is_sent_when_health_changes() {
  Link l;
  l.online();
  l.run(0, true, 1000);
  TEST_ASSERT_EQUAL_size_t(0, l.of("status").size());
  DeviceStatus st;
  st.calibrated = st.scaleOk = true;
  l.s.setStatus(st);
  l.run(0, true, 1000);
  TEST_ASSERT_EQUAL_size_t(1, l.of("status").size());
  TEST_ASSERT_TRUE(l.of("status")[0]["scale"].as<bool>());
}

// ---------------------------------------------------------------- Anzeige
void test_view_priorities() {
  ViewInput in;
  in.ready = true;
  in.wifi = in.server = in.paired = true;
  in.shown = -3;
  TEST_ASSERT_EQUAL_STRING("-3 g", buildView(in).big.c_str());
  in.tag = true;
  in.place = 2;
  in.show = Shown{"spool", "#25", "PLA", "Rest 734 g", true, 1, 0};
  TEST_ASSERT_EQUAL_STRING("Tag erkannt", buildView(in).title.c_str());  // Text zum vorigen Auflegen
  in.show.place = 2;
  TEST_ASSERT_EQUAL_STRING("#25", buildView(in).title.c_str());
  in.prompt = Shown{"prompt", "Tag auflegen", "", "", true, 0, 0};
  TEST_ASSERT_EQUAL_STRING("Tag auflegen", buildView(in).title.c_str());
  in.otaPct = 40;
  TEST_ASSERT_TRUE(View::Mode::Progress == buildView(in).mode);
}

void test_view_rest_big_weight_small() {
  ViewInput in;
  in.ready = true;
  in.wifi = in.server = in.paired = true;
  in.shown = 843;
  in.tag = true;
  in.place = 1;
  in.show = Shown{"spool", "#25", "PLA", "Rest 612 g", true, 1, 0};
  View v = buildView(in);
  TEST_ASSERT_EQUAL_STRING("612 g", v.big.c_str());
  TEST_ASSERT_EQUAL_STRING("PLA", v.l1.c_str());
  TEST_ASSERT_EQUAL_STRING("Waage 843 g", v.l2.c_str());
  in.show.l2 = "Rest -5 g";  // Spoolman kennt auch negative Reste
  TEST_ASSERT_EQUAL_STRING("-5 g", buildView(in).big.c_str());
  // Anderer Text von SpoolDesk: Gewicht bleibt groß, Text unverändert
  for (const char* other : {"wird gewogen", "Inventur: 612 g", "Rest 6x2 g", "Rest  g", "Rest 612"}) {
    in.show.l2 = other;
    v = buildView(in);
    TEST_ASSERT_EQUAL_STRING("843 g", v.big.c_str());
    TEST_ASSERT_EQUAL_STRING(other, v.l2.c_str());
  }
  in.show = Shown{"error", "Alter Tag", "x", "Rest 612 g", true, 1, 0};  // nur bei Spulen
  TEST_ASSERT_EQUAL_STRING("843 g", buildView(in).big.c_str());
}

void test_text_helpers() {
  TEST_ASSERT_EQUAL_STRING("Gr\x81n", toCp437("Grün").c_str());
  TEST_ASSERT_EQUAL_STRING("a?b", toCp437("a😀b").c_str());
  TEST_ASSERT_EQUAL_STRING("abc..", fit("abcdefgh", 5).c_str());
}

void test_marker_across_chunks() {
  // Die nackte Kennung (Suchtext im Image selbst) und "SDSDSCALE1" dürfen nicht verwirren
  const std::string image = std::string("xxSDSCALE1;fw=") + '\0' + "abcSDSDSCALE1;fw=1.2.3;rest";
  for (size_t step = 1; step < image.size(); ++step) {
    MarkerScanner m;
    for (size_t i = 0; i < image.size(); i += step) {
      m.feed(reinterpret_cast<const uint8_t*>(image.data()) + i, std::min(step, image.size() - i));
    }
    TEST_ASSERT_EQUAL_STRING("1.2.3", m.version().c_str());
  }
  MarkerScanner foreign;
  const std::string other = "FilaMan SDSCALE1;fw=;SDSCALE1;fw=1 2;";
  foreign.feed(reinterpret_cast<const uint8_t*>(other.data()), other.size());
  TEST_ASSERT_FALSE(foreign.found());
}

void test_url_and_token() {
  std::string host;
  uint16_t port = 0;
  TEST_ASSERT_TRUE(parseHttpUrl("http://192.168.0.204:8218", host, port));
  TEST_ASSERT_EQUAL_STRING("192.168.0.204", host.c_str());
  TEST_ASSERT_EQUAL(8218, port);
  TEST_ASSERT_TRUE(parseHttpUrl("http://spooldesk.lan/x", host, port));
  TEST_ASSERT_EQUAL(80, port);
  for (const char* bad : {"https://a", "http://", "http://a:0", "http://a:99999", "http://a:x", "http://a b", "ws://a", ""}) {
    TEST_ASSERT_FALSE(parseHttpUrl(bad, host, port));
  }
  TEST_ASSERT_TRUE(isHex(std::string(64, 'a'), 64));
  TEST_ASSERT_FALSE(isHex(std::string(63, 'a') + "g", 64));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_boot_zeroes_and_weighs);
  RUN_TEST(test_boot_with_spool_on_scale_uses_saved_zero);
  RUN_TEST(test_boot_drift_is_zeroed);
  RUN_TEST(test_spikes_never_reach_the_display);
  RUN_TEST(test_removing_spool_never_shows_garbage);
  RUN_TEST(test_not_stable_while_moving);
  RUN_TEST(test_tare_waits_for_new_values);
  RUN_TEST(test_tare_fails_when_unsteady);
  RUN_TEST(test_job_reports_missing_sensor);
  RUN_TEST(test_calibration);
  RUN_TEST(test_calibration_without_weight);
  RUN_TEST(test_noisy_sensor_does_not_block_boot);
  RUN_TEST(test_boot_policy);
  RUN_TEST(test_heartbeat);
  RUN_TEST(test_wifi_rejoin_backs_off);
  RUN_TEST(test_auto_zero_only_without_tag);
  RUN_TEST(test_fast_converter);
  RUN_TEST(test_uid_format_matches_spoolman);
  RUN_TEST(test_tag_survives_missed_reads);
  RUN_TEST(test_tag_change_and_random_uid);
  RUN_TEST(test_pn532_frames);
  RUN_TEST(test_pn532_target_uid);
  RUN_TEST(test_pn532_gate_never_sends_onto_an_unread_answer);
  RUN_TEST(test_hello_first_then_nothing_until_welcome);
  RUN_TEST(test_measure_repeats_until_ack);
  RUN_TEST(test_offline_measure_is_delivered_later);
  RUN_TEST(test_correction_and_loose_tag);
  RUN_TEST(test_uncalibrated_never_measures);
  RUN_TEST(test_show_only_for_current_place);
  RUN_TEST(test_prompt_expires);
  RUN_TEST(test_commands);
  RUN_TEST(test_garbage_is_ignored);
  RUN_TEST(test_weight_is_rate_limited);
  RUN_TEST(test_status_is_sent_when_health_changes);
  RUN_TEST(test_view_priorities);
  RUN_TEST(test_view_rest_big_weight_small);
  RUN_TEST(test_text_helpers);
  RUN_TEST(test_marker_across_chunks);
  RUN_TEST(test_url_and_token);
  return UNITY_END();
}
