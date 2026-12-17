// Host tests for drivers/local_io: VESC, pulse, ADC channels and inputs into
// the Snapshot, and ARM working once the inputs are filled.

#include <cmath>
#include <cstring>

#include "fw_test.h"
#include "helios/channels.h"
#include "helios/io.h"
#include "helios/limits.h"
#include "helios/sequencer.h"
#include "local_io.h"
#include "time_shift.h"

using namespace helios;
using namespace helios::fw;

namespace {

constexpr uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

// A pulse input that has seen `n` edges `periodUs` apart, the last at lastMs.
PulseSample spin(uint32_t periodUs, uint32_t lastMs, int n = 8) {
    PulseSample p;
    const uint32_t last = lastMs * 1000u;
    for (int i = n - 1; i >= 0; --i) {
        const uint32_t us = last - static_cast<uint32_t>(i) * periodUs;
        p.edge(us, us / 1000u);
    }
    return p;
}

struct Io {
    LocalInputs local;
    Snapshot snap;
    uint16_t adc[LocalIoConfig::kAdcCount] = {};
    PulseSample hs[LocalIoConfig::kPulseCount];
    VescStatus v1, v2;
    uint16_t inputs = 0;
    explicit Io(const LocalIoConfig& c = LocalIoConfig{}) : local(c) {}
    void fill(uint32_t now) { local.fill(snap, now, inputs, adc, hs, v1, v2); }
};


TEST(local_parse_daq) {
    using S = LocalInputs::Source;
    auto p = LocalInputs::parseDaq;
    CHECK(p("CAN 1").source == S::Can && p("CAN 1").index == 0);
    CHECK(p("CAN 2").source == S::Can && p("CAN 2").index == 1);
    CHECK(p("HS2").source == S::Pulse && p("HS2").index == 2);
    CHECK(p("A3").source == S::Adc && p("A3").index == 3);
    CHECK(p("A4").source == S::None);
    CHECK(p("HS5").source == S::Pulse && p("HS5").index == 5);
    CHECK(p("HS6").source == S::None);
    CHECK(p("S1.2").source == S::None);
    CHECK(p("CAN 3").source == S::None);
    CHECK(p(nullptr).source == S::None);
    // Every local slot in the channel table is used once.
    int can = 0, pulse = 0, adc = 0;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const auto s = p(kChannels[c].daq);
        can += s.source == S::Can;
        pulse += s.source == S::Pulse;
        adc += s.source == S::Adc;
    }
    CHECK(can == 4 && pulse == 6 && adc == 4);
}

TEST(local_vesc_channels) {
    Io io;
    io.fill(0);
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Stale));  // VESC not heard
    CHECK(io.snap.status[ch::TT38_CAN] == st(ChannelStatus::Stale));
    io.v1.online = io.v1.tempOk = io.v1.voltageOk = true;
    io.v1.inputVoltageV = 44.4f;
    io.v1.tempFetC = 31.5f;
    io.v2.online = io.v2.tempOk = io.v2.voltageOk = true;
    io.v2.inputVoltageV = 43.0f;
    io.v2.tempFetC = 29.0f;
    io.fill(1);
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::BUS1], 44.4f, 1e-4f);
    CHECK_NEAR(io.snap.value[ch::BUS2], 43.0f, 1e-4f);
    CHECK_NEAR(io.snap.value[ch::TT38_CAN], 31.5f, 1e-4f);
    CHECK_NEAR(io.snap.value[ch::TT39_CAN], 29.0f, 1e-4f);
    io.v2.online = false;
    io.fill(2);
    CHECK(io.snap.status[ch::BUS2] == st(ChannelStatus::Stale));
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Ok));
}

// VESC heard (STATUS 1) but not its STATUS 4 / STATUS 5 (VESC Tool set to
// send STATUS 1 only, or those frames stopped): the FET temperature and the
// bus voltage read Stale, not 0 °C / 0 V or a frozen value marked Ok. The
// bus voltage decides when the pre-charge contactor may close.
TEST(local_vesc_channels_need_their_own_status_frames) {
    Io io;
    io.v1.online = true;
    io.v1.inputVoltageV = 44.4f;  // an old value: no STATUS 5 is fresh
    io.fill(0);
    CHECK(io.snap.status[ch::TT38_CAN] == st(ChannelStatus::Stale));
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Stale));
    io.v1.tempOk = true;  // STATUS 4 arrives, STATUS 5 still not
    io.v1.tempFetC = 30.0f;
    io.fill(1);
    CHECK(io.snap.status[ch::TT38_CAN] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::TT38_CAN], 30.0f, 1e-4f);
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Stale));
    io.v1.voltageOk = true;
    io.fill(2);
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Ok));
    // Offline wins over both: no STATUS 1, every CAN channel is Stale.
    io.v1.online = false;
    io.fill(3);
    CHECK(io.snap.status[ch::TT38_CAN] == st(ChannelStatus::Stale));
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Stale));
}

