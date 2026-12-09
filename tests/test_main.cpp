// Tests for the shared core: protocol, sensor voting and the sequencer
// running against the plant model. No framework needed: run the binary,
// it prints each test and exits non-zero if any check failed.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "../sim/plant.h"
#include "helios/crc32.h"
#include "helios/io.h"
#include "helios/protocol.h"
#include "helios/redlines.h"
#include "helios/sequencer.h"

using namespace helios;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                        \
    } while (0)

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}

struct Register {
    Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

#define TEST(name)                                       \
    static void name();                                  \
    static Register reg_##name(#name, name);             \
    static void name()

// The PCU loop with the plant model, 1 ms per step.
struct Stand {
    sim::Plant plant{42};
    Sequencer seq;
    Snapshot snap;
    uint32_t ms = 0;
    bool heartbeat = true;
    bool sawState[static_cast<int>(State::COUNT)] = {};
    uint16_t outputsEver = 0;
    float maxPc = 0;
    uint32_t mainstageMs = 0;
    // When the mains closed during the last shutdown.
    int32_t loxMainClosedAt = -1, fuelMainClosedAt = -1;

    void step() {
        ++ms;
        plant.read(snap);
        const uint16_t before = seq.outputs();
        seq.step(ms, snap, heartbeat);
        const uint16_t now = seq.outputs();
        if ((before & bit(out::V10_LOX_MAIN)) && !(now & bit(out::V10_LOX_MAIN))) loxMainClosedAt = ms;
        if ((before & bit(out::V15_FUEL_MAIN)) && !(now & bit(out::V15_FUEL_MAIN))) fuelMainClosedAt = ms;
        const float pumps[2] = {seq.pumpCommandKrpm(0), seq.pumpCommandKrpm(1)};
        const float tvc[2] = {seq.tvcCommandDeg(0), seq.tvcCommandDeg(1)};
        plant.step(1, now, pumps, tvc);
        sawState[static_cast<int>(seq.state())] = true;
        outputsEver |= now;
        if (seq.state() == State::Mainstage) {
            maxPc = std::fmax(maxPc, snap.value[ch::PT28]);
            ++mainstageMs;
        }
        Event e;
        while (seq.popEvent(e)) {
        }
    }
    void run(uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) step();
    }
    bool runUntil(State s, uint32_t maxMs) {
        for (uint32_t i = 0; i < maxMs; ++i) {
            if (seq.state() == s) return true;
            step();
        }
        return seq.state() == s;
    }
    AckResult cmd(Cmd c, uint32_t arg = 0) {
        plant.read(snap);
        return seq.command(Command{c, arg}, ms, snap);
    }
    // SAFE -> READY, checking each step on the way.
    bool toReady() {
        run(10);
        if (cmd(Cmd::Arm) != AckResult::Ok) return false;
        run(1000);
        if (!seq.prechargeDone()) return false;
        if (cmd(Cmd::Pressurize) != AckResult::Ok) return false;
        return runUntil(State::Ready, 120000);
    }
};

// -------------------------------------------------------------- protocol --

TEST(crc32_known_value) {
    const char* s = "123456789";
    CHECK(crc32(reinterpret_cast<const uint8_t*>(s), 9) == 0xCBF43926u);
}

