// Host tests for the SPI sensor drivers and the sensor frontend, run against
// register-level fakes of the chips (fake_chips.h).

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>

#include "ads131m08.h"
#include "crc16.h"
#include "fake_chips.h"
#include "fw_test.h"
#include "helios/limits.h"
#include "helios/sequencer.h"
#include "max31856.h"
#include "max31865.h"
#include "adc_scheduler.h"
#include "sensor_frontend.h"

using namespace helios;
using namespace helios::fw;

namespace {

constexpr double kPi = 3.14159265358979;

// ---- CRC ----------------------------------------------------------------------

TEST(crc16_ccitt_check_value) {
    const char* s = "123456789";
    CHECK(crc16Ccitt(reinterpret_cast<const uint8_t*>(s), 9) == 0x29B1);
}

// ---- ADS131M08 ----------------------------------------------------------------

TEST(ads_begin_writes_mode_clock_gain) {
    fake::Ads131m08 chip;
    fake::Pin drdy;
    Ads131m08 adc(chip, drdy);
    Ads131m08::Config cfg;
    cfg.osr = Ads131m08::Osr512;
    cfg.gainCode[0] = 2;  // x4
    cfg.gainCode[5] = 1;  // x2
    CHECK(adc.begin(cfg) == Ads131m08::Result::Ok);
    CHECK(adc.ready());
    CHECK(chip.reg[Ads131m08::MODE] == 0x1110);        // input CRC on, RESET flag cleared
    CHECK(chip.reg[Ads131m08::CLOCK] == 0xFF0A);       // all channels, OSR 512, high-res
    CHECK(chip.reg[Ads131m08::GAIN1] == 0x0002);
    CHECK(chip.reg[Ads131m08::GAIN2] == 0x0010);
    CHECK(chip.badInputCrc == 0);                      // our input CRC was accepted
}

TEST(ads_reads_signed_samples_and_scales_volts) {
    fake::Ads131m08 chip;
    fake::Pin drdy;
    chip.volts = [](int ch, uint32_t) { return ch == 0 ? 0.5 : ch == 1 ? -0.25 : ch == 7 ? 0.3 : 0.0; };
    Ads131m08 adc(chip, drdy);
    Ads131m08::Config cfg;
    cfg.gainCode[7] = 2;  // x4: full scale ±0.3 V
    CHECK(adc.begin(cfg) == Ads131m08::Result::Ok);
    int32_t raw[8];
    CHECK(adc.readFrame(raw));
    CHECK(raw[1] < 0);
    CHECK_NEAR(adc.volts(raw[0], 0), 0.5f, 1e-6f);
    CHECK_NEAR(adc.volts(raw[1], 1), -0.25f, 1e-6f);
    CHECK_NEAR(adc.volts(raw[7], 7), 0.3f, 1e-6f);
    CHECK(Ads131m08::signExtend24(0x800000) == -8388608);
    CHECK(Ads131m08::signExtend24(0x7FFFFF) == 8388607);
    CHECK(Ads131m08::signExtend24(0xFFFFFF) == -1);
}

TEST(ads_drops_frame_with_bad_crc) {
    fake::Ads131m08 chip;
    fake::Pin drdy;
    Ads131m08 adc(chip, drdy);
    CHECK(adc.begin(Ads131m08::Config{}) == Ads131m08::Result::Ok);
    int32_t raw[8];
    chip.corruptNext = true;
    CHECK(!adc.readFrame(raw));
    CHECK(adc.crcErrors() == 1);
    CHECK(adc.ready());           // one bad frame is not a dead chip
    CHECK(adc.readFrame(raw));
}

TEST(ads_missing_chip_is_reported) {
    fake::Ads131m08 chip;
    chip.present = false;
    fake::Pin drdy;
    Ads131m08 adc(chip, drdy);
    CHECK(adc.begin(Ads131m08::Config{}) == Ads131m08::Result::NoChip);
    CHECK(!adc.ready());
}

TEST(ads_wrong_id_is_reported) {
    fake::Ads131m08 chip;
    chip.reg[0] = 0x2411;  // ADS131M04
    fake::Pin drdy;
    Ads131m08 adc(chip, drdy);
    CHECK(adc.begin(Ads131m08::Config{}) == Ads131m08::Result::WrongId);
}

TEST(ads_notices_unexpected_reset) {
    fake::Ads131m08 chip;
    fake::Pin drdy;
    Ads131m08 adc(chip, drdy);
    CHECK(adc.begin(Ads131m08::Config{}) == Ads131m08::Result::Ok);
    chip.powerOn();  // brown-out: registers back to default
    chip.pendingSet = false;
    int32_t raw[8];
    CHECK(!adc.readFrame(raw));
    CHECK(!adc.ready());
    CHECK(adc.unexpectedResets() == 1);
    CHECK(adc.begin(Ads131m08::Config{}) == Ads131m08::Result::Ok);
}

TEST(ads_dataready_is_active_low) {
    fake::Ads131m08 chip;
    fake::Pin drdy;
    Ads131m08 adc(chip, drdy);
    drdy.level = true;
    CHECK(!adc.dataReady());
    drdy.level = false;
    CHECK(adc.dataReady());
}

// ---- MAX31865 -----------------------------------------------------------------

TEST(rtd_callendar_van_dusen) {
    CHECK_NEAR(Max31865::tempFromOhms(100.0f, 100.0f), 0.0f, 0.01f);
    CHECK_NEAR(Max31865::tempFromOhms(138.506f, 100.0f), 100.0f, 0.02f);  // IEC 60751 table
    CHECK_NEAR(Max31865::tempFromOhms(18.52f, 100.0f), -200.0f, 0.05f);
    CHECK_NEAR(Max31865::tempFromOhms(60.26f, 100.0f), -100.0f, 0.05f);
    for (float t : {-195.0f, -183.0f, -50.0f, 25.0f, 300.0f}) {
        CHECK_NEAR(Max31865::tempFromOhms(Max31865::ohmsFromTemp(t, 1000.0f), 1000.0f), t, 0.001f);
    }
}

TEST(rtd_reads_lox_temperature) {
    fake::Max31865 chip;
    Max31865 rtd(chip);
    CHECK(rtd.begin(Max31865::Config{}));
    CHECK(chip.reg[0] == 0xC1);  // VBIAS, auto, 4-wire... 2/4-wire, 50 Hz
    chip.ohms = Max31865::ohmsFromTemp(-183.0f, 100.0f);
    const Max31865::Reading r = rtd.read();
    CHECK(r.valid);
    CHECK(r.health == Max31865::Health::Ok);
    CHECK_NEAR(r.tempC, -183.0f, 0.1f);  // 15-bit code over 430 Ω: ~0.013 Ω per step
}

TEST(rtd_open_sensor_then_recovers) {
    fake::Max31865 chip;
    Max31865 rtd(chip);
    CHECK(rtd.begin(Max31865::Config{}));
    chip.ohms = 430.0;
    chip.fault = Max31865::kFaultRefinLow;
    Max31865::Reading r = rtd.read();
    CHECK(r.health == Max31865::Health::Open);
    CHECK(chip.fault == 0);  // driver cleared the latched fault
    chip.ohms = 110.0;
    r = rtd.read();
    CHECK(r.health == Max31865::Health::Ok);
}

TEST(rtd_short_and_missing_chip) {
    fake::Max31865 chip;
    Max31865 rtd(chip);
    CHECK(rtd.begin(Max31865::Config{}));
    chip.ohms = 2.0;
    CHECK(rtd.read().health == Max31865::Health::Short);
    chip.present = false;
    CHECK(!rtd.read().valid);
    CHECK(!rtd.ready());
    fake::Max31865 none;
    none.present = false;
    Max31865 rtd2(none);
    CHECK(!rtd2.begin(Max31865::Config{}));
}

// ---- MAX31856 -----------------------------------------------------------------

TEST(tc_decode) {
    CHECK_NEAR(Max31856::decodeTc(0x00, 0x00, 0x20), 0.0078125f, 1e-7f);
    CHECK_NEAR(Max31856::decodeTc(0xFF, 0xFF, 0xE0), -0.0078125f, 1e-7f);
    CHECK_NEAR(Max31856::decodeTc(0x64, 0x00, 0x00), 1600.0f, 1e-3f);   // datasheet table
    CHECK_NEAR(Max31856::decodeTc(0xF0, 0x60, 0x00), -250.0f, 1e-3f);   // datasheet table
    CHECK_NEAR(Max31856::decodeCj(0x19, 0x00), 25.0f, 1e-4f);
    CHECK_NEAR(Max31856::decodeCj(0xEC, 0x00), -20.0f, 1e-4f);
}

TEST(tc_reads_throat_temperature) {
    fake::Max31856 chip;
    Max31856 tc(chip);
    CHECK(tc.begin(Max31856::Config{}));
    CHECK(chip.reg[0] == 0x91);  // auto, open-circuit detect, 50 Hz
    CHECK(chip.reg[1] == 0x03);  // K type
    chip.tempC = 612.5;
    chip.cjC = 31.25;
    const Max31856::Reading r = tc.read();
    CHECK(r.valid);
    CHECK(r.health == Max31856::Health::Ok);
    CHECK_NEAR(r.tempC, 612.5f, 0.01f);
    CHECK_NEAR(r.coldJunctionC, 31.25f, 0.02f);
}

TEST(tc_faults) {
    fake::Max31856 chip;
    Max31856 tc(chip);
    CHECK(tc.begin(Max31856::Config{}));
    chip.sr = Max31856::kOpen;
    CHECK(tc.read().health == Max31856::Health::Open);
    chip.sr = Max31856::kOverUnderV;
    CHECK(tc.read().health == Max31856::Health::Short);
    chip.sr = Max31856::kTcRange;
    CHECK(tc.read().health == Max31856::Health::Fault);
    chip.sr = 0;
    CHECK(tc.read().health == Max31856::Health::Ok);
}

// ---- Frontend -----------------------------------------------------------------

// Channel wired to input `in` of ADS131M08 `chip`, or kNoChannel.
uint8_t channelAt(int chip, int in) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const auto s = SensorFrontend::parseDaq(kChannels[c].daq);
        if (s.source == SensorFrontend::Source::Adc && s.chip == chip && s.input == in) return c;
    }
    return kNoChannel;
}

