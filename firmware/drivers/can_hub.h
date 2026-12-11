// HELIOS 1 firmware — one physical CAN bus shared by several drivers.
//
// Wiring schematic Rev B.4: both VESCs sit on CAN1 (ids vesc.*_can_id, 1 and
// 2 by default); CAN2 (pins 0/1) is reserved. Each VescDriver reads "its"
// bus until it is empty, so two drivers on one bus would steal each other's
// frames. CanHub reads the physical bus once and gives every port a copy of
// each frame; each driver keeps the ones with its controller id. Writes go
// straight to the bus.
#pragma once

#include <cstdint>

#include "can_bus.h"

namespace helios {
namespace fw {

class CanHub {
public:
    static constexpr int kPorts = 2;
    static constexpr int kQueue = 64;  // per port: > 2 x 1 ms of VESC status frames

    explicit CanHub(CanBus& bus);

    CanBus& port(int i) { return ports_[i & 1]; }
    uint32_t dropped() const { return dropped_; }

private:
    class Port : public CanBus {
    public:
        CanHub* hub = nullptr;
        CanFrame q[kQueue];
        uint8_t head = 0, tail = 0, count = 0;
        bool write(const CanFrame& f) override { return hub->bus_.write(f); }
        bool read(CanFrame& f) override;
    };

    void pull();

    CanBus& bus_;
    Port ports_[kPorts];
    uint32_t dropped_ = 0;
};

}  // namespace fw
}  // namespace helios
