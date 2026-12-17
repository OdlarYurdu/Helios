// HELIOS 1 PCU — I2C master transfers on the i.MX RT1062 LPI2C with a hard
// time budget (the A20 output and A21 input stages, LPI2C1 on pins 18/19).
//
// Why not Wire: Teensy's Wire waits up to 16 ms for a free bus and then up to
// 50 ms for the transfer. Two such transfers in one tick (a shorted or stuck
// SDA, a slave holding the bus) pass the 57 ms hardware watchdog: U3 trips,
// the U9 latch cuts every output, and the loop that would have aborted in
// order (pumps down over CAN, the reason in the log) never runs.
//
// Here a transfer gives up after Lpi2cBudget (300 µs for a free bus, 1.5 ms
// in all; a normal 3-byte transfer at 400 kHz takes about 0.1 ms). A bus error
// or a time-out resets the master and clocks a stuck slave free (9 SCL pulses
// and a STOP on GPIO, about 0.15 ms). The stages count the failure and, after
// io.lost_after of them, report the output stage lost: the sequencer aborts
// (OutputStageLost) while the watchdog keeps being fed.
//
// The command sequence and the error handling follow WireIMXRT.cpp (Teensy
// core): START + address, TRANSMIT, repeated START, RECEIVE, STOP; on a NACK
// empty the FIFOs and queue a STOP; on arbitration lost or a FIFO error empty
// the FIFOs. Register access goes through Lpi2cPort, so the logic runs on the
// PC against a fake bus (firmware/test/test_lpi2c.cpp).
#pragma once

#include <cstddef>
#include <cstdint>

#include "i2c_bus.h"

namespace helios {
namespace fw {

// LPI2C register bits (i.MX RT1060 reference manual, LPI2C chapter; the
// Teensy glue checks them against imxrt.h).
namespace lpi2c {
constexpr uint32_t kMsrBbf = 1u << 25;   // bus busy
constexpr uint32_t kMsrMbf = 1u << 24;   // master busy (this master holds the bus)
constexpr uint32_t kMsrPltf = 1u << 13;  // a pin held low too long
constexpr uint32_t kMsrFef = 1u << 12;   // FIFO error
constexpr uint32_t kMsrAlf = 1u << 11;   // arbitration lost
constexpr uint32_t kMsrNdf = 1u << 10;   // NACK
constexpr uint32_t kMsrSdf = 1u << 9;    // STOP sent
constexpr uint32_t kMsrAllFlags = 0x00007F00u;
constexpr uint32_t kCmdTransmit = 0u << 8;
constexpr uint32_t kCmdReceive = 1u << 8;
constexpr uint32_t kCmdStop = 2u << 8;
constexpr uint32_t kCmdStart = 4u << 8;
constexpr uint32_t kTxFifo = 4;  // LPI2C1 command FIFO depth
}  // namespace lpi2c

// The registers of one LPI2C master, and the clock.
class Lpi2cPort {
public:
    virtual uint32_t status() = 0;                  // MSR
    virtual void clearStatus(uint32_t bits) = 0;    // MSR, write 1 to clear
    virtual uint32_t txCount() = 0;                 // commands waiting in the FIFO (MFSR)
    virtual uint32_t rxCount() = 0;                 // bytes received (MFSR)
    virtual void push(uint32_t command) = 0;        // MTDR
    virtual uint8_t pop() = 0;                      // MRDR
    virtual void flushFifos() = 0;                  // MCR RTF | RRF
    virtual uint32_t micros() = 0;
    // Master reset, 9 SCL pulses and a STOP on GPIO, master set up again.
    // Bounded: about 150 µs on the Teensy.
    virtual void recover() = 0;

protected:
    ~Lpi2cPort() = default;
};

struct Lpi2cBudget {
    uint32_t idleUs = 300;       // wait for a free bus (the LPI2C calls it idle after 150 µs high)
    uint32_t transferUs = 1500;  // the whole transfer, the wait for the bus included
};

class Lpi2cMaster : public I2cBus {
public:
    static constexpr size_t kMaxTx = 8;
    static constexpr size_t kMaxRx = 16;

    explicit Lpi2cMaster(Lpi2cPort& port, const Lpi2cBudget& budget = Lpi2cBudget{})
        : port_(port), budget_(budget) {}

    bool write(uint8_t addr, const uint8_t* data, size_t n) override;
    bool writeRead(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t n) override;

    // Since boot. A failure is a bus error or a time-out, each followed by a
    // recover(); a NACK is a device that did not answer (no recovery).
    uint32_t failures() const { return failures_; }
    uint32_t nacks() const { return nacks_; }
    // Longest transfer since the last takeWorstUs(), recovery included.
    uint32_t takeWorstUs() {
        const uint32_t w = worstUs_;
        worstUs_ = 0;
        return w;
    }

private:
    enum class Result : uint8_t { Ok, Nack, Fail };
    bool transfer(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t nrx);
    Result run(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t nrx, uint32_t t0);

    Lpi2cPort& port_;
    Lpi2cBudget budget_;
    uint32_t failures_ = 0;
    uint32_t nacks_ = 0;
    uint32_t worstUs_ = 0;
};

}  // namespace fw
}  // namespace helios
