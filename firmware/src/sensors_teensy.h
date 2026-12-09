// HELIOS 1 PCU — sensor glue for the Teensy (SPI ports, pins, DRDY lines).
#pragma once

#include <cstdint>

#include "helios/sequencer.h"

namespace helios {
struct Limits;
}

namespace helios::fw {

class SensorFrontend;

void sensorsBegin();
// After the limits file is read: ADC channel scaling from its sensor ranges
// (range.TAG: for a 4-20 mA transmitter the value at 4 and 20 mA).
void sensorsConfigure(const Limits& limits);
void sensorsPoll();
void sensorsRead(Snapshot& snap, uint32_t nowMs);
// Chip state (ready flags, frame counters) for the bench firmware.
const SensorFrontend& sensorsFrontend();

}  // namespace helios::fw