TEST(local_pulse_speed) {
    Io io;
    io.fill(0);
    CHECK(io.snap.status[ch::ST12_1] == st(ChannelStatus::Ok));  // stopped pump reads 0
    CHECK(io.snap.value[ch::ST12_1] == 0.0f);
    // 26 krpm at 1 pulse/rev = 433.3 Hz -> 2308 µs period.
    io.hs[0] = spin(2308, 100);
    io.hs[3] = spin(2300, 100);  // ST-12-2 on HS3
    io.fill(150);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
    CHECK_NEAR(io.snap.value[ch::ST12_2], 26.09f, 0.05f);
    // No edge for more than 200 ms: stopped.
    io.fill(301);
    CHECK(io.snap.value[ch::ST12_1] == 0.0f);
    // Fewer than 4 edges (3 periods): no speed yet.
    io.hs[1] = spin(2308, 300, 3);
    io.fill(301);
    CHECK(io.snap.value[ch::ST19_1] == 0.0f);
    io.hs[1].edge(302308, 302);
    io.fill(303);
    CHECK_NEAR(io.snap.value[ch::ST19_1], 26.0f, 0.05f);
    // Flow meter K factor unknown.
    CHECK(io.snap.status[ch::FT21_1] == st(ChannelStatus::NotFitted));
    CHECK(io.snap.status[ch::FT21_2] == st(ChannelStatus::NotFitted));
}

// loop() reads millis() once, then the sensors take their time; a pulse edge
// in between is stamped one millisecond "after" that clock. It is a fresh
// edge: the pump is turning, not stopped (the unsigned age used to wrap to
// 49 days and read 0 krpm for that tick).
TEST(local_pulse_edge_newer_than_the_loop_clock_is_moving) {
    Io io;
    io.hs[0] = spin(2308, 101);  // last edge at 101 ms
    io.fill(100);                // the loop's clock is still 100 ms
    CHECK(io.snap.status[ch::ST12_1] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
}

// One noise spike between two real edges gives two half periods: the median
// of the last five periods ignores it (an overspeed abort must not come from
// a single spike); a real change shows after three periods.
TEST(local_pulse_spike_is_ignored) {
    Io io;
    PulseSample p = spin(2308, 100);
    p.edge(101154, 101);  // spike half-way
    p.edge(102308, 102);  // the real edge
    io.hs[0] = p;
    io.fill(103);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
    // Three short periods in a row: a real speed change (52 krpm).
    io.hs[0].edge(103462, 103);
    io.fill(104);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 52.0f, 0.1f);
}

// The µs clock wraps every 71.6 minutes. A pump stopped that long (plus
// 100 ms) gives a next edge that looks only 100 ms after the last one on the
// µs clock; the ms clock shows the stop, so a new run starts. Before the
// fix the old run went on with a false 100 ms period.
TEST(local_pulse_restart_after_the_us_clock_wraps) {
    PulseSample p = spin(2308, 100);
    const uint32_t runBefore = p.run;
    CHECK(runBefore >= PulseSample::kMinRun);
    const uint32_t wrapMs = 4294967u;  // 2^32 µs in ms (rounded down)
    p.edge(p.lastEdgeUs + 100000u + 296u, p.lastEdgeMs + wrapMs + 100u);  // µs: wrapped, 100.3 ms "later"
    CHECK(p.run == 1);
    CHECK(p.lastPeriodUs == 0 && p.medianPeriodUs() == 0);
    // An edge 150 µs "after" on the wrapped µs clock is not noise either.
    PulseSample q = spin(2308, 100);
    q.edge(q.lastEdgeUs + 150u, q.lastEdgeMs + 2u * wrapMs + 1u);
    CHECK(q.run == 1);
}