// ADC input volts that give a healthy mid-scale reading on channel c with the
// built-in conditioning: 12 mA, 2.5 V ratiometric, 0 A, 44.4 V, 25 degC.
double midVolts(uint8_t c) {
    if (c >= kChannelCount) return 0;
    const AnalogCal k = defaultCal(c);
    switch (k.kind) {
        case Conditioning::Loop4to20mA: return 0.012 * k.shuntOhms;
        case Conditioning::Ratiometric: return 2.5 * k.divider;
        case Conditioning::HallOffset: return k.zeroV * k.divider;
        case Conditioning::Divider: return 44.4 * k.divider;
        case Conditioning::Ntc: return 0.5 * k.exciteV * k.divider;
        default: return 0;
    }
}

// Every input of `chip` at mid-scale, except `over` (input -> volts) if set.
std::function<double(int, uint32_t)> midscale(int chip, int overIn = -1, double overV = 0) {
    return [chip, overIn, overV](int in, uint32_t) { return in == overIn ? overV : midVolts(channelAt(chip, in)); };
}

// The whole SPI sensor layer with fake chips, stepped 1 ms at a time.
// stage1: only the chips the v0.8 Teensy has a chip select for (S1..S4,
// R.0..R.5, T.0..T.5).
struct Rig {
    fake::Ads131m08 adcChip[kAdcCount];
    fake::Pin drdy[kAdcCount];
    fake::Max31865 rtdChip[kRtdCount];
    fake::Max31856 tcChip[kTcCount];
    fake::OutPin sync;
    fake::Clock clock;
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]}, {adcChip[2], drdy[2]},
                                {adcChip[3], drdy[3]}, {adcChip[4], drdy[4]}};
    Max31865 rtd[kRtdCount] = {Max31865(rtdChip[0]), Max31865(rtdChip[1]), Max31865(rtdChip[2]), Max31865(rtdChip[3]),
                               Max31865(rtdChip[4]), Max31865(rtdChip[5]), Max31865(rtdChip[6])};
    Max31856 tc[kTcCount] = {Max31856(tcChip[0]), Max31856(tcChip[1]), Max31856(tcChip[2]), Max31856(tcChip[3]),
                             Max31856(tcChip[4]), Max31856(tcChip[5]), Max31856(tcChip[6]), Max31856(tcChip[7])};
    SensorFrontend fe;
    Snapshot snap;
    uint32_t ms = 0;
    bool adcRunning = true;

    static SensorFrontend::Hardware hw(Rig& r, bool stage1) {
        SensorFrontend::Hardware h;
        for (int i = 0; i < (stage1 ? 4 : kAdcCount); ++i) h.adc[i] = &r.adc[i];
        for (int i = 0; i < (stage1 ? 6 : kRtdCount); ++i) h.rtd[i] = &r.rtd[i];
        for (int i = 0; i < (stage1 ? 6 : kTcCount); ++i) h.tc[i] = &r.tc[i];
        h.syncReset = &r.sync;
        h.clock = &r.clock;
        return h;
    }

    explicit Rig(bool stage1 = false) : fe(hw(*this, stage1)) {
        for (int i = 0; i < kAdcCount; ++i) adcChip[i].volts = midscale(i);
        for (auto& c : rtdChip) c.ohms = 110.0;
        for (auto& c : tcChip) c.tempC = 200.0;
        fe.begin(0);
    }

    // One millisecond: DRDY of the slow boards fires twice (2 kSPS), the
    // fast one (S3) eight times (8 kSPS), each followed by a poll.
    void stepMs() {
        ++ms;
        for (int k = 0; k < 8; ++k) {
            for (int i = 0; i < kAdcCount; ++i) {
                const bool fires = i == kFastAdc || (k % 4) == 0;
                drdy[i].level = !(adcRunning && fires);
            }
            fe.poll(ms);
        }
        fe.fill(snap, ms);
    }
    void run(int n) { for (int i = 0; i < n; ++i) stepMs(); }
    uint8_t status(uint8_t c) const { return snap.status[c]; }
};

uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

TEST(frontend_maps_channels_from_daq_text) {
    using S = SensorFrontend::Source;
    auto p = SensorFrontend::parseDaq;
    CHECK(p("S1.2").source == S::Adc && p("S1.2").chip == 0 && p("S1.2").input == 2);
    CHECK(p("S3.6").chip == 2 && p("S3.6").input == 6);
    CHECK(p("S5.3").source == S::Adc && p("S5.3").chip == 4 && p("S5.3").input == 3);
    CHECK(p("R.6").source == S::Rtd && p("R.6").chip == 6);
    CHECK(p("T.7").source == S::Tc && p("T.7").chip == 7);
    CHECK(p("D.1").source == S::NoDriver);
    CHECK(p("L.2").source == S::NoDriver);
    CHECK(p("F.4").source == S::None);  // the Rev A fast board is gone
    CHECK(p("R.7").source == S::None);
    CHECK(p("T.8").source == S::None);
    CHECK(p("S6.0").source == S::None);
    CHECK(p("S1.8").source == S::None);
    CHECK(p("HS0").source == S::None);
    CHECK(p("A3").source == S::None);
    CHECK(p("CAN 1").source == S::None);
    CHECK(p("CALC").source == S::None);

    // Every S/R/T slot in the channel table is used at most once.
    int used[kAdcCount * 8 + kRtdCount + kTcCount] = {};
    int adc = 0, rtd = 0, tc = 0;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const auto s = p(kChannels[c].daq);
        if (s.source == S::Adc) ++used[s.chip * 8 + s.input], ++adc;
        if (s.source == S::Rtd) ++used[kAdcCount * 8 + s.chip], ++rtd;
        if (s.source == S::Tc) ++used[kAdcCount * 8 + kRtdCount + s.chip], ++tc;
    }
    for (int u : used) CHECK(u <= 1);
    CHECK(rtd == kRtdCount && tc == kTcCount);
    CHECK(adc == 8 + 8 + 7 + 8 + 6);  // sensor list Rev B: S1..S5
}

