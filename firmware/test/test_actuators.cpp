// Host tests for the actuator drivers: VESC CAN frames, servo PWM, and the
// whole chain sequencer -> Actuators -> fake CAN/PWM -> plant model.

#include <cmath>
#include <cstring>
#include <deque>
#include <vector>

#include "plant.h"
#include "actuators.h"
#include "can_hub.h"
#include "fw_test.h"
#include "helios/limits.h"
#include "helios/redlines.h"
#include "servo.h"
#include "time_shift.h"
#include "vesc_can.h"

using namespace helios;
using namespace helios::fw;

namespace {

// ------------------------------------------------------------------ fakes --

struct FakeCan : CanBus {
    std::vector<CanFrame> tx;
    std::deque<CanFrame> rx;
    bool full = false;
    bool write(const CanFrame& f) override {
        if (full) return false;
        tx.push_back(f);
        return true;
    }
    bool read(CanFrame& f) override {
        if (rx.empty()) return false;
        f = rx.front();
        rx.pop_front();
        return true;
    }
};

struct FakePwm : PwmOut {
    uint16_t us[8] = {};
    bool on[8] = {};
    int disables = 0;
    void setPulseUs(uint8_t c, uint16_t u) override { us[c] = u; on[c] = true; }
    void disable(uint8_t c) override { on[c] = false; us[c] = 0; ++disables; }
};

struct FakePort : OutputPort {
    uint16_t bits = 0;
    void write(uint16_t b) override { bits = b; }
};

int32_t i32(const uint8_t* b) {
    return static_cast<int32_t>((static_cast<uint32_t>(b[0]) << 24) | (static_cast<uint32_t>(b[1]) << 16) |
                                (static_cast<uint32_t>(b[2]) << 8) | b[3]);
}

void putI16(uint8_t* b, int v) {
    b[0] = static_cast<uint8_t>((v >> 8) & 0xFF);
    b[1] = static_cast<uint8_t>(v & 0xFF);
}

CanFrame status1(uint8_t id, int32_t erpm, float amps, float duty) {
    CanFrame f;
    f.id = vesc::canId(vesc::Status1, id);
    f.len = 8;
    const uint32_t u = static_cast<uint32_t>(erpm);
    f.data[0] = static_cast<uint8_t>(u >> 24);
    f.data[1] = static_cast<uint8_t>(u >> 16);
    f.data[2] = static_cast<uint8_t>(u >> 8);
    f.data[3] = static_cast<uint8_t>(u);
    putI16(f.data + 4, static_cast<int>(std::lround(amps * 10)));
    putI16(f.data + 6, static_cast<int>(std::lround(duty * 1000)));
    return f;
}

// A VESC on the other end of a FakeCan: turns the PCU's frames back into a
// speed set point and answers the fault poll.
struct FakeVesc {
    FakeCan& bus;
    uint8_t id;
    uint8_t polePairs;
    float krpm = 0;        // what the PCU asked for
    bool released = true;  // last command was SET_CURRENT 0
    uint8_t fault = 0;
    size_t seen = 0;

