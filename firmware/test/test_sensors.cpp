// Host tests for the SPI sensor drivers and the sensor frontend, run against
// register-level fakes of the chips (fake_chips.h).

#include <cmath>
#include <cstring>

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

// The whole SPI sensor layer with fake chips, stepped 1 ms at a time.
struct Rig {
    fake::Ads131m08 adcChip[kAdcCount];
    fake::Pin drdy[kAdcCount];
    fake::Max31865 rtdChip[kRtdCount];
    fake::Max31856 tcChip[kTcCount];
    fake::OutPin sync;
    fake::Clock clock;
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]},
                                {adcChip[2], drdy[2]}, {adcChip[3], drdy[3]}};
    Max31865 rtd[kRtdCount] = {Max31865(rtdChip[0]), Max31865(rtdChip[1]), Max31865(rtdChip[2]),
                               Max31865(rtdChip[3]), Max31865(rtdChip[4]), Max31865(rtdChip[5])};
    Max31856 tc[kTcCount] = {Max31856(tcChip[0]), Max31856(tcChip[1]), Max31856(tcChip[2]),
                             Max31856(tcChip[3]), Max31856(tcChip[4]), Max31856(tcChip[5])};
    SensorFrontend fe;
    Snapshot snap;
    uint32_t ms = 0;
    bool adcRunning = true;

    static SensorFrontend::Hardware hw(Rig& r) {
        SensorFrontend::Hardware h;
        for (int i = 0; i < kAdcCount; ++i) h.adc[i] = &r.adc[i];
        for (int i = 0; i < kRtdCount; ++i) h.rtd[i] = &r.rtd[i];
        for (int i = 0; i < kTcCount; ++i) h.tc[i] = &r.tc[i];
        h.syncReset = &r.sync;
        h.clock = &r.clock;
        return h;
    }

    static FrontendConfig pollingConfig() {
        FrontendConfig c;
        c.adc[3].osr = Ads131m08::Osr512;  // F at 8 kSPS: polling, no DMA
        return c;
    }

    Rig() : fe(hw(*this), pollingConfig()) {
        // Every loop sensor at 12 mA (mid-scale), the rest at 0 V.
        for (auto& c : adcChip) c.volts = [](int, uint32_t) { return 0.012 * 47.0; };
        for (auto& c : rtdChip) c.ohms = 110.0;
        for (auto& c : tcChip) c.tempC = 200.0;
        fe.begin(0);
    }

    // One millisecond: DRDY of the S boards fires twice (2 kSPS), F eight
    // times (8 kSPS), each followed by a poll.
    void stepMs() {
        ++ms;
        for (int k = 0; k < 8; ++k) {
            for (int i = 0; i < kAdcCount; ++i) {
                const bool fires = i == 3 || (k % 4) == 0;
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
    CHECK(p("F.4").source == S::Adc && p("F.4").chip == 3 && p("F.4").input == 4);
    CHECK(p("R.5").source == S::Rtd && p("R.5").chip == 5);
    CHECK(p("T.0").source == S::Tc && p("T.0").chip == 0);
    CHECK(p("HS0").source == S::None);
    CHECK(p("A3").source == S::None);
    CHECK(p("CAN 1").source == S::None);
    CHECK(p("S4.0").source == S::None);
    CHECK(p("S1.8").source == S::None);

    // Every S/F/R/T slot in the channel table is used at most once.
    int used[kAdcCount * 8 + kRtdCount + kTcCount] = {};
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const auto s = p(kChannels[c].daq);
        if (s.source == S::Adc) ++used[s.chip * 8 + s.input];
        if (s.source == S::Rtd) ++used[32 + s.chip];
        if (s.source == S::Tc) ++used[38 + s.chip];
    }
    for (int u : used) CHECK(u <= 1);
}

TEST(frontend_configures_and_syncs_all_chips) {
    Rig r;
    CHECK(r.sync.lowPulses == 2);  // hard reset, then SYNC
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.fe.adcReady(i));
    for (int i = 0; i < kRtdCount; ++i) CHECK(r.fe.rtdReady(i));
    for (int i = 0; i < kTcCount; ++i) CHECK(r.fe.tcReady(i));
    CHECK(r.adcChip[0].reg[Ads131m08::CLOCK] == 0xFF12);  // S1: OSR 2048
    CHECK(r.adcChip[3].reg[Ads131m08::CLOCK] == 0xFF0A);  // F: OSR 512
}

