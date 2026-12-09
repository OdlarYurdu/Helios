#include "sensor_frontend.h"

#include <cmath>

namespace helios::fw {

namespace {

uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

// Loop limits from ChannelStatus (channels.h).
constexpr float kLoopBrokenMa = 3.6f;
constexpr float kLoopShortMa = 21.0f;

}  // namespace

// Scaling by the channel's Signal (sensor list Rev B), with the conditioning
// values from SequencerConfig (limits file adc.*, hall.*, batt.*, ntc.*).
// All PLACEHOLDER until the boards are drawn:
//   Loop4to20mA   56 Ω shunt (20 mA -> 1.12 V), span = range.TAG
//   Ratiometric   0.5..4.5 V sensor, divider 0.25 to the ADC, span = range.TAG
//   HallHass400   IT-36 LEM HASS 400-S: 2.5 V at 0 A, 1.5625 mV/A, divider 0.36
//   HallAcs724    IT-35 ACS724 0-20 A: 0.5 V at 0 A, 200 mV/A, divider 0.25
//   Divider       ET-36 battery voltage, 1/50
//   Ntc           TT-37/38/39 10k B3950 NTC, 10k pull-up to 2.5 V, divider 0.45
//   Iepe / Accel  vibration RMS (D., stage 2)
//   LoadCell      ADS1220 (L., stage 2): NotFitted
namespace {
AnalogCal calFor(uint8_t channel, float min, float max, const SequencerConfig& k) {
    AnalogCal c;
    if (channel >= kChannelCount) return c;
    switch (kChannels[channel].signal) {
        case Signal::Loop4to20mA:
            c.kind = Conditioning::Loop4to20mA;
            c.shuntOhms = k.loopShuntOhms;
            c.lo = min;
            c.hi = max;
            break;
        case Signal::Ratiometric:
            c.kind = Conditioning::Ratiometric;
            c.divider = k.ratioDivider;
            c.lo = min;
            c.hi = max;
            break;
        case Signal::HallHass400:
            c.kind = Conditioning::HallOffset;
            c.zeroV = k.hass400ZeroV;
            c.vPerUnit = k.hass400VPerA;
            c.divider = k.hass400Divider;
            break;
        case Signal::HallAcs724:
            c.kind = Conditioning::HallOffset;
            c.zeroV = k.acs724ZeroV;
            c.vPerUnit = k.acs724VPerA;
            c.divider = k.acs724Divider;
            break;
        case Signal::Divider:
            c.kind = Conditioning::Divider;
            c.divider = k.batteryDivider;
            break;
        case Signal::Ntc:
            c.kind = Conditioning::Ntc;
            c.r25 = k.ntcR25Ohms;
            c.beta = k.ntcBeta;
            c.pullupOhms = k.ntcPullupOhms;
            c.exciteV = k.ntcExciteV;
            c.divider = k.ntcDivider;
            break;
        case Signal::Iepe:
        case Signal::Accel:
            c.kind = Conditioning::AccelRms;
            c.scale = max / 0.8f;
            break;
        default:
            break;  // NotFitted
    }
    return c;
}

// Sensor-side health limits.
constexpr float kRatioBrokenV = 0.25f;
constexpr float kRatioShortV = 4.75f;
constexpr float kHallBrokenV = 0.1f;
constexpr float kHallShortV = 4.9f;
constexpr float kAdcSaturatedV = 1.19f;     // ADS131M08 full scale is 1.2 V
constexpr float kNtcOpenFraction = 0.98f;   // node above 98 % of the excitation
constexpr float kNtcShortFraction = 0.02f;  // node below 2 %
}  // namespace

AnalogCal defaultCal(uint8_t channel) {
    if (channel >= kChannelCount) return AnalogCal{};
    return calFor(channel, kChannels[channel].min, kChannels[channel].max, SequencerConfig{});
}

AnalogCal defaultCal(uint8_t channel, const Limits& l) {
    if (channel >= kChannelCount) return AnalogCal{};
    return calFor(channel, l.chan[channel].min, l.chan[channel].max, l.cfg);
}

SensorFrontend::Slot SensorFrontend::parseDaq(const char* daq) {
    Slot s;
    if (!daq) return s;
    auto digit = [](char ch) { return ch >= '0' && ch <= '9'; };
    if (daq[0] == 'S' && digit(daq[1]) && daq[2] == '.' && digit(daq[3]) && !daq[4]) {
        const int chip = daq[1] - '1';
        const int in = daq[3] - '0';
        if (chip >= 0 && chip < kAdcCount && in < Ads131m08::kChannels) {
            s = {Source::Adc, static_cast<uint8_t>(chip), static_cast<uint8_t>(in)};
        }
    } else if ((daq[0] == 'D' || daq[0] == 'L' || daq[0] == 'R' || daq[0] == 'T') && daq[1] == '.' &&
               digit(daq[2]) && !daq[3]) {
        const int in = daq[2] - '0';
        if (daq[0] == 'D' || daq[0] == 'L') s = {Source::NoDriver, 0, static_cast<uint8_t>(in)};
        if (daq[0] == 'R' && in < kRtdCount) s = {Source::Rtd, static_cast<uint8_t>(in), 0};
        if (daq[0] == 'T' && in < kTcCount) s = {Source::Tc, static_cast<uint8_t>(in), 0};
    }
    return s;
}

SensorFrontend::SensorFrontend(const Hardware& hw, const FrontendConfig& cfg) : hw_(hw), cfg_(cfg) {
    for (auto& chip : adcMap_)
        for (auto& m : chip) m = kNoChannel;
    for (auto& m : rtdMap_) m = kNoChannel;
    for (auto& m : tcMap_) m = kNoChannel;

    for (uint8_t c = 0; c < kChannelCount; ++c) {
        cal_[c] = defaultCal(c);
        const Slot s = parseDaq(kChannels[c].daq);
        source_[c] = s.source;
        switch (s.source) {
            case Source::Adc: adcMap_[s.chip][s.input] = c; break;
            case Source::Rtd: rtdMap_[s.chip] = c; break;
            case Source::Tc: tcMap_[s.chip] = c; break;
            case Source::None:
            case Source::NoDriver: break;
        }
    }
}

void SensorFrontend::setCal(uint8_t channel, const AnalogCal& cal) {
    if (channel < kChannelCount) cal_[channel] = cal;
}

uint32_t SensorFrontend::rmsWindowSamples(int adc) const {
    const uint32_t rate = cfg_.clkinHz / 2 / Ads131m08::osrRatio(cfg_.adc[adc].osr);
    const uint32_t n = rate * cfg_.rmsWindowMs / 1000;
    return n < 2 ? 2 : n;
}

void SensorFrontend::syncPulse() {
    if (!hw_.syncReset || !hw_.clock) return;
    // Low for more than one and fewer than 2048 CLKIN periods = SYNC
    // (0.12 µs .. 250 µs at 8.192 MHz).
    hw_.syncReset->write(false);
    hw_.clock->delayMicros(10);
    hw_.syncReset->write(true);
}

uint8_t SensorFrontend::readyMask() const {
    uint8_t m = 0;
    for (int i = 0; i < kAdcCount; ++i)
        if (adcReady(i)) m = static_cast<uint8_t>(m | (1u << i));
    return m;
}

void SensorFrontend::beginAdcs(uint32_t nowMs) {
    // The bus is ours while the scheduler is stopped.
    if (hw_.scheduler) hw_.scheduler->stop();
    for (int i = 0; i < kAdcCount; ++i) {
        if (hw_.adc[i] && !hw_.adc[i]->ready()) hw_.adc[i]->begin(cfg_.adc[i]);
    }
    syncPulse();
    if (hw_.scheduler) {
        // Frames still in the ring came before the re-sync: drop them.
        AdcScheduler::Frame f;
        while (hw_.scheduler->pop(f)) {
        }
        hw_.scheduler->setEnabled(readyMask());
        hw_.scheduler->start();
    }
    lastRetryMs_ = nowMs;
    lastFastMs_ = nowMs;
}

void SensorFrontend::begin(uint32_t nowMs) {
    if (hw_.syncReset && hw_.clock) {
        // Low for longer than 2048 CLKIN periods = hard reset of all of them.
        hw_.syncReset->write(false);
        hw_.clock->delayMicros(1000);
        hw_.syncReset->write(true);
        hw_.clock->delayMicros(1000);
    }
    beginAdcs(nowMs);
    for (int i = 0; i < kRtdCount; ++i)
        if (hw_.rtd[i]) hw_.rtd[i]->begin(cfg_.rtd);
    for (int i = 0; i < kTcCount; ++i)
        if (hw_.tc[i]) hw_.tc[i]->begin(cfg_.tc);
    lastSlowMs_ = nowMs;
}

void SensorFrontend::readAdc(int i, uint32_t nowMs) {
    int32_t raw[Ads131m08::kChannels];
    if (hw_.adc[i]->readFrame(raw)) {
        useFrame(i, raw, nowMs);
    } else {
        ++adcBadFrames_[i];
    }
}

void SensorFrontend::useFrame(int i, const int32_t raw[Ads131m08::kChannels], uint32_t nowMs) {
    Ads131m08& adc = *hw_.adc[i];
    ++adcSamples_[i];
    const uint32_t window = rmsWindowSamples(i);
    for (int in = 0; in < Ads131m08::kChannels; ++in) {
        const uint8_t c = adcMap_[i][in];
        if (c == kNoChannel) continue;
        Acc& a = acc_[c];
        const double v = adc.volts(raw[in], in);
        a.sum += v;
        ++a.n;
        a.lastVolts = static_cast<float>(v);
        a.lastGoodMs = nowMs;
        a.everGood = true;
        if (cal_[c].kind == Conditioning::AccelRms) {
            a.wSum += v;
            a.wSumSq += v * v;
            if (++a.wN >= window) {
                const double mean = a.wSum / a.wN;
                const double var = a.wSumSq / a.wN - mean * mean;
                a.rmsVolts = static_cast<float>(std::sqrt(var > 0 ? var : 0));
                a.haveRms = true;
                a.wSum = a.wSumSq = 0;
                a.wN = 0;
            }
        }
    }
}

void SensorFrontend::readSlow(uint32_t nowMs) {
    // One chip per call, RTDs then thermocouples, round robin.
    const uint8_t total = kRtdCount + kTcCount;
    for (uint8_t tries = 0; tries < total; ++tries) {
        const uint8_t k = slowNext_;
        slowNext_ = static_cast<uint8_t>((slowNext_ + 1) % total);
        uint8_t c = kNoChannel;
        bool valid = false;
        float value = 0;
        ChannelStatus health = ChannelStatus::Stale;
        if (k < kRtdCount) {
            Max31865* chip = hw_.rtd[k];
            c = rtdMap_[k];
            if (!chip || c == kNoChannel) continue;
            if (!chip->ready()) return;  // retried in poll()
            const Max31865::Reading r = chip->read();
            valid = r.valid;
            value = r.tempC;
            switch (r.health) {
                case Max31865::Health::Ok: health = ChannelStatus::Ok; break;
                case Max31865::Health::Open: health = ChannelStatus::WireBroken; break;
                case Max31865::Health::Short: health = ChannelStatus::Short; break;
                case Max31865::Health::Fault: health = ChannelStatus::Stale; break;
            }
        } else {
            Max31856* chip = hw_.tc[k - kRtdCount];
            c = tcMap_[k - kRtdCount];
            if (!chip || c == kNoChannel) continue;
            if (!chip->ready()) return;
            const Max31856::Reading r = chip->read();
            valid = r.valid;
            value = r.tempC;
            switch (r.health) {
                case Max31856::Health::Ok: health = ChannelStatus::Ok; break;
                case Max31856::Health::Open: health = ChannelStatus::WireBroken; break;
                case Max31856::Health::Short: health = ChannelStatus::Short; break;
                case Max31856::Health::Fault: health = ChannelStatus::Stale; break;
            }
        }
        if (valid) {
            Acc& a = acc_[c];
            a.value = value;
            a.health = st(health);
            a.lastGoodMs = nowMs;
            a.everGood = true;
        }
        return;
    }
}

void SensorFrontend::poll(uint32_t nowMs) {
    if (AdcScheduler* sch = hw_.scheduler) {
        sch->service(nowMs - lastFastMs_ > 2);
        AdcScheduler::Frame f;
        int32_t raw[Ads131m08::kChannels];
        while (sch->pop(f)) {
            Ads131m08* adc = f.chip < kAdcCount ? hw_.adc[f.chip] : nullptr;
            if (!adc) continue;
            if (adc->parseFrame(f.bytes, raw)) {
                useFrame(f.chip, raw, nowMs);
                if (f.chip == kFastAdc) lastFastMs_ = nowMs;
            } else {
                ++adcBadFrames_[f.chip];
            }
        }
        // A chip that reported a reset is no longer read until begin() again.
        sch->setEnabled(readyMask());
    } else {
        for (int i = 0; i < kAdcCount; ++i) {
            Ads131m08* adc = hw_.adc[i];
            if (adc && adc->ready() && adc->dataReady()) readAdc(i, nowMs);
        }
    }

    if (nowMs - lastSlowMs_ >= cfg_.slowPeriodMs) {
        lastSlowMs_ = nowMs;
        readSlow(nowMs);
    }

    if (nowMs - lastRetryMs_ >= cfg_.retryPeriodMs) {
        lastRetryMs_ = nowMs;
        bool adcDown = false;
        for (int i = 0; i < kAdcCount; ++i) adcDown |= hw_.adc[i] && !hw_.adc[i]->ready();
        if (adcDown) beginAdcs(nowMs);
        for (int i = 0; i < kRtdCount; ++i)
            if (hw_.rtd[i] && !hw_.rtd[i]->ready()) hw_.rtd[i]->begin(cfg_.rtd);
        for (int i = 0; i < kTcCount; ++i)
            if (hw_.tc[i] && !hw_.tc[i]->ready()) hw_.tc[i]->begin(cfg_.tc);
    }
}

void SensorFrontend::fill(Snapshot& snap, uint32_t nowMs) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const Source src = source_[c];
        if (src == Source::None) continue;  // not ours (pulse, Teensy ADC, CAN, calculated)
        Acc& a = acc_[c];
        const AnalogCal& cal = cal_[c];