TEST(frontend_configures_and_syncs_all_chips) {
    Rig r;
    CHECK(r.sync.lowPulses == 2);  // hard reset, then SYNC
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.fe.adcReady(i));
    for (int i = 0; i < kRtdCount; ++i) CHECK(r.fe.rtdReady(i));
    for (int i = 0; i < kTcCount; ++i) CHECK(r.fe.tcReady(i));
    CHECK(r.adcChip[0].reg[Ads131m08::CLOCK] == 0xFF12);  // S1: OSR 2048
    CHECK(r.adcChip[2].reg[Ads131m08::CLOCK] == 0xFF0A);  // S3: OSR 512
}

TEST(frontend_fills_engineering_values) {
    Rig r;
    r.adcChip[0].volts = midscale(0, 2, 0.0080 * 56.0);               // PT-04 (S1.2) at 8 mA
    r.rtdChip[3].ohms = Max31865::ohmsFromTemp(-183.0f, 100.0f);    // TT-10-1 (R.3)
    r.tcChip[5].tempC = 650.0;                                      // TT-31-1 (T.5)
    r.run(100);
    CHECK(r.status(ch::PT04) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT04], 2.5f, 0.001f);   // 0..10 bar over 4..20 mA, 56 ohm
    CHECK_NEAR(r.snap.value[ch::PT01], 200.0f, 0.01f);  // 0..400 bar at 12 mA
    CHECK_NEAR(r.snap.value[ch::PT28], 20.0f, 0.01f);   // 0..40 bar at 12 mA
    CHECK_NEAR(r.snap.value[ch::PT03_1], 5.0f, 0.01f);  // ratiometric 2.5 V: mid of 0..10
    CHECK(r.status(ch::TT10_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT10_1], -183.0f, 0.1f);
    CHECK(r.status(ch::TT31_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT31_1], 650.0f, 0.01f);
    CHECK_NEAR(r.snap.value[ch::IT36_1A], 0.0f, 0.05f);  // Hall at its zero
    CHECK_NEAR(r.snap.value[ch::ET36_2B], 44.4f, 0.01f);
    CHECK_NEAR(r.snap.value[ch::TT37_1], 25.0f, 0.05f);  // NTC at R25
    // Channels that are not on SPI are left alone.
    CHECK(r.snap.value[ch::ST12_1] == 0.0f);
    CHECK(r.status(ch::TT38_CAN) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::FT14) == st(ChannelStatus::Ok));
    // D. (AD7606) and L. (ADS1220): no driver before stage 2.
    CHECK(r.status(ch::VT33) == st(ChannelStatus::NotFitted));
    CHECK(r.status(ch::PT28D) == st(ChannelStatus::NotFitted));
    CHECK(r.status(ch::LT06) == st(ChannelStatus::NotFitted));
    CHECK(r.status(ch::WT34) == st(ChannelStatus::NotFitted));
}

// v0.8 PCU: chips without a chip select read NotFitted, never "Ok, 0".
TEST(frontend_chips_without_a_pin_are_not_fitted) {
    Rig r(true);
    r.run(100);
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const char* d = kChannels[c].daq;
        const bool missing = (d[0] == 'S' && d[1] == '5') || std::strcmp(d, "R.6") == 0 ||
                             std::strcmp(d, "T.6") == 0 || std::strcmp(d, "T.7") == 0 || d[0] == 'D' ||
                             d[0] == 'L';
        if (missing) {
            CHECK(r.status(c) == st(ChannelStatus::NotFitted));
            CHECK(r.snap.value[c] == 0.0f);
        }
    }
    CHECK(r.status(ch::TT37_1) == st(ChannelStatus::NotFitted));   // S5
    CHECK(r.status(ch::TT17) == st(ChannelStatus::NotFitted));     // R.6
    CHECK(r.status(ch::TT31_2) == st(ChannelStatus::NotFitted));   // T.6
    CHECK(r.status(ch::TT38_2) == st(ChannelStatus::Ok));          // S4: fitted
    CHECK(r.status(ch::PT29_2) == st(ChannelStatus::Ok));
}

TEST(frontend_loop_broken_and_short) {
    Rig r;
    // S2.2 PT-15 (4-20 mA): open loop, then 22 mA.
    r.adcChip[1].volts = midscale(1, 2, 0.0);
    r.run(10);
    CHECK(r.status(ch::PT15) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::PT07_2) == st(ChannelStatus::Ok));
    r.adcChip[1].volts = midscale(1, 2, 0.022 * 56.0);
    r.run(10);
    CHECK(r.status(ch::PT15) == st(ChannelStatus::Short));
}

