#include "watchdog.h"

namespace helios::fw {

void WatchdogKicker::begin(uint32_t nowMs) {
    level_ = false;
    pin_.write(false);
    started_ = true;
    haveLast_ = false;
    lastMs_ = nowMs;
}

void WatchdogKicker::tick(uint32_t nowMs) {
    if (!started_ || stopped_ || paused_) return;
    if (haveLast_) {
        const uint32_t gap = nowMs - lastMs_;  // wraps correctly after 49 days
        if (gap == 0) return;                  // same millisecond: one edge only
        if (gap > cfg_.lateGapMs) ++late_;
        if (gap > worstGap_) worstGap_ = gap;
    }
    haveLast_ = true;
    lastMs_ = nowMs;
    level_ = !level_;
    pin_.write(level_);
    ++edges_;
}

}  // namespace helios::fw
