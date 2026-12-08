// HELIOS 1 PCU — sensor glue for the Teensy (SPI ports, pins, DRDY lines).
#pragma once

#include <cstdint>

#include "helios/sequencer.h"

namespace helios::fw {

class SensorFrontend;

void sensorsBegin();
void sensorsPoll();
void sensorsRead(Snapshot& snap, uint32_t nowMs);
// Chip state (ready flags, frame counters) for the bench firmware.
const SensorFrontend& sensorsFrontend();

}  // namespace helios::fw