// 0.5-4.5 V ratiometric sensors (Rev B), through the 0.25 divider.
TEST(frontend_ratiometric) {
    Rig r;
    // PT-03-1 on S1.1: 0..10 bar over 0.5..4.5 V at the sensor.
    auto at = [&](double sensorV) {
        r.adcChip[0].volts = midscale(0, 1, sensorV * 0.25);
        r.run(5);
    };
    at(0.5);
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT03_1], 0.0f, 0.005f);
    at(4.5);
    CHECK_NEAR(r.snap.value[ch::PT03_1], 10.0f, 0.005f);
    at(1.32);
    CHECK_NEAR(r.snap.value[ch::PT03_1], 2.05f, 0.005f);
    at(0.1);  // supply or signal wire open
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::WireBroken));
    at(4.9);  // signal shorted to the 5 V supply
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Short));
}

// Hall current sensors: LEM HASS 400-S (IT-36) and ACS724 (IT-35).
TEST(frontend_hall_current_sensors) {
    Rig r;
    // IT-36-1A on S3.3: 2.5 V at 0 A, 1.5625 mV/A, divider 0.36.
    r.adcChip[2].volts = [](int in, uint32_t) {
        if (in == 3) return (2.5 + 250.0 * 0.0015625) * 0.36;  // 250 A
        if (in == 2) return (0.5 + 3.2 * 0.2) * 0.25;          // IT-35-1: 3.2 A
        return midVolts(channelAt(2, in));
    };
    r.run(10);
    CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::IT36_1A], 250.0f, 0.2f);
    CHECK(r.status(ch::IT35_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::IT35_1], 3.2f, 0.01f);
    // Sensor unpowered / output open: 0 V.
    r.adcChip[2].volts = midscale(2, 3, 0.0);
    r.run(10);
    CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::IT36_2A) == st(ChannelStatus::Ok));
}

TEST(frontend_battery_divider) {
    Rig r;
    r.adcChip[2].volts = midscale(2, 5, 50.0 * 0.02);  // ET-36-1A on S3.5
    r.run(5);
    CHECK(r.status(ch::ET36_1A) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::ET36_1A], 50.0f, 0.01f);
}

// NTC 10k B3950 with a 10k pull-up to 2.5 V, node through a 0.45 divider.
TEST(frontend_ntc) {
    Rig r;
    auto nodeAt = [](double tC) {
        const double rT = 10000.0 * std::exp(3950.0 * (1.0 / (tC + 273.15) - 1.0 / 298.15));
        return 2.5 * rT / (rT + 10000.0);
    };
    r.adcChip[3].volts = midscale(3, 6, nodeAt(80.0) * 0.45);  // TT-38-2 on S4.6
    r.run(5);
    CHECK(r.status(ch::TT38_2) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT38_2], 80.0f, 0.05f);
    r.adcChip[3].volts = midscale(3, 6, nodeAt(-10.0) * 0.45);
    r.run(5);
    CHECK_NEAR(r.snap.value[ch::TT38_2], -10.0f, 0.05f);
    r.adcChip[3].volts = midscale(3, 6, 2.5 * 0.45);  // thermistor open
    r.run(5);
    CHECK(r.status(ch::TT38_2) == st(ChannelStatus::WireBroken));
    r.adcChip[3].volts = midscale(3, 6, 0.0);  // shorted
    r.run(5);
    CHECK(r.status(ch::TT38_2) == st(ChannelStatus::Short));
}

// Every built-in conditioning stays inside the ADS131M08 +-1.2 V input.
TEST(frontend_full_scale_fits_the_adc) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const AnalogCal k = defaultCal(c);
        double top = 0;
        switch (k.kind) {
            case Conditioning::Loop4to20mA: top = 0.021 * k.shuntOhms; break;
            case Conditioning::Ratiometric: top = 4.75 * k.divider; break;
            case Conditioning::HallOffset: top = (k.zeroV + kChannels[c].max * k.vPerUnit) * k.divider; break;
            case Conditioning::Divider: top = kChannels[c].max * k.divider; break;
            case Conditioning::Ntc: top = k.exciteV * k.divider; break;
            default: break;
        }
        CHECK(top <= 1.2);
        if (top > 1.2) std::printf("    %s: %.3f V\n", kChannels[c].tag, top);
    }
}

// AC RMS conditioning (the D. vibration channels use it from stage 2):
// tested here on an ADS131M08 input.
TEST(frontend_vibration_rms) {
    Rig r;
    AnalogCal acc;
    acc.kind = Conditioning::AccelRms;
    acc.scale = 70.0f / 0.8f;
    r.fe.setCal(ch::PT28, acc);  // S3.0, 8 kSPS
    // 1 kHz sine, 0.4 V peak at 8 kSPS, on a 0.1 V offset.
    r.adcChip[2].volts = [](int in, uint32_t n) {
        if (in != 0) return midVolts(channelAt(2, in));
        return 0.1 + 0.4 * std::sin(2.0 * kPi * 1000.0 * n / 8000.0 + 0.3);
    };
    r.run(30);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Stale));  // first 50 ms window not full yet
    r.run(30);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT28], 70.0f / 0.8f * 0.4f / std::sqrt(2.0f), 0.5f);
}

