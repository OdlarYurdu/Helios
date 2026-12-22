#include "sensor_frontend.h"

#include <cmath>

namespace helios::fw {

namespace {

uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }

// Loop limits from ChannelStatus (channels.h).
constexpr float kLoopBrokenMa = 3.6f;
constexpr float kLoopShortMa = 21.0f;

// Sensor-side health limits.
constexpr float kRatioBrokenV = 0.25f;
constexpr float kRatioShortV = 4.75f;
constexpr float kHallBrokenV = 0.1f;
constexpr float kHallShortV = 4.9f;
constexpr float kAdcSaturatedV = 1.19f;   // ADS131M08 full scale is 1.2 V
constexpr float kIsoBrokenV = -0.02f;     // AMC1311B without its high-side supply goes negative
constexpr float kPotBrokenV = 0.1f;       // wiper open: the divider pulls it to 0 V
constexpr float kPotShortV = 4.9f;
constexpr float kDiodeShortV = 0.2f;
constexpr float kDynSaturatedV = 4.95f;   // AD7606 +-5 V range
constexpr float kNtcOpenFraction = 0.98f;
constexpr float kNtcShortFraction = 0.02f;

float clampDiv(float d) { return d > 0 ? d : 1.0f; }

// Scaling by the channel's Signal (wiring schematic Rev B.4), with the
// conditioning values from SequencerConfig (limits file):
//   Loop4to20mA   56 Ω shunt (20 mA -> 1.12 V), span = range.TAG
//   Ratiometric   0.5..4.5 V sensor on +5V_REF, 4:1 divider, span = range.TAG
//   HallHass400   IT-36 LEM HASS 400-S, OUT - REF differential, 2:1 divider
//   HallAcs724    IT-35 ACS724 0-20 A: 0.5 V at 0 A, 200 mV/A, 4:1 divider
//   Divider       ET-36 battery voltage, x0.02 + AMC1311B
//   Ntc           TT-38/39 10k B3950 NTC, 10k pull-up to +5V_REF, 4:1 divider
//                 (40k load in parallel with the NTC)
//   Pot           ZT-40 servo feedback wiper on +5V_REF, 4:1 divider
//   PointLevel    LP-06 1N4148 diode on 100 µA, 4:1 divider
//   Iepe / Accel  AD7606 +-5 V: PT-28D bar, VT-33 g (IEPE), VT-12/19 g (ADXL1001);
//                 IEPE bias on D.6 / D.7 through R70 / R71 (dyn.iepe_bias_divider)
//   LoadCell      ADS1220 mV/V: LT-06/09 % between empty and full, WT-34 kN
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
            c.kind = Conditioning::HallDiff;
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
            c.brokenBelowV = k.batteryBrokenBelowV;
            break;
        case Signal::Ntc:
            c.kind = Conditioning::Ntc;
            c.r25 = k.ntcR25Ohms;
            c.beta = k.ntcBeta;
            c.pullupOhms = k.ntcPullupOhms;
            c.loadOhms = k.ntcLoadOhms;
            c.exciteV = k.ntcExciteV;
            c.divider = k.ntcDivider;
            break;
        case Signal::Pot: {
            const int i = channel == ch::ZT40_2 ? 1 : 0;
            c.kind = Conditioning::Pot;
            c.divider = k.ratioDivider;
            c.v0 = k.tvcFbVoltsAtMinus10[i];
            c.value0 = -10.0f;
            c.v1 = k.tvcFbVoltsAtPlus10[i];
            c.value1 = 10.0f;
            break;
        }
        case Signal::PointLevel:
            c.kind = k.lp06WetAboveV > 0 ? Conditioning::PointLevel : Conditioning::NotFitted;
            c.divider = k.ratioDivider;
            c.wetAboveV = k.lp06WetAboveV;
            break;
        case Signal::Iepe:
            c.kind = Conditioning::AccelRms;
            c.scale = channel == ch::PT28D ? 1000.0f / k.pt28dMvPerBar : 1000.0f / k.vt33MvPerG;
            c.biasInput = channel == ch::PT28D ? 6 : 7;  // Rev B.3: R70 -> D.6, R71 -> D.7
            c.biasDivider = k.iepeBiasDivider;
            c.biasShortBelowV = k.iepeShortBelowV;
            c.biasOpenAboveV = k.iepeOpenAboveV;
            break;
        case Signal::Accel:
            c.kind = Conditioning::AccelRms;
            c.scale = 1000.0f / k.adxlMvPerG;
            c.dcLoV = 0.5f;  // ADXL1001 sits at 2.5 V; no supply or open = 0 V
            c.dcHiV = 4.5f;
            break;
        case Signal::LoadCell:
            if (channel == ch::WT34) {
                c.kind = k.wt34KnPerMvV > 0 ? Conditioning::LoadCellForce : Conditioning::NotFitted;
                c.zeroMvV = k.wt34ZeroMvV;
                c.scale = k.wt34KnPerMvV;
            } else {
                const bool lox = channel == ch::LT06;
                c.emptyMvV = lox ? k.lt06EmptyMvV : k.lt09EmptyMvV;
                c.fullMvV = lox ? k.lt06FullMvV : k.lt09FullMvV;
                c.kind = std::fabs(c.fullMvV - c.emptyMvV) > 1e-4f ? Conditioning::LoadCellLevel : Conditioning::NotFitted;
            }
            break;
        default:
            break;  // NotFitted
    }
    return c;
}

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
        if (daq[0] == 'D' && in < kDynCount) s = {Source::Dyn, 0, static_cast<uint8_t>(in)};
        if (daq[0] == 'L' && in < kLcCount) s = {Source::Lc, static_cast<uint8_t>(in), 0};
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
    for (auto& m : lcMap_) m = kNoChannel;
    for (auto& m : dynMap_) m = kNoChannel;

    for (uint8_t c = 0; c < kChannelCount; ++c) {
        cal_[c] = defaultCal(c);
        const Slot s = parseDaq(kChannels[c].daq);
        slot_[c] = s;
        source_[c] = s.source;
        switch (s.source) {
            case Source::Adc: adcMap_[s.chip][s.input] = c; break;
            case Source::Rtd: rtdMap_[s.chip] = c; break;
            case Source::Tc: tcMap_[s.chip] = c; break;
            case Source::Lc: lcMap_[s.chip] = c; break;
            case Source::Dyn: dynMap_[s.input] = c; break;
            case Source::None: break;
        }
    }
}

