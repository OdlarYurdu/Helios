// Host tests for the SPI sensor drivers and the sensor frontend, run against
// register-level fakes of the chips (fake_chips.h).

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

#include "ad7606.h"
#include "ads1220.h"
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
#include "time_shift.h"
#include "../src/pins.h"  // pure constexpr: its static_asserts are checked here too
#include <vector>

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
    // Unused low bits set: ignored, also for negative values (no round-toward-zero).
    CHECK_NEAR(Max31856::decodeTc(0xFF, 0xFF, 0xFF), -0.0078125f, 1e-7f);
    CHECK_NEAR(Max31856::decodeTc(0x00, 0x00, 0x3F), 0.0078125f, 1e-7f);
    CHECK_NEAR(Max31856::decodeCj(0xFF, 0xFF), -0.015625f, 1e-7f);
    CHECK_NEAR(Max31856::decodeCj(0x19, 0x03), 25.0f, 1e-4f);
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

// ---- ADS1220, AD7606 ------------------------------------------------------------

TEST(ads1220_setup_and_bridge_reading) {
    fake::Clock clock;
    fake::Ads1220 chip;
    chip.clock = &clock;
    Ads1220 lc(chip, clock);
    CHECK(lc.begin());
    CHECK(chip.ignored == 0);  // nothing sent inside the 58 us after RESET
    CHECK(chip.reg[0] == Ads1220::kReg0 && chip.reg[1] == Ads1220::kReg1 && chip.reg[2] == Ads1220::kReg2);
    CHECK(chip.started);
    chip.mvPerV = 1.234;
    const Ads1220::Reading r = lc.read();
    CHECK(r.valid && !r.saturated);
    CHECK_NEAR(r.mvPerV, 1.234f, 0.0005f);
    chip.mvPerV = -0.5;
    CHECK_NEAR(lc.read().mvPerV, -0.5f, 0.0005f);
    chip.mvPerV = 20.0;  // bridge wire open: at full scale
    CHECK(lc.read().saturated);
}

TEST(ads1220_missing_or_reset_chip) {
    fake::Clock clock;
    fake::Ads1220 chip;
    chip.clock = &clock;
    chip.present = false;
    Ads1220 lc(chip, clock);
    CHECK(!lc.begin());
    CHECK(!lc.read().valid);
    chip.present = true;
    CHECK(lc.begin());
    // Brown-out: registers back to default (gain 1); noticed on the next read.
    std::memset(chip.reg, 0, sizeof chip.reg);
    CHECK(!lc.read().valid && !lc.ready());
}

// Stands in for the Teensy SPI0 DMA: the AD7606 frame of conversion n.
struct FakeDynBus : AsyncSpiBus {
    Ad7606* adc = nullptr;
    bool pending = false;
    uint8_t* rx = nullptr;
    uint32_t n = 0;
    std::function<double(int ch, uint32_t n)> volts = [](int, uint32_t) { return 0.0; };
    uint32_t micros() const override { return 0; }
    void start(uint8_t, const uint8_t*, uint8_t* r, size_t len) override {
        CHECK(!pending && len == Ad7606::kFrameBytes);
        pending = true;
        rx = r;
    }
    bool complete() {
        if (!pending) return false;
        for (int c = 0; c < 8; ++c) {
            double code = volts(c, n) / 5.0 * 32768.0;
            if (code > 32767) code = 32767;
            if (code < -32768) code = -32768;
            const uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(std::lround(code)));
            rx[2 * c] = uint8_t(u >> 8);
            rx[2 * c + 1] = uint8_t(u);
        }
        ++n;
        pending = false;
        adc->onDone();
        return true;
    }
    void spin() override { complete(); }
};

TEST(ad7606_frames_through_the_ring) {
    FakeDynBus bus;
    Ad7606 adc(bus);
    bus.adc = &adc;
    bus.volts = [](int c, uint32_t) { return c == 0 ? 2.5 : c == 1 ? -1.25 : 0.0; };
    adc.onBusy();  // not started: ignored
    CHECK(!bus.pending);
    adc.start();
    adc.onBusy();
    adc.onBusy();  // the frame is still on the bus: lost, counted
    CHECK(adc.overruns() == 1);
    bus.complete();
    int16_t raw[8];
    CHECK(adc.pop(raw));
    CHECK_NEAR(Ad7606::volts(raw[0]), 2.5f, 0.001f);
    CHECK_NEAR(Ad7606::volts(raw[1]), -1.25f, 0.001f);
    CHECK(!adc.pop(raw));
    fake::OutPin rst;
    fake::Clock clk;
    Ad7606::reset(rst, clk);
    CHECK(rst.level == false && clk.us >= 25);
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

double ntcNode(double tC, double excite = 5.0, double load = 40000.0) {
    const double r = 10000.0 * std::exp(3950.0 * (1.0 / (tC + 273.15) - 1.0 / 298.15));
    const double reff = load > 0 ? r * load / (r + load) : r;
    return excite * reff / (reff + 10000.0);
}

// ADC input volts that give a healthy mid-scale reading on channel c with the
// built-in conditioning: 12 mA, 2.5 V ratiometric, 0 A, 44.4 V, 25 degC,
// pot at mid travel, LP-06 dry (0.5 V). S3 input 6: +5V_REF through 5:1.
double midVolts(uint8_t c) {
    if (c >= kChannelCount) return 0;
    const AnalogCal k = defaultCal(c);
    switch (k.kind) {
        case Conditioning::Loop4to20mA: return 0.012 * k.shuntOhms;
        case Conditioning::Ratiometric: return 2.5 * k.divider;
        case Conditioning::HallOffset: return k.zeroV * k.divider;
        case Conditioning::HallDiff: return k.zeroV * k.divider;
        case Conditioning::Divider: return 44.4 * k.divider;
        case Conditioning::Ntc: return ntcNode(25.0) * k.divider;
        case Conditioning::Pot: return 2.5 * k.divider;
        case Conditioning::PointLevel: return 0.5 * k.divider;  // LP-06 dry (warm)
        default: return 0;
    }
}

double inputVolts(int chip, int in) {
    if (chip == 2 && in == 6) return 5.0 * 0.2;  // +5V_REF read-back
    return midVolts(channelAt(chip, in));
}

// Every input of `chip` at mid-scale, except `over` (input -> volts) if set.
std::function<double(int, uint32_t)> midscale(int chip, int overIn = -1, double overV = 0) {
    return [chip, overIn, overV](int in, uint32_t) { return in == overIn ? overV : inputVolts(chip, in); };
}

// The dynamic channels at rest: IEPE at 0 V (AC-coupled), ADXL1001 at
// 2.5 V, IEPE bias read-back (D.6, D.7) at 10 V through the ~1/6 divider.
constexpr double kBiasDivider = 0.162;
double dynRest(int in) { return in >= 2 && in <= 5 ? 2.5 : in >= 6 ? 10.0 * kBiasDivider : 0.0; }

// The whole sensor layer with fake chips, stepped 1 ms at a time: the five
// ADCs at 4 kSPS (no scheduler: poll() reads each DRDY), the AD7606 at
// 20 kSPS, the slow chips on their round robin.
struct Rig {
    fake::Ads131m08 adcChip[kAdcCount];
    fake::Pin drdy[kAdcCount];
    fake::Max31865 rtdChip[kRtdCount];
    fake::Max31856 tcChip[kTcCount];
    fake::Ads1220 lcChip[kLcCount];
    fake::OutPin sync;
    fake::Clock clock;
    FakeDynBus dynBus;
    Ad7606 dyn{dynBus};
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]}, {adcChip[2], drdy[2]},
                                {adcChip[3], drdy[3]}, {adcChip[4], drdy[4]}};
    Max31865 rtd[kRtdCount] = {Max31865(rtdChip[0]), Max31865(rtdChip[1]), Max31865(rtdChip[2]), Max31865(rtdChip[3]),
                               Max31865(rtdChip[4]), Max31865(rtdChip[5]), Max31865(rtdChip[6])};
    Max31856 tc[kTcCount] = {Max31856(tcChip[0]), Max31856(tcChip[1]), Max31856(tcChip[2]), Max31856(tcChip[3]),
                             Max31856(tcChip[4]), Max31856(tcChip[5]), Max31856(tcChip[6]), Max31856(tcChip[7])};
    Ads1220 lc[kLcCount] = {Ads1220(lcChip[0], clock), Ads1220(lcChip[1], clock), Ads1220(lcChip[2], clock)};
    SensorFrontend fe;
    Snapshot snap;
    uint32_t ms = 0;
    bool adcRunning = true;
    bool dynRunning = true;

    static SensorFrontend::Hardware hw(Rig& r, bool withDyn) {
        SensorFrontend::Hardware h;
        for (int i = 0; i < kAdcCount; ++i) h.adc[i] = &r.adc[i];
        for (int i = 0; i < kRtdCount; ++i) h.rtd[i] = &r.rtd[i];
        for (int i = 0; i < kTcCount; ++i) h.tc[i] = &r.tc[i];
        for (int i = 0; i < kLcCount; ++i) h.lc[i] = &r.lc[i];
        h.dyn = withDyn ? &r.dyn : nullptr;
        h.syncReset = &r.sync;
        h.clock = &r.clock;
        return h;
    }

    // The fake slow chips have a conversion ready at once: no wait for the first.
    static FrontendConfig noFirstWait() {
        FrontendConfig c;
        c.slowFirstMs = 0;
        return c;
    }

    explicit Rig(bool withDyn = true, uint32_t startMs = 0, const FrontendConfig& cfg = noFirstWait())
        : fe(hw(*this, withDyn), cfg), ms(startMs) {
        clock.us = startMs * 1000u;
        dynBus.adc = &dyn;
        dynBus.volts = [](int in, uint32_t) { return dynRest(in); };
        for (int i = 0; i < kAdcCount; ++i) adcChip[i].volts = midscale(i);
        for (auto& c : rtdChip) c.ohms = 110.0;
        for (auto& c : tcChip) c.tempC = 200.0;
        for (auto& c : lcChip) c.clock = &clock;
        fe.begin(ms);
    }

    void stepMs() {
        ++ms;
        clock.us = ms * 1000;
        for (int k = 0; k < 20; ++k) {
            if (dynRunning) {
                dyn.onBusy();
                dynBus.complete();
            }
            for (int i = 0; i < kAdcCount; ++i) drdy[i].level = !(adcRunning && k % 5 == 0);
            fe.poll(ms);
        }
        fe.fill(snap, ms);
    }
    void run(int n) { for (int i = 0; i < n; ++i) stepMs(); }
    uint8_t status(uint8_t c) const { return snap.status[c]; }
    // Every slow chip read at least once more.
    void slowRound() { run(80); }
};

uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

// The Teensy pin map (wiring Rev B.4): every pin used once, CONVST on a pin
// with a hardware PWM. Rev B.3 had CONVST on pin 30, which has no PWM: the
// AD7606 would never have converted, and nothing but the bench showed it.
TEST(pin_map_is_unique_and_convst_has_a_pwm) {
    namespace p = helios::pins;
    std::vector<uint8_t> used = {0, 1,                 // CAN2, reserved
                                 11, 12, 13,           // SPI0 MOSI (n.c.), MISO, SCK
                                 26, 27, 39,           // SPI1 MOSI1, SCK1, MISO1
                                 p::kCsEnS, p::kCsEnT, p::kAdcSync, p::kDrdyS, p::kDrdyS2,
                                 p::kFastCs, p::kFastBusy, p::kFastConvst, p::kFastReset,
                                 p::kI2cSda, p::kI2cScl, p::kDioInt, p::kDoEn, p::kWatchdogKick,
                                 p::kCan1Tx, p::kCan1Rx, p::kMon24V, p::kMon5V};
    for (uint8_t x : p::kCsAddr) used.push_back(x);
    for (uint8_t x : p::kServoPwm) used.push_back(x);
    for (uint8_t x : p::kPulseIn) used.push_back(x);
    for (uint8_t x : p::kNtcIn) used.push_back(x);
    std::vector<int> count(64, 0);
    for (uint8_t x : used) {
        CHECK(x <= 41);  // Teensy 4.1 pins on the A5 carrier
        ++count[x];
    }
    for (int i = 0; i < 64; ++i) CHECK(count[i] <= 1);
    CHECK(used.size() == 42u);  // 0..41 all taken: no free pin, as ELEC-002 sec. 6.3 says
    CHECK(p::kFastConvst == 28 && p::isPwmPin(p::kFastConvst));
    CHECK(!p::isPwmPin(30) && p::kCsAddr[0] == 30);
}

TEST(frontend_maps_channels_from_daq_text) {
    using S = SensorFrontend::Source;
    auto p = SensorFrontend::parseDaq;
    CHECK(p("S1.2").source == S::Adc && p("S1.2").chip == 0 && p("S1.2").input == 2);
    CHECK(p("S3.6").chip == 2 && p("S3.6").input == 6);
    CHECK(p("S5.3").source == S::Adc && p("S5.3").chip == 4 && p("S5.3").input == 3);
    CHECK(p("R.6").source == S::Rtd && p("R.6").chip == 6);
    CHECK(p("T.7").source == S::Tc && p("T.7").chip == 7);
    CHECK(p("D.1").source == S::Dyn && p("D.1").input == 1);
    CHECK(p("L.2").source == S::Lc && p("L.2").chip == 2);
    CHECK(p("L.3").source == S::None);
    CHECK(p("F.4").source == S::None);  // the Rev A fast board is gone
    CHECK(p("R.7").source == S::None);
    CHECK(p("T.8").source == S::None);
    CHECK(p("S6.0").source == S::None);
    CHECK(p("S1.8").source == S::None);
    CHECK(p("HS0").source == S::None);
    CHECK(p("A3").source == S::None);
    CHECK(p("CAN 1").source == S::None);
    CHECK(p("CALC").source == S::None);

    // Every slot in the channel table is used at most once.
    int used[kAdcCount * 8 + kRtdCount + kTcCount + kLcCount + kDynCount] = {};
    int adc = 0, rtd = 0, tc = 0, lc = 0, dyn = 0;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const auto s = p(kChannels[c].daq);
        if (s.source == S::Adc) ++used[s.chip * 8 + s.input], ++adc;
        if (s.source == S::Rtd) ++used[kAdcCount * 8 + s.chip], ++rtd;
        if (s.source == S::Tc) ++used[kAdcCount * 8 + kRtdCount + s.chip], ++tc;
        if (s.source == S::Lc) ++used[kAdcCount * 8 + kRtdCount + kTcCount + s.chip], ++lc;
        if (s.source == S::Dyn) ++used[kAdcCount * 8 + kRtdCount + kTcCount + kLcCount + s.input], ++dyn;
    }
    for (int u : used) CHECK(u <= 1);
    CHECK(rtd == kRtdCount && tc == kTcCount && lc == kLcCount && dyn == 6);
    CHECK(adc == 8 + 8 + 7 + 8 + 8);  // wiring Rev B.4: S3 input 6 is +5V_REF
    CHECK(channelAt(2, 6) == kNoChannel);
}

TEST(frontend_configures_and_syncs_all_chips) {
    Rig r;
    CHECK(r.sync.lowPulses == 2);  // hard reset, then SYNC
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.fe.adcReady(i));
    for (int i = 0; i < kRtdCount; ++i) CHECK(r.fe.rtdReady(i));
    for (int i = 0; i < kTcCount; ++i) CHECK(r.fe.tcReady(i));
    for (int i = 0; i < kLcCount; ++i) CHECK(r.fe.lcReady(i));
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.adcChip[i].reg[Ads131m08::CLOCK] == 0xFF0E);  // OSR 1024: 4 kSPS
    // 3-wire RTDs: R.0 TT-02, R.2 TT-08, R.6 TT-17 (config bit 0x10).
    for (int i = 0; i < kRtdCount; ++i) CHECK(((r.rtdChip[i].reg[0] & 0x10) != 0) == (i == 0 || i == 2 || i == 6));
}

