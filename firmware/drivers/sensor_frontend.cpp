#include "sensor_frontend.h"

#include <cmath>

namespace helios::fw {

namespace {

uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

// Loop limits from ChannelStatus (channels.h).
constexpr float kLoopBrokenMa = 3.6f;
constexpr float kLoopShortMa = 21.0f;

}  // namespace

// PLACEHOLDER scaling until the sensor models are chosen (HEL1-ELEC-002 §5.2):
//   pressure, level, flow, thrust  4–20 mA transmitter, span = display range,
//                                  47 Ω 0.1 % shunt (20 mA -> 0.94 V)
//   battery voltage                divider, 1 V at the top of the display range
//   battery / igniter current      Hall sensor, 1 V at the top of the range
//   vibration                      IEPE conditioner, 0.8 V peak-equivalent
//                                  at the top of the display range (RMS)
namespace {
AnalogCal calFor(uint8_t channel, float min, float max) {
    AnalogCal c;
    if (channel >= kChannelCount) return c;
    const ChannelInfo& info = kChannels[channel];
    switch (info.unit) {
        case Unit::Bar:
        case Unit::BarA:
        case Unit::Percent:
        case Unit::Lps:
        case Unit::KN:
            c.kind = Conditioning::Loop4to20mA;
            c.shuntOhms = 47.0f;
            c.lo = min;
            c.hi = max;
            break;
        case Unit::GRms:
            c.kind = Conditioning::AccelRms;
            c.scale = max / 0.8f;
            break;
        case Unit::V:
        case Unit::A:
        default:
            c.kind = Conditioning::Linear;
            c.scale = max / 1.0f;
            c.offset = 0;
            break;
    }
    return c;
}
}  // namespace

AnalogCal defaultCal(uint8_t channel) {
    if (channel >= kChannelCount) return AnalogCal{};
    return calFor(channel, kChannels[channel].min, kChannels[channel].max);
}

AnalogCal defaultCal(uint8_t channel, const Limits& l) {
    if (channel >= kChannelCount) return AnalogCal{};
    return calFor(channel, l.chan[channel].min, l.chan[channel].max);
}

SensorFrontend::Slot SensorFrontend::parseDaq(const char* daq) {
    Slot s;
    if (!daq) return s;
    auto digit = [](char ch) { return ch >= '0' && ch <= '9'; };
    if (daq[0] == 'S' && digit(daq[1]) && daq[2] == '.' && digit(daq[3]) && !daq[4]) {
        const int chip = daq[1] - '1';
        const int in = daq[3] - '0';
        if (chip >= 0 && chip < 3 && in < Ads131m08::kChannels) {
            s = {Source::Adc, static_cast<uint8_t>(chip), static_cast<uint8_t>(in)};
        }
    } else if ((daq[0] == 'F' || daq[0] == 'R' || daq[0] == 'T') && daq[1] == '.' && digit(daq[2]) && !daq[3]) {
        const int in = daq[2] - '0';
        if (daq[0] == 'F' && in < Ads131m08::kChannels) s = {Source::Adc, 3, static_cast<uint8_t>(in)};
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
            case Source::None: break;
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
        // Low for longer than 2048 CLKIN periods = hard reset of all four.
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
        constexpr int kFast = kAdcCount - 1;  // F
        sch->service(nowMs - lastFastMs_ > 2);
        AdcScheduler::Frame f;
        int32_t raw[Ads131m08::kChannels];
        while (sch->pop(f)) {
            Ads131m08* adc = f.chip < kAdcCount ? hw_.adc[f.chip] : nullptr;
            if (!adc) continue;
            if (adc->parseFrame(f.bytes, raw)) {
                useFrame(f.chip, raw, nowMs);
                if (f.chip == kFast) lastFastMs_ = nowMs;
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
        if (src == Source::None) continue;  // not ours (pulse, Teensy ADC, CAN)
        Acc& a = acc_[c];
        const AnalogCal& cal = cal_[c];

        if (src == Source::Adc && cal.kind == Conditioning::NotFitted) {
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
