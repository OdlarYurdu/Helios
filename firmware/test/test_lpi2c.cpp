// Host tests for drivers/lpi2c_master: I2C transfers with a time budget, on a
// fake LPI2C master (time in µs moves on with every clock read).

#include <deque>
#include <vector>

#include "fake_chips.h"
#include "fw_test.h"
#include "io_stage.h"
#include "lpi2c_master.h"

using namespace helios;
using namespace helios::fw;
using namespace helios::fw::lpi2c;

namespace {

// The LPI2C as the driver sees it: commands run at once unless the bus hangs.
struct FakeLpi2c : Lpi2cPort {
    uint32_t now = 1000;
    bool busBusy = false;   // another device holds the bus (BBF without MBF)
    bool hang = false;      // the commands never go out (no STOP, ever)
    bool nack = false;      // nobody answers the address
    bool pinLow = false;    // SDA or SCL held low: PLTF
    bool healedByRecover = true;
    uint32_t flags = 0;
    uint32_t pending = 0;  // commands stuck in the FIFO while hanging
    std::vector<uint32_t> pushed;
    std::deque<uint8_t> rxq;
    std::vector<uint8_t> reply{0x12, 0x34, 0x56};
    int recoveries = 0;
    int flushes = 0;

    uint32_t status() override { return flags | (busBusy ? kMsrBbf : 0u); }
    void clearStatus(uint32_t bits) override { flags &= ~bits; }
    uint32_t txCount() override { return pending; }
    uint32_t rxCount() override { return static_cast<uint32_t>(rxq.size()); }
    void push(uint32_t c) override {
        pushed.push_back(c);
        if (pinLow) flags |= kMsrPltf;
        if (hang) {
            ++pending;
            return;
        }
        const uint32_t op = c & 0x700u;
        if (op == kCmdStart && nack) flags |= kMsrNdf;
        if (op == kCmdReceive)
            for (uint32_t i = 0; i <= (c & 0xFFu); ++i) rxq.push_back(reply[i % reply.size()]);
        if (op == kCmdStop) flags |= kMsrSdf;
    }
    uint8_t pop() override {
        const uint8_t b = rxq.front();
        rxq.pop_front();
        return b;
    }
    void flushFifos() override {
        ++flushes;
        pending = 0;
        rxq.clear();
    }
    uint32_t micros() override { return ++now; }
    void recover() override {
        ++recoveries;
        now += 150;  // 9 clocks and a STOP on GPIO, the master set up again
        flags = 0;
        pending = 0;
        if (healedByRecover) busBusy = hang = pinLow = false;
    }
};

}  // namespace

// The command sequence of WireIMXRT: START + address, the bytes, a repeated
// START for the read, RECEIVE n-1, STOP.
TEST(lpi2c_sends_the_wire_command_sequence) {
    FakeLpi2c bus;
    Lpi2cMaster m(bus);
    const uint8_t reg = 0x02;
    uint8_t rx[2] = {};
    CHECK(m.writeRead(0x20, &reg, 1, rx, 2));
    const std::vector<uint32_t> want{kCmdStart | 0x40u, kCmdTransmit | 0x02u, kCmdStart | 0x41u, kCmdReceive | 1u,
                                     kCmdStop};
    CHECK(bus.pushed == want);
    CHECK(rx[0] == 0x12 && rx[1] == 0x34);

    bus.pushed.clear();
    const uint8_t d[3] = {0x06, 0xAA, 0x55};
    CHECK(m.write(0x21, d, 3));
    const std::vector<uint32_t> want2{kCmdStart | 0x42u, kCmdTransmit | 0x06u, kCmdTransmit | 0xAAu,
                                      kCmdTransmit | 0x55u, kCmdStop};
    CHECK(bus.pushed == want2);
    CHECK(m.failures() == 0 && m.nacks() == 0 && bus.recoveries == 0);
    CHECK(m.takeWorstUs() < 50);
}

// A device that does not answer: empty the FIFOs and queue a STOP, as Wire
// does. Not a bus fault: no recovery.
TEST(lpi2c_nack_queues_a_stop_without_a_recovery) {
    FakeLpi2c bus;
    bus.nack = true;
    Lpi2cMaster m(bus);
    const uint8_t d[3] = {0x02, 0, 0};
    CHECK(!m.write(0x20, d, 3));
    CHECK(m.nacks() == 1 && m.failures() == 0);
    CHECK(bus.recoveries == 0 && bus.flushes == 1);
    CHECK(bus.pushed.back() == kCmdStop);
}

