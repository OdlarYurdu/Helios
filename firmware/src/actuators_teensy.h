// HELIOS 1 PCU — actuator glue for the Teensy 4.1: FlexCAN_T4 on CAN1/CAN2
// (VESC 1/2), Teensy Servo library for the TVC servos, and the valve output
// shift register. The logic lives in drivers/actuators.cpp.
#pragma once

#include <cstdint>

#include "actuators.h"
#include "helios/sequencer.h"

namespace helios::fw {

void actuatorsBegin();
// Once per millisecond, after the sequencer step.
void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap);
// For telemetry and the SD log: VESC status, servo state, health bits.
const Actuators& actuators();

}  // namespace helios::fw