        // No driver (stage 2), no chip on this PCU (no chip select), or no
        // sensor: never a made-up value.
        const Slot sl = parseDaq(kChannels[c].daq);
        const bool noChip = src == Source::NoDriver || (src == Source::Adc && !hw_.adc[sl.chip]) ||
                            (src == Source::Rtd && !hw_.rtd[sl.chip]) || (src == Source::Tc && !hw_.tc[sl.chip]);
        if (noChip || (src == Source::Adc && cal.kind == Conditioning::NotFitted)) {
            snap.value[c] = 0;
            snap.status[c] = st(ChannelStatus::NotFitted);
            a.sum = 0;
            a.n = 0;
            continue;
        }

        const uint16_t staleMs = src == Source::Adc ? cfg_.adcStaleMs : cfg_.slowStaleMs;
        if (!a.everGood || nowMs - a.lastGoodMs > staleMs) {
            snap.status[c] = st(ChannelStatus::Stale);  // keep the last value for display
            continue;
        }

        if (src != Source::Adc) {
            snap.value[c] = a.value;
            snap.status[c] = a.health;
            continue;
        }

        const float volts = a.n ? static_cast<float>(a.sum / a.n) : a.lastVolts;
        a.sum = 0;
        a.n = 0;
        switch (cal.kind) {
            case Conditioning::Loop4to20mA: {
                const float mA = volts / cal.shuntOhms * 1000.0f;
                snap.value[c] = cal.lo + (mA - 4.0f) / 16.0f * (cal.hi - cal.lo);
                snap.status[c] = st(mA < kLoopBrokenMa  ? ChannelStatus::WireBroken
                                    : mA > kLoopShortMa ? ChannelStatus::Short
                                                        : ChannelStatus::Ok);
                break;
            }
            case Conditioning::Ratiometric: {
                const float vs = cal.divider > 0 ? volts / cal.divider : 0.0f;
                snap.value[c] = cal.lo + (vs - 0.5f) / 4.0f * (cal.hi - cal.lo);
                snap.status[c] = st(vs < kRatioBrokenV  ? ChannelStatus::WireBroken
                                    : vs > kRatioShortV ? ChannelStatus::Short
                                                        : ChannelStatus::Ok);
                break;
            }
            case Conditioning::HallOffset: {
                const float vs = cal.divider > 0 ? volts / cal.divider : 0.0f;
                snap.value[c] = cal.vPerUnit != 0 ? (vs - cal.zeroV) / cal.vPerUnit : 0.0f;
                // Above the range the divider drives the ADC into its
                // full scale before the sensor reaches its 4.9 V rail.
                snap.status[c] = st(vs < kHallBrokenV                               ? ChannelStatus::WireBroken
                                    : vs > kHallShortV || volts >= kAdcSaturatedV ? ChannelStatus::Short
                                                                                  : ChannelStatus::Ok);
                break;
            }
            case Conditioning::Divider:
                snap.value[c] = cal.divider > 0 ? volts / cal.divider : 0.0f;
                snap.status[c] = st(ChannelStatus::Ok);
                break;
            case Conditioning::Ntc: {
                const float vn = cal.divider > 0 ? volts / cal.divider : 0.0f;
                if (vn >= kNtcOpenFraction * cal.exciteV) {
                    snap.status[c] = st(ChannelStatus::WireBroken);
                } else if (vn <= kNtcShortFraction * cal.exciteV) {
                    snap.status[c] = st(ChannelStatus::Short);
                } else {
                    const float r = cal.pullupOhms * vn / (cal.exciteV - vn);
                    const float invT = 1.0f / 298.15f + std::log(r / cal.r25) / cal.beta;
                    snap.value[c] = 1.0f / invT - 273.15f;
                    snap.status[c] = st(ChannelStatus::Ok);
                }
                break;
            }
            case Conditioning::Linear:
                snap.value[c] = cal.scale * volts + cal.offset;
                snap.status[c] = st(ChannelStatus::Ok);
                break;
            case Conditioning::AccelRms:
                if (!a.haveRms) {
                    snap.status[c] = st(ChannelStatus::Stale);  // first window not full yet
                } else {
                    snap.value[c] = cal.scale * a.rmsVolts;
                    snap.status[c] = st(ChannelStatus::Ok);
                }
                break;
            case Conditioning::NotFitted:
                break;
        }
    }
}

}  // namespace helios::fw