TEST(frontend_fills_engineering_values) {
    Rig r;
    r.adcChip[0].volts = [](int ch, uint32_t) {
        return ch == 2 ? 0.0080 * 47.0 : 0.012 * 47.0;  // PT-04-1 (S1.2) at 8 mA
    };
    r.rtdChip[3].ohms = Max31865::ohmsFromTemp(-183.0f, 100.0f);  // TT-10 (R.3)
    r.tcChip[4].tempC = 650.0;                                      // TT-31 (T.4)
    r.run(100);
    CHECK(r.status(ch::PT04_1) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT04_1], 2.5f, 0.001f);   // 0..10 bar over 4..20 mA
    CHECK_NEAR(r.snap.value[ch::PT01], 200.0f, 0.01f);    // 0..400 bar at 12 mA
    CHECK(r.status(ch::TT10) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT10], -183.0f, 0.1f);
    CHECK(r.status(ch::TT31) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::TT31], 650.0f, 0.01f);
    // Channels that are not on SPI are left alone.
    CHECK(r.snap.value[ch::ST12] == 0.0f);
    CHECK(r.status(ch::TT38) == st(ChannelStatus::Ok));
}

TEST(frontend_loop_broken_and_short) {
    Rig r;
    r.adcChip[1].volts = [](int ch, uint32_t) {
        return ch == 0 ? 0.0 : ch == 1 ? 0.022 * 47.0 : 0.012 * 47.0;  // PT-04-2 open, PT-07-2 22 mA
    };
    r.run(10);
    CHECK(r.status(ch::PT04_2) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::PT07_2) == st(ChannelStatus::Short));
    CHECK(r.status(ch::PT15) == st(ChannelStatus::Ok));
}

TEST(frontend_vibration_rms) {
    Rig r;
    // VT-33 (F.1): 1 kHz sine, 0.4 V peak at 8 kSPS, on a 0.1 V offset.
    r.adcChip[3].volts = [](int ch, uint32_t n) {
        if (ch != 1) return 0.012 * 47.0;
        return 0.1 + 0.4 * std::sin(2.0 * kPi * 1000.0 * n / 8000.0 + 0.3);
    };
    r.run(30);
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Stale));  // first 50 ms window not full yet
    r.run(30);
    CHECK(r.status(ch::VT33) == st(ChannelStatus::Ok));
    const float gPerV = kChannels[ch::VT33].max / 0.8f;
    CHECK_NEAR(r.snap.value[ch::VT33], gPerV * 0.4f / std::sqrt(2.0f), 0.5f);
}

TEST(frontend_stale_when_adc_stops_and_recovers_after_reset) {
    Rig r;
    r.run(10);
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Ok));
    r.adcRunning = false;  // DRDY never comes
    r.run(25);
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Stale));
    CHECK(r.status(ch::TT10) == st(ChannelStatus::Ok));  // SPI1 chips unaffected
    r.adcRunning = true;
    r.run(5);
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Ok));

    // S1 browns out: the driver sees the RESET flag, the frontend re-runs
    // begin() within retryPeriodMs and data comes back.
    r.adcChip[0].powerOn();
    r.adcChip[0].pendingSet = false;
    r.run(50);
    CHECK(!r.fe.adcReady(0));
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Stale));
    r.run(1000);
    CHECK(r.fe.adcReady(0));
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Ok));
    CHECK(r.adcChip[0].reg[Ads131m08::MODE] == Ads131m08::kModeValue);
}

TEST(frontend_crc_errors_do_not_reach_the_sequencer) {
    Rig r;
    r.run(5);
    for (int k = 0; k < 5; ++k) {
        r.adcChip[2].corruptNext = true;
        r.stepMs();
        CHECK(r.status(ch::IT36_1) == st(ChannelStatus::Ok));  // other frames this ms were good
    }
    CHECK(r.fe.adcBadFrames(2) >= 5);
    CHECK_NEAR(r.snap.value[ch::LT06], 50.0f, 0.01f);
}

TEST(frontend_rtd_tc_faults) {
    Rig r;
    r.rtdChip[0].ohms = 430.0;
    r.rtdChip[0].fault = Max31865::kFaultRtdinLow;  // TT-02 open
    r.tcChip[2].sr = Max31856::kOverUnderV;         // TT-26 shorted to something
    r.tcChip[5].present = false;                    // TT-32 chip gone
    r.run(200);
    CHECK(r.status(ch::TT02) == st(ChannelStatus::WireBroken));
    CHECK(r.status(ch::TT26) == st(ChannelStatus::Short));
    r.run(600);
    CHECK(r.status(ch::TT32) == st(ChannelStatus::Stale));
    CHECK(!r.fe.tcReady(5));
    r.tcChip[5].present = true;
    r.run(1100);
    CHECK(r.fe.tcReady(5));
    CHECK(r.status(ch::TT32) == st(ChannelStatus::Ok));
}

TEST(frontend_not_fitted) {
    Rig r;
    AnalogCal none;
    none.kind = Conditioning::NotFitted;
    r.fe.setCal(ch::WT34, none);
    r.run(5);
    CHECK(r.status(ch::WT34) == st(ChannelStatus::NotFitted));
}

