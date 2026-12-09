// Which abort limits the PCU is using, as far as the ground station can
// tell, and how close each channel is to them.
//
// The PCU only sends the version and CRC of its limits file, not the values.
// The ground station knows the values when:
//   - the PCU uses its built-in limits (or the file was refused: then the
//     built-in values watch the stand),
//   - the PCU's file is the built-in values written by
//     `helios1-sim --write-limits` (same CRC), e.g. config/helios1-limits.txt,
//   - the operator started helios1-ground with --limits <the same file>.
// Otherwise the values are unknown here, and the GUI says so instead of
// showing numbers that may be wrong.
#pragma once

#include <QString>

#include "helios/limits.h"
#include "helios/protocol.h"

class LimitView {
public:
    // A file given with --limits. Returns false (and why) if it has an error.
    bool loadFile(const QString& path, QString* error);
    QString filePath() const { return path_; }

    // The limits the PCU uses, or nullptr if they are not known here.
    const helios::Limits* active(const helios::Telemetry& t) const;

    // How a channel stands against the limits active in the current state.
    enum Level : uint8_t { Clear = 0, Near = 1, Over = 2 };
    // Near: within kNearFraction of the sensor span on the safe side.
    static constexpr float kNearFraction = 0.05f;
    static Level level(const helios::Limits& l, const helios::Telemetry& t, int channel);

    // The limit a channel crossed (for the abort panel): the redline on
    // this channel, active in `state`, that `value` is outside of, or the
    // first one active in `state` if none. nullptr if the channel has none.
    static const helios::Redline* redlineFor(const helios::Limits& l, int channel, helios::State state, float value);
    // "below 18.2 bar(a)", "above 26 bar(a)", "below 38 or above 62 krpm".
    static QString limitText(const helios::Redline& r);

private:
    QString path_;
    helios::Limits file_;
    bool haveFile_ = false;
    helios::Limits builtIn_ = helios::builtInLimits();
    // CRC of the built-in values written as a file with this version.
    mutable uint16_t crcVersion_ = 0;
    mutable uint32_t builtInCrc_ = 0;
};
