// Tests for the limits file (common/include/helios/limits.h): parsing, every
// error kind, the committed example file, and the sequencer using the file
// (ARM refused without good limits, new limits take effect, locked once ARMED).

#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "fuzz_targets.h"
#include "plant/plant.h"
#include "helios/io.h"
#include "helios/limits.h"
#include "helios/propellant.h"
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

std::string builtInText(uint16_t version = 1) {
    static char buf[kMaxLimitsFileBytes];
    const size_t n = writeLimits(builtInLimits(), version, buf, sizeof buf);
    return std::string(buf, n);
}

LimitsResult parse(const std::string& text, Limits& out) { return parseLimits(text.data(), text.size(), out); }

const char* kMinimal = "format = 1\nversion = 3\n";

// Parses kMinimal + extra; returns the result.
LimitsResult parseWith(const std::string& extra, Limits& out) { return parse(std::string(kMinimal) + extra, out); }

bool sameRedlines(const Limits& a, const Limits& b) {
    if (a.redlineCount != b.redlineCount) return false;
    for (uint8_t i = 0; i < a.redlineCount; ++i) {
        const Redline& x = a.redlines[i];
        const Redline& y = b.redlines[i];
        if (x.channel != y.channel || x.low != y.low || x.high != y.high || x.states != y.states ||
            x.persistMs != y.persistMs || x.persistStartMs != y.persistStartMs)
            return false;
    }
    return true;
}

bool sameChannels(const Limits& a, const Limits& b) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const ChannelSetup& x = a.chan[c];
        const ChannelSetup& y = b.chan[c];
        if (x.min != y.min || x.max != y.max || x.nomStates != y.nomStates) return false;
        if (x.nomStates && (x.nomLow != y.nomLow || x.nomHigh != y.nomHigh)) return false;
    }
    return true;
}

// The PCU loop with the plant model, 1 ms per step.
struct Stand {
    sim::Plant plant{42};
    Sequencer seq;
    Snapshot snap;
    uint32_t ms = 0;
    uint32_t mainstageMs = 0;

    explicit Stand(const Limits& l) : seq(l) { plant.setReferences(l); }
    // What the PCU sees: the transmitters, then Sequencer::condition()
    // (gauge/absolute, FT-14 calculated), as PcuRuntime::tick does.
    void read() {
        plant.read(snap);
        seq.condition(snap, ms);
    }
    void step() {
        ++ms;
        read();
        seq.step(ms, snap, true);
        const float pumps[2] = {seq.pumpCommandKrpm(0), seq.pumpCommandKrpm(1)};
        const float tvc[2] = {seq.tvcCommandDeg(0), seq.tvcCommandDeg(1)};
        plant.step(1, seq.outputs(), pumps, tvc);
        if (seq.state() == State::Mainstage) ++mainstageMs;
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
        read();
        return seq.command(Command{c, arg}, ms, snap);
    }
    bool toReady() {
        run(10);
        if (cmd(Cmd::Arm) != AckResult::Ok) return false;
        run(1000);
        if (cmd(Cmd::Pressurize) != AckResult::Ok) return false;
        return runUntil(State::Ready, 120000);
    }
};

}  // namespace

// ------------------------------------------------------------- parsing ----

TEST(built_in_file_round_trip) {
    const std::string text = builtInText(1);
    CHECK(!text.empty());
    Limits l;
    const LimitsResult r = parse(text, l);
    CHECK(r.ok());
    if (!r.ok()) std::printf("    line %u: %s (%s)\n", r.line, limitsErrorText(r.error), r.key);
    const Limits b = builtInLimits();
    CHECK(std::memcmp(&l.cfg, &b.cfg, sizeof b.cfg) == 0);
    CHECK(sameRedlines(l, b));
    CHECK(sameChannels(l, b));
    CHECK(l.info.ok() && l.info.source == LimitsSource::File && l.info.version == 1 && l.info.crc != 0);
}

// Every kind of setting the file holds: changed, written, read back.
TEST(every_setting_round_trips_through_the_file) {
    Limits l;
    const LimitsResult r = parseWith(
        "net.pcu_ip = 192.168.7.21\n"
        "pump.pole_pairs = 7\n"
        "vesc.fuel_can_id = 33\n"
        "flow.ft21_1_pulses_per_litre = 1250\n"
        "range.PT-15.reference = absolute\n"
        "tvc.us_per_deg2 = -11.5\n"
        "range.PT-13 = 0 .. 100\n"
        "range.TT-24 = -10 .. 300\n"
        "nominal.TT-24 = 40 .. 90\n"
        "nominal.TT-24.states = start, MAINSTAGE\n"
        "nominal.PT-01 = none\n"
        "redline.LT-06.low.states = MAINSTAGE\n"
        "redline.IT-36-1.high.states = ALL\n",
        l);
    CHECK(r.ok());
    if (!r.ok()) std::printf("    line %u: %s (%s)\n", r.line, limitsErrorText(r.error), r.key);
    CHECK(l.cfg.pcuIp == ((192u << 24) | (168u << 16) | (7u << 8) | 21u));
    CHECK(l.cfg.pumpPolePairs == 7 && l.cfg.vescCanId[1] == 33 && l.cfg.ft21PulsesPerLitre[0] == 1250.0f);
    CHECK(l.chan[ch::PT15].reference == PressureRef::Absolute && l.chan[ch::PT13].reference == PressureRef::Gauge);
    CHECK(l.cfg.tvcUsPerDeg[1] == -11.5f);
    CHECK(l.chan[ch::PT13].min == 0.0f && l.chan[ch::PT13].max == 100.0f);
    CHECK(l.chan[ch::TT24].nomLow == 40.0f && l.chan[ch::TT24].nomHigh == 90.0f);
    CHECK(l.chan[ch::TT24].nomStates == (stateBit(State::Start) | stateBit(State::Mainstage)));
    CHECK(l.chan[ch::PT01].nomStates == 0);
    bool lt06 = false, it36 = false;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        if (l.redlines[i].channel == ch::LT06) lt06 = l.redlines[i].states == stateBit(State::Mainstage);
        if (l.redlines[i].channel == ch::IT36_1A) it36 = l.redlines[i].states == 0x0FFF;
    }
    CHECK(lt06 && it36);

    static char buf[kMaxLimitsFileBytes];
    const size_t n = writeLimits(l, 9, buf, sizeof buf);
    CHECK(n > 0);
    const std::string text(buf, n);
    CHECK(text.find("net.pcu_ip = 192.168.7.21\n") != std::string::npos);
    CHECK(text.find("nominal.TT-24.states = START MAINSTAGE\n") != std::string::npos);
    CHECK(text.find("redline.IT-36-1.high.states = ALL\n") != std::string::npos);
    CHECK(text.find("nominal.PT-01 = none\n") != std::string::npos);
    CHECK(text.find("range.PT-15.reference = absolute\n") != std::string::npos);
    Limits back;
    CHECK(parse(text, back).ok());
    CHECK(std::memcmp(&back.cfg, &l.cfg, sizeof l.cfg) == 0);
    CHECK(sameRedlines(back, l));
    CHECK(sameChannels(back, l));

    // The PCU sends and logs what its sequencer holds: all of it, ranges and
    // nominal bands included (they were lost here once: the console showed
    // 0 … 0 for every range).
    const Sequencer seq(l);
    const Limits held = seq.limits();
    CHECK(sameChannels(held, l));
    CHECK(sameRedlines(held, l));
    CHECK(std::memcmp(&held.cfg, &l.cfg, sizeof l.cfg) == 0);
}

