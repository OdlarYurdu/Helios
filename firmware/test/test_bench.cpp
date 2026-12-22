// Host tests for the bench shell (drivers/bench.*): the safety rules
// (igniter and contactors locked, time limits, speed and angle limits,
// empty line = stop) and the chain shell -> Actuators -> fake outputs.

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "actuators.h"
#include "bench.h"
#include "fw_test.h"
#include "helios/io.h"

using namespace helios;
using namespace helios::fw;

namespace {

struct Text : TextSink {
    std::string all;
    void write(const char* t) override { all += t; }
    bool has(const char* s) const { return all.find(s) != std::string::npos; }
    void clear() { all.clear(); }
};

struct FakeCan : CanBus {
    std::vector<CanFrame> tx;
    bool write(const CanFrame& f) override {
        tx.push_back(f);
        return true;
    }
    bool read(CanFrame&) override { return false; }
};

struct FakePwm : PwmOut {
    uint16_t us[8] = {};
    bool on[8] = {};
    void setPulseUs(uint8_t c, uint16_t u) override {
        us[c] = u;
        on[c] = true;
    }
    void disable(uint8_t c) override {
        on[c] = false;
        us[c] = 0;
    }
};

struct FakePort : OutputPort {
    uint16_t bits = 0;
    void write(uint16_t b) override { bits = b; }
};

// Bench firmware loop on the PC: shell -> Actuators -> fakes.
struct Bench {
    Text text;
    BenchShell shell{text};
    FakeCan can1, can2;
    FakePwm pwm;
    FakePort port;
    Actuators act{can1, can2, pwm, port};
    Snapshot snap;
    BenchStatus st;
    uint32_t ms = 0;

    Bench() { snap.inputs = static_cast<uint16_t>(bit(in::SAFE_CHAIN) | bit(in::VALVES_SW) | bit(in::WDT_OK)); }
    void type(const char* line) { shell.line(line, ms, snap, st); }
    void run(uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            ++ms;
            shell.tick(ms, snap, st.actuatorHealth);
            act.update(ms, shell.command(), snap);
        }
    }
};

}  // namespace

TEST(igniter_and_contactors_are_locked_off) {
    Bench b;
    const char* locked[] = {"out E1 on", "out e1 on", "out K1 on", "out K2 on"};
    for (const char* l : locked) {
        b.text.clear();
        b.type(l);
        CHECK(b.text.has("REFUSED"));
        CHECK(b.shell.outputs() == 0);
    }
    b.run(10);
    CHECK(b.port.bits == 0);
    for (uint8_t o = 0; o < out::COUNT; ++o) {
        const bool isLocked = o == out::E1_IGNITER || o == out::K1_CONTACTOR || o == out::K2_CONTACTOR;
        CHECK(BenchShell::outputAllowed(o) == !isLocked);
    }
}

TEST(valve_on_reaches_the_driver_and_times_out) {
    Bench b;
    b.type("out V10 on");
    b.run(1);
    CHECK(b.port.bits == bit(out::V10_LOX_MAIN));
    CHECK(b.text.has("V10"));
    b.run(4998);
    CHECK(b.port.bits == bit(out::V10_LOX_MAIN));
    b.run(2);
    CHECK(b.port.bits == 0);
    CHECK(b.text.has("V10 off (5 s limit)"));
}

TEST(output_off_and_power_note) {
    Bench b;
    b.snap.inputs = bit(in::SAFE_CHAIN);  // VALVES switch off
    b.type("out V15 on");
    CHECK(b.text.has("no power"));
    CHECK(b.text.has("VALVES switch on"));
    b.type("out V15 off");
    b.run(1);
    CHECK(b.port.bits == 0);
    b.text.clear();
    b.type("out V99 on");
    CHECK(b.text.has("usage"));
    b.type("out V10 maybe");
    CHECK(b.shell.outputs() == 0);
}

TEST(empty_line_and_stop_switch_everything_off) {
    Bench b;
    b.type("out V1 on");
    b.type("out HL1 on");
    b.type("pump 1 2");
    b.type("servo 2 4");
    b.run(5);
    CHECK(b.port.bits != 0);
    CHECK(b.shell.command().state == State::Armed);
    b.type("");
    b.run(1);
    CHECK(b.port.bits == 0);
    CHECK(b.shell.command().state == State::Safe);
    CHECK(b.shell.command().pumpKrpm[0] == 0.0f);
    CHECK(b.text.has("ALL OFF (empty line)"));

    b.type("out V4 on");
    b.type("stop");
    CHECK(b.shell.outputs() == 0);
}

