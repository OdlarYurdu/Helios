// Tests for the shared core: protocol, sensor voting and the sequencer
// running against the plant model. No framework needed: run the binary,
// it prints each test and exits non-zero if any check failed.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "plant/plant.h"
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

    // What the PCU sees: the transmitters, then Sequencer::condition()
    // (gauge/absolute, FT-14 calculated), as PcuRuntime::tick does.
    uint8_t broken = kNoChannel;  // a channel whose wire is cut
    int events[32] = {};          // per EventCode
    Event lastManualOff;
    // Raw sensor readings changed by a test before Sequencer::condition().
    std::function<void(Snapshot&, State)> tweak;
    // Values changed after Sequencer::condition(): what the PCU itself sees
    // (e.g. the chamber pressure in bar(a), whatever each sensor's reference).
    std::function<void(Snapshot&, State)> tweakSeen;
    // Tick (ms) at which each state was last entered by step(), 0 = never.
    uint32_t enteredAt[static_cast<int>(State::COUNT)] = {};
    State lastState = State::Safe;
    void read() {
        plant.read(snap);
        if (tweak) tweak(snap, seq.state());
        if (broken < kChannelCount) {
            snap.value[broken] = 0;
            snap.status[broken] = static_cast<uint8_t>(ChannelStatus::WireBroken);
        }
        seq.condition(snap, ms);
        if (tweakSeen) tweakSeen(snap, seq.state());
    }
    void step() {
        ++ms;
        read();
        const uint16_t before = seq.outputs();
        seq.step(ms, snap, heartbeat);
        const uint16_t now = seq.outputs();
        if ((before & bit(out::V10_LOX_MAIN)) && !(now & bit(out::V10_LOX_MAIN))) loxMainClosedAt = ms;
        if ((before & bit(out::V15_FUEL_MAIN)) && !(now & bit(out::V15_FUEL_MAIN))) fuelMainClosedAt = ms;
        const float pumps[2] = {seq.pumpCommandKrpm(0), seq.pumpCommandKrpm(1)};
        const float tvc[2] = {seq.tvcCommandDeg(0), seq.tvcCommandDeg(1)};
        plant.step(1, now, pumps, tvc);
        sawState[static_cast<int>(seq.state())] = true;
        if (seq.state() != lastState) {
            lastState = seq.state();
            enteredAt[static_cast<int>(lastState)] = ms;
        }
        outputsEver |= now;
        if (seq.state() == State::Mainstage) {
            maxPc = std::fmax(maxPc, snap.value[ch::PT28]);
            ++mainstageMs;
        }
        Event e;
        while (seq.popEvent(e)) {
            ++events[static_cast<int>(e.code) & 31];
            if (e.code == EventCode::ManualOff) lastManualOff = e;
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
        read();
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
    t.flags = flag::SdOk | flag::LinkAlive;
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
    t.cmdToken = 0x13572468u;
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
    CHECK(r.cmdToken == 0x13572468u);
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
    const size_t n = encodeCommand(h, Command{Cmd::SetOutput, (5u << 1) | 1u, 0xA1B2C3D4u}, buf, sizeof buf);
    Header h2;
    const uint8_t* p = nullptr;
    size_t pn = 0;
    CHECK(decodeFrame(buf, n, h2, p, pn) == DecodeError::None);
    CHECK(h2.type == MsgType::Command);
    Command c;
    CHECK(decodeCommand(p, pn, c));
    CHECK(c.cmd == Cmd::SetOutput && c.arg == ((5u << 1) | 1u) && c.token == 0xA1B2C3D4u);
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
    CHECK(std::strcmp(busText("CAN 2"), "VESC 2 · CAN1 (isolated)") == 0);  // both VESCs on CAN1
}

TEST(two_sensor_group_voting) {
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    const VoteTolerance tol;  // 5 % of the mean and 1 % of the range
    v[ch::PT07_1] = 3.80f;
    v[ch::PT07_2] = 3.84f;
    Reading r = readGroup(v, st, grp::PT07, true, tol);
    CHECK(r.valid && !r.disagree && r.used == 2 && std::fabs(r.value - 3.82f) < 1e-4f);

    v[ch::PT07_2] = 4.6f;  // 19 % apart
    r = readGroup(v, st, grp::PT07, true, tol);
    CHECK(r.valid && r.disagree && r.value == 4.6f);  // high limit: take the higher
    CHECK(std::fabs(r.spread - 0.8f) < 1e-4f);
    r = readGroup(v, st, grp::PT07, false, tol);
    CHECK(r.value == 3.80f);                          // low limit: take the lower

    st[ch::PT07_1] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    r = readGroup(v, st, grp::PT07, true, tol);
    CHECK(r.valid && !r.disagree && r.used == 1 && r.value == 4.6f);  // broken one is ignored

    st[ch::PT07_2] = static_cast<uint8_t>(ChannelStatus::Short);
    CHECK(!readGroup(v, st, grp::PT07, true, tol).valid);

    // readVoted: a group member gives the group; a single sensor itself.
    st[ch::PT07_1] = st[ch::PT07_2] = 0;
    v[ch::PT07_2] = 3.84f;
    CHECK(std::fabs(readVoted(v, st, ch::PT07_2, true, tol).value - 3.82f) < 1e-4f);
    v[ch::PT04] = 3.7f;
    r = readVoted(v, st, ch::PT04, true, tol);
    CHECK(r.valid && r.used == 1 && r.value == 3.7f);
}

// Small values: 5 % of a near-zero mean is nothing, so the second tolerance
// (1 % of the sensor range) keeps two idle sensors from "disagreeing".
TEST(vote_tolerance_has_a_range_floor) {
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    v[ch::PT07_1] = 0.02f;
    v[ch::PT07_2] = 0.08f;  // 0.06 bar apart, under 1 % of 0..10 bar
    CHECK(!readGroup(v, st, grp::PT07, true, VoteTolerance{}).disagree);
    CHECK(readGroup(v, st, grp::PT07, true, VoteTolerance{5.0f, 0.1f}).disagree);
}

// The range is the fitted sensor's (range.TAG in the limits file), not the
// built-in one: with a 0..100 bar unit 1 % is 1 bar, not 0.1 bar.
TEST(vote_tolerance_takes_the_range_of_the_limits_file) {
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    v[ch::PT07_1] = 3.0f;
    v[ch::PT07_2] = 3.5f;
    Limits l = builtInLimits();
    CHECK(readGroup(v, st, grp::PT07, true, voteToleranceOf(l)).disagree);  // 0..10 bar: 0.1 bar
    l.chan[ch::PT07_1].max = l.chan[ch::PT07_2].max = 100.0f;
    CHECK(!readGroup(v, st, grp::PT07, true, voteToleranceOf(l)).disagree);
    Sequencer seq;
    CHECK(seq.setLimits(l));
    CHECK(!readGroup(v, st, grp::PT07, true, seq.voteTolerance()).disagree);  // what the PCU votes with
}

// Chamber pressure: PT-28, PT-29-1, PT-29-2, 2 out of 3 by the median.
TEST(chamber_pressure_is_the_median_of_three) {
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    const VoteTolerance tol;
    CHECK(kGroups[grp::PC].count == 3);
    v[ch::PT28] = 20.0f;
    v[ch::PT29_1] = 20.1f;
    v[ch::PT29_2] = 19.9f;
    Reading r = readGroup(v, st, grp::PC, false, tol);
    CHECK(r.valid && !r.disagree && r.used == 3 && r.value == 20.0f);

    // One sensor reads 0 (drifted, or a stuck transmitter): the median
    // ignores it and the floor does not trip; the group warns.
    v[ch::PT29_2] = 0.0f;
    r = readGroup(v, st, grp::PC, false, tol);
    CHECK(r.valid && r.disagree && r.value == 20.0f);
    // One reads high: the same, either way.
    v[ch::PT29_2] = 35.0f;
    r = readGroup(v, st, grp::PC, true, tol);
    CHECK(r.valid && r.disagree && r.value == 20.1f);

    // One failed: the two left vote like a pair.
    st[ch::PT29_2] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    r = readGroup(v, st, grp::PC, false, tol);
    CHECK(r.valid && !r.disagree && r.used == 2 && std::fabs(r.value - 20.05f) < 1e-4f);
    // Two failed: the last one alone.
    st[ch::PT29_1] = static_cast<uint8_t>(ChannelStatus::Stale);
    r = readGroup(v, st, grp::PC, false, tol);
    CHECK(r.valid && r.used == 1 && r.value == 20.0f);
    // All failed: no reading -> "no healthy sensor" abort in MAINSTAGE.
    st[ch::PT28] = static_cast<uint8_t>(ChannelStatus::Short);
    CHECK(!readGroup(v, st, grp::PC, false, tol).valid);
}

TEST(groups_are_consistent) {
    for (uint8_t g = 0; g < kGroupCount; ++g) {
        const SensorGroup& sg = kGroups[g];
        CHECK(sg.count >= 2 && sg.count <= kMaxGroupSize);
        for (uint8_t m = 0; m < sg.count; ++m) {
            CHECK(sg.member[m] < kChannelCount);
            CHECK(groupOf(sg.member[m]) == g);
            CHECK(kChannels[sg.member[m]].unit == kChannels[sg.member[0]].unit);
        }
        CHECK(findGroup(sg.tag) == g);
    }
    CHECK(groupOf(ch::PT04) == kNoGroup);
    CHECK(findGroup("PT-04") == kNoGroup);
    // Every redline names the first member of its group.
    for (size_t i = 0; i < kRedlineCount; ++i) {
        const uint8_t g = groupOf(kRedlines[i].channel);
        if (g != kNoGroup) CHECK(kGroups[g].member[0] == kRedlines[i].channel);
    }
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
    s.read();
    CHECK(s.snap.value[ch::LT06] < 80.0f);
    s.plant.refill();
    s.read();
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
    s.read();
    CHECK(s.snap.value[ch::LT06] > 5.0f && s.snap.value[ch::LT09] > 5.0f);
}

// The simulator's two tanks may have different sizes (tank.lox_litres,
// tank.fuel_litres; it took the LOX size for both): the same burn takes half
// the percentage out of a fuel tank twice as large.
TEST(model_tanks_have_their_own_size) {
    float used[2][2] = {};  // [small, large fuel tank][LOX, fuel], %
    for (int k = 0; k < 2; ++k) {
        Stand s;
        s.plant.setTankLitres(9.0f, k ? 18.0f : 9.0f);
        CHECK(s.plant.tankLitres(0) == 9.0f && s.plant.tankLitres(1) == (k ? 18.0f : 9.0f));
        CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
        CHECK(s.toReady());
        s.read();
        const float lox = s.snap.value[ch::LT06], fuel = s.snap.value[ch::LT09];
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(State::Safing, 40000));
        s.read();
        used[k][0] = lox - s.snap.value[ch::LT06];
        used[k][1] = fuel - s.snap.value[ch::LT09];
    }
    CHECK(used[0][1] > 10.0f);
    CHECK(std::fabs(used[1][1] - used[0][1] / 2.0f) < 1.0f);
    CHECK(std::fabs(used[1][0] - used[0][0]) < 1.0f);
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
    s.read();
    CHECK(std::fabs(s.snap.value[ch::ST12_1] - 26.0f) < 0.5f && std::fabs(s.snap.value[ch::ST19_1] - 26.0f) < 0.5f);
    CHECK(std::fabs(s.snap.value[ch::PT13] - 27.0f) < 1.5f);
    CHECK(std::fabs(s.snap.value[ch::PT20_1] - 32.0f) < 1.5f);
    CHECK(std::fabs(s.snap.value[ch::PT28] - 20.0f) < 1.0f);
    std::printf("    (26 krpm: LOX out %.1f bar, fuel out %.1f bar, Pc %.1f bar(a))\n", s.snap.value[ch::PT13],
                s.snap.value[ch::PT20_1], s.snap.value[ch::PT28]);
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
          (why == AbortReason::Redline && s.seq.abortChannel() == ch::PT28));
    CHECK(s.mainstageMs < 500);
    s.read();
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