// Another device holds the bus: nothing is sent, the master gives up after
// idleUs and clocks the bus free. Wire waited 16 ms here.
TEST(lpi2c_busy_bus_gives_up_within_the_idle_budget) {
    FakeLpi2c bus;
    bus.busBusy = true;
    bus.healedByRecover = false;
    Lpi2cMaster m(bus);
    const uint8_t d[3] = {0x02, 0, 0};
    const uint32_t t0 = bus.now;
    CHECK(!m.write(0x20, d, 3));
    const uint32_t took = bus.now - t0;
    CHECK(bus.pushed.empty());
    CHECK(m.failures() == 1 && bus.recoveries == 1);
    CHECK(took <= Lpi2cBudget{}.idleUs + 150 + 5);
    CHECK(m.takeWorstUs() == took - 1);  // the last clock read was the measurement itself
}

// The transfer never finishes (a slave stretching the clock for ever, a
// stuck master): flush, STOP, recover after transferUs. Wire waited 50 ms.
TEST(lpi2c_transfer_that_never_ends_gives_up_within_the_budget) {
    FakeLpi2c bus;
    bus.hang = true;
    Lpi2cMaster m(bus);
    uint8_t rx[2] = {};
    const uint8_t reg = 0x00;
    const uint32_t t0 = bus.now;
    CHECK(!m.writeRead(0x21, &reg, 1, rx, 2));
    const uint32_t took = bus.now - t0;
    CHECK(took >= Lpi2cBudget{}.transferUs);
    CHECK(took <= Lpi2cBudget{}.transferUs + 150 + 5);
    CHECK(m.failures() == 1 && bus.recoveries == 1 && bus.flushes == 1);
    CHECK(bus.pushed.back() == kCmdStop);
    // Healed by the recovery: the next transfer works.
    CHECK(m.writeRead(0x21, &reg, 1, rx, 2));
    CHECK(m.failures() == 1);
}

// The hardware pin-low flag ends a transfer at once.
TEST(lpi2c_pin_low_flag_fails_at_once) {
    FakeLpi2c bus;
    bus.pinLow = true;
    bus.hang = true;
    Lpi2cMaster m(bus);
    const uint8_t d[1] = {0};
    const uint32_t t0 = bus.now;
    CHECK(!m.write(0x20, d, 1));
    CHECK(bus.now - t0 < 200);
    CHECK(m.failures() == 1 && bus.recoveries == 1);
}

TEST(lpi2c_refuses_transfers_longer_than_its_buffers) {
    FakeLpi2c bus;
    Lpi2cMaster m(bus);
    uint8_t big[Lpi2cMaster::kMaxTx + 1] = {};
    CHECK(!m.write(0x20, big, sizeof big));
    uint8_t rx[Lpi2cMaster::kMaxRx + 1] = {};
    CHECK(!m.writeRead(0x20, big, 1, rx, sizeof rx));
    CHECK(bus.pushed.empty() && m.failures() == 0);
}

// The whole I2C work of one tick on a dead bus, worst case: the A20 output
// stage and the A21 input stage both retrying their set-up, then the normal
// service. It must stay far below the 57 ms of the U3 watchdog (with Wire:
// up to 66 ms per transfer). The stages see failures, so A20 is reported lost
// and the sequencer aborts (OutputStageLost) while the loop keeps running.
TEST(lpi2c_dead_bus_tick_stays_far_below_the_watchdog) {
    for (const bool hangs : {false, true}) {  // bus held by someone else / transfers never end
        FakeLpi2c bus;
        bus.busBusy = !hangs;
        bus.hang = hangs;
        bus.healedByRecover = false;
        Lpi2cMaster m(bus);
        fake::OutPin doEn;
        OutputStage out(m, doEn, OutputStageConfig{});
        InputStage in(m, nullptr);
        uint32_t worstTickUs = 0;
        for (uint32_t ms = 0; ms < 1000; ++ms) {
            const uint32_t t0 = bus.now;
            if (ms == 0) {
                out.begin(ms);
                in.begin(ms);
            }
            out.write(0x0001);
            out.service(ms);
            in.read(ms);
            const uint32_t took = bus.now - t0;
            if (took > worstTickUs) worstTickUs = took;
        }
        std::printf("    worst tick, %s: %u us\n", hangs ? "transfers never end" : "bus held",
                    static_cast<unsigned>(worstTickUs));
        CHECK(worstTickUs < 5000);
        CHECK((out.health() & act::OutputsLost) != 0);
        CHECK(!doEn.level);
        CHECK(in.lost());
    }
}

TEST_MAIN()