TEST(frontend_stale_when_adc_stops_and_recovers_after_reset) {
    Rig r;
    r.run(10);
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
    r.adcRunning = false;  // DRDY never comes
    r.run(25);
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Stale));
    CHECK(r.status(ch::TT10_1) == st(ChannelStatus::Ok));  // SPI1 chips unaffected
    r.adcRunning = true;
    r.run(5);
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));

    // S1 browns out: the driver sees the RESET flag, the frontend re-runs
    // begin() within retryPeriodMs and data comes back.
    r.adcChip[0].powerOn();
    r.adcChip[0].pendingSet = false;
    r.run(50);
    CHECK(!r.fe.adcReady(0));
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Stale));
    r.run(1000);
    CHECK(r.fe.adcReady(0));
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
    CHECK(r.adcChip[0].reg[Ads131m08::MODE] == Ads131m08::kModeValue);
}

TEST(frontend_crc_errors_do_not_reach_the_sequencer) {
    Rig r;
    r.run(5);
    for (int k = 0; k < 5; ++k) {
        r.adcChip[2].corruptNext = true;
        r.stepMs();
        CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::Ok));  // other frames this ms were good
    }
    CHECK(r.fe.adcBadFrames(2) >= 5);
    CHECK_NEAR(r.snap.value[ch::PT28], 20.0f, 0.01f);
}

TEST(frontend_rtd_tc_faults) {
    Rig r;
    r.rtdChip[0].ohms = 430.0;
    r.rtdChip[0].fault = Max31865::kFaultRtdinLow;  // TT-02 open
    r.tcChip[2].sr = Max31856::kOverUnderV;         // TT-26-1 shorted to something
    r.tcChip[7].present = false;                    // TT-32 chip gone
    r.run(200);
    CHECK(r.status(ch::TT02) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::TT26_1) == st(ChannelStatus::Short));
    r.run(600);
    CHECK(r.status(ch::TT32) == st(ChannelStatus::Stale));
    CHECK(!r.fe.tcReady(7));
    r.tcChip[7].present = true;
    r.run(1100);
    CHECK(r.fe.tcReady(7));
    CHECK(r.status(ch::TT32) == st(ChannelStatus::Ok));
}

TEST(frontend_not_fitted) {
    Rig r;
    AnalogCal none;
    none.kind = Conditioning::NotFitted;
    r.fe.setCal(ch::PT27, none);
    r.run(5);
    CHECK(r.status(ch::PT27) == st(ChannelStatus::NotFitted));
}

TEST(sequencer_sees_sensor_health_from_spi_layer) {
    Rig r;
    Sequencer seq;
    r.run(100);
    // The stage 2 chips (D., L.) stand in here as healthy.
    auto stage2 = [&] {
        for (uint8_t c = 0; c < kChannelCount; ++c)
            if (SensorFrontend::parseDaq(kChannels[c].daq).source == SensorFrontend::Source::NoDriver)
                r.snap.status[c] = st(ChannelStatus::Ok);
    };
    stage2();
    seq.step(r.ms, r.snap, true);
    CHECK(seq.checks() & check::SensorsOk);

    // LOX tank pressure wire cut: go/no-go turns red and a fault event goes out.
    r.adcChip[0].volts = midscale(0, 2, 0.0);
    r.run(5);
    stage2();
    seq.step(r.ms, r.snap, true);
    CHECK(!(seq.checks() & check::SensorsOk));
    bool sawFault = false;
    Event e;
    while (seq.popEvent(e)) {
        if (e.code == EventCode::SensorFault && e.channel == ch::PT04) sawFault = true;
    }
    CHECK(sawFault);
}

// ---- DMA path: AdcScheduler, S3 as the fast board ---------------------------

// Stands in for the Teensy DMA SPI: start() remembers the transfer,
// complete() moves the bytes through the fake chip and fires the
// "DMA done" interrupt.
struct FakeAsyncBus : AsyncSpiBus {
    fake::Ads131m08* chips = nullptr;
    fake::Pin* drdy = nullptr;
    AdcScheduler* sched = nullptr;
    bool pending = false;
    uint8_t chip = 0;
    const uint8_t* tx = nullptr;
    uint8_t* rx = nullptr;
    size_t n = 0;
    int maxChain = 0;

    void start(uint8_t c, const uint8_t* t, uint8_t* r, size_t len) override {
        CHECK(!pending);  // never two transfers at once
        pending = true;
        chip = c; tx = t; rx = r; n = len;
    }
    bool complete() {
        if (!pending) return false;
        pending = false;
        chips[chip].transfer(tx, rx, n);
        drdy[chip].level = true;  // reading the frame releases DRDY
        sched->onDone();
        return true;
    }
    void spin() override { complete(); }
    bool holdSlow = false;  // leave an S transfer on the bus (finishes late)
    // Let the DMA chain run until the bus is idle; returns frames moved.
    int drain() {
        int k = 0;
        while (!(holdSlow && pending && chip != kFastAdc) && complete()) ++k;
        if (k > maxChain) maxChain = k;
        return k;
    }
};

