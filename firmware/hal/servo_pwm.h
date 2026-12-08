// HELIOS 1 firmware — servo PWM and valve output interfaces (Arduino-free).
#pragma once

#include <cstdint>

namespace helios {
namespace fw {

// Servo pulse outputs, one channel per servo (index into a pin table that
// lives in the Teensy glue).
class PwmOut {
public:
    virtual ~PwmOut() = default;
    // Start or keep sending pulses of this width (µs).
    virtual void setPulseUs(uint8_t channel, uint16_t us) = 0;
    // Stop pulses (output held low). A servo with no pulses goes limp.
    virtual void disable(uint8_t channel) = 0;
};

// The 16 discrete valve/relay outputs (bits of helios::out). Written once per
// loop; the glue maps each bit to its low-side driver pin.
class OutputPort {
public:
    virtual ~OutputPort() = default;
    virtual void write(uint16_t bits) = 0;
};

}  // namespace fw
}  // namespace helios