// A20 (I2C) lost: DO_EN is low, no output can switch. main.cpp reports it
// every tick: a running test aborts, and ARM is refused until A20 is back.
TEST(output_stage_lost_aborts_and_blocks_arm) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(500);
    for (int i = 0; i < 50; ++i) {  // every tick while it is lost
        s.seq.setOutputStageOk(false, s.ms);
        s.step();
    }
    CHECK(s.seq.state() == State::Shutdown);  // hot abort: the controlled shutdown
    CHECK(s.seq.abortReason() == AbortReason::OutputStageLost);
    CHECK(s.seq.abortChannel() == kNoChannel);

    Stand t;
    t.run(10);
    t.seq.setOutputStageOk(false, t.ms);
    CHECK(t.seq.state() == State::Safe);  // nothing to abort in SAFE
    CHECK(t.seq.abortReason() == AbortReason::None);
    CHECK(t.cmd(Cmd::Arm) == AckResult::Interlock);
    CHECK(t.seq.state() == State::Safe);
    t.seq.setOutputStageOk(true, t.ms);  // A20 answers again
    CHECK(t.cmd(Cmd::Arm) == AckResult::Ok);
    CHECK(std::strcmp(abortReasonText(AbortReason::OutputStageLost), "") != 0);
}

// What main.cpp hands the sequencer: A20 answering AND the U9 watchdog latch
// armed. Reports (open load, a switch fault, a VESC) do not stop the outputs.
TEST(output_stage_usable_needs_a20_and_armed_watchdog_latch) {
    CHECK(act::outputStageUsable(0));
    CHECK(act::outputStageUsable(act::OutputOpenLoad | act::OutputFault | act::Vesc1Offline | act::InputsLost));
    CHECK(!act::outputStageUsable(act::OutputsLost));
    CHECK(!act::outputStageUsable(act::WdtLatched));
    static_assert(act::kBits == 16 && act::WdtLatched == 0x8000, "16 actuator bits, the latch the top one");
    CHECK(std::strcmp(actuatorBitText(act::WdtLatched), "?") != 0);
    static_assert(in::WDT_OK == 10 && in::COUNT == 11, "WDT OK is input 10 of 11");
    CHECK(std::strcmp(kInputs[in::WDT_OK].tag, "WDT OK") == 0);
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
    CHECK(s.seq.abortChannel() == ch::ST12_1);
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
        if (r.channel != ch::ST12_1 && r.channel != ch::ST19_1) continue;
        ++found;
        const float sp = cfg.pumpSetpointKrpm[r.channel == ch::ST12_1 ? 0 : 1];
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
    CHECK(s.seq.abortChannel() == ch::PT04);
    CHECK(!(s.seq.outputs() & bit(out::V4_LOX_VENT)));  // vent de-energised = open
}

// PT-04 is one sensor in sensor list Rev A: no backup, so when it fails with the tanks
// pressurised the run stops ("no healthy sensor").
TEST(pt04_failure_aborts_no_healthy_sensor) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    s.run(2000);
    s.plant.setFault(SimFault::PT04Fails, true);
    CHECK(s.runUntil(State::Safing, 1000));
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(s.seq.abortChannel() == ch::PT04);
}

// A broken wire on one of a pair: the pair keeps working on the other one,
// but FIRE needs every abort sensor healthy.
TEST(broken_wire_blocks_fire_but_group_still_works) {
    Stand s;
    s.broken = ch::PT07_1;
    CHECK(s.toReady());  // fuel tank band uses PT-07-2 alone
    CHECK(!(s.seq.checks() & check::SensorsOk));
    CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
}

// PT-20-2 drifts away from PT-20-1: after vote.warn_ms the PCU raises the
// group warning (event + telemetry bit); nothing aborts.
TEST(drifting_pair_member_warns_once) {
    Stand s;
    s.run(10);
    s.plant.setFault(SimFault::PairDrift, true);
    // Pumps stopped: PT-20 reads ~tank pressure; the drift alone (3 bar) is
    // far apart at that level.
    int events = 0;
    for (int i = 0; i < 15000; ++i) {
        ++s.ms;
        s.read();
        s.seq.step(s.ms, s.snap, true);
        const float pumps[2] = {0, 0};
        s.plant.step(1, s.seq.outputs(), pumps);
        Event e;
        while (s.seq.popEvent(e)) {
            if (e.code == EventCode::PairDisagree) {
                ++events;
                CHECK(e.arg == grp::PT20 && e.channel == ch::PT20_1);
                CHECK(e.value > 0.5f);  // the spread when it was raised
            }
        }
    }
    CHECK(events == 1);
    CHECK(s.seq.pairWarning());
    CHECK((s.seq.groupWarnings() >> grp::PT20) & 1u);
    CHECK(s.seq.state() == State::Safe);
    Telemetry t;
    s.seq.fillTelemetry(t);
    CHECK((t.groupWarn >> grp::PT20) & 1u);
    CHECK(t.flags & flag::PairWarning);
}

// IT-36 battery current, sensor list Rev A: > 250 A while the pumps spin up, so the
// 300 A limit holds for 300 ms in START (redline.IT-36-1.high.start_ms) and
// 50 ms after it.
TEST(it36_current_limit_has_a_start_allowance) {
    const SequencerConfig cfg;
    bool found = false;
    for (size_t i = 0; i < kRedlineCount; ++i) {
        const Redline& r = kRedlines[i];
        if (r.channel != ch::IT36_1A && r.channel != ch::IT36_2A) continue;
        found = true;
        CHECK(r.high == 300.0f && r.persistMs == 50 && r.persistStartMs == 300 && r.placeholder);
        CHECK(std::strncmp(r.owner, "EL", 2) == 0);
    }
    CHECK(found);

    // 320 A on both sensors of battery 1 for 250 ms of START: no abort.
    Stand s;
    uint32_t startAt = 0;
    s.tweak = [&](Snapshot& sn, State st) {
        if (st != State::Start) return;
        if (!startAt) startAt = s.ms;
        if (s.ms - startAt < 250) sn.value[ch::IT36_1A] = sn.value[ch::IT36_1B] = 320.0f;
    };
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 30000));
    CHECK(s.seq.abortReason() == AbortReason::None);

    // Held past 300 ms in START: abort on IT-36-1.
    Stand b;
    b.tweak = [&](Snapshot& sn, State st) {
        if (st == State::Start) sn.value[ch::IT36_1A] = sn.value[ch::IT36_1B] = 320.0f;
    };
    CHECK(b.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(b.toReady());
    CHECK(b.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(b.runUntil(State::Start, 20000));
    b.run(280);
    CHECK(b.seq.state() == State::Start);
    CHECK(b.runUntil(State::Shutdown, 100));
    CHECK(b.seq.abortReason() == AbortReason::Redline && b.seq.abortChannel() == ch::IT36_1A);

    // In MAINSTAGE the plain 50 ms.
    Stand m;
    m.tweak = [&](Snapshot& sn, State st) {
        if (st == State::Mainstage) sn.value[ch::IT36_2A] = sn.value[ch::IT36_2B] = 320.0f;
    };
    CHECK(m.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(m.toReady());
    CHECK(m.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(m.runUntil(State::Mainstage, 20000));
    m.run(45);
    CHECK(m.seq.state() == State::Mainstage);
    CHECK(m.runUntil(State::Shutdown, 20));
    CHECK(m.seq.abortChannel() == ch::IT36_2A);
}

// FT-14 is calculated from the LOX injector drop (PT-15 + ambient - Pc):
// 0.52 L/s at the design point with CdA 16 mm^2, and it agrees with the
// LT-06 level fall (no FlowMismatch warning).
TEST(ft14_is_calculated_and_cross_checked) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(2500);
    s.read();
    CHECK(s.snap.status[ch::FT14] == static_cast<uint8_t>(ChannelStatus::Ok));
    CHECK(std::fabs(s.snap.value[ch::FT14] - 0.52f) < 0.05f);
    CHECK(std::fabs(s.seq.ft14LevelLps() - 0.52f) < 0.1f);
    std::printf("    (FT-14 %.3f L/s from dP, %.3f L/s from the LT-06 fall)\n", s.snap.value[ch::FT14],
                s.seq.ft14LevelLps());
    CHECK(s.runUntil(State::Safing, 20000));
    CHECK(s.events[static_cast<int>(EventCode::FlowMismatch)] == 0);

    // A wrong CdA (twice the area) reads ~2x: the cross-check warns, no abort.
    SequencerConfig cfg;
    cfg.ft14CdAmm2 = 32.0f;
    Stand w;
    w.seq = Sequencer(cfg);
    CHECK(w.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(w.toReady());
    CHECK(w.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(w.runUntil(State::Safing, 30000));
    CHECK(w.events[static_cast<int>(EventCode::FlowMismatch)] >= 1);
    CHECK(w.seq.abortReason() == AbortReason::None);

    // No Pc sensor left: FT-14 cannot be calculated -> Stale, not a number.
    Snapshot sn;
    for (auto& st : sn.status) st = 0;
    sn.status[ch::PT28] = sn.status[ch::PT29_1] = sn.status[ch::PT29_2] =
        static_cast<uint8_t>(ChannelStatus::WireBroken);
    Sequencer q;
    q.condition(sn, 1);
    CHECK(sn.status[ch::FT14] == static_cast<uint8_t>(ChannelStatus::Stale));
}

// A gauge transmitter set as "absolute" reads 1 atm low: PT-04 never gets
// into its band, so pressurisation times out (the safe failure).
TEST(gauge_sensor_set_as_absolute_reads_low) {
    Stand s;
    s.plant.setFault(SimFault::GaugeAsAbsolute, true);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    s.run(15000);
    CHECK(s.snap.value[ch::PT04] < 3.0f);
    CHECK(s.snap.value[ch::PT07_1] > 3.5f);
    CHECK(s.runUntil(State::Safing, 120000));
    CHECK(s.seq.abortReason() == AbortReason::PressurizeTimeout);
}

// An abort while the pre-charge is still running stops it in SAFING: KP
// opens and K never closes, even when no speed sensor says the pumps are
// stopped (which would otherwise keep the contactors for
// stop.contactor_open_ms). SAFE is accepted at once.
TEST(an_unfinished_precharge_stops_in_safing) {
    Stand s;
    s.tweakSeen = [](Snapshot& n, State st) {
        if (st != State::Safing) return;
        for (uint8_t c : {ch::ST12_1, ch::ST12_2, ch::ST19_1, ch::ST19_2})
            n.status[c] = static_cast<uint8_t>(ChannelStatus::Stale);
    };
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(50);
    CHECK(s.seq.outputs() & bit(out::KP1_PRECHARGE));
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);
    const uint16_t contactors = bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR) | bit(out::KP1_PRECHARGE) |
                                bit(out::KP2_PRECHARGE);
    uint16_t seen = 0;
    for (int i = 0; i < 3000; ++i) {
        s.step();
        seen |= s.seq.outputs();
    }
    CHECK(s.seq.state() == State::Safing);
    CHECK(!(seen & contactors));
    CHECK(s.cmd(Cmd::Safe) == AckResult::Ok);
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

// After the pre-charge a contactor must stay closed: its aux contact is
// watched until SAFE. Chatter shorter than precharge.contactor_confirm_ms
// (200 ms) is ignored; a real drop-out aborts, and the contactor is no longer
// driven (it must not close again onto an empty ESC bank).
TEST(contactor_dropping_out_after_precharge_aborts) {
    Stand s;
    CHECK(s.toReady());
    int left = 0;  // ms of K1 aux open still to come
    s.tweak = [&](Snapshot& sn, State) {
        if (left > 0) {
            sn.inputs = static_cast<uint16_t>(sn.inputs & ~bit(in::K1_AUX));
            --left;
        }
    };
    left = 150;  // chatter
    s.run(400);
    CHECK(s.seq.state() == State::Ready && s.seq.prechargeDone());
    left = 1000000;  // K1 open for good
    s.run(199);
    CHECK(s.seq.state() == State::Ready);
    s.run(2);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
    CHECK(!(s.seq.outputs() & bit(out::K1_CONTACTOR)));
    CHECK(!s.seq.prechargeDone() && !(s.seq.checks() & check::Precharge));
}

// K2 opens by itself: its aux contact opens and the battery current stops.
static void k2DropsOut(Snapshot& sn, State) {
    sn.inputs = static_cast<uint16_t>(sn.inputs & ~bit(in::K2_AUX));
    sn.value[ch::IT36_2A] = sn.value[ch::IT36_2B] = 0.0f;
}

TEST(contactor_dropping_out_in_mainstage_is_hot_abort) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(300);
    s.tweak = k2DropsOut;
    CHECK(s.runUntil(State::Shutdown, 400));
    CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
    CHECK(!(s.seq.outputs() & bit(out::K2_CONTACTOR)));
    s.run(300);
    CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);  // controlled: LOX first
}

// E-stop or ARM key in a burn: the hardware opens K1/K2, so the VESCs have
// no battery. A speed ramp-down would make them brake the spinning pumps
// and pump that energy into their capacitor bank alone (over-voltage). The
// PCU releases the motors instead (command 0 -> SET_CURRENT 0, coast). A
// normal abort keeps the contactors closed and still ramps down.
static void releasedOnCut(uint8_t sw, AbortReason why) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(300);
    CHECK(s.seq.pumpCommandKrpm(0) > 20.0f && s.seq.pumpCommandKrpm(1) > 20.0f);
    s.plant.setSwitch(sw, false);
    s.step();
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == why);
    bool released = true;
    for (int i = 0; i < 300 && s.seq.state() == State::Shutdown; ++i) {
        if (s.seq.pumpCommandKrpm(0) != 0.0f || s.seq.pumpCommandKrpm(1) != 0.0f) released = false;
        s.step();
    }
    CHECK(released);
}