TEST(telemetry_round_trip) {
    Telemetry t;
    t.state = State::Mainstage;
    t.abortReason = AbortReason::Redline;
    t.abortChannel = ch::PT28;
    t.stageSeconds = 5;
    t.tMs = -1234;
    t.outputs = 0xBEEF;
    t.inputs = 0x03FF;
    t.flags = flag::SimMode | flag::LinkAlive;
    t.checks = check::kAllForFire;
    t.pumpCmdKrpm[0] = 26.0f;
    t.pumpCmdKrpm[1] = 25.5f;
    t.tvcCmdDeg[0] = 5.0f;
    t.tvcCmdDeg[1] = -2.5f;
    t.limitsSource = 1;
    t.limitsError = 7;
    t.limitsVersion = 4321;
    t.limitsLine = 12;
    t.limitsCrc = 0xDEADBEEFu;
    t.actHealth = act::Vesc1Fault | act::Tvc2NoFeedback | act::CanTxDropped;
    t.vescFault[0] = 5;
    t.vescFault[1] = 17;
    for (int i = 0; i < kChannelCount; ++i) {
        t.value[i] = static_cast<float>(i) * 1.5f - 3.0f;
        t.status[i] = static_cast<uint8_t>(i % 5);
    }
    uint8_t buf[kMaxPacket];
    Header h;
    h.seq = 77;
    h.timeMs = 123456;
    const size_t n = encodeTelemetry(h, t, buf, sizeof buf);
    CHECK(n > 0 && n < kMaxPacket);

    Header h2;
    const uint8_t* p = nullptr;
    size_t pn = 0;
    CHECK(decodeFrame(buf, n, h2, p, pn) == DecodeError::None);
    CHECK(h2.type == MsgType::Telemetry && h2.seq == 77 && h2.timeMs == 123456);
    Telemetry r;
    CHECK(decodeTelemetry(p, pn, r));
    CHECK(r.state == State::Mainstage && r.abortChannel == ch::PT28 && r.tMs == -1234);
    CHECK(r.outputs == 0xBEEF && r.flags == t.flags && r.checks == t.checks);
    CHECK(r.tvcCmdDeg[0] == 5.0f && r.tvcCmdDeg[1] == -2.5f);
    CHECK(r.limitsSource == 1 && r.limitsError == 7 && r.limitsVersion == 4321 && r.limitsLine == 12 &&
          r.limitsCrc == 0xDEADBEEFu);
    CHECK(r.actHealth == t.actHealth && r.vescFault[0] == 5 && r.vescFault[1] == 17);
    CHECK(std::memcmp(r.value, t.value, sizeof t.value) == 0);
    CHECK(std::memcmp(r.status, t.status, sizeof t.status) == 0);

    // One flipped bit anywhere must be caught.
    buf[40] ^= 0x04;
    CHECK(decodeFrame(buf, n, h2, p, pn) == DecodeError::BadCrc);
    buf[40] ^= 0x04;
    CHECK(decodeFrame(buf, n - 1, h2, p, pn) == DecodeError::BadLength);
    buf[0] = 'X';
    CHECK(decodeFrame(buf, n, h2, p, pn) == DecodeError::BadMagic);
}

TEST(command_round_trip) {
    uint8_t buf[64];
    Header h;
    h.seq = 9;
    const size_t n = encodeCommand(h, Command{Cmd::SetOutput, (5u << 1) | 1u}, buf, sizeof buf);
    Header h2;
    const uint8_t* p = nullptr;
    size_t pn = 0;
    CHECK(decodeFrame(buf, n, h2, p, pn) == DecodeError::None);
    CHECK(h2.type == MsgType::Command);
    Command c;
    CHECK(decodeCommand(p, pn, c));
    CHECK(c.cmd == Cmd::SetOutput && c.arg == ((5u << 1) | 1u));
    CHECK(encodeCommand(h, Command{}, buf, 10) == 0);  // too small: refused, no overflow
}

// ---------------------------------------------------------------- voting --

TEST(every_channel_has_a_bus) {
    for (int i = 0; i < kChannelCount; ++i) {
        const char* b = busText(kChannels[i].daq);
        CHECK(b[0] != '\0' && std::strcmp(b, "?") != 0);
    }
    CHECK(std::strcmp(busText("S2.7"), "ADS131M08 #2 · SPI") == 0);
    CHECK(std::strcmp(busText("CAN 1"), "VESC 1 · CAN1 (isolated)") == 0);
}

TEST(pair_voting_rules) {
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    v[ch::PT04_1] = 3.80f;
    v[ch::PT04_2] = 3.84f;
    Reading r = readPair(v, st, ch::PT04_1, ch::PT04_2, true);
    CHECK(r.valid && !r.disagree && std::fabs(r.value - 3.82f) < 1e-4f);

    v[ch::PT04_2] = 4.6f;  // 19 % apart
    r = readPair(v, st, ch::PT04_1, ch::PT04_2, true);
    CHECK(r.valid && r.disagree && r.value == 4.6f);  // high limit: take the higher
    r = readPair(v, st, ch::PT04_1, ch::PT04_2, false);
    CHECK(r.value == 3.80f);                          // low limit: take the lower

    st[ch::PT04_1] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    r = readPair(v, st, ch::PT04_1, ch::PT04_2, true);
    CHECK(r.valid && !r.disagree && r.value == 4.6f);  // broken one is ignored

    st[ch::PT04_2] = static_cast<uint8_t>(ChannelStatus::Short);
    CHECK(!readPair(v, st, ch::PT04_1, ch::PT04_2, true).valid);
}

