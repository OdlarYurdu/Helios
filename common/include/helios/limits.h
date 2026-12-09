// HELIOS 1 — limits file: abort limits, sequencer timings and pump speeds
// read from a text file on the PCU's SD card (helios1-limits.txt).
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
//   pump.lox_krpm = 46
//   redline.PT-28.low = 18.2
//   redline.PT-28.low.ms = 20
//   redline.TT-37-1.bypass = 1   sensor not fitted: limit OFF (TT-37-1..4 only)
//
// Plain C++17, no heap, no Qt: the Teensy firmware uses this file too.
#pragma once

#include <cstddef>
#include <cstdint>

#include "helios/config.h"
#include "helios/redlines.h"

namespace helios {

constexpr size_t kMaxRedlines = 32;          // Sequencer::persist_ size
constexpr size_t kMaxLimitsFileBytes = 16384;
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
    COUNT
};

const char* limitsErrorText(LimitsError e);

// Where the limits in use came from.
enum class LimitsSource : uint8_t {
    BuiltIn = 0,  // compiled in (simulator, tests). ARM allowed.
    File = 1,     // from the SD card (or the simulator's --limits file)
};

struct LimitsInfo {
    LimitsSource source = LimitsSource::BuiltIn;
    LimitsError error = LimitsError::None;
    uint16_t version = 0;  // "version" from the file, 0 for built-in
    uint32_t crc = 0;      // CRC-32 of the whole file, 0 for built-in
    uint16_t line = 0;     // line of the first error, 0 if none

    bool ok() const { return error == LimitsError::None; }
};

struct Limits {
    SequencerConfig cfg;
    Redline redlines[kMaxRedlines] = {};
    uint8_t redlineCount = 0;
    LimitsInfo info;
};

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