    void serviceTx() {
        for (; seen < bus.tx.size(); ++seen) {
            const CanFrame& f = bus.tx[seen];
            if (vesc::controllerOf(f.id) != id) continue;
            switch (vesc::packetOf(f.id)) {
                case vesc::SetRpm:
                    krpm = static_cast<float>(i32(f.data)) / polePairs / 1000.0f;
                    released = false;
                    break;
                case vesc::SetCurrent:
                    krpm = 0;
                    released = true;
                    break;
                case vesc::ProcessShortBuffer: {
                    CanFrame r;
                    r.id = vesc::canId(vesc::ProcessShortBuffer, f.data[0]);
                    r.len = 8;
                    r.data[0] = id;
                    r.data[1] = 1;
                    std::memcpy(r.data + 2, f.data + 2, 5);  // command + mask
                    r.data[7] = fault;
                    bus.rx.push_back(r);
                    break;
                }
                default: break;
            }
        }
    }
    void sendStatus(float measuredKrpm) {
        bus.rx.push_back(status1(id, static_cast<int32_t>(std::lround(measuredKrpm * 1000 * polePairs)), 12.5f, 0.42f));
    }
};

// ------------------------------------------------------------ VESC frames --

TEST(vesc_set_rpm_frame) {
    const CanFrame f = vesc::setRpm(10, 26000 * 7);
    CHECK(f.extended);
    CHECK(f.id == ((3u << 8) | 10u));
    CHECK(f.len == 4);
    CHECK(i32(f.data) == 182000);
    CHECK(f.data[0] == 0x00 && f.data[1] == 0x02 && f.data[2] == 0xC6 && f.data[3] == 0xF0);
}

TEST(vesc_set_current_frame) {
    const CanFrame f = vesc::setCurrent(11, -2.5f);
    CHECK(f.id == ((1u << 8) | 11u));
    CHECK(i32(f.data) == -2500);
}

TEST(vesc_fault_poll_frame) {
    const CanFrame f = vesc::pollFault(10, 100);
    CHECK(f.id == ((8u << 8) | 10u));
    CHECK(f.len == 7);
    CHECK(f.data[0] == 100 && f.data[1] == 0 && f.data[2] == 50);
    CHECK(f.data[3] == 0 && f.data[4] == 0 && f.data[5] == 0x80 && f.data[6] == 0);
}

TEST(vesc_decodes_status_frames) {
    FakeCan bus;
    VescConfig cfg;
    cfg.controllerId = 10;
    cfg.polePairs = 2;
    VescDriver d(bus, cfg);

    CHECK(d.handle(status1(10, 52000, -12.3f, 0.456f), 5));
    CHECK_NEAR(d.status().krpm, 26.0f, 1e-4f);
    CHECK_NEAR(d.status().motorCurrentA, -12.3f, 1e-4f);
    CHECK_NEAR(d.status().duty, 0.456f, 1e-4f);
    CHECK(d.status().online && d.status().lastStatusMs == 5);

    CanFrame s4;
    s4.id = vesc::canId(vesc::Status4, 10);
    s4.len = 8;
    putI16(s4.data, 451);     // FET 45.1 °C
    putI16(s4.data + 2, -55); // motor -5.5 °C (LOX side)
    putI16(s4.data + 4, 873); // 87.3 A in
    CHECK(d.handle(s4, 6));
    CHECK_NEAR(d.status().tempFetC, 45.1f, 1e-4f);
    CHECK_NEAR(d.status().tempMotorC, -5.5f, 1e-4f);
    CHECK_NEAR(d.status().inputCurrentA, 87.3f, 1e-4f);

    CanFrame s5;
    s5.id = vesc::canId(vesc::Status5, 10);
    s5.len = 8;
    putI16(s5.data + 4, 444);  // 44.4 V
    CHECK(d.handle(s5, 7));
    CHECK_NEAR(d.status().inputVoltageV, 44.4f, 1e-4f);

    // Another controller id, or a standard-id frame: ignored.
    CHECK(!d.handle(status1(11, 1000, 0, 0), 8));
    CanFrame std11 = status1(10, 1000, 0, 0);
    std11.extended = false;
    CHECK(!d.handle(std11, 8));
    CHECK_NEAR(d.status().krpm, 26.0f, 1e-4f);
}

// STATUS 4 and STATUS 5 each have their own time-out: with STATUS 1 still
// arriving the driver is online, but temperature and voltage go stale.
TEST(vesc_status4_and_status5_go_stale_on_their_own) {
    FakeCan bus;
    VescConfig cfg;
    cfg.controllerId = 10;
    VescDriver d(bus, cfg);
    CanFrame s4;
    s4.id = vesc::canId(vesc::Status4, 10);
    s4.len = 8;
    CanFrame s5;
    s5.id = vesc::canId(vesc::Status5, 10);
    s5.len = 8;

    bus.rx.push_back(status1(10, 26000, 1, 0.1f));
    d.update(10);
    CHECK(d.status().online && !d.status().tempOk && !d.status().voltageOk);  // STATUS 1 only
    bus.rx.push_back(s4);
    bus.rx.push_back(s5);
    d.update(20);
    CHECK(d.status().tempOk && d.status().voltageOk);
    for (uint32_t t = 30; t <= 200; t += 10) {  // STATUS 1 and 4 go on, STATUS 5 stops
        bus.rx.push_back(status1(10, 26000, 1, 0.1f));
        bus.rx.push_back(s4);
        d.update(t);
    }
    CHECK(d.status().online && d.status().tempOk && !d.status().voltageOk);
}

TEST(vesc_command_stream_and_timeout) {
    FakeCan bus;
    VescConfig cfg;
    cfg.controllerId = 10;
    cfg.polePairs = 1;
    VescDriver d(bus, cfg);
    FakeVesc v{bus, 10, 1};

    // Below 1 krpm the motor is released, not held at 0 rpm.
    d.setCommandKrpm(0.5f);
    d.update(0);
    v.serviceTx();
    CHECK(v.released);

    // 100 Hz: one set point per 10 ms.
    d.setCommandKrpm(26.0f);
    size_t rpmFrames = 0;
    for (uint32_t t = 1; t <= 100; ++t) {
        const size_t before = bus.tx.size();
        d.update(t);
        for (size_t i = before; i < bus.tx.size(); ++i)
            if (vesc::packetOf(bus.tx[i].id) == vesc::SetRpm) ++rpmFrames;
    }
    v.serviceTx();
    CHECK(rpmFrames == 10);
    CHECK(!v.released);
    CHECK_NEAR(v.krpm, 26.0f, 1e-3f);

    // Clamp to maxKrpm, NaN -> release.
    d.setCommandKrpm(80.0f);
    d.update(110);
    v.serviceTx();
    CHECK_NEAR(v.krpm, cfg.maxKrpm, 1e-3f);
    d.setCommandKrpm(std::nanf(""));
    d.update(120);
    v.serviceTx();
    CHECK(v.released);

    // Online while STATUS arrives, offline 100 ms after the last one.
    bus.rx.push_back(status1(10, 26000, 1, 0.1f));
    d.update(130);
    CHECK(d.status().online);
    d.update(230);
    CHECK(d.status().online);
    d.update(231);
    CHECK(!d.status().online);

    // TX queue full is counted, not fatal.
    bus.full = true;
    d.update(300);
    CHECK(d.status().txDropped > 0);
}

// "CAN frame dropped" says what the bus does now, not what it did once since
// power-on: it goes off again 1 s after the last dropped frame.
TEST(can_drop_flag_clears_when_the_bus_takes_frames_again) {
    FakeCan can1, can2;
    FakePwm pwm;
    FakePort port;
    Actuators act(can1, can2, pwm, port);
    const Snapshot snap;
    ActuatorCommand cmd;
    uint32_t t = 0xFFFFFE00u;  // across the millis() wrap
    auto run = [&](int n) { for (int i = 0; i < n; ++i) act.update(++t, cmd, snap); };
    run(100);
    CHECK(!(act.health() & act::CanTxDropped));
    can2.full = true;
    run(50);
    CHECK(act.health() & act::CanTxDropped);
    can2.full = false;
    run(900);
    CHECK(act.health() & act::CanTxDropped);
    run(200);
    CHECK(!(act.health() & act::CanTxDropped));
    CHECK(act.vesc(1).txDropped > 0);  // the count stays
}

TEST(vesc_fault_poll_round_trip) {
    FakeCan bus;
    VescDriver d(bus);  // id 1, ours 100
    FakeVesc v{bus, 1, 1};
    v.fault = 5;  // FET over temperature
    d.update(0);
    v.serviceTx();
    d.update(100);  // reads the reply, sends the next poll
    CHECK(d.status().fault == 5);
    CHECK(std::strcmp(vesc::faultText(5), "FET over temperature") == 0);
    v.fault = 0;
    v.serviceTx();
    d.update(200);
    CHECK(d.status().fault == 0);
}

// STATUS frames arrive but the fault poll is never answered (old VESC
// firmware, a wrong reply id): the driver must not go on saying "no fault".
TEST(vesc_fault_poll_without_an_answer_is_unknown) {
    FakeCan bus;
    VescConfig cfg;
    VescDriver d(bus, cfg);
    FakeVesc v{bus, 1, 1};
    uint32_t t = 5000;  // the VESC is switched on long after the PCU
    d.update(t);
    auto run = [&](int ms, bool answers) {
        for (int i = 0; i < ms; ++i) {
            ++t;
            if (t % 20 == 0) v.sendStatus(0);
            if (answers) v.serviceTx();
            else v.seen = bus.tx.size();
            d.update(t);
        }
    };
    CHECK(d.status().fault == 0);  // offline: not a fault code
    run(1000, false);
    CHECK(d.status().online && d.status().fault == 0);  // it gets faultReplyMs to answer
    run(100, false);
    CHECK(d.status().online && d.status().fault == kVescFaultUnknown);
    CHECK(std::strlen(vesc::faultText(kVescFaultUnknown)) > 0);
    run(300, true);  // the first answer clears it
    CHECK(d.status().fault == 0);
    v.fault = 5;
    run(300, true);
    CHECK(d.status().fault == 5);
    v.fault = 0;
    run(300, true);
    run(500, false);  // a few lost replies are not reported
    CHECK(d.status().fault == 0);
    run(700, false);
    CHECK(d.status().fault == kVescFaultUnknown);
    // Off and on again: the time to answer starts again.
    v.seen = bus.tx.size();
    for (int i = 0; i < 3000; ++i) d.update(++t);
    CHECK(!d.status().online);
    run(900, false);
    CHECK(d.status().online && d.status().fault == 0);
}

// ------------------------------------------------------------------ servo --

TEST(servo_pulse_mapping_and_limits) {
    FakePwm pwm;
    ServoCal cal;  // 1500 µs at 0°, 10 µs/°, ±10°
    ServoDriver s(pwm, 0, cal);
    CHECK(s.pulseFor(0) == 1500);
    CHECK(s.pulseFor(5) == 1550);
    CHECK(s.pulseFor(-5) == 1450);
    CHECK(s.pulseFor(30) == 1600);   // gimbal stop at +10°
    CHECK(s.pulseFor(std::nanf("")) == 1500);
    cal.invert = true;
    cal.usPerDeg = 80;               // 10° would be 2300 µs: pulse limit 2000
    ServoDriver inv(pwm, 1, cal);
    CHECK(inv.pulseFor(5) == 1100);
    CHECK(inv.pulseFor(-10) == 2000);
}

TEST(servo_slew_and_disable) {
    FakePwm pwm;
    ServoDriver s(pwm, 0);  // 20 °/s
    // Starts from the measured position, no jump.
    s.update(0, true, 5.0f, true, 1.0f);
    CHECK_NEAR(s.commandDeg(), 1.0f, 1e-4f);
    CHECK(pwm.on[0] && pwm.us[0] == 1510);
    s.update(100, true, 5.0f, true, 1.0f);   // +2° in 100 ms
    CHECK_NEAR(s.commandDeg(), 3.0f, 1e-4f);
    CHECK(!s.settled());
    s.update(300, true, 5.0f, true, 3.0f);
    CHECK_NEAR(s.commandDeg(), 5.0f, 1e-4f);
    CHECK(s.settled());
    CHECK(pwm.us[0] == 1550);
    // No feedback: starts at the target.
    ServoDriver t(pwm, 1);
    t.update(0, true, -4.0f, false, 0);
    CHECK_NEAR(t.commandDeg(), -4.0f, 1e-4f);
    CHECK(t.feedbackMissing());
    // Disable: no pulses.
    s.update(400, false, 5.0f, true, 5.0f);
    CHECK(!pwm.on[0] && !s.enabled() && s.pulseUs() == 0);
}

TEST(servo_feedback_fault) {
    FakePwm pwm;
    ServoDriver s(pwm, 0);  // tolerance 0.5°, 300 ms
    s.update(0, true, 5.0f, false, 0);       // starts settled at 5°
    for (uint32_t t = 1; t <= 299; ++t) s.update(t, true, 5.0f, true, 4.0f);
    CHECK(!s.fault());
    s.update(301, true, 5.0f, true, 4.0f);
    CHECK(s.fault());
    CHECK_NEAR(s.errorDeg(), -1.0f, 1e-4f);
    s.update(302, true, 5.0f, true, 4.8f);   // back within 0.5°
    CHECK(!s.fault());
    // No fault while the command is still moving.
    ServoDriver m(pwm, 1);
    m.update(0, true, 10.0f, true, 0.0f);
    for (uint32_t t = 1; t < 450; ++t) m.update(t, true, 10.0f, true, 0.0f);
    CHECK(!m.settled() && !m.fault());
}

// -------------------------------------------------------------- actuators --

// The PCU loop of tests/test_main.cpp, but the plant only sees what the
// actuators put on the fake CAN bus (both VESCs on CAN1, through CanHub),
// PWM pins and output port.
struct Rig {
    sim::Plant plant{42};
    Sequencer seq;
    Snapshot snap;
    FakeCan can1;
    CanHub hub{can1};
    FakePwm pwm;
    FakePort port;
    ActuatorConfig cfg = makeCfg();
    Actuators act{hub.port(0), hub.port(1), pwm, port, cfg};
    FakeVesc v1{can1, 1, 7}, v2{can1, 2, 7};
    uint32_t ms = 0;
    uint32_t start = 0;       // clock at power-on (time-shift tests start near a wrap)
    bool vescSilent = false;  // the VESCs stop sending STATUS frames
    uint16_t healthEver = 0;
    uint16_t mismatchEver = 0;
    float maxCmdKrpm = 0;
    int32_t maxErpm = 0;
    bool outputsMatched = true;

