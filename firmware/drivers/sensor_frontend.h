// HELIOS 1 PCU — SPI sensor layer: turns chip readings into the core's
// channel values (helios::Snapshot).
//
// Which chip and pin a channel uses comes from kChannels[].daq in the core
// (e.g. "S1.2" = ADS131M08 AFE-S1 input 2, "R.3" = MAX31865 #4, "T.0" =
// MAX31856 #1), so the channel table stays the single source of truth.
// Wiring schematic Rev B.4 (hardware/wiring):
//
//   SPI1  S1..S5   5 x ADS131M08 (A11, A12, A13, A16, A17), 4 kSPS, synced,
//                  read as one burst per DRDY (AdcScheduler)
//   SPI1  R.0..R.6 7 x MAX31865 (one RTD each; R.0, R.2, R.6 are 3-wire)
//   SPI1  T.0..T.7 8 x MAX31856 (one thermocouple each)
//   SPI1  L.0..L.2 3 x ADS1220 (load cells LT-06, LT-09, WT-34)
//   SPI0  D.0..D.5 AD7606 inputs 1..6 (PT-28D, VT-33, VT-12-1/2, VT-19-1/2)
//   SPI0  D.6, D.7 AD7606 inputs 7, 8: IEPE bias of PT-28D / VT-33 through
//                  R70 / R71 (Rev B.3); no channel of their own
// Every SPI1 chip is selected through the decoders U5 / U6 (Teensy glue).
// AFE-S3 input 6 reads +5V_REF (5:1 divider): the ratiometric channels
// (0.5-4.5 V sensors, ZT-40 pots, TT-38/39 NTCs) are divided by it, so a
// supply that is off by a few % does not move their readings.
//
// poll() takes the ADC frames (from the AdcScheduler's DMA ring, or by
// reading every ADC that has DRDY low), the AD7606 frames, and reads one slow
// chip every few ms; call it as often as possible from loop(). fill() runs
// once per sequencer step (1 ms): each ADC channel gets the mean of the
// samples since the last fill, dynamic channels the RMS of the last window
// (rmsWindowMs, sliding: a new value every fifth of it, 10 ms).
//
// Health per channel (ChannelStatus):
//   4-20 mA loop < 3.6 mA -> WireBroken, > 21 mA -> Short
//   0.5-4.5 V ratiometric < 0.25 V -> WireBroken, > 4.75 V -> Short (at the sensor)
//   IT-36 HASS 400-S (differential) ADC at full scale either way -> WireBroken
//   IT-35 ACS724 < 0.1 V -> WireBroken, > 4.9 V or ADC full scale -> Short
//   ET-36 (AMC1311B) < batt.broken_below_v (30 V: live zero, wire / pack / fuse) or
//     negative at the ADC (no high-side supply) -> WireBroken, full scale -> Short
//   NTC open (node at the load / excitation) -> WireBroken, shorted -> Short
//   LP-06 diode open (source at its rail, ADC full scale) -> WireBroken, shorted -> Short
//   ZT-40 pot wiper < 0.1 V -> WireBroken, > 4.9 V -> Short
//   load cell at the ADS1220 full scale -> WireBroken
//   ADXL1001 DC level outside 0.5..4.5 V -> WireBroken / Short; any AD7606 input at full scale -> Short
//   IEPE (PT-28D, VT-33) bias on D.6 / D.7 below dyn.iepe_short_below_v -> Short,
//     above dyn.iepe_open_above_v -> WireBroken (the IEPE signal is AC-coupled,
//     so without this a cut cable would read 0 rms and look healthy)
//   RTD/TC open -> WireBroken, shorted -> Short, other chip fault -> Stale
//   no good sample for adcStaleMs / slowStaleMs -> Stale
//   (a dead chip, CRC errors or a broken SPI bus all end up here)
#pragma once

#include <cstdint>

