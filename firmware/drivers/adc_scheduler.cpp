#include "adc_scheduler.h"

#include <cstring>

namespace helios::fw {

AdcScheduler::AdcScheduler(AsyncSpiBus& bus, DigitalIn* const drdy[kChips], uint8_t fastChip)
    : bus_(bus), fast_(fastChip) {
    for (int i = 0; i < kChips; ++i) drdy_[i] = drdy[i];
    Ads131m08::nullFrame(tx_);
}

void AdcScheduler::start() {
    fastPending_.store(false);
    running_.store(true);
}

void AdcScheduler::stop() {
    running_.store(false);
    while (busy_.load()) {
        // A transfer is at most ~15 µs; its DMA interrupt clears busy_.
        bus_.spin();
    }
}

bool AdcScheduler::tryStart(uint8_t chip) {
    if (!running_.load() || !isEnabled(chip)) return false;
    bool idle = false;
    if (!busy_.compare_exchange_strong(idle, true)) return false;
    current_ = chip;
    transfers_.fetch_add(1);
    bus_.start(chip, tx_, rx_, Ads131m08::kFrameBytes);
    return true;
}

bool AdcScheduler::startSlowIfReady() {
    for (int k = 0; k < kChips; ++k) {
        const uint8_t c = static_cast<uint8_t>((nextSlow_ + k) % kChips);
        if (c == fast_ || !isEnabled(c) || !drdy_[c] || drdy_[c]->read()) continue;
        nextSlow_ = static_cast<uint8_t>((c + 1) % kChips);
        if (tryStart(c)) return true;
        return false;
    }
    return false;
}

void AdcScheduler::onFastDrdy() {
    if (!running_.load() || !isEnabled(fast_)) return;
    if (!tryStart(fast_)) {
        // An S frame is still on the bus: read F right after it.
        overruns_.fetch_add(1);
        fastPending_.store(true);
    }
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
    busy_.store(false);

    if (fastPending_.exchange(false)) {
        if (tryStart(fast_)) return;
    }
    if (current_ == fast_) startSlowIfReady();
}

void AdcScheduler::service(bool fastStalled) {
    // Without a running F board nothing triggers the S reads: do it here.
    if (running_.load() && (fastStalled || !isEnabled(fast_))) {
        while (!busy_.load() && startSlowIfReady()) {
        }
    }
}

bool AdcScheduler::pop(Frame& f) {
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    if (tail == head_.load(std::memory_order_acquire)) return false;
    f = ring_[tail % kRingSize];
    tail_.store(tail + 1, std::memory_order_release);
    return true;
}

}  // namespace helios::fw