// The console's amber "close to a limit": not while the value sits in its
// nominal band (Pc at 20 bar(a) is 1.8 bar above its floor, inside 5 % of
// the 0 .. 40 range, and used to show amber all burn).
TEST(near_limit_not_inside_the_nominal_band) {
    const Limits l = builtInLimits();
    const State m = State::Mainstage;
    for (uint8_t pc : {static_cast<uint8_t>(ch::PT28), static_cast<uint8_t>(ch::PT29_1), static_cast<uint8_t>(ch::PT29_2)}) {
        CHECK(limitLevel(l, m, pc, 20.0f) == LimitLevel::Clear);
        CHECK(limitLevel(l, m, pc, 19.0f) == LimitLevel::Clear);   // band edge
        CHECK(limitLevel(l, m, pc, 18.9f) == LimitLevel::Near);    // out of band, 0.7 bar from the floor
        CHECK(limitLevel(l, m, pc, 18.1f) == LimitLevel::Over);
        CHECK(limitLevel(l, m, pc, 26.5f) == LimitLevel::Over);
    }
    // ST-12: overspeed 30 krpm, near band 2 krpm (5 % of 0 .. 40), both units.
    for (uint8_t st : {static_cast<uint8_t>(ch::ST12_1), static_cast<uint8_t>(ch::ST12_2)}) {
        CHECK(limitLevel(l, m, st, 27.0f) == LimitLevel::Clear);  // in band 24.7 .. 27.3
        CHECK(limitLevel(l, m, st, 28.5f) == LimitLevel::Near);
    }
    // Outside the band's states the plain 5 % rule applies: Pc floor is
    // MAINSTAGE only, so nothing in START.
    CHECK(limitLevel(l, State::Start, ch::PT28, 10.0f) == LimitLevel::Clear);
    // A channel with no band keeps the 5 % rule.
    Limits nb = l;
    nb.chan[ch::PT28].nomStates = 0;
    CHECK(limitLevel(nb, m, ch::PT28, 20.0f) == LimitLevel::Near);
}

TEST(state_lists_and_addresses) {
    uint16_t m = 0;
    CHECK(parseStates("MAINSTAGE", m) && m == stateBit(State::Mainstage));
    CHECK(parseStates("start,mainstage  shutdown", m) &&
          m == (stateBit(State::Start) | stateBit(State::Mainstage) | stateBit(State::Shutdown)));
    CHECK(parseStates("ALL", m) && m == 0x0FFF);
    CHECK(!parseStates("", m) && !parseStates(" , ", m) && !parseStates("BURN", m) && !parseStates("READY / HOLD", m));
    char buf[120];
    formatStates(stateBit(State::Ready) | stateBit(State::Terminal), buf, sizeof buf);
    CHECK(std::strcmp(buf, "READY TERMINAL") == 0);
    formatStates(0x0FFF, buf, sizeof buf);
    CHECK(std::strcmp(buf, "ALL") == 0);
    // Every state name reads back.
    for (uint8_t i = 0; i < static_cast<uint8_t>(State::COUNT); ++i)
        CHECK(parseStates(stateFileName(static_cast<State>(i)), m) && m == (1u << i));
    uint32_t ip = 0;
    CHECK(parseIp4("10.10.0.10", ip) && ip == 0x0A0A000Au);
    CHECK(!parseIp4("10.10.0", ip) && !parseIp4("10.10.0.256", ip) && !parseIp4("10.10.0.1.2", ip) &&
          !parseIp4("10.10.0.x", ip) && !parseIp4(" 10.10.0.1", ip) && !parseIp4("1000.1.1.1", ip));
    formatIp4(0x0A0A0002u, buf, sizeof buf);
    CHECK(std::strcmp(buf, "10.10.0.2") == 0);
}

// The built-in nominal bands fit their sensor ranges, and a nominal burn in
// the test plant stays inside them (or the band, or the model, is wrong).
TEST(nominal_bands_fit_and_a_good_burn_stays_inside) {
    const Limits l = builtInLimits();
    for (size_t i = 0; i < kNominalBandCount; ++i) {
        const NominalBand& b = kNominalBands[i];
        CHECK(b.low < b.high && b.states != 0);
        CHECK(b.low >= l.chan[b.channel].min && b.high <= l.chan[b.channel].max);
    }
    Stand s(l);
    s.plant.setTankLitres(9.0f);
    CHECK(s.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    // Count each channel's time outside its band, after kNominalSettleMs in
    // each state, as the console does.
    uint32_t outMs[kChannelCount] = {};
    State last = s.seq.state();
    uint32_t inState = 0;
    while (s.seq.state() != State::Safing && s.ms < 200000) {
        s.step();
        if (s.seq.state() != last) {
            last = s.seq.state();
            inState = 0;
        }
        if (++inState < kNominalSettleMs) continue;
        for (uint8_t c = 0; c < kChannelCount; ++c) {
            const ChannelSetup& cs = l.chan[c];
            if (!nominalActive(cs, last) || s.snap.status[c] != 0) continue;
            if (s.snap.value[c] < cs.nomLow || s.snap.value[c] > cs.nomHigh) ++outMs[c];
        }
    }
    CHECK(s.seq.abortReason() == AbortReason::None);
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        if (outMs[c] > 50) std::printf("    %s outside its nominal band for %u ms\n", kChannels[c].tag, outMs[c]);
        CHECK(outMs[c] <= 50);
    }
}

