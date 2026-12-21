// Which abort limits the PCU is using, as far as the ground station can
// tell, and how close each channel is to them.
//
// Since protocol v4 the PCU sends the values it uses (MsgType::Limits, all
// pages within about a second of the link coming up). Until they arrive, or
// from an older PCU, the ground station still knows the values when:
//   - the PCU uses its built-in limits (or the file was refused: then the
//     built-in values watch the stand),
//   - the PCU's file is the built-in values written by
//     `helios1-logdecode --write-limits` (same CRC), e.g. config/helios1-limits.txt,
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
    // The values of that file, or nullptr if none was loaded.
    const helios::Limits* fileLimits() const { return haveFile_ ? &file_ : nullptr; }

    // The values the PCU sent (Link::limitsReceived).
    void setFromPcu(const helios::Limits& l);
    bool havePcu() const { return havePcu_; }
    // Forget them (a replay starting again from the beginning).
    void clearPcu() { havePcu_ = false; }

    // The limits the PCU uses, or nullptr if they are not known here.
    const helios::Limits* active(const helios::Telemetry& t) const;

    // How a channel stands against the limits active in the current state.
    enum Level : uint8_t { Clear = 0, Near = 1, Over = 2 };
    // Near: within 5 % of the sensor range on the safe side, and not inside
    // the channel's nominal band (helios::limitLevel).
    static Level level(const helios::Limits& l, const helios::Telemetry& t, int channel);

    // The limit a channel crossed (for the abort panel): the redline on this
    // channel, active in `state`, that the values in t break, read as the PCU
    // votes (a pair: the lower one for a low limit); the first one active in
    // `state` if none. nullptr if the channel has none.
    static const helios::Redline* redlineFor(const helios::Limits& l, int channel, helios::State state,
                                             const helios::Telemetry& t);
    // "below 18.2 bar(a)", "above 26 bar(a)", "below 22 or above 30 krpm".
    static QString limitText(const helios::Redline& r);
    // Tags of the sensors whose limit is switched off, e.g. "TT-37-1, TT-37-2".
    static QString bypassText(const helios::Limits& l);
    // The same, short for the header: "TT-37-1,2,4".
    static QString bypassShort(const helios::Limits& l);

private:
    helios::Limits pcu_;
    bool havePcu_ = false;
    QString path_;
    helios::Limits file_;
    bool haveFile_ = false;
    helios::Limits builtIn_ = helios::builtInLimits();
    // CRC of the built-in values written as a file with this version.
    mutable uint16_t crcVersion_ = 0;
    mutable uint32_t builtInCrc_ = 0;
};