// ------------------------------------------------------------- sequencer --

TEST(nominal_hot_fire_3s) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 30000));
    CHECK(s.seq.abortReason() == AbortReason::None);
    for (State st : {State::Terminal, State::Ignition, State::Start, State::Mainstage, State::Shutdown,
                     State::Purge}) {
        CHECK(s.sawState[static_cast<int>(st)]);
    }
    CHECK(s.maxPc > 18.2f && s.maxPc < 26.0f);
    // LOX main closes first, fuel main 0.2 s later.
    CHECK(s.loxMainClosedAt > 0 && s.fuelMainClosedAt - s.loxMainClosedAt == 200);
    // Contactors open once the pumps stop, then SAFE is allowed.
    s.run(6000);
    CHECK(!(s.seq.outputs() & (bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR))));
    CHECK(s.cmd(Cmd::Safe) == AckResult::Ok);
    CHECK(s.seq.state() == State::Safe);
}

// Each simulated run starts with full tanks: before refill() the LOX tank
// stayed as the last burn left it, so a second run started half empty.
TEST(plant_refill_restores_tanks) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 30000));
    s.plant.read(s.snap);
    CHECK(s.snap.value[ch::LT06] < 80.0f);
    s.plant.refill();
    s.plant.read(s.snap);
    CHECK(s.snap.value[ch::LT06] > 91.0f && s.snap.value[ch::LT09] > 91.0f);
}

// The HELIOS 1 target: a full 10 s burn at 26 krpm with no abort. With 9 L
// tanks: the real 6.6 L tanks are too small, see the next test.
TEST(nominal_hot_fire_10s) {
    Stand s;
    s.plant.setTankLitres(9.0f);
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 40000));
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(s.sawState[static_cast<int>(State::Mainstage)]);
    // T0 to shutdown is 10 s; mainstage starts at T+1.0 s (second Pc check).
    CHECK(s.mainstageMs >= 9000 && s.mainstageMs <= 10000);
    CHECK(s.maxPc > 18.2f && s.maxPc < 26.0f);
    CHECK(s.loxMainClosedAt > 0 && s.fuelMainClosedAt - s.loxMainClosedAt == 200);
    s.plant.read(s.snap);
    CHECK(s.snap.value[ch::LT06] > 5.0f && s.snap.value[ch::LT09] > 5.0f);
}

// Pumps at 26 krpm with impellers designed for 26 krpm: the pressure targets
// of the 26 krpm change (LOX out ~27 bar, fuel out ~32 bar, Pc 20 bar).
TEST(pumps_at_26_krpm_reach_the_design_pressures) {
    Stand s;
    s.plant.setTankLitres(9.0f);
    CHECK(s.seq.config().pumpSetpointKrpm[0] == 26.0f && s.seq.config().pumpSetpointKrpm[1] == 26.0f);
    CHECK(s.plant.pumpDesignKrpm() == 26.0f);
    CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(1500);
    s.plant.read(s.snap);
    CHECK(std::fabs(s.snap.value[ch::ST12] - 26.0f) < 0.5f && std::fabs(s.snap.value[ch::ST19] - 26.0f) < 0.5f);
    CHECK(std::fabs(s.snap.value[ch::PT13] - 27.0f) < 1.5f);
    CHECK(std::fabs(s.snap.value[ch::PT20] - 32.0f) < 1.5f);
    CHECK(std::fabs(s.snap.value[ch::PT28] - 20.0f) < 1.0f);
    std::printf("    (26 krpm: LOX out %.1f bar, fuel out %.1f bar, Pc %.1f bar(a))\n", s.snap.value[ch::PT13],
                s.snap.value[ch::PT20], s.snap.value[ch::PT28]);
}