TEST(estop_in_a_burn_releases_the_pumps_instead_of_braking) {
    releasedOnCut(in::SAFE_CHAIN, AbortReason::SafetyChainOpen);
    releasedOnCut(in::ARM_KEY, AbortReason::ArmKeyOff);
    // Contactors closed (operator ABORT): ramp down, the battery takes it.
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(300);
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);
    s.run(50);
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.pumpCommandKrpm(0) > 10.0f && s.seq.pumpCommandKrpm(1) > 10.0f);
}

// A21 lost in a burn: every input reads as off, but A21 is on 24V_AUX and
// +5V, not behind the E-stop, so nothing was cut. The switch watch aborts (an
// unknown chain is an open one); the contactors stay driven (their aux
// contacts are unknown, not open) and the pumps ramp down into the battery
// in 0.4 s, as in any hot abort, instead of coasting.
TEST(input_stage_lost_in_a_burn_ramps_the_pumps_down) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(300);
    s.seq.setInputStageOk(false);
    s.tweak = [](Snapshot& sn, State) { sn.inputs = 0; };
    s.step();
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == AbortReason::SafetyChainOpen);
    s.run(200);
    CHECK(s.seq.pumpCommandKrpm(0) > 10.0f && s.seq.pumpCommandKrpm(1) > 10.0f);
    s.run(150);
    CHECK(s.seq.pumpCommandKrpm(0) > 0.0f && s.seq.pumpCommandKrpm(0) < 5.0f);  // still ramping at 0.35 s
    CHECK(s.seq.outputs() & bit(out::K1_CONTACTOR));
    CHECK(s.seq.outputs() & bit(out::K2_CONTACTOR));
    // A21 answers again: the aux contacts read closed, nothing more happens.
    s.seq.setInputStageOk(true);
    s.tweak = nullptr;
    s.run(300);
    CHECK(s.seq.abortReason() == AbortReason::SafetyChainOpen);
    CHECK(s.seq.outputs() & bit(out::K1_CONTACTOR));
    // Lost again for the rest: SAFING still opens the contactors once the
    // pumps have stopped (or after stop.contactor_open_ms).
    s.seq.setInputStageOk(false);
    s.tweak = [](Snapshot& sn, State) { sn.inputs = 0; };
    CHECK(s.runUntil(State::Safing, 10000));
    s.run(6000);
    CHECK(!(s.seq.outputs() & (bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR))));
}

// A real E-stop in a burn, then A21 lost a moment later (the contactors
// breaking the pump current is a likely moment for an I2C error). The PCU saw
// the cut: the pumps stay released for the rest of the test. Up to the
// v0.10.1 full check the lost A21 hid the cut again and the pumps were braked
// into the open contactors (up to 24 krpm asked for 20 ms after the E-stop).
TEST(estop_then_input_stage_lost_keeps_the_pumps_released) {
    for (const uint32_t gapMs : {1u, 20u, 150u}) {
        Stand s;
        CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
        CHECK(s.toReady());
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(State::Mainstage, 20000));
        s.run(300);
        s.plant.setSwitch(in::SAFE_CHAIN, false);
        s.step();
        CHECK(s.seq.state() == State::Shutdown);
        CHECK(s.seq.pumpCommandKrpm(0) == 0.0f && s.seq.pumpCommandKrpm(1) == 0.0f);
        s.run(gapMs);
        s.seq.setInputStageOk(false);
        s.tweak = [](Snapshot& sn, State) { sn.inputs = 0; };
        bool released = true;
        for (int i = 0; i < 400 && s.seq.state() == State::Shutdown; ++i) {
            s.step();
            if (s.seq.pumpCommandKrpm(0) != 0.0f || s.seq.pumpCommandKrpm(1) != 0.0f) released = false;
        }
        CHECK(released);
    }
}

// The I2C bus fails in a burn: A20 is lost (DO_EN low, so K1/K2 open in
// hardware), alone or with A21 on the same bus. The PCU knows the contactors
// are off: the pumps are released at once, and K1/K2 are not asked for again,
// so they cannot close without the pre-charge when A20 answers before SAFING.
// Up to the v0.10.1 full check the pumps were braked into the open contactors
// (for 200 ms with A21 answering, for the whole ramp-down with A21 lost) and
// K1/K2 stayed asked for.
TEST(output_stage_lost_in_a_burn_releases_the_pumps_and_the_contactors) {
    for (int with21 = 0; with21 < 2; ++with21) {
        Stand s;
        CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
        CHECK(s.toReady());
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(State::Mainstage, 20000));
        s.run(300);
        if (with21) s.tweak = [](Snapshot& sn, State) { sn.inputs = 0; };
        const uint16_t k = static_cast<uint16_t>(bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR) |
                                                 bit(out::KP1_PRECHARGE) | bit(out::KP2_PRECHARGE));
        bool released = true, kOff = true;
        for (int i = 0; i < 300; ++i) {  // main.cpp reports it every tick while it is lost
            s.seq.setOutputStageOk(false, s.ms);
            s.seq.setInputStageOk(with21 == 0);
            s.step();
            if (s.seq.pumpCommandKrpm(0) != 0.0f || s.seq.pumpCommandKrpm(1) != 0.0f) released = false;
            if (s.seq.outputs() & k) kOff = false;
        }
        CHECK(s.seq.abortReason() == AbortReason::OutputStageLost);
        CHECK(released);
        CHECK(kOff);
        // A20 answers again, A21 (if lost) does not: nothing closes.
        for (int i = 0; i < 500; ++i) {
            s.seq.setOutputStageOk(true, s.ms);
            s.seq.setInputStageOk(with21 == 0);
            s.step();
            if (s.seq.outputs() & k) kOff = false;
            if (s.seq.pumpCommandKrpm(0) != 0.0f || s.seq.pumpCommandKrpm(1) != 0.0f) released = false;
        }
        CHECK(released);
        CHECK(kOff);
        CHECK(s.seq.state() != State::Safe);  // SAFE still needs the operator
    }
}

// K2 drops out in a burn: PU2 has no battery and is released; PU1 still
// has its own and ramps down as usual.
TEST(lost_contactor_releases_only_its_own_pump) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(300);
    s.tweak = k2DropsOut;
    s.run(100);  // aux chatter shorter than 200 ms: nothing changes
    CHECK(s.seq.state() == State::Mainstage);
    CHECK(s.seq.pumpCommandKrpm(1) > 20.0f);
    CHECK(s.runUntil(State::Shutdown, 400));
    CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
    s.run(20);
    CHECK(s.seq.pumpCommandKrpm(1) == 0.0f);
    CHECK(s.seq.pumpCommandKrpm(0) > 10.0f);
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

// --- Abort reasons that had no test of their own (outside review, 11 Dec) ---

// ABORT from the console arrives between two 1 ms ticks (as in PcuRuntime:
// packet, then tick): the LOX main closes on the next tick, the fuel main
// 200 ms after the abort, so 199 ms after the LOX main.
TEST(operator_abort_in_mainstage_is_hot_abort) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(500);
    const int32_t abortAt = static_cast<int32_t>(s.ms);
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == AbortReason::Operator);
    s.run(300);
    CHECK(s.loxMainClosedAt == abortAt + 1);   // LOX first, on the next tick
    CHECK(s.fuelMainClosedAt == abortAt + 200);
}

TEST(operator_abort_in_safe_changes_nothing) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);  // always accepted
    s.run(10);
    CHECK(s.seq.state() == State::Safe);
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);  // nothing latched
}

// SAFE check-out: open the He isolation V1 and the LOX main V10 by hand.
static void openTwoByHand(Stand& s) {
    s.run(10);
    CHECK(s.cmd(Cmd::SetOutput, (out::V1_HE_ISOLATION << 1) | 1u) == AckResult::Ok);
    CHECK(s.cmd(Cmd::SetOutput, (out::V10_LOX_MAIN << 1) | 1u) == AckResult::Ok);
    s.step();
    CHECK(s.seq.outputs() == (bit(out::V1_HE_ISOLATION) | bit(out::V10_LOX_MAIN)));
}