// The states of a limit come from the file: the LOX tank MEOP left out of
// PRESSURIZE does not stop an overpressure there (a test of the key, not a
// good idea on the stand).
TEST(redline_states_from_the_file_take_effect) {
    Limits l;
    CHECK(parseWith("redline.PT-04.high.states = MAINSTAGE\n", l).ok());
    Stand s(l);
    s.plant.setFault(SimFault::LoxTankOverpressure, true);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    s.run(20000);
    CHECK(s.seq.abortReason() != AbortReason::Redline || s.seq.abortChannel() != ch::PT04);
    // Built-in states: it aborts.
    Stand b(builtInLimits());
    b.plant.setFault(SimFault::LoxTankOverpressure, true);
    b.run(10);
    CHECK(b.cmd(Cmd::Arm) == AckResult::Ok);
    b.run(1000);
    CHECK(b.cmd(Cmd::Pressurize) == AckResult::Ok);
    CHECK(b.runUntil(State::Safing, 60000));
    CHECK(b.seq.abortReason() == AbortReason::Redline && b.seq.abortChannel() == ch::PT04);
}

TEST(committed_example_file_matches_built_in) {
    // config/helios1-limits.txt is what goes on the SD card. It must parse and
    // hold exactly the compiled-in values: regenerate it with
    // `helios1-logdecode --write-limits config/helios1-limits.txt` after changing them.
    std::ifstream f(HELIOS_SOURCE_DIR "/config/helios1-limits.txt", std::ios::binary);
    CHECK(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    std::string committed = ss.str();
    std::string noCr;
    for (char c : committed)
        if (c != '\r') noCr += c;
    CHECK(noCr == builtInText(1));
    Limits l;
    CHECK(parse(committed, l).ok());
}

TEST(comma_decimal_locale_reads_the_same_file) {
    // The GUI is a Qt program: Qt sets the C library to the user's locale, and
    // az_AZ / tr_TR / de_DE use ',' as the decimal point. The file must still
    // read (and write) with '.', and "0,95" must stay an error.
    const char* names[] = {"az_AZ.UTF-8", "tr_TR.UTF-8", "de_DE.UTF-8", "az_AZ.utf8", "de_DE.utf8"};
    const char* used = nullptr;
    for (const char* n : names)
        if (std::setlocale(LC_NUMERIC, n) && std::localeconv()->decimal_point[0] == ',') {
            used = n;
            break;
        }
    if (!used) {
        std::setlocale(LC_NUMERIC, "C");
        std::printf("    skipped: no comma-decimal locale installed\n");
        return;
    }
    const std::string text = builtInText(1);
    CHECK(text.find("= 0.95") != std::string::npos);
    CHECK(text.find("= 0,95") == std::string::npos);
    std::setlocale(LC_NUMERIC, "C");
    CHECK(text == builtInText(1));  // same bytes in both locales
    std::setlocale(LC_NUMERIC, used);
    Limits l;
    const LimitsResult r = parse(text, l);
    CHECK(r.ok());
    if (!r.ok()) std::printf("    line %u: %s (%s)\n", r.line, limitsErrorText(r.error), r.key);
    const Limits b = builtInLimits();
    CHECK(std::memcmp(&l.cfg, &b.cfg, sizeof b.cfg) == 0);
    CHECK(sameRedlines(l, b));
    Limits bad;
    CHECK(parseWith("precharge.good_fraction = 0,95\n", bad).error == LimitsError::BadNumber);
    std::setlocale(LC_NUMERIC, "C");
    CHECK(parseWith("precharge.good_fraction = 0,95\n", bad).error == LimitsError::BadNumber);
}

TEST(hex_numbers_are_refused) {
    // strtof also reads hex: "0x1A" would be 26 and "0x4" would be 4.
    // The file is decimal only, so a typo like this must fail loudly.
    Limits bad;
    CHECK(parseWith("pump.lox_krpm = 0x1A\n", bad).error == LimitsError::BadNumber);
    CHECK(parseWith("pump.lox_krpm = 0X1a\n", bad).error == LimitsError::BadNumber);
    CHECK(parseWith("precharge.good_fraction = 0x0.8p0\n", bad).error == LimitsError::BadNumber);
    Limits ok;
    CHECK(parseWith("pump.lox_krpm = 2.6e1\n", ok).ok());
}

TEST(byte_order_mark_from_windows_notepad_is_accepted) {
    // Notepad can save "UTF-8 with BOM": three bytes EF BB BF before the text.
    const std::string bom = "\xEF\xBB\xBF";
    Limits l;
    const LimitsResult r = parse(bom + builtInText(1), l);
    CHECK(r.ok());
    if (!r.ok()) std::printf("    line %u: %s (%s)\n", r.line, limitsErrorText(r.error), r.key);
    Limits plain;
    CHECK(parse(builtInText(1), plain).ok());
    CHECK(l.info.crc != plain.info.crc);  // the CRC is over the file as it is on the card
    // Only at the very start: a BOM anywhere else is still an error.
    Limits bad;
    CHECK(parse(builtInText(1) + bom + "pump.lox_krpm = 26\n", bad).error == LimitsError::UnknownKey);
}

TEST(a_key_too_long_for_the_message_is_cut_to_fit) {
    // No real key is that long, so the line is refused; the error names the
    // key, cut to LimitsResult::key, and is still a terminated string.
    const std::string key = "pump.lox_krpm_and_then_a_very_long_tail_nobody_would_type_x";
    Limits l;
    const LimitsResult r = parse("format = 1\nversion = 3\n" + key + " = 26\n", l);
    CHECK(r.error == LimitsError::BadLine && r.line == 3);
    CHECK(key.size() >= sizeof r.key);
    CHECK(std::strlen(r.key) == sizeof r.key - 1);
    CHECK(key.compare(0, sizeof r.key - 1, r.key) == 0);
}

TEST(values_the_hardware_cannot_follow_are_refused) {
    Limits l;
    // The VESC driver clamps every set point at pump.max_krpm (28): a set
    // point above it would be cut without a word.
    CHECK(parseWith("pump.lox_krpm = 61\n", l).error == LimitsError::OutOfRange);
    LimitsResult over = parseWith("pump.lox_krpm = 29\n", l);
    CHECK(over.error == LimitsError::CrossCheck && std::strcmp(over.key, "pump.lox_krpm <= pump.max_krpm") == 0);
    CHECK(parseWith("pump.fuel_krpm = 28\n", l).ok());
    // The clamp itself must stay under the overspeed limit (30).
    over = parseWith("pump.max_krpm = 30\n", l);
    CHECK(over.error == LimitsError::CrossCheck && std::strcmp(over.key, "pump.max_krpm < redline.ST-12.high") == 0);
    CHECK(parseWith("pump.max_krpm = 33\nredline.ST-12.high = 35\nredline.ST-19.high = 35\n", l).ok());
    // The gimbal stops (and ZT-40) are at +-10 deg: FIRE could never be allowed.
    CHECK(parseWith("tvc.hold1_deg = 15\n", l).error == LimitsError::OutOfRange);
    const LimitsResult r = parseWith("tvc.hold2_deg = -9.8\n", l);  // -9.8 - 0.5 is below -10
    CHECK(r.error == LimitsError::CrossCheck && std::strstr(r.key, "tvc.hold2_deg") != nullptr);
    CHECK(parseWith("tvc.hold2_deg = -9.5\n", l).ok());
    // IEPE bias window: the short threshold must sit under the open one.
    const LimitsResult iepe = parseWith("dyn.iepe_short_below_v = 21\n", l);
    CHECK(iepe.error == LimitsError::CrossCheck && std::strstr(iepe.key, "dyn.iepe_short_below_v") != nullptr);
    CHECK(parseWith("dyn.iepe_short_below_v = 21\ndyn.iepe_open_above_v = 0\n", l).ok());  // open check off
    CHECK(parseWith("dyn.iepe_bias_divider = 0\n", l).error == LimitsError::OutOfRange);
    // MAINSTAGE starts at the second chamber check: later than 1 s, a 1 s
    // stage would burn longer than chosen.
    const LimitsResult pc2 = parseWith("start.pc_check2_ms = 1500\n", l);
    CHECK(pc2.error == LimitsError::CrossCheck && std::strcmp(pc2.key, "start.pc_check2_ms <= 1000 (the 1 s stage)") == 0);
    CHECK(parseWith("start.pc_check2_ms = 1000\n", l).ok());
    // The pumps must be at their set point when MAINSTAGE starts, or the
    // underspeed limits abort the burn.
    const LimitsResult ramp = parseWith("start.ramp_end_ms = 1200\n", l);
    CHECK(ramp.error == LimitsError::CrossCheck && std::strcmp(ramp.key, "start.ramp_end_ms <= start.pc_check2_ms") == 0);
    CHECK(parseWith("start.ramp_end_ms = 1000\n", l).ok());
    // Grace for a go/no-go check lost in the count: 0 .. 200 ms.
    CHECK(parseWith("count.check_hold_ms = 20\n", l).ok() && l.cfg.fireCheckHoldMs == 20);
    CHECK(parseWith("count.check_hold_ms = 0\n", l).ok() && l.cfg.fireCheckHoldMs == 0);
    CHECK(parseWith("count.check_hold_ms = 500\n", l).error == LimitsError::OutOfRange);
    // SAFING contactor wait: in the file, 1 .. 60 s.
    CHECK(parseWith("stop.contactor_open_ms = 2000\n", l).ok() && l.cfg.contactorOpenMaxMs == 2000);
    CHECK(parseWith("stop.contactor_open_ms = 0\n", l).error == LimitsError::OutOfRange);
}

// A gauge sensor on a bar(a) channel never reads under ambient.bar_a (the
// PCU adds it), an absolute one on a bar channel never over its top minus it:
// a limit past that could never trip and is refused, with its line.
TEST(redline_that_ambient_pressure_hides_is_refused) {
    Limits l;
    LimitsResult r = parseWith("redline.PT-11.low = 0.9\n", l);  // PT-11: gauge, bar(a)
    CHECK(r.error == LimitsError::CrossCheck && std::strcmp(r.key, "redline.PT-11.low vs ambient.bar_a") == 0);
    CHECK(r.line > 0);
    CHECK(parseWith("redline.PT-11.low = 1.2\n", l).ok());
    // Absolute: the reading is the sensor's own, nothing is added.
    CHECK(parseWith("redline.PT-11.low = 0.9\nrange.PT-11.reference = absolute\n", l).ok());
    // Pc group: PT-29-1/2 are gauge, so the floor must stay above ambient too.
    r = parseWith("redline.PT-28.low = 1.0\n", l);
    CHECK(r.error == LimitsError::CrossCheck && std::strstr(r.key, "redline.PT-28.low") != nullptr);
    // Absolute sensor on a bar channel: tops out at 10 - 1.013 bar.
    r = parseWith("range.PT-04.reference = absolute\nredline.PT-04.high = 9.5\n", l);
    CHECK(r.error == LimitsError::CrossCheck && std::strcmp(r.key, "redline.PT-04.high vs ambient.bar_a") == 0);
    CHECK(parseWith("range.PT-04.reference = absolute\nredline.PT-04.high = 8.5\n", l).ok());
    // The shipped file passes.
    CHECK(parseWith("", l).ok());
}

TEST(every_redline_has_a_unique_key) {
    const Limits b = builtInLimits();
    CHECK(b.redlineCount == kRedlineCount);
    for (uint8_t i = 0; i < b.redlineCount; ++i) {
        const Redline& r = b.redlines[i];
        const bool low = r.low > -kNoLimit;
        const bool high = r.high < kNoLimit;
        CHECK(low != high);  // one-sided, so TAG.low / TAG.high names it
        for (uint8_t j = static_cast<uint8_t>(i + 1); j < b.redlineCount; ++j) {
            const Redline& o = b.redlines[j];
            const bool sameSide = (o.high < kNoLimit) == high;
            CHECK(!(o.channel == r.channel && sameSide));
        }
    }
}

TEST(values_from_the_file_are_used) {
    Limits l;
    const LimitsResult r = parseWith(
        "  pump.fuel_krpm = 24   # new fuel pump\r\n"
        "count.countdown_ms=15000\n"
        "\n"
        "# whole-line comment\n"
        "redline.PT-28.low = 17.5\n"
        "redline.PT-28.low.ms = 30\n"
        "tvc.hold2_deg = -3.5\n",
        l);
    CHECK(r.ok());
    CHECK(l.cfg.pumpSetpointKrpm[0] == 26.0f && l.cfg.pumpSetpointKrpm[1] == 24.0f);
    CHECK(l.cfg.countdownMs == 15000);
    CHECK(l.cfg.tvcHoldDeg[1] == -3.5f);
    bool found = false;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const Redline& rl = l.redlines[i];
        if (rl.channel == ch::PT28 && rl.low > -kNoLimit) {
            CHECK(rl.low == 17.5f && rl.persistMs == 30);
            found = true;
        }
        if (rl.channel == ch::PT28 && rl.high < kNoLimit) CHECK(rl.high == 26.0f);  // the other side untouched
    }
    CHECK(found);
    CHECK(l.info.version == 3);
}

