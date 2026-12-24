// Wiege-Task: einziger Besitzer des HX711.
#include <HX711.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "diag.h"
#include "shared.h"
#include "store.h"
#include "weighing.h"

namespace {
const char* describe(Weighing::Outcome o) {
  switch (o) {
    case Weighing::Outcome::Unsteady: return "Das Gewicht wurde nicht ruhig. Waage nicht berühren und erneut versuchen.";
    case Weighing::Outcome::TooLight: return "Es liegt kein Gewicht auf der Waage.";
    case Weighing::Outcome::NoSensor: return "Der Waagensensor antwortet nicht.";
    default: return "";
  }
}

void answer(const char* id, bool ok, const char* err) {
  if (!id[0]) return;
  ScaleResult r{};
  strlcpy(r.id, id, sizeof(r.id));
  r.ok = ok;
  r.err = err;
  xQueueSend(gScaleResults, &r, pdMS_TO_TICKS(50));
}
}  // namespace

void scaleTask(void*) {
  esp_task_wdt_add(nullptr);
  diag::step(diag::Scale, 1);
  HX711 hx;
  hx.begin(PIN_HX711_DOUT, PIN_HX711_SCK);
  Weighing w;
  const store::Scale saved = store::loadScale();
  w.begin(saved.factor, saved.calibrated, saved.offset, saved.autoZero);

  // Der TTP223-Taster ist optional: angeschlossen zieht er den Eingang im Ruhezustand auf LOW
  pinMode(PIN_TOUCH, INPUT_PULLUP);
  delay(20);
  const bool touch = digitalRead(PIN_TOUCH) == LOW;
  bool touched = false;

  diag::step(diag::Scale, 2);

  char jobId[24] = "";
  bool calibrating = false;

  for (;;) {
    esp_task_wdt_reset();
    const uint32_t ms = millis();

    if (hx.is_ready()) w.addSample(ms, static_cast<int32_t>(hx.read()), gTag.get().present);
    else w.tick(ms);

    ScaleCommand c;
    if (!w.busy() && xQueueReceive(gScaleCommands, &c, 0) == pdTRUE) {
      if (c.kind == ScaleCommand::Kind::AutoZero) {
        w.setAutoZero(c.on);
        store::saveAutoZero(c.on);
        answer(c.id, true, "");
      } else if (c.kind == ScaleCommand::Kind::Tare ? w.startTare(ms) : w.startCalibration(ms, c.grams)) {
        calibrating = c.kind == ScaleCommand::Kind::CalWeight;
        strlcpy(jobId, c.id, sizeof(jobId));
      } else {
        answer(c.id, false, "Das Kalibriergewicht muss zwischen 20 und 10000 g liegen.");
      }
    }

    if (touch) {
      const bool now = digitalRead(PIN_TOUCH) == HIGH;
      if (now && !touched && w.startTare(ms)) {
        calibrating = false;
        jobId[0] = 0;
      }
      touched = now;
    }

    const Weighing::Outcome o = w.takeOutcome();
    if (o != Weighing::Outcome::None) {
      const bool ok = o == Weighing::Outcome::Ok;
      if (ok && calibrating) store::saveFactor(w.factor());
      answer(jobId, ok, describe(o));
      jobId[0] = 0;
    }
    if (w.takeOffsetDirty()) store::saveOffset(w.offset());

    WeightSnap s;
    s.shown = w.shown();
    s.ready = w.ready();
    s.stable = w.stable() && !w.busy();
    s.fault = w.fault(ms) && ms > 3000;
    s.calibrated = w.calibrated();
    s.busy = w.busy();
    s.autoZero = w.autoZero();
    s.badSamples = w.badSamples();
    gWeight.set(s);

    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
