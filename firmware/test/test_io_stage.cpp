// Host tests for drivers/io_stage: the A20 output stage (TCA9555 + ADS7828
// current read-back + DO_EN) and the A21 input stage, on a fake I2C bus.

#include <cmath>
#include <cstring>

#include "fake_chips.h"
#include "fw_test.h"
#include "time_shift.h"
#include "helios/types.h"
#include "io_stage.h"

using namespace helios;
using namespace helios::fw;

namespace {

// TCA9555 and ADS7828 as seen on the wire.
struct FakeI2c : I2cBus {
    struct Tca {
        uint8_t addr = 0;
        bool present = true;
        uint8_t reg[8] = {0, 0, 0xFF, 0xFF, 0, 0, 0xFF, 0xFF};  // power-on: all inputs
        uint16_t pins = 0;  // input pin levels
        void reset() {
            const uint8_t d[8] = {0, 0, 0xFF, 0xFF, 0, 0, 0xFF, 0xFF};
            std::memcpy(reg, d, 8);
        }
    };
    Tca out{0x20}, in{0x21};
    bool adcPresent[2] = {true, true};  // ADS7828 0x48 (OUT0..7), 0x49 (OUT8..15)
    float isVolts[16] = {};  // IS voltage per output
    bool busDead = false;
    int transactions = 0;

    Tca* tca(uint8_t a) { return a == out.addr ? &out : a == in.addr ? &in : nullptr; }