TEST(each_error_is_reported_with_its_line) {
    struct Case {
        const char* text;
        LimitsError error;
        uint16_t line;
    };
    const Case cases[] = {
        {"version = 3\n", LimitsError::MissingFormat, 0},
        {"format = 1\n", LimitsError::MissingVersion, 0},
        {"format = 2\nversion = 3\n", LimitsError::OutOfRange, 1},
        {"format = 1\nversion = 0\n", LimitsError::OutOfRange, 2},
        {"format = 1\nversion = 3\npump.lox_rpm = 26\n", LimitsError::UnknownKey, 3},
        {"format = 1\nversion = 3\npump.lox_krpm = 26,5\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\npump.lox_krpm = fast\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\ncount.countdown_ms = 10000.5\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\npump.lox_krpm = 70\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nredline.PT-28.low = 50\n", LimitsError::OutOfRange, 3},  // sensor max 40
        {"format = 1\nversion = 3\nredline.PT-28.low.ms = 0\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nredline.PT-28.middle = 5\n", LimitsError::UnknownKey, 3},
        {"format = 1\nversion = 3\nredline.PT-01.high = 5\n", LimitsError::UnknownKey, 3},  // no redline on PT-01
        {"format = 1\nversion = 3\nredline.PT-29.low = 18\n", LimitsError::UnknownKey, 3},  // no such tag in sensor list Rev A
        {"format = 1\nversion = 3\nredline.PT-29-1.low = 18\n", LimitsError::UnknownKey, 3},  // group member: use PT-28
        {"format = 1\nversion = 3\nredline.PT-07-2.high = 5\n", LimitsError::UnknownKey, 3},  // group member: use PT-07
        {"format = 1\nversion = 3\nredline.IT-36-1.high.start_ms = 6000\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nredline.IT-36-1.high.start_ms = 300\nredline.IT-36-1A.high.start_ms = 300\n",
         LimitsError::Duplicate, 4},  // the first member's tag is the same limit
        {"format = 1\nversion = 3\nrange.PT-28.reference = relative\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\nrange.TT-24.reference = gauge\n", LimitsError::UnknownKey, 3},  // not a pressure
        {"format = 1\nversion = 3\nambient.bar_a = 1.5\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nvote.tolerance_pct = 0\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\npump.lox_krpm = 26\npump.lox_krpm = 26\n", LimitsError::Duplicate, 4},
        {"format = 1\nversion = 3\nversion = 4\n", LimitsError::Duplicate, 3},
        {"format = 1\nversion = 3\npump.lox_krpm 26\n", LimitsError::BadLine, 3},
        {"format = 1\nversion = 3\npump.lox_krpm =\n", LimitsError::BadLine, 3},
        {"format = 1\nversion = 3\npump.lox_krpm = 21\n", LimitsError::CrossCheck, 0},  // below underspeed 22
        {"format = 1\nversion = 3\ntank.band_high_bar = 5.5\n", LimitsError::CrossCheck, 0},  // above MEOP 5
        {"format = 1\nversion = 3\ntank.band_high_bar = 5\n", LimitsError::CrossCheck, 0},    // exactly MEOP
        {"format = 1\nversion = 3\ncount.countdown_ms = 3000\nignition.spark_at_ms = -3000\n",
         LimitsError::CrossCheck, 0},  // spark at the start of the count
        {"format = 1\nversion = 3\nignition.spark_at_ms = -400\n", LimitsError::CrossCheck, 0},
        // Only TT-37-1..4 may be bypassed, only with 0 or 1, once.
        {"format = 1\nversion = 3\nredline.PT-28.bypass = 1\n", LimitsError::NotBypassable, 3},
        {"format = 1\nversion = 3\nredline.TT-38.bypass = 1\n", LimitsError::NotBypassable, 3},
        {"format = 1\nversion = 3\nredline.TT-37-1.bypass = 2\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nredline.TT-37-1.bypass = yes\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\nredline.TT-37-1.bypass = 1\nredline.TT-37-1.bypass = 1\n", LimitsError::Duplicate, 4},
        {"format = 1\nversion = 3\nredline.TT-99.bypass = 1\n", LimitsError::UnknownKey, 3},
        {"format = 1\nversion = 3\nredline.PT-01.bypass = 1\n", LimitsError::UnknownKey, 3},  // no redline on PT-01
        // Ranges, nominal bands, states, addresses, hardware.
        {"format = 1\nversion = 3\nrange.PT-28 = 40 .. 0\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nrange.PT-28 = 0 - 40\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\nrange.PT-28 = 0 .. 40 bar\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\nrange.XX-99 = 0 .. 1\n", LimitsError::UnknownKey, 3},
        {"format = 1\nversion = 3\nrange.PT-28 = 0 .. 40\nrange.PT-28 = 0 .. 40\n", LimitsError::Duplicate, 4},
        // The range moves under a limit: the limit's own line, or the cross-check.
        {"format = 1\nversion = 3\nredline.PT-28.low = 18.2\nrange.PT-28 = 0 .. 15\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nrange.PT-28 = 0 .. 15\n", LimitsError::CrossCheck, 0},
        {"format = 1\nversion = 3\nrange.PT-29-2 = 0 .. 15\n", LimitsError::CrossCheck, 0},  // group member too
        {"format = 1\nversion = 3\nnominal.TT-24 = 40 .. 90\n", LimitsError::CrossCheck, 0},  // no states
        {"format = 1\nversion = 3\nnominal.TT-24.states = MAINSTAGE\n", LimitsError::CrossCheck, 0},  // no band
        {"format = 1\nversion = 3\nnominal.PT-28 = 22 .. 18\n", LimitsError::OutOfRange, 3},
        {"format = 1\nversion = 3\nnominal.PT-28.states = MAINSTAGE BURN\n", LimitsError::BadState, 3},
        {"format = 1\nversion = 3\nredline.PT-28.low.states = NONE\n", LimitsError::BadState, 3},
        {"format = 1\nversion = 3\nredline.PT-28.low.ms.states = ALL\n", LimitsError::UnknownKey, 3},
        {"format = 1\nversion = 3\nredline.PT-01.high.states = ALL\n", LimitsError::UnknownKey, 3},
        {"format = 1\nversion = 3\nredline.PT-28.low.states = ALL\nredline.PT-28.low.states = ALL\n", LimitsError::Duplicate, 4},
        {"format = 1\nversion = 3\nnet.pcu_ip = 10.10.0.256\n", LimitsError::BadNumber, 3},
        {"format = 1\nversion = 3\nvesc.lox_can_id = 100\n", LimitsError::CrossCheck, 0},
        {"format = 1\nversion = 3\ntvc.us_per_deg1 = 0.5\n", LimitsError::CrossCheck, 0},
        {"format = 1\nversion = 3\ntvc.center1_us = 1990\n", LimitsError::CrossCheck, 0},  // 5 deg hold -> 2040 us
        {"format = 1\nversion = 3\ntvc.fb2_v_plus10 = 0.55\n", LimitsError::CrossCheck, 0},
        {"format = 1\nversion = 3\ntvc.fb1_v_plus10 = 4.9\n", LimitsError::CrossCheck, 0},
    };
    for (const Case& c : cases) {
        Limits l;
        const LimitsResult r = parse(c.text, l);
        const bool good = r.error == c.error && r.line == c.line;
        CHECK(good);
        if (!good) std::printf("    case %s-> got %s, line %u\n", c.text, limitsErrorText(r.error), r.line);
        // A bad file never gives a half-read mix: built-in values, ARM refused.
        CHECK(!l.info.ok() && l.info.error == c.error && l.info.source == LimitsSource::File);
        const Limits b = builtInLimits();
        CHECK(std::memcmp(&l.cfg, &b.cfg, sizeof b.cfg) == 0);
        CHECK(sameRedlines(l, b));
    }
}