// A stopped pump: one or two noise edges (a contactor closing, the igniter
// spark) give no speed at all, so they cannot trip the overspeed limit.
// Edges closer than 200 us are dropped. After 200 ms without an edge a new
// run starts: the periods of the last run are never used again.
// The pump speed input over 3.5 s from one clock: 26 krpm, a 600 ms stop,
// 30 krpm with one noise spike. Edges are stamped like the interrupt does,
// micros() and millis() of the same instant; loop() fills every millisecond.
timeshift::Trace pulseRun(uint64_t t0Us) {
    Io io;
    timeshift::Trace rows;
    uint64_t next = t0Us + 500;  // first edge, µs on the one clock
    bool spiked = false;
    auto edge = [&](uint64_t t) {
        io.hs[0].edge(static_cast<uint32_t>(t), static_cast<uint32_t>(t / 1000u));
    };
    for (uint32_t k = 1; k <= 3500; ++k) {
        const uint64_t tick = t0Us + static_cast<uint64_t>(k) * 1000u;
        while (next <= tick) {
            edge(next);
            const uint64_t rel = next - t0Us;
            if (rel < 1500000u) {
                next += 2308;  // 26 krpm
            } else if (rel < 2100000u) {
                next = t0Us + 2100000u;  // stopped
            } else {
                if (!spiked && rel >= 2600000u) {
                    edge(next + 700);  // one spike between two real edges
                    spiked = true;
                }
                next += 2000;  // 30 krpm
            }
        }
        io.fill(static_cast<uint32_t>(tick / 1000u));
        rows.push_back(timeshift::row("%u %.4f run %lu", static_cast<unsigned>(io.snap.status[ch::ST12_1]),
                                      io.snap.value[ch::ST12_1], static_cast<unsigned long>(io.hs[0].run)));
    }
    return rows;
}

TEST(local_pulse_speed_is_the_same_across_the_clock_wraps) {
    const timeshift::Trace base = pulseRun(0);
    // The scenario does what it says: 26 krpm, stopped, 30 krpm.
    auto krpm = [&](size_t i) {
        unsigned s = 0;
        float v = -1;
        std::sscanf(base[i].c_str(), "%u %f", &s, &v);
        return v;
    };
    CHECK_NEAR(krpm(1000), 26.0f, 0.01f);
    CHECK(krpm(1900) == 0.0f);
    CHECK_NEAR(krpm(3000), 30.0f, 0.01f);
    // micros() wraps while the pump turns, at the restart, and after the
    // spike; millis() (and micros() with it) while it turns and while stopped.
    const uint64_t kUsWrap = 1ull << 32;
    const uint64_t kMsWrapUs = (1ull << 32) * 1000u;
    const uint64_t starts[] = {kUsWrap - 700000u, kUsWrap - 2100000u, kUsWrap - 2650000u, kMsWrapUs - 700000u,
                               kMsWrapUs - 1800000u};
    for (uint64_t s : starts) {
        const std::string diff = timeshift::firstDifference(base, pulseRun(s), static_cast<uint32_t>(s / 1000u));
        if (!diff.empty()) std::printf("    start %llu us: %s\n", static_cast<unsigned long long>(s), diff.c_str());
        CHECK(diff.empty());
    }
}

TEST(local_pulse_noise_on_a_stopped_pump) {
    Io io;
    PulseSample p;
    p.edge(5000000, 5000);
    p.edge(5000500, 5000);  // two glitches 0.5 ms apart: 120 krpm if believed
    io.hs[0] = p;
    io.fill(5001);
    CHECK(io.snap.status[ch::ST12_1] == st(ChannelStatus::Ok));
    CHECK(io.snap.value[ch::ST12_1] == 0.0f);
    // Ringing: 4 edges 50 us apart count as one; a longer burst is sampled
    // at most every 200 us and still gives no speed (fewer than 4 edges).
    PulseSample r;
    for (uint32_t k = 0; k < 4; ++k) r.edge(6000000 + 50 * k, 6000);
    CHECK(r.edges == 1 && r.medianPeriodUs() == 0);
    for (uint32_t k = 4; k < 10; ++k) r.edge(6000000 + 50 * k, 6000);
    CHECK(r.edges == 3 && r.medianPeriodUs() == 0);
    // A run at 26 krpm, a stop, then one noise edge: no stale 26 krpm.
    PulseSample q = spin(2308, 100);
    io.hs[0] = q;
    io.fill(101);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
    q.edge(900000, 900);  // 800 ms later
    io.hs[0] = q;
    io.fill(901);
    CHECK(io.snap.value[ch::ST12_1] == 0.0f);
    CHECK(q.run == 1 && q.medianPeriodUs() == 0);
}

// Pulse map (wiring Rev B.4): HS0 ST-12-1, HS1 ST-19-1, HS2 FT-21-1 have pins today;
// HS3..HS5 (the second units) report NotFitted until stage 2 wires them.
TEST(local_unwired_pulse_inputs_are_not_fitted) {
    CHECK(std::strcmp(kChannels[ch::ST12_1].daq, "HS0") == 0);
    CHECK(std::strcmp(kChannels[ch::ST19_1].daq, "HS1") == 0);
    CHECK(std::strcmp(kChannels[ch::FT21_1].daq, "HS2") == 0);
    LocalIoConfig cfg;
    cfg.pulseWired = 0x07;
    Io io(cfg);
    io.hs[3] = spin(2308, 100);
    io.fill(150);
    CHECK(io.snap.status[ch::ST12_1] == st(ChannelStatus::Ok));
    CHECK(io.snap.status[ch::ST12_2] == st(ChannelStatus::NotFitted));
    CHECK(io.snap.status[ch::ST19_2] == st(ChannelStatus::NotFitted));
    CHECK(io.snap.value[ch::ST12_2] == 0.0f);
}