#include "ad7606.h"
#include "adc_scheduler.h"
#include "ads1220.h"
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
constexpr int kLcCount = 3;    // L.0..L.2
constexpr uint8_t kSlowCount = kRtdCount + kTcCount + kLcCount;  // readSlow()'s round: RTDs, TCs, load cells
constexpr int kDynCount = 8;   // D.0..D.7 (D.6, D.7: IEPE bias read-back)

// How one input becomes an engineering value.
enum class Conditioning : uint8_t {
    NotFitted,    // no sensor: status NotFitted, value 0
    Loop4to20mA,  // current loop through a shunt: value = lo..hi over 4..20 mA
    Ratiometric,  // 0.5..4.5 V sensor on +5V_REF: value = lo..hi over 10..90 % of the supply
    HallOffset,   // single-ended Hall current sensor: value = (Vsensor - zeroV) / vPerUnit
    HallDiff,     // differential Hall (OUT - REF): value = (Vsensor - zeroV) / vPerUnit
    Divider,      // value = volts / divider (battery voltage through an isolation amp)
    Ntc,          // NTC thermistor (Beta model) with a pull-up, through a divider
    Pot,          // potentiometer wiper on +5V_REF: two-point calibration in sensor volts
    PointLevel,   // diode on a current source: wet (1) when its voltage is at or above wetAboveV
    Linear,       // value = scale * volts + offset
    AccelRms,     // AC RMS of the input over a window: value = scale * Vrms
    LoadCellLevel,  // ADS1220 mV/V: value = 0..100 % between emptyMvV and fullMvV
    LoadCellForce,  // ADS1220 mV/V: value = (mV/V - zeroMvV) * scale
};

struct AnalogCal {
    Conditioning kind = Conditioning::NotFitted;
    float shuntOhms = 56.0f;  // Loop4to20mA
    float lo = 0;             // Loop4to20mA: value at 4 mA; Ratiometric: at 0.5 V
    float hi = 0;             // Loop4to20mA: value at 20 mA; Ratiometric: at 4.5 V
    float scale = 1.0f;       // Linear, AccelRms (unit per V), LoadCellForce (unit per mV/V)
    float offset = 0;         // Linear
    float divider = 1.0f;     // ADC volts / sensor volts
    float zeroV = 0;          // HallOffset, HallDiff: sensor output at 0 A
    float vPerUnit = 1.0f;    // HallOffset, HallDiff: sensor volts per A
    float r25 = 10000.0f;     // Ntc: resistance at 25 °C
    float beta = 3950.0f;     // Ntc: Beta [K]
    float pullupOhms = 10000.0f;  // Ntc
    float loadOhms = 0;       // Ntc: divider in parallel with the NTC, 0 = none
    float exciteV = 5.0f;     // Ntc, Pot, Ratiometric: nominal supply (when +5V_REF cannot be read)
    float v0 = 0.5f, value0 = 0;   // Pot: two points, sensor volts -> value
    float v1 = 4.5f, value1 = 0;
    float wetAboveV = 0;      // PointLevel: 0 = not fitted
    float brokenBelowV = 0;   // Divider: sensor volts below this = broken wire (live zero), 0 = off
    float dcLoV = -100.0f;    // AccelRms: healthy DC level (mean) at the sensor
    float dcHiV = 100.0f;
    int8_t biasInput = -1;    // AccelRms on the AD7606: input carrying this IEPE sensor's bias, -1 = none
    float biasDivider = 1.0f; //   ADC volts per bias volt
    float biasShortBelowV = 0;  //   bias below this -> Short, 0 = off
    float biasOpenAboveV = 0;   //   bias above this -> WireBroken, 0 = off
    float emptyMvV = 0, fullMvV = 0;  // LoadCellLevel
    float zeroMvV = 0;        // LoadCellForce
};

// Default scaling for a channel, chosen by its Signal (channels.h) with the
// conditioning values of the limits file (adc.*, hall.*, batt.*, ntc.*,
// lp06.*, tvc.fb*, dyn.*, loadcell.*). These are not abort limits.
AnalogCal defaultCal(uint8_t channel);
// The same with the limits file: its range.TAG is the span of a 4-20 mA or
// ratiometric transmitter, and its conditioning keys set the rest.
AnalogCal defaultCal(uint8_t channel, const Limits& l);