TEST(pump_speed_and_time_limits) {
    Bench b;
    b.type("pump 1 5");
    CHECK(b.text.has("REFUSED"));
    CHECK(b.shell.command().pumpKrpm[0] == 0.0f);
    b.type("pump 3 1");
    CHECK(b.text.has("usage"));
    b.type("pump 2 2.5");
    const ActuatorCommand c = b.shell.command();
    CHECK(c.state == State::Armed && c.pumpKrpm[1] == 2.5f && c.pumpKrpm[0] == 0.0f);
    b.run(20);
    CHECK(b.act.vesc(1).commandKrpm == 2.5f);  // set point really sent to VESC 2 (second bus of this test rig)
    CHECK(!b.can2.tx.empty());
    b.run(3000);
    CHECK(b.shell.command().pumpKrpm[1] == 0.0f);
    CHECK(b.shell.command().state == State::Safe);
    CHECK(b.text.has("pump 2 stop (3 s limit)"));
}

TEST(pump_and_its_precharge_relay_never_on_together) {
    Bench b;
    b.type("out KP1 on");
    b.text.clear();
    b.type("pump 1 2");
    CHECK(b.text.has("REFUSED: KP1 is on"));
    CHECK(b.shell.command().pumpKrpm[0] == 0.0f);
    b.type("pump 2 2");  // other pump, other relay: fine
    CHECK(b.shell.command().pumpKrpm[1] == 2.0f);
    b.text.clear();
    b.type("out KP2 on");
    CHECK(b.text.has("REFUSED: pump 2 is running"));
    CHECK((b.shell.outputs() & bit(out::KP2_PRECHARGE)) == 0);
    b.type("out KP1 off");
    b.type("pump 1 2");
    CHECK(b.shell.command().pumpKrpm[0] == 2.0f);
    b.type("pump 2 0");
    b.type("out KP2 on");
    CHECK((b.shell.outputs() & bit(out::KP2_PRECHARGE)) != 0);
}

TEST(servo_angle_limit_and_release) {
    Bench b;
    b.type("servo 1 25");
    CHECK(b.text.has("REFUSED"));
    CHECK(b.shell.command().state == State::Safe);
    b.type("servo 1 -6");
    CHECK(b.shell.command().tvcDeg[0] == -6.0f);
    b.run(50);
    CHECK(b.pwm.on[0]);  // servo powered
    b.type("servo 1 off");
    b.run(5);
    CHECK(!b.pwm.on[0]);  // limp again in SAFE
    b.type("servo 2 3");
    b.run(10000);
    CHECK(b.text.has("servo 2 released (10 s limit)"));
    CHECK(b.shell.command().state == State::Safe);
}

TEST(read_watch_and_inputs) {
    Bench b;
    b.snap.value[ch::PT28] = 1.25f;
    b.snap.status[ch::PT28] = static_cast<uint8_t>(ChannelStatus::Ok);
    b.snap.status[ch::PT29_1] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    b.type("read pt-28");
    CHECK(b.text.has("PT-28"));
    CHECK(b.text.has("1.250"));
    b.text.clear();
    b.type("read");
    CHECK(b.text.has("PT-29-1"));
    CHECK(b.text.has(statusText(ChannelStatus::WireBroken)));
    b.type("read XX-99");
    CHECK(b.text.has("no channel 'XX-99'"));

    b.text.clear();
    b.type("watch PT-28");
    CHECK(b.shell.watching());
    b.run(1000);
    size_t lines = 0;
    for (size_t p = b.text.all.find("PT-28"); p != std::string::npos; p = b.text.all.find("PT-28", p + 1)) ++lines;
    CHECK(lines >= 5 && lines <= 6);  // 5 per second
    b.type("help");                   // any line stops it
    CHECK(!b.shell.watching());

    b.text.clear();
    b.type("inputs");
    CHECK(b.text.has("SAFE") && b.text.has("ARM"));
}

TEST(status_shows_chips_card_and_limits) {
    Bench b;
    b.st.adcReady[0] = true;
    b.st.adcSamples[0] = 1234;
    b.st.rtdReady[2] = true;
    b.st.sdMounted = true;
    b.st.limits.source = LimitsSource::File;
    b.st.limits.error = LimitsError::UnknownKey;
    b.st.limitsParse.error = LimitsError::UnknownKey;
    b.st.limitsParse.line = 40;
    std::strcpy(b.st.limitsParse.key, "tank.band_hi_bar");
    b.type("status");
    CHECK(b.text.has("AFE-S1 (ADS131M08)  OK"));
    CHECK(b.text.has("AFE-S5 (ADS131M08)  NO ANSWER"));
    CHECK(b.text.has("+5V_REF (S3 CH6): NOT VALID"));
    CHECK(b.text.has("LC  (ADS1220)  L.0-L.2: -- -- --"));
    CHECK(b.text.has("Actuators: OK"));
    CHECK(b.text.has("IEPE bias PT-28D (D.6): no reading"));
    b.text.clear();
    b.st.iepeBiasV[0] = 10.2f;
    b.st.iepeBiasV[1] = 22.6f;
    b.st.iepeShortBelowV = 3.0f;
    b.st.iepeOpenAboveV = 20.0f;
    b.type("status");
    CHECK(b.text.has("IEPE bias PT-28D (D.6): 10.20 V  OK"));
    CHECK(b.text.has("IEPE bias VT-33 (D.7): 22.60 V  OPEN"));
    b.st.iepeBiasV[0] = -1.0f;
    b.st.iepeBiasV[1] = -1.0f;
    b.text.clear();
    b.st.actuatorHealth = act::OutputsLost;
    b.type("status");
    CHECK(b.text.has("Actuators: [output stage (A20) not answering"));
    CHECK(b.text.has("-- -- OK --"));
    CHECK(b.text.has("line 40 (tank.band_hi_bar)"));
    CHECK(b.text.has("REFUSE ARM"));

    b.text.clear();
    b.st.limits = LimitsInfo{};
    b.st.limits.source = LimitsSource::File;
    b.st.limits.version = 3;
    b.st.limits.crc = 0xCCB822EBu;
    b.type("status");
    CHECK(b.text.has("version 3, CRC CCB822EB - OK"));

    b.text.clear();
    b.type("frobnicate");
    CHECK(b.text.has("unknown command"));
}

