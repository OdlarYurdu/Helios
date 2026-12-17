// Analog Devices AD7606 — 8-channel, 16-bit, simultaneous-sampling SAR ADC
// (A10, wiring schematic Rev B.4, sheet SENS_FAST). Reads the dynamic
// channels: PT-28D (D.0), VT-33 (D.1), VT-12-1/2 (D.2/3), VT-19-1/2 (D.4/5),
// and the IEPE bias of PT-28D / VT-33 through R70 / R71 (D.6/7).
//
// It has SPI0 to itself, read-only (DOUTA only, MOSI not connected):
//   FAST_CONVST (pin 28)  a hardware PWM starts a conversion on all 8 inputs
//                         at the sample rate (20 kSPS)
//   BUSY (DRDY_F, pin 9)  falls when the conversion is done -> onBusy():
//                         DMA clocks the 16 bytes (8 x 16 bit, CH1 first)
//   DMA done              -> onDone(): the frame into the ring
//   loop()                -> pop() frames
// RANGE pin = +-5 V, OS pins = no oversampling (set on the module).
// FAST_RST (pin 31): a high pulse after power-up (reset()).
//
// No Arduino, no heap; the host tests drive it with a fake bus.
#pragma once

#include <atomic>
#include <cstdint>

#include "async_spi.h"
#include "hal.h"

namespace helios::fw {

class Ad7606 {
public:
    static constexpr int kChannels = 8;
    static constexpr int kFrameBytes = 2 * kChannels;
    static constexpr int kRingSize = 2048;  // ~100 ms at 20 kSPS
    static constexpr float kRangeV = 5.0f;  // RANGE pin low: +-5 V

    explicit Ad7606(AsyncSpiBus& bus) : bus_(bus) {}

    // FAST_RST high for > 50 ns, then 25 µs before the first conversion.
    static void reset(DigitalOut& rst, Clock& clock);

    void start() { running_.store(true); }
    void stop();
    bool running() const { return running_.load(); }

    // Interrupt side.
    void onBusy();
    void onDone();

    // loop() side. raw: the 8 conversions, two's complement.
    bool pop(int16_t raw[kChannels]);

    static float volts(int16_t raw) { return static_cast<float>(raw) * (kRangeV / 32768.0f); }
    static void decode(const uint8_t frame[kFrameBytes], int16_t raw[kChannels]);

    // Diagnostics.
    uint32_t frames() const { return frames_.load(); }
    uint32_t overruns() const { return overruns_.load(); }  // BUSY while the last frame was still on the bus: lost
    uint32_t dropped() const { return dropped_.load(); }    // ring full: lost
    bool busy() const { return busy_.load(); }

private:
    AsyncSpiBus& bus_;
    uint8_t tx_[kFrameBytes] = {};
    uint8_t rx_[kFrameBytes] = {};
    std::atomic<bool> busy_{false};
    std::atomic<bool> running_{false};

    struct Slot {
        uint8_t bytes[kFrameBytes];
    };
    Slot ring_[kRingSize];  // isr-ok: a slot is written before head_ is released, pop() reads only below head_
    std::atomic<uint32_t> head_{0};
    std::atomic<uint32_t> tail_{0};
    std::atomic<uint32_t> frames_{0};
    std::atomic<uint32_t> overruns_{0};
    std::atomic<uint32_t> dropped_{0};
};

}  // namespace helios::fw
