// HELIOS 1 PCU — why the Teensy last restarted.
//
// The i.MX RT1062 keeps the cause of the last reset in SRC_SRSR (reference
// manual, System Reset Controller). The firmware reads it first thing at boot
// and writes it to Serial and the SD log, so a PCU that restarted during a
// test (power dip, crash, overheating) says why instead of just starting a
// new log file. SRC_GPR5 = 0x0BAD00F1 marks the Teensy core's own reboot
// after a fault (its CrashReport then has the address).
//
// No Arduino: tested on the PC by test/test_watchdog.cpp.
#pragma once

#include <cstddef>
#include <cstdint>

namespace helios::fw {

namespace srsr {
constexpr uint32_t PowerOn = 1u << 0;    // IPP_RESET_B: power-on (the Teensy shows a power dip this way too)
constexpr uint32_t Lockup = 1u << 1;     // LOCKUP_SYSRESETREQ: CPU lockup or software reset
constexpr uint32_t Csu = 1u << 2;        // CSU_RESET_B: security monitor
constexpr uint32_t User = 1u << 3;       // IPP_USER_RESET_B: reset pin
constexpr uint32_t Wdog = 1u << 4;       // WDOG_RST_B: internal watchdog 1 or 2
constexpr uint32_t JtagRst = 1u << 5;    // JTAG_RST_B
constexpr uint32_t JtagSw = 1u << 6;     // JTAG_SW_RST
constexpr uint32_t Wdog3 = 1u << 7;      // WDOG3_RST_B: internal watchdog 3
constexpr uint32_t TempPanic = 1u << 8;  // TEMPSENSE_RST_B: the chip passed its panic temperature
}  // namespace srsr

constexpr uint32_t kTeensyFaultRebootMark = 0x0BAD00F1;  // SRC_GPR5 after the core's fault reboot

// "reset: power-on", "reset: crash (fault, auto reboot)", ... several causes
// joined with ", ". Always ends with '\0' (cut to cap). Returns buf.
const char* resetCauseText(uint32_t srsr, uint32_t gpr5, char* buf, size_t cap);

// True for a cause that should not happen on the stand: anything but a plain
// power-on (a crash, a watchdog, overheating, a lockup).
bool resetWasAbnormal(uint32_t srsr);

}  // namespace helios::fw
