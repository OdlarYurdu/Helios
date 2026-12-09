// HELIOS 1 PCU — SPI sensor layer: turns chip readings into the core's
// channel values (helios::Snapshot).
//
// Which chip and pin a channel uses comes from kChannels[].daq in the core
// (e.g. "S1.2" = ADS131M08 #1 input 2, "R.3" = MAX31865 #4, "T.0" =
// MAX31856 #1), so the channel table stays the single source of truth.
// Sensor list Rev B (1 Dec 2026):
//
//   SPI  (fast)  S1..S5          5 x ADS131M08 (S3 = chamber pressure, faster)
//   SPI1 (slow)  R.0..R.6        7 x MAX31865 (one RTD each)
//   SPI1 (slow)  T.0..T.7        8 x MAX31856 (one thermocouple each)
//   --           D.0..D.5        AD7606 (dynamic: PT-28D, VT-12/19/33)  stage 2
//   --           L.0..L.2        ADS1220 (load cells: LT-06/09, WT-34)  stage 2
//
// v0.8 (stage 1): the Teensy has chip selects for S1..S4, R.0..R.5 and
// T.0..T.5 only. A chip the Hardware leaves null (S5, R.6, T.6, T.7) and the
// D./L. chips (no driver yet) report NotFitted, never a made-up value. The
// stage 2 board (v0.9) adds a chip select decoder, the AD7606 and ADS1220
// drivers; hot fire needs it (VT-33 instability and the level/thrust load
// cells are there).
//
// poll() takes the ADC frames (from the AdcScheduler's DMA ring, or by
// reading every ADC that has DRDY low) and reads one slow chip every few ms;
// call it as often as possible from loop(). fill() runs once per sequencer
// step (1 ms): each ADC channel gets the mean of the samples since the last
// fill, vibration channels the RMS of the last full window.
//
// Health per channel (ChannelStatus):
//   4–20 mA loop < 3.6 mA -> WireBroken, > 21 mA -> Short
//   0.5–4.5 V ratiometric < 0.25 V -> WireBroken, > 4.75 V -> Short (at the sensor)
//   Hall current sensor < 0.1 V -> WireBroken, > 4.9 V or ADC full scale -> Short
//   NTC open (node near the excitation) -> WireBroken, shorted -> Short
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

constexpr int kAdcCount = 5;   // S1..S5
constexpr int kRtdCount = 7;   // R.0..R.6
constexpr int kTcCount = 8;    // T.0..T.7
constexpr int kFastAdc = 2;    // S3: chamber pressure PT-28 / PT-29-1, currents

// How one ADC input becomes an engineering value.
enum class Conditioning : uint8_t {
    NotFitted,    // no sensor: status NotFitted, value 0
    Loop4to20mA,  // current loop through a shunt: value = lo..hi over 4..20 mA
    Ratiometric,  // 0.5..4.5 V sensor on 5 V, through a divider: value = lo..hi
    HallOffset,   // Hall current sensor: value = (Vsensor - zeroV) / vPerUnit
    Divider,      // value = volts / divider (battery voltage)
    Ntc,          // NTC thermistor (Beta model) with a pull-up, through a divider
    Linear,       // value = scale * volts + offset
    AccelRms,     // AC RMS of the input over a window: value = scale * Vrms (scale in g per V)
};

struct AnalogCal {
    Conditioning kind = Conditioning::NotFitted;
    float shuntOhms = 56.0f;  // Loop4to20mA
    float lo = 0;             // Loop4to20mA: value at 4 mA; Ratiometric: at 0.5 V
    float hi = 0;             // Loop4to20mA: value at 20 mA; Ratiometric: at 4.5 V
    float scale = 1.0f;       // Linear, AccelRms
    float offset = 0;         // Linear
    float divider = 1.0f;     // Ratiometric, HallOffset, Divider, Ntc: ADC volts / sensor volts
    float zeroV = 0;          // HallOffset: sensor output at 0 A
    float vPerUnit = 1.0f;    // HallOffset: sensor volts per A
    float r25 = 10000.0f;     // Ntc: resistance at 25 °C
    float beta = 3950.0f;     // Ntc: Beta [K]
    float pullupOhms = 10000.0f;  // Ntc
    float exciteV = 2.5f;     // Ntc: pull-up supply
};

// Default scaling for a channel, chosen by its Signal (channels.h) with the
// conditioning values of the limits file (adc.*, hall.*, batt.*, ntc.*).
// PLACEHOLDER values until the boards are drawn. These are not abort limits.
AnalogCal defaultCal(uint8_t channel);
// The same with the limits file: its range.TAG is the span of a 4-20 mA or
// ratiometric transmitter, and its conditioning keys set the rest.
AnalogCal defaultCal(uint8_t channel, const Limits& l);

struct FrontendConfig {
    // S1, S2, S4, S5 at 2 kSPS; S3 (chamber pressure) at 8 kSPS. The
    // dynamic channels (PT-28D, vibration) move to the AD7606 in stage 2.
    Ads131m08::Config adc[kAdcCount] = {
        {Ads131m08::Osr2048, 0xFF, {}},
        {Ads131m08::Osr2048, 0xFF, {}},
        {Ads131m08::Osr512, 0xFF, {}},
        {Ads131m08::Osr2048, 0xFF, {}},
        {Ads131m08::Osr2048, 0xFF, {}},
    };
    Max31865::Config rtd{};
    Max31856::Config tc{};
    uint32_t clkinHz = 8192000;
    uint16_t adcStaleMs = 20;
    uint16_t slowStaleMs = 500;
    uint16_t rmsWindowMs = 50;
    uint16_t slowPeriodMs = 4;      // read one RTD/TC chip this often (15 chips -> 60 ms round)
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
    // their inputs sample at the same instant. Missing chips are retried in poll().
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
    // NoDriver: D. (AD7606) and L. (ADS1220), stage 2: always NotFitted.
    enum class Source : uint8_t { None, Adc, Rtd, Tc, NoDriver };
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
