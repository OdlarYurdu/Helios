// Time-shift tests: a scenario must not care what the clock read when it
// started. The Teensy's millis() wraps after 49.7 days and micros() after
// 71.6 minutes; code that compares raw time stamps, or keeps a time stamp of
// 0 as "never", behaves differently across a wrap.
//
// A test runs the same scenario from start time 0 and from start times that
// put a wrap inside it, records one row of results per millisecond, and the
// rows must be identical. firstDifference() names the first row that is not.
//
// Both clocks come from one: micros() == millis() * 1000 (mod 2^32), as on
// the Teensy, so a scenario stepped in whole milliseconds passes
// `ms * 1000u` (uint32_t arithmetic wraps exactly like micros()).
#pragma once

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace timeshift {

// micros() wraps between this millisecond and the next.
constexpr uint32_t kUsWrapMs = 4294967u;

// Start times that put a wrap `afterMs` into the scenario.
constexpr uint32_t msWrapAfter(uint32_t afterMs) { return 0u - afterMs; }
constexpr uint32_t usWrapAfter(uint32_t afterMs) { return kUsWrapMs - afterMs; }

using Trace = std::vector<std::string>;

// One row: printf-style, without the clock (rows from different start
// times must be comparable).
inline std::string row(const char* fmt, ...) {
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return b;
}

// Empty when the traces are the same; otherwise the first differing row,
// in words, with the clock of the shifted run there.
inline std::string firstDifference(const Trace& base, const Trace& shifted, uint32_t shiftedStartMs) {
    const size_t n = base.size() < shifted.size() ? base.size() : shifted.size();
    for (size_t i = 0; i < n; ++i) {
        if (base[i] == shifted[i]) continue;
        return row("row %zu (clock %lu ms): from 0 \"%s\", shifted \"%s\"", i,
                   static_cast<unsigned long>(shiftedStartMs + static_cast<uint32_t>(i)), base[i].c_str(),
                   shifted[i].c_str());
    }
    if (base.size() != shifted.size())
        return row("%zu rows from 0, %zu shifted", base.size(), shifted.size());
    return {};
}

}  // namespace timeshift
