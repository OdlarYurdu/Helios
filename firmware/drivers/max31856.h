// Maxim MAX31856 — thermocouple-to-digital converter (one thermocouple per
// chip) with cold-junction compensation and linearisation on the chip.
//
// The PCU has eight of these on SPI1 (DAQ slots T.0..T.7, decoder U5):
// jacket and chamber/throat/nozzle wall temperatures, up to ~900 °C, so the
// default thermocouple type is K. Automatic conversion, 50 Hz notch, open
// circuit detection on.
#pragma once

#include <cstdint>

#include "hal.h"

namespace helios::fw {

class Max31856 {
public:
    enum Reg : uint8_t {
        CR0 = 0x00,
        CR1 = 0x01,
        MASK = 0x02,
        CJTH = 0x0A,
        CJTL = 0x0B,
        LTCBH = 0x0C,
        LTCBM = 0x0D,
        LTCBL = 0x0E,
        SR = 0x0F,
    };
    static constexpr uint8_t kWrite = 0x80;

    // CR0 bits
    static constexpr uint8_t kAuto = 0x80;
    static constexpr uint8_t kOcDetect = 0x10;   // OCFAULT = 01 (source resistance < 5 kΩ)
    static constexpr uint8_t kFaultClear = 0x02;
    static constexpr uint8_t kFilter50Hz = 0x01;

    // SR bits
    static constexpr uint8_t kCjRange = 0x80;
    static constexpr uint8_t kTcRange = 0x40;
    static constexpr uint8_t kCjHigh = 0x20;
    static constexpr uint8_t kCjLow = 0x10;
    static constexpr uint8_t kTcHigh = 0x08;
    static constexpr uint8_t kTcLow = 0x04;
    static constexpr uint8_t kOverUnderV = 0x02;
    static constexpr uint8_t kOpen = 0x01;

    enum class Type : uint8_t { B = 0, E = 1, J = 2, K = 3, N = 4, R = 5, S = 6, T = 7 };

    struct Config {
        Type type = Type::K;
        uint8_t averaging = 0;  // AVGSEL: 0 = 1 sample, 1 = 2, 2 = 4, 3 = 8, 4 = 16
    };

    enum class Health : uint8_t { Ok, Open, Short, Fault };

    struct Reading {
        bool valid = false;
        Health health = Health::Fault;
        float tempC = 0;       // hot junction, linearised by the chip
        float coldJunctionC = 0;
        uint8_t faultBits = 0;
    };

    explicit Max31856(SpiDevice& spi) : spi_(spi) {}

    bool begin(const Config& cfg);
    bool ready() const { return ready_; }
    Reading read();

    // Register decoding, exposed for the tests.
    static float decodeTc(uint8_t h, uint8_t m, uint8_t l);
    static float decodeCj(uint8_t h, uint8_t l);

private:
    void writeReg(uint8_t reg, uint8_t value);
    void readRegs(uint8_t first, uint8_t* out, uint8_t n);
    uint8_t cr0() const { return kAuto | kOcDetect | kFilter50Hz; }
    uint8_t cr1() const;

    SpiDevice& spi_;
    Config cfg_{};
    bool ready_ = false;
};

}  // namespace helios::fw
