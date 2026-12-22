#include "adc_scheduler.h"

#include <cstring>

namespace helios::fw {

AdcScheduler::AdcScheduler(AsyncSpiBus& bus) : bus_(bus) { Ads131m08::nullFrame(tx_); }

void AdcScheduler::start(uint32_t nowUs) {
    if (stuck_.load()) return;
    pending_.store(false);
    lastEdgeUs_.store(nowUs);
    lastPollUs_.store(nowUs);
    running_.store(true);
}

// One turn of waiting for the burst in flight; false: it will not finish.
bool AdcScheduler::waited(uint32_t sinceUs) {
    bus_.spin();
    if (bus_.micros() - sinceUs < kStuckUs) return true;
    running_.store(false);
    stuck_.store(true);
    return false;
}

bool AdcScheduler::stop() {
    running_.store(false);
    if (stuck_.load()) return false;
    const uint32_t t0 = bus_.micros();
    // A burst is at most ~70 µs; its last DMA interrupt frees the bus.
    while (owner_.load() == kBurst)
        if (!waited(t0)) return false;
    return true;
}

bool AdcScheduler::startFrom(uint8_t first) {
    const uint8_t mask = enabled_.load();
    for (uint8_t c = first; c < kChips; ++c) {
        if (!((mask >> c) & 1u)) continue;
        current_ = c;
        transfers_.fetch_add(1);
        bus_.start(c, tx_, rx_, Ads131m08::kFrameBytes);
        return true;
    }
    return false;
}

bool AdcScheduler::startBurst() {
    if (!running_.load() || !enabled_.load()) return false;
    uint8_t idle = kIdle;
    if (!owner_.compare_exchange_strong(idle, kBurst)) {
        pending_.store(true);  // the bus is taken: start right after
        delayed_.fetch_add(1);
        return false;
    }
    // This burst reads the newest conversion, so it also serves any DRDY that
    // came while the bus was taken: without this, a DRDY in the gap between
    // releasing the bus and reading pending_ (unlockBus, onDone) started a
    // burst and pending_ then started a second, stale one.
    pending_.store(false);
    bursts_.fetch_add(1);
    if (!startFrom(0)) owner_.store(kIdle);
    return true;
}

void AdcScheduler::onDrdy(uint32_t nowUs, uint8_t line) {
    edges_[line & 1].fetch_add(1);
    if (!running_.load()) return;
    // The other line's edge of the same conversion.
    if (nowUs - lastEdgeUs_.load() < kMinGapUs) return;
    lastEdgeUs_.store(nowUs);
    startBurst();
}

void AdcScheduler::onDone() {
    const uint32_t head = head_.load(std::memory_order_relaxed);
    if (head - tail_.load(std::memory_order_acquire) >= kRingSize) {
        dropped_.fetch_add(1);
    } else {
        Frame& f = ring_[head % kRingSize];
        f.chip = current_;
        std::memcpy(f.bytes, rx_, sizeof f.bytes);
        head_.store(head + 1, std::memory_order_release);
    }
    if (running_.load() && startFrom(static_cast<uint8_t>(current_ + 1))) return;
    owner_.store(kIdle);
    // A DRDY came while the burst was still on the bus (it ran late).
    if (pending_.exchange(false)) startBurst();
}

bool AdcScheduler::lockBus() {
    if (stuck_.load()) return false;
    if (!running_.load()) return true;
    const uint32_t t0 = bus_.micros();
    for (;;) {
        uint8_t idle = kIdle;
        if (owner_.compare_exchange_strong(idle, kSlow)) return true;
        if (!waited(t0)) return false;
    }
}

void AdcScheduler::unlockBus() {
    if (!releaseSlow()) return;  // was not locked (scheduler stopped)
    runPending();
}

bool AdcScheduler::releaseSlow() {
    uint8_t slow = kSlow;
    return owner_.compare_exchange_strong(slow, kIdle);
}

void AdcScheduler::runPending() {
    if (pending_.exchange(false)) startBurst();
}

void AdcScheduler::service(uint32_t nowUs) {
    if (!running_.load()) return;
    // A DRDY may come between reading the clock and here: its edge is then
    // "after" nowUs and the difference wraps to a huge number. That is a
    // fresh edge, not a stall, so a wrapped difference returns too.
    const uint32_t sinceEdge = nowUs - lastEdgeUs_.load();
    if (sinceEdge < kStallUs || sinceEdge > 0x7FFFFFFFu) return;
    if (nowUs - lastPollUs_.load() < kPeriodUs) return;
    lastPollUs_.store(nowUs);
    // Keep the last edge at most kStallUs old while polling: with both DRDY
    // lines dead its age would pass 2^31 µs after 35.8 minutes and read as an
    // edge from the future above, stopping the reads for 35.8 minutes. The
    // CAS leaves a real edge that came meanwhile alone.
    uint32_t last = nowUs - sinceEdge;
    lastEdgeUs_.compare_exchange_strong(last, nowUs - kStallUs);
    if (owner_.load() != kIdle) return;
    if (startBurst()) polled_.fetch_add(1);
}

bool AdcScheduler::pop(Frame& f) {
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    if (tail == head_.load(std::memory_order_acquire)) return false;
    f = ring_[tail % kRingSize];
    tail_.store(tail + 1, std::memory_order_release);
    return true;
}

}  // namespace helios::fw
