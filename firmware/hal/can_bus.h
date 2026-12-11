// HELIOS 1 firmware — CAN bus interface (Arduino-free).
//
// The Teensy glue (src/actuators_teensy.cpp) implements it with FlexCAN_T4;
// host tests implement it with a queue. One CanBus object per physical bus.
// Wiring Rev B.4: both VESCs share CAN1 (VESC 1 LOX pump id 1, VESC 2 fuel
// pump id 2) through an isolated transceiver; CAN2 (pins 0/1) is reserved.
#pragma once

#include <cstdint>

namespace helios {
namespace fw {

struct CanFrame {
    uint32_t id = 0;        // 29-bit when extended
    bool extended = true;   // VESC uses extended ids only
    uint8_t len = 0;
    uint8_t data[8] = {};
};

class CanBus {
public:
    virtual ~CanBus() = default;
    // Queue one frame. false = TX queue full (frame dropped).
    virtual bool write(const CanFrame& f) = 0;
    // Take one received frame. false = nothing waiting.
    virtual bool read(CanFrame& f) = 0;
};

}  // namespace fw
}  // namespace helios