TEST(operator_abort_in_safe_closes_the_valves_opened_by_hand) {
    Stand s;
    openTwoByHand(s);
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);
    s.step();
    CHECK(s.seq.outputs() == 0);
    CHECK(s.seq.state() == State::Safe);
    CHECK(s.events[static_cast<int>(EventCode::ManualOff)] == 1);
    CHECK(s.lastManualOff.arg == (bit(out::V1_HE_ISOLATION) | bit(out::V10_LOX_MAIN)));
    CHECK(s.lastManualOff.value == static_cast<float>(ManualOffReason::Abort));
    // A second ABORT with nothing open says nothing more.
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);
    s.step();
    CHECK(s.events[static_cast<int>(EventCode::ManualOff)] == 1);
}

TEST(no_valve_opens_by_hand_without_a_heartbeat) {
    Stand s;
    s.heartbeat = false;
    s.run(10);
    CHECK(s.cmd(Cmd::SetOutput, (out::V1_HE_ISOLATION << 1) | 1u) == AckResult::Interlock);
    CHECK(s.cmd(Cmd::SetOutput, out::V1_HE_ISOLATION << 1) == AckResult::Ok);  // OFF always goes
    s.step();
    CHECK(s.seq.outputs() == 0);
    CHECK(s.events[static_cast<int>(EventCode::ManualOff)] == 0);
    s.heartbeat = true;
    s.step();
    CHECK(s.cmd(Cmd::SetOutput, (out::V1_HE_ISOLATION << 1) | 1u) == AckResult::Ok);
}

TEST(link_loss_in_safe_closes_the_valves_opened_by_hand) {
    Stand s;
    openTwoByHand(s);
    s.heartbeat = false;  // PcuRuntime: no heartbeat for link.heartbeat_timeout_ms
    s.step();
    CHECK(s.seq.outputs() == 0);
    CHECK(s.seq.state() == State::Safe);
    CHECK(s.lastManualOff.value == static_cast<float>(ManualOffReason::LinkLost));
    // Link back: nothing opens again by itself.
    s.heartbeat = true;
    s.run(10);
    CHECK(s.seq.outputs() == 0);
}

TEST(a_valve_opened_by_hand_closes_by_itself_after_60_s) {
    Stand s;
    openTwoByHand(s);
    s.run(30000);
    // V10 again: its 60 s start over, V1 keeps its own.
    CHECK(s.cmd(Cmd::SetOutput, (out::V10_LOX_MAIN << 1) | 1u) == AckResult::Ok);
    s.run(Sequencer::kManualMaxMs - 30000 - 3);
    CHECK(s.seq.outputs() == (bit(out::V1_HE_ISOLATION) | bit(out::V10_LOX_MAIN)));
    s.run(3);
    CHECK(s.seq.outputs() == bit(out::V10_LOX_MAIN));
    CHECK(s.lastManualOff.arg == bit(out::V1_HE_ISOLATION));
    CHECK(s.lastManualOff.value == static_cast<float>(ManualOffReason::TimeLimit));
    s.run(30000);
    CHECK(s.seq.outputs() == 0);
    CHECK(s.events[static_cast<int>(EventCode::ManualOff)] == 2);
}

TEST(arm_key_off_aborts_cold) {
    Stand s;
    CHECK(s.toReady());
    s.plant.setSwitch(in::ARM_KEY, false);
    s.run(5);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::ArmKeyOff);
    CHECK(!(s.outputsEver & (bit(out::E1_IGNITER) | bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
}

TEST(valves_switch_off_aborts_only_once_valves_are_in_use) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.plant.setSwitch(in::VALVES_SW, false);
    s.run(1000);
    CHECK(s.seq.state() == State::Armed);  // ARMED: no valve moves yet
    s.plant.setSwitch(in::VALVES_SW, true);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    s.run(2000);
    s.plant.setSwitch(in::VALVES_SW, false);
    s.run(5);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::ValvesSwitchOff);
}

TEST(igniter_switch_off_in_terminal_aborts_before_ignition) {
    Stand s;
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    s.run(1000);
    CHECK(s.seq.state() == State::Terminal);
    s.plant.setSwitch(in::IGNITER_SW, false);
    s.run(5);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::IgniterSwitchOff);
    CHECK(!(s.outputsEver & (bit(out::E1_IGNITER) | bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
}

// A check that stays red for count.check_hold_ms (50 ms) aborts the count.
TEST(fire_check_going_red_in_the_count_aborts) {
    Stand s;
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    s.run(1000);
    CHECK(s.seq.state() == State::Terminal);
    s.broken = ch::PT07_1;  // the group still works, SensorsOk goes red
    s.run(49);
    CHECK(s.seq.state() == State::Terminal);
    s.run(1);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::FireCheckFailed);
    CHECK(!(s.outputsEver & (bit(out::E1_IGNITER) | bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
}

// A dip shorter than count.check_hold_ms (e.g. the fuel line filling when
// V13 opens) does not waste the chill-down: the count goes on to IGNITION.
TEST(a_short_check_dip_in_the_count_does_not_abort) {
    Stand s;
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    s.run(1000);
    s.broken = ch::PT07_1;
    s.run(30);
    s.broken = kNoChannel;
    CHECK(s.seq.state() == State::Terminal);
    CHECK(s.runUntil(State::Ignition, 10000));
    CHECK(s.seq.abortReason() == AbortReason::None);
}

// The grace never reaches IGNITION: a check red at spark-on aborts at once.
TEST(a_check_red_at_spark_on_aborts_at_once) {
    Stand s;
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    const int32_t spark = s.seq.config().ignitionAtMs;
    while (s.seq.state() == State::Terminal && s.seq.tMs() < spark - 10) s.step();
    s.broken = ch::PT07_1;
    s.run(11);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::FireCheckFailed);
    CHECK(!s.sawState[static_cast<int>(State::Ignition)]);
    CHECK(!(s.outputsEver & bit(out::E1_IGNITER)));
}

// count.check_hold_ms = 0: no grace, a red check aborts on the next tick.
TEST(check_hold_zero_aborts_the_count_at_once) {
    SequencerConfig cfg;
    cfg.fireCheckHoldMs = 0;
    Stand s;
    s.seq = Sequencer(cfg);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    s.run(1000);
    s.broken = ch::PT07_1;
    s.run(1);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::FireCheckFailed);
}

TEST(lox_pump_never_cold_is_chilldown_timeout) {
    Stand s;
    // TT-10 stays warm: the chill valve flows but the pump never gets cold.
    s.tweak = [](Snapshot& snap, State) {
        snap.value[ch::TT10_1] = 20.0f;
        snap.value[ch::TT10_2] = 20.0f;
    };
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    CHECK(s.runUntil(State::Chilldown, 120000));
    const uint32_t start = s.ms;
    CHECK(s.runUntil(State::Safing, s.seq.config().chilldownTimeoutMs + 1000));
    CHECK(s.seq.abortReason() == AbortReason::ChilldownTimeout);
    CHECK(s.ms - start >= s.seq.config().chilldownTimeoutMs);
    CHECK(!s.sawState[static_cast<int>(State::Ready)]);
}

}  // namespace


// ------------------------------------------- START checks (TRACEABILITY G1) --

namespace {
constexpr int kStart = static_cast<int>(State::Start);
constexpr int kMainstage = static_cast<int>(State::Mainstage);
constexpr int kShutdown = static_cast<int>(State::Shutdown);
constexpr int kPurge = static_cast<int>(State::Purge);
constexpr int kSafing = static_cast<int>(State::Safing);

// The chamber pressure the PCU sees (PT-28, PT-29-1, PT-29-2, bar(a)) held
// at pc from T0 on, as if the chamber did not light or burned weakly.
void holdChamberInStart(Stand& s, float pc) {
    s.tweakSeen = [pc](Snapshot& n, State st) {
        if (st == State::Start) n.value[ch::PT28] = n.value[ch::PT29_1] = n.value[ch::PT29_2] = pc;
    };
}

bool fireUntil(Stand& s, State st, uint32_t maxMs = 20000) {
    return s.cmd(Cmd::SetStage, 5) == AckResult::Ok && s.toReady() && s.cmd(Cmd::Fire) == AckResult::Ok &&
           s.runUntil(st, maxMs);
}
}  // namespace

// The chamber does not light: Pc stays at ambient. The first check
// (start.pc_check1_ms = 300, Pc must be above start.pc_check1_bar = 2) stops
// the test at T+0.3 s exactly, with the controlled shutdown (the mains are
// open in START). At exactly 2.0 bar it aborts too: "above" is strict.
TEST(start_check_at_0_3_s_aborts_when_the_chamber_does_not_light) {
    for (float pc : {1.0f, 2.0f}) {
        Stand s;
        holdChamberInStart(s, pc);
        CHECK(fireUntil(s, State::Shutdown));
        CHECK(s.seq.abortReason() == AbortReason::StartPcLow);
        CHECK(s.seq.abortChannel() == ch::PT28);
        CHECK(s.enteredAt[kStart] > 0);
        CHECK(s.enteredAt[kShutdown] - s.enteredAt[kStart] == 300);
        CHECK(!s.sawState[kMainstage]);
        s.run(300);
        CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);  // LOX first, as in every hot abort
    }
}

// Pc above the first check but under the second (start.pc_check2_bar = 16 at
// start.pc_check2_ms = 1000): no abort at T+0.3 s, abort at T+1.0 s exactly,
// never MAINSTAGE.
TEST(start_check_at_1_0_s_aborts_when_pc_stays_low) {
    for (float pc : {2.5f, 15.9f}) {
        Stand s;
        holdChamberInStart(s, pc);
        CHECK(fireUntil(s, State::Shutdown));
        CHECK(s.seq.abortReason() == AbortReason::StartPcLow);
        CHECK(s.seq.abortChannel() == ch::PT28);
        CHECK(s.enteredAt[kShutdown] - s.enteredAt[kStart] == 1000);
        CHECK(!s.sawState[kMainstage]);
    }
}

// A good start passes both checks and enters MAINSTAGE at T+1.0 s; the check
// times are read from the limits file (start.pc_check1_ms / _check2_ms).
TEST(start_checks_follow_the_limits_file_times) {
    {
        Stand s;
        CHECK(fireUntil(s, State::Mainstage));
        CHECK(s.seq.abortReason() == AbortReason::None);
        CHECK(s.enteredAt[kMainstage] - s.enteredAt[kStart] == 1000);
    }
    SequencerConfig cfg;
    cfg.pcCheck1Ms = 500;
    cfg.pcCheck2Ms = 800;  // at most 1000: the limits file refuses more (the 1 s stage)
    {
        Stand s;  // not lit: the first check, now at T+0.5 s
        s.seq = Sequencer(cfg);
        holdChamberInStart(s, 1.0f);
        CHECK(fireUntil(s, State::Shutdown));
        CHECK(s.seq.abortReason() == AbortReason::StartPcLow);
        CHECK(s.enteredAt[kShutdown] - s.enteredAt[kStart] == 500);
    }
    {
        Stand s;  // a good start: MAINSTAGE at T+0.8 s
        s.seq = Sequencer(cfg);
        CHECK(fireUntil(s, State::Mainstage));
        CHECK(s.seq.abortReason() == AbortReason::None);
        CHECK(s.enteredAt[kMainstage] - s.enteredAt[kStart] == 800);
    }
}

