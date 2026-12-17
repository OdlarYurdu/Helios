// HELIOS 1 PCU — actuator and local I/O glue for the Teensy 4.1 (wiring
// schematic Rev B.4): FlexCAN_T4 on CAN1 (both VESCs, CanHub), Teensy Servo
// library for the TVC servos, the A20 output and A21 input stages on I2C
// (DO_EN, DIO_INT), six pulse inputs and the TT-37 NTCs on the Teensy ADC.
// The logic lives in drivers/actuators.cpp, io_stage.cpp and local_io.cpp.
//
// Only forward declarations here: helios/io.h has a bit() function that the
// Arduino bit() macro breaks, so files that include Arduino.h must not pull
// it in through this header.
#pragma once

#include <cstddef>
#include <cstdint>

namespace helios {
class Sequencer;
struct Snapshot;
struct Limits;
namespace fw {
class Actuators;
struct ActuatorCommand;

// DO_EN low (every output off), I2C, input stage, CAN1, pulse inputs, ADC.
void actuatorsBegin();
// Once, after the limits file is read: sets up the output stage (then DO_EN
// high) and builds the VESC, servo and local input drivers with the hardware
// settings of the file (pump.*, vesc.*, tvc.*, flow.*, ntc.*, io.*). Until
// then nothing is driven.
void actuatorsConfigure(const Limits& limits);
// Once per millisecond, before the sequencer step: VESC channels (TT-38/39,
// BUS-1/2), pulse speeds (ST-12/19, FT-21), pack NTCs (TT-37, A0-A3) and the 10
// discrete inputs into the snapshot. Leaves the SPI channels alone.
void actuatorsFill(Snapshot& snap, uint32_t nowMs);
// Once per millisecond, after the sequencer step.
void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap);
// Same, with a command from somewhere else (the bench shell).
void actuatorsApplyCommand(uint32_t nowMs, const ActuatorCommand& cmd, const Snapshot& snap);
// Health for the telemetry and the SD log: act:: bits (helios/types.h) and
// the VESC fault codes. act::OutputsLost here makes main.cpp abort.
// Safe to call from any file.
void actuatorsHealth(uint16_t& bits, uint8_t vescFault[2]);
// Every 10 s, only if an A20/A21 I2C transfer failed in that time: one line
// for the SD log (bus errors and time-outs, NACKs, the longest transfer).
bool actuatorsI2cReport(uint32_t nowMs, char* out, size_t cap);
// For telemetry and the SD log: VESC status, servo state, health bits.
// Include "actuators.h" before <Arduino.h> to use it.
const Actuators& actuators();

}  // namespace fw
}  // namespace helios
