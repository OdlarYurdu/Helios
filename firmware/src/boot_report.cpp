// helios headers first: Arduino.h defines a bit() macro.
#include "boot_report.h"

#include "helios/sdlog.h"
#include "reset_cause.h"

#include <Arduino.h>

#include <cstdio>

namespace helios::fw {
namespace {

uint32_t g_srsr = 0;
uint32_t g_gpr5 = 0;

void line(LogWriter* log, const char* s) {
    Serial.println(s);
    if (log != nullptr) log->text(micros(), s);
}

// The CrashReport text, one log record per line.
class LineLog : public Print {
public:
    explicit LineLog(LogWriter* log) : log_(log) {}
    size_t write(uint8_t c) override {
        if (c == '\n') {
            flushLine();
        } else if (c != '\r' && n_ + 1 < sizeof buf_) {
            buf_[n_++] = static_cast<char>(c == '\t' ? ' ' : c);
        }
        return 1;
    }
    void flushLine() {
        if (n_ == 0) return;
        buf_[n_] = '\0';
        line(log_, buf_);
        n_ = 0;
    }

private:
    LogWriter* log_;
    char buf_[120] = {};
    size_t n_ = 0;
};

}  // namespace

void bootCaptureResetCause() {
    g_srsr = SRC_SRSR;
    g_gpr5 = SRC_GPR5;
}

void bootReport(LogWriter* log) {
    char msg[128];
    std::snprintf(msg, sizeof msg, "boot: SRSR %03lX", static_cast<unsigned long>(g_srsr & 0x1FFu));
    line(log, msg);
    line(log, resetCauseText(g_srsr, g_gpr5, msg, sizeof msg));
    if (resetWasAbnormal(g_srsr)) line(log, "boot: WARNING: the last restart was not a plain power-on");
    // Not printed after a temperature panic: the core's printTo switches the
    // chip off in that case. The cause line above already says it.
    if (!(g_srsr & srsr::TempPanic) && CrashReport) {
        LineLog out(log);
        CrashReport.printTo(out);  // also clears it, so the next boot does not report it again
        out.flushLine();
    }
    std::snprintf(msg, sizeof msg, "boot: chip temperature %.1f C", static_cast<double>(tempmonGetTemp()));
    line(log, msg);
    // The cause bits stay set through a warm reset until cleared (write 1 to
    // clear): clear them, so the next boot shows only its own cause.
    SRC_SRSR = SRC_SRSR;
    SRC_GPR5 = 0;
}

}  // namespace helios::fw