    bool write(uint8_t addr, const uint8_t* d, size_t n) override {
        ++transactions;
        Tca* t = tca(addr);
        if (busDead || !t || !t->present || n < 1) return false;
        for (size_t i = 1; i < n; ++i) t->reg[(d[0] + i - 1) & 7] = d[i];
        return true;
    }
    bool writeRead(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t n) override {
        ++transactions;
        if (busDead || ntx < 1) return false;
        if (Tca* t = tca(addr)) {
            if (!t->present) return false;
            t->reg[0] = static_cast<uint8_t>(t->pins & 0xFF);
            t->reg[1] = static_cast<uint8_t>(t->pins >> 8);
            for (size_t i = 0; i < n; ++i) rx[i] = t->reg[(tx[0] + i) & 7];
            return true;
        }
        if ((addr == 0x48 || addr == 0x49) && adcPresent[addr - 0x48] && n == 2) {
            const uint8_t sel = (tx[0] >> 4) & 7;
            const int ch = ((sel >> 2) & 1) | ((sel & 3) << 1);
            const int idx = (addr - 0x48) * 8 + ch;
            int code = static_cast<int>(std::lround(isVolts[idx] / 2.5 * 4096.0));
            if (code > 4095) code = 4095;
            rx[0] = static_cast<uint8_t>(code >> 8);
            rx[1] = static_cast<uint8_t>(code);
            return true;
        }
        return false;
    }
    uint16_t outputs() const { return static_cast<uint16_t>(out.reg[2] | (out.reg[3] << 8)); }
    uint16_t config() const { return static_cast<uint16_t>(out.reg[6] | (out.reg[7] << 8)); }
};

struct Stage {
    FakeI2c bus;
    fake::OutPin doEn;
    OutputStage out{bus, doEn};
    uint32_t ms = 0;
    explicit Stage(uint32_t startMs = 0) : ms(startMs) { doEn.level = false; }
    void run(int n, uint16_t bits) {
        for (int i = 0; i < n; ++i) {
            ++ms;
            out.write(bits);
            out.service(ms);
        }
    }
    // A load on output i drawing amps (IS = amps / 1.25 A/V: k_ILIS 1500, 1.2 kOhm).
    void load(int i, float amps) { bus.isVolts[i] = amps / 1.25f; }
};

TEST(ads7828_channel_select) {
    // Single-ended: CH0 000, CH1 100, CH2 001, ..., CH7 111; PD = 11.
    CHECK(Ads7828::command(0) == 0x8C);
    CHECK(Ads7828::command(1) == 0xCC);
    CHECK(Ads7828::command(2) == 0x9C);
    CHECK(Ads7828::command(7) == 0xFC);
}

TEST(output_stage_starts_off_then_enables) {
    Stage s;
    CHECK(!s.doEn.level);  // DO_EN low until set up
    CHECK(s.out.begin(0));
    CHECK(s.doEn.level);
    CHECK(s.bus.config() == 0x0000 && s.bus.outputs() == 0);
    CHECK(s.out.health() == 0);
    s.run(1, 0x0103);
    CHECK(s.bus.outputs() == 0x0103);  // written in the same loop
}

TEST(output_stage_hold_for_watchdog_latch) {
    Stage s;
    s.out.begin(0);
    s.run(10, 0x0003);
    CHECK(s.doEn.level);
    s.out.hold(true);  // U9 tripped (WDT_OK low)
    CHECK(!s.doEn.level && s.out.held());
    s.run(200, 0x0003);  // retries and verifies never raise it
    CHECK(!s.doEn.level);
    CHECK(s.out.health() == 0);  // A20 itself is fine: main.cpp reports WdtLatched
    s.out.hold(false);  // S2 WDT RESET
    CHECK(s.doEn.level);
    CHECK(s.bus.outputs() == 0x0003);
}

TEST(output_stage_hold_while_lost_stays_low_after_release) {
    Stage s;
    s.bus.out.present = false;
    s.out.begin(0);
    s.out.hold(true);
    s.bus.out.present = true;
    s.run(150, 0x0001);  // set up again while held: DO_EN stays low
    CHECK(!s.doEn.level && !(s.out.health() & act::OutputsLost));
    s.out.hold(false);
    CHECK(s.doEn.level);
}

TEST(output_stage_missing_keeps_do_en_low_and_retries) {
    Stage s;
    s.bus.out.present = false;
    CHECK(!s.out.begin(0));
    CHECK(!s.doEn.level);
    CHECK(s.out.health() & act::OutputsLost);
    s.run(50, 0x0001);
    CHECK(!s.doEn.level);
    s.bus.out.present = true;
    s.run(120, 0x0001);
    CHECK(s.doEn.level && !(s.out.health() & act::OutputsLost));
    CHECK(s.bus.outputs() == 0x0001);
}

TEST(output_stage_lost_mid_run_drops_do_en) {
    Stage s;
    s.out.begin(0);
    s.run(10, 0x0003);
    s.bus.busDead = true;
    s.run(60, 0x0007);  // write fails, then the verify read fails
    CHECK(!s.doEn.level);
    CHECK(s.out.health() & act::OutputsLost);
    s.bus.busDead = false;
    s.run(150, 0x0007);
    CHECK(s.doEn.level && s.bus.outputs() == 0x0007);
}

// Lost: every output is off for the whole retryMs, not one tick. A valve that
// clicks open again after 1 ms on a bad bus is worse than one that stays shut.
TEST(output_stage_lost_stays_off_for_the_retry_time) {
    Stage s;
    s.out.begin(0);
    s.run(200, 0x0003);
    s.bus.busDead = true;
    int n = 0;
    while (s.doEn.level && n < 100) {
        s.run(1, 0x0003);
        ++n;
    }
    CHECK(n < 40);  // a dead bus is seen within the verify and sense times
    s.bus.busDead = false;
    int low = 0;
    while (!s.doEn.level && low < 1000) {
        s.run(1, 0x0003);
        ++low;
    }
    CHECK(low == OutputStageConfig{}.retryMs);
    CHECK(s.bus.outputs() == 0x0003);
}

// One ADS7828 (current read-back only) stops answering, A20's expander is
// fine: the outputs stay on. Before, this counted as "A20 lost": DO_EN fell
// within 24 ms, the burn aborted and the valves then chattered at 10 Hz.
TEST(output_stage_keeps_its_outputs_without_a_current_read_back_chip) {
    for (int chip : {0, 1}) {
        Stage s;
        s.out.begin(0);
        for (int i = 0; i < 16; ++i) s.load(i, 0.6f);
        s.load(8 * chip, 0.0f);            // open load on the chip that will fail
        s.load(8 * (1 - chip) + 1, 0.0f);  // and one on the other chip
        s.run(400, 0xFFFF);
        const uint16_t own = static_cast<uint16_t>(1u << (8 * chip));
        const uint16_t other = static_cast<uint16_t>(1u << (8 * (1 - chip) + 1));
        CHECK(s.out.openLoad() == (own | other));
        s.bus.adcPresent[chip] = false;
        bool on = true, lost = false;
        for (int t = 0; t < 2000; ++t) {
            s.run(1, 0xFFFF);
            on = on && s.doEn.level;
            lost = lost || (s.out.health() & act::OutputsLost);
        }
        CHECK(on);
        CHECK(!lost);
        CHECK(s.out.senseLost(chip) && !s.out.senseLost(1 - chip));
        CHECK(s.out.openLoad() == other);  // no stale report from the dead chip
        CHECK(s.out.currentA(8 * chip + 1) == 0.0f);
        // The other chip is still read: a coil that opens now is reported.
        s.load(8 * (1 - chip) + 2, 0.0f);
        s.run(400, 0xFFFF);
        CHECK(s.out.openLoad() == (other | (1u << (8 * (1 - chip) + 2))));
        // Back again: its reports too.
        s.bus.adcPresent[chip] = true;
        s.run(600, 0xFFFF);
        CHECK(!s.out.senseLost(chip));
        CHECK(s.out.openLoad() & own);
    }
}

// A20's expander dies while a read-back chip is already dead: still lost.
TEST(output_stage_lost_is_seen_with_a_read_back_chip_dead) {
    Stage s;
    s.out.begin(0);
    s.bus.adcPresent[0] = s.bus.adcPresent[1] = false;
    s.run(500, 0x0003);
    CHECK(s.doEn.level);
    s.bus.out.present = false;
    s.run(60, 0x0003);
    CHECK(!s.doEn.level && (s.out.health() & act::OutputsLost));
}

TEST(output_stage_expander_reset_is_reported) {
    Stage s;
    s.out.begin(0);
    s.run(10, 0x0010);
    s.bus.out.reset();  // brown-out: every pin back to input
    s.run(60, 0x0010);
    CHECK(s.out.health() & act::OutputsLost);  // the valves may have dropped
    s.run(150, 0x0010);
    CHECK(!(s.out.health() & act::OutputsLost));
    CHECK(s.bus.config() == 0 && s.bus.outputs() == 0x0010);
}

TEST(output_stage_current_read_back) {
    Stage s;
    s.out.begin(0);
    s.load(0, 0.6f);   // V10 coil, 15 W
    s.load(1, 0.0f);   // V15 coil open
    s.load(5, 10.0f);  // OUT5: IS at the fault level
    s.run(400, 0x0023);
    CHECK_NEAR(s.out.currentA(0), 0.6f, 0.01f);
    CHECK(s.out.openLoad() == 0x0002);
    CHECK(s.out.faults() == 0x0020);
    CHECK(s.out.health() == (act::OutputOpenLoad | act::OutputFault));
    // An output that is off is never "open".
    s.run(100, 0x0001);
    CHECK(!(s.out.health() & act::OutputOpenLoad));
    // Not yet settled after switching on: no open-load report.
    s.run(50, 0x0003);
    CHECK(!(s.out.openLoad() & 0x0002));
}

TEST(output_stage_no_open_load_without_supply_or_drive) {
    Stage s;
    s.out.begin(0);
    s.load(0, 0.0f);  // V10 on, but it draws nothing: no power reaches it
    // VALVES switch off: the output has no supply, so no current is expected.
    s.out.setSupplied(static_cast<uint16_t>(~0x0001u));
    s.run(400, 0x0001);
    CHECK(s.out.openLoad() == 0 && !(s.out.health() & act::OutputOpenLoad));
    // Supply back: the settle time starts now, then an open coil is reported.
    s.out.setSupplied(0xFFFF);
    s.run(100, 0x0001);
    CHECK(!(s.out.health() & act::OutputOpenLoad));
    s.run(300, 0x0001);
    CHECK(s.out.health() & act::OutputOpenLoad);
    // Watchdog latch: DO_EN held low, every output dead: not "open load".
    s.out.hold(true);
    s.run(100, 0x0001);
    CHECK(!(s.out.health() & act::OutputOpenLoad));
    // Released with a healthy coil: settles, then no report.
    s.out.hold(false);
    s.load(0, 0.6f);
    s.run(400, 0x0001);
    CHECK(!(s.out.health() & act::OutputOpenLoad));
}

// An open coil reported, the output off for a moment (shorter than one
// read-back round, so its channel is not read while off), then on again:
// the settle time starts again and nothing is reported until it is over.
// Before the fix the old open-load bit showed at once on switch-on.
TEST(output_stage_open_load_waits_for_the_settle_time_after_switch_on) {
    Stage s;
    s.out.begin(0);
    s.load(0, 0.0f);
    s.run(400, 0x0001);
    CHECK(s.out.health() & act::OutputOpenLoad);
    s.run(1, 0x0000);
    s.run(1, 0x0001);
    CHECK(!(s.out.health() & act::OutputOpenLoad));
    s.run(150, 0x0001);
    CHECK(!(s.out.health() & act::OutputOpenLoad));
    s.run(250, 0x0001);
    CHECK(s.out.health() & act::OutputOpenLoad);  // still open: reported again after the settle time
}

TEST(input_stage_reads_on_interrupt_and_poll) {
    FakeI2c bus;
    fake::Pin irq;  // high: nothing changed
    InputStage in(bus, &irq);
    CHECK(in.begin(0));
    CHECK(bus.in.reg[6] == 0xFF && bus.in.reg[7] == 0xFF);
    bus.in.pins = 0x00C0;
    CHECK(in.read(1) == 0);       // no INT, poll not due
    irq.level = false;            // input changed
    CHECK(in.read(2) == 0x00C0);
    irq.level = true;
    bus.in.pins = 0x00C1;
    CHECK(in.read(5) == 0x00C0);
    CHECK(in.read(12) == 0x00C1);  // poll
    // Not answering: every input reads off, then it comes back.
    bus.in.present = false;
    for (uint32_t t = 30; t < 70; t += 10) in.read(t);
    CHECK(in.lost() && in.read(70) == 0);
    bus.in.present = true;
    in.read(200);
    CHECK(!in.lost() && in.read(201) == 0x00C1);
}


// The output and input stages from clock 0 and with millis() wrapping in the
// open-load settle time, in the retry after a dead bus and in the read-back
// after it: every millisecond must look the same.
timeshift::Trace stageRun(uint32_t startMs) {
    Stage s(startMs);
    InputStage in(s.bus, nullptr);
    timeshift::Trace t;
    s.out.begin(startMs);
    in.begin(startMs);
    s.load(0, 1.0f);  // output 1 drives a 1 A valve; output 2 is open
    auto run = [&](int n, uint16_t bits) {
        for (int i = 0; i < n; ++i) {
            s.run(1, bits);
            const uint16_t inputs = in.read(s.ms);
            t.push_back(timeshift::row("en %d health %04x out %04x in %04x lost %d", s.doEn.level ? 1 : 0,
                                       static_cast<unsigned>(s.out.health()), static_cast<unsigned>(s.bus.outputs()),
                                       static_cast<unsigned>(inputs), in.lost() ? 1 : 0));
        }
    };
    run(50, 0x0001);
    s.bus.in.pins = 0x0041;
    run(400, 0x0003);  // output 2 switched on: open load after the settle time
    s.bus.busDead = true;
    run(60, 0x0003);
    s.bus.busDead = false;
    run(200, 0x0003);
    run(1, 0x0000);
    run(400, 0x0003);
    return t;
}

TEST(io_stages_are_the_same_across_the_ms_wrap) {
    const timeshift::Trace base = stageRun(0);
    CHECK(base[440].find("health 0000") == std::string::npos);  // the open load was reported
    const uint32_t starts[] = {timeshift::msWrapAfter(200), timeshift::msWrapAfter(480), timeshift::msWrapAfter(560),
                               timeshift::msWrapAfter(800)};
    for (uint32_t st : starts) {
        const std::string diff = timeshift::firstDifference(base, stageRun(st), st);
        if (!diff.empty()) std::printf("    start %lu: %s\n", static_cast<unsigned long>(st), diff.c_str());
        CHECK(diff.empty());
    }
}

}  // namespace

TEST_MAIN()