struct FrontendConfig {
    // All five ADS131M08 at 4 kSPS: one CLKIN, one SYNC, one DRDY for all.
    Ads131m08::Config adc[kAdcCount] = {
        {Ads131m08::Osr1024, 0xFF, {}}, {Ads131m08::Osr1024, 0xFF, {}}, {Ads131m08::Osr1024, 0xFF, {}},
        {Ads131m08::Osr1024, 0xFF, {}}, {Ads131m08::Osr1024, 0xFF, {}},
    };
    Max31865::Config rtd{};
    uint8_t rtdThreeWire = 0x45;   // bit n: R.n is 3-wire (R.0 TT-02, R.2 TT-08, R.6 TT-17)
    Max31856::Config tc{};
    uint32_t clkinHz = 8192000;
    // +5V_REF read-back: AFE-S3 input 6, through the 5:1 divider.
    uint8_t refChip = 2;
    uint8_t refInput = 6;
    float refNominalV = 5.0f;
    float refDivider = 0.2f;        // 5:1 (40.0k / 10.0k): 5 V -> 1.0 V (4:1 would be 1.25 V, past full scale)
    float refTolerance = 0.05f;    // read-back outside +-5 % of nominal: the channels on +5V_REF are not healthy
    float refBrokenV = 1.0f;       // read-back below this: its wire or divider is broken (nominal instead)
    uint32_t dynRateHz = 20000;    // AD7606 conversion rate (FAST_CONVST)
    uint16_t adcStaleMs = 20;
    uint16_t slowStaleMs = 500;
    uint16_t rmsWindowMs = 50;
    uint16_t slowPeriodMs = 4;      // one RTD/TC/load cell chip this often (18 chips -> 72 ms round)
    uint16_t retryPeriodMs = 1000;  // re-run begin() on a chip that is not ready
    // After begin() a slow chip is not read for this long: until its first
    // conversion it answers 0 without an error (MAX31856 at 50 Hz: up to
    // ~190 ms, MAX31865 ~70 ms, ADS1220 at 20 SPS 50 ms).
    uint16_t slowFirstMs = 250;
};

class SensorFrontend {
public:
    struct Hardware {
        Ads131m08* adc[kAdcCount] = {};
        Max31865* rtd[kRtdCount] = {};
        Max31856* tc[kTcCount] = {};
        Ads1220* lc[kLcCount] = {};
        Ad7606* dyn = nullptr;
        DigitalOut* syncReset = nullptr;  // shared ADS131M08 SYNC/RESET, active low
        Clock* clock = nullptr;
        // Optional. With it, the ADCs are read by DRDY interrupt + DMA and
        // poll() only drains its frames; without it, poll() reads each ADC
        // whose DRDY is low.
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
    bool lcReady(int i) const { return hw_.lc[i] && hw_.lc[i]->ready(); }
    uint32_t adcSamples(int i) const { return adcSamples_[i]; }
    uint32_t adcBadFrames(int i) const { return adcBadFrames_[i]; }
    uint32_t dynSamples() const { return dynSamples_; }
    // DC mean of AD7606 input `in` over the last RMS window [V at the ADC],
    // and the IEPE bias of `channel` (PT-28D, VT-33) in sensor volts.
    // Both return false until the first window is full.
    bool dynMeanVolts(int in, float& volts) const;
    bool iepeBiasVolts(uint8_t channel, float& volts) const;
    // +5V_REF as read on AFE-S3 (sensor volts), and whether it is in use.
    float refVolts() const { return refAdcV_ / cfg_.refDivider; }
    bool refValid() const { return refValid_; }
    // Read, but not a 5 V reference: ratiometric, pot and NTC channels Stale.
    bool refBad() const { return refBad_; }