TEST(frontend_fills_engineering_values) {
    Rig r;
    r.adcChip[0].volts = midscale(0, 1, 0.0080 * 56.0);               // PT-04 (S1.1) at 8 mA
    r.rtdChip[3].ohms = Max31865::ohmsFromTemp(-183.0f, 100.0f);    // TT-10-1 (R.3)
    r.tcChip[5].tempC = 650.0;                                      // TT-31-1 (T.5)
    r.run(100);
    CHECK(r.fe.refValid());
    CHECK_NEAR(r.fe.refVolts(), 5.0f, 0.001f);
    CHECK(r.status(ch::PT04) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT04], 2.5f, 0.001f);   // 0..10 bar over 4..20 mA, 56 ohm
    CHECK_NEAR(r.snap.value[ch::PT01], 200.0f, 0.01f);  // 0..400 bar at 12 mA
    CHECK_NEAR(r.snap.value[ch::PT28], 20.0f, 0.01f);   // 0..40 bar at 12 mA
    CHECK_NEAR(r.snap.value[ch::PT03_1], 5.0f, 0.01f);  // ratiometric 2.5 V: mid of 0..10
    CHECK(r.status(ch::TT10_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT10_1], -183.0f, 0.1f);
    CHECK(r.status(ch::TT31_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT31_1], 650.0f, 0.01f);
    CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::IT36_1A], 0.0f, 0.05f);  // 0 A reads 0 A, healthy
    CHECK_NEAR(r.snap.value[ch::ET36_2B], 44.4f, 0.01f);
    CHECK_NEAR(r.snap.value[ch::TT38_2], 25.0f, 0.05f);  // NTC at R25, 40k load
    CHECK_NEAR(r.snap.value[ch::ZT40_1], 0.0f, 0.01f);   // pot at mid travel
    CHECK(r.status(ch::ZT40_2) == st(ChannelStatus::Ok));
    // Dynamic channels at rest.
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::VT12_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::VT12_1], 0.0f, 0.01f);
    // Load cells: built in, the tank levels are not calibrated; thrust is.
    CHECK(r.status(ch::LT06) == st(ChannelStatus::NotFitted));
    CHECK(r.status(ch::WT34) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::WT34], 0.0f, 0.001f);
    // LP-06 built in: threshold set (PLACEHOLDER) -> readings.
    CHECK(r.status(ch::LP06_25) == st(ChannelStatus::Ok) && r.snap.value[ch::LP06_25] == 0.0f);
    // Channels that are not on SPI are left alone.
    CHECK(r.snap.value[ch::ST12_1] == 0.0f);
    CHECK(r.status(ch::TT37_1) == st(ChannelStatus::Ok));  // Teensy ADC: local_io
    CHECK(r.status(ch::TT38_CAN) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::FT14) == st(ChannelStatus::Ok));
}

// Until its first conversion a slow chip answers 0 with no error: 0 °C on a
// chamber wall, 0 kN on the load cell, as "Ok". It is not read before that.
TEST(frontend_slow_chips_wait_for_the_first_conversion) {
    Rig r(true, 0xFFFFFF80u, FrontendConfig{});  // millis() wraps in the wait
    for (auto& c : r.tcChip) c.tempC = 0.0;      // the empty data register
    r.run(150);
    CHECK(r.status(ch::TT31_1) != st(ChannelStatus::Ok));
    CHECK(r.status(ch::WT34) != st(ChannelStatus::Ok));
    CHECK(r.status(ch::TT05) != st(ChannelStatus::Ok));
    for (auto& c : r.tcChip) c.tempC = 650.0;    // first conversion done (< 190 ms)
    r.run(200);
    CHECK(r.status(ch::TT31_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT31_1], 650.0f, 0.01f);
    CHECK(r.status(ch::WT34) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::TT05) == st(ChannelStatus::Ok));
    // The same after a chip lost its supply for a moment and is set up again.
    for (auto& c : r.tcChip) c.present = false;
    r.run(600);
    CHECK(r.status(ch::TT31_1) == st(ChannelStatus::Stale));
    for (auto& c : r.tcChip) {
        c.present = true;
        c.tempC = 0.0;
        std::memset(c.reg, 0, 2);
    }
    while (!r.tc[5].ready()) r.run(1);
    r.run(150);
    CHECK(r.status(ch::TT31_1) == st(ChannelStatus::Stale));
    for (auto& c : r.tcChip) c.tempC = 650.0;
    r.run(200);
    CHECK(r.status(ch::TT31_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT31_1], 650.0f, 0.01f);
}

// The first two ADS131M08 results after a SYNC are not settled (sinc3) and are
// sent all the same: they must not reach a channel.
TEST(frontend_drops_unsettled_samples_after_a_sync) {
    Rig r(false);
    r.adcChip[0].volts = midscale(0, 1, 0.020 * 56.0);  // PT-04 at full scale: unsettled
    r.drdy[0].level = false;
    r.fe.poll(1);
    r.fe.poll(1);
    r.adcChip[0].volts = midscale(0, 1, 0.0080 * 56.0);  // settled: 2.5 bar
    r.fe.poll(1);
    r.fe.fill(r.snap, 1);
    CHECK_NEAR(r.snap.value[ch::PT04], 2.5f, 0.001f);
}

TEST(frontend_missing_chips_are_not_fitted) {
    Rig r(false);  // no AD7606
    r.run(100);
    for (uint8_t c = 0; c < kChannelCount; ++c)
        if (kChannels[c].daq[0] == 'D') CHECK(r.status(c) == st(ChannelStatus::NotFitted) && r.snap.value[c] == 0.0f);
    CHECK(r.status(ch::PT29_2) == st(ChannelStatus::Ok));
}

TEST(frontend_loop_broken_and_short) {
    Rig r;
    // S1.4 PT-15 (4-20 mA): open loop, then 22 mA.
    r.adcChip[0].volts = midscale(0, 4, 0.0);
    r.run(10);
    CHECK(r.status(ch::PT15) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::PT07_1) == st(ChannelStatus::Ok));
    r.adcChip[0].volts = midscale(0, 4, 0.022 * 56.0);
    r.run(10);
    CHECK(r.status(ch::PT15) == st(ChannelStatus::Short));
}

// 0.5-4.5 V ratiometric sensors, through the 4:1 divider, divided by the
// +5V_REF read-back.
TEST(frontend_ratiometric) {
    Rig r;
    // PT-03-1 on S1.6: 0..10 bar over 0.5..4.5 V at the sensor.
    auto at = [&](double sensorV) {
        r.adcChip[0].volts = midscale(0, 6, sensorV * 0.25);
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

// +5V_REF 2 % low: a ratiometric sensor's output drops with it, the reading
// does not. A read-back that answers but is outside +-5 %: the supply itself
// is wrong, so what hangs on it is not healthy (it used to read "Ok" with a
// wrong value). No read-back at all: the nominal 5 V.
TEST(frontend_ratiometric_follows_the_reference) {
    Rig r;
    r.adcChip[2].volts = midscale(2, 6, 4.9 * 0.2);
    r.adcChip[0].volts = midscale(0, 6, 2.5 * 0.98 * 0.25);  // 50 % of a 4.9 V supply
    r.run(5);
    CHECK(r.fe.refValid());
    CHECK_NEAR(r.snap.value[ch::PT03_1], 5.0f, 0.005f);
    for (double ref : {4.0, 4.7, 5.3}) {
        r.adcChip[2].volts = midscale(2, 6, ref * 0.2);
        r.adcChip[0].volts = midscale(0, 6, 2.5 * 0.25);
        r.run(5);
        CHECK(!r.fe.refValid());
        CHECK(r.fe.refBad());
        CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Stale));
        CHECK(r.status(ch::PT15) == st(ChannelStatus::Ok));    // 4-20 mA: does not use +5V_REF
        CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::Ok));  // Hall: its own zero
        r.adcChip[0].volts = midscale(0, 6, 0.1 * 0.25);
        r.run(5);
        CHECK(r.status(ch::PT03_1) == st(ChannelStatus::WireBroken));  // the more exact report stays
    }
    r.adcChip[0].volts = midscale(0, 6, 2.5 * 0.25);
    r.adcChip[2].volts = midscale(2, 6, 0.0);  // read-back wire open: nominal 5 V used
    r.run(5);
    CHECK(!r.fe.refValid() && !r.fe.refBad());
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT03_1], 5.0f, 0.005f);
    r.adcChip[2].volts = midscale(2);  // good again
    r.run(5);
    CHECK(r.fe.refValid());
    r.adcChip[2].present = false;  // S3 gone: nominal too
    r.run(30);
    CHECK(!r.fe.refValid() && !r.fe.refBad());
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
}