// The pump model scales from the design speed (affinity law): the same pumps
// run at 23 krpm give (23/26)^2 = 78 % of the rise, so Pc drops under the
// floor; pumps designed for 23 krpm get there again.
TEST(pump_model_scales_from_the_design_speed) {
    SequencerConfig cfg;
    cfg.pumpSetpointKrpm[0] = cfg.pumpSetpointKrpm[1] = 23.0f;
    for (float design : {26.0f, 23.0f}) {
        Stand s;
        s.seq = Sequencer(cfg);
        s.plant.setTankLitres(9.0f);
        s.plant.setPumpDesignKrpm(design);
        CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
        CHECK(s.toReady());
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(State::Safing, 40000));
        if (design == 26.0f) CHECK(s.seq.abortReason() != AbortReason::None);
        else CHECK(s.seq.abortReason() == AbortReason::None);
    }
}

// With the 6.6 L tanks of ELEC-002 a 10 s burn does not fit: chill-down and
// the count use about a third of the LOX, and the tank would run dry near
// T+8 s. The low-level limit (5 %, PLACEHOLDER) stops it first, with a
// controlled shutdown. Until the tank volume or the chill-down changes, the
// longest burn that fits is shorter than 10 s.
TEST(ten_second_burn_with_6_6_litre_tanks_stops_on_lox_level) {
    Stand s;
    CHECK(s.plant.tankLitres() == 6.6f);
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 40000));
    CHECK(s.seq.abortReason() == AbortReason::Redline);
    CHECK(s.seq.abortChannel() == ch::LT06);
    CHECK(s.mainstageMs > 4000 && s.mainstageMs < 9000);
    std::printf("    (6.6 L tanks: LOX level limit after %.1f s of mainstage)\n", s.mainstageMs / 1000.0);
}

// If the pumps miss their curve by 30 % (e.g. an impeller not resized for
// 26 krpm), the injectors pass less flow and Pc settles near 16 bar(a):
// below the 18.2 bar floor, so every burn aborts in START or at the start of
// MAINSTAGE.
TEST(pumps_with_30_percent_less_rise_cannot_reach_pc) {
    Stand s;
    s.plant.setTankLitres(9.0f);
    s.plant.setFault(SimFault::PumpRiseLow, true);
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 40000));
    const AbortReason why = s.seq.abortReason();
    CHECK(why == AbortReason::StartPcLow ||
          (why == AbortReason::Redline && (s.seq.abortChannel() == ch::PT28 || s.seq.abortChannel() == ch::PT29)));
    CHECK(s.mainstageMs < 500);
    s.plant.read(s.snap);
    std::printf("    (30 %% less rise: %s, max Pc in mainstage %.1f bar(a))\n", abortReasonText(why), s.maxPc);
}

TEST(tvc_servos_hold_angle_and_gate_fire) {
    Stand s;
    CHECK(s.toReady());
    // Both servos settle at the hold angle once ARMED.
    CHECK(std::fabs(s.snap.value[ch::ZT40_1] - 5.0f) < 0.5f);
    CHECK(std::fabs(s.snap.value[ch::ZT40_2] - 5.0f) < 0.5f);
    CHECK(s.seq.checks() & check::TvcInPosition);
}

TEST(stuck_tvc_servo_blocks_fire) {
    Stand s;
    s.plant.setFault(SimFault::TvcServoStuck, true);
    CHECK(s.toReady());
    CHECK(!(s.seq.checks() & check::TvcInPosition));
    CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
    CHECK(s.seq.state() == State::Ready);
}

TEST(hold_returns_to_ready) {
    Stand s;
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    s.run(3000);
    CHECK(s.cmd(Cmd::Hold) == AckResult::Ok);
    CHECK(s.seq.state() == State::Ready);
    CHECK(!(s.outputsEver & bit(out::E1_IGNITER)));
}

TEST(heartbeat_loss_in_mainstage_is_hot_abort) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(500);
    s.heartbeat = false;
    s.step();
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == AbortReason::HeartbeatLost);
    s.run(300);
    CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);  // controlled: LOX first
}

TEST(igniter_failure_never_opens_mains) {
    Stand s;
    s.plant.setFault(SimFault::IgniterFails, true);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 15000));
    CHECK(s.seq.abortReason() == AbortReason::IgniterNoConfirm);
    CHECK(!(s.outputsEver & (bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
}

TEST(low_chamber_pressure_trips_floor) {
    Stand s;
    s.plant.setFault(SimFault::ChamberPressureLow, true);
    CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Shutdown, 20000));
    CHECK(s.seq.abortReason() == AbortReason::Redline);
    CHECK(s.seq.abortChannel() == ch::PT28);
}