// TT-37 pack NTCs on A0..A3: 10k pull-up to the ADC reference (3.3 V).
uint16_t ntcCounts(double tC) {
    const double r = 10000.0 * std::exp(3950.0 * (1.0 / (tC + 273.15) - 1.0 / 298.15));
    return static_cast<uint16_t>(std::lround(r / (r + 10000.0) * 4095.0));
}

TEST(local_tt37_pack_ntcs) {
    Io io;
    io.adc[0] = ntcCounts(25.0);
    io.adc[1] = ntcCounts(60.0);
    io.adc[2] = 4095;  // NTC open: pulled to 3.3 V
    io.adc[3] = 0;     // shorted
    io.fill(0);
    CHECK(io.snap.status[ch::TT37_1] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::TT37_1], 25.0f, 0.1f);
    CHECK_NEAR(io.snap.value[ch::TT37_2], 60.0f, 0.15f);
    CHECK(io.snap.status[ch::TT37_3] == st(ChannelStatus::WireBroken));
    CHECK(io.snap.status[ch::TT37_4] == st(ChannelStatus::Short));
    // LP-06 and ZT-40 are on the AFE boards now: untouched here.
    CHECK(io.snap.status[ch::LP06_25] == 0 && io.snap.status[ch::ZT40_1] == 0);
    // Beta from the limits file.
    const char* text = "format = 1\nversion = 1\nntc.beta = 3435\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    CHECK(localIoConfigFrom(l).ntc[2].beta == 3435.0f);
}

TEST(local_inputs_and_spi_channels_untouched) {
    LocalIoConfig cfg;
    cfg.inputInvert = bit(in::ARM_KEY);
    Io io(cfg);
    io.snap.value[ch::PT04] = 3.7f;                       // set by [sensors]
    io.snap.status[ch::PT04] = st(ChannelStatus::Ok);
    io.inputs = static_cast<uint16_t>(bit(in::SAFE_CHAIN) | bit(in::WDT_OK) | 0xF800);  // junk above bit 10
    io.fill(0);
    CHECK(io.snap.inputs == (bit(in::SAFE_CHAIN) | bit(in::ARM_KEY) | bit(in::WDT_OK)));
    CHECK(io.snap.value[ch::PT04] == 3.7f);
    CHECK(io.snap.status[ch::PT04] == st(ChannelStatus::Ok));
}

TEST(local_inputs_let_arm_through) {
    Io io;
    Sequencer seq;
    io.inputs = bit(in::SAFE_CHAIN) | bit(in::ARM_KEY);
    io.fill(1);
    seq.step(1, io.snap, true);
    CHECK(seq.command(Command{Cmd::Arm, 0}, 1, io.snap) == AckResult::Ok);
    // Without the inputs (nothing filled) ARM is refused.
    Snapshot empty;
    Sequencer seq2;
    seq2.step(1, empty, true);
    CHECK(seq2.command(Command{Cmd::Arm, 0}, 1, empty) == AckResult::Interlock);
}

// The limits file sets the pulse and NTC calibrations (local_io.h,
// localIoConfigFrom).
TEST(local_io_calibration_from_the_limits_file) {
    const char* text =
        "format = 1\nversion = 1\n"
        "pump.speed_pulses_per_rev = 2\n"
        "flow.ft21_1_pulses_per_litre = 1000\n"
        "flow.ft21_2_pulses_per_litre = 500\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    Io io(localIoConfigFrom(l));
    // 26 krpm at 2 pulses/rev = 866.7 Hz -> 1154 µs.
    io.hs[0] = spin(1154, 100);
    // FT-21-1 at 1000 pulses/L: 0.52 L/s = 520 Hz -> 1923 µs; FT-21-2
    // (HS5) at 500 pulses/L: 260 Hz -> 3846 µs.
    io.hs[2] = spin(1923, 100);
    io.hs[5] = spin(3846, 100);
    io.fill(150);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
    CHECK(io.snap.status[ch::FT21_1] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::FT21_1], 0.52f, 0.001f);
    CHECK_NEAR(io.snap.value[ch::FT21_2], 0.52f, 0.001f);
    // Built-in: K factor 0 = not fitted.
    CHECK(!localIoConfigFrom(builtInLimits()).hs[2].fitted);
    CHECK(!localIoConfigFrom(builtInLimits()).hs[5].fitted);
}

}  // namespace

TEST_MAIN()
