// helios1-viewer: one recorded test, read whole, and what went wrong in it.
//
// Reads the PCU's SD log (LOGnnnn.H1L, every 1 ms sample, events, commands,
// limits) or a CSV: the console's recording (helios1_*.csv, 50 Hz) or the
// decoder's LOGnnnn_samples.csv. Then it goes through the samples once, with
// the limits the PCU used at that moment, and lists findings:
//
//   aborts          reason, the state, the channel and its value against the limit
//   abort limits    over a limit (even too briefly to abort), near a limit
//                   (kNearFraction of the sensor range, as the console colours it)
//   sensors         wire broken / short / stale, redundant sensors apart,
//                   off the nominal band, FT-14 against the LT-06 level
//   actuators       VESC fault codes and offline, TVC servos, valve switches,
//                   output stage, watchdog latch
//   commands, link  refused commands, heartbeat lost, bad packets
//   data            records lost (RAM ring full), samples missing, broken bytes
//                   skipped, a limits file the PCU could not use, bypassed limits
//
// Qt Core only (no widgets): the unit tests and `helios1-viewer --check` use it
// without a screen. It reads files and never opens a network port.
#pragma once

#include <QString>
#include <QStringList>
#include <cstdint>
#include <functional>
#include <vector>

#include "helios/limits.h"
#include "helios/protocol.h"

namespace viewer {

// What can be plotted: the 78 channels, then a few values that are not
// channels (the commands the PCU gave and the LOX flow from the level fall).
enum Extra : int {
    kPump1Cmd = helios::kChannelCount,
    kPump2Cmd,
    kTvc1Cmd,
    kTvc2Cmd,
    kFt14Level,
    kSeriesCount
};
QString seriesTag(int s);   // "PT-28", "PUMP-1 CMD"
QString seriesName(int s);  // "Chamber pressure (static)"
QString seriesUnit(int s);  // "bar(a)"
QString seriesLabel(int s); // "PT-28 Chamber pressure (static)"
// The sensor range the console draws (limits file range when known).
void seriesRange(int s, const helios::Limits* limits, double& lo, double& hi);

enum class Severity : uint8_t { Critical = 0, Warning = 1, Info = 2 };
enum class Category : uint8_t { Abort, Limit, Nominal, Sensor, Actuator, Command, Link, Data, Config };
QString severityText(Severity s);
QString categoryText(Category c);

struct Finding {
    Severity severity = Severity::Info;
    Category category = Category::Data;
    double t = 0;       // log seconds (from the first record)
    double tEnd = -1;   // end of an interval; -1: one moment
    int series = -1;    // what to plot for it, -1 none
    helios::State state = helios::State::Safe;  // state at t
    int count = 1;      // times it happened (intervals close together are merged)
    QString title;      // one line
    QString detail;     // the numbers
};

struct StateSpan {
    helios::State state;
    double t0;
    double t1;
};

// One row of the event list (SD log records, or what a CSV shows).
struct EventRow {
    enum Kind : uint8_t { State, Event, Command, Text, Link, Limits, Data, Actuators };
    double t = 0;
    Kind kind = Event;
    Severity severity = Severity::Info;
    QString text;
};
QString eventKindText(EventRow::Kind k);

struct ChannelStats {
    uint64_t n = 0;  // healthy finite samples
    float min = 0, max = 0;
    double sum = 0, sumT = 0;  // value x time [s], time
    uint64_t hotN = 0;  // the same in START / MAINSTAGE
    float hotMin = 0, hotMax = 0;
    double hotSum = 0, hotSumT = 0;
    uint64_t badSamples = 0;  // wire broken, short or stale
    bool notFitted = false;   // ever NotFitted
    bool allNotFitted = true;
    double mean() const { return n ? sum / sumT : 0.0; }
    double hotMean() const { return hotN ? hotSum / hotSumT : 0.0; }
};

// How close one abort limit came, over the whole log.
struct LimitUse {
    QString tag;        // "PT-28"
    int channel = -1;   // the channel or the group's first member
    float low = -helios::kNoLimit, high = helios::kNoLimit;
    uint16_t states = 0, persistMs = 0, persistStartMs = 0;
    bool bypassed = false, placeholder = false;
    bool watched = false;      // was active in a state the log went through
    double closest = 1e30;     // smallest margin to the limit, in its unit (< 0: over)
    double closestFrac = 1e30; // the same as a fraction of the sensor range
    double closestT = -1;
    float closestValue = 0;
    helios::State closestState = helios::State::Safe;
    double nearS = 0, overS = 0;  // time spent near / over it
};

class LogData {
public:
    enum class Kind { SdLog, ConsoleCsv, DecoderCsv };

