#include "ad7606.h"

#include <cstring>

namespace helios::fw {

void Ad7606::reset(DigitalOut& rst, Clock& clock) {
    rst.write(true);
    clock.delayMicros(1);
    rst.write(false);
    clock.delayMicros(25);
}

void Ad7606::stop() {
    running_.store(false);
    while (busy_.load()) bus_.spin();
}

void Ad7606::onBusy() {
    if (!running_.load()) return;
    bool idle = false;
    if (!busy_.compare_exchange_strong(idle, true)) {
        overruns_.fetch_add(1);
        return;
    }
    bus_.start(0, tx_, rx_, kFrameBytes);
}

void Ad7606::onDone() {
    const uint32_t head = head_.load(std::memory_order_relaxed);
    if (head - tail_.load(std::memory_order_acquire) >= kRingSize) {
        dropped_.fetch_add(1);
    } else {
        std::memcpy(ring_[head % kRingSize].bytes, rx_, kFrameBytes);
        head_.store(head + 1, std::memory_order_release);
        frames_.fetch_add(1);
    }
    busy_.store(false);
}

void Ad7606::decode(const uint8_t frame[kFrameBytes], int16_t raw[kChannels]) {
    for (int i = 0; i < kChannels; ++i)
        raw[i] = static_cast<int16_t>(static_cast<uint16_t>((frame[2 * i] << 8) | frame[2 * i + 1]));
}

bool Ad7606::pop(int16_t raw[kChannels]) {
    const uint32_t tail = tail_.load(std::memory_order_relaxed);
    if (tail == head_.load(std::memory_order_acquire)) return false;
    decode(ring_[tail % kRingSize].bytes, raw);
    tail_.store(tail + 1, std::memory_order_release);
    return true;
}

}  // namespace helios::fw
