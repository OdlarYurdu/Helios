// HELIOS 1 PCU — actuator and local I/O glue for the Teensy 4.1: FlexCAN_T4
// on CAN1/CAN2 (VESC 1/2), Teensy Servo library for the TVC servos, the
// output/input shift chain, pulse inputs and the Teensy ADC. The logic lives
// in drivers/actuators.cpp and drivers/local_io.cpp.
//
// Only forward declarations here: helios/io.h has a bit() function that the
// Arduino bit() macro breaks, so files that include Arduino.h must not pull
// it in through this header.
#pragma once

#include <cstdint>

namespace helios {
class Sequencer;
struct Snapshot;
struct Limits;
namespace fw {
class Actuators;
struct ActuatorCommand;

// Shift chain (every output off), CAN buses, pulse inputs, ADC.
void actuatorsBegin();
// Once, after the limits file is read: builds the VESC, servo and local
// input drivers with the hardware settings of the file (pump.*, vesc.*,
// tvc.*, flow.*). Until then nothing is driven and nothing is read.
void actuatorsConfigure(const Limits& limits);
// Once per millisecond, before the sequencer step: VESC channels (TT-38/39,
// BUS-1/2), pulse speeds (ST-12/19, FT-21), Teensy ADC (A0-A5) and the 10
// discrete inputs into the snapshot. Leaves the SPI channels alone.
void actuatorsFill(Snapshot& snap, uint32_t nowMs);
// Once per millisecond, after the sequencer step.
void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap);
// Same, with a command from somewhere else (the bench shell).
void actuatorsApplyCommand(uint32_t nowMs, const ActuatorCommand& cmd, const Snapshot& snap);
// Health for the telemetry and the SD log: act:: bits (helios/types.h) and
// the VESC fault codes. Safe to call from any file.
void actuatorsHealth(uint16_t& bits, uint8_t vescFault[2]);
// For telemetry and the SD log: VESC status, servo state, health bits.
// Include "actuators.h" before <Arduino.h> to use it.
const Actuators& actuators();

}  // namespace fw
}  // namespace helios
