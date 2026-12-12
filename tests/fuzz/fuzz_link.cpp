// libFuzzer: one datagram through the frame check and every packet decoder.
// Build: cmake -B build-fuzz -DHELIOS_FUZZ=ON -DCMAKE_CXX_COMPILER=clang++
//        -DHELIOS_BUILD_GUI=OFF && cmake --build build-fuzz
// Run:   build-fuzz/helios_fuzz_link -max_total_time=60
#include "fuzz_targets.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    helios::fuzz::link(data, size);
    return 0;
}
