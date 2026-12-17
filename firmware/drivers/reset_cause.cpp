#include "reset_cause.h"

#include <cstring>

namespace helios::fw {

namespace {
void add(char* buf, size_t cap, size_t& n, const char* s) {
    if (cap == 0) return;
    if (n > 7 && n + 2 < cap) {  // after "reset: " and a first cause
        buf[n++] = ',';
        buf[n++] = ' ';
    }
    while (*s != '\0' && n + 1 < cap) buf[n++] = *s++;
    buf[n] = '\0';
}
}  // namespace

const char* resetCauseText(uint32_t srsr, uint32_t gpr5, char* buf, size_t cap) {
    if (cap == 0) return buf;
    size_t n = 0;
    buf[0] = '\0';
    const char* head = "reset: ";
    while (*head != '\0' && n + 1 < cap) buf[n++] = *head++;
    buf[n] = '\0';
    if (srsr & srsr::PowerOn) add(buf, cap, n, "power-on");
    if (srsr & srsr::Lockup)
        add(buf, cap, n, gpr5 == kTeensyFaultRebootMark ? "crash (fault, auto reboot)" : "CPU lockup or software reset");
    if (srsr & srsr::Csu) add(buf, cap, n, "security monitor");
    if (srsr & srsr::User) add(buf, cap, n, "reset pin");
    if (srsr & srsr::Wdog) add(buf, cap, n, "internal watchdog");
    if (srsr & srsr::Wdog3) add(buf, cap, n, "internal watchdog 3");
    if (srsr & (srsr::JtagRst | srsr::JtagSw)) add(buf, cap, n, "debugger");
    if (srsr & srsr::TempPanic) add(buf, cap, n, "CHIP OVERHEATED (temperature panic)");
    if ((srsr & 0x1FFu) == 0) add(buf, cap, n, "unknown (no cause bit)");
    return buf;
}

bool resetWasAbnormal(uint32_t srsr) {
    return (srsr & (srsr::Lockup | srsr::Csu | srsr::Wdog | srsr::Wdog3 | srsr::TempPanic)) != 0;
}

}  // namespace helios::fw
