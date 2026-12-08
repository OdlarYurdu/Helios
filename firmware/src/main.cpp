// HELIOS 1 PCU firmware — Teensy 4.1 entry point.
//
// Everything runs from loop(); nothing may block. Once per millisecond:
//   read sensors -> sequencer step (and telemetry, logging) -> outputs
// Each subsystem owns its marked hook lines below and keeps the rest of its
// code in its own src/*.cpp file.

#include <Arduino.h>

#include "helios/sequencer.h"
#include "sensors_teensy.h"

namespace {
helios::Snapshot g_snap;
uint32_t g_lastTickMs = 0;
}  // namespace

void setup() {
    Serial.begin(115200);
    helios::fw::sensorsBegin();  // [sensors]
    // [can]
    // [servo]
    // [sd]
    // [link]
}

void loop() {
    helios::fw::sensorsPoll();  // [sensors] read every chip that has new data
    // [can] poll
    // [link] poll

    const uint32_t now = millis();
    if (now == g_lastTickMs) return;
    g_lastTickMs = now;

    helios::fw::sensorsRead(g_snap, now);  // [sensors] fills S/F/R/T channels
    // [can] fill CAN channels into g_snap
    // [io] fill g_snap.inputs
    // [link] [sd] sequencer step, telemetry, logging
    // [can] [servo] [io] apply outputs
}
