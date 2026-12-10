// HELIOS 1 firmware — I2C bus interface (Arduino-free).
//
// The Teensy glue implements it with Wire (pins 18/19, 400 kHz); host tests
// with register-level fakes. Every call returns false when the device did
// not acknowledge or the bus failed, so the caller can count errors.
#pragma once

#include <cstddef>
#include <cstdint>

namespace helios {
namespace fw {

class I2cBus {
public:
    virtual ~I2cBus() = default;
    virtual bool write(uint8_t addr, const uint8_t* data, size_t n) = 0;
    // Write tx (register pointer, command), then read n bytes (repeated start).
    virtual bool writeRead(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t n) = 0;
};

}  // namespace fw
}  // namespace helios