// --------------------------------- SHUTDOWN and PURGE timing (TRACEABILITY G2) --

// Normal end of a burn: the pump commands fall in a straight line to zero in
// stop.pump_ramp_down_ms (400 ms); SHUTDOWN ends once both pumps read stopped
// (pumps.stopped_krpm), not before the ramp; PURGE opens both vents with
// every main and tank outlet shut for stop.purge_ms (5 s); then SAFING.
TEST(shutdown_ramps_pumps_down_then_purges_once_they_stop) {
    Stand s;
    CHECK(fireUntil(s, State::Shutdown));
    CHECK(s.seq.abortReason() == AbortReason::None);
    const float full = s.seq.config().pumpSetpointKrpm[0];
    s.run(200);
    CHECK(std::fabs(s.seq.pumpCommandKrpm(0) - full / 2) < 0.2f);
    CHECK(std::fabs(s.seq.pumpCommandKrpm(1) - s.seq.config().pumpSetpointKrpm[1] / 2) < 0.2f);
    s.run(200);
    CHECK(s.seq.pumpCommandKrpm(0) == 0.0f && s.seq.pumpCommandKrpm(1) == 0.0f);
    CHECK(s.runUntil(State::Purge, 5000));
    const uint32_t shutdownMs = s.enteredAt[kPurge] - s.enteredAt[kShutdown];
    CHECK(shutdownMs >= 400 && shutdownMs < s.seq.config().shutdownTimeoutMs);  // the pumps, not the time-out
    // The PCU's own reading of both pump groups (the go/no-go bit) says stopped.
    CHECK(s.seq.checks() & check::PumpsStopped);

    const uint16_t o = s.seq.outputs();
    CHECK((o & bit(out::V4_LOX_VENT)) && (o & bit(out::V6_FUEL_VENT)));
    CHECK(!(o & (bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN) | bit(out::V8_LOX_TANK_OUTLET) |
                 bit(out::V13_FUEL_TANK_OUTLET))));
    CHECK(s.runUntil(State::Safing, 10000));
    CHECK(s.enteredAt[kSafing] - s.enteredAt[kPurge] == 5000);
    std::printf("    (pumps read stopped %.3f s after the shutdown began)\n", shutdownMs / 1000.0);
}

// A pump speed sensor stuck at full speed: SHUTDOWN still ends at
// stop.timeout_ms (3 s) with both pump commands at zero, and SAFING opens the
// contactors stop.contactor_open_ms (5 s) later without waiting for the pumps.
TEST(shutdown_times_out_when_the_pump_speed_never_falls) {
    for (uint32_t openMs : {5000u, 2000u}) {
        Stand s;
        SequencerConfig cfg;
        cfg.contactorOpenMaxMs = openMs;
        s.seq = Sequencer(cfg);
        s.tweakSeen = [](Snapshot& n, State st) {
            if (st == State::Shutdown || st == State::Purge || st == State::Safing)
                n.value[ch::ST12_1] = n.value[ch::ST12_2] = n.value[ch::ST19_1] = n.value[ch::ST19_2] = 26.0f;
        };
        CHECK(fireUntil(s, State::Shutdown));
        CHECK(s.runUntil(State::Purge, 10000));
        CHECK(s.enteredAt[kPurge] - s.enteredAt[kShutdown] == s.seq.config().shutdownTimeoutMs);
        CHECK(s.seq.pumpCommandKrpm(0) == 0.0f && s.seq.pumpCommandKrpm(1) == 0.0f);
        CHECK(s.runUntil(State::Safing, 10000));
        const uint16_t k = bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR);
        uint32_t openedAt = 0;
        for (int i = 0; i < 6000 && !openedAt; ++i) {
            s.step();
            if (!(s.seq.outputs() & k)) openedAt = s.ms;
        }
        CHECK(openedAt - s.enteredAt[kSafing] == openMs);
    }
}

// The three times come from the limits file: stop.pump_ramp_down_ms = 0
// stops the pump commands on the first tick, stop.timeout_ms and
// stop.purge_ms set the lengths of SHUTDOWN and PURGE.
TEST(shutdown_and_purge_follow_the_limits_file_times) {
    SequencerConfig cfg;
    cfg.pumpRampDownMs = 0;
    cfg.shutdownTimeoutMs = 1000;
    cfg.purgeMs = 2000;
    Stand s;
    s.seq = Sequencer(cfg);
    s.tweakSeen = [](Snapshot& n, State st) {
        if (st == State::Shutdown) n.value[ch::ST12_1] = n.value[ch::ST12_2] = n.value[ch::ST19_1] = n.value[ch::ST19_2] = 26.0f;
    };
    CHECK(fireUntil(s, State::Shutdown));
    CHECK(s.seq.pumpCommandKrpm(0) == 0.0f && s.seq.pumpCommandKrpm(1) == 0.0f);
    CHECK(s.runUntil(State::Safing, 10000));
    CHECK(s.enteredAt[kPurge] - s.enteredAt[kShutdown] == 1000);
    CHECK(s.enteredAt[kSafing] - s.enteredAt[kPurge] == 2000);
}

// The 1 s stage with the second Pc check at T+1.0 s (both defaults): START
// goes to MAINSTAGE and MAINSTAGE to SHUTDOWN on the same tick. The outputs
// of that tick are SHUTDOWN's (LOX main closed), not MAINSTAGE's: before
// the fix the LOX main stayed open one tick into SHUTDOWN.
TEST(start_to_shutdown_on_one_tick_closes_lox_main_on_that_tick) {
    Stand s;
    CHECK(s.cmd(Cmd::SetStage, 1) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Shutdown, 20000));
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(!(s.seq.outputs() & bit(out::V10_LOX_MAIN)));
    CHECK(s.seq.outputs() & bit(out::V15_FUEL_MAIN));  // fuel main 0.2 s later
    CHECK(s.loxMainClosedAt == static_cast<int32_t>(s.ms));
    CHECK(s.runUntil(State::Purge, 5000));
    CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);
}

// stop.pump_ramp_down_ms = 0 and pumps that already read stopped (a hot
// abort early in START): SHUTDOWN still keeps the fuel main and the tank
// outlets open for stop.fuel_main_lag_ms after the LOX main closes. Before
// the fix PURGE began on SHUTDOWN's first tick and closed both mains together.
TEST(shutdown_keeps_the_fuel_lag_when_the_pumps_already_read_stopped) {
    SequencerConfig cfg;
    cfg.pumpRampDownMs = 0;
    Stand s;
    s.seq = Sequencer(cfg);
    s.tweakSeen = [](Snapshot& n, State st) {
        if (st == State::Shutdown || st == State::Purge)
            n.value[ch::ST12_1] = n.value[ch::ST12_2] = n.value[ch::ST19_1] = n.value[ch::ST19_2] = 0.0f;
    };
    CHECK(fireUntil(s, State::Shutdown));
    CHECK(s.runUntil(State::Safing, 10000));
    CHECK(s.loxMainClosedAt > 0);
    CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == static_cast<int32_t>(cfg.fuelMainLagMs));
    CHECK(s.enteredAt[kPurge] - s.enteredAt[kShutdown] == cfg.fuelMainLagMs);
}

// --------------------------------------- SD card log rule (TRACEABILITY G3) --

// No SD log, no test: ARM is refused with its own answer, and the go/no-go
// list shows it. With the log back, ARM is accepted.
TEST(arm_refused_without_sd_log) {
    Stand s;
    s.seq.setSdLogOk(false);
    s.run(10);
    CHECK(!(s.seq.checks() & check::SdLog));
    CHECK(s.cmd(Cmd::Arm) == AckResult::NoLog);
    CHECK(s.seq.state() == State::Safe);
    CHECK(s.seq.abortReason() == AbortReason::None);
    s.seq.setSdLogOk(true);
    s.run(10);
    CHECK(s.seq.checks() & check::SdLog);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    CHECK(std::strcmp(ackResultText(AckResult::NoLog), "?") != 0);
}