TEST(too_long_file_or_line) {
    Limits l;
    std::string longLine = std::string(kMinimal) + "# " + std::string(200, 'x') + "\n";
    LimitsResult r = parse(longLine, l);
    CHECK(r.error == LimitsError::TooLong && r.line == 3);
    std::string huge(kMaxLimitsFileBytes + 1, '\n');
    r = parse(huge, l);
    CHECK(r.error == LimitsError::TooLong && r.line == 0);
}

TEST(crc_changes_with_any_edit) {
    Limits a, b;
    CHECK(parse(builtInText(1), a).ok());
    std::string edited = builtInText(1);
    edited += "\n# reviewed by EL\n";
    CHECK(parse(edited, b).ok());
    CHECK(a.info.crc != b.info.crc);
}

// ----------------------------------------------------------- sequencer ----

TEST(arm_refused_without_good_limits) {
    const LimitsError whys[] = {LimitsError::NoCard, LimitsError::NoFile, LimitsError::UnknownKey};
    for (LimitsError why : whys) {
        Stand s(unusableLimits(why, 7));
        s.run(10);
        CHECK(s.cmd(Cmd::Arm) == AckResult::NoLimits);
        CHECK(s.seq.state() == State::Safe);
        Telemetry t;
        s.seq.fillTelemetry(t);
        CHECK(!(t.flags & flag::LimitsOk));
        CHECK(t.limitsError == static_cast<uint8_t>(why) && t.limitsLine == 7);
    }
    // Good limits from a file: ARM works and telemetry names the file.
    Limits good;
    CHECK(parseWith("", good).ok());
    Stand s(good);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    Telemetry t;
    s.seq.fillTelemetry(t);
    CHECK(t.flags & flag::LimitsOk);
    CHECK(t.limitsSource == static_cast<uint8_t>(LimitsSource::File) && t.limitsVersion == 3 &&
          t.limitsCrc == good.info.crc);
}

