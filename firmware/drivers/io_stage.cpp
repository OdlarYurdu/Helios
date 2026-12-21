#include "io_stage.h"

#include "helios/types.h"

namespace helios {
namespace fw {

// ---- TCA9555 ------------------------------------------------------------------

bool Tca9555::write16(uint8_t reg, uint16_t v) {
    const uint8_t d[3] = {reg, static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>(v >> 8)};
    return bus_.write(addr_, d, 3);
}

bool Tca9555::read16(uint8_t reg, uint16_t& v) {
    uint8_t rx[2] = {};
    if (!bus_.writeRead(addr_, &reg, 1, rx, 2)) return false;
    v = static_cast<uint16_t>(rx[0] | (rx[1] << 8));
    return true;
}

bool Tca9555::configure(uint16_t inputMask) {
    // No inversion; outputs low before they become outputs.
    if (!write16(Pol0, 0)) return false;
    if (inputMask != 0xFFFF && !write16(Out0, 0)) return false;
    if (!write16(Cfg0, inputMask)) return false;
    uint16_t back = 0;
    return readConfig(back) && back == inputMask;
}

// ---- ADS7828 ------------------------------------------------------------------

uint8_t Ads7828::command(uint8_t ch) {
    // Single-ended channel select (datasheet table 2): C2 = ch bit 0,
    // C1 C0 = ch bits 2..1. PD1 PD0 = 11: reference and ADC on.
    const uint8_t sel = static_cast<uint8_t>(((ch & 1u) << 2) | ((ch >> 1) & 3u));
    return static_cast<uint8_t>(0x80u | (sel << 4) | 0x0Cu);
}

bool Ads7828::read(uint8_t ch, uint16_t& code) {
    const uint8_t cmd = command(ch);
    uint8_t rx[2] = {};
    if (!bus_.writeRead(addr_, &cmd, 1, rx, 2)) return false;
    code = static_cast<uint16_t>(((rx[0] & 0x0F) << 8) | rx[1]);
    return true;
}

// ---- Output stage ---------------------------------------------------------------

OutputStageConfig outputStageConfigFrom(const Limits& l) {
    OutputStageConfig c;
    c.isAmpsPerVolt = l.cfg.ioIsAmpsPerVolt;
    c.openLoadA = l.cfg.ioOpenLoadMa / 1000.0f;
    c.isFaultV = l.cfg.ioIsFaultV;
    // OUT15 is a spare: nothing to check.
    c.senseMask = 0x7FFF;
    return c;
}

OutputStage::OutputStage(I2cBus& bus, DigitalOut& doEn, const OutputStageConfig& cfg)
    : tca_(bus, cfg.expander), adc_{Ads7828(bus, cfg.sense[0]), Ads7828(bus, cfg.sense[1])}, doEn_(doEn), cfg_(cfg) {
    doEn_.write(false);
}

bool OutputStage::ok(bool good, uint32_t nowMs) {
    if (good) {
        errRun_ = 0;
        return true;
    }
    ++errors_;
    if (++errRun_ >= cfg_.lostAfter && !lost_) {
        lost_ = true;
        lastRetryMs_ = nowMs;  // off for retryMs, not one tick
        doEn_.write(false);    // every output off in hardware, whatever U1 holds
    }
    return false;
}

bool OutputStage::begin(uint32_t nowMs) {
    lastRetryMs_ = nowMs;
    doEn_.write(false);
    if (!tca_.configure(0x0000)) {
        ++errors_;
        lost_ = true;
        return false;
    }
    sent_ = 0;
    live_ = 0;
    for (auto& t : onSince_) t = nowMs;
    open_ = fault_ = 0;
    errRun_ = 0;
    verifyNow_ = false;
    lost_ = false;
    lastVerifyMs_ = lastSenseMs_ = nowMs;
    doEn_.write(!held_);
    return true;
}

void OutputStage::hold(bool h) {
    if (h == held_) return;
    held_ = h;
    doEn_.write(!held_ && !lost_);
}

void OutputStage::service(uint32_t nowMs) {
    if (lost_) {
        if (nowMs - lastRetryMs_ >= cfg_.retryMs) begin(nowMs);
        if (lost_) return;
    }
    if (wanted_ != sent_) {
        if (!ok(tca_.writeOutputs(wanted_), nowMs)) return;
        sent_ = wanted_;
    }
    {
        // An output can only draw current with DO_EN high and its supply on:
        // the open-load settle time starts when all of that is true.
        const uint16_t live = held_ ? 0 : static_cast<uint16_t>(sent_ & supplied_);
        const uint16_t rose = static_cast<uint16_t>(live & ~live_);
        // A new settle time: an open-load bit from before the output went
        // off is old news until the read-back after this settle time.
        for (int i = 0; i < 16; ++i)
            if (rose & (1u << i)) onSince_[i] = nowMs;
        open_ = static_cast<uint16_t>(open_ & ~rose);
        live_ = live;
    }
    // Sooner after an I2C error: the expander's own answer tells a dead bus or
    // A20 (lost within a few ms) from a dead ADS7828 alone.
    const bool soon = verifyNow_ || errRun_ != 0;
    if (nowMs - lastVerifyMs_ >= (soon ? cfg_.sensePeriodMs : cfg_.verifyMs)) {
        lastVerifyMs_ = nowMs;
        verifyNow_ = false;
        // A reset expander comes back with every pin an input: its outputs
        // float (the 10k pull-downs hold the switches off). Set it up again.
        uint16_t cfg = 0, outs = 0;
        if (!ok(tca_.readConfig(cfg) && tca_.readOutputs(outs), nowMs)) return;
        if (cfg != 0x0000 || outs != sent_) {
            // The outputs were not what we sent (the valves may have
            // dropped): report it as lost, set it up again after retryMs.
            ++errors_;
            lost_ = true;
            doEn_.write(false);
            lastRetryMs_ = nowMs;
            return;
        }
    }
    if (nowMs - lastSenseMs_ >= cfg_.sensePeriodMs) {
        lastSenseMs_ = nowMs;
        sense(nowMs);
    }
}

void OutputStage::sense(uint32_t nowMs) {
    // Next output with a current read-back.
    for (int k = 0; k < 16; ++k) {
        const uint8_t i = nextSense_;
        nextSense_ = static_cast<uint8_t>((nextSense_ + 1) & 15);
        if (!(cfg_.senseMask & (1u << i))) continue;
        const uint8_t a = static_cast<uint8_t>(i >> 3);
        SenseChip& sc = sense_[a];
        if (sc.lost && nowMs - sc.triedMs < cfg_.retryMs) continue;  // the other chip's outputs go on
        uint16_t code = 0;
        if (!adc_[a].read(static_cast<uint8_t>(i & 7), code)) {
            // Current read-back only: the outputs do not depend on it. Its
            // eight outputs have no open-load or fault report until it answers.
            ++errors_;
            sc.triedMs = nowMs;
            if (sc.lost) return;
            verifyNow_ = true;
            if (++sc.errRun >= cfg_.lostAfter) {
                sc.lost = true;
                const uint16_t own = static_cast<uint16_t>(0xFFu << (8 * a));
                open_ = static_cast<uint16_t>(open_ & ~own);
                fault_ = static_cast<uint16_t>(fault_ & ~own);
                for (int n = 0; n < 8; ++n) amps_[8 * a + n] = 0;
            }
            return;
        }
        sc.errRun = 0;
        sc.lost = false;
        const float v = Ads7828::volts(code);
        amps_[i] = v * cfg_.isAmpsPerVolt;
        const uint16_t b = static_cast<uint16_t>(1u << i);
        const bool on = (live_ & b) != 0;  // sent, not held, supply on
        if (v >= cfg_.isFaultV) {
            fault_ |= b;
        } else {
            fault_ = static_cast<uint16_t>(fault_ & ~b);
        }
        if (on && nowMs - onSince_[i] >= cfg_.settleMs && amps_[i] < cfg_.openLoadA) {
            open_ |= b;
        } else {
            open_ = static_cast<uint16_t>(open_ & ~b);
        }
        return;
    }
}

uint16_t OutputStage::health() const {
    uint16_t h = 0;
    if (lost_) h |= act::OutputsLost;
    if (open_ & live_) h |= act::OutputOpenLoad;
    if (fault_) h |= act::OutputFault;
    return h;
}

// ---- Input stage ----------------------------------------------------------------

bool InputStage::begin(uint32_t nowMs) {
    lastReadMs_ = nowMs;
    // Lost until both the setup and a first read work: inputs read as off.
    lost_ = true;
    bits_ = 0;
    if (!tca_.configure(0xFFFF)) {
        ++errors_;
        return false;
    }
    uint16_t v = 0;
    if (!tca_.readInputs(v)) {
        ++errors_;
        return false;
    }
    bits_ = v;
    lost_ = false;
    errRun_ = 0;
    return true;
}

uint16_t InputStage::read(uint32_t nowMs) {
    if (lost_) {
        if (nowMs - lastReadMs_ >= 100) begin(nowMs);
        return lost_ ? 0 : bits_;
    }
    const bool changed = irq_ && !irq_->read();
    if (!changed && nowMs - lastReadMs_ < pollMs_) return bits_;
    lastReadMs_ = nowMs;
    uint16_t v = 0;
    if (tca_.readInputs(v)) {
        errRun_ = 0;
        bits_ = v;
        return bits_;
    }
    ++errors_;
    if (++errRun_ >= 3) {
        lost_ = true;
        bits_ = 0;
    }
    return lost_ ? 0 : bits_;
}

}  // namespace fw
}  // namespace helios
