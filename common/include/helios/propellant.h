// HELIOS 1 — how long a burn the propellant left can feed, for the console's
// burn-time warning. Not used by the PCU: the LT-06 / LT-09 low-level
// redlines stop a burn that runs a tank down, this only warns before FIRE
// that the burn time set will end that way.
//
// Per tank (LOX on LT-06, fuel on LT-09):
//   litres above the low-level limit = (level - limit) / 100 * tank litres
//   minus the LOX the chill-down still needs (before READY, LOX only)
//   minus what the count and the start use (until IGNITION)
//   seconds = litres / mainstage flow + start time (start.pc_check2_ms)
// so `seconds` is a burn time as the stage sets it: counted from T0.
// The numbers come from the limits file (tank.*, burn.* keys). They are
// PLACEHOLDERS from the simulator's tank model until S3 and P3/P4 confirm.
//
// Plain C++17, no heap, no Qt.
#pragma once

#include <cstdint>

#include "helios/limits.h"
#include "helios/types.h"

namespace helios {

struct BurnFit {
    bool known = false;     // false: a level sensor is not OK, or the burn has started
    float seconds = 0;      // burn time from T0 the propellant left can feed
    uint8_t tank = 0;       // the tank that runs out first: 0 LOX, 1 fuel
};

BurnFit burnTimeAvailable(const Limits& l, State state, const float* value, const uint8_t* status);

// true if a burn of stageSeconds would most likely end on the low-level limit.
inline bool burnTooLong(const BurnFit& f, float stageSeconds) { return f.known && stageSeconds > f.seconds; }

}  // namespace helios