void SensorFrontend::setCal(uint8_t channel, const AnalogCal& cal) {
    if (channel < kChannelCount) cal_[channel] = cal;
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
    lastRetryMs_ = nowMs;
    // The bus is ours while the scheduler is stopped (not when it is stuck).
    if (hw_.scheduler && !hw_.scheduler->stop()) return;
    for (int i = 0; i < kAdcCount; ++i) {
        if (hw_.adc[i] && !hw_.adc[i]->ready()) hw_.adc[i]->begin(cfg_.adc[i]);
    }
    syncPulse();
    for (auto& n : adcSettle_) n = kAdcSettleFrames;
    if (hw_.scheduler) {
        // Frames still in the ring came before the re-sync: drop them.
        AdcScheduler::Frame f;
        while (hw_.scheduler->pop(f)) {
        }
        hw_.scheduler->setEnabled(readyMask());
        hw_.scheduler->start(nowUs(nowMs));
    }
}

// Set up (again) the slow chip k of readSlow()'s round. Its data register
// holds 0 (0 °C, 0 mV/V: a healthy-looking value) until the first conversion.
void SensorFrontend::beginSlow(uint8_t k, uint32_t nowMs) {
    if (k < kRtdCount) {
        if (!hw_.rtd[k] || hw_.rtd[k]->ready()) return;
        Max31865::Config c = cfg_.rtd;
        c.threeWire = (cfg_.rtdThreeWire >> k) & 1u;
        hw_.rtd[k]->begin(c);
    } else if (k < kRtdCount + kTcCount) {
        Max31856* tc = hw_.tc[k - kRtdCount];
        if (!tc || tc->ready()) return;
        tc->begin(cfg_.tc);
    } else {
        Ads1220* lc = hw_.lc[k - kRtdCount - kTcCount];
        if (!lc || lc->ready()) return;
        lc->begin();
    }
    slowSettling_[k] = true;
    slowBeganMs_[k] = nowMs;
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
    for (uint8_t k = 0; k < kSlowCount; ++k) beginSlow(k, nowMs);
    if (hw_.dyn) hw_.dyn->start();
    lastSlowMs_ = nowMs;
}

