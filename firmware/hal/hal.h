// HELIOS 1 firmware — hardware interfaces used by the drivers.
//
// The drivers in firmware/drivers/ only talk to these small interfaces, so
// they build on the PC too: the host tests pass fake chips instead of the
// Teensy SPI port. No Arduino, no Qt, no heap.
//
// Other parts of the firmware (CAN, servos, SD, link) add their own header
// next to this one instead of growing this file.
#pragma once

#include <cstddef>
#include <cstdint>

namespace helios::fw {

// One chip on an SPI bus. The implementation owns the chip-select line and
// the bus settings (mode, clock). transfer() selects the chip, clocks n bytes
// out of tx and into rx (both n long, may be the same buffer) and deselects it.
class SpiDevice {
public:
    virtual ~SpiDevice() = default;
    virtual void transfer(const uint8_t* tx, uint8_t* rx, size_t n) = 0;
};

class DigitalOut {
public:
    virtual ~DigitalOut() = default;
    virtual void write(bool high) = 0;
};

class DigitalIn {
public:
    virtual ~DigitalIn() = default;
    virtual bool read() const = 0;
};

class Clock {
public:
    virtual ~Clock() = default;
    virtual uint32_t micros() const = 0;
    virtual void delayMicros(uint32_t us) = 0;
};

}  // namespace helios::fw