TEST(limits_locked_once_armed) {
    Stand s(builtInLimits());
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(5);
    Limits other;
    CHECK(parseWith("pump.lox_krpm = 24\n", other).ok());
    CHECK(!s.seq.setLimits(other));
    CHECK(s.seq.config().pumpSetpointKrpm[0] == 26.0f);
    CHECK(s.cmd(Cmd::Safe) == AckResult::Ok);
    CHECK(s.seq.setLimits(other));
    CHECK(s.seq.config().pumpSetpointKrpm[0] == 24.0f);
}

TEST(file_pump_speed_reaches_the_pumps) {
    Limits l;
    CHECK(parseWith("pump.fuel_krpm = 24\n", l).ok());
    Stand s(l);
    s.plant.setTankLitres(9.0f);
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(500);
    CHECK(s.seq.pumpCommandKrpm(0) == 26.0f && s.seq.pumpCommandKrpm(1) == 24.0f);
}

TEST(file_redline_takes_effect) {
    // A tighter LOX tank MEOP than the regulated band would reach: the file
    // value (not the built-in 5 bar) must abort the test during pressurize.
    Limits l;
    const LimitsResult r = parseWith(
        "tank.band_low_bar = 2.0\n"
        "tank.band_high_bar = 2.5\n"
        "redline.PT-04.high = 3.0\n",
        l);
    CHECK(r.ok());
    if (!r.ok()) std::printf("    %s (%s)\n", limitsErrorText(r.error), r.key);
    Stand s(l);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(1000);
    CHECK(s.cmd(Cmd::Pressurize) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 60000));
    CHECK(s.seq.abortReason() == AbortReason::Redline && s.seq.abortChannel() == ch::PT04);
}

TEST(zero_pump_ramp_down_never_commands_nan) {
    // stop.pump_ramp_down_ms = 0 is allowed: the pumps stop at once. It used
    // to divide 0 by 0 on the first shutdown tick (NaN pump command).
    Limits l;
    const LimitsResult r = parseWith("stop.pump_ramp_down_ms = 0\n", l);
    CHECK(r.ok());
    Stand s(l);
    s.run(10);
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    bool finite = true;
    bool sawShutdown = false;
    uint32_t shutdownMs = 0;
    for (uint32_t i = 0; i < 30000 && s.seq.state() != State::Safing; ++i) {
        s.step();
        for (int p = 0; p < 2; ++p) finite = finite && std::isfinite(s.seq.pumpCommandKrpm(p));
        if (s.seq.state() == State::Shutdown) {
            sawShutdown = true;
            ++shutdownMs;
            CHECK(s.seq.pumpCommandKrpm(0) == 0.0f && s.seq.pumpCommandKrpm(1) == 0.0f);
        }
    }
    CHECK(finite);
    CHECK(sawShutdown);
    CHECK(s.seq.abortReason() == AbortReason::None);
    // Pumps coast down and are seen stopped well before the 3 s time-out.
    CHECK(shutdownMs > 0 && shutdownMs < 2500);
    if (shutdownMs >= 2500) std::printf("    shutdown took %u ms\n", shutdownMs);
}

// --------------------------------------------- TT-37 "not fitted" bypass ----

namespace {

Limits bypassing(const char* lines) {
    Limits l;
    const LimitsResult r = parseWith(lines, l);
    CHECK(r.ok());
    if (!r.ok()) std::printf("    line %u: %s (%s)\n", r.line, limitsErrorText(r.error), r.key);
    return l;
}

const char* kAllFour =
    "redline.TT-37-1.bypass = 1\nredline.TT-37-2.bypass = 1\nredline.TT-37-3.bypass = 1\nredline.TT-37-4.bypass = 1\n";

int bypassCount(const Limits& l) {
    int n = 0;
    for (uint8_t i = 0; i < l.redlineCount; ++i) n += l.redlines[i].bypassed ? 1 : 0;
    return n;
}

}  // namespace