void SensorFrontend::readAdc(int i, uint32_t nowMs) {
    int32_t raw[Ads131m08::kChannels];
    const uint32_t stale = hw_.adc[i]->staleFrames();
    if (hw_.adc[i]->readFrame(raw)) {
        useFrame(i, raw, nowMs);
    } else if (hw_.adc[i]->staleFrames() == stale) {  // not "bad": read twice, or CLKIN stopped
        ++adcBadFrames_[i];
    }
}

// Sliding RMS: the window is kRmsBlocks blocks; each finished block gives a
// new RMS, mean and peak over the last kRmsBlocks blocks. A redline with a
// 20 ms hold on a 50 ms window then sees a burst one block (10 ms) after it
// starts, not only at the end of a fixed 50 ms block.
void SensorFrontend::addRms(Acc& a, double v, uint32_t window) {
    uint32_t blockN = window / kRmsBlocks;
    if (blockN < 1) blockN = 1;
    a.cur.sum += v;
    a.cur.sumSq += v * v;
    const float av = static_cast<float>(std::fabs(v));
    if (av > a.cur.peak) a.cur.peak = av;
    if (++a.cur.n < blockN) return;
    a.blk[a.blkNext] = a.cur;
    a.blkNext = static_cast<uint8_t>((a.blkNext + 1) % kRmsBlocks);
    if (a.blkCount < kRmsBlocks) ++a.blkCount;
    a.cur = RmsBlock{};
    if (a.blkCount < kRmsBlocks) return;  // first window not full yet
    RmsBlock t;
    for (const RmsBlock& b : a.blk) {
        t.sum += b.sum;
        t.sumSq += b.sumSq;
        t.n += b.n;
        if (b.peak > t.peak) t.peak = b.peak;
    }
    const double mean = t.sum / t.n;
    const double var = t.sumSq / t.n - mean * mean;
    a.rmsVolts = static_cast<float>(std::sqrt(var > 0 ? var : 0));
    a.meanVolts = static_cast<float>(mean);
    a.lastPeakVolts = t.peak;
    a.haveRms = true;
}

void SensorFrontend::useFrame(int i, const int32_t raw[Ads131m08::kChannels], uint32_t nowMs) {
    Ads131m08& adc = *hw_.adc[i];
    ++adcSamples_[i];
    if (adcSettle_[i]) {  // the filter still holds samples from before the SYNC
        --adcSettle_[i];
        return;
    }
    if (i == cfg_.refChip && cfg_.refInput < Ads131m08::kChannels) {
        refSum_ += adc.volts(raw[cfg_.refInput], cfg_.refInput);
        ++refN_;
        refLastMs_ = nowMs;
        refSeen_ = true;
    }
    uint32_t window = cfg_.clkinHz / 2 / Ads131m08::osrRatio(cfg_.adc[i].osr) * cfg_.rmsWindowMs / 1000;
    if (window < 2) window = 2;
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
        if (cal_[c].kind == Conditioning::AccelRms) addRms(a, v, window);
    }
}

bool SensorFrontend::dynMeanVolts(int in, float& volts) const {
    if (in < 0 || in >= kDynCount || !dynHaveMean_) return false;
    volts = dynMean_[in];
    return true;
}

bool SensorFrontend::iepeBiasVolts(uint8_t channel, float& volts) const {
    if (channel >= kChannelCount) return false;
    const AnalogCal& cal = cal_[channel];
    if (cal.biasInput < 0 || !dynMeanVolts(cal.biasInput, volts)) return false;
    volts /= clampDiv(cal.biasDivider);
    return true;
}

void SensorFrontend::useDyn(const int16_t raw[Ad7606::kChannels], uint32_t nowMs) {
    ++dynSamples_;
    uint32_t window = cfg_.dynRateHz * cfg_.rmsWindowMs / 1000;
    if (window < 2) window = 2;
    // DC mean of every input (the bias inputs D.6 / D.7 have no channel).
    for (int in = 0; in < kDynCount; ++in) dynWinSum_[in] += Ad7606::volts(raw[in]);
    if (++dynWinN_ >= window) {
        for (int in = 0; in < kDynCount; ++in) {
            dynMean_[in] = static_cast<float>(dynWinSum_[in] / dynWinN_);
            dynWinSum_[in] = 0;
        }
        dynWinN_ = 0;
        dynHaveMean_ = true;
    }
    for (int in = 0; in < kDynCount; ++in) {
        const uint8_t c = dynMap_[in];
        if (c == kNoChannel) continue;
        Acc& a = acc_[c];
        const double v = Ad7606::volts(raw[in]);
        a.lastVolts = static_cast<float>(v);
        a.lastGoodMs = nowMs;
        a.everGood = true;
        addRms(a, v, window);
    }
}