struct DmaRig {
    fake::Ads131m08 adcChip[kAdcCount];
    fake::Pin drdy[kAdcCount];
    fake::Max31865 rtdChip[kRtdCount];
    fake::Max31856 tcChip[kTcCount];
    fake::OutPin sync;
    fake::Clock clock;
    FakeAsyncBus bus;
    DigitalIn* const drdyPtr[kAdcCount] = {&drdy[0], &drdy[1], &drdy[2], &drdy[3], &drdy[4]};
    AdcScheduler sched{bus, drdyPtr, kFastAdc};
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]}, {adcChip[2], drdy[2]},
                                {adcChip[3], drdy[3]}, {adcChip[4], drdy[4]}};
    Max31865 rtd[kRtdCount] = {Max31865(rtdChip[0]), Max31865(rtdChip[1]), Max31865(rtdChip[2]), Max31865(rtdChip[3]),
                               Max31865(rtdChip[4]), Max31865(rtdChip[5]), Max31865(rtdChip[6])};
    Max31856 tc[kTcCount] = {Max31856(tcChip[0]), Max31856(tcChip[1]), Max31856(tcChip[2]), Max31856(tcChip[3]),
                             Max31856(tcChip[4]), Max31856(tcChip[5]), Max31856(tcChip[6]), Max31856(tcChip[7])};
    SensorFrontend fe;
    Snapshot snap;
    uint32_t ms = 0;
    uint32_t fEdges = 0;
    bool fRunning = true;
    bool sRunning = true;
    bool loopRuns = true;     // false: loop() stalls, nobody drains the ring
    bool sLateCompletion = false;  // S DMA finishes after the next fast edge

    static SensorFrontend::Hardware hw(DmaRig& r) {
        SensorFrontend::Hardware h;
        for (int i = 0; i < kAdcCount; ++i) h.adc[i] = &r.adc[i];
        for (int i = 0; i < kRtdCount; ++i) h.rtd[i] = &r.rtd[i];
        for (int i = 0; i < kTcCount; ++i) h.tc[i] = &r.tc[i];
        h.syncReset = &r.sync;
        h.clock = &r.clock;
        h.scheduler = &r.sched;
        return h;
    }

    explicit DmaRig(bool fPresent = true) : fe(hw(*this)) {
        adcChip[kFastAdc].present = fPresent;
        bus.chips = adcChip;
        bus.drdy = drdy;
        bus.sched = &sched;
        for (int i = 0; i < kAdcCount; ++i) adcChip[i].volts = midscale(i);
        for (auto& c : rtdChip) c.ohms = 110.0;
        for (auto& c : tcChip) c.tempC = 200.0;
        fe.begin(0);
    }

    // One millisecond = 8 conversions of the fast board (8 kSPS). The slow
    // boards convert on every 4th of its edges (2 kSPS, same CLKIN, synced).
    // loop() runs once per edge (8 kHz; the real loop is faster). Without the
    // fast board it reads one slow frame per pass, so 4 boards x 2 kSPS need
    // all eight.
    void stepMs() {
        ++ms;
        for (int k = 0; k < 8; ++k) {
            ++fEdges;
            if (sRunning && fEdges % 4 == 0)
                for (int i = 0; i < kAdcCount; ++i)
                    if (i != kFastAdc) drdy[i].level = false;
            if (fRunning) {
                drdy[kFastAdc].level = false;
                sched.onFastDrdy();
            }
            if (sLateCompletion && bus.pending && bus.chip != kFastAdc) {
                // The S frame started in the last period is still on the bus.
                bus.complete();
            }
            bus.drain();
            if (loopRuns) fe.poll(ms);
        }
        if (loopRuns) fe.fill(snap, ms);
    }
    void run(int n) { for (int i = 0; i < n; ++i) stepMs(); }
    uint8_t status(uint8_t c) const { return snap.status[c]; }
};

TEST(dma_reads_fast_board_and_slow_boards) {
    DmaRig r;
    CHECK(r.sched.running());
    CHECK(r.sched.enabled() == 0x1F);
    CHECK(r.adcChip[kFastAdc].reg[Ads131m08::CLOCK] == 0xFF0A);  // S3: OSR 512 = 8 kSPS
    const uint32_t f0 = r.fe.adcSamples(kFastAdc);
    uint32_t s0[kAdcCount];
    for (int i = 0; i < kAdcCount; ++i) s0[i] = r.fe.adcSamples(i);
    r.run(100);
    CHECK(r.fe.adcSamples(kFastAdc) - f0 == 800);  // every fast conversion read
    CHECK(r.fe.adcSamples(0) - s0[0] == 200);      // and every slow one
    // The others are read one to three fast periods after S1, so the last
    // one of each may land just after the 100 ms.
    for (int i = 1; i < kAdcCount; ++i)
        if (i != kFastAdc) CHECK(r.fe.adcSamples(i) - s0[i] >= 199);
    CHECK(r.bus.maxChain <= 2);              // at most fast + one slow per fast period
    CHECK(r.sched.overruns() == 0);
    CHECK(r.sched.dropped() == 0);
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.fe.adcBadFrames(i) == 0);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT28], 20.0f, 0.01f);  // 0..40 bar(a) at 12 mA
    CHECK_NEAR(r.snap.value[ch::PT04], 5.0f, 0.01f);
    CHECK_NEAR(r.snap.value[ch::TT37_1], 25.0f, 0.05f);  // S5
}

