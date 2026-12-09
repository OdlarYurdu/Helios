// HELIOS 1 PCU — SPI sensor layer: turns chip readings into the core's
// channel values (helios::Snapshot).
//
// Which chip and pin a channel uses comes from kChannels[].daq in the core
// (e.g. "S1.2" = ADS131M08 #1 input 2, "R.3" = MAX31865 #4, "T.0" =
// MAX31856 #1), so the channel table stays the single source of truth.
//
//   SPI  (fast)  S1, S2, S3, F   4 x ADS131M08
//   SPI1 (slow)  R.0..R.5        6 x MAX31865 (one RTD each)
//   SPI1 (slow)  T.0..T.5        6 x MAX31856 (one thermocouple each)
//
// poll() takes the ADC frames (from the AdcScheduler's DMA ring, or by
// reading every ADC that has DRDY low) and reads one slow chip every few ms;
// call it as often as possible from loop(). fill() runs once per sequencer
// step (1 ms): each ADC channel gets the mean of the samples since the last
// fill, vibration channels the RMS of the last full window.
//
// Health per channel (ChannelStatus):
//   4–20 mA loop < 3.6 mA -> WireBroken, > 21 mA -> Short
//   RTD/TC open -> WireBroken, shorted -> Short, other chip fault -> Stale
//   no good sample for adcStaleMs / slowStaleMs -> Stale
//   (a dead chip, CRC errors or a broken SPI bus all end up here)
#pragma once

#include <cstdint>

#include "adc_scheduler.h"
#include "ads131m08.h"
#include "hal.h"
#include "helios/channels.h"
#include "helios/limits.h"
#include "helios/sequencer.h"
#include "max31856.h"
#include "max31865.h"

namespace helios::fw {

constexpr int kAdcCount = 4;   // S1, S2, S3, F
constexpr int kRtdCount = 6;   // R.0..R.5
constexpr int kTcCount = 6;    // T.0..T.5

// How one ADC input becomes an engineering value.
enum class Conditioning : uint8_t {
    NotFitted,    // no sensor: status NotFitted, value 0
    Loop4to20mA,  // current loop through a shunt: value = lo..hi over 4..20 mA
    Linear,       // value = scale * volts + offset
    AccelRms,     // AC RMS of the input over a window: value = scale * Vrms (scale in g per V)
};

struct AnalogCal {
    Conditioning kind = Conditioning::NotFitted;
    float shuntOhms = 47.0f;  // Loop4to20mA
    float lo = 0;             // Loop4to20mA: value at 4 mA
    float hi = 0;             // Loop4to20mA: value at 20 mA
    float scale = 1.0f;       // Linear, AccelRms
    float offset = 0;         // Linear
};

// Default scaling for a channel. PLACEHOLDER values (shunt, sensor spans,
// divider and accelerometer gains) until the sensor models are chosen; see
// the table in sensor_frontend.cpp. These are not abort limits.
AnalogCal defaultCal(uint8_t channel);
// The same with the channel's range from the limits file (range.TAG): for a
// 4-20 mA transmitter that range IS the calibration.
AnalogCal defaultCal(uint8_t channel, const Limits& l);

struct FrontendConfig {
    // S1..S3 at 2 kSPS, F (chamber pressure, vibration) at 32 kSPS.
    // 32 kSPS needs the AdcScheduler (DRDY interrupt + DMA); without it, use
    // Osr512 (8 kSPS) or slower for F.
    Ads131m08::Config adc[kAdcCount] = {
        {Ads131m08::Osr2048, 0xFF, {}},
        {Ads131m08::Osr2048, 0xFF, {}},
        {Ads131m08::Osr2048, 0xFF, {}},
        {Ads131m08::Osr128, 0xFF, {}},
    };
    Max31865::Config rtd{};
    Max31856::Config tc{};
    uint32_t clkinHz = 8192000;
    uint16_t adcStaleMs = 20;
    uint16_t slowStaleMs = 500;
    uint16_t rmsWindowMs = 50;
    uint16_t slowPeriodMs = 4;      // read one RTD/TC chip this often (12 chips -> 48 ms round)
    uint16_t retryPeriodMs = 1000;  // re-run begin() on a chip that is not ready
};

class SensorFrontend {
public:
    struct Hardware {
        Ads131m08* adc[kAdcCount] = {};
        Max31865* rtd[kRtdCount] = {};
        Max31856* tc[kTcCount] = {};
        DigitalOut* syncReset = nullptr;  // shared ADS131M08 SYNC/RESET, active low
        Clock* clock = nullptr;
        // Optional. With it, the ADCs are read by DRDY interrupt + DMA and
        // poll() only drains its frames; without it, poll() reads each ADC
        // whose DRDY is low (fine up to ~8 kSPS).
        AdcScheduler* scheduler = nullptr;
    };