// The log stops before ignition (ARMED .. TERMINAL): nothing has burned yet,
// so the PCU aborts cold on the next tick, straight to SAFING, and no main
// valve ever opens.
TEST(sd_log_lost_before_ignition_aborts_cold) {
    for (State at : {State::Armed, State::Pressurize, State::Chilldown, State::Ready, State::Terminal}) {
        Stand s;
        CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
        s.run(10);
        CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
        if (at != State::Armed) {
            s.run(1000);
            CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
            CHECK(s.runUntil(at == State::Terminal ? State::Ready : at, 120000));
            if (at == State::Terminal) {
                CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
                s.run(100);
            }
        }
        CHECK(s.seq.state() == at);
        s.seq.setSdLogOk(false);
        s.step();
        CHECK(s.seq.state() == State::Safing);
        CHECK(s.seq.abortReason() == AbortReason::SdLogLost);
        CHECK(s.seq.abortChannel() == kNoChannel);
        CHECK(!(s.outputsEver & (bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
    }
}

// From IGNITION on the burn goes on without the log: a hot abort would be a
// transient of its own, and the console still records. The test ends as a
// normal one: no abort, MAINSTAGE to the set time, LOX main first.
TEST(sd_log_lost_after_ignition_does_not_abort) {
    for (State at : {State::Ignition, State::Start, State::Mainstage}) {
        Stand s;
        CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
        CHECK(s.toReady());
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(at, 20000));
        s.seq.setSdLogOk(false);
        CHECK(s.runUntil(State::Safing, 30000));
        CHECK(s.seq.abortReason() == AbortReason::None);
        CHECK(s.sawState[static_cast<int>(State::Mainstage)]);
        CHECK(s.mainstageMs >= 1900);
        CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);
    }
}

// --------------------------------- VESC fault (TRACEABILITY D2, protocol v10) --

// Before the count a VESC fault is only shown, but FIRE needs check::VescOk.
TEST(vesc_fault_blocks_fire_before_the_count) {
    Stand s;
    CHECK(s.toReady());
    CHECK(s.seq.checks() & check::VescOk);
    s.seq.setVescFault(5, 0);  // FET over temperature
    s.run(100);
    CHECK(s.seq.state() == State::Ready);
    CHECK(!(s.seq.checks() & check::VescOk));
    CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
    s.seq.setVescFault(0, 0);
    s.run(10);
    CHECK(s.seq.checks() & check::VescOk);
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
}

// In TERMINAL and IGNITION the mains have not opened: a cold abort, the
// channel names the pump (ST-19-1 = fuel pump).
TEST(vesc_fault_in_the_count_aborts_cold) {
    for (State at : {State::Terminal, State::Ignition}) {
        Stand s;
        CHECK(s.toReady());
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(at, 20000));
        s.seq.setVescFault(0, 2);  // under voltage
        s.step();
        CHECK(s.seq.state() == State::Safing);
        CHECK(s.seq.abortReason() == AbortReason::VescFault);
        CHECK(s.seq.abortChannel() == ch::ST19_1);
        CHECK(!(s.outputsEver & (bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
    }
}

// In START and MAINSTAGE: a hot abort, LOX main first, fuel main 0.2 s later.
TEST(vesc_fault_in_a_burn_is_hot_abort) {
    for (State at : {State::Start, State::Mainstage}) {
        Stand s;
        CHECK(fireUntil(s, at));
        s.run(at == State::Start ? 100 : 500);
        s.seq.setVescFault(4, 0);  // over current
        s.step();
        CHECK(s.seq.state() == State::Shutdown);
        CHECK(s.seq.abortReason() == AbortReason::VescFault);
        CHECK(s.seq.abortChannel() == ch::ST12_1);
        CHECK(s.runUntil(State::Purge, 5000));
        CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);
    }
}

// A redline's persistence is time, not loop passes: with the PCU loop late
// (one pass every 5 ms), the PT-04 limit (50 ms) still trips after 50 ms,
// not after 50 passes (250 ms). The same for the vote warning.
TEST(redline_persistence_counts_milliseconds_not_steps) {
    Stand s;
    CHECK(s.toReady());
    s.tweakSeen = [](Snapshot& n, State) { n.value[ch::PT04] = 6.0f; };  // limit 5.0 bar
    auto late = [&s] {
        s.ms += 5;
        s.read();
        s.seq.step(s.ms, s.snap, true);
    };
    for (int i = 0; i < 9; ++i) late();
    CHECK(s.seq.state() == State::Ready);  // 45 ms
    late();
    CHECK(s.seq.state() == State::Safing);  // 50 ms
    CHECK(s.seq.abortReason() == AbortReason::Redline);
    CHECK(s.seq.abortChannel() == ch::PT04);
}

// A pump controller silent on CAN (no STATUS frame for 100 ms) is treated as
// a fault: FIRE refused in READY, cold abort in the count, hot in a burn.
// Without it START would open the mains onto a pump that never turns (the
// VESC releases its motor after its own 100 ms timeout).
TEST(vesc_offline_blocks_fire_and_aborts) {
    {
        Stand s;
        CHECK(s.toReady());
        s.seq.setVescOffline(false, true);
        s.run(10);
        CHECK(s.seq.state() == State::Ready);
        CHECK(!(s.seq.checks() & check::VescOk));
        CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
        s.seq.setVescOffline(false, false);
        s.run(10);
        CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
        CHECK(s.runUntil(State::Ignition, 20000));
        s.seq.setVescOffline(true, false);
        s.step();
        CHECK(s.seq.state() == State::Safing);
        CHECK(s.seq.abortReason() == AbortReason::VescFault);
        CHECK(s.seq.abortChannel() == ch::ST12_1);
        CHECK(!(s.outputsEver & (bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
    }
    {
        Stand s;
        CHECK(fireUntil(s, State::Mainstage));
        s.run(500);
        s.seq.setVescOffline(false, true);
        s.step();
        CHECK(s.seq.state() == State::Shutdown);
        CHECK(s.seq.abortReason() == AbortReason::VescFault);
        CHECK(s.seq.abortChannel() == ch::ST19_1);
    }
}

// ------------------------- tank overpressure vents (TRACEABILITY D6) --

namespace {
// The PCU reads the tank (PT-04, or both PT-07 units) at bar from the given
// state on, until SAFING.
void tankAbove(Stand& s, bool lox, float bar, State from) {
    s.tweakSeen = [lox, bar, from](Snapshot& n, State st) {
        if (static_cast<int>(st) < static_cast<int>(from) || st == State::Safing || st == State::Safe) return;
        if (lox) n.value[ch::PT04] = bar;
        else n.value[ch::PT07_1] = n.value[ch::PT07_2] = bar;
    };
}
constexpr uint16_t kVents = bit(out::V4_LOX_VENT) | bit(out::V6_FUEL_VENT);  // set = energised = closed
}  // namespace

// A tank above MEOP in MAINSTAGE: hot abort, He valve V1 closed at once, the
// vents open once the fuel main has closed (0.2 s) and stay open through
// PURGE. Before, V1 stayed open and the vents closed until SAFING (5.4-8 s).
TEST(tank_overpressure_in_a_burn_closes_he_and_vents) {
    for (bool lox : {true, false}) {
        Stand s;
        CHECK(fireUntil(s, State::Mainstage));
        s.run(500);
        tankAbove(s, lox, 6.0f, State::Mainstage);  // limit 5.0 bar, 50 ms
        CHECK(s.runUntil(State::Shutdown, 100));
        CHECK(s.seq.abortReason() == AbortReason::Redline);
        CHECK(s.seq.abortChannel() == (lox ? ch::PT04 : ch::PT07_1));
        CHECK(s.seq.tankVent());
        CHECK(!(s.seq.outputs() & bit(out::V1_HE_ISOLATION)));
        CHECK((s.seq.outputs() & kVents) == kVents);  // fuel main still open: vents shut
        s.run(198);
        CHECK((s.seq.outputs() & kVents) == kVents);
        s.run(2);
        CHECK(!(s.seq.outputs() & (kVents | bit(out::V15_FUEL_MAIN) | bit(out::V10_LOX_MAIN))));
        CHECK(s.runUntil(State::Purge, 5000));
        s.step();
        CHECK(!(s.seq.outputs() & (kVents | bit(out::V1_HE_ISOLATION))));
        CHECK(s.runUntil(State::Safing, 10000));
    }
}

// The same limit tripping in SHUTDOWN after a normal burn (the limit is
// active up to PURGE): no abort reason (the test already ended), but V1
// closes and the vents open. A normal shutdown keeps V1 and the vents as before.
TEST(tank_overpressure_in_shutdown_vents_after_a_normal_burn) {
    Stand s;
    CHECK(fireUntil(s, State::Shutdown));
    CHECK(!s.seq.tankVent());
    CHECK(s.seq.outputs() & bit(out::V1_HE_ISOLATION));
    tankAbove(s, true, 6.0f, State::Shutdown);
    s.run(60);
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(s.seq.tankVent());
    CHECK(!(s.seq.outputs() & bit(out::V1_HE_ISOLATION)));
    s.run(150);  // past stop.fuel_main_lag_ms
    CHECK(!(s.seq.outputs() & kVents));
    CHECK(s.runUntil(State::Purge, 5000));
    s.step();
    CHECK(!(s.seq.outputs() & kVents));

    // A new run starts without it.
    CHECK(s.runUntil(State::Safing, 10000));
    s.tweakSeen = nullptr;
    s.run(6000);
    CHECK(s.cmd(Cmd::Safe) == AckResult::Ok);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    CHECK(!s.seq.tankVent());
}

// A tank above its limit in PURGE (the tanks still hold pressure there):
// the vents open. Before, the limit was not active in PURGE and the vents
// stayed shut until SAFING.
TEST(tank_overpressure_in_purge_vents) {
    for (bool lox : {true, false}) {
        Stand s;
        CHECK(fireUntil(s, State::Shutdown));
        CHECK(s.runUntil(State::Purge, 5000));
        s.step();
        CHECK((s.seq.outputs() & kVents) == kVents);  // normal purge: vents shut
        tankAbove(s, lox, 6.0f, State::Purge);
        s.run(60);
        CHECK(s.seq.state() == State::Purge);
        CHECK(s.seq.abortReason() == AbortReason::None);
        CHECK(s.seq.tankVent());
        CHECK(!(s.seq.outputs() & kVents));
        CHECK(s.runUntil(State::Safing, 10000));
    }
}

// --------------------------------- external review items (v0.9.14) --

// No healthy chamber sensor (PT-28 and both PT-29 out) at a start check:
// the abort says NoHealthySensor, not "Pc low", so the crew looks at the
// wiring, not the igniter.
TEST(no_healthy_chamber_sensor_at_a_start_check_says_so) {
    Stand s;
    s.tweakSeen = [](Snapshot& n, State st) {
        if (st != State::Start) return;
        for (uint8_t c : {ch::PT28, ch::PT29_1, ch::PT29_2}) {
            n.value[c] = 0;
            n.status[c] = static_cast<uint8_t>(ChannelStatus::WireBroken);
        }
    };
    CHECK(fireUntil(s, State::Shutdown));
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(s.seq.abortChannel() == ch::PT28);
    CHECK(!s.sawState[kMainstage]);
}

// A whole bank failing at once (a cable or ADC): one SensorFault per channel,
// none dropped. With 32 event slots most were lost.
TEST(a_whole_bank_failing_drops_no_event) {
    Sequencer q;
    Snapshot n{};
    for (int i = 0; i < kChannelCount; ++i) n.status[i] = static_cast<uint8_t>(ChannelStatus::Ok);
    q.condition(n, 1);
    q.step(1, n, true);
    Event e;
    while (q.popEvent(e)) {
    }
    for (int i = 0; i < kChannelCount; ++i) n.status[i] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    q.condition(n, 2);
    q.step(2, n, true);
    int faults = 0;
    bool seen[kChannelCount] = {};
    while (q.popEvent(e)) {
        if (e.code != EventCode::SensorFault || e.channel >= kChannelCount) continue;
        ++faults;
        seen[e.channel] = true;
    }
    int distinct = 0;
    for (bool b : seen) distinct += b ? 1 : 0;
    // Calculated FT-14 is Stale from the start (no Pc/PT-15 lock yet) and
    // may not count as a new fault; every wired channel must.
    CHECK(distinct >= kChannelCount - 1);
    CHECK(faults == distinct);
}

namespace {
int tachFaults(const Stand& s) { return s.events[static_cast<int>(EventCode::SensorFault)]; }
}  // namespace

// A speed sensor that dies (reads 0 with status Ok, as a pulse input with no
// edges does) while its partner on the same pump turns: after 100 ms it is
// dropped (Stale, one SensorFault) and the group runs on its partner. The
// burn goes on (team decision D5). Back in SAFE it is trusted again.
TEST(a_dead_speed_sensor_is_dropped_and_the_burn_goes_on) {
    for (uint8_t dead : {ch::ST12_2, ch::ST19_1}) {
        Stand s;
        s.tweak = [dead](Snapshot& n, State) { n.value[dead] = 0; };
        CHECK(fireUntil(s, State::Mainstage));
        CHECK(s.snap.status[dead] == static_cast<uint8_t>(ChannelStatus::Stale));
        CHECK(tachFaults(s) == 1);
        CHECK(s.runUntil(State::Safing, 40000));
        CHECK(s.seq.abortReason() == AbortReason::None);
        CHECK(s.mainstageMs >= 3990);  // the full 5 s stage (1 s of START, 4 s of MAINSTAGE)
        s.run(6000);
        CHECK(s.cmd(Cmd::Safe) == AckResult::Ok);
        s.run(10);
        CHECK(s.snap.status[dead] == static_cast<uint8_t>(ChannelStatus::Ok));
    }
}

// Both speed sensors of a pump reading 0: nothing to compare with, so neither
// is dropped; the pump underspeed limit stops the burn.
TEST(two_dead_speed_sensors_are_not_dropped) {
    Stand s;
    s.tweak = [](Snapshot& n, State) { n.value[ch::ST12_1] = n.value[ch::ST12_2] = 0; };
    CHECK(fireUntil(s, State::Shutdown, 30000));
    CHECK(s.seq.abortReason() != AbortReason::None);
    CHECK(s.snap.status[ch::ST12_1] == static_cast<uint8_t>(ChannelStatus::Ok));
    CHECK(s.snap.status[ch::ST12_2] == static_cast<uint8_t>(ChannelStatus::Ok));
}

// A nominal burn (pumps spin up and down together) never drops a tach.
TEST(a_nominal_burn_drops_no_speed_sensor) {
    Stand s;
    CHECK(fireUntil(s, State::Safing, 40000));
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(tachFaults(s) == 0);
}

// millis() wraps: past 2^31 ms (24.8 days powered) the old T0 arithmetic
// overflowed a signed int (undefined behaviour; UBSan stopped on it), and
// past 2^32 (49.7 days) the clock starts again at 0. The same burn with the
// clock crossing 2^31 and 2^32 in the count, at T0 and in MAINSTAGE: every
// state at the same time from ARM as in a run from 0, no abort.
TEST(the_count_and_the_burn_run_through_the_millis_wraps) {
    constexpr int kTerminal = static_cast<int>(State::Terminal);
    constexpr int kIgnition = static_cast<int>(State::Ignition);
    const int watched[] = {kTerminal, kIgnition, kStart, kMainstage, kShutdown, kPurge, kSafing};
    Stand ref;
    CHECK(fireUntil(ref, State::Safing, 40000));
    const uint32_t refT0 = ref.enteredAt[kStart];  // started from ms 0
    CHECK(refT0 > 20000);
    for (uint32_t wrap : {0x80000000u, 0u}) {
        for (int32_t at : {-5000, -1, 0, 1, 2500}) {  // the wrap this long after T0
            Stand s;
            s.ms = wrap - refT0 - static_cast<uint32_t>(at);
            const uint32_t start = s.ms;
            CHECK(fireUntil(s, State::Safing, 40000));
            CHECK(s.seq.abortReason() == AbortReason::None);
            CHECK(s.mainstageMs == ref.mainstageMs);
            bool same = true;
            for (int st : watched) same = same && s.enteredAt[st] - start == ref.enteredAt[st];
            CHECK(same);
            if (!same) std::printf("    wrap %08x, %d ms after T0: timing differs\n", wrap, at);
        }
    }
}

// ---------------------------------------- full check, 21 Dec 2026 --

// The VESC does not answer the fault poll (kVescFaultUnknown): no FIRE and a
// cold abort before the mains open, but a burn that runs goes on. A real
// fault code still stops it.
TEST(unknown_vesc_fault_blocks_fire_but_not_a_burn) {
    {
        Stand s;
        CHECK(s.toReady());
        s.seq.setVescFault(0, kVescFaultUnknown);
        s.run(10);
        CHECK(s.seq.state() == State::Ready);
        CHECK(!(s.seq.checks() & check::VescOk));
        CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
    }
    for (State at : {State::Terminal, State::Ignition}) {
        Stand s;
        CHECK(fireUntil(s, at));
        s.seq.setVescFault(0, kVescFaultUnknown);
        s.step();
        CHECK(s.seq.state() == State::Safing);
        CHECK(s.seq.abortReason() == AbortReason::VescFault);
        CHECK(s.seq.abortChannel() == ch::ST19_1);
    }
    Stand s;
    CHECK(fireUntil(s, State::Start));
    s.seq.setVescFault(kVescFaultUnknown, kVescFaultUnknown);
    s.run(1500);
    CHECK(s.seq.state() == State::Mainstage);
    s.seq.setVescFault(kVescFaultUnknown, 4);  // PU2 reports over current
    s.step();
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == AbortReason::VescFault);
    CHECK(s.seq.abortChannel() == ch::ST19_1);
}

// Fuse F6 (24V_AUX) blows in a burn: both aux contacts read open, but the
// coils are on 24V_ARM and the battery current goes on, so K1/K2 are closed.
// The pumps ramp down first and the contactors open in SAFING, once they
// have stopped; before, both opened at once under full pump current.
TEST(aux_supply_lost_in_a_burn_ramps_the_pumps_down_first) {
    Stand s;
    CHECK(fireUntil(s, State::Mainstage));
    s.run(300);
    constexpr uint16_t k = bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR);
    s.tweak = [](Snapshot& sn, State) {
        sn.inputs = static_cast<uint16_t>(sn.inputs & ~(bit(in::K1_AUX) | bit(in::K2_AUX)));
    };
    CHECK(s.runUntil(State::Shutdown, 250));
    CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
    s.run(150);
    CHECK(s.seq.pumpCommandKrpm(0) > 10.0f && s.seq.pumpCommandKrpm(0) < 26.0f);
    CHECK(s.seq.pumpCommandKrpm(1) > 10.0f && s.seq.pumpCommandKrpm(1) < 26.0f);
    bool driven = true;
    while (s.seq.state() != State::Safing && s.ms < 200000) {
        s.step();
        if ((s.seq.outputs() & k) != k && s.seq.state() != State::Safing) driven = false;
    }
    CHECK(driven);
    CHECK(s.seq.state() == State::Safing);
    s.run(10);
    CHECK(!(s.seq.outputs() & k));  // the pumps have stopped
    CHECK(s.fuelMainClosedAt - s.loxMainClosedAt == 200);
}

// The same with no pump current (READY): nothing proves that K is closed,
// and opening it breaks no load. Both open at once.
TEST(aux_supply_lost_before_the_burn_opens_the_contactors) {
    Stand s;
    CHECK(s.toReady());
    s.tweak = [](Snapshot& sn, State) {
        sn.inputs = static_cast<uint16_t>(sn.inputs & ~(bit(in::K1_AUX) | bit(in::K2_AUX)));
    };
    CHECK(s.runUntil(State::Safing, 250));
    CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
    CHECK(!(s.seq.outputs() & (bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR))));
}

// K2 is welded: its aux contact reads closed with nothing driving it. The
// PCU says so (flag::ContactorStuck) and refuses ARM; it used to notice
// nothing, with the battery on the pump controller in SAFE.
TEST(welded_contactor_is_reported_and_blocks_arm) {
    for (uint8_t aux : {in::K1_AUX, in::K2_AUX}) {
        const int i = aux - in::K1_AUX;
        Stand s;
        s.run(10);
        s.tweak = [aux](Snapshot& sn, State) { sn.inputs |= bit(aux); };
        Telemetry t;
        s.run(150);  // shorter than precharge.contactor_confirm_ms: aux chatter
        s.seq.fillTelemetry(t);
        CHECK(!(t.flags & flag::ContactorStuck));
        CHECK(s.cmd(Cmd::Arm) == AckResult::Interlock);  // refused at once all the same
        s.run(60);
        s.seq.fillTelemetry(t);
        CHECK(t.flags & flag::ContactorStuck);
        CHECK(s.seq.contactorStuck(i) && !s.seq.contactorStuck(1 - i));
        CHECK(s.cmd(Cmd::Arm) == AckResult::Interlock);
        CHECK(s.seq.state() == State::Safe);
        s.tweak = nullptr;
        s.run(1);
        s.seq.fillTelemetry(t);
        CHECK(!(t.flags & flag::ContactorStuck));
        CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    }
}

// K1 closes by itself during the pre-charge: abort, not "pre-charge done".
TEST(contactor_closed_during_the_precharge_aborts) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.tweakSeen = [](Snapshot& sn, State) {
        sn.inputs |= bit(in::K1_AUX);
        sn.value[ch::BUS1] = 10.0f;  // the bus charges slowly: still in the KP phase
    };
    CHECK(s.runUntil(State::Safing, 250));
    CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
}

// In a normal test no contactor is ever "stuck", also while they open.
TEST(a_nominal_burn_reports_no_stuck_contactor) {
    Stand s;
    CHECK(fireUntil(s, State::Mainstage));
    bool stuck = false;
    while (s.seq.state() != State::Safing && s.ms < 200000) {
        s.step();
        stuck = stuck || s.seq.contactorStuck(0) || s.seq.contactorStuck(1);
    }
    for (int i = 0; i < 2000; ++i) {
        s.step();
        stuck = stuck || s.seq.contactorStuck(0) || s.seq.contactorStuck(1);
    }
    CHECK(!stuck);
}

// The only LOX tank pressure sensor (PT-04), or both PT-07, fails in a burn:
// nobody sees the tank any more, so it is treated as over its limit: He
// valve V1 closes at once and the vents open once the mains are closed.
TEST(tank_pressure_sensor_lost_in_a_burn_closes_he_and_vents) {
    for (bool lox : {true, false}) {
        Stand s;
        CHECK(fireUntil(s, State::Mainstage));
        s.run(500);
        s.tweakSeen = [lox](Snapshot& n, State) {
            for (uint8_t c : {ch::PT07_1, ch::PT07_2}) {
                if (!lox) n.status[c] = static_cast<uint8_t>(ChannelStatus::Stale);
            }
            if (lox) n.status[ch::PT04] = static_cast<uint8_t>(ChannelStatus::WireBroken);
        };
        CHECK(s.runUntil(State::Shutdown, 100));
        CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
        CHECK(s.seq.abortChannel() == (lox ? ch::PT04 : ch::PT07_1));
        CHECK(s.seq.tankVent());
        CHECK(!(s.seq.outputs() & bit(out::V1_HE_ISOLATION)));
        CHECK((s.seq.outputs() & kVents) == kVents);  // fuel main still open: vents shut
        s.run(200);
        CHECK(!(s.seq.outputs() & (kVents | bit(out::V15_FUEL_MAIN) | bit(out::V10_LOX_MAIN))));
        CHECK(s.runUntil(State::Purge, 5000));
        s.step();
        CHECK(!(s.seq.outputs() & kVents));
    }
}

// The same sensor lost in SHUTDOWN after a normal burn.
TEST(tank_pressure_sensor_lost_in_shutdown_vents) {
    Stand s;
    CHECK(fireUntil(s, State::Shutdown));
    s.broken = ch::PT04;
    s.run(60);
    CHECK(s.seq.state() == State::Shutdown);
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(s.seq.tankVent() && !(s.seq.outputs() & bit(out::V1_HE_ISOLATION)));
    s.run(150);
    CHECK(!(s.seq.outputs() & kVents));
}

// Any other lost sensor does not vent the tanks.
TEST(another_sensor_lost_in_a_burn_does_not_vent) {
    Stand s;
    CHECK(fireUntil(s, State::Mainstage));
    s.run(300);
    s.broken = ch::LT06;
    CHECK(s.runUntil(State::Shutdown, 200));
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(!s.seq.tankVent());
    CHECK(s.seq.outputs() & bit(out::V1_HE_ISOLATION));
}

// A speed sensor dropped in SAFE (pump turned by hand, one pickup dead) gets
// a new chance with ARM: FIRE is not refused for the rest of the test.
TEST(arm_gives_a_dropped_speed_sensor_a_new_chance) {
    Stand s;
    s.run(10);
    s.tweak = [](Snapshot& sn, State st) {
        if (st != State::Safe) return;
        sn.value[ch::ST12_1] = 10.0f;
        sn.value[ch::ST12_2] = 0.0f;
    };
    s.run(1000);
    CHECK(s.snap.status[ch::ST12_2] == static_cast<uint8_t>(ChannelStatus::Stale));
    CHECK(s.toReady());
    CHECK(s.snap.status[ch::ST12_2] == static_cast<uint8_t>(ChannelStatus::Ok));
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
}

// Every value that opens or holds the FIRE gate for the tanks and the chill,
// at its limit and just past it.
TEST(fire_checks_at_their_limits) {
    Stand s;
    CHECK(s.toReady());
    const SequencerConfig cfg;
    struct Case { uint8_t a, b; float va, vb; uint16_t check; bool good; };
    const float lo = cfg.tankBandLowBar, hi = cfg.tankBandHighBar;
    const Case cases[] = {
        {ch::PT04, ch::PT04, lo, lo, check::TanksInBand, true},
        {ch::PT04, ch::PT04, hi, hi, check::TanksInBand, true},
        {ch::PT04, ch::PT04, lo - 0.01f, lo - 0.01f, check::TanksInBand, false},
        {ch::PT04, ch::PT04, hi + 0.01f, hi + 0.01f, check::TanksInBand, false},
        {ch::PT07_1, ch::PT07_2, lo, lo, check::TanksInBand, true},
        {ch::PT07_1, ch::PT07_2, hi, hi, check::TanksInBand, true},
        {ch::PT07_1, ch::PT07_2, lo - 0.01f, lo - 0.01f, check::TanksInBand, false},
        {ch::PT07_1, ch::PT07_2, hi + 0.01f, hi + 0.01f, check::TanksInBand, false},
        // Two that disagree: both must be in the band (3.9 alone used to pass).
        {ch::PT07_1, ch::PT07_2, 2.0f, 3.9f, check::TanksInBand, false},
        {ch::PT07_1, ch::PT07_2, 3.9f, 2.0f, check::TanksInBand, false},
        {ch::PT07_1, ch::PT07_2, 3.6f, 4.9f, check::TanksInBand, false},
        {ch::PT11, ch::PT11, cfg.npshMinBarA, cfg.npshMinBarA, check::LoxChilled, true},
        {ch::PT11, ch::PT11, cfg.npshMinBarA - 0.01f, cfg.npshMinBarA - 0.01f, check::LoxChilled, false},
        {ch::TT10_1, ch::TT10_2, cfg.chillTempC, cfg.chillTempC, check::LoxChilled, true},
        {ch::TT10_1, ch::TT10_2, cfg.chillTempC + 0.1f, cfg.chillTempC + 0.1f, check::LoxChilled, false},
    };
    for (const Case& c : cases) {
        s.tweakSeen = [&c](Snapshot& n, State) {
            n.value[c.a] = c.va;
            n.value[c.b] = c.vb;
        };
        s.step();
        CHECK(((s.seq.checks() & c.check) != 0) == c.good);
        CHECK(s.cmd(Cmd::Fire) == (c.good ? AckResult::Ok : AckResult::Interlock));
        if (c.good) CHECK(s.cmd(Cmd::Hold) == AckResult::Ok);
        CHECK(s.seq.state() == State::Ready);
        s.tweakSeen = nullptr;
        s.step();
    }
}

// SensorsOk (and so FIRE) needs every Abort and ControlAbort channel, one by
// one: healthy status and a number. Other channels do not count.
TEST(every_abort_sensor_is_needed_for_fire) {
    Stand s;
    CHECK(s.toReady());
    int needed = 0;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const bool need = kChannels[c].role == Role::Abort || kChannels[c].role == Role::ControlAbort;
        needed += need;
        for (bool nan : {false, true}) {
            s.tweakSeen = [c, nan](Snapshot& n, State) {
                if (nan) n.value[c] = std::nanf("");
                else n.status[c] = static_cast<uint8_t>(ChannelStatus::Stale);
            };
            s.step();
            CHECK(((s.seq.checks() & check::SensorsOk) == 0) == need);
            if (need) CHECK(s.cmd(Cmd::Fire) == AckResult::Interlock);
            s.tweakSeen = nullptr;
            s.step();
            CHECK(s.seq.checks() & check::SensorsOk);
        }
    }
    CHECK(needed > 20);
    CHECK(s.seq.state() == State::Ready);
}

