// HELIOS 1 PCU — BENCH firmware entry point (first power-on, one chip at a time).
//
//   cd firmware && pio run -e bench -t upload
//   then open a serial terminal on the Teensy USB port (any baud), type 'help'.
//
// This build has NO sequencer and NO operator link: it cannot ARM, pressurize
// or fire. The shell and its safety rules are in drivers/bench.* (tested on
// the PC). Igniter E1 and contactors K1/K2 are locked off; every output,
// pump and servo test switches itself off after a few seconds; an empty line
// stops everything. The 1 ms loop kicks the watchdog U3 like the PCU
// firmware does, so a hang drops all outputs in hardware. 'wdt trip' holds
// the kicks on purpose to test U3 and the U9 latch (ELEC-002 §7.5 step 7).
//
// Before flashing the real PCU firmware again: `pio run -e teensy41 -t upload`.

// helios headers before Arduino.h (Arduino's bit() macro, see actuators_teensy.cpp).
#include "actuators.h"
#include "bench.h"
#include "helios/limits.h"
#include "sensor_frontend.h"

#include "actuators_teensy.h"
#include "sd_logger.h"
#include "sensors_teensy.h"
#include "watchdog_teensy.h"

#include <Arduino.h>
#include <QNEthernet.h>

namespace {

namespace qn = qindesign::network;
using namespace helios;
using namespace helios::fw;

class SerialSink final : public TextSink {
public:
    void write(const char* text) override { Serial.print(text); }
};

SerialSink g_out;
BenchShell g_shell(g_out);
LineReader g_reader;
Snapshot g_snap;
BenchStatus g_status;
uint32_t g_lastTickMs = 0;

Limits g_limits;

void readLimits() {
    static char text[kMaxLimitsFileBytes];
    size_t len = 0;
    const LimitsError read = sdReadLimitsFile(text, sizeof text, len);
    Limits& limits = g_limits;
    if (read != LimitsError::None) {
        limits = unusableLimits(read);
        g_status.limitsParse = LimitsResult{};
        g_status.limitsParse.error = read;
    } else {
        g_status.limitsParse = parseLimits(text, len, limits);
    }
    g_status.limits = limits.info;
}

void fillStatus() {
    const SensorFrontend& f = sensorsFrontend();
    for (int i = 0; i < BenchStatus::kAdcs; ++i) {
        g_status.adcReady[i] = f.adcReady(i);
        g_status.adcSamples[i] = f.adcSamples(i);
        g_status.adcBadFrames[i] = f.adcBadFrames(i);
    }
    for (int i = 0; i < BenchStatus::kRtds; ++i) g_status.rtdReady[i] = f.rtdReady(i);
    for (int i = 0; i < BenchStatus::kTcs; ++i) g_status.tcReady[i] = f.tcReady(i);
    for (int i = 0; i < BenchStatus::kLcs; ++i) g_status.lcReady[i] = f.lcReady(i);
    g_status.dynSamples = f.dynSamples();
    g_status.refVolts = f.refValid() ? f.refVolts() : 0.0f;
    const uint8_t iepe[2] = {ch::PT28D, ch::VT33};
    for (int i = 0; i < 2; ++i) {
        float v = 0;
        g_status.iepeBiasV[i] = f.iepeBiasVolts(iepe[i], v) ? v : -1.0f;
    }
    g_status.iepeShortBelowV = f.cal(ch::PT28D).biasShortBelowV;
    g_status.iepeOpenAboveV = f.cal(ch::PT28D).biasOpenAboveV;
    static_assert(BenchStatus::kAdcs == kAdcCount && BenchStatus::kRtds == kRtdCount &&
                      BenchStatus::kTcs == kTcCount && BenchStatus::kLcs == kLcCount,
                  "bench status sized to the frontend");
    g_status.sdMounted = sdMounted();
    g_status.sdLogOk = false;  // the bench firmware writes no log
    g_status.ethLinkUp = qn::Ethernet.linkState();
    for (int i = 0; i < 2; ++i) g_status.vesc[i] = actuators().vesc(i);
    uint8_t vescFault[2];
    actuatorsHealth(g_status.actuatorHealth, vescFault);  // also A21 lost
    g_status.watchdogEdges = watchdogEdges();
    g_status.watchdogLate = watchdogLateTicks();
}

}  // namespace

void setup() {
    Serial.begin(115200);
    actuatorsBegin();  // all outputs off first
    sensorsBegin();
    sdMount();
    readLimits();
    // Hardware settings of the file (or the built-in ones if it has an error).
    sensorsConfigure(g_limits);
    actuatorsConfigure(g_limits);
    // Ethernet only to see the cable/PHY; nothing listens.
    const uint32_t ip = g_limits.cfg.pcuIp;
    qn::Ethernet.begin(IPAddress(static_cast<uint8_t>(ip >> 24), static_cast<uint8_t>((ip >> 16) & 0xFF),
                                 static_cast<uint8_t>((ip >> 8) & 0xFF), static_cast<uint8_t>(ip & 0xFF)),
                       IPAddress(255, 255, 255, 0), IPAddress(10, 10, 0, 1));
    watchdogBegin();  // last: kicking starts with the first tick
    const uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 3000) {
        watchdogKick(millis());  // keep U3 happy while the terminal opens
    }
    g_shell.banner();
}

void loop() {
    sensorsPoll();

    // Typed characters. At most 64 per pass so the 1 ms tick keeps its time.
    for (int i = 0; i < 64 && Serial.available() > 0; ++i) {
        const char c = static_cast<char>(Serial.read());
        const char* line = nullptr;
        if (g_reader.feed(c, line)) {
            fillStatus();
            g_shell.line(line, millis(), g_snap, g_status);
        }
    }

    const uint32_t now = millis();
    if (now == g_lastTickMs) return;
    g_lastTickMs = now;

    sensorsRead(g_snap, now);
    actuatorsFill(g_snap, now);
    uint16_t health = 0;
    uint8_t vescFault[2] = {0, 0};
    actuatorsHealth(health, vescFault);
    g_shell.tick(now, g_snap, health);
    actuatorsApplyCommand(now, g_shell.command(), g_snap);
    watchdogPause(g_shell.kickPaused());  // 'wdt trip' holds the kicks
    watchdogKick(now);  // only here, at the end of a complete tick
}
