// HELIOS 1 PCU — interrupt + DMA reading of the five ADS131M08 (AFE-S1..S5).
//
// Wiring schematic Rev B.4: all five sit on SPI1 behind the chip-select
// decoder U6, share one CLKIN (8.192 MHz) and one SYNC, and run at 4 kSPS.
// After the SYNC they convert at the same instant, so one DRDY edge says
// "all five have a new sample". Two boards bring their DRDY to the Teensy:
// AFE-S1 (DRDY_S, pin 34) and AFE-S2 (DRDY_S2, pin 38, the backup), so one
// dead board or broken DRDY line does not stop the other four.
//
//   DRDY edge (either line, interrupt) -> onDrdy(): a burst starts: DMA reads
//                                         the frame of every enabled board,
//                                         one after the other
//   DMA done (interrupt)               -> onDone(): frame into the ring, next
//                                         board, until the burst is complete
//   loop()                             -> pop() frames, parse and use them
//
// Both DRDY lines fall within a CLKIN period of each other: the second edge
// within kMinGapUs of the first is the same conversion and is ignored. A
// 30-byte frame at 20 MHz is ~13 µs, so a burst of five is ~70 µs of the
// 250 µs period.
//
// The same SPI1 also serves the slow chips (3 ADS1220, 7 MAX31865, 8
// MAX31856), from loop(). They take the bus with lockBus() between bursts;
// a DRDY that comes while a slow transfer is on the bus is kept and its
// burst starts as soon as the bus is free (a slow transfer is < 30 µs, well
// inside the 250 µs the ADCs keep their sample). SharedSpiDevice wraps a
// slow chip so its driver does this on its own.
//
// If both DRDY lines are dead (or the boards lost their configuration),
// service() from loop() reads a burst every period instead, so the data
// keeps coming (not sample-aligned, but every board still read).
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
    static constexpr int kRingSize = 1024;      // ~50 ms of bursts
    static constexpr uint32_t kPeriodUs = 250;  // 4 kSPS
    static constexpr uint32_t kMinGapUs = 125;  // two edges closer than this = one conversion
    static constexpr uint32_t kStallUs = 2000;  // no DRDY this long -> service() reads
    static constexpr uint32_t kStuckUs = 2000;  // a burst (~70 µs) not done after this long: its interrupt is lost

    struct Frame {
        uint8_t chip;
        uint8_t bytes[Ads131m08::kFrameBytes];
    };

    explicit AdcScheduler(AsyncSpiBus& bus);

    // Which chips are read (bit per chip). Set by the frontend after begin().
    void setEnabled(uint8_t mask) { enabled_.store(mask); }
    uint8_t enabled() const { return enabled_.load(); }

    // start(): accept interrupts. stop(): refuse new bursts and wait for the
    // one in flight to finish, so the caller may use the bus directly. false:
    // the bus is stuck (below), leave it alone.
    void start(uint32_t nowUs = 0);
    bool stop();
    bool running() const { return running_.load(); }

    // Interrupt side. line: 0 = DRDY_S (AFE-S1), 1 = DRDY_S2 (AFE-S2).
    void onDrdy(uint32_t nowUs, uint8_t line = 0);
    void onDone();

    // loop() side: slow chips on the same bus. lockBus() waits for a burst
    // in flight to finish and keeps new ones off the bus until unlockBus().
    // While the scheduler is stopped the bus is the caller's anyway.
    // false: the bus is stuck, no transfer.
    bool lockBus();
    void unlockBus();

    // A burst never finished (its DMA interrupt is lost). Nothing uses SPI1
    // again until a restart: every channel on it goes stale, so a running
    // test aborts in order (no healthy sensor) and ARM is refused. Waiting
    // for the interrupt without a limit ended in the watchdog instead.
    bool stuck() const { return stuck_.load(); }

    // loop() side: reads a burst itself when no DRDY came for kStallUs.
    void service(uint32_t nowUs);
    bool pop(Frame& f);

    // Diagnostics.
    uint32_t bursts() const { return bursts_.load(); }
    uint32_t transfers() const { return transfers_.load(); }
    uint32_t edges(uint8_t line) const { return edges_[line & 1].load(); }
    uint32_t delayed() const { return delayed_.load(); }      // DRDY while the bus was busy (late, not lost)
    uint32_t dropped() const { return dropped_.load(); }      // ring full: frame lost
    uint32_t polledBursts() const { return polled_.load(); }  // read by service(): no DRDY
    bool busy() const { return owner_.load() != kIdle; }

private:
    friend struct AdcSchedulerTestAccess;  // host tests: interleave the halves of unlockBus()
    enum : uint8_t { kIdle = 0, kBurst = 1, kSlow = 2 };
    bool releaseSlow();
    void runPending();
    bool startBurst();
    bool startFrom(uint8_t first);
    bool waited(uint32_t sinceUs);

    AsyncSpiBus& bus_;
    uint8_t tx_[Ads131m08::kFrameBytes];
    uint8_t rx_[Ads131m08::kFrameBytes];
    uint8_t current_ = 0;  // isr-ok: only touched by the side that holds owner_ (kBurst), one burst at a time

    std::atomic<uint8_t> owner_{kIdle};
    std::atomic<bool> running_{false};
    std::atomic<bool> pending_{false};
    std::atomic<bool> stuck_{false};
    std::atomic<uint8_t> enabled_{0};
    std::atomic<uint32_t> lastEdgeUs_{0};
    std::atomic<uint32_t> lastPollUs_{0};

    Frame ring_[kRingSize];  // isr-ok: a slot is written before head_ is released, pop() reads only below head_
    std::atomic<uint32_t> head_{0};  // written by the interrupt side
    std::atomic<uint32_t> tail_{0};  // written by loop()

    std::atomic<uint32_t> bursts_{0};
    std::atomic<uint32_t> transfers_{0};
    std::atomic<uint32_t> edges_[2] = {{0}, {0}};
    std::atomic<uint32_t> delayed_{0};
    std::atomic<uint32_t> dropped_{0};
    std::atomic<uint32_t> polled_{0};
};

// A slow chip on the scheduler's bus: every transfer takes the bus between
// two ADC bursts.
class SharedSpiDevice : public SpiDevice {
public:
    SharedSpiDevice(SpiDevice& chip, AdcScheduler& scheduler) : chip_(chip), sched_(scheduler) {}
    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        if (!sched_.lockBus()) {
            for (size_t i = 0; i < n; ++i) rx[i] = 0;  // as a chip that does not answer
            return;
        }
        chip_.transfer(tx, rx, n);
        sched_.unlockBus();
    }

private:
    SpiDevice& chip_;
    AdcScheduler& sched_;
};

}  // namespace helios::fw
