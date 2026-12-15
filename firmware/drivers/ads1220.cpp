#include "ads1220.h"

namespace helios::fw {

bool Ads1220::begin() {
    ready_ = false;
    uint8_t cmd[1] = {kCmdReset};
    uint8_t rx[5] = {};
    spi_.transfer(cmd, rx, 1);
    clock_.delayMicros(kResetWaitUs);  // a WREG sent sooner is lost
    const uint8_t w[5] = {wreg(0, 4), kReg0, kReg1, kReg2, kReg3};
    spi_.transfer(w, rx, 5);
    const uint8_t r[5] = {rreg(0, 4), 0, 0, 0, 0};
    spi_.transfer(r, rx, 5);
    if (rx[1] != kReg0 || rx[2] != kReg1 || rx[3] != kReg2 || rx[4] != kReg3) return false;
    cmd[0] = kCmdStart;
    spi_.transfer(cmd, rx, 1);
    ready_ = true;
    return true;
}

Ads1220::Reading Ads1220::read() {
    Reading out;
    if (!ready_) return out;
    // Check the setup on every read (2 bytes at 20 SPS costs nothing): a chip
    // that browned out comes back with its default registers (gain 1) and
    // would read 128x low; a missing one answers 0xFF.
    {
        const uint8_t r[2] = {rreg(0, 1), 0};
        uint8_t rx[2] = {};
        spi_.transfer(r, rx, 2);
        if (rx[1] != kReg0) {
            ready_ = false;
            return out;
        }
    }
    const uint8_t tx[4] = {kCmdRdata, 0, 0, 0};
    uint8_t rx[4] = {};
    spi_.transfer(tx, rx, 4);
    uint32_t u = (static_cast<uint32_t>(rx[1]) << 16) | (static_cast<uint32_t>(rx[2]) << 8) | rx[3];
    if (u & 0x800000u) u |= 0xFF000000u;
    const int32_t code = static_cast<int32_t>(u);
    out.valid = true;
    out.saturated = code >= kFullScale || code <= -kFullScale - 1;
    out.mvPerV = toMvPerV(code);
    return out;
}

}  // namespace helios::fw