TEST(no_bypass_unless_the_file_says_so) {
    CHECK(bypassCount(builtInLimits()) == 0);
    Limits l;
    CHECK(parse(builtInText(1), l).ok());
    CHECK(bypassCount(l) == 0);
    CHECK(builtInText(1).find("redline.TT-37-1.bypass = 0") != std::string::npos);
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const bool tt37 = c == ch::TT37_1 || c == ch::TT37_2 || c == ch::TT37_3 || c == ch::TT37_4;
        CHECK(redlineBypassAllowed(c) == tt37);
    }
    // "= 0" is the same as leaving it out.
    const Limits zero = bypassing("redline.TT-37-2.bypass = 0\n");
    CHECK(bypassCount(zero) == 0);
}

TEST(bypass_round_trips_through_the_file) {
    const Limits l = bypassing("redline.TT-37-2.bypass = 1\nredline.TT-37-4.bypass = 1\n");
    CHECK(bypassCount(l) == 2);
    static char buf[kMaxLimitsFileBytes];
    const size_t n = writeLimits(l, 9, buf, sizeof buf);
    CHECK(n > 0);
    Limits back;
    CHECK(parseLimits(buf, n, back).ok());
    CHECK(bypassCount(back) == 2);
    for (uint8_t i = 0; i < back.redlineCount; ++i) {
        const uint8_t c = back.redlines[i].channel;
        CHECK(back.redlines[i].bypassed == (c == ch::TT37_2 || c == ch::TT37_4));
    }
}

TEST(tt37_not_fitted_aborts_half_a_second_after_arm_by_default) {
    Limits l;
    CHECK(parse(builtInText(1), l).ok());
    Stand s(l);
    s.plant.setFault(SimFault::PackTempsNotFitted, true);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(450);
    CHECK(s.seq.state() == State::Armed);  // persist 500 ms
    s.run(100);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(s.seq.abortChannel() == ch::TT37_1);
}

TEST(tt37_bypass_lets_a_full_test_run) {
    Stand s(bypassing(kAllFour));
    s.plant.setFault(SimFault::PackTempsNotFitted, true);
    Telemetry t;
    s.seq.fillTelemetry(t);
    CHECK(t.flags & flag::LimitBypass);
    for (uint8_t c = 0; c < kChannelCount; ++c)
        CHECK(s.seq.channelBypassed(c) == (c >= ch::TT37_1 && c <= ch::TT37_4));
    CHECK(s.seq.anyBypassed());
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    // The not-fitted sensors do not hold FIRE back: their limit is off.
    CHECK(s.seq.checks() & check::SensorsOk);
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 40000));
    CHECK(s.seq.abortReason() == AbortReason::None);
    CHECK(s.mainstageMs >= 1900);  // burn time counts from T0, mainstage from T+1 s
}

TEST(tt37_bypass_is_per_sensor) {
    // Only TT-37-1 bypassed, all four missing: TT-37-2 still aborts.
    Stand s(bypassing("redline.TT-37-1.bypass = 1\n"));
    s.plant.setFault(SimFault::PackTempsNotFitted, true);
    s.run(10);
    CHECK(s.cmd(Cmd::Arm) == AckResult::Ok);
    s.run(600);
    CHECK(s.seq.state() == State::Safing);
    CHECK(s.seq.abortReason() == AbortReason::NoHealthySensor);
    CHECK(s.seq.abortChannel() == ch::TT37_2);
}

TEST(fitted_sensor_still_trips_when_another_is_bypassed) {
    // TT-37-1 bypassed; TT-37-2 fitted and hot -> Redline abort on TT-37-2.
    Limits l = bypassing("redline.TT-37-1.bypass = 1\n");
    Sequencer seq(l);
    Snapshot snap;
    sim::Plant plant{5};
    plant.read(snap);
    uint32_t ms = 0;
    for (int i = 0; i < 10; ++i) seq.step(++ms, snap, true);
    CHECK(seq.command(Command{Cmd::Arm, 0}, ms, snap) == AckResult::Ok);
    snap.value[ch::TT37_1] = 79.0f;  // over the limit, but bypassed
    for (int i = 0; i < 600; ++i) seq.step(++ms, snap, true);
    CHECK(seq.state() == State::Armed);
    snap.value[ch::TT37_2] = 61.0f;
    for (int i = 0; i < 600; ++i) seq.step(++ms, snap, true);
    CHECK(seq.abortReason() == AbortReason::Redline && seq.abortChannel() == ch::TT37_2);
}

TEST(bypass_is_reported_at_boot_and_at_every_arm) {
    Sequencer seq(bypassing("redline.TT-37-3.bypass = 1\n"));
    Event e;
    int atBoot = 0;
    while (seq.popEvent(e)) atBoot += e.code == EventCode::LimitBypassed && e.channel == ch::TT37_3;
    CHECK(atBoot == 1);
    sim::Plant plant{5};
    Snapshot snap;
    plant.read(snap);
    uint32_t ms = 0;
    for (int i = 0; i < 10; ++i) seq.step(++ms, snap, true);
    CHECK(seq.command(Command{Cmd::Arm, 0}, ms, snap) == AckResult::Ok);
    int atArm = 0;
    while (seq.popEvent(e)) atArm += e.code == EventCode::LimitBypassed && e.channel == ch::TT37_3;
    CHECK(atArm == 1);
}

// ------------------------------------------------- gauge / absolute ----

// range.TAG.reference: what the transmitter measures. The PCU adds the
// ambient (ambient.bar_a) to a gauge sensor on a bar(a) channel and takes it
// off an absolute sensor on a bar(g) channel; a failed sensor is left alone.
TEST(pressure_reference_converts_to_the_channel_unit) {
    Limits l;
    CHECK(parseWith("ambient.bar_a = 0.95\n"
                    "range.PT-04.reference = absolute\n"
                    "range.PT-29-2.reference = absolute\n",
                    l).ok());
    CHECK(l.chan[ch::PT28].reference == PressureRef::Absolute);  // built-in: PAA-21Y
    CHECK(l.chan[ch::PT29_1].reference == PressureRef::Gauge);   // the default
    Sequencer seq(l);
    Snapshot sn;
    for (auto& st : sn.status) st = 0;
    sn.value[ch::PT29_1] = 19.0f;   // gauge sensor, bar(a) channel
    sn.value[ch::PT28] = 19.95f;    // absolute sensor (built-in), bar(a) channel
    sn.value[ch::PT29_2] = 19.95f;  // absolute sensor, bar(a) channel
    sn.value[ch::PT04] = 4.75f;     // absolute sensor, bar(g) channel
    sn.value[ch::PT07_1] = 3.8f;    // gauge sensor, bar(g) channel
    sn.value[ch::PT11] = 7.0f;
    sn.status[ch::PT11] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    seq.condition(sn, 1);
    CHECK(std::fabs(sn.value[ch::PT29_1] - 19.95f) < 1e-4f);
    CHECK(sn.value[ch::PT28] == 19.95f);
    CHECK(sn.value[ch::PT29_2] == 19.95f);
    CHECK(std::fabs(sn.value[ch::PT04] - 3.8f) < 1e-4f);
    CHECK(sn.value[ch::PT07_1] == 3.8f);
    CHECK(sn.value[ch::PT11] == 7.0f);  // not touched: failed
    // Written back by writeLimits, so the console and the log see it.
    static char buf[kMaxLimitsFileBytes];
    const std::string text(buf, writeLimits(l, 1, buf, sizeof buf));
    CHECK(text.find("range.PT-04.reference = absolute\n") != std::string::npos);
    CHECK(text.find("range.PT-28.reference = absolute\n") != std::string::npos);
    CHECK(text.find("ambient.bar_a = 0.95\n") != std::string::npos);
}

