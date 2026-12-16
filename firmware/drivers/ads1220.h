// TI ADS1220 — 24-bit delta-sigma ADC for the three load cells (A19-1..3,
// wiring schematic Rev B.4, sheet SENS_FAST): LT-06 (L.0), LT-09 (L.1),
// WT-34 (L.2). One chip per load cell, on SPI1 behind decoder U6 (Y5..Y7).
//
// Set up for a strain gauge bridge excited from AVDD (ratiometric):
//   AIN0/AIN1 differential, PGA gain 128, reference = AVDD - AVSS,
//   20 SPS normal mode, continuous conversion, 50/60 Hz rejection.
// Full scale +-VREF/128: 2 mV/V cells give at most 1/64 of it, so the
// result is read as a fraction of the excitation (mV/V), no volts needed.
//
// DOUT/DRDY is not wired to the Teensy: read() sends RDATA, which always
// returns the latest conversion (call it no faster than the data rate).
// Every register is read back after begin(); a chip that does not answer
// or lost its setup reports not ready and is set up again by the caller.
#pragma once

#include <cstdint>

#include "hal.h"

namespace helios::fw {

class Ads1220 {
public:
    static constexpr uint8_t kCmdReset = 0x06;
    static constexpr uint8_t kCmdStart = 0x08;
    static constexpr uint8_t kCmdRdata = 0x10;
    static constexpr uint8_t rreg(uint8_t reg, uint8_t n) { return static_cast<uint8_t>(0x20 | (reg << 2) | (n - 1)); }
    static constexpr uint8_t wreg(uint8_t reg, uint8_t n) { return static_cast<uint8_t>(0x40 | (reg << 2) | (n - 1)); }

    // Register values (datasheet §8.6).
    static constexpr uint8_t kReg0 = 0x0E;  // MUX AIN0-AIN1, gain 128, PGA on
    static constexpr uint8_t kReg1 = 0x04;  // 20 SPS, normal mode, continuous
    static constexpr uint8_t kReg2 = 0xD0;  // VREF = AVDD-AVSS, 50/60 Hz rejection
    static constexpr uint8_t kReg3 = 0x00;  // IDACs off, DRDY on its own pin
    static constexpr float kGain = 128.0f;
    static constexpr int32_t kFullScale = 8388607;  // largest code: saturation check
    static constexpr float kCodesPerFs = 8388608.0f;  // 2^23: 1 LSB = (VREF / gain) / 2^23 (datasheet §8.5.3)

    struct Reading {
        bool valid = false;      // chip answered
        bool saturated = false;  // at full scale: bridge wire open or overload
        float mvPerV = 0;        // bridge output per volt of excitation
    };

    // After RESET the chip ignores commands for 50 µs + 32 t(CLK) (datasheet
    // §8.5.3.2; 4.096 MHz internal clock: ~58 µs). begin() waits this long.
    static constexpr uint32_t kResetWaitUs = 60;

    Ads1220(SpiDevice& spi, Clock& clock) : spi_(spi), clock_(clock) {}

    bool begin();
    bool ready() const { return ready_; }
    Reading read();

    // Exposed for the tests.
    static float toMvPerV(int32_t code) { return static_cast<float>(code) / kCodesPerFs / kGain * 1000.0f; }

private:
    SpiDevice& spi_;
    Clock& clock_;
    bool ready_ = false;
};

}  // namespace helios::fw
