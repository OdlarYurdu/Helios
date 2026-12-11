// helios headers before Arduino.h (Arduino's bit() macro, see actuators_teensy.cpp).
#include "watchdog_teensy.h"

#include "pins.h"
#include "watchdog.h"

#include <Arduino.h>

namespace helios::fw {
namespace {

class KickPin : public DigitalOut {
public:
    void write(bool high) override { digitalWriteFast(pins::kWatchdogKick, high ? HIGH : LOW); }
};

KickPin g_pin;
WatchdogKicker g_wdt(g_pin);

}  // namespace

void watchdogBegin() {
    pinMode(pins::kWatchdogKick, OUTPUT);
    g_wdt.begin(millis());
}

void watchdogKick(uint32_t nowMs) { g_wdt.tick(nowMs); }
void watchdogPause(bool paused) { g_wdt.pause(paused); }
uint32_t watchdogEdges() { return g_wdt.edges(); }
uint32_t watchdogLateTicks() { return g_wdt.lateTicks(); }
uint32_t watchdogWorstGapMs() { return g_wdt.worstGapMs(); }

}  // namespace helios::fw
