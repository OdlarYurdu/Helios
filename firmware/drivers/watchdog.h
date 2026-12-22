// HELIOS 1 PCU — kick for the external watchdog U3 (safety layer L4).
//
// HEL1-ELEC-001 §9 / ELEC-002 §6.6: the firmware toggles the WDT_KICK line
// from the 1 kHz loop. U3 is a TPS3431 with CWD = 100 pF: if the loop stops
// for 57-69 ms (63 typ, from the last *falling* edge, the only one U3 counts:
// one kick every 2 ms, so a stall may last 55 ms at the most; the part cannot go shorter, so ELEC-002's 10 ms is
// changed to this), WDO clears the U9 latch and DO_EN_HW drops: all 16 outputs
// lose power in hardware (mains close, vents open, contactors and igniter
// off), whatever the firmware does, until S2 WDT RESET or power-off.
// U3 only runs while DO_EN is high (SET1 = DO_EN), so a slow boot (SD card,
// Ethernet) never trips it: DO_EN goes high from loop(), after kicking began.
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
    // (the loop is slow but not dead: U3 trips only after 57 ms at the least).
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
    // 69 ms. For a fault the firmware cannot handle safely itself.
    void stop() { stopped_ = true; }

    // Hold the kicks while paused (bench 'wdt trip' test only). Resuming
    // starts a fresh gap count, so the test pause is not counted as late.
    void pause(bool paused) {
        if (paused_ && !paused) haveLast_ = false;
        paused_ = paused;
    }
    bool paused() const { return paused_; }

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
    bool paused_ = false;
    bool level_ = false;
    bool haveLast_ = false;
    uint32_t lastMs_ = 0;
    uint32_t edges_ = 0;
    uint32_t late_ = 0;
    uint32_t worstGap_ = 0;
};

}  // namespace helios::fw