TEST(sequencer_sees_sensor_health_from_spi_layer) {
    Rig r;
    Sequencer seq;
    r.run(100);
    seq.step(r.ms, r.snap, true);
    CHECK(seq.checks() & check::SensorsOk);

    // LOX tank pressure A wire cut: go/no-go turns red and a fault event goes out.
    r.adcChip[0].volts = [](int ch, uint32_t) { return ch == 2 ? 0.0 : 0.012 * 47.0; };
    r.run(5);
    seq.step(r.ms, r.snap, true);
    CHECK(!(seq.checks() & check::SensorsOk));
    bool sawFault = false;
    Event e;
    while (seq.popEvent(e)) {
        if (e.code == EventCode::SensorFault && e.channel == ch::PT04_1) sawFault = true;
    }
    CHECK(sawFault);
}

// ---- DMA path: AdcScheduler at 32 kSPS ----------------------------------------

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
        while (!(holdSlow && pending && chip != 3) && complete()) ++k;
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
    DigitalIn* const drdyPtr[kAdcCount] = {&drdy[0], &drdy[1], &drdy[2], &drdy[3]};
    AdcScheduler sched{bus, drdyPtr, 3};
    Ads131m08 adc[kAdcCount] = {{adcChip[0], drdy[0]}, {adcChip[1], drdy[1]},
                                {adcChip[2], drdy[2]}, {adcChip[3], drdy[3]}};
    Max31865 rtd[kRtdCount] = {Max31865(rtdChip[0]), Max31865(rtdChip[1]), Max31865(rtdChip[2]),
                               Max31865(rtdChip[3]), Max31865(rtdChip[4]), Max31865(rtdChip[5])};
    Max31856 tc[kTcCount] = {Max31856(tcChip[0]), Max31856(tcChip[1]), Max31856(tcChip[2]),
                             Max31856(tcChip[3]), Max31856(tcChip[4]), Max31856(tcChip[5])};
    SensorFrontend fe;
    Snapshot snap;
    uint32_t ms = 0;
    uint32_t fEdges = 0;
    bool fRunning = true;
    bool sRunning = true;
    bool loopRuns = true;     // false: loop() stalls, nobody drains the ring
    bool sLateCompletion = false;  // S DMA finishes after the next F edge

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
        adcChip[3].present = fPresent;
        bus.chips = adcChip;
        bus.drdy = drdy;
        bus.sched = &sched;
        for (auto& c : adcChip) c.volts = [](int, uint32_t) { return 0.012 * 47.0; };
        for (auto& c : rtdChip) c.ohms = 110.0;
        for (auto& c : tcChip) c.tempC = 200.0;
        fe.begin(0);
    }

    // One millisecond = 32 F conversions. The S boards convert on every
    // 16th F edge (2 kSPS, same CLKIN, synced). loop() runs every 4 edges.
    void stepMs() {
        ++ms;
        for (int k = 0; k < 32; ++k) {
            ++fEdges;
            if (sRunning && fEdges % 16 == 0)
                for (int i = 0; i < 3; ++i) drdy[i].level = false;
            if (fRunning) {
                drdy[3].level = false;
                sched.onFastDrdy();
            }
            if (sLateCompletion && bus.pending && bus.chip != 3) {
                // The S frame started in the last period is still on the bus.
                bus.complete();
            }
            bus.drain();
            if (loopRuns && k % 4 == 3) fe.poll(ms);
        }
        if (loopRuns) fe.fill(snap, ms);
    }
    void run(int n) { for (int i = 0; i < n; ++i) stepMs(); }
    uint8_t status(uint8_t c) const { return snap.status[c]; }
};

TEST(dma_reads_f_at_32ksps_and_s_at_2ksps) {
    DmaRig r;
    CHECK(r.sched.running());
    CHECK(r.sched.enabled() == 0x0F);
    CHECK(r.adcChip[3].reg[Ads131m08::CLOCK] == 0xFF02);  // F: OSR 128 = 32 kSPS
    const uint32_t f0 = r.fe.adcSamples(3);
    const uint32_t s0 = r.fe.adcSamples(0);
    const uint32_t s1 = r.fe.adcSamples(1);
    const uint32_t s2 = r.fe.adcSamples(2);
    r.run(100);
    CHECK(r.fe.adcSamples(3) - f0 == 3200);  // every F conversion read
    CHECK(r.fe.adcSamples(0) - s0 == 200);   // and every S conversion
    // S2 and S3 are read one and two F periods after S1, so the last one
    // of each lands just after the 100 ms.
    CHECK(r.fe.adcSamples(1) - s1 >= 199);
    CHECK(r.fe.adcSamples(2) - s2 >= 199);
    CHECK(r.bus.maxChain <= 2);              // at most F + one S per F period
    CHECK(r.sched.overruns() == 0);
    CHECK(r.sched.dropped() == 0);
    for (int i = 0; i < kAdcCount; ++i) CHECK(r.fe.adcBadFrames(i) == 0);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK_NEAR(r.snap.value[ch::PT28], 20.0f, 0.01f);  // 0..40 bar(a) at 12 mA
    CHECK_NEAR(r.snap.value[ch::PT04_1], 5.0f, 0.01f);
}

