// HELIOS 1 — limits file: every setting of the stand in one text file on
// the PCU's SD card (helios1-limits.txt): abort limits and the states they
// are active in, sequencer timings, pump speeds, sensor ranges, nominal
// bands, the hardware settings of the PCU drivers (VESC, TVC servos, pulse
// inputs) and the PCU's IP address. The console reads the same file
// (--limits).
//
// Rules (HEL1-ELEC-001 §6, decided Dec 2026):
//   - The PCU reads the file once, at power-on. It is locked from then on:
//     Sequencer::setLimits() only works in SAFE, and the firmware never calls
//     it again after boot. To change a limit: edit the file, restart the PCU.
//   - No card, no file, or any error in the file -> ARM is refused. The
//     built-in limits still watch the stand in SAFE, but no test can start.
//   - Missing keys keep their built-in value. Unknown keys, bad numbers,
//     values out of range and duplicate keys are errors (a typo must not
//     silently leave the old value in place).
//   - The file's CRC-32 goes to the ground station in every telemetry packet,
//     so the operator can see which file the PCU is using.
//
// File format (docs/LIMITS.md, example: config/helios1-limits.txt):
//   # comment            (anything after '#' on a line)
//   format = 1           required, must be 1
//   version = 7          required, 1..65535: your revision number
//   pump.lox_krpm = 26
//   redline.PT-28.low = 18.2
//   redline.PT-28.low.ms = 20
//   redline.TT-37-1.bypass = 1   sensor not fitted: limit OFF (TT-37-1..4 only)
//   redline.PT-28.low.states = MAINSTAGE      states the limit is active in
//   range.PT-28 = 0 .. 40                     sensor range (4-20 mA span)
//   nominal.PT-28 = 18.2 .. 22                nominal band (console only),
//   nominal.PT-28.states = MAINSTAGE          or "nominal.TT-02 = none"
//   net.pcu_ip = 10.10.0.10
//
// Plain C++17, no heap, no Qt: the Teensy firmware uses this file too.
#pragma once

#include <cstddef>
#include <cstdint>

#include "helios/config.h"
#include "helios/redlines.h"

namespace helios {

constexpr size_t kMaxRedlines = 32;          // Sequencer::persist_ size
constexpr size_t kMaxLimitsFileBytes = 65536;  // the example file is ~33 kB
constexpr const char* kLimitsFileName = "helios1-limits.txt";

enum class LimitsError : uint8_t {
    None = 0,
    NoCard,          // firmware: SD card missing or unreadable
    NoFile,          // firmware: helios1-limits.txt not on the card
    TooLong,         // file larger than kMaxLimitsFileBytes, or a line > 160 chars
    BadLine,         // a line that is not "key = value"
    UnknownKey,
    BadNumber,
    OutOfRange,      // a value outside the range allowed for its key
    Duplicate,       // the same key twice
    MissingFormat,   // no "format = 1"
    MissingVersion,  // no "version = N"
    CrossCheck,      // values that do not fit together (see LimitsResult::key)
    NotBypassable,   // "redline.TAG.bypass" for a limit that must never be off
    BadState,        // a state name in a ".states" list that is not a state
    COUNT
};

const char* limitsErrorText(LimitsError e);

// Where the limits in use came from.
enum class LimitsSource : uint8_t {
    BuiltIn = 0,  // compiled in (tests, the console without a file). ARM allowed.
    File = 1,     // from the SD card (or the console's --limits file)
};

struct LimitsInfo {
    LimitsSource source = LimitsSource::BuiltIn;
    LimitsError error = LimitsError::None;
    uint16_t version = 0;  // "version" from the file, 0 for built-in
    uint32_t crc = 0;      // CRC-32 of the whole file, 0 for built-in
    uint16_t line = 0;     // line of the first error, 0 if none

