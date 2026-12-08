// HELIOS 1 PCU — sensor glue for the Teensy (SPI ports, pins, DRDY lines).
#pragma once

#include <cstdint>

#include "helios/sequencer.h"

namespace helios::fw {

void sensorsBegin();
void sensorsPoll();
void sensorsRead(Snapshot& snap, uint32_t nowMs);

}  // namespace helios::fw
