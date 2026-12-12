// libFuzzer: an SD log file through the record reader and every record
// decoder; the first byte also picks a record type for a bare body.
// Build and run: see fuzz_link.cpp (helios_fuzz_log).
#include "fuzz_targets.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    helios::fuzz::logFile(data, size);
    if (size > 0) helios::fuzz::logPayload(static_cast<helios::LogType>(data[0] % 12), data + 1, size - 1);
    return 0;
}