// The ADC master clock stops (one oscillator, Y1, feeds all five chips): they
// still answer on SPI, CRC good, with the last samples. Every channel must go
// stale within adcStaleMs and come back with the clock.
TEST(frontend_adc_clock_lost_goes_stale) {
    Rig r;
    r.run(20);
    CHECK(r.status(ch::PT15) == st(ChannelStatus::Ok));
    for (auto& c : r.adcChip) c.clockStopped = true;
    r.run(30);
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        if (SensorFrontend::parseDaq(kChannels[c].daq).source != SensorFrontend::Source::Adc) continue;
        CHECK(r.status(c) == st(ChannelStatus::Stale) || r.status(c) == st(ChannelStatus::NotFitted));
    }
    CHECK(r.adc[0].staleFrames() > 0);
    CHECK(r.adc[0].crcErrors() == 0);
    for (auto& c : r.adcChip) c.clockStopped = false;
    r.run(30);
    CHECK(r.status(ch::PT15) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
}

// Hall current sensors: LEM HASS 400-S (IT-36, differential) and ACS724 (IT-35).
TEST(frontend_hall_current_sensors) {
    Rig r;
    // IT-36-1A on S4.0: (OUT - REF) / 2 = 1.5625 mV/A / 2.
    r.adcChip[3].volts = midscale(3, 0, 250.0 * 0.0015625 * 0.5);
    r.adcChip[2].volts = midscale(2, 3, (0.5 + 3.2 * 0.2) * 0.25);  // IT-35-1 (S3.3): 3.2 A
    r.run(10);
    CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::IT36_1A], 250.0f, 0.2f);
    CHECK(r.status(ch::IT35_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::IT35_1], 3.2f, 0.01f);
    // OUT wire broken: that leg at 0 V, the difference -1.25 V: full scale.
    r.adcChip[3].volts = midscale(3, 0, -1.25);
    r.run(10);
    CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::IT36_2A) == st(ChannelStatus::Ok));
    r.adcChip[3].volts = midscale(3, 0, 1.25);  // REF wire broken
    r.run(10);
    CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::WireBroken));
    // ACS724 output open: 0 V.
    r.adcChip[2].volts = midscale(2, 3, 0.0);
    r.run(10);
    CHECK(r.status(ch::IT35_1) == st(ChannelStatus::WireBroken));
}

TEST(frontend_battery_voltage) {
    Rig r;
    r.adcChip[3].volts = midscale(3, 1, 50.0 * 0.02);  // ET-36-1A on S4.1
    r.run(5);
    CHECK(r.status(ch::ET36_1A) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::ET36_1A], 50.0f, 0.01f);
    r.adcChip[3].volts = midscale(3, 1, 36.0 * 0.02);  // empty 12S pack (3.0 V a cell): still healthy
    r.run(5);
    CHECK(r.status(ch::ET36_1A) == st(ChannelStatus::Ok));
    r.adcChip[3].volts = midscale(3, 1, 0.0);  // live zero: wire broken, pack unplugged or fuse blown
    r.run(5);
    CHECK(r.status(ch::ET36_1A) == st(ChannelStatus::WireBroken));
    r.adcChip[3].volts = midscale(3, 1, 29.0 * 0.02);  // under batt.broken_below_v (30 V)
    r.run(5);
    CHECK(r.status(ch::ET36_1A) == st(ChannelStatus::WireBroken));
    r.adcChip[3].volts = midscale(3, 1, -1.0);  // AMC1311B lost its high-side supply
    r.run(5);
    CHECK(r.status(ch::ET36_1A) == st(ChannelStatus::WireBroken));
}

// NTC 10k B3950, 10k pull-up to +5V_REF, 40k divider load, 4:1 to the ADC.
TEST(frontend_ntc) {
    Rig r;
    r.adcChip[4].volts = midscale(4, 0, ntcNode(80.0) * 0.25);  // TT-38-1 on S5.0
    r.run(5);
    CHECK(r.status(ch::TT38_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT38_1], 80.0f, 0.05f);
    r.adcChip[4].volts = midscale(4, 0, ntcNode(-20.0) * 0.25);
    r.run(5);
    CHECK(r.status(ch::TT38_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT38_1], -20.0f, 0.1f);
    r.adcChip[4].volts = midscale(4, 0, 5.0 * 40.0 / 50.0 * 0.25);  // thermistor open: only the divider
    r.run(5);
    CHECK(r.status(ch::TT38_1) == st(ChannelStatus::WireBroken));
    r.adcChip[4].volts = midscale(4, 0, 0.0);  // shorted
    r.run(5);
    CHECK(r.status(ch::TT38_1) == st(ChannelStatus::Short));
}

// ZT-40 servo feedback pot: 0.5 V = -10 deg, 4.5 V = +10 deg (built in).
TEST(frontend_tvc_feedback_pot) {
    Rig r;
    r.adcChip[2].volts = midscale(2, 7, 4.5 * 0.25);  // ZT-40-1 on S3.7
    r.adcChip[4].volts = midscale(4, 7, 1.5 * 0.25);  // ZT-40-2 on S5.7
    r.run(5);
    CHECK_NEAR(r.snap.value[ch::ZT40_1], 10.0f, 0.01f);
    CHECK_NEAR(r.snap.value[ch::ZT40_2], -5.0f, 0.01f);
    r.adcChip[2].volts = midscale(2, 7, 0.0);  // wiper open
    r.adcChip[4].volts = midscale(4, 7, 1.25);  // wiper on +5 V
    r.run(5);
    CHECK(r.status(ch::ZT40_1) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::ZT40_2) == st(ChannelStatus::Short));
}

// LP-06 diodes on 100 uA: cold (wet) reads a higher forward voltage.
TEST(frontend_lp06_point_levels) {
    Rig r;
    r.adcChip[4].volts = [](int in, uint32_t) {
        if (in == 3) return 0.95 * 0.25;  // 25 %: in LOX
        if (in == 4) return 0.90 * 0.25;  // 50 %: in LOX
        if (in == 5) return 0.55 * 0.25;  // 75 %: in gas
        if (in == 6) return 1.25;         // 100 %: diode open, source at its rail
        return inputVolts(4, in);
    };
    r.run(5);
    CHECK(r.status(ch::LP06_25) == st(ChannelStatus::Ok) && r.snap.value[ch::LP06_25] == 1.0f);
    CHECK(r.snap.value[ch::LP06_50] == 1.0f);
    CHECK(r.status(ch::LP06_75) == st(ChannelStatus::Ok) && r.snap.value[ch::LP06_75] == 0.0f);
    CHECK(r.status(ch::LP06_100) == st(ChannelStatus::WireBroken));
    // Threshold 0: not fitted.
    AnalogCal none = r.fe.cal(ch::LP06_25);
    none.kind = Conditioning::NotFitted;
    r.fe.setCal(ch::LP06_25, none);
    r.run(2);
    CHECK(r.status(ch::LP06_25) == st(ChannelStatus::NotFitted));
}