    // csvLimits: the limits to check a CSV against (a CSV has none of its own);
    // nullptr = the built-in values. progress(0..100) may return false to stop.
    bool load(const QString& path, const helios::Limits* csvLimits, QString* error,
              const std::function<bool(int)>& progress = {});

    // ------------------------------------------------------------ the file
    Kind kind = Kind::SdLog;
    QString path;
    QString kindText() const;
    uint32_t sessionId = 0;
    QString firmware;
    int protocolVersion = 0;
    qint64 startUnixMs = 0;     // 0: the PCU clock was not set
    bool laterBoot = false;     // the file holds a later boot too: only the first is read
    uint64_t fileBytes = 0;

    // ------------------------------------------------------------ samples
    std::vector<double> t;                    // log seconds, ascending
    std::vector<uint8_t> state;               // helios::State
    std::vector<std::vector<float>> v;        // [series][sample]; NaN = no value
    std::vector<std::vector<std::pair<uint32_t, uint8_t>>> statusChanges;  // [channel]: (sample, ChannelStatus)
    uint8_t statusAt(int channel, size_t sample) const;
    size_t size() const { return t.size(); }
    double duration() const { return t.empty() ? 0.0 : t.back(); }
    // Last sample at or before seconds (0 if before the first).
    size_t indexAt(double seconds) const;
    helios::State stateAt(double seconds) const;

    // ------------------------------------------------------------ the test
    std::vector<StateSpan> spans;
    double t0 = -1;              // first START (T0)
    double burnEnd = -1;         // end of the first burn (START/MAINSTAGE left)
    int stageSeconds = 0;        // burn time set
    struct Abort {
        double t = 0;
        helios::AbortReason reason = helios::AbortReason::None;
        int channel = -1;
        helios::State inState = helios::State::Safe;
    };
    std::vector<Abort> aborts;
    // The reason the first sample already carries (an abort before this file).
    helios::AbortReason abortBefore = helios::AbortReason::None;
    helios::State highestState = helios::State::Safe;  // furthest in the sequence
    // "T+1.234 s" from T0 when there is one, else "12.345 s".
    QString timeText(double seconds) const;
    helios::State endState() const;  // of the last sample
    // The file stops in the middle of a test: what followed is not in it.
    bool cutShort() const { return endState() != helios::State::Safe && endState() != helios::State::Safing; }
    // One line: how the test ended.
    QString verdict() const;
    // 0 ok (green), 1 warning (amber), 2 aborted or critical (red).
    int verdictLevel() const;

    // Key numbers of the burn (NaN when not there).
    double pcMeanMainstage = 0;   // PT-28 group vote, MAINSTAGE mean
    double pcPeak = 0;            // PT-28 group vote, peak in START/MAINSTAGE
    double loxPumpPeak = 0;       // ST-12 vote, krpm
    double fuelPumpPeak = 0;      // ST-19 vote, krpm
    double thrustPeak = 0;        // WT-34, kN
    double mainstageS = 0;        // time in MAINSTAGE

    // ------------------------------------------------------------ findings
    std::vector<Finding> findings;   // sorted: critical first, then by time
    int count(Severity s) const;
    std::vector<EventRow> events;    // by time
    std::vector<ChannelStats> stats; // [channel]
    std::vector<LimitUse> limitUse;
    bool haveLimits = false;         // limits known (SD log: a complete Limits set; CSV: given or built-in)
    helios::Limits limits;           // the last set in use
    QString limitsText;              // "file v3 · CRC 1A2B3C4D" / "built-in"
    uint64_t samplesRead = 0;
    uint64_t lostRecords = 0;        // Overrun records
    uint64_t skippedBytes = 0;       // broken bytes between good records
    uint64_t missingSamples = 0;     // ms without a sample outside SAFE (the PCU loop ran late)
    uint32_t maxHeartbeatGapMs = 0;  // Link records
    uint64_t badPackets = 0;         // Link records: rxBad
    int linkRecords = 0;

private:
    struct Analyzer;
    bool loadSdLog(Analyzer& a, QString* error, const std::function<bool(int)>& progress);
    bool loadCsv(Analyzer& a, QString* error, const std::function<bool(int)>& progress);
};

}  // namespace viewer
