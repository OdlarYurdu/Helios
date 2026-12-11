// HELIOS 1 PCU — external watchdog U3 on the Teensy (safety layer L4).
// The logic is in drivers/watchdog.* (tested on the PC); this is the pin.
#pragma once

#include <cstdint>

namespace helios::fw {

void watchdogBegin();               // end of setup(): line low, ready to kick
void watchdogKick(uint32_t nowMs);  // end of every 1 ms tick in loop()
void watchdogPause(bool paused);   // bench 'wdt trip' only
uint32_t watchdogEdges();           // for the bench 'status' command
uint32_t watchdogLateTicks();
uint32_t watchdogWorstGapMs();      // longest gap between two kicks since boot

}  // namespace helios::fw