// The test plant reads what the configured transmitters would: a full run with
// every pressure sensor set "absolute" behaves like the gauge default.
TEST(absolute_transmitters_run_like_gauge_ones) {
    std::string extra;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const Unit u = kChannels[c].unit;
        if (u == Unit::Bar || u == Unit::BarA) extra += std::string("range.") + kChannels[c].tag + ".reference = absolute\n";
    }
    Limits l;
    CHECK(parseWith(extra, l).ok());
    Stand s(l);
    CHECK(s.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Mainstage, 20000));
    s.run(1000);
    CHECK(std::fabs(s.snap.value[ch::PT28] - 20.0f) < 1.0f);
    CHECK(std::fabs(s.snap.value[ch::PT04] - 3.8f) < 0.3f);
    CHECK(s.runUntil(State::Safing, 20000));
    CHECK(s.seq.abortReason() == AbortReason::None);
}

// ----------------------------------------------- burn time vs propellant ----

TEST(burn_estimate_matches_the_simulated_burn) {
    const Limits l = builtInLimits();
    Stand s(l);
    s.read();
    // In SAFE, with full tanks, a 10 s burn does not fit 6.6 L, 5 s does.
    const BurnFit safe = burnTimeAvailable(l, State::Safe, s.snap.value, s.snap.status);
    CHECK(safe.known && safe.tank == 0);
    CHECK(burnTooLong(safe, 10.0f) && !burnTooLong(safe, 5.0f));
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    s.read();
    const BurnFit ready = burnTimeAvailable(l, State::Ready, s.snap.value, s.snap.status);
    CHECK(ready.known && ready.tank == 0);
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 60000));
    CHECK(s.seq.abortReason() == AbortReason::Redline && s.seq.abortChannel() == ch::LT06);
    // Burn time from T0, like the stage: mainstage starts at T+1 s.
    const float actual = static_cast<float>(s.mainstageMs + l.cfg.pcCheck2Ms) / 1000.0f;
    // Within 1 s of the real burn, from SAFE and from READY.
    CHECK(std::fabs(safe.seconds - actual) < 1.0f);
    CHECK(std::fabs(ready.seconds - actual) < 1.0f);
    std::printf("    estimate SAFE %.2f s, READY %.2f s, burn %.2f s\n", static_cast<double>(safe.seconds),
                static_cast<double>(ready.seconds), static_cast<double>(actual));
}

TEST(bigger_tanks_in_the_file_clear_the_warning) {
    Limits l;
    CHECK(parseWith("tank.lox_litres = 10\ntank.fuel_litres = 10\n", l).ok());
    Stand s(l);
    s.plant.setTankLitres(10.0f);
    s.read();
    const BurnFit f = burnTimeAvailable(l, State::Safe, s.snap.value, s.snap.status);
    CHECK(f.known && !burnTooLong(f, 10.0f));
    CHECK(s.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(s.toReady());
    CHECK(s.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(s.runUntil(State::Safing, 60000));
    CHECK(s.seq.abortReason() == AbortReason::None);
}

TEST(burn_estimate_needs_good_level_sensors) {
    const Limits l = builtInLimits();
    float v[kChannelCount] = {};
    uint8_t st[kChannelCount] = {};
    v[ch::LT06] = 90;
    v[ch::LT09] = 90;
    CHECK(burnTimeAvailable(l, State::Safe, v, st).known);
    st[ch::LT09] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    CHECK(!burnTimeAvailable(l, State::Safe, v, st).known);
    st[ch::LT09] = 0;
    CHECK(!burnTimeAvailable(l, State::Mainstage, v, st).known);  // burning: the redlines watch
    // An empty tank: just the start, never a negative time.
    v[ch::LT06] = 2;
    const BurnFit f = burnTimeAvailable(l, State::Ready, v, st);
    CHECK(f.known && f.seconds == static_cast<float>(l.cfg.pcCheck2Ms) / 1000.0f && f.tank == 0);
}

// Mutated copies of the built-in limits file through the parser
// (tests/fuzz_targets.h): never a crash, an out-of-bounds read or an error
// line past the end. Fixed seed. Many mutations still parse (a changed
// digit inside its range, a broken comment): parseLimits has cross-checked
// those like any file.
TEST(fuzz_limits_parser_takes_any_text) {
    const std::string seed = builtInText(1);
    CHECK(fuzz::limitsText(reinterpret_cast<const uint8_t*>(seed.data()), seed.size()) == 1);
    fuzz::Rng g;
    g.s = 4242;
    std::vector<uint8_t> buf(seed.size() + 512);
    int accepted = 0;
    for (int i = 0; i < 1500; ++i) {
        size_t len = seed.size();
        std::memcpy(buf.data(), seed.data(), len);
        fuzz::mutate(g, buf.data(), len, buf.size());
        accepted += static_cast<int>(fuzz::limitsText(buf.data(), len));
        // One line of junk on its own, too.
        const size_t from = g.below(static_cast<uint32_t>(seed.size()));
        size_t n = 1 + g.below(80);
        if (from + n > seed.size()) n = seed.size() - from;
        std::vector<uint8_t> line(seed.begin() + static_cast<long>(from), seed.begin() + static_cast<long>(from + n));
        size_t ln = line.size();
        line.resize(ln + 32);
        fuzz::mutate(g, line.data(), ln, line.size());
        fuzz::limitsText(line.data(), ln);
    }
    std::printf("    (1500 mutated files, %d still accepted)\n", accepted);
    // Found by the libFuzzer target: prefix and suffix sharing the dot.
    Limits l;
    for (const char* k : {"redline.states = MAINSTAGE\n", "redline.bypass = 1\n", "redline..states = SAFE\n"}) {
        CHECK(parseWith(k, l).error == LimitsError::UnknownKey);
    }
    CHECK(accepted < 1500);
}

int main() {
    for (const auto& t : registry()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "ok  " : "FAIL", t.name);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