TEST(dma_late_s_frame_delays_fast_but_loses_nothing) {
    DmaRig r;
    r.sLateCompletion = true;
    r.bus.holdSlow = true;
    const uint32_t f0 = r.fe.adcSamples(kFastAdc);
    r.run(20);
    CHECK(r.sched.overruns() > 0);                  // fast edge came while S was on the bus
    CHECK(r.fe.adcSamples(kFastAdc) - f0 == 160);   // ...but every fast frame was still read
    CHECK(r.sched.dropped() == 0);
}

TEST(dma_slow_boards_keep_running_without_the_fast_one) {
    DmaRig r;
    r.fRunning = false;  // S3's DRDY never comes (broken line)
    r.run(10);
    // 2 ms without fast frames: loop() reads the others itself.
    CHECK(r.status(ch::PT04) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Stale));
    uint32_t s0[kAdcCount];
    for (int i = 0; i < kAdcCount; ++i) s0[i] = r.fe.adcSamples(i);
    r.run(10);
    // One slow frame per loop() pass at 8 kHz is just enough for 4 boards at
    // 2 kSPS; the odd conversion is overwritten before it is read (the real
    // loop() is faster). Most are read, and none of them goes stale.
    for (int i = 0; i < kAdcCount; ++i)
        if (i != kFastAdc) CHECK(r.fe.adcSamples(i) - s0[i] >= 16);
    CHECK(r.status(ch::PT29_2) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::TT37_1) == st(ChannelStatus::Ok));
}

TEST(dma_missing_fast_board) {
    DmaRig* r = new DmaRig(false);  // S3 not fitted at power-on; large, so off the stack
    CHECK(!r->fe.adcReady(kFastAdc));
    CHECK(r->sched.enabled() == 0x1B);
    r->run(10);
    CHECK(r->status(ch::PT04) == st(ChannelStatus::Ok));
    CHECK(r->status(ch::PT28) == st(ChannelStatus::Stale));
    CHECK(r->status(ch::PT29_2) == st(ChannelStatus::Ok));  // S4: Pc still has one sensor
    delete r;
}

TEST(dma_ring_overflow_is_counted_and_recovers) {
    DmaRig r;
    r.loopRuns = false;  // loop() blocked for 100 ms: the ring holds less
    r.run(100);
    CHECK(r.sched.dropped() > 0);
    r.loopRuns = true;
    r.run(30);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
}

TEST(dma_fast_board_brownout_recovers) {
    DmaRig r;
    r.run(5);
    r.adcChip[kFastAdc].powerOn();
    r.adcChip[kFastAdc].pendingSet = false;
    r.run(50);
    CHECK(!r.fe.adcReady(kFastAdc));
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Stale));
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));  // slow boards carry on
    r.run(1000);
    CHECK(r.fe.adcReady(kFastAdc));
    CHECK(r.sched.enabled() == 0x1F);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK(r.adcChip[kFastAdc].reg[Ads131m08::CLOCK] == 0xFF0A);
}

TEST(dma_crc_error_dropped) {
    DmaRig r;
    r.run(5);
    r.adcChip[kFastAdc].corruptNext = true;
    r.run(1);
    CHECK(r.fe.adcBadFrames(kFastAdc) == 1);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
}

// range.TAG in the limits file is the span of a 4-20 mA or ratiometric
// transmitter; the conditioning keys set the rest.
TEST(sensor_conditioning_from_the_limits_file) {
    const char* text =
        "format = 1\nversion = 1\n"
        "range.PT-13 = 0 .. 100\n"
        "range.PT-03-1 = 0 .. 16\n"
        "adc.loop_shunt_ohms = 50\n"
        "hall.it36_zero_v = 2.48\n"
        "ntc.beta = 3435\n";
    Limits l;
    const LimitsResult res = parseLimits(text, std::strlen(text), l);
    CHECK(res.ok());
    if (!res.ok()) std::printf("    %s (%s)\n", limitsErrorText(res.error), res.key);
    const AnalogCal pt = defaultCal(ch::PT13, l);
    CHECK(pt.kind == Conditioning::Loop4to20mA && pt.lo == 0.0f && pt.hi == 100.0f && pt.shuntOhms == 50.0f);
    CHECK(defaultCal(ch::PT13).hi == 60.0f && defaultCal(ch::PT13).shuntOhms == 56.0f);  // built-in
    const AnalogCal ra = defaultCal(ch::PT03_1, l);
    CHECK(ra.kind == Conditioning::Ratiometric && ra.hi == 16.0f && ra.divider == 0.25f);
    const AnalogCal it = defaultCal(ch::IT36_1A, l);
    CHECK(it.kind == Conditioning::HallOffset && it.zeroV == 2.48f && it.divider == 0.36f);
    CHECK(defaultCal(ch::IT35_1, l).zeroV == 0.5f);  // ACS724 keys are separate
    CHECK(defaultCal(ch::TT37_1, l).kind == Conditioning::Ntc && defaultCal(ch::TT37_1, l).beta == 3435.0f);
    CHECK(defaultCal(ch::ET36_1A, l).kind == Conditioning::Divider);
    CHECK(defaultCal(ch::VT33, l).kind == Conditioning::AccelRms);
    CHECK(defaultCal(ch::LT06, l).kind == Conditioning::NotFitted);
}

}  // namespace

TEST_MAIN()