TEST(dma_vibration_rms_at_32ksps) {
    DmaRig r;
    // VT-12 (F.2): 6 kHz tone (above what 8 kSPS could see), 0.3 V peak.
    r.adcChip[3].volts = [](int ch, uint32_t n) {
        if (ch != 2) return 0.012 * 47.0;
        return 0.3 * std::sin(2.0 * kPi * 6000.0 * n / 32000.0);
    };
    r.run(120);
    CHECK(r.status(ch::VT12) == st(ChannelStatus::Ok));
    const float gPerV = kChannels[ch::VT12].max / 0.8f;
    CHECK_NEAR(r.snap.value[ch::VT12], gPerV * 0.3f / std::sqrt(2.0f), 0.3f);
}

TEST(dma_late_s_frame_delays_f_but_loses_nothing) {
    DmaRig r;
    r.sLateCompletion = true;
    r.bus.holdSlow = true;
    const uint32_t f0 = r.fe.adcSamples(3);
    r.run(20);
    CHECK(r.sched.overruns() > 0);            // F edge came while S was on the bus
    CHECK(r.fe.adcSamples(3) - f0 == 640);    // ...but every F frame was still read
    CHECK(r.sched.dropped() == 0);
}

TEST(dma_s_boards_keep_running_without_f) {
    DmaRig r;
    r.fRunning = false;  // F's DRDY never comes (broken line)
    r.run(10);
    // 2 ms without F frames: loop() reads S itself.
    CHECK(r.status(ch::PT04_1) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Stale));
    const uint32_t s0 = r.fe.adcSamples(0);
    r.run(10);
    CHECK(r.fe.adcSamples(0) - s0 == 20);
}

TEST(dma_missing_f_board) {
    DmaRig* r = new DmaRig(false);  // F board not fitted at power-on; large, so off the stack
    CHECK(!r->fe.adcReady(3));
    CHECK(r->sched.enabled() == 0x07);
    r->run(10);
    CHECK(r->status(ch::PT04_1) == st(ChannelStatus::Ok));
    CHECK(r->status(ch::PT28) == st(ChannelStatus::Stale));
    delete r;
}

TEST(dma_ring_overflow_is_counted_and_recovers) {
    DmaRig r;
    r.loopRuns = false;  // loop() blocked for 30 ms: ring holds ~14 ms
    r.run(30);
    CHECK(r.sched.dropped() > 0);
    r.loopRuns = true;
    r.run(30);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Ok));
}

TEST(dma_f_brownout_recovers) {
    DmaRig r;
    r.run(5);
    r.adcChip[3].powerOn();
    r.adcChip[3].pendingSet = false;
    r.run(50);
    CHECK(!r.fe.adcReady(3));
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Stale));
    CHECK(r.status(ch::PT03) == st(ChannelStatus::Ok));  // S boards carry on
    r.run(1000);
    CHECK(r.fe.adcReady(3));
    CHECK(r.sched.enabled() == 0x0F);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
    CHECK(r.adcChip[3].reg[Ads131m08::CLOCK] == 0xFF02);
}

TEST(dma_crc_error_dropped) {
    DmaRig r;
    r.run(5);
    r.adcChip[3].corruptNext = true;
    r.run(1);
    CHECK(r.fe.adcBadFrames(3) == 1);
    CHECK(r.status(ch::PT28) == st(ChannelStatus::Ok));
}

// range.TAG in the limits file is the 4-20 mA scaling of a transmitter.
TEST(sensor_range_from_the_limits_file_scales_the_loop) {
    const char* text = "format = 1\nversion = 1\nrange.PT-13 = 0 .. 100\nrange.IT-36-1 = 0 .. 400\n";
    Limits l;
    CHECK(parseLimits(text, std::strlen(text), l).ok());
    const AnalogCal pt = defaultCal(ch::PT13, l);
    CHECK(pt.kind == Conditioning::Loop4to20mA && pt.lo == 0.0f && pt.hi == 100.0f);
    CHECK(defaultCal(ch::PT13).hi == 60.0f);  // built-in range
    const AnalogCal it = defaultCal(ch::IT36_1, l);
    CHECK(it.kind == Conditioning::Linear && it.scale == 400.0f);
}

}  // namespace

TEST_MAIN()
