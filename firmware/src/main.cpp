// HELIOS 1 PCU firmware — Teensy 4.1 entry point.
//
// Everything runs from loop(); nothing may block. Once per millisecond:
//   read sensors -> sequencer step (and telemetry, logging) -> outputs
// Each subsystem owns its marked hook lines below and keeps the rest of its
// code in its own src/*.cpp file.

#include <Arduino.h>

#include <cstdio>

#include "helios/limits.h"
#include "helios/sequencer.h"
#include "loop_timing.h"
#include "actuators_teensy.h"
#include "boot_report.h"
#include "sensors_teensy.h"
#include "eth_link.h"
#include "sd_logger.h"
#include "watchdog_teensy.h"

namespace {
helios::Snapshot g_snap;
helios::Sequencer g_seq;  // stepped by [link]; read by [can] [servo] [io]
uint32_t g_lastTickMs = 0;
helios::fw::LoopTiming g_timing;  // [wdt] worst tick and SD times, to the log every 10 s

// [limits] Once, at power-on. Locked from then on: to change a limit, edit
// helios1-limits.txt on the card and restart the PCU. Anything but a good
// file leaves the built-in limits watching the stand and ARM refused (and
// the built-in hardware settings in the drivers).
helios::Limits g_limits;

void loadLimits() {
    static char text[helios::kMaxLimitsFileBytes];
    size_t len = 0;
    helios::Limits& limits = g_limits;
    const helios::LimitsError read = helios::fw::sdReadLimitsFile(text, sizeof text, len);
    if (read != helios::LimitsError::None) {
        limits = helios::unusableLimits(read);
        Serial.printf("LIMITS: %s: ARM will be refused\n", helios::limitsErrorText(read));
    } else {
        const helios::LimitsResult r = helios::parseLimits(text, len, limits);
        if (r.ok()) {
            Serial.printf("LIMITS: %s version %u, CRC %08lX\n", helios::kLimitsFileName,
                          static_cast<unsigned>(limits.info.version),
                          static_cast<unsigned long>(limits.info.crc));
        } else {
            Serial.printf("LIMITS: %s line %u: %s (%s): ARM will be refused\n", helios::kLimitsFileName,
                          static_cast<unsigned>(r.line),
                          helios::limitsErrorText(r.error), r.key);
        }
    }
    for (uint8_t i = 0; i < limits.redlineCount; ++i) {
        if (limits.redlines[i].bypassed) {
            Serial.printf("LIMITS: BYPASS %s: its abort limit is OFF (sensor not fitted)\n",
                          helios::kChannels[limits.redlines[i].channel].tag);
        }
    }
    g_seq.setLimits(limits);  // in SAFE at boot, so always accepted
    if (helios::LogWriter* log = helios::fw::sdLogWriter()) {
        char msg[64];
        std::snprintf(msg, sizeof msg, "limits: %s v%u crc %08lX", helios::limitsErrorText(limits.info.error),
                      static_cast<unsigned>(limits.info.version), static_cast<unsigned long>(limits.info.crc));
        log->text(micros(), msg);
    }
}
}  // namespace

void setup() {
    helios::fw::bootCaptureResetCause();  // [boot] first: why the chip restarted
    Serial.begin(115200);
    helios::fw::sensorsBegin();  // [sensors]
    helios::fw::actuatorsBegin();  // [can] [servo] [io] all outputs off
    helios::fw::sdLogBegin();                                  // [sd]
    helios::fw::bootReport(helios::fw::sdLogWriter());         // [boot] reset cause, CrashReport, chip temp
    loadLimits();                                              // [limits] needs the card, before the link
    helios::fw::sensorsConfigure(g_limits);    // [sensors] ranges = 4-20 mA scaling
    helios::fw::actuatorsConfigure(g_limits);  // [can] [servo] [io] VESC ids, pole pairs, servo cal
    helios::fw::linkBegin(g_seq, helios::fw::sdLogWriter());  // [link]
    helios::fw::watchdogBegin();  // [wdt] last: kicking starts with the first tick
}

void loop() {
    g_timing.pass(micros());  // [wdt] the whole pass
    helios::fw::sensorsPoll();  // [sensors] read every chip that has new data
    // [can] poll
    helios::fw::linkPoll(millis(), micros());  // [link] commands + heartbeats
    {
        const uint32_t t0 = micros();
        helios::fw::sdLogService(g_seq.state(), g_seq.outputs());  // [sd] at most a few sectors; waits only with all outputs off
        g_timing.sd(micros() - t0);
    }
    helios::fw::linkSetSdOk(helios::fw::sdLogOk());  // [sd] SdOk flag; no log: no ARM, cold abort before ignition

    const uint32_t now = millis();
    if (now == g_lastTickMs) return;
    g_lastTickMs = now;
    const uint32_t tickStartUs = micros();

    helios::fw::sensorsRead(g_snap, now);  // [sensors] fills S/F/R/T channels
    helios::fw::actuatorsFill(g_snap, now);  // [can] [io] VESC channels, pulse, Teensy ADC, inputs
    {
        uint16_t health = 0;
        uint8_t vescFault[2] = {0, 0};
        helios::fw::actuatorsHealth(health, vescFault);  // [can] [servo] [io] from the last apply
        helios::fw::linkSetActuatorHealth(health, vescFault[0], vescFault[1]);  // [link] telemetry + SD log
        // [io] A20 lost or watchdog latched (outputs off): abort a running test, refuse ARM.
        g_seq.setOutputStageOk(helios::act::outputStageUsable(health), now);
        // [io] A21 lost: inputs unknown (read as off), the contactors stay driven.
        g_seq.setInputStageOk((health & helios::act::InputsLost) == 0);
    }
    helios::fw::linkTick(now, micros(), g_snap);  // [link] [sd] sequencer step, telemetry, logging
    helios::fw::actuatorsApply(now, g_seq, g_snap);  // [can] [servo] [io] apply outputs
    helios::fw::watchdogKick(now);  // [wdt] only here, at the end of a complete tick
    g_timing.tick(micros() - tickStartUs);
    {
        char msg[160];
        if (g_timing.report(now, helios::fw::watchdogLateTicks(), helios::fw::watchdogWorstGapMs(), msg, sizeof msg)) {
            if (helios::LogWriter* log = helios::fw::sdLogWriter()) log->text(micros(), msg);  // [wdt] [sd]
        }
        if (helios::fw::actuatorsI2cReport(now, msg, sizeof msg)) {
            if (helios::LogWriter* log = helios::fw::sdLogWriter()) log->text(micros(), msg);  // [io] [can] [sd]
        }
        if (helios::fw::sensorsReport(now, msg, sizeof msg)) {
            if (helios::LogWriter* log = helios::fw::sdLogWriter()) log->text(micros(), msg);  // [sensors] [sd]
        }
    }
}
