// HELIOS 1 PCU firmware — Teensy 4.1 entry point.
//
// Everything runs from loop(); nothing may block. Once per millisecond:
//   read sensors -> sequencer step (and telemetry, logging) -> outputs
// Each subsystem owns its marked hook lines below and keeps the rest of its
// code in its own src/*.cpp file.

#include <Arduino.h>

#include "helios/sequencer.h"
#include "actuators_teensy.h"
#include "sensors_teensy.h"
#include "eth_link.h"
#include "sd_logger.h"
#include "watchdog_teensy.h"

namespace {
helios::Snapshot g_snap;
helios::Sequencer g_seq;  // stepped by [link]; read by [can] [servo] [io]
uint32_t g_lastTickMs = 0;
}  // namespace

void setup() {
    Serial.begin(115200);
    helios::fw::sensorsBegin();  // [sensors]
    helios::fw::actuatorsBegin();  // [can] [servo] [io] all outputs off
    helios::fw::sdLogBegin();                                  // [sd]
    helios::fw::linkBegin(g_seq, helios::fw::sdLogWriter());  // [link]
    helios::fw::watchdogBegin();  // [wdt] last: kicking starts with the first tick
}

void loop() {
    helios::fw::sensorsPoll();  // [sensors] read every chip that has new data
    // [can] poll
    helios::fw::linkPoll(millis(), micros());  // [link] commands + heartbeats
    helios::fw::sdLogService(g_seq.state());   // [sd] at most a few sectors, never waits

    const uint32_t now = millis();
    if (now == g_lastTickMs) return;
    g_lastTickMs = now;

    helios::fw::sensorsRead(g_snap, now);  // [sensors] fills S/F/R/T channels
    helios::fw::actuatorsFill(g_snap, now);  // [can] [io] VESC channels, pulse, Teensy ADC, inputs
    helios::fw::linkTick(now, micros(), g_snap);  // [link] [sd] sequencer step, telemetry, logging
    helios::fw::actuatorsApply(now, g_seq, g_snap);  // [can] [servo] [io] apply outputs
    helios::fw::watchdogKick(now);  // [wdt] only here, at the end of a complete tick
}