// Every built-in conditioning keeps its working range inside the ADS131M08
// +-1.2 V input.
TEST(frontend_full_scale_fits_the_adc) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        if (SensorFrontend::parseDaq(kChannels[c].daq).source != SensorFrontend::Source::Adc) continue;
        const AnalogCal k = defaultCal(c);
        double top = 0;
        switch (k.kind) {
            case Conditioning::Loop4to20mA: top = 0.021 * k.shuntOhms; break;
            case Conditioning::Ratiometric: top = 4.75 * k.divider; break;
            case Conditioning::HallOffset:
            case Conditioning::HallDiff: top = (k.zeroV + kChannels[c].max * k.vPerUnit) * k.divider; break;
            case Conditioning::Divider: top = kChannels[c].max * k.divider; break;
            case Conditioning::Ntc: top = ntcNode(kChannels[c].min) * k.divider; break;
            case Conditioning::Pot: top = k.v1 > k.v0 ? k.v1 * k.divider : k.v0 * k.divider; break;
            case Conditioning::PointLevel: top = 1.2 * k.divider; break;
            default: break;
        }
        CHECK(top <= 1.19);
        if (top > 1.19) std::printf("    %s: %.3f V\n", kChannels[c].tag, top);
    }
    CHECK(5.0 * FrontendConfig{}.refDivider <= 1.19);  // the +5V_REF read-back too
}

// Dynamic channels on the AD7606: RMS over 50 ms windows.
TEST(frontend_dynamic_rms) {
    Rig r;
    // VT-33 (D.1, 10 mV/g): 2 kHz sine 0.5 V peak = 35.4 g rms. PT-28D (D.0,
    // 72.52 mV/bar): 0.1 V peak. VT-12-1 (D.2, ADXL1001 20 mV/g on 2.5 V):
    // 0.2 V peak = 7.07 g rms.
    r.dynBus.volts = [](int in, uint32_t n) {
        const double s = std::sin(2.0 * kPi * 2000.0 * n / 20000.0 + 0.3);
        if (in == 1) return 0.5 * s;
        if (in == 0) return 0.1 * s;
        if (in == 2) return 2.5 + 0.2 * s;
        return dynRest(in);
    };
    r.run(110);
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::VT33], 35.36f, 0.2f);
    CHECK_NEAR(r.snap.value[ch::PT28D], 0.1f / std::sqrt(2.0f) * 1000.0f / 72.52f, 0.02f);
    CHECK_NEAR(r.snap.value[ch::VT12_1], 7.07f, 0.05f);
    // ADXL1001 without supply: 0 V DC. IEPE clipping at the +-5 V range.
    r.dynBus.volts = [](int in, uint32_t n) {
        if (in == 2) return 0.0;
        if (in == 1) return 6.0 * std::sin(2.0 * kPi * 1000.0 * n / 20000.0);
        return dynRest(in);
    };
    r.run(110);
    CHECK(r.status(ch::VT12_1) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Short));
    // AD7606 stops (BUSY line broken): stale within adcStaleMs.
    r.dynRunning = false;
    r.run(25);
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Stale));
}

// The 50 ms RMS window slides in 10 ms steps: a burst on VT-33 (abort
// channel, 20 ms hold) shows within one step, not only when a fixed 50 ms
// block ends; after a whole window it reads its full RMS.
TEST(frontend_dynamic_rms_slides_in_10_ms_steps) {
    Rig r;
    r.run(110);
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
    CHECK(r.snap.value[ch::VT33] < 1.0f);
    r.dynBus.volts = [](int in, uint32_t n) {
        if (in == 1) return 0.5 * std::sin(2.0 * kPi * 2000.0 * n / 20000.0);  // 35.4 g rms
        return dynRest(in);
    };
    r.run(12);  // at least one whole 10 ms block of the burst
    CHECK(r.snap.value[ch::VT33] > 15.0f);  // >= 35.4 x sqrt(1/5)
    r.run(50);
    CHECK_NEAR(r.snap.value[ch::VT33], 35.36f, 0.3f);
}

// IEPE bias read-back (wiring Rev B.3): PT-28D bias on D.6, VT-33 on D.7.
// The IEPE output is AC-coupled: a cut cable reads 0 rms like a quiet
// sensor, only the bias tells them apart.
TEST(frontend_iepe_bias_read_back) {
    Rig r;
    r.run(60);
    float v = 0;
    CHECK(r.fe.iepeBiasVolts(ch::PT28D, v));
    CHECK_NEAR(v, 10.0f, 0.01f);
    CHECK(r.status(ch::PT28D) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
    CHECK(!r.fe.iepeBiasVolts(ch::VT12_1, v));  // ADXL1001: no bias input
    // PT-28D cable cut: the 4 mA source rises to its compliance (~22.5 V).
    // VT-33 shorted: 0 V. Both still read 0 rms.
    r.dynBus.volts = [](int in, uint32_t) {
        if (in == 6) return 22.5 * kBiasDivider;
        if (in == 7) return 0.0;
        return dynRest(in);
    };
    r.run(110);  // one whole 50 ms window after the change
    CHECK(r.fe.iepeBiasVolts(ch::VT33, v) && v < 0.01f);
    CHECK(r.status(ch::PT28D) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Short));
    CHECK(r.status(ch::VT12_1) == st(ChannelStatus::Ok));  // the other inputs are not touched
    // Just inside the window (3 .. 20 V): healthy again.
    r.dynBus.volts = [](int in, uint32_t) {
        if (in == 6) return 19.5 * kBiasDivider;
        if (in == 7) return 3.5 * kBiasDivider;
        return dynRest(in);
    };
    r.run(110);  // one whole 50 ms window after the change
    CHECK(r.status(ch::PT28D) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
    // Thresholds and the measured divider come from the limits file; 0 = off.
    const char* text =
        "format = 1\nversion = 1\n"
        "dyn.iepe_bias_divider = 0.170\ndyn.iepe_short_below_v = 0\ndyn.iepe_open_above_v = 0\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    for (uint8_t c : {ch::PT28D, ch::VT33}) r.fe.setCal(c, defaultCal(c, l));
    r.dynBus.volts = [](int in, uint32_t) {
        if (in == 6) return 23.0 * 0.170;
        if (in == 7) return 0.0;
        return dynRest(in);
    };
    r.run(110);  // one whole 50 ms window after the change
    CHECK(r.fe.iepeBiasVolts(ch::PT28D, v));
    CHECK_NEAR(v, 23.0f, 0.02f);
    CHECK(r.status(ch::PT28D) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
}

TEST(frontend_load_cells) {
    const char* text =
        "format = 1\nversion = 1\n"
        "loadcell.lt06_empty_mvv = 0.40\nloadcell.lt06_full_mvv = 0.70\n"
        "loadcell.wt34_zero_mvv = 0.01\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    Rig r;
    for (uint8_t c : {ch::LT06, ch::LT09, ch::WT34}) r.fe.setCal(c, defaultCal(c, l));
    r.lcChip[0].mvPerV = 0.61;   // LT-06: 70 %
    r.lcChip[2].mvPerV = 1.01;   // WT-34: 1 mV/V above zero = 2.45 kN
    r.slowRound();
    CHECK(r.status(ch::LT06) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::LT06], 70.0f, 0.1f);
    CHECK(r.status(ch::LT09) == st(ChannelStatus::NotFitted));  // not calibrated
    CHECK_NEAR(r.snap.value[ch::WT34], 2.4517f, 0.002f);
    r.lcChip[0].mvPerV = 30.0;  // bridge wire open
    r.slowRound();
    CHECK(r.status(ch::LT06) == st(ChannelStatus::WireBroken));
    r.lcChip[2].present = false;  // chip gone: stale, then retried
    r.run(600);
    CHECK(r.status(ch::WT34) == st(ChannelStatus::Stale));
}

TEST(frontend_stale_when_adc_stops_and_recovers_after_reset) {
    Rig r;
    r.run(10);
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Ok));
    r.adcRunning = false;  // DRDY never comes
    r.run(25);
    CHECK(r.status(ch::PT03_1) == st(ChannelStatus::Stale));
    CHECK(r.status(ch::TT10_1) == st(ChannelStatus::Ok));  // slow chips unaffected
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
        r.adcChip[3].corruptNext = true;
        r.stepMs();
        CHECK(r.status(ch::IT36_1A) == st(ChannelStatus::Ok));  // other frames this ms were good
    }
    CHECK(r.fe.adcBadFrames(3) >= 5);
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
    // Channels filled by other layers (Teensy ADC, pulses, CAN) and the
    // uncalibrated tank levels stand in here as healthy.
    auto others = [&] {
        for (uint8_t c = 0; c < kChannelCount; ++c)
            if (r.snap.status[c] == st(ChannelStatus::NotFitted)) r.snap.status[c] = st(ChannelStatus::Ok);
    };
    others();
    seq.step(r.ms, r.snap, true);
    CHECK(seq.checks() & check::SensorsOk);

    // LOX tank pressure wire cut: go/no-go turns red and a fault event goes out.
    r.adcChip[0].volts = midscale(0, 1, 0.0);
    r.run(5);
    others();
    seq.step(r.ms, r.snap, true);
    CHECK(!(seq.checks() & check::SensorsOk));
    bool sawFault = false;
    Event e;
    while (seq.popEvent(e)) {
        if (e.code == EventCode::SensorFault && e.channel == ch::PT04) sawFault = true;
    }
    CHECK(sawFault);
}

