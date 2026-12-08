#include "max31865.h"

#include <cmath>

namespace helios::fw {

namespace {
// IEC 60751 coefficients for platinum, alpha = 0.00385.
constexpr double kA = 3.9083e-3;
constexpr double kB = -5.775e-7;
constexpr double kC = -4.183e-12;
}  // namespace

float Max31865::ohmsFromTemp(float tempC, float r0) {
    const double t = tempC;
    double r = 1.0 + kA * t + kB * t * t;
    if (t < 0) r += kC * (t - 100.0) * t * t * t;
    return static_cast<float>(r0 * r);
}

float Max31865::tempFromOhms(float ohms, float r0) {
    const double ratio = static_cast<double>(ohms) / r0;
    // Above 0 °C the equation is quadratic: solve it directly.
    double t = (-kA + std::sqrt(kA * kA - 4.0 * kB * (1.0 - ratio))) / (2.0 * kB);
    if (ratio >= 1.0) return static_cast<float>(t);
    // Below 0 °C add the C term: Newton steps from the quadratic answer.
    for (int i = 0; i < 10; ++i) {
        const double f = 1.0 + kA * t + kB * t * t + kC * (t - 100.0) * t * t * t - ratio;
        const double df = kA + 2.0 * kB * t + kC * (4.0 * t * t * t - 300.0 * t * t);
        const double step = f / df;
        t -= step;
        if (std::fabs(step) < 1e-6) break;
    }
    return static_cast<float>(t);
}

uint8_t Max31865::configValue() const {
    return static_cast<uint8_t>(kVbias | kAuto | (cfg_.threeWire ? kThreeWire : 0) | kFilter50Hz);
}

void Max31865::writeReg(uint8_t reg, uint8_t value) {
    uint8_t buf[2] = {static_cast<uint8_t>(reg | kWrite), value};
    spi_.transfer(buf, buf, 2);
}

void Max31865::readRegs(uint8_t first, uint8_t* out, uint8_t n) {
    uint8_t buf[9] = {first};
    spi_.transfer(buf, buf, static_cast<size_t>(n) + 1);
    for (uint8_t i = 0; i < n; ++i) out[i] = buf[i + 1];
}

bool Max31865::begin(const Config& cfg) {
    cfg_ = cfg;
    ready_ = false;
    // Fault thresholds: whole range, so only the open/short checks below act.
    writeReg(HFT_MSB, 0xFF);
    writeReg(HFT_LSB, 0xFF);
    writeReg(LFT_MSB, 0x00);
    writeReg(LFT_LSB, 0x00);
    writeReg(CONFIG, static_cast<uint8_t>(configValue() | kFaultClear));
    uint8_t back = 0;
    readRegs(CONFIG, &back, 1);
    // The fault-clear and one-shot bits read back as 0.
    ready_ = (back == configValue());
    return ready_;
}

Max31865::Reading Max31865::read() {
    Reading r;
    uint8_t regs[8];
    readRegs(CONFIG, regs, 8);
    if (regs[CONFIG] != configValue()) {
        // Chip missing, reset, or the bus is broken: the frame means nothing.
        ready_ = false;
        return r;
    }
    r.valid = true;
    const uint16_t word = static_cast<uint16_t>((regs[RTD_MSB] << 8) | regs[RTD_LSB]);
    const uint16_t code = static_cast<uint16_t>(word >> 1);
    r.ohms = static_cast<float>(code) * cfg_.rRef / 32768.0f;
    r.tempC = tempFromOhms(r.ohms, cfg_.r0);
    r.faultBits = (word & 1u) ? regs[FAULT_STATUS] : 0;

    if (r.faultBits & (kFaultRefinHigh | kFaultRefinLow | kFaultRtdinLow)) {
        r.health = Health::Open;
    } else if (r.faultBits) {
        r.health = Health::Fault;
    } else if (r.ohms < 0.1f * cfg_.r0) {
        r.health = Health::Short;    // below ~ −220 °C: wires touching
    } else if (r.ohms > 0.98f * cfg_.rRef) {
        r.health = Health::Open;     // at the top of the range: sensor missing
    } else {
        r.health = Health::Ok;
    }
    if (word & 1u) writeReg(CONFIG, static_cast<uint8_t>(configValue() | kFaultClear));
    return r;
}

}  // namespace helios::fw
