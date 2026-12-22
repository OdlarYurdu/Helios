// HELIOS 1 PCU — bench test shell: first power-on of the PCU, one chip and
// one output at a time, from a terminal on the Teensy USB port.
//
// Built only into the separate bench firmware (`pio run -e bench`,
// firmware/bench/bench_main.cpp). That firmware has no sequencer and no
// link: it cannot ARM, pressurize or fire. This file is the logic and the
// safety rules; the Teensy glue only moves bytes. Tested on the PC by
// test/test_bench.cpp.
//
// Safety rules (decided Dec 2026: valves yes, igniter no):
//   - E1 (igniter) can never be switched on here.
//   - K1/K2 (main contactors) neither: closing them without the pre-charge
//     sequence welds them. Test the VESCs from a current-limited bench supply.
//   - Every output switches itself off after BenchConfig::outputOnMaxMs.
//   - Pumps: at most pumpMaxKrpm for at most pumpMaxMs (a dry pump must not
//     spin fast), then the set point goes back to 0.
//   - TVC servos: at most +-servoMaxDeg, released after servoMaxMs.
//   - "stop" (or an empty line) switches everything off at once.
//   - "wdt trip" holds the watchdog kicks until the U9 latch reports the trip
//     on WDT_OK (or wdtTripTimeoutMs passes), then kicks again. Everything
//     the shell had on is switched off, so after S2 WDT RESET nothing comes
//     back by itself (ELEC-002 §7.5 step 7).
//   - While a pump or servo test runs, both TVC servos are powered (the one
//     not being tested holds 0 deg): the actuator driver powers them as a pair.
//   The hardware layers still apply: E-stop chain, supply switches, and the
//   watchdog U3, which the bench firmware kicks from its 1 ms loop.
//
// No Arduino, no heap.
#pragma once

#include <cstddef>
#include <cstdint>

#include "actuators.h"
#include "helios/limits.h"
#include "helios/sequencer.h"
#include "vesc_can.h"

namespace helios::fw {

// Where the shell prints (the USB serial port on the Teensy).
class TextSink {
public:
    virtual void write(const char* text) = 0;

protected:
    ~TextSink() = default;
};

// Collects typed characters into lines. "\r", "\n" and "\r\n" each end one
// line (a CR LF terminal must not send an extra empty line: an empty line
// means "stop all"). Backspace deletes. Over-long lines are cut.
class LineReader {
public:
    // Returns true when c ends a line; line then points to it (no line end).
    bool feed(char c, const char*& line);

private:
    char buf_[96] = {};
    size_t len_ = 0;
    bool lastWasCr_ = false;
};

struct BenchConfig {
    uint32_t outputOnMaxMs = 5000;
    float pumpMaxKrpm = 3.0f;
    uint32_t pumpMaxMs = 3000;
    float servoMaxDeg = 10.0f;
    uint32_t servoMaxMs = 10000;
    uint32_t watchPeriodMs = 200;  // 'watch' prints 5 times a second
    uint32_t wdtTripTimeoutMs = 500;  // U3 must trip in 57-69 ms; well past that = FAIL
};

// Everything the shell shows that is not in the Snapshot. Filled by the
// Teensy glue before each line() call.
struct BenchStatus {
    // Wiring Rev B.4: AFE-S1..S5, R.0..R.6, T.0..T.7, L.0..L.2 (sensor_frontend.h).
    static constexpr int kAdcs = 5;
    static constexpr int kRtds = 7;
    static constexpr int kTcs = 8;
    static constexpr int kLcs = 3;
    bool adcReady[kAdcs] = {};
    uint32_t adcSamples[kAdcs] = {};
    uint32_t adcBadFrames[kAdcs] = {};
    bool rtdReady[kRtds] = {};
    bool tcReady[kTcs] = {};
    bool lcReady[kLcs] = {};
    uint32_t dynSamples = 0;  // AD7606 conversions read
    float refVolts = 0.0f;    // +5V_REF read-back (AFE-S3 CH6), 0 = not valid
    // IEPE bias of PT-28D (D.6) and VT-33 (D.7), sensor volts; negative = no reading yet.
    float iepeBiasV[2] = {-1.0f, -1.0f};
    float iepeShortBelowV = 0.0f;  // dyn.iepe_short_below_v (0 = off)
    float iepeOpenAboveV = 0.0f;   // dyn.iepe_open_above_v (0 = off)
    bool sdMounted = false;
    bool sdLogOk = false;
    LimitsInfo limits;
    LimitsResult limitsParse;  // line and key of a parse error
    bool ethLinkUp = false;
    VescStatus vesc[2];
    uint16_t actuatorHealth = 0;  // act:: bits
    uint32_t watchdogEdges = 0;
    uint32_t watchdogLate = 0;
};

class BenchShell {
public:
    explicit BenchShell(TextSink& out, const BenchConfig& cfg = BenchConfig{});

    void banner();

    // One line typed on the terminal, without the line end.
    void line(const char* text, uint32_t nowMs, const Snapshot& snap, const BenchStatus& st);

    // Every millisecond: time-outs and the 'watch' printout.
    // actuatorHealth: act:: bits (A21 lost = WDT OK cannot be read).
    void tick(uint32_t nowMs, const Snapshot& snap, uint16_t actuatorHealth);

    // What the outputs should do now. Give it to Actuators::update().
    ActuatorCommand command() const;

    uint16_t outputs() const { return outputs_; }
    bool watching() const { return watch_ != kNone; }

    // True while 'wdt trip' runs: the loop must not kick U3.
    bool kickPaused() const { return tripping_; }

    // Outputs that may be switched here (all but E1, K1, K2).
    static bool outputAllowed(uint8_t output);

private:
    static constexpr uint8_t kNone = 0xFF;

    void printf(const char* fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 2, 3)))
#endif
        ;
    void help();
    void status(const BenchStatus& st);
    void readAll(const Snapshot& snap);
    void readOne(uint8_t ch, const Snapshot& snap);
    void inputs(const Snapshot& snap);
    void can(const BenchStatus& st);
    void out(const char* tag, const char* onOff, uint32_t nowMs, const Snapshot& snap);
    void pump(const char* which, const char* krpm, uint32_t nowMs);
    void servo(const char* which, const char* deg, uint32_t nowMs);
    void stopAll(const char* why);
    void wdt(const char* arg, uint32_t nowMs, const Snapshot& snap, const BenchStatus& st);

    TextSink& out_;
    BenchConfig cfg_;
    uint16_t outputs_ = 0;
    uint32_t outputOnAt_[out::COUNT] = {};
    float pumpKrpm_[2] = {0, 0};
    uint32_t pumpAt_[2] = {0, 0};
    bool servoOn_[2] = {false, false};
    float servoDeg_[2] = {0, 0};
    uint32_t servoAt_[2] = {0, 0};
    uint8_t watch_ = kNone;
    uint32_t lastWatchMs_ = 0;
    bool tripping_ = false;
    uint32_t tripAt_ = 0;
};

}  // namespace helios::fw