    explicit Rig(uint32_t startMs = 0) : ms(startMs), start(startMs) {}

    static ActuatorConfig makeCfg() {
        ActuatorConfig c;
        c.vesc[0].polePairs = c.vesc[1].polePairs = 7;
        return c;
    }
    float pwmToDeg(int i) const {
        if (!pwm.on[i]) return 0.0f;
        return (static_cast<float>(pwm.us[i]) - 1500.0f) / 10.0f;
    }
    void step() {
        ++ms;
        plant.read(snap);
        seq.condition(snap, ms);
        seq.step(ms, snap, true);
        const size_t before = can1.tx.size();
        act.update(ms, ActuatorCommand::from(seq), snap);
        for (size_t i = before; i < can1.tx.size(); ++i)
            if (vesc::packetOf(can1.tx[i].id) == vesc::SetRpm) maxErpm = std::max(maxErpm, i32(can1.tx[i].data));
        if (port.bits != seq.outputs()) outputsMatched = false;
        v1.serviceTx();
        v2.serviceTx();
        if (!vescSilent && (ms - start) % 20 == 0) {  // VESC status at 50 Hz, speed from ST-12 / ST-19
            v1.sendStatus(snap.value[ch::ST12_1]);
            v2.sendStatus(snap.value[ch::ST19_1]);
        }
        const float pumps[2] = {v1.krpm, v2.krpm};
        const float tvc[2] = {pwmToDeg(0), pwmToDeg(1)};
        plant.step(1, port.bits, pumps, tvc);
        maxCmdKrpm = std::max(maxCmdKrpm, v1.krpm);
        if (ms - start > 50) healthEver |= act.health();
        mismatchEver |= static_cast<uint16_t>(act.health() & (act::LoxMainMismatch | act::FuelMainMismatch));
        Event e;
        while (seq.popEvent(e)) {
        }
    }
    void run(uint32_t n) { for (uint32_t i = 0; i < n; ++i) step(); }
    bool runUntil(State s, uint32_t maxMs) {
        for (uint32_t i = 0; i < maxMs && seq.state() != s; ++i) step();
        return seq.state() == s;
    }
    AckResult cmd(Cmd c, uint32_t arg = 0) {
        plant.read(snap);
        seq.condition(snap, ms);
        return seq.command(Command{c, arg}, ms, snap);
    }
};

TEST(actuators_safe_state) {
    Rig r;
    r.run(200);
    CHECK(r.seq.state() == State::Safe);
    CHECK(r.v1.released && r.v2.released);       // SET_CURRENT 0
    CHECK(!r.pwm.on[0] && !r.pwm.on[1]);          // TVC servos limp
    CHECK(r.port.bits == 0);
    CHECK(r.act.vesc(0).online && r.act.vesc(1).online);
    CHECK(!(r.act.health() & (act::Vesc1Offline | act::Vesc2Offline)));
}

TEST(actuators_full_burn_through_can_and_pwm) {
    Rig r;
    // 9 L tanks: with the real 6.6 L the LOX level limit stops a 10 s burn
    // early (see tests/test_main.cpp). This test is about CAN and PWM.
    r.plant.setTankLitres(9.0f);
    r.run(10);
    CHECK(r.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(r.cmd(Cmd::Arm) == AckResult::Ok);
    r.run(1000);
    // ARMED: TVC servos powered and moving to the 5° hold.
    CHECK(r.pwm.on[0] && r.pwm.on[1]);
    CHECK(r.pwm.us[0] == 1550 && r.pwm.us[1] == 1550);
    CHECK(r.seq.prechargeDone());
    CHECK(r.cmd(Cmd::Pressurize) == AckResult::Ok);
    CHECK(r.runUntil(State::Ready, 120000));
    CHECK(r.seq.checks() & check::TvcInPosition);  // feedback from the plant
    CHECK(r.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(r.runUntil(State::Mainstage, 15000));
    r.run(500);
    // Mainstage: 26 krpm x 7 pole pairs on CAN1, VESC reports the speed back.
    CHECK(r.maxErpm == 26000 * 7);
    CHECK_NEAR(r.v1.krpm, 26.0f, 0.01f);
    CHECK_NEAR(r.v2.krpm, 26.0f, 0.01f);
    CHECK(r.act.vesc(0).krpm > 22.0f);
    CHECK(r.runUntil(State::Safing, 40000));
    CHECK(r.seq.abortReason() == AbortReason::None);
    r.run(6000);
    CHECK(r.v1.released && r.v2.released);
    // The port always carried exactly the sequencer outputs.
    CHECK(r.outputsMatched);
    // No VESC offline/fault, TVC fault or main valve mismatch on the way.
    CHECK(r.healthEver == 0);
    CHECK(r.mismatchEver == 0);
    CHECK(r.maxCmdKrpm <= 26.01f);
}

// The same burn through CAN and PWM from clock 0 and with millis() wrapping
// in the countdown, in mainstage and inside the VESC STATUS time-out (the
// VESCs go silent after safing) and in the pre-charge: every millisecond must look the same.
struct BurnTrace {
    timeshift::Trace rows;
    uint32_t fireRow = 0, mainstageRow = 0, silentRow = 0;
};

BurnTrace burn(uint32_t startMs) {
    Rig r(startMs);
    r.plant.setTankLitres(9.0f);
    BurnTrace t;
    auto record = [&] {
        const VescStatus& a = r.act.vesc(0);
        const VescStatus& b = r.act.vesc(1);
        t.rows.push_back(timeshift::row(
            "st %d port %04x pwm %u/%d %u/%d krpm %.3f %.3f health %04x vesc %d%d%d%d %d%d%d%d %.2f %.2f",
            static_cast<int>(r.seq.state()), static_cast<unsigned>(r.port.bits), static_cast<unsigned>(r.pwm.us[0]),
            r.pwm.on[0] ? 1 : 0, static_cast<unsigned>(r.pwm.us[1]), r.pwm.on[1] ? 1 : 0, r.v1.krpm, r.v2.krpm,
            static_cast<unsigned>(r.act.health()), a.online ? 1 : 0, a.tempOk ? 1 : 0, a.voltageOk ? 1 : 0, a.fault,
            b.online ? 1 : 0, b.tempOk ? 1 : 0, b.voltageOk ? 1 : 0, b.fault, a.krpm, b.krpm));
    };
    auto run = [&](uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            r.step();
            record();
        }
    };
    auto until = [&](State s, uint32_t maxMs) {
        for (uint32_t i = 0; i < maxMs && r.seq.state() != s; ++i) {
            r.step();
            record();
        }
    };
    auto cmd = [&](Cmd c, uint32_t arg = 0) {
        t.rows.push_back(timeshift::row("cmd %d -> %d", static_cast<int>(c), static_cast<int>(r.cmd(c, arg))));
    };
    run(10);
    cmd(Cmd::SetStage, 10);
    cmd(Cmd::Arm);
    run(1000);
    cmd(Cmd::Pressurize);
    until(State::Ready, 120000);
    t.fireRow = static_cast<uint32_t>(t.rows.size());
    cmd(Cmd::Fire);
    until(State::Mainstage, 15000);
    t.mainstageRow = static_cast<uint32_t>(t.rows.size());
    run(500);
    until(State::Safing, 40000);
    run(2000);
    t.silentRow = static_cast<uint32_t>(t.rows.size());
    r.vescSilent = true;
    run(400);
    r.vescSilent = false;
    run(200);
    return t;
}

TEST(burn_through_can_and_pwm_is_the_same_across_the_ms_wrap) {
    const BurnTrace base = burn(0);
    CHECK(base.mainstageRow > base.fireRow && base.silentRow > base.mainstageRow);
    // The silent VESCs must go offline in the base run, or the time-out is not exercised.
    CHECK(base.rows[base.silentRow + 399].find("vesc 0") != std::string::npos);
    const uint32_t starts[] = {timeshift::msWrapAfter(300), timeshift::msWrapAfter(base.fireRow + 50), timeshift::msWrapAfter(base.mainstageRow + 200),
                               timeshift::msWrapAfter(base.silentRow + 100)};
    for (uint32_t s : starts) {
        const std::string diff = timeshift::firstDifference(base.rows, burn(s).rows, s);
        if (!diff.empty()) std::printf("    start %lu: %s\n", static_cast<unsigned long>(s), diff.c_str());
        CHECK(diff.empty());
    }
}

// Both VESCs on one bus: each driver sees only its own status and reply.
TEST(can_hub_shares_one_bus) {
    FakeCan bus;
    CanHub hub(bus);
    VescConfig c1, c2;
    c1.controllerId = 1;
    c2.controllerId = 2;
    c2.ourId = 101;
    VescDriver d1(hub.port(0), c1), d2(hub.port(1), c2);
    FakeVesc v1{bus, 1, 1}, v2{bus, 2, 1};
    v1.fault = 3;
    d1.update(0);
    d2.update(0);
    v1.serviceTx();
    v2.serviceTx();
    v1.sendStatus(10.0f);
    v2.sendStatus(20.0f);
    d1.update(5);  // reads everything on the bus; d2's copies wait in its port
    d2.update(5);
    CHECK_NEAR(d1.status().krpm, 10.0f, 0.01f);
    CHECK_NEAR(d2.status().krpm, 20.0f, 0.01f);
    CHECK(d1.status().fault == 3 && d2.status().fault == 0);
    CHECK(hub.dropped() == 0);
}

TEST(actuators_report_faults_without_aborting) {
    Rig r;
    r.v1.fault = 6;                      // motor over temperature
    r.plant.setFault(SimFault::TvcServoStuck, true);
    r.run(10);
    CHECK(r.cmd(Cmd::Arm) == AckResult::Ok);
    r.run(1500);
    CHECK(r.act.health() & act::Vesc1Fault);
    CHECK(!(r.act.health() & act::Vesc2Fault));
    CHECK(r.act.health() & (act::Tvc1Fault | act::Tvc2Fault));
    CHECK(r.seq.state() == State::Armed);  // report only
    // VESC 2 goes quiet: offline after 100 ms.
    r.v2.id = 99;
    r.run(200);
    CHECK(r.act.health() & act::Vesc2Offline);
}

TEST(actuators_main_valve_mismatch) {
    FakeCan c1, c2;
    FakePwm pwm;
    FakePort port;
    Actuators a(c1, c2, pwm, port);
    Snapshot s;
    ActuatorCommand cmd;
    cmd.state = State::Start;
    s.inputs = bit(in::ZSC10_LOX_MAIN_CLOSED) | bit(in::ZSC15_FUEL_MAIN_CLOSED);
    a.update(0, cmd, s);
    CHECK(!(a.health() & act::LoxMainMismatch));
    cmd.outputs = bit(out::V10_LOX_MAIN);
    a.update(1, cmd, s);
    a.update(999, cmd, s);                     // still travelling
    CHECK(!(a.health() & act::LoxMainMismatch));
    a.update(1001, cmd, s);                    // should be open by now
    CHECK(a.health() & act::LoxMainMismatch);
    s.inputs = bit(in::ZSO10_LOX_MAIN_OPEN) | bit(in::ZSC15_FUEL_MAIN_CLOSED);
    a.update(1002, cmd, s);
    CHECK(!(a.health() & (act::LoxMainMismatch | act::FuelMainMismatch)));
}

TEST(actuators_servo_valve_option) {
    FakeCan c1, c2;
    FakePwm pwm;
    FakePort port;
    ActuatorConfig cfg;
    cfg.valve[out::V10_LOX_MAIN].kind = ValveDrive::Servo;
    cfg.valve[out::V10_LOX_MAIN].pwmChannel = 2;
    Actuators a(c1, c2, pwm, port, cfg);
    Snapshot s;
    ActuatorCommand cmd;
    cmd.state = State::Safe;
    a.update(0, cmd, s);
    CHECK(!pwm.on[2]);
    cmd.state = State::Start;
    cmd.outputs = bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN);
    a.update(1, cmd, s);
    CHECK(pwm.on[2] && pwm.us[2] == 2000);
    CHECK(port.bits == bit(out::V15_FUEL_MAIN));  // the servo valve is not on the port
    cmd.outputs = 0;
    a.update(2, cmd, s);
    CHECK(pwm.us[2] == 1000);                     // driven closed while powered
}

// The limits file sets the VESC ids, pole pairs, set point clamp and the
// TVC servo calibration (actuators.h, actuatorConfigFrom).
TEST(actuator_config_from_the_limits_file) {
    const char* text =
        "format = 1\nversion = 1\n"
        "vesc.lox_can_id = 20\nvesc.fuel_can_id = 21\n"
        "pump.pole_pairs = 7\npump.max_krpm = 27\npump.stopped_krpm = 1.5\n"
        "tvc.center2_us = 1480\ntvc.us_per_deg2 = -12\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    const ActuatorConfig a = actuatorConfigFrom(l);
    CHECK(a.vesc[0].controllerId == 20 && a.vesc[1].controllerId == 21);
    CHECK(a.vesc[0].polePairs == 7 && a.vesc[1].polePairs == 7);
    CHECK(a.vesc[0].maxKrpm == 27.0f && a.vesc[1].releaseBelowKrpm == 1.5f);
    CHECK(a.tvc[1].centerUs == 1480 && a.tvc[1].usPerDeg == 12.0f && a.tvc[1].invert);
    CHECK(a.tvc[0].centerUs == 1500 && !a.tvc[0].invert);
    // Servo 2 mirrored: +5 deg -> 1480 - 60 us.
    FakePwm pwm;
    ServoDriver sv(pwm, 1, a.tvc[1]);
    CHECK(sv.pulseFor(5.0f) == 1420);
    // Built-in values: what the drivers had before the file had these keys.
    const ActuatorConfig b = actuatorConfigFrom(builtInLimits());
    CHECK(b.vesc[0].controllerId == 1 && b.vesc[1].controllerId == 2 && b.vesc[0].polePairs == 1);
    CHECK(b.vesc[0].maxKrpm == 28.0f && b.tvc[0].usPerDeg == 10.0f);
}

}  // namespace

TEST_MAIN()