void SensorFrontend::readSlow(uint32_t nowMs) {
    // One chip per call, RTDs, thermocouples, then load cells, round robin.
    for (uint8_t tries = 0; tries < kSlowCount; ++tries) {
        const uint8_t k = slowNext_;
        slowNext_ = static_cast<uint8_t>((slowNext_ + 1) % kSlowCount);
        if (slowSettling_[k]) {
            if (nowMs - slowBeganMs_[k] < cfg_.slowFirstMs) continue;  // no conversion yet
            slowSettling_[k] = false;
        }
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
        } else if (k < kRtdCount + kTcCount) {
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
        } else {
            Ads1220* chip = hw_.lc[k - kRtdCount - kTcCount];
            c = lcMap_[k - kRtdCount - kTcCount];
            if (!chip || c == kNoChannel) continue;
            if (!chip->ready()) return;
            const Ads1220::Reading r = chip->read();
            valid = r.valid;
            value = r.mvPerV;
            health = r.saturated ? ChannelStatus::WireBroken : ChannelStatus::Ok;
        }
        // A read is two transfers for some chips. If SPI1 was lost between them
        // the second one is all zeros: a healthy-looking 0 °C or 0 mV/V.
        if (hw_.scheduler && hw_.scheduler->stuck()) return;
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
        sch->service(nowUs(nowMs));
        AdcScheduler::Frame f;
        int32_t raw[Ads131m08::kChannels];
        while (sch->pop(f)) {
            Ads131m08* adc = f.chip < kAdcCount ? hw_.adc[f.chip] : nullptr;
            if (!adc) continue;
            const uint32_t stale = adc->staleFrames();
            if (adc->parseFrame(f.bytes, raw)) {
                useFrame(f.chip, raw, nowMs);
            } else if (adc->staleFrames() == stale) {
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

    if (hw_.dyn) {
        int16_t raw[Ad7606::kChannels];
        while (hw_.dyn->pop(raw)) useDyn(raw, nowMs);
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
        for (uint8_t k = 0; k < kSlowCount; ++k) beginSlow(k, nowMs);
    }
}

// One ADS131M08 channel: the mean ADC volts since the last fill -> value, status.
void SensorFrontend::conditionAdc(uint8_t c, float volts, Snapshot& snap) const {
    const AnalogCal& cal = cal_[c];
    float& value = snap.value[c];
    uint8_t& status = snap.status[c];
    const float div = clampDiv(cal.divider);
    // The supply as it would read through this channel's divider: measured
    // on AFE-S3 input 6 when that is healthy, else nominal.
    const float supplyAdcV = (refValid_ ? refAdcV_ / cfg_.refDivider : cal.exciteV) * div;
    const float ratio = supplyAdcV > 0 ? volts / supplyAdcV : 0.0f;
    const bool saturated = std::fabs(volts) >= kAdcSaturatedV;
    switch (cal.kind) {
        case Conditioning::Loop4to20mA: {
            const float mA = volts / cal.shuntOhms * 1000.0f;
            value = cal.lo + (mA - 4.0f) / 16.0f * (cal.hi - cal.lo);
            status = st(mA < kLoopBrokenMa ? ChannelStatus::WireBroken
                        : mA > kLoopShortMa ? ChannelStatus::Short
                                            : ChannelStatus::Ok);
            break;
        }
        case Conditioning::Ratiometric: {
            const float vs = ratio * cal.exciteV;  // as if the supply were exactly nominal
            value = cal.lo + (vs - 0.5f) / 4.0f * (cal.hi - cal.lo);
            status = st(vs < kRatioBrokenV ? ChannelStatus::WireBroken
                        : vs > kRatioShortV || saturated ? ChannelStatus::Short
                                                         : ChannelStatus::Ok);
            break;
        }
        case Conditioning::HallOffset: {
            const float vs = volts / div;
            value = cal.vPerUnit != 0 ? (vs - cal.zeroV) / cal.vPerUnit : 0.0f;
            // Above the range the divider drives the ADC into its full scale
            // before the sensor reaches its 4.9 V rail.
            status = st(vs < kHallBrokenV ? ChannelStatus::WireBroken
                        : vs > kHallShortV || saturated ? ChannelStatus::Short
                                                        : ChannelStatus::Ok);
            break;
        }
        case Conditioning::HallDiff: {
            // A broken OUT or REF wire leaves one leg at 0 V: the difference
            // is +-1.25 V at the ADC, past its full scale either way. (A lost
            // sensor supply reads 0 A: ET-36 and the VESC show the load.)
            const float vs = volts / div;
            value = cal.vPerUnit != 0 ? (vs - cal.zeroV) / cal.vPerUnit : 0.0f;
            status = st(saturated ? ChannelStatus::WireBroken : ChannelStatus::Ok);
            break;
        }
        case Conditioning::Divider:
            // Live zero: the pack is measured after its fuse and before K1,
            // so 0 V is never a healthy reading (ELEC-002 Rev C.5 §6.2.1).
            // Below brokenBelowV: divider wire broken, pack unplugged or
            // fuse blown. Below kIsoBrokenV: AMC1311B lost its high-side supply.
            value = volts / div;
            status = st(volts < kIsoBrokenV || value < cal.brokenBelowV ? ChannelStatus::WireBroken
                        : saturated                                     ? ChannelStatus::Short
                                                                        : ChannelStatus::Ok);
            break;
        case Conditioning::Ntc: {
            // ratio = node / excitation. The divider (loadOhms) sits in
            // parallel with the NTC: an open NTC leaves only the divider.
            const float q = ratio;
            if (saturated || q >= 0.995f) {
                status = st(ChannelStatus::WireBroken);
                break;
            }
            if (q <= kNtcShortFraction) {
                status = st(ChannelStatus::Short);
                break;
            }
            const float reff = cal.pullupOhms * q / (1.0f - q);
            float r = reff;
            if (cal.loadOhms > 0) {
                if (reff >= 0.95f * cal.loadOhms) {
                    status = st(ChannelStatus::WireBroken);
                    break;
                }
                r = reff * cal.loadOhms / (cal.loadOhms - reff);
            } else if (q >= kNtcOpenFraction) {
                status = st(ChannelStatus::WireBroken);
                break;
            }
            const float invT = 1.0f / 298.15f + std::log(r / cal.r25) / cal.beta;
            value = 1.0f / invT - 273.15f;
            status = st(ChannelStatus::Ok);
            break;
        }
        case Conditioning::Pot: {
            const float vs = ratio * cal.exciteV;
            const float span = cal.v1 - cal.v0;
            value = span != 0.0f ? cal.value0 + (vs - cal.v0) * (cal.value1 - cal.value0) / span : cal.value0;
            status = st(vs < kPotBrokenV ? ChannelStatus::WireBroken
                        : vs > kPotShortV || saturated ? ChannelStatus::Short
                                                       : ChannelStatus::Ok);
            break;
        }
        case Conditioning::PointLevel: {
            // An open diode lets the current source run to its rail: the ADC
            // saturates. A shorted one reads ~0 V.
            const float vs = volts / div;
            if (saturated) {
                status = st(ChannelStatus::WireBroken);
            } else if (vs < kDiodeShortV) {
                status = st(ChannelStatus::Short);
            } else {
                value = vs >= cal.wetAboveV ? 1.0f : 0.0f;
                status = st(ChannelStatus::Ok);
            }
            break;
        }
        case Conditioning::Linear:
            value = cal.scale * volts + cal.offset;
            status = st(ChannelStatus::Ok);
            break;
        case Conditioning::AccelRms:
        case Conditioning::LoadCellLevel:
        case Conditioning::LoadCellForce:
        case Conditioning::NotFitted:
            break;  // handled by the caller
    }
    const bool onRef = cal.kind == Conditioning::Ratiometric || cal.kind == Conditioning::Pot ||
                       cal.kind == Conditioning::Ntc;
    if (refBad_ && onRef && status == st(ChannelStatus::Ok)) status = st(ChannelStatus::Stale);
}

void SensorFrontend::fill(Snapshot& snap, uint32_t nowMs) {
    // +5V_REF first: the ratiometric channels below use it.
    if (refN_) {
        refAdcV_ = static_cast<float>(refSum_ / refN_);
        refSum_ = 0;
        refN_ = 0;
    }
    {
        // No read-back (AFE-S3 dead, or its wire broken: near 0 V): nominal
        // 5 V, so one dead board does not take the sensors of the other four
        // with it. (A supply that really is near 0 V shows on every sensor on
        // it: Broken wire.) A read-back that says the supply is off by more
        // than the tolerance: either the supply or the read-back is wrong,
        // and nobody can say which, so those channels are not healthy.
        const float v = refAdcV_ / cfg_.refDivider;
        const bool read = hw_.adc[cfg_.refChip % kAdcCount] && refSeen_ && nowMs - refLastMs_ <= cfg_.adcStaleMs &&
                          v >= cfg_.refBrokenV;
        const bool inTolerance = std::fabs(v - cfg_.refNominalV) <= cfg_.refTolerance * cfg_.refNominalV;
        refValid_ = read && inTolerance;
        refBad_ = read && !inTolerance;
    }

    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const Source src = source_[c];
        if (src == Source::None) continue;  // not ours (pulse, Teensy ADC, CAN, calculated)
        Acc& a = acc_[c];
        const AnalogCal& cal = cal_[c];
        const Slot& sl = slot_[c];

        // No chip on this PCU, or no sensor: never a made-up value.
        const bool noChip = (src == Source::Adc && !hw_.adc[sl.chip]) || (src == Source::Rtd && !hw_.rtd[sl.chip]) ||
                            (src == Source::Tc && !hw_.tc[sl.chip]) || (src == Source::Lc && !hw_.lc[sl.chip]) ||
                            (src == Source::Dyn && !hw_.dyn);
        const bool scaled = src == Source::Adc || src == Source::Dyn || src == Source::Lc;
        if (noChip || (scaled && cal.kind == Conditioning::NotFitted)) {
            snap.value[c] = 0;
            snap.status[c] = st(ChannelStatus::NotFitted);
            a.sum = 0;
            a.n = 0;
            continue;
        }

        const bool fast = src == Source::Adc || src == Source::Dyn;
        const uint16_t staleMs = fast ? cfg_.adcStaleMs : cfg_.slowStaleMs;
        if (!a.everGood || nowMs - a.lastGoodMs > staleMs) {
            snap.status[c] = st(ChannelStatus::Stale);  // keep the last value for display
            continue;
        }

        switch (src) {
            case Source::Rtd:
            case Source::Tc:
                snap.value[c] = a.value;
                snap.status[c] = a.health;
                break;
            case Source::Lc:
                snap.status[c] = a.health;
                if (a.health != st(ChannelStatus::Ok)) break;
                if (cal.kind == Conditioning::LoadCellLevel) {
                    snap.value[c] = (a.value - cal.emptyMvV) / (cal.fullMvV - cal.emptyMvV) * 100.0f;
                } else {
                    snap.value[c] = (a.value - cal.zeroMvV) * cal.scale;
                }
                break;
            case Source::Dyn:
            case Source::Adc:
                if (cal.kind == Conditioning::AccelRms) {
                    if (!a.haveRms) {
                        snap.status[c] = st(ChannelStatus::Stale);  // first window not full yet
                        break;
                    }
                    snap.value[c] = cal.scale * a.rmsVolts;
                    const float vs = a.meanVolts / clampDiv(cal.divider);
                    // IEPE: the bias tells a cut or shorted cable apart from a quiet sensor.
                    float bias = 0;
                    const bool haveBias = src == Source::Dyn && iepeBiasVolts(c, bias);
                    const bool biasShort = haveBias && cal.biasShortBelowV > 0 && bias < cal.biasShortBelowV;
                    const bool biasOpen = haveBias && cal.biasOpenAboveV > 0 && bias > cal.biasOpenAboveV;
                    snap.status[c] = st(biasOpen                                                  ? ChannelStatus::WireBroken
                                        : biasShort                                               ? ChannelStatus::Short
                                        : src == Source::Dyn && a.lastPeakVolts >= kDynSaturatedV ? ChannelStatus::Short
                                        : vs < cal.dcLoV                                          ? ChannelStatus::WireBroken
                                        : vs > cal.dcHiV                                          ? ChannelStatus::Short
                                                                                                  : ChannelStatus::Ok);
                    a.sum = 0;
                    a.n = 0;
                    break;
                }
                {
                    const float volts = a.n ? static_cast<float>(a.sum / a.n) : a.lastVolts;
                    a.sum = 0;
                    a.n = 0;
                    conditionAdc(c, volts, snap);
                }
                break;
            case Source::None:
                break;
        }
    }
}

}  // namespace helios::fw