// T0: the fuel main opens, the LOX main start.lox_main_open_ms later (fuel
// lead), never together.
TEST(lox_main_opens_after_the_fuel_lead) {
    Stand s;
    CHECK(fireUntil(s, State::Start));
    CHECK(s.seq.outputs() & bit(out::V15_FUEL_MAIN));
    int lead = 0;
    while (!(s.seq.outputs() & bit(out::V10_LOX_MAIN)) && lead < 1000) {
        CHECK(s.seq.outputs() & bit(out::V15_FUEL_MAIN));
        s.step();
        ++lead;
    }
    CHECK(lead == SequencerConfig{}.loxMainOpenMs);
}

TEST(igniter_switch_off_in_ignition_aborts_cold) {
    Stand s;
    CHECK(fireUntil(s, State::Ignition));
    s.run(100);
    s.plant.setSwitch(in::IGNITER_SW, false);
    s.step();
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::IgniterSwitchOff);
    CHECK(!(s.outputsEver & (bit(out::V10_LOX_MAIN) | bit(out::V15_FUEL_MAIN))));
}

// Both sensors of a limit that has only a low side: no healthy sensor.
TEST(dead_sensors_on_a_low_limit_abort) {
    Stand s;
    CHECK(fireUntil(s, State::Mainstage));
    s.run(300);
    s.tweakSeen = [](Snapshot& n, State) {
        n.status[ch::ET36_1A] = n.status[ch::ET36_1B] = static_cast<uint8_t>(ChannelStatus::Stale);
    };
    CHECK(s.runUntil(State::Shutdown, 100));
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(s.seq.abortChannel() == ch::ET36_1A);
}