// ---- DMA path: AdcScheduler, one burst per DRDY ---------------------------------

// Stands in for the Teensy DMA SPI1: start() remembers the transfer,
// complete() moves the bytes through the fake chip and fires the "DMA done"
// interrupt. Also counts how slow chips and bursts share the bus.
struct FakeAsyncBus : AsyncSpiBus {
    fake::Ads131m08* chips = nullptr;
    AdcScheduler* sched = nullptr;
    bool pending = false;
    uint8_t chip = 0;
    const uint8_t* tx = nullptr;
    uint8_t* rx = nullptr;
    size_t n = 0;
    bool interruptLost = false;  // the DMA-done interrupt never comes
    uint32_t us = 0;             // time spent waiting
    void start(uint8_t c, const uint8_t* t, uint8_t* r, size_t len) override {
        CHECK(!pending);  // never two transfers at once
        pending = true;
        chip = c; tx = t; rx = r; n = len;
    }
    bool complete() {
        if (!pending || interruptLost) return false;
        pending = false;
        chips[chip].transfer(tx, rx, n);
        sched->onDone();
        return true;
    }
    void spin() override { ++us; complete(); }
    uint32_t micros() const override { return us; }
    int drain() {
        int k = 0;
        while (complete()) ++k;
        return k;
    }
};

// A slow chip that checks no ADC frame is on the bus while it talks.
struct GuardedChip : SpiDevice {
    SpiDevice& inner;
    FakeAsyncBus& bus;
    int clashes = 0;
    GuardedChip(SpiDevice& c, FakeAsyncBus& b) : inner(c), bus(b) {}
    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        if (bus.pending) ++clashes;
        inner.transfer(tx, rx, n);
    }
};

}  // namespace

namespace helios::fw {
struct AdcSchedulerTestAccess {
    static bool release(AdcScheduler& s) { return s.releaseSlow(); }
    static void runPending(AdcScheduler& s) { s.runPending(); }
};
}  // namespace helios::fw

namespace {

struct DmaRig {
    fake::Ads131m08 adcChip[kAdcCount];
    fake::Pin drdy[kAdcCount];
    fake::Max31865 rtdChip[kRtdCount];
    fake::Max31856 tcChip[kTcCount];
    fake::OutPin sync;
    fake::Clock clock;
    FakeAsyncBus bus;
    AdcScheduler sched{bus};
    GuardedChip rtdGuard[kRtdCount] = {{rtdChip[0], bus}, {rtdChip[1], bus}, {rtdChip[2], bus}, {rtdChip[3], bus},
                                       {rtdChip[4], bus}, {rtdChip[5], bus}, {rtdChip[6], bus}};
    SharedSpiDevice rtdShared[kRtdCount] = {{rtdGuard[0], sched}, {rtdGuard[1], sched}, {rtdGuard[2], sched},
                                            {rtdGuard[3], sched}, {rtdGuard[4], sched}, {rtdGuard[5], sched},
                                            {rtdGuard[6], sched}};
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]}, {adcChip[2], drdy[2]},
                                {adcChip[3], drdy[3]}, {adcChip[4], drdy[4]}};
    Max31865 rtd[kRtdCount] = {Max31865(rtdShared[0]), Max31865(rtdShared[1]), Max31865(rtdShared[2]),
                               Max31865(rtdShared[3]), Max31865(rtdShared[4]), Max31865(rtdShared[5]),
                               Max31865(rtdShared[6])};
    SensorFrontend fe;
    Snapshot snap;
    uint32_t ms = 0;
    bool line[2] = {true, true};   // DRDY_S, DRDY_S2 working
    bool loopRuns = true;          // false: loop() stalls, nobody drains the ring
    bool slowDuringEdge = false;   // a slow transfer holds the bus when DRDY comes

    static SensorFrontend::Hardware hw(DmaRig& r) {
        SensorFrontend::Hardware h;
        for (int i = 0; i < kAdcCount; ++i) h.adc[i] = &r.adc[i];
        for (int i = 0; i < kRtdCount; ++i) h.rtd[i] = &r.rtd[i];
        h.syncReset = &r.sync;
        h.clock = &r.clock;
        h.scheduler = &r.sched;
        return h;
    }

    explicit DmaRig(bool s1Present = true, uint32_t startMs = 0) : fe(hw(*this), Rig::noFirstWait()), ms(startMs) {
        clock.us = startMs * 1000u;
        adcChip[0].present = s1Present;
        bus.chips = adcChip;
        bus.sched = &sched;
        for (int i = 0; i < kAdcCount; ++i) adcChip[i].volts = midscale(i);
        for (auto& c : rtdChip) c.ohms = 110.0;
        fe.begin(ms);
    }

    // One millisecond = 4 conversions (4 kSPS). Each: both DRDY lines fall
    // (a few µs apart), the burst runs on the DMA, loop() polls twice.
    void stepMs() {
        ++ms;
        for (int k = 0; k < 4; ++k) {
            const uint32_t t = ms * 1000 + static_cast<uint32_t>(k) * 250;
            clock.us = t;
            if (slowDuringEdge) sched.lockBus();
            if (line[0]) sched.onDrdy(t, 0);
            if (line[1]) sched.onDrdy(t + 2, 1);
            if (slowDuringEdge) {
                CHECK(!bus.pending);  // the burst waits for the slow chip
                sched.unlockBus();
            }
            bus.drain();
            clock.us = t + 120;
            if (loopRuns) fe.poll(ms);
            bus.drain();
        }
        if (loopRuns) fe.fill(snap, ms);
    }
    void run(int n) { for (int i = 0; i < n; ++i) stepMs(); }
    uint8_t status(uint8_t c) const { return snap.status[c]; }
};

TEST(dma_reads_all_boards_in_one_burst_per_drdy) {
    DmaRig r;
    CHECK(r.sched.running());
    CHECK(r.sched.enabled() == 0x1F);
    uint32_t s0[kAdcCount];
    for (int i = 0; i < kAdcCount; ++i) s0[i] = r.fe.adcSamples(i);
    const uint32_t b0 = r.sched.bursts();
    r.run(200);
    CHECK(r.sched.bursts() - b0 == 800);  // the second DRDY line's edge is the same conversion
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.fe.adcSamples(i) - s0[i] == 800);
    CHECK(r.sched.dropped() == 0);
    CHECK(r.sched.polledBursts() == 0);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::ZT40_2) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::TT02) == st(ChannelStatus::Ok));  // slow chips on the same bus
    for (auto& g : r.rtdGuard) CHECK(g.clashes == 0);
}

