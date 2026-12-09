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

using namespace helios;
using namespace helios::fw;

namespace {

constexpr uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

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

uint16_t counts(float volts) { return static_cast<uint16_t>(std::lround(volts / 3.3f * 4095.0f)); }

TEST(local_parse_daq) {
    using S = LocalInputs::Source;
    auto p = LocalInputs::parseDaq;
    CHECK(p("CAN 1").source == S::Can && p("CAN 1").index == 0);
    CHECK(p("CAN 2").source == S::Can && p("CAN 2").index == 1);
    CHECK(p("HS2").source == S::Pulse && p("HS2").index == 2);
    CHECK(p("A5").source == S::Adc && p("A5").index == 5);
    CHECK(p("A6").source == S::None);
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
    CHECK(can == 4 && pulse == 6 && adc == 6);
}

TEST(local_vesc_channels) {
    Io io;
    io.fill(0);
    CHECK(io.snap.status[ch::BUS1] == st(ChannelStatus::Stale));  // VESC not heard
    CHECK(io.snap.status[ch::TT38_CAN] == st(ChannelStatus::Stale));
    io.v1.online = true;
    io.v1.inputVoltageV = 44.4f;
    io.v1.tempFetC = 31.5f;
    io.v2.online = true;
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

TEST(local_pulse_speed) {
    Io io;
    io.fill(0);
    CHECK(io.snap.status[ch::ST12_1] == st(ChannelStatus::Ok));  // stopped pump reads 0
    CHECK(io.snap.value[ch::ST12_1] == 0.0f);
    // 26 krpm at 1 pulse/rev = 433.3 Hz -> 2308 µs period.
    io.hs[0] = PulseSample{2308, 100, 500};
    io.hs[3] = PulseSample{2300, 100, 500};  // ST-12-2 on HS3
    io.fill(150);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
    CHECK_NEAR(io.snap.value[ch::ST12_2], 26.09f, 0.05f);
    // No edge for more than 200 ms: stopped.
    io.fill(301);
    CHECK(io.snap.value[ch::ST12_1] == 0.0f);
    // One edge only: no period yet.
    io.hs[1] = PulseSample{0, 300, 1};
    io.fill(301);
    CHECK(io.snap.value[ch::ST19_1] == 0.0f);
    // Flow meter K factor unknown.
    CHECK(io.snap.status[ch::FT21_1] == st(ChannelStatus::NotFitted));
    CHECK(io.snap.status[ch::FT21_2] == st(ChannelStatus::NotFitted));
}

// Rev B pulse map: HS0 ST-12-1, HS1 ST-19-1, HS2 FT-21-1 have pins today;
// HS3..HS5 (the second units) report NotFitted until stage 2 wires them.
TEST(local_unwired_pulse_inputs_are_not_fitted) {
    CHECK(std::strcmp(kChannels[ch::ST12_1].daq, "HS0") == 0);
    CHECK(std::strcmp(kChannels[ch::ST19_1].daq, "HS1") == 0);
    CHECK(std::strcmp(kChannels[ch::FT21_1].daq, "HS2") == 0);
    LocalIoConfig cfg;
    cfg.pulseWired = 0x07;
    Io io(cfg);
    io.hs[3] = PulseSample{2308, 100, 500};
    io.fill(150);
    CHECK(io.snap.status[ch::ST12_1] == st(ChannelStatus::Ok));
    CHECK(io.snap.status[ch::ST12_2] == st(ChannelStatus::NotFitted));
    CHECK(io.snap.status[ch::ST19_2] == st(ChannelStatus::NotFitted));
    CHECK(io.snap.value[ch::ST12_2] == 0.0f);
}

// LP-06 point level sensors on A0..A3: wet below lp06.wet_below_v;
// NotFitted while that is 0 (circuit not drawn).
TEST(local_lp06_point_levels) {
    Io io;
    io.fill(0);
    for (int i = 0; i < 4; ++i) CHECK(io.snap.status[ch::LP06_25 + i] == st(ChannelStatus::NotFitted));
    const char* text = "format = 1\nversion = 1\nlp06.wet_below_v = 1.0\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    Io w(localIoConfigFrom(l));
    w.adc[0] = counts(0.4f);  // 25 %: wet
    w.adc[1] = counts(0.6f);  // 50 %: wet
    w.adc[2] = counts(2.5f);  // 75 %: dry
    w.adc[3] = counts(3.2f);  // 100 %: dry
    w.fill(1);
    CHECK(w.snap.status[ch::LP06_25] == st(ChannelStatus::Ok));
    CHECK(w.snap.value[ch::LP06_25] == 1.0f && w.snap.value[ch::LP06_50] == 1.0f);
    CHECK(w.snap.value[ch::LP06_75] == 0.0f && w.snap.value[ch::LP06_100] == 0.0f);
}

TEST(local_adc_channels) {
    Io io;
    io.adc[4] = counts(1.65f);  // mid travel
    io.adc[5] = counts(3.0f);
    io.fill(0);
    CHECK(io.snap.status[ch::ZT40_1] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::ZT40_1], 0.0f, 0.05f);
    CHECK_NEAR(io.snap.value[ch::ZT40_2], 10.0f, 0.05f);
    io.adc[4] = 0;              // wiper lost
    io.adc[5] = 4095;           // shorted to 3.3 V
    io.fill(1);
    CHECK(io.snap.status[ch::ZT40_1] == st(ChannelStatus::WireBroken));
    CHECK(io.snap.status[ch::ZT40_2] == st(ChannelStatus::Short));
    // TT-37 is not a Teensy ADC channel in Rev B (S5): untouched here.
    CHECK(io.snap.status[ch::TT37_1] == 0);
}

TEST(local_inputs_and_spi_channels_untouched) {
    LocalIoConfig cfg;
    cfg.inputInvert = bit(in::ARM_KEY);
    Io io(cfg);
    io.snap.value[ch::PT04] = 3.7f;                       // set by [sensors]
    io.snap.status[ch::PT04] = st(ChannelStatus::Ok);
    io.inputs = static_cast<uint16_t>(bit(in::SAFE_CHAIN) | 0xFC00);  // junk above bit 9
    io.fill(0);
    CHECK(io.snap.inputs == (bit(in::SAFE_CHAIN) | bit(in::ARM_KEY)));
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

// The limits file sets the pulse and ADC calibrations (local_io.h,
// localIoConfigFrom).
TEST(local_io_calibration_from_the_limits_file) {
    const char* text =
        "format = 1\nversion = 1\n"
        "pump.speed_pulses_per_rev = 2\n"
        "flow.ft21_1_pulses_per_litre = 1000\n"
        "flow.ft21_2_pulses_per_litre = 500\n"
        "tvc.fb1_v_minus10 = 3.0\ntvc.fb1_v_plus10 = 0.3\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    Io io(localIoConfigFrom(l));
    // 26 krpm at 2 pulses/rev = 866.7 Hz -> 1154 µs.
    io.hs[0] = PulseSample{1154, 100, 500};
    // FT-21-1 at 1000 pulses/L: 0.52 L/s = 520 Hz -> 1923 µs; FT-21-2
    // (HS5) at 500 pulses/L: 260 Hz -> 3846 µs.
    io.hs[2] = PulseSample{1923, 100, 500};
    io.hs[5] = PulseSample{3846, 100, 500};
    // ZT-40-1 mirrored feedback: 3.0 V = -10 deg, so 1.65 V = 0 deg.
    io.adc[4] = counts(1.65f);
    io.fill(150);
    CHECK_NEAR(io.snap.value[ch::ST12_1], 26.0f, 0.05f);
    CHECK(io.snap.status[ch::FT21_1] == st(ChannelStatus::Ok));
    CHECK_NEAR(io.snap.value[ch::FT21_1], 0.52f, 0.001f);
    CHECK_NEAR(io.snap.value[ch::FT21_2], 0.52f, 0.001f);
    CHECK_NEAR(io.snap.value[ch::ZT40_1], 0.0f, 0.05f);
    // Built-in: K factor 0 = not fitted.
    CHECK(!localIoConfigFrom(builtInLimits()).hs[2].fitted);
    CHECK(!localIoConfigFrom(builtInLimits()).hs[5].fitted);
}

}  // namespace

TEST_MAIN()
