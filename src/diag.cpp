#include "diag.h"

#include <Preferences.h>
#include <esp_debug_helpers.h>
#include <esp_private/panic_internal.h>
#include <esp_system.h>
#include <freertos/xtensa_context.h>
#include <soc/cpu.h>

#include "config.h"

namespace {
constexpr uint32_t kMagic = 0x5D5CA1E2;
constexpr int kFrames = 8;

struct Trace {
  uint32_t magic;
  uint32_t up;  // Laufzeit beim letzten Schritt
  uint8_t steps[diag::kTasks];
  uint32_t pc, cause, vaddr, core;
  uint32_t frames[kFrames];
};
RTC_NOINIT_ATTR Trace trace;

String report_;
bool crashed_ = false;

void clearTrace() {
  memset(&trace, 0, sizeof(trace));
  trace.magic = kMagic;
}
}  // namespace

// Vor der normalen Fehlerausgabe die Absturzstelle merken (eingehängt per -Wl,--wrap=esp_panic_handler)
extern "C" void __real_esp_panic_handler(panic_info_t* info);
extern "C" void __wrap_esp_panic_handler(panic_info_t* info) {
  static bool again = false;
  if (!again && info && info->frame && trace.magic == kMagic) {
    again = true;
    const auto* f = static_cast<const XtExcFrame*>(info->frame);
    trace.pc = f->pc;
    trace.cause = f->exccause;
    trace.vaddr = f->excvaddr;
    trace.core = info->core;
    esp_backtrace_frame_t b{};
    b.pc = f->pc;
    b.sp = f->a1;
    b.next_pc = f->a0;
    for (int i = 0; i < kFrames && b.next_pc != 0; ++i) {
      if (!esp_backtrace_get_next_frame(&b)) break;
      trace.frames[i] = esp_cpu_process_stack_pc(b.pc);
    }
  }
  __real_esp_panic_handler(info);
}

namespace diag {

void step(Task task, uint8_t s) {
  trace.steps[task] = s;
  trace.up = millis();
}

const char* resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "Strom an";
    case ESP_RST_SW: return "Neustart";
    case ESP_RST_PANIC: return "Absturz";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "Watchdog";
    case ESP_RST_BROWNOUT: return "Unterspannung";
    default: return "unbekannt";
  }
}

void settled() {
  Preferences p;
  if (p.begin("sddiag", false)) {
    if (p.getBool("series", false)) p.putBool("series", false);
    p.end();
  }
}

bool crashed() { return crashed_; }
String report() { return report_; }

void bootCheck() {
  const esp_reset_reason_t r = esp_reset_reason();
  crashed_ = r != ESP_RST_POWERON && r != ESP_RST_SW && r != ESP_RST_EXT && r != ESP_RST_DEEPSLEEP;
  Preferences p;
  if (crashed_) {
    report_ = String("fw=") + FW_VERSION + " " + resetReason() + " r=" + static_cast<int>(r);
    if (trace.magic == kMagic) {
      char b[96];
      snprintf(b, sizeof(b), " ms=%u main=%u scale=%u front=%u net=%u", static_cast<unsigned>(trace.up),
               trace.steps[Main], trace.steps[Scale], trace.steps[Front], trace.steps[Net]);
      report_ += b;
      if (trace.pc) {
        snprintf(b, sizeof(b), " core=%u cause=%u addr=%08x pc=%08x", static_cast<unsigned>(trace.core),
                 static_cast<unsigned>(trace.cause), static_cast<unsigned>(trace.vaddr),
                 static_cast<unsigned>(trace.pc));
        report_ += b;
        for (uint32_t f : trace.frames) {
          if (!f) break;
          snprintf(b, sizeof(b), " %08x", static_cast<unsigned>(f));
          report_ += b;
        }
      }
    }
    if (p.begin("sddiag", false)) {
      if (p.getBool("series", false) && p.isKey("crash")) {
        report_ = p.getString("crash", "");
      } else {
        p.putString("crash", report_);
        p.putBool("series", true);
      }
      p.end();
    }
  } else if (p.begin("sddiag", true)) {
    if (p.isKey("crash")) report_ = p.getString("crash", "");
    p.end();
  }
  clearTrace();
  Serial.printf("Start: %s\n", resetReason());
  if (report_.length()) Serial.printf("Letzter Absturz: %s\n", report_.c_str());
}

}  // namespace diag
