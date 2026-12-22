// HELIOS 1 PCU — how long the loop takes, for the SD log.
//
// The 1 ms tick has two limits: the watchdog U3 drops every output if no kick
// comes for 57 ms (watchdog.h), and the redline persistence and the vote
// warning count milliseconds (Sequencer). The SD card is the one part that
// can block: a sync or a new file waits for the card (sd_logger.cpp). This
// keeps the worst tick and the worst SD service time of each period and
// gives one text line for the log, so a bench run shows how close the loop
// comes to the watchdog.
//
// No Arduino, no heap: tested on the PC by test/test_watchdog.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace helios::fw {

class LoopTiming {
public:
    explicit LoopTiming(uint32_t periodMs = 10000) : periodMs_(periodMs) {}

    // Time of one 1 ms tick (sensors read to watchdog kick) [us].
    void tick(uint32_t us) {
        if (us > tickWorstUs_) tickWorstUs_ = us;
    }
    // Start of a loop() pass [us]. The time since the last one is the whole
    // pass, with the sensor and link polling and the SD service that the tick
    // time leaves out.
    void pass(uint32_t nowUs) {
        if (passed_ && nowUs - lastPassUs_ > loopWorstUs_) loopWorstUs_ = nowUs - lastPassUs_;
        passed_ = true;
        lastPassUs_ = nowUs;
    }
    // Time of one sdLogService() call [us].
    void sd(uint32_t us) {
        if (us > sdWorstUs_) sdWorstUs_ = us;
    }

    uint32_t tickWorstUs() const { return tickWorstUs_; }
    uint32_t sdWorstUs() const { return sdWorstUs_; }
    uint32_t loopWorstUs() const { return loopWorstUs_; }

    // Once per period (the first call starts it): writes the line, e.g.
    // "timing: tick max 412 us, loop max 2010 us, sd max 1830 us; since boot 0 late ticks, worst gap 1 ms",
    // clears the period maxima and returns true. lateTicks and worstGapMs
    // come from WatchdogKicker (since boot).
    bool report(uint32_t nowMs, uint32_t lateTicks, uint32_t worstGapMs, char* buf, size_t cap) {
        if (!started_) {
            started_ = true;
            lastMs_ = nowMs;
            return false;
        }
        if (nowMs - lastMs_ < periodMs_) return false;
        lastMs_ = nowMs;
        std::snprintf(buf, cap, "timing: tick max %lu us, loop max %lu us, sd max %lu us; since boot %lu late ticks, worst gap %lu ms",
                      static_cast<unsigned long>(tickWorstUs_), static_cast<unsigned long>(loopWorstUs_),
                      static_cast<unsigned long>(sdWorstUs_),
                      static_cast<unsigned long>(lateTicks), static_cast<unsigned long>(worstGapMs));
        tickWorstUs_ = 0;
        sdWorstUs_ = 0;
        loopWorstUs_ = 0;
        return true;
    }

private:
    uint32_t periodMs_;
    bool started_ = false;
    uint32_t lastMs_ = 0;
    uint32_t tickWorstUs_ = 0;
    uint32_t sdWorstUs_ = 0;
    uint32_t loopWorstUs_ = 0;
    uint32_t lastPassUs_ = 0;
    bool passed_ = false;
};

}  // namespace helios::fw