TEST(pump_overspeed_trips) {
    Stand s;
    s.plant.setFault(SimFault::LoxPumpOverspeed, true);
    CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Shutdown, 20000));
    CHECK(s.seq.abortReason() == AbortReason::Redline);
    CHECK(s.seq.abortChannel() == ch::ST12);
}

// The LOX and fuel pumps can run at different speeds (one set point each in
// the limits file).
TEST(each_pump_has_its_own_set_point) {
    SequencerConfig cfg;
    cfg.pumpSetpointKrpm[1] = 24.0f;
    Stand s;
    s.seq = Sequencer(cfg);
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 30000));
    CHECK(s.seq.pumpCommandKrpm(0) == 26.0f);
    CHECK(s.seq.pumpCommandKrpm(1) == 24.0f);
}

// Pump speed limits must leave room around the set point. When the set point
// moved from 55 to 46 krpm the 45 krpm underspeed limit was left behind,
// 1 krpm under the command, where normal noise could abort a good burn.
// At 26 krpm: underspeed 22 (x 0.85), overspeed 30 (x 1.15).
TEST(pump_speed_limits_clear_set_point) {
    const SequencerConfig cfg;
    int found = 0;
    for (size_t i = 0; i < kRedlineCount; ++i) {
        const Redline& r = kRedlines[i];
        if (r.channel != ch::ST12 && r.channel != ch::ST19) continue;
        ++found;
        const float sp = cfg.pumpSetpointKrpm[r.channel == ch::ST12 ? 0 : 1];
        if (r.low > -kNoLimit) CHECK(r.low <= 0.9f * sp);
        if (r.high < kNoLimit) CHECK(r.high >= 1.1f * sp);
    }
    CHECK(found == 4);
}

TEST(lox_tank_overpressure_aborts_cold) {
    Stand s;
    s.plant.setFault(SimFault::LoxTankOverpressure, true);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 60000));
    CHECK(s.seq.abortReason() == AbortReason::Redline);
    CHECK(s.seq.abortChannel() == ch::PT04_1);
    CHECK(!(s.seq.outputs() & bit(out::V4_LOX_VENT)));  // vent de-energised = open
}

TEST(broken_wire_blocks_fire_but_pair_still_works) {
    Stand s;
    s.plant.setFault(SimFault::BrokenWirePT04A, true);
    CHECK(s.toReady());  // tank band uses PT-04-2 alone
    CHECK(!(s.seq.checks() & check::SensorsOk));
    CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
}

TEST(slow_precharge_fails) {
    Stand s;
    s.plant.setFault(SimFault::SlowPrecharge, true);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 3000));
    CHECK(s.seq.abortReason() == AbortReason::PrechargeFailed);
    CHECK(s.seq.abortChannel() == ch::BUS1);
}

TEST(switch_interlocks) {
    Stand s;
    s.run(10);
    s.plant.setSwitch(in::ARM_KEY, false);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Interlock);
    s.plant.setSwitch(in::VALVES_SW, false);
    CHECK(s.cmd(Cmd::SetOutput, (out::V10_LOX_MAIN << 1) | 1u) == AckResult::Interlock);
    CHECK(s.cmd(Cmd::SetOutput, (out::K1_CONTACTOR << 1) | 1u) == AckResult::BadArgument);
    s.plant.setSwitch(in::VALVES_SW, true);
    CHECK(s.cmd(Cmd::SetOutput, (out::V10_LOX_MAIN << 1) | 1u) == AckResult::Ok);
    s.step();
    CHECK(s.seq.outputs() & bit(out::V10_LOX_MAIN));
    CHECK(s.cmd(Cmd::SetStage, 7) == AckResult::BadArgument);
    CHECK(s.cmd(Cmd::Fire) == AckResult::WrongState);
}

TEST(estop_during_pressurize) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    s.run(2000);
    s.plant.setSwitch(in::SAFE_CHAIN, false);
    s.run(5);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::SafetyChainOpen);
}

TEST(no_heartbeat_blocks_arm) {
    Stand s;
    s.heartbeat = false;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Interlock);
}

}  // namespace

int main() {
    for (const auto& t : registry()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "  ok  " : "  FAIL", t.name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