    // Where a channel is wired, parsed from its DAQ text. Exposed for the tests.
    enum class Source : uint8_t { None, Adc, Rtd, Tc, Lc, Dyn };
    struct Slot {
        Source source = Source::None;
        uint8_t chip = 0;
        uint8_t input = 0;
    };
    static Slot parseDaq(const char* daq);

private:
    static constexpr uint8_t kRmsBlocks = 5;
    struct RmsBlock {
        double sum = 0;
        double sumSq = 0;
        uint32_t n = 0;
        float peak = 0;
    };
    struct Acc {
        double sum = 0;       // since last fill
        uint32_t n = 0;
        // RMS window, sliding: kRmsBlocks blocks of window / kRmsBlocks
        // samples; the RMS over the last kRmsBlocks full blocks is new every
        // block (10 ms for a 50 ms window).
        RmsBlock blk[kRmsBlocks] = {};  // finished blocks, ring
        RmsBlock cur;                   // block being filled
        uint8_t blkNext = 0;            // ring slot of the next finished block
        uint8_t blkCount = 0;           // finished blocks so far (up to kRmsBlocks)
        float rmsVolts = 0;
        float meanVolts = 0;  // DC level over the window
        float lastPeakVolts = 0;  // largest |v| over the window
        bool haveRms = false;
        float lastVolts = 0;
        uint32_t lastGoodMs = 0;
        bool everGood = false;
        float value = 0;           // RTD/TC/load cell
        uint8_t health = 0;        // RTD/TC/load cell: ChannelStatus
    };

    void beginAdcs(uint32_t nowMs);
    void syncPulse();
    void readAdc(int i, uint32_t nowMs);
    void useFrame(int i, const int32_t raw[Ads131m08::kChannels], uint32_t nowMs);
    void useDyn(const int16_t raw[Ad7606::kChannels], uint32_t nowMs);
    void addRms(Acc& a, double v, uint32_t window);
    uint8_t readyMask() const;
    void readSlow(uint32_t nowMs);
    void beginSlow(uint8_t k, uint32_t nowMs);
    uint32_t nowUs(uint32_t nowMs) const { return hw_.clock ? hw_.clock->micros() : nowMs * 1000u; }
    void conditionAdc(uint8_t c, float volts, Snapshot& snap) const;

    Hardware hw_;
    FrontendConfig cfg_;
    AnalogCal cal_[kChannelCount];
    Source source_[kChannelCount] = {};
    Slot slot_[kChannelCount] = {};
    uint8_t adcMap_[kAdcCount][Ads131m08::kChannels];
    uint8_t rtdMap_[kRtdCount];
    uint8_t tcMap_[kTcCount];
    uint8_t lcMap_[kLcCount];
    uint8_t dynMap_[kDynCount];
    Acc acc_[kChannelCount];
    double refSum_ = 0;
    uint32_t refN_ = 0;
    uint32_t refLastMs_ = 0;
    bool refSeen_ = false;  // refLastMs_ holds a sample's time (0 is a real time after a wrap)
    float refAdcV_ = 0;
    bool refValid_ = false;
    bool refBad_ = false;
    uint32_t adcSamples_[kAdcCount] = {};
    uint32_t adcBadFrames_[kAdcCount] = {};
    uint32_t dynSamples_ = 0;
    double dynWinSum_[kDynCount] = {};  // every AD7606 input, also the ones with no channel (bias)
    uint32_t dynWinN_ = 0;
    float dynMean_[kDynCount] = {};
    bool dynHaveMean_ = false;
    uint32_t lastRetryMs_ = 0;
    uint32_t lastSlowMs_ = 0;
    uint8_t slowNext_ = 0;
    bool slowSettling_[kSlowCount] = {};     // set up, first conversion not awaited yet
    uint32_t slowBeganMs_[kSlowCount] = {};
    // ADS131M08 (sinc3): the first two results after a SYNC are not settled
    // and the chip sends them all the same.
    static constexpr uint8_t kAdcSettleFrames = 2;
    uint8_t adcSettle_[kAdcCount] = {};
};

}  // namespace helios::fw
