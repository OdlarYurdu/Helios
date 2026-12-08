// HELIOS 1 PCU — actuator glue for the Teensy 4.1: FlexCAN_T4 on CAN1/CAN2
// (VESC 1/2), Teensy Servo library for the TVC servos, and the valve output
// shift register. The logic lives in drivers/actuators.cpp.
//
// Only forward declarations here: helios/io.h has a bit() function that the
// Arduino bit() macro breaks, so files that include Arduino.h must not pull
// it in through this header.
#pragma once

#include <cstdint>

namespace helios {
class Sequencer;
struct Snapshot;
namespace fw {
class Actuators;

void actuatorsBegin();
// Once per millisecond, after the sequencer step.
void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap);
// For telemetry and the SD log: VESC status, servo state, health bits.
// Include "actuators.h" before <Arduino.h> to use it.
const Actuators& actuators();

}  // namespace fw
}  // namespace helios
