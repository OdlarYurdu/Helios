// HELIOS 1 PCU — kick for the external watchdog U3 (safety layer L4).
//
// HEL1-ELEC-001 §9 / ELEC-002 §6.6: the firmware toggles the WDT_KICK line
// from the 1 kHz loop. If the loop stops for more than 10 ms, U3 stops seeing
// edges and drops DO_EN_HW: all 16 outputs lose power in hardware (mains
// close, vents open, contactors and igniter off), whatever the firmware does.
//
// So the kick must come from the end of the 1 ms tick, after the sequencer has
// run and the outputs were written, never from a timer interrupt: an interrupt
// keeps ticking when loop() hangs, and the watchdog would never trip.
//
// No Arduino, no heap: tested on the PC by test/test_watchdog.cpp.
#pragma once

#include <cstdint>

#include "hal.h"

namespace helios::fw {

struct WatchdogConfig {
    // A gap between two ticks longer than this is counted as late
    // (the loop is slow but not dead: U3 trips only after 10 ms).
    uint32_t lateGapMs = 3;
};

class WatchdogKicker {
public:
    explicit WatchdogKicker(DigitalOut& kickPin, WatchdogConfig cfg = {}) : pin_(kickPin), cfg_(cfg) {}

    // Drives the line low. Kicking starts with the first tick() after this.
    void begin(uint32_t nowMs);

    // Call once at the end of every 1 ms loop tick. Gives at most one edge
    // per millisecond, so calling it twice in the same ms changes nothing.
    void tick(uint32_t nowMs);

    // Stop kicking for good (until reset): U3 then drops every output within
    // about 10 ms. For a fault the firmware cannot handle safely itself.
    void stop() { stopped_ = true; }

    bool started() const { return started_; }
    bool stopped() const { return stopped_; }
    uint32_t edges() const { return edges_; }
    uint32_t lateTicks() const { return late_; }
    uint32_t worstGapMs() const { return worstGap_; }

private:
    DigitalOut& pin_;
    WatchdogConfig cfg_;
    bool started_ = false;
    bool stopped_ = false;
    bool level_ = false;
    bool haveLast_ = false;
    uint32_t lastMs_ = 0;
    uint32_t edges_ = 0;
    uint32_t late_ = 0;
    uint32_t worstGap_ = 0;
};

}  // namespace helios::fw
