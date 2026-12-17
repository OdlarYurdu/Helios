// HELIOS 1 PCU — what the Teensy says about its last restart, at boot.
#pragma once

#include <cstdint>

namespace helios {
class LogWriter;
}

namespace helios::fw {

// SRC_SRSR and SRC_GPR5 as they were at power-on. Call first in setup():
// the Teensy CrashReport clears them once printed.
void bootCaptureResetCause();

// To Serial and the SD log (log may be nullptr): the reset cause, the
// CrashReport if a fault left one, and the chip temperature now.
void bootReport(helios::LogWriter* log);

}  // namespace helios::fw
