// libFuzzer: a limits file (SD card text) through parseLimits.
// Build and run: see fuzz_link.cpp (helios_fuzz_limits).
#include "fuzz_targets.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    helios::fuzz::limitsText(data, size);
    return 0;
}
