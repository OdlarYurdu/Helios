// HELIOS 1 PCU — interrupt + DMA reading of the five ADS131M08 at full rate.
//
// The fast board (F below; S3 with the chamber pressure since sensor list
// Rev B, 8 kSPS; the scheduler also runs it at 32 kSPS) paces the bus.
// Polling from loop() does not keep up with that, so once the chips are
// configured the main SPI bus belongs to this scheduler:
//
//   F DRDY falling edge (interrupt) -> onFastDrdy() -> DMA reads F's frame
//   DMA done (interrupt)            -> onDone(): frame into the ring buffer,
//                                      then read ONE S board whose DRDY is low
//   loop()                          -> pop() frames, parse and use them
//
// A 30-byte frame at 20 MHz takes ~12 µs, so one F frame plus one S frame
// fit in each 31.25 µs F period. The S boards (2 kSPS) keep DRDY low for
// 500 µs, so all four are read long before their next sample.
//
// If the F board is not running (missing, re-configured, or its DRDY line is
// broken), service() from loop() reads the S boards instead, so they never
// depend on F.
//
// Only atomics, no locks: the ISR side writes the ring head, loop() the tail.
// No Arduino, no heap; host tests drive it with a fake bus.
#pragma once

#include <atomic>
#include <cstdint>

#include "ads131m08.h"
#include "async_spi.h"
#include "hal.h"

namespace helios::fw {

class AdcScheduler {
public:
    static constexpr int kChips = 5;
    static constexpr int kRingSize = 512;  // ~14 ms of F + S frames

    struct Frame {
        uint8_t chip;
        uint8_t bytes[Ads131m08::kFrameBytes];
    };

    // drdy[i]: DRDY line of chip i (active low). fastChip: the one whose DRDY
    // edge drives onFastDrdy().
    AdcScheduler(AsyncSpiBus& bus, DigitalIn* const drdy[kChips], uint8_t fastChip);

    // Which chips may be read (bit per chip). Set by the frontend after begin().
    void setEnabled(uint8_t mask) { enabled_.store(mask); }
    uint8_t enabled() const { return enabled_.load(); }

    // start(): accept interrupts. stop(): refuse new transfers and wait for
    // the one in flight to finish, so the caller may use the bus directly.
    void start();
    void stop();
    bool running() const { return running_.load(); }

    // Interrupt side.
    void onFastDrdy();
    void onDone();

    // loop() side. fastStalled: no F frame came for a while (F board dead
    // or its DRDY line broken): then read the S boards from here.
    void service(bool fastStalled = false);
    bool pop(Frame& f);

    // Diagnostics.
    uint32_t transfers() const { return transfers_.load(); }
    uint32_t overruns() const { return overruns_.load(); }  // F edge while bus busy (late, not lost)
    uint32_t dropped() const { return dropped_.load(); }    // ring full: frame lost
    bool busy() const { return busy_.load(); }

private:
    bool tryStart(uint8_t chip);
    bool startSlowIfReady();
    bool isEnabled(uint8_t chip) const { return (enabled_.load() >> chip) & 1u; }

    AsyncSpiBus& bus_;
    DigitalIn* drdy_[kChips];
    uint8_t fast_;
    uint8_t tx_[Ads131m08::kFrameBytes];
    uint8_t rx_[Ads131m08::kFrameBytes];
    uint8_t current_ = 0;
    uint8_t nextSlow_ = 0;

    std::atomic<bool> busy_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> fastPending_{false};
    std::atomic<uint8_t> enabled_{0};

    Frame ring_[kRingSize];
    std::atomic<uint32_t> head_{0};  // written by the interrupt side
    std::atomic<uint32_t> tail_{0};  // written by loop()

    std::atomic<uint32_t> transfers_{0};
    std::atomic<uint32_t> overruns_{0};
    std::atomic<uint32_t> dropped_{0};
};

}  // namespace helios::fw