TEST(wdt_trip_holds_kicks_until_the_latch_trips) {
    Bench b;
    b.type("wdt");
    CHECK(b.text.has("OK (WDT OK on)"));
    b.type("out V10 on");
    CHECK(b.shell.outputs() == bit(out::V10_LOX_MAIN));
    b.text.clear();
    b.type("wdt trip");
    CHECK(b.shell.kickPaused());
    CHECK(b.text.has("Kick stopped"));
    b.run(60);
    CHECK(b.shell.kickPaused());  // WDT OK still on: still waiting
    b.snap.inputs = static_cast<uint16_t>(b.snap.inputs & ~bit(in::WDT_OK));  // U9 tripped
    b.run(2);
    CHECK(!b.shell.kickPaused());
    CHECK(b.text.has("WATCHDOG TRIPPED") && b.text.has("61 ms"));
    CHECK(b.shell.outputs() == 0);  // nothing comes back after S2
    b.text.clear();
    b.type("wdt trip");
    CHECK(b.text.has("already tripped") && !b.shell.kickPaused());
    b.type("wdt");
    CHECK(b.text.has("TRIPPED - press S2"));
}

TEST(wdt_trip_fails_without_a_trip_and_needs_a20_a21) {
    Bench b;
    b.type("wdt trip");
    b.run(499);
    CHECK(b.shell.kickPaused());
    b.run(1);
    CHECK(!b.shell.kickPaused());
    CHECK(b.text.has("FAIL: WDT OK still on 500 ms"));

    b.text.clear();
    b.type("wdt trip");
    b.type("");  // empty line = stop all, kicking again
    CHECK(!b.shell.kickPaused());
    CHECK(b.text.has("cancelled"));

    b.text.clear();
    b.st.actuatorHealth = act::InputsLost;
    b.type("wdt trip");
    CHECK(!b.shell.kickPaused() && b.text.has("A21 not answering"));
    b.st.actuatorHealth = act::OutputsLost;
    b.type("wdt trip");
    CHECK(!b.shell.kickPaused() && b.text.has("A20 not answering"));
    b.st.actuatorHealth = 0;
    b.type("wdt frob");
    CHECK(b.text.has("usage: wdt"));
}

// A21 lost during the test: every input reads off, WDT OK too. That was told as
// "WATCHDOG TRIPPED", a passed test of a latch nobody had seen trip.
TEST(wdt_trip_gives_no_result_when_a21_is_lost) {
    Bench b;
    b.type("wdt trip");
    b.run(20);
    CHECK(b.shell.kickPaused());
    b.st.actuatorHealth = act::InputsLost;
    b.snap.inputs = 0;
    b.run(1);
    CHECK(!b.shell.kickPaused());
    CHECK(b.text.has("NO RESULT") && !b.text.has("TRIPPED"));
}

TEST(line_reader_handles_cr_lf_and_backspace) {
    LineReader r;
    std::vector<std::string> lines;
    auto feed = [&](const char* s) {
        for (; *s; ++s) {
            const char* l = nullptr;
            if (r.feed(*s, l)) lines.push_back(l);
        }
    };
    feed("out V10 on\r\n");          // CR LF: one line, not one + an empty "stop all"
    feed("read\n");                   // LF only
    feed("pump 1 2\r");               // CR only
    feed("\r\n");                     // a real empty line
    feed("stpo\b\bop\r\n");             // backspace
    CHECK(lines.size() == 5);
    if (lines.size() == 5) {
        CHECK(lines[0] == "out V10 on");
        CHECK(lines[1] == "read");
        CHECK(lines[2] == "pump 1 2");
        CHECK(lines[3].empty());
        CHECK(lines[4] == "stop");
    }
}

TEST_MAIN()