    explicit SensorFrontend(const Hardware& hw, const FrontendConfig& cfg = FrontendConfig{});

    // Hard-reset the ADCs, configure every chip, then SYNC the ADCs so all
    // 32 inputs sample at the same instant. Missing chips are retried in poll().
    void begin(uint32_t nowMs);
    void poll(uint32_t nowMs);
    void fill(Snapshot& snap, uint32_t nowMs);

    void setCal(uint8_t channel, const AnalogCal& cal);
    const AnalogCal& cal(uint8_t channel) const { return cal_[channel]; }

    // Diagnostics for telemetry and the bench.
    bool adcReady(int i) const { return hw_.adc[i] && hw_.adc[i]->ready(); }
    bool rtdReady(int i) const { return hw_.rtd[i] && hw_.rtd[i]->ready(); }
    bool tcReady(int i) const { return hw_.tc[i] && hw_.tc[i]->ready(); }
    uint32_t adcSamples(int i) const { return adcSamples_[i]; }
    uint32_t adcBadFrames(int i) const { return adcBadFrames_[i]; }

    // Where a channel is wired, parsed from its DAQ text. Exposed for the tests.
    enum class Source : uint8_t { None, Adc, Rtd, Tc };
    struct Slot {
        Source source = Source::None;
        uint8_t chip = 0;
        uint8_t input = 0;
    };
    static Slot parseDaq(const char* daq);

private:
    struct Acc {
        double sum = 0;       // since last fill
        uint32_t n = 0;
        double wSum = 0;      // RMS window
        double wSumSq = 0;
        uint32_t wN = 0;
        float rmsVolts = 0;
        bool haveRms = false;
        float lastVolts = 0;
        uint32_t lastGoodMs = 0;
        bool everGood = false;
        float value = 0;           // RTD/TC
        uint8_t health = 0;        // RTD/TC: ChannelStatus
    };

    void beginAdcs(uint32_t nowMs);
    void syncPulse();
    void readAdc(int i, uint32_t nowMs);
    void useFrame(int i, const int32_t raw[Ads131m08::kChannels], uint32_t nowMs);
    uint8_t readyMask() const;
    void readSlow(uint32_t nowMs);
    uint32_t rmsWindowSamples(int adc) const;

    Hardware hw_;
    FrontendConfig cfg_;
    AnalogCal cal_[kChannelCount];
    Source source_[kChannelCount] = {};
    uint8_t adcMap_[kAdcCount][Ads131m08::kChannels];
    uint8_t rtdMap_[kRtdCount];
    uint8_t tcMap_[kTcCount];
    Acc acc_[kChannelCount];
    uint32_t adcSamples_[kAdcCount] = {};
    uint32_t adcBadFrames_[kAdcCount] = {};
    uint32_t lastRetryMs_ = 0;
    uint32_t lastFastMs_ = 0;
    uint32_t lastSlowMs_ = 0;
    uint8_t slowNext_ = 0;
};

}  // namespace helios::fw
