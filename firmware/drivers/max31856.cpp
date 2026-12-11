#include "max31856.h"

namespace helios::fw {

float Max31856::decodeTc(uint8_t h, uint8_t m, uint8_t l) {
    // 19-bit two's complement in bits 23..5, LSB = 2^-7 °C.
    uint32_t v = (static_cast<uint32_t>(h) << 16) | (static_cast<uint32_t>(m) << 8) | l;
    if (v & 0x800000u) v |= 0xFF000000u;
    // Clear the 5 unused bits before dividing: '/' rounds toward zero, so a
    // negative reading with stray low bits would come out 1 LSB too warm.
    const int32_t counts = static_cast<int32_t>(v & ~0x1Fu) / 32;
    return static_cast<float>(counts) / 128.0f;
}

float Max31856::decodeCj(uint8_t h, uint8_t l) {
    // 14-bit two's complement in bits 15..2, LSB = 2^-6 °C.
    // Unused bits 1..0 cleared first (see decodeTc), then exact: v / 4 has no remainder.
    const int16_t v = static_cast<int16_t>(static_cast<uint16_t>(((h << 8) | l) & 0xFFFC));
    return static_cast<float>(v / 4) / 64.0f;  // NOLINT(bugprone-integer-division): exact, bits 1..0 are 0
}

uint8_t Max31856::cr1() const {
    return static_cast<uint8_t>(((cfg_.averaging & 7u) << 4) | (static_cast<uint8_t>(cfg_.type) & 0x0Fu));
}

void Max31856::writeReg(uint8_t reg, uint8_t value) {
    uint8_t buf[2] = {static_cast<uint8_t>(reg | kWrite), value};
    spi_.transfer(buf, buf, 2);
}

void Max31856::readRegs(uint8_t first, uint8_t* out, uint8_t n) {
    uint8_t buf[17] = {first};
    spi_.transfer(buf, buf, static_cast<size_t>(n) + 1);
    for (uint8_t i = 0; i < n; ++i) out[i] = buf[i + 1];
}

bool Max31856::begin(const Config& cfg) {
    cfg_ = cfg;
    ready_ = false;
    writeReg(CR1, cr1());
    writeReg(CR0, static_cast<uint8_t>(cr0() | kFaultClear));
    uint8_t back[2] = {};
    readRegs(CR0, back, 2);
    ready_ = (back[0] == cr0() && back[1] == cr1());
    return ready_;
}

Max31856::Reading Max31856::read() {
    Reading r;
    uint8_t cr[2];
    readRegs(CR0, cr, 2);
    if (cr[0] != cr0() || cr[1] != cr1()) {
        ready_ = false;
        return r;
    }
    uint8_t v[6];  // CJTH CJTL LTCBH LTCBM LTCBL SR
    readRegs(CJTH, v, 6);
    r.valid = true;
    r.coldJunctionC = decodeCj(v[0], v[1]);
    r.tempC = decodeTc(v[2], v[3], v[4]);
    r.faultBits = v[5];

    if (r.faultBits & kOpen) {
        r.health = Health::Open;
    } else if (r.faultBits & kOverUnderV) {
        r.health = Health::Short;  // input pulled outside the supply: shorted to something
    } else if (r.faultBits & (kTcRange | kCjRange)) {
        r.health = Health::Fault;  // reading outside the thermocouple table
    } else {
        // TCHIGH/TCLOW/CJHIGH/CJLOW only compare against thresholds we do
        // not use (left at their defaults); they don't make the value wrong.
        r.health = Health::Ok;
    }
    return r;
}

}  // namespace helios::fw