TEST(dma_backup_drdy_line_keeps_it_running) {
    DmaRig r;
    r.line[0] = false;  // DRDY_S broken
    const uint32_t s0 = r.fe.adcSamples(4);
    r.run(50);
    CHECK(r.fe.adcSamples(4) - s0 == 200);
    CHECK(r.sched.polledBursts() == 0);
    CHECK(r.status(ch::PT01) == st(ChannelStatus::Ok));
}

TEST(dma_both_drdy_lines_dead_loop_reads_on_its_own) {
    DmaRig r;
    r.line[0] = r.line[1] = false;
    r.run(50);
    CHECK(r.sched.polledBursts() > 0);
    CHECK(r.status(ch::PT01) == st(ChannelStatus::Ok));  // never went stale for long
    CHECK(r.status(ch::IT36_2B) == st(ChannelStatus::Ok));
}

// loop() reads the clock, then a DRDY interrupt comes before service():
// the edge is 3 µs "after" nowUs. A fresh edge, not a stall: no polled burst.
TEST(dma_edge_newer_than_the_loop_clock_is_not_a_stall) {
    DmaRig r;
    r.run(5);
    const uint32_t edge = r.clock.us + 200;
    r.sched.onDrdy(edge, 0);
    r.bus.drain();
    r.sched.service(edge - 3);
    CHECK(r.sched.polledBursts() == 0);
    r.sched.service(edge + AdcScheduler::kStallUs);  // a real stall still reads
    CHECK(r.sched.polledBursts() == 1);
}

// Both DRDY lines dead for good: the loop keeps reading on its own. The age
// of the last edge used to pass 2^31 µs after 35.8 minutes and look like an
// edge from the future, and the reads stopped for the next 35.8 minutes.
TEST(dma_drdy_lines_dead_for_an_hour_loop_keeps_reading) {
    DmaRig r;
    r.run(5);
    const uint32_t t0 = r.clock.us;
    const uint32_t p0 = r.sched.polledBursts();
    int calls = 0;
    for (uint32_t s = 1; s <= 3600; ++s) {  // one call a second for an hour
        r.sched.service(t0 + s * 1000000u);
        r.bus.drain();
        ++calls;
    }
    CHECK(r.sched.polledBursts() - p0 == static_cast<uint32_t>(calls));
}

// A DRDY in the gap of unlockBus() (the slow transfer released, the pending
// flag not yet read) starts the burst itself; the pending flag of the edge
// that came during the slow transfer must not add a second, stale burst.
TEST(dma_drdy_while_the_bus_is_released_gives_one_burst) {
    DmaRig r;
    r.run(5);
    const uint32_t t = r.clock.us + 1000;
    r.sched.lockBus();
    r.sched.onDrdy(t, 0);  // bus held by the slow chip: pending
    CHECK(!r.bus.pending);
    const uint32_t b0 = r.sched.bursts();
    // The gap: owner already idle when the next DRDY's interrupt runs.
    CHECK(AdcSchedulerTestAccess::release(r.sched));
    r.sched.onDrdy(t + 250, 0);
    AdcSchedulerTestAccess::runPending(r.sched);
    r.bus.drain();
    CHECK(r.sched.bursts() - b0 == 1);
}

TEST(dma_drdy_during_a_slow_transfer_is_late_not_lost) {
    DmaRig r;
    r.slowDuringEdge = true;
    const uint32_t s0 = r.fe.adcSamples(2);
    r.run(20);
    CHECK(r.fe.adcSamples(2) - s0 == 80);
    CHECK(r.sched.delayed() >= 80);
}

// The DMA-done interrupt of a burst never comes. loop() used to wait for it
// without end, and the watchdog dropped every output; now it gives the bus up
// after 2 ms and every channel on SPI1 goes stale, which aborts in order.
TEST(dma_interrupt_lost_does_not_hold_the_loop) {
    DmaRig r;
    r.run(600);
    CHECK(r.status(ch::PT04) == static_cast<uint8_t>(ChannelStatus::Ok));
    CHECK(r.status(ch::TT05) == static_cast<uint8_t>(ChannelStatus::Ok));
    r.bus.interruptLost = true;
    const uint32_t before = r.bus.us;
    r.run(700);
    CHECK(r.sched.stuck());
    CHECK(r.bus.us - before <= 2 * AdcScheduler::kStuckUs);  // waited once
    CHECK(r.rtdGuard[0].clashes == 0);                       // and left the bus alone
    CHECK(r.status(ch::PT04) == static_cast<uint8_t>(ChannelStatus::Stale));
    CHECK(r.status(ch::TT05) == static_cast<uint8_t>(ChannelStatus::Stale));
}

// The bus is lost between the two transfers of a thermocouple read (settings,
// then the result): the zeros of the second one must not become a healthy 0 °C.
TEST(dma_interrupt_lost_inside_a_slow_read_gives_no_zero) {
    struct LostBeforeResult : SpiDevice {  // the burst before the 7-byte result read never ends
        SharedSpiDevice& dev;
        FakeAsyncBus& bus;
        AdcScheduler& sched;
        bool armed = false;
        LostBeforeResult(SharedSpiDevice& d, FakeAsyncBus& b, AdcScheduler& s) : dev(d), bus(b), sched(s) {}
        void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
            if (armed && n == 7) {
                bus.interruptLost = true;
                sched.onDrdy(5000000, 0);
            }
            dev.transfer(tx, rx, n);
        }
    };
    fake::Ads131m08 adcChip[kAdcCount];
    fake::Pin drdy[kAdcCount];
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]}, {adcChip[2], drdy[2]},
                                {adcChip[3], drdy[3]}, {adcChip[4], drdy[4]}};
    fake::OutPin sync;
    fake::Clock clock;
    FakeAsyncBus bus;
    AdcScheduler sched{bus};
    bus.chips = adcChip;
    bus.sched = &sched;
    fake::Max31856 tcChip;
    tcChip.tempC = 650.0;
    SharedSpiDevice shared{tcChip, sched};
    LostBeforeResult dev{shared, bus, sched};
    Max31856 tc{dev};
    SensorFrontend::Hardware h;
    for (int i = 0; i < kAdcCount; ++i) h.adc[i] = &adc[i];
    h.tc[5] = &tc;  // TT-31-1 (T.5)
    h.syncReset = &sync;
    h.clock = &clock;
    h.scheduler = &sched;
    SensorFrontend fe(h, Rig::noFirstWait());
    fe.begin(0);
    Snapshot snap;
    uint32_t ms = 0;
    const auto run = [&](uint32_t n) {
        while (n--) {
            clock.us = ++ms * 1000;
            fe.poll(ms);
            bus.drain();
            fe.fill(snap, ms);
        }
    };
    run(600);
    CHECK_NEAR(snap.value[ch::TT31_1], 650.0, 0.1);
    dev.armed = true;
    run(400);
    CHECK(sched.stuck());
    CHECK_NEAR(snap.value[ch::TT31_1], 650.0, 0.1);  // the last real one, until it is stale
    run(600);
    CHECK(snap.status[ch::TT31_1] == st(ChannelStatus::Stale));
}

TEST(dma_missing_board) {
    DmaRig r(false);  // AFE-S1 not answering
    CHECK(!r.fe.adcReady(0));
    CHECK(r.sched.enabled() == 0x1E);
    r.run(20);
    CHECK(r.status(ch::PT01) == st(ChannelStatus::Stale));
    CHECK(r.status(ch::PT03_2) == st(ChannelStatus::Ok));  // S2 still read (its DRDY paces)
}

TEST(dma_ring_overflow_is_counted_and_recovers) {
    DmaRig r;
    r.loopRuns = false;
    r.run(60);  // 240 bursts x 5 frames > 1024
    CHECK(r.sched.dropped() > 0);
    r.loopRuns = true;
    r.run(10);
    CHECK(r.status(ch::PT01) == st(ChannelStatus::Ok));
}