// Status Ok but not a number: the same as no sensor, on either side of a limit.
TEST(a_reading_that_is_no_number_is_no_healthy_sensor) {
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    v[ch::PT04] = std::nanf("");
    CHECK(!readChannel(v, st, ch::PT04).valid);
    Stand s;
    CHECK(s.toReady());
    s.tweakSeen = [](Snapshot& n, State) { n.value[ch::PT04] = std::nanf(""); };
    CHECK(s.runUntil(State::Safing, 60));
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(s.seq.abortChannel() == ch::PT04);
}

// A limit crossed again and again, each time shorter than its persistence:
// the time does not add up. Exactly at the limit is not over it.
TEST(short_limit_crossings_do_not_add_up) {
    Stand s;
    CHECK(s.toReady());
    for (int i = 0; i < 20; ++i) {
        s.tweakSeen = [](Snapshot& n, State) { n.value[ch::PT04] = 6.0f; };
        s.run(49);  // persistence 50 ms
        s.tweakSeen = [](Snapshot& n, State) { n.value[ch::PT04] = 5.0f; };
        s.run(1);
    }
    s.run(200);  // 5.0 bar = the limit
    CHECK(s.seq.state() == State::Ready);
    s.tweakSeen = [](Snapshot& n, State) { n.value[ch::PT04] = 5.01f; };
    s.run(49);
    CHECK(s.seq.state() == State::Ready);
    s.run(1);
    CHECK(s.seq.state() == State::Safing);
}

// Exactly at a low limit: still good.
TEST(exactly_at_a_low_limit_does_not_trip) {
    Stand s;
    CHECK(fireUntil(s, State::Mainstage));
    s.run(200);
    s.tweakSeen = [](Snapshot& n, State) { n.value[ch::ET36_1A] = n.value[ch::ET36_1B] = 39.6f; };
    s.run(300);
    CHECK(s.seq.state() == State::Mainstage);
    s.tweakSeen = [](Snapshot& n, State) { n.value[ch::ET36_1A] = n.value[ch::ET36_1B] = 39.5f; };
    CHECK(s.runUntil(State::Shutdown, 60));
    CHECK(s.seq.abortChannel() == ch::ET36_1A);
}

// The contactor is told to close but its aux contact never follows.
TEST(contactor_that_never_closes_aborts) {
    for (uint8_t aux : {in::K1_AUX, in::K2_AUX}) {
        Stand s;
        s.run(10);
        s.tweak = [aux](Snapshot& sn, State) { sn.inputs = static_cast<uint16_t>(sn.inputs & ~bit(aux)); };
        CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
        const uint16_t k = bit(aux == in::K1_AUX ? out::K1_CONTACTOR : out::K2_CONTACTOR);
        for (int i = 0; i < 3000 && !(s.seq.outputs() & k); ++i) s.step();
        CHECK(s.seq.outputs() & k);
        s.run(199);
        CHECK(s.seq.state() == State::Armed);
        s.run(1);
        CHECK(s.seq.state() == State::Safing);
        CHECK(s.seq.abortReason() == AbortReason::ContactorFailed);
        CHECK(!(s.seq.outputs() & k));
        CHECK(!s.seq.prechargeDone());
    }
}

// K closes only while KP is still on (precharge.overlap_ms), then KP opens.
TEST(precharge_overlaps_the_contactor) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    int both = 0;
    bool kBeforeKp = false, kp = false;
    for (int i = 0; i < 3000; ++i) {
        s.step();
        const bool k1 = s.seq.outputs() & bit(out::K1_CONTACTOR);
        const bool kp1 = s.seq.outputs() & bit(out::KP1_PRECHARGE);
        both += k1 && kp1;
        kp = kp || kp1;
        if (k1 && !kp) kBeforeKp = true;
    }
    CHECK(!kBeforeKp);
    CHECK(both == static_cast<int>(SequencerConfig{}.prechargeOverlapMs));
    CHECK((s.seq.outputs() & (bit(out::K1_CONTACTOR) | bit(out::KP1_PRECHARGE))) == bit(out::K1_CONTACTOR));
}

TEST(pressurize_waits_for_the_precharge) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(20);
    CHECK(!s.seq.prechargeDone());
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Interlock);
    CHECK(s.seq.state() == State::Armed);
}

// No battery (under precharge.min_pack_v): a bus that reads the same as the
// pack is not a pre-charge.
TEST(precharge_needs_a_battery) {
    Stand s;
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.tweakSeen = [](Snapshot& n, State) {
        n.value[ch::ET36_1A] = n.value[ch::ET36_1B] = 20.0f;
        n.value[ch::BUS1] = 20.0f;
    };
    CHECK(s.runUntil(State::Safing, 2100));
    CHECK(s.seq.abortReason() == AbortReason::PrechargeFailed);
    CHECK(s.seq.abortChannel() == ch::BUS1);
    CHECK(!(s.outputsEver & bit(out::K1_CONTACTOR)));
}

// A cold abort with a pump still turning: the contactors stay closed until
// it stops or stop.contactor_open_ms has passed, and SAFE waits for them.
TEST(safe_is_refused_until_the_contactors_open) {
    Stand s;
    CHECK(s.toReady());
    s.tweak = [](Snapshot& sn, State st) {
        if (st == State::Safing) sn.value[ch::ST12_1] = sn.value[ch::ST12_2] = 5.0f;
    };
    CHECK(s.cmd(Cmd::Abort) == AckResult::Ok);
    constexpr uint16_t k = bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR);
    s.run(4900);
    CHECK(s.seq.state() == State::Safing);
    CHECK((s.seq.outputs() & k) == k);
    CHECK(s.cmd(Cmd::Safe) == AckResult::Interlock);
    s.run(200);
    CHECK(!(s.seq.outputs() & k));
    CHECK(s.cmd(Cmd::Safe) == AckResult::Ok);
}

int main() {
    for (const auto& t : registry()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "  ok  " : "  FAIL", t.name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