    bool ok() const { return error == LimitsError::None; }
};

// What a pressure sensor measures against (range.TAG.reference).
enum class PressureRef : uint8_t { Absolute = 0, Gauge = 1 };

// Per channel: the sensor range, the pressure reference and the nominal band.
struct ChannelSetup {
    // Sensor range. For a 4-20 mA transmitter (min at 4 mA, max at 20 mA) or
    // a 0.5-4.5 V sensor (min at 0.5 V, max at 4.5 V) this IS the
    // calibration. Other channels: the range the console draws. Abort limits
    // must lie inside it.
    float min = 0;
    float max = 0;
    // Pressure channels: the sensor reads against vacuum or the air around
    // it. On a bar(a) channel the PCU adds ambient.bar_a to a gauge sensor;
    // on a bar channel it takes it off an absolute sensor. Not used for
    // other units.
    PressureRef reference = PressureRef::Gauge;
    // Nominal band: where the value should be in the states in nomStates.
    // Console only (amber value, a log line): it never aborts.
    // nomStates == 0: no band.
    float nomLow = 0;
    float nomHigh = 0;
    uint16_t nomStates = 0;
};

// The console checks a nominal band only after this long in a state (pressures,
// speeds and the LOX line temperatures settle after a state change, e.g. TT-16
// chills down in the first ~2 s of the burn), and warns once a value has been
// outside its band for kNominalWarnMs.
constexpr uint32_t kNominalSettleMs = 2000;
constexpr uint32_t kNominalWarnMs = 500;

// Is the nominal band of this channel checked in state s?
inline bool nominalActive(const ChannelSetup& c, State s) {
    return (c.nomStates & stateBit(s)) != 0;
}

struct Limits {
    SequencerConfig cfg;
    Redline redlines[kMaxRedlines] = {};
    uint8_t redlineCount = 0;
    ChannelSetup chan[kChannelCount] = {};
    LimitsInfo info;
};

// vote.tolerance_* with the sensor ranges of these limits: the PCU, the console
// and the viewer all decide with it whether two sensors disagree.
VoteTolerance voteToleranceOf(const SequencerConfig& cfg, const ChannelSetup (&chan)[kChannelCount]);
inline VoteTolerance voteToleranceOf(const Limits& l) { return voteToleranceOf(l.cfg, l.chan); }

// How a reading stands against the abort limits active in `state`, for the
// console's colours. Near: within kNearFraction of the sensor range from an
// active limit, on the safe side. A value inside its own nominal band (active
// in that state) is never Near: the band is where it should be, even when the
// limit is close to it (the chamber pressure runs 1.8 bar above its 18.2 bar
// floor, less than 5 % of the 0 .. 40 bar range).
enum class LimitLevel : uint8_t { Clear = 0, Near = 1, Over = 2 };
constexpr float kNearFraction = 0.05f;
LimitLevel limitLevel(const Limits& l, State state, uint8_t channel, float value);

// Built-in sensor ranges (kChannels) and nominal bands (kNominalBands).
ChannelSetup builtInChannel(uint8_t channel);

// Nominal bands compiled in: from the sensor list (Helios1SensorList.xlsx,
// "Expected operating value") and the team's working numbers. PLACEHOLDER.
struct NominalBand {
    uint8_t channel;
    float low;
    float high;
    uint16_t states;
};
extern const NominalBand kNominalBands[];
extern const size_t kNominalBandCount;

// State names as the file writes them: SAFE, ARMED, PRESSURIZE, CHILLDOWN,
// READY, TERMINAL, IGNITION, START, MAINSTAGE, SHUTDOWN, PURGE, SAFING.
const char* stateFileName(State s);
// "START MAINSTAGE", or "ALL" for every state. Returns the length written.
size_t formatStates(uint16_t mask, char* buf, size_t cap);
// Parses a list of state names (spaces and/or commas between them, ALL for
// every state). false on an unknown name or an empty list.
bool parseStates(const char* text, uint16_t& mask);

// a.b.c.d <-> (a << 24) | (b << 16) | (c << 8) | d
bool parseIp4(const char* text, uint32_t& ip);
size_t formatIp4(uint32_t ip, char* buf, size_t cap);

// The compiled-in values: SequencerConfig{} and kRedlines.
Limits builtInLimits();

// Same values, but marked "the file could not be used": ARM refused.
Limits unusableLimits(LimitsError why, uint16_t line = 0, uint32_t crc = 0);

struct LimitsResult {
    LimitsError error = LimitsError::None;
    uint16_t line = 0;    // 1-based line of the error, 0 = whole file
    char key[48] = {};    // the key (or the cross-check) that failed
    bool ok() const { return error == LimitsError::None; }
};

// Parses a limits file. Keys in the file replace the built-in values. On
// error, out = unusableLimits(...): built-in values, ARM refused, never a
// half-read mix.
LimitsResult parseLimits(const char* text, size_t len, Limits& out);

// Writes l as a complete limits file (every key, with comments). For the
// built-in values this is config/helios1-limits.txt. Returns the length
// without the closing '\0', or 0 if cap is too small.
size_t writeLimits(const Limits& l, uint16_t version, char* buf, size_t cap);

// The non-redline keys in file order, as raw 32-bit values (float, uint32 or
// int32 bits). The PCU sends them to the console this way (MsgType::Limits):
// both sides compile the same key table, and the protocol version changes
// when the table does.
size_t limitsKeyCount();
const char* limitsKeyName(size_t i);
uint32_t limitsKeyRaw(const SequencerConfig& c, size_t i);
void setLimitsKeyRaw(SequencerConfig& c, size_t i, uint32_t raw);

}  // namespace helios