TEST(dma_board_brownout_recovers) {
    DmaRig r;
    r.run(5);
    r.adcChip[2].powerOn();
    r.adcChip[2].pendingSet = false;
    r.run(5);
    CHECK(!r.fe.adcReady(2));
    CHECK((r.sched.enabled() & 0x04) == 0);
    r.run(1000);
    CHECK(r.fe.adcReady(2));
    CHECK(r.status(ch::PT29_2) == st(ChannelStatus::Ok));
    CHECK(r.adcChip[2].reg[Ads131m08::CLOCK] == 0xFF0E);
}

TEST(dma_crc_error_dropped) {
    DmaRig r;
    r.run(5);
    r.adcChip[1].corruptNext = true;
    r.run(1);
    CHECK(r.fe.adcBadFrames(1) == 1);
    CHECK(r.status(ch::PT29_1) == st(ChannelStatus::Ok));
}

TEST(sensor_conditioning_from_the_limits_file) {
    const char* text =
        "format = 1\nversion = 1\n"
        "range.PT-13 = 0 .. 100\n"
        "range.PT-03-1 = 0 .. 16\n"
        "adc.loop_shunt_ohms = 50\n"
        "hall.it36_zero_v = 0.01\n"
        "ntc.beta = 3435\n"
        "tvc.fb2_v_minus10 = 4.0\ntvc.fb2_v_plus10 = 1.0\n"
        "lp06.wet_above_v = 0\n";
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
    CHECK(it.kind == Conditioning::HallDiff && it.zeroV == 0.01f && it.divider == 0.5f);
    CHECK(defaultCal(ch::IT35_1, l).zeroV == 0.5f && defaultCal(ch::IT35_1, l).kind == Conditioning::HallOffset);
    CHECK(defaultCal(ch::TT38_1, l).kind == Conditioning::Ntc && defaultCal(ch::TT38_1, l).beta == 3435.0f);
    CHECK(defaultCal(ch::TT38_1, l).loadOhms == 40000.0f);
    const AnalogCal z = defaultCal(ch::ZT40_2, l);
    CHECK(z.kind == Conditioning::Pot && z.v0 == 4.0f && z.v1 == 1.0f && z.value0 == -10.0f);
    CHECK(defaultCal(ch::LP06_50, l).kind == Conditioning::NotFitted);
    CHECK(defaultCal(ch::ET36_1A, l).kind == Conditioning::Divider);
    CHECK(defaultCal(ch::VT33, l).kind == Conditioning::AccelRms && defaultCal(ch::VT33, l).scale == 100.0f);
    CHECK(defaultCal(ch::VT19_2, l).kind == Conditioning::AccelRms && defaultCal(ch::VT19_2, l).dcLoV == 0.5f);
    CHECK(defaultCal(ch::LT06, l).kind == Conditioning::NotFitted);
    CHECK(defaultCal(ch::WT34, l).kind == Conditioning::LoadCellForce);
}


// ---- Clock wraps (time shift) ----------------------------------------------------

// Every channel's status and a few values, as one row.
std::string sensorRow(const Snapshot& snap) {
    std::string r = "st ";
    for (uint8_t c = 0; c < kChannelCount; ++c) r += static_cast<char>('a' + (snap.status[c] & 0x0F));
    return r + timeshift::row(" pt03 %.5f tt10 %.4f tt02 %.4f", snap.value[ch::PT03_1], snap.value[ch::TT10_1],
                              snap.value[ch::TT02]);
}

// The polled sensor layer, all chips: the ADCs stop (stale) and come back,
// S1 browns out and is set up again, the AD7606 stops and comes back.
timeshift::Trace sensorRun(uint32_t startMs) {
    Rig r(true, startMs);
    timeshift::Trace t;
    auto run = [&](int n) {
        for (int i = 0; i < n; ++i) {
            r.stepMs();
            t.push_back(sensorRow(r.snap) + timeshift::row(" n %lu %lu ready %d ref %d", static_cast<unsigned long>(r.fe.adcSamples(0)),
                                                         static_cast<unsigned long>(r.fe.dynSamples()), r.fe.adcReady(0) ? 1 : 0,
                                                         r.fe.refValid() ? 1 : 0));
        }
    };
    run(100);
    r.adcRunning = false;
    run(40);
    r.adcRunning = true;
    run(20);
    r.adcChip[0].powerOn();
    r.adcChip[0].pendingSet = false;
    run(1100);
    r.dynRunning = false;
    run(100);
    r.dynRunning = true;
    run(100);
    return t;
}

TEST(sensor_layer_is_the_same_across_the_clock_wraps) {
    const timeshift::Trace base = sensorRun(0);
    // The scenario does what it says: PT-03-1 OK, stale while the ADCs stop,
    // stale while S1 is set up again, OK at the end.
    auto pt03 = [&](size_t i) { return static_cast<uint8_t>(base[i][3 + ch::PT03_1] - 'a'); };
    CHECK(pt03(99) == st(ChannelStatus::Ok));
    CHECK(pt03(139) == st(ChannelStatus::Stale));
    CHECK(pt03(200) == st(ChannelStatus::Stale));
    CHECK(pt03(base.size() - 1) == st(ChannelStatus::Ok));
    // The wraps: in the ADC stop, in the S1 set-up again, in the AD7606 stop;
    // micros() (ADS1220 conversion waits) in the S1 set-up and the AD7606 stop.
    const uint32_t starts[] = {timeshift::msWrapAfter(120), timeshift::msWrapAfter(400), timeshift::msWrapAfter(1300),
                               timeshift::usWrapAfter(400), timeshift::usWrapAfter(1300)};
    for (uint32_t s : starts) {
        const std::string diff = timeshift::firstDifference(base, sensorRun(s), s);
        if (!diff.empty()) std::printf("    start %lu: %s\n", static_cast<unsigned long>(s), diff.c_str());
        CHECK(diff.empty());
    }
}

// The DMA path: one burst per DRDY; both DRDY lines dead (the loop polls),
// back, then one line dead.
timeshift::Trace dmaRun(uint32_t startMs) {
    DmaRig r(true, startMs);
    timeshift::Trace t;
    auto run = [&](int n) {
        for (int i = 0; i < n; ++i) {
            r.stepMs();
            t.push_back(sensorRow(r.snap) + timeshift::row(" b %lu p %lu d %lu x %lu n %lu",
                                                         static_cast<unsigned long>(r.sched.bursts()),
                                                         static_cast<unsigned long>(r.sched.polledBursts()),
                                                         static_cast<unsigned long>(r.sched.delayed()),
                                                         static_cast<unsigned long>(r.sched.dropped()),
                                                         static_cast<unsigned long>(r.fe.adcSamples(1))));
        }
    };
    run(300);
    r.line[0] = r.line[1] = false;
    run(300);
    r.line[0] = r.line[1] = true;
    run(300);
    r.line[1] = false;
    run(300);
    return t;
}

TEST(dma_reads_are_the_same_across_the_clock_wraps) {
    const timeshift::Trace base = dmaRun(0);
    // Both lines dead: the loop's own reads (p) take over.
    auto polled = [&](size_t i) { return std::strtoul(base[i].c_str() + base[i].find(" p ") + 3, nullptr, 10); };
    CHECK(polled(299) == 0);
    CHECK(polled(599) > 200);
    CHECK(polled(base.size() - 1) == polled(599));  // one line is enough
    const uint32_t starts[] = {timeshift::usWrapAfter(150), timeshift::usWrapAfter(450), timeshift::usWrapAfter(1000),
                               timeshift::msWrapAfter(450), timeshift::msWrapAfter(1000)};
    for (uint32_t s : starts) {
        const std::string diff = timeshift::firstDifference(base, dmaRun(s), s);
        if (!diff.empty()) std::printf("    start %lu: %s\n", static_cast<unsigned long>(s), diff.c_str());
        CHECK(diff.empty());
    }
}

}  // namespace

TEST_MAIN()
