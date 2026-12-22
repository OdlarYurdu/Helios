#include "LogData.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLocale>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>

#include "../gui/Format.h"
#include "helios/io.h"
#include "helios/sdlog.h"

using namespace helios;

namespace viewer {

namespace {

constexpr double kMergeGapS = 1.0;      // findings this close together are one, with a count
constexpr double kMaxDtS = 0.1;         // a gap longer than this adds no time to "near for"
constexpr double kCsvGapS = 0.5;        // console recording: no packet this long = link gap
constexpr qint64 kGiveUpBytes = 16ll << 20;  // SD log: no valid record this long = the pre-allocated tail
const float kNaN = std::numeric_limits<float>::quiet_NaN();

bool badStatus(uint8_t s) {
    return s == static_cast<uint8_t>(ChannelStatus::WireBroken) || s == static_cast<uint8_t>(ChannelStatus::Short) ||
           s == static_cast<uint8_t>(ChannelStatus::Stale);
}

bool isAbortChannel(int c) {
    return c >= 0 && c < kChannelCount &&
           (kChannels[c].role == Role::Abort || kChannels[c].role == Role::ControlAbort);
}

QString tag(int c) { return seriesTag(c); }

QString num(double v, int channel) {
    if (channel >= 0 && channel < kChannelCount) return fmt::value(channel, static_cast<float>(v));
    return QStringLiteral("%1 %2").arg(v, 0, 'f', 2).arg(seriesUnit(channel));
}

QString spanText(double s) {
    if (s < 1.0) return QStringLiteral("%1 ms").arg(std::llround(s * 1000.0));
    if (s < 120.0) return QStringLiteral("%1 s").arg(s, 0, 'f', 2);
    return QStringLiteral("%1 min").arg(s / 60.0, 0, 'f', 1);
}

QString stateText(State s) { return QString::fromUtf8(stateName(s)); }

QString ipText(uint32_t ip) {
    return QStringLiteral("%1.%2.%3.%4").arg(ip & 0xFF).arg((ip >> 8) & 0xFF).arg((ip >> 16) & 0xFF).arg(ip >> 24);
}

QString healthText(uint16_t bits, const uint8_t vescFault[2]) {
    QStringList out;
    for (int b = 0; b < act::kBits; ++b) {
        const auto m = static_cast<uint16_t>(1u << b);
        if (!(bits & m)) continue;
        QString s = QString::fromUtf8(actuatorBitText(m));
        if (m == act::Vesc1Fault || m == act::Vesc2Fault)
            s += QStringLiteral(": ") + QString::fromUtf8(vescFaultText(vescFault[m == act::Vesc1Fault ? 0 : 1]));
        out << s;
    }
    return out.isEmpty() ? QStringLiteral("all OK") : out.join(QStringLiteral("; "));
}

QString limitsInfoText(const LimitsInfo& i) {
    if (i.source == LimitsSource::BuiltIn && i.ok()) return QStringLiteral("built-in values");
    QString s = i.source == LimitsSource::File
                    ? QStringLiteral("file version %1 · CRC %2").arg(i.version).arg(QString::number(i.crc, 16).toUpper().rightJustified(8, QLatin1Char('0')))
                    : QStringLiteral("built-in values");
    if (!i.ok()) {
        s += QStringLiteral(" · NOT USABLE: %1").arg(QString::fromUtf8(limitsErrorText(i.error)));
        if (i.line) s += QStringLiteral(" (line %1)").arg(i.line);
    }
    return s;
}

// The go/no-go checks that are red, with the console's names (CommandPanel).
QString redChecks(uint16_t checks) {
    static const struct { uint16_t bit; const char* name; } kNames[] = {
        {check::SafeChain, "E-stop chain"},     {check::ArmKey, "ARM key"},
        {check::ValvesSw, "VALVES switch"},     {check::IgniterSw, "IGNITER switch"},
        {check::Precharge, "Pre-charge done"},  {check::TanksInBand, "Tanks in pressure band"},
        {check::LoxChilled, "LOX pump cold"},   {check::SensorsOk, "Abort sensors OK"},
        {check::Link, "PCU hears us"},          {check::PumpsStopped, "Pumps stopped"},
        {check::TvcInPosition, "TVC servos at hold angle"}, {check::SdLog, "SD card log"},
        {check::VescOk, "Pump controllers OK"},
    };
    QStringList red;
    for (const auto& n : kNames)
        if ((check::kAllForFire & n.bit) && !(checks & n.bit)) red << QString::fromUtf8(n.name);
    return red.join(QStringLiteral(", "));
}

// What to plot for an abort that names no channel.
int abortSeries(AbortReason r) {
    switch (r) {
        case AbortReason::StartPcLow: return ch::PT28;
        case AbortReason::IgniterNoConfirm: return ch::IT35_1;
        case AbortReason::PrechargeFailed: return ch::BUS1;
        case AbortReason::PressurizeTimeout: return ch::PT04;
        case AbortReason::ChilldownTimeout: return ch::TT10_1;
        case AbortReason::VescFault: return ch::ST12_1;
        default: return -1;
    }
}

int actuatorSeries(uint16_t bit) {
    switch (bit) {
        case act::Vesc1Offline:
        case act::Vesc1Fault: return ch::ST12_1;
        case act::Vesc2Offline:
        case act::Vesc2Fault: return ch::ST19_1;
        case act::Tvc1Fault:
        case act::Tvc1NoFeedback: return ch::ZT40_1;
        case act::Tvc2Fault:
        case act::Tvc2NoFeedback: return ch::ZT40_2;
        default: return -1;
    }
}

}  // namespace

// ---------------------------------------------------------------- series ----

QString seriesTag(int s) {
    if (s >= 0 && s < kChannelCount) return QString::fromUtf8(kChannels[s].tag);
    switch (s) {
        case kPump1Cmd: return QStringLiteral("PUMP-1 CMD");
        case kPump2Cmd: return QStringLiteral("PUMP-2 CMD");
        case kTvc1Cmd: return QStringLiteral("TVC-1 CMD");
        case kTvc2Cmd: return QStringLiteral("TVC-2 CMD");
        case kFt14Level: return QStringLiteral("FT-14 LVL");
        default: return QStringLiteral("?");
    }
}

QString seriesName(int s) {
    if (s >= 0 && s < kChannelCount) return QString::fromUtf8(kChannels[s].name);
    switch (s) {
        case kPump1Cmd: return QStringLiteral("LOX pump speed command");
        case kPump2Cmd: return QStringLiteral("Fuel pump speed command");
        case kTvc1Cmd: return QStringLiteral("TVC servo 1 command");
        case kTvc2Cmd: return QStringLiteral("TVC servo 2 command");
        case kFt14Level: return QStringLiteral("LOX flow from the LT-06 level fall");
        default: return {};
    }
}

QString seriesUnit(int s) {
    if (s >= 0 && s < kChannelCount) return QString::fromUtf8(unitText(kChannels[s].unit));
    switch (s) {
        case kPump1Cmd:
        case kPump2Cmd: return QStringLiteral("krpm");
        case kTvc1Cmd:
        case kTvc2Cmd: return QString::fromUtf8(unitText(Unit::Deg));  // as ZT-40: one lane for position and command
        case kFt14Level: return QStringLiteral("L/s");
        default: return {};
    }
}

QString seriesLabel(int s) { return seriesTag(s) + QLatin1Char(' ') + seriesName(s); }

void seriesRange(int s, const Limits* limits, double& lo, double& hi) {
    if (s >= 0 && s < kChannelCount) {
        lo = kChannels[s].min;
        hi = kChannels[s].max;
        if (limits && limits->chan[s].max > limits->chan[s].min) {
            lo = limits->chan[s].min;
            hi = limits->chan[s].max;
        }
        return;
    }
    switch (s) {
        case kPump1Cmd:
        case kPump2Cmd: lo = 0; hi = kChannels[ch::ST12_1].max; return;
        case kTvc1Cmd:
        case kTvc2Cmd: lo = kChannels[ch::ZT40_1].min; hi = kChannels[ch::ZT40_1].max; return;
        case kFt14Level: lo = kChannels[ch::FT14].min; hi = kChannels[ch::FT14].max; return;
        default: lo = 0; hi = 1; return;
    }
}

QString severityText(Severity s) {
    switch (s) {
        case Severity::Critical: return QStringLiteral("CRITICAL");
        case Severity::Warning: return QStringLiteral("WARNING");
        case Severity::Info: return QStringLiteral("INFO");
    }
    return {};
}

QString categoryText(Category c) {
    switch (c) {
        case Category::Abort: return QStringLiteral("Abort");
        case Category::Limit: return QStringLiteral("Abort limit");
        case Category::Nominal: return QStringLiteral("Nominal band");
        case Category::Sensor: return QStringLiteral("Sensor");
        case Category::Actuator: return QStringLiteral("Actuator");
        case Category::Command: return QStringLiteral("Command");
        case Category::Link: return QStringLiteral("Link");
        case Category::Data: return QStringLiteral("Data");
        case Category::Config: return QStringLiteral("Settings");
    }
    return {};
}

QString eventKindText(EventRow::Kind k) {
    switch (k) {
        case EventRow::State: return QStringLiteral("state");
        case EventRow::Event: return QStringLiteral("event");
        case EventRow::Command: return QStringLiteral("command");
        case EventRow::Text: return QStringLiteral("PCU text");
        case EventRow::Link: return QStringLiteral("link");
        case EventRow::Limits: return QStringLiteral("limits");
        case EventRow::Data: return QStringLiteral("data");
        case EventRow::Actuators: return QStringLiteral("actuators");
    }
    return {};
}

// -------------------------------------------------------------- analyzer ----

struct LogData::Analyzer {
    explicit Analyzer(LogData& data) : d(data) {}

    LogData& d;
    Limits builtIn = builtInLimits();
    const Limits* lim = &builtIn;

    // An interval that is going on (a sensor fault, a limit approach ...), and
    // the finding it extends. A new one within kMergeGapS of the last end
    // extends that finding again (count + 1) instead of making a new one.
    struct Open {
        bool on = false;
        double since = 0;
        int finding = -1;
        double extreme = 0;  // worst margin / value of this episode
        double extremeT = 0;
        State extremeState = State::Safe;
        double length = 0;   // seconds on, summed over the merged episodes
        double run = 0;      // seconds on in a row: this episode only
        double longestRun = 0;  // the longest episode of the finding
        // Abort limits: a finding covers the time near the limit and over it.
        // These count only the time over it, as the PCU does.
        double overLength = 0, overRun = 0, overLongest = 0;
        int overCount = 0;      // separate crossings in the finding
        bool wasOver = false;   // the last sample was over
    };

    bool havePrev = false;
    Telemetry prev;
    double prevT = 0;
    uint32_t prevTick = 0;
    double stateSince = 0;
    bool linkSeen = false;
    bool hotSeen = false;

    Open sensor[kChannelCount];
    Open groupApart[kGroupCount];
    Open actBit[act::kBits];
    Open linkLost;
    Open tickGap;
    Open nominal[kChannelCount];
    double outsideSince[kChannelCount];
    std::vector<Open> limitOpen[2];  // [low/high][limitUse]
    std::vector<int> limitMap;       // redline index of the current set -> limitUse
    bool afterOverrun = false;      // records were lost just before the next sample
    int overrunFinding = -1;        // the "records lost" finding the next loss may join
    struct Refusal {
        size_t finding = 0;
        QString why;  // of the first one
    };
    std::map<std::pair<int, int>, Refusal> refused;  // (command, answer): the finding the next one may join
    uint64_t overrunRecords = 0;    // records lost in that finding
    double pcSum = 0;
    uint64_t pcN = 0;

    Finding& open(Open& o, double t, const Finding& f) {
        if (o.finding >= 0 && t - d.findings[static_cast<size_t>(o.finding)].tEnd <= kMergeGapS &&
            d.findings[static_cast<size_t>(o.finding)].title == f.title) {
            Finding& old = d.findings[static_cast<size_t>(o.finding)];
            ++old.count;
            if (f.severity < old.severity) old.severity = f.severity;
        } else {
            d.findings.push_back(f);
            d.findings.back().tEnd = t;
            o.finding = static_cast<int>(d.findings.size() - 1);
            o.length = 0;
            o.longestRun = 0;
            o.extremeT = -1;
            o.overLength = o.overRun = o.overLongest = 0;
            o.overCount = 0;
        }
        o.on = true;
        o.since = t;
        o.run = 0;  // a merged episode is not "in a row" with the last one
        return d.findings[static_cast<size_t>(o.finding)];
    }
    // Keeps an open interval going to t; adds dt to its length.
    void extend(Open& o, double t, double dt) {
        if (!o.on || o.finding < 0) return;
        d.findings[static_cast<size_t>(o.finding)].tEnd = t;
        o.length += dt;
        o.run += dt;
        o.longestRun = std::max(o.longestRun, o.run);
    }
    void close(Open& o, double t) {
        if (!o.on) return;
        if (o.finding >= 0) d.findings[static_cast<size_t>(o.finding)].tEnd = t;
        o.on = false;
    }
    Finding* finding(const Open& o) { return o.finding >= 0 ? &d.findings[static_cast<size_t>(o.finding)] : nullptr; }

    void addFinding(Severity sev, Category cat, double t, int series, const QString& title, const QString& detail,
                    double tEnd = -1) {
        Finding f;
        f.severity = sev;
        f.category = cat;
        f.t = t;
        f.tEnd = tEnd;
        f.series = series;
        f.state = havePrev ? prev.state : State::Safe;
        f.title = title;
        f.detail = detail;
        d.findings.push_back(f);
    }
    void addEvent(double t, EventRow::Kind k, Severity s, const QString& text) { d.events.push_back({t, k, s, text}); }

    VoteTolerance tolerance = voteToleranceOf(builtIn);  // of *lim; every sample asks for it
    const VoteTolerance& tol() const { return tolerance; }

    // ------------------------------------------------------------ limits
    void useLimits(const Limits& l, double t) {
        d.limits = l;
        lim = &d.limits;
        tolerance = voteToleranceOf(l);
        limitMap.assign(l.redlineCount, -1);
        for (uint8_t i = 0; i < l.redlineCount && i < kMaxRedlines; ++i) {
            const Redline& r = l.redlines[i];
            const QString tg = QString::fromUtf8(redlineTag(r));
            const bool hasLow = r.low > -kNoLimit, hasHigh = r.high < kNoLimit;
            int found = -1;
            for (size_t k = 0; k < d.limitUse.size(); ++k) {
                const LimitUse& u = d.limitUse[k];
                if (u.tag == tg && (u.low > -kNoLimit) == hasLow && (u.high < kNoLimit) == hasHigh) found = static_cast<int>(k);
            }
            if (found < 0) {
                d.limitUse.push_back({});
                found = static_cast<int>(d.limitUse.size() - 1);
                limitOpen[0].emplace_back();
                limitOpen[1].emplace_back();
            }
            LimitUse& u = d.limitUse[static_cast<size_t>(found)];
            u.tag = tg;
            u.channel = r.channel;
            u.low = r.low;
            u.high = r.high;
            u.states = r.states;
            u.persistMs = r.persistMs;
            u.persistStartMs = r.persistStartMs;
            u.bypassed = r.bypassed;
            u.placeholder = r.placeholder;
            limitMap[i] = found;
        }
        d.limitsText = limitsInfoText(l.info);
        (void)t;
    }

    void limitsArrived(const Limits& l, double t) {
        const bool same = d.haveLimits && l.info.crc == d.limits.info.crc && l.info.version == d.limits.info.version &&
                          l.info.source == d.limits.info.source && l.info.error == d.limits.info.error;
        if (same) return;
        d.haveLimits = true;
        useLimits(l, t);
        QStringList bypassed;
        for (uint8_t i = 0; i < l.redlineCount; ++i)
            if (l.redlines[i].bypassed) bypassed << QString::fromUtf8(redlineTag(l.redlines[i]));
        addEvent(t, EventRow::Limits, l.info.ok() ? Severity::Info : Severity::Critical,
                 QStringLiteral("Limits in use: %1%2").arg(d.limitsText,
                                                           bypassed.isEmpty() ? QString() : QStringLiteral(" · BYPASS ") + bypassed.join(QLatin1Char(' '))));
        if (!l.info.ok())
            addFinding(Severity::Critical, Category::Config, t, -1,
                       QStringLiteral("The PCU could not use its limits file: ARM refused"),
                       QStringLiteral("%1. The built-in limits watch the stand in SAFE, but no test can start. "
                                      "Fix the file on the SD card and restart the PCU.").arg(d.limitsText));
        if (!bypassed.isEmpty())
            addFinding(Severity::Warning, Category::Config, t, -1,
                       QStringLiteral("Abort limits switched OFF (bypass): %1").arg(bypassed.join(QStringLiteral(", "))),
                       QStringLiteral("The limits file says these sensors are not fitted, so their abort limits are off. "
                                      "Nothing watches these values during the test."));
    }

    void checkLimits(const Telemetry& s, double t, double dt) {
        const Limits& l = *lim;
        // The PCU checks its limits before it changes state in a step, and logs
        // the new state: a sample is checked in the state of the one before.
        // So the sample that trips an abort (logged in SHUTDOWN or SAFING)
        // still counts, as it did on the PCU.
        const State st = havePrev ? prev.state : s.state;
        for (uint8_t i = 0; i < l.redlineCount && i < limitMap.size(); ++i) {
            const Redline& r = l.redlines[i];
            const int k = limitMap[i];
            if (k < 0) continue;
            LimitUse& u = d.limitUse[static_cast<size_t>(k)];
            const bool active = !r.bypassed && (r.states & stateBit(st));
            for (int side = 0; side < 2; ++side) {
                Open& o = limitOpen[side][static_cast<size_t>(k)];
                const bool has = side == 0 ? r.low > -kNoLimit : r.high < kNoLimit;
                Reading rd;
                if (active && has) rd = readVoted(s.value, s.status, r.channel, side == 1, tol());
                if (!active || !has || !rd.valid) {
                    close(o, t);
                    continue;
                }
                u.watched = true;
                const uint8_t c = r.channel;
                const ChannelSetup& cs = l.chan[c];
                const double range = cs.max > cs.min ? cs.max - cs.min : kChannels[c].max - kChannels[c].min;
                const double margin = side == 0 ? rd.value - r.low : r.high - rd.value;
                const bool inBand = nominalActive(cs, st) && rd.value >= cs.nomLow && rd.value <= cs.nomHigh;
                const bool over = margin < 0;
                const bool near = !over && !inBand && margin < kNearFraction * range;
                if (margin < u.closest) {
                    u.closest = margin;
                    u.closestFrac = range > 0 ? margin / range : 0;
                    u.closestT = t;
                    u.closestValue = rd.value;
                    u.closestState = st;
                }
                if (over) u.overS += dt;
                if (near) u.nearS += dt;
                // One finding per side for the time near the limit and over it:
                // "came close" until the value crosses, then "crossed". A value
                // swinging around the limit is one problem, not one per swing.
                const double limit = side == 0 ? r.low : r.high;
                const QString sideText = side == 0 ? QStringLiteral("low") : QStringLiteral("high");
                const QString nearTitle = QStringLiteral("%1 came close to its %2 abort limit (%3)").arg(u.tag, sideText, num(limit, c));
                const QString overTitle = QStringLiteral("%1 crossed its %2 abort limit (%3)").arg(u.tag, sideText, num(limit, c));
                if (over || near) {
                    Finding* cur = finding(o);
                    const bool same = cur && (cur->title == nearTitle || cur->title == overTitle);
                    if (!o.on && same && t - cur->tEnd <= kMergeGapS) {  // back within the merge gap: the same problem
                        ++cur->count;
                        o.on = true;
                        o.since = t;
                        o.run = 0;
                        o.wasOver = false;
                    } else if (!o.on || !same) {
                        close(o, t);
                        Finding f;
                        f.category = Category::Limit;
                        f.series = c;
                        f.t = t;
                        f.state = st;
                        f.severity = Severity::Warning;
                        f.title = over ? overTitle : nearTitle;
                        open(o, t, f);  // a new finding: extremeT = -1, set just below
                        o.wasOver = false;
                    }
                    extend(o, t, dt);
                    if (over) {
                        if (!o.wasOver) {
                            ++o.overCount;
                            o.overRun = 0;
                        }
                        o.overRun += dt;
                        o.overLength += dt;
                        o.overLongest = std::max(o.overLongest, o.overRun);
                    }
                    o.wasOver = over;
                    if (margin <= o.extreme || o.extremeT < 0) {
                        o.extreme = margin;
                        o.extremeT = t;
                        o.extremeState = st;
                    }
                    Finding& fd = *finding(o);
                    if (o.overCount > 0) {
                        fd.title = overTitle;
                        fd.count = o.overCount;  // "n times": the crossings
                    }
                    const uint16_t need = st == State::Start && r.persistStartMs ? r.persistStartMs : r.persistMs;
                    const double worst = side == 0 ? limit + o.extreme : limit - o.extreme;
                    if (o.overCount > 0) {
                        // The PCU counts the time over the limit in a row: crossings
                        // in one finding, and the near time between them, are not
                        // added up.
                        const bool tripped = o.overLongest * 1000.0 + 0.5 >= need;
                        if (tripped) fd.severity = Severity::Critical;
                        const QString howLong = o.overCount > 1 ? QStringLiteral("%1 in all, %2 times, the longest %3 in a row")
                                                                      .arg(spanText(o.overLength))
                                                                      .arg(o.overCount)
                                                                      .arg(spanText(o.overLongest))
                                                                : spanText(o.overLength);
                        const double nearS = o.length - o.overLength;
                        fd.detail = QStringLiteral("%1 reached %2 at %3 in %4: %5 past the limit. Over it for %6; the limit "
                                                   "needs %7 ms in a row to abort%8.%9")
                                        .arg(u.tag, num(worst, c), d.timeText(o.extremeT), stateText(o.extremeState),
                                             num(-o.extreme, c), howLong)
                                        .arg(need)
                                        .arg(tripped ? QStringLiteral(" (it did)") : QStringLiteral(" (no abort from this)"))
                                        .arg(nearS >= 0.0005 ? QStringLiteral(" Near it, just inside, for another %1.").arg(spanText(nearS))
                                                             : QString());
                    } else {
                        fd.detail = QStringLiteral("Closest %1 at %2 in %3: %4 inside the limit (%5 % of the sensor range; "
                                                   "the console shows amber within %6 %). Near it for %7.")
                                        .arg(num(worst, c), d.timeText(o.extremeT), stateText(o.extremeState),
                                             num(o.extreme, c))
                                        .arg(range > 0 ? 100.0 * o.extreme / range : 0.0, 0, 'f', 1)
                                        .arg(static_cast<double>(kNearFraction) * 100.0, 0, 'f', 0)
                                        .arg(spanText(o.length));
                    }
                } else {
                    close(o, t);
                }
            }
        }
    }

    // ------------------------------------------------------------ nominal bands
    void checkNominal(const Telemetry& s, double t, double dt) {
        for (int c = 0; c < kChannelCount; ++c) {
            const ChannelSetup& cs = lim->chan[c];
            Open& o = nominal[c];
            const bool settled = t - stateSince >= kNominalSettleMs / 1000.0;
            const float val = s.value[c];
            if (!nominalActive(cs, s.state) || !settled || s.status[c] != static_cast<uint8_t>(ChannelStatus::Ok) ||
                !std::isfinite(val) || (val >= cs.nomLow && val <= cs.nomHigh)) {
                outsideSince[c] = -1;
                close(o, t);
                continue;
            }
            if (outsideSince[c] < 0) outsideSince[c] = t;
            if (!o.on && t - outsideSince[c] < kNominalWarnMs / 1000.0) continue;
            const double dev = val < cs.nomLow ? cs.nomLow - val : val - cs.nomHigh;
            if (!o.on) {
                Finding f;
                f.category = Category::Nominal;
                f.severity = Severity::Warning;
                f.series = c;
                f.t = outsideSince[c];
                f.state = s.state;
                f.title = QStringLiteral("%1 outside its nominal band").arg(tag(c));
                open(o, outsideSince[c], f);
                if (o.extremeT < 0) o.extreme = -1;  // a new finding (not merged into the last one)
                o.length += t - outsideSince[c];
            }
            extend(o, t, dt);
            if (dev > o.extreme) {
                o.extreme = dev;
                o.extremeT = t;
                o.extremeState = s.state;
                Finding& fd = *finding(o);
                fd.detail = QStringLiteral("Band %1 .. %2 in %3. Furthest: %4 at %5 (%6 outside). The console warns after "
                                           "%7 ms outside, %8 s after a state change. Never aborts.")
                                .arg(num(cs.nomLow, c), num(cs.nomHigh, c), stateText(s.state), num(val, c),
                                     d.timeText(t), num(dev, c))
                                .arg(kNominalWarnMs)
                                .arg(kNominalSettleMs / 1000.0, 0, 'f', 0);
            }
        }
    }

    // ------------------------------------------------------------ one sample
    void sample(double t, uint32_t tick, bool tickValid, const Telemetry& s) {
        const size_t i = d.t.size();
        const double dt = havePrev ? std::min(std::max(t - prevT, 0.0), kMaxDtS) : 0.0;
        d.t.push_back(t);
        d.state.push_back(static_cast<uint8_t>(s.state));
        for (int c = 0; c < kChannelCount; ++c) {
            const bool nf = s.status[c] == static_cast<uint8_t>(ChannelStatus::NotFitted);
            d.v[static_cast<size_t>(c)].push_back(nf ? kNaN : s.value[c]);
            auto& sc = d.statusChanges[static_cast<size_t>(c)];
            const uint8_t before = sc.empty() ? 0 : sc.back().second;
            if (s.status[c] != before) sc.emplace_back(static_cast<uint32_t>(i), s.status[c]);
        }
        d.v[kPump1Cmd].push_back(s.pumpCmdKrpm[0]);
        d.v[kPump2Cmd].push_back(s.pumpCmdKrpm[1]);
        d.v[kTvc1Cmd].push_back(s.tvcCmdDeg[0]);
        d.v[kTvc2Cmd].push_back(s.tvcCmdDeg[1]);
        d.v[kFt14Level].push_back(s.ft14LevelLps);
        ++d.samplesRead;

        // States.
        if (!havePrev || s.state != prev.state) {
            if (!d.spans.empty()) d.spans.back().t1 = t;
            d.spans.push_back({s.state, t, t});
            stateSince = t;
            addEvent(t, EventRow::State, Severity::Info, QStringLiteral("State: %1").arg(stateText(s.state)));
        }
        d.spans.back().t1 = t;
        if (static_cast<int>(s.state) <= static_cast<int>(State::Mainstage) &&
            static_cast<int>(s.state) > static_cast<int>(d.highestState))
            d.highestState = s.state;
        const bool hot = isHot(s.state);
        if (d.t0 < 0 && s.state == State::Start) {
            d.t0 = t;
            d.stageSeconds = s.stageSeconds;
        } else if (d.t0 < 0 && s.state == State::Mainstage) {
            // No START sample (a console CSV with the link down then): the PCU's
            // t_ms is the time from T0, so T0 is still known.
            d.t0 = s.tMs > 0 ? t - s.tMs / 1000.0 : t;
            d.stageSeconds = s.stageSeconds;
            const bool csv = d.kind == Kind::ConsoleCsv;
            addFinding(Severity::Warning, csv ? Category::Link : Category::Data, t, -1,
                       QStringLiteral("START is not in this file"),
                       QStringLiteral("The first burn sample is already in MAINSTAGE (T+%1 s). T0 is taken from the PCU's "
                                      "time from T0; whatever happened in START is not here.%2")
                           .arg(s.tMs / 1000.0, 0, 'f', 3)
                           .arg(csv ? QStringLiteral(" The PCU's SD log has it.") : QString()));
        }
        if (hot) hotSeen = true;
        if (hotSeen && !hot && d.burnEnd < 0) d.burnEnd = t;
        if (s.state == State::Mainstage) d.mainstageS += dt;

        // Aborts.
        if (s.abortReason != AbortReason::None && !havePrev) {
            // The reason stays in the telemetry until the next ARM: a recording
            // that starts with one (the SAFE file after a test) did not see it.
            d.abortBefore = s.abortReason;
            addFinding(Severity::Info, Category::Abort, t, -1,
                       QStringLiteral("Aborted before this file: %1").arg(QString::fromUtf8(abortReasonText(s.abortReason))),
                       QStringLiteral("The first sample already carries this abort reason (the PCU keeps it until the next "
                                      "ARM). The abort itself is in the recording before this one."));
        } else if (s.abortReason != AbortReason::None && prev.abortReason == AbortReason::None) {
            Abort a;
            a.t = t;
            a.reason = s.abortReason;
            a.channel = s.abortChannel < kChannelCount ? s.abortChannel : -1;
            a.inState = prev.state;
            d.aborts.push_back(a);
            const bool wasHot = isHot(a.inState);
            QString detail = QStringLiteral("In %1 at %2: %3.")
                                 .arg(stateText(a.inState), d.timeText(t),
                                      wasHot ? QStringLiteral("a HOT abort (propellant was flowing): controlled shutdown, "
                                                              "LOX main first")
                                             : QStringLiteral("a cold abort (nothing burning): straight to SAFING"));
            if (a.channel >= 0) {
                // Read it the way the PCU voted for the limit it broke: a low limit
                // with the lower sensor, a high limit with the higher one.
                const uint8_t ac = static_cast<uint8_t>(a.channel);
                const Reading hi = readVoted(s.value, s.status, ac, true, tol());
                const Reading lo = readVoted(s.value, s.status, ac, false, tol());
                bool lowSide = false;
                for (uint8_t k = 0; k < lim->redlineCount && !lowSide; ++k) {
                    const Redline& r = lim->redlines[k];
                    if (!redlineCovers(r, ac) || !(r.states & stateBit(a.inState)) || r.bypassed) continue;
                    if (r.low > -kNoLimit && lo.valid && lo.value < r.low && !(r.high < kNoLimit && hi.valid && hi.value > r.high))
                        lowSide = true;
                }
                const Reading& rd = lowSide ? lo : hi;
                const uint8_t g = groupOf(static_cast<uint8_t>(a.channel));
                detail += QStringLiteral(" Channel %1: %2.").arg(fmt::channelLabel(a.channel),
                                                                  rd.valid ? num(rd.value, a.channel) : QStringLiteral("no healthy sensor"));
                if (g != kNoGroup) detail += QStringLiteral(" %1.").arg(fmt::groupText(g, s, tol()));
                for (uint8_t k = 0; k < lim->redlineCount; ++k) {
                    const Redline& r = lim->redlines[k];
                    if (!redlineCovers(r, static_cast<uint8_t>(a.channel)) || !(r.states & stateBit(a.inState))) continue;
                    detail += QStringLiteral(" Limit %1: %2%3%4, %5 ms.")
                                  .arg(QString::fromUtf8(redlineTag(r)),
                                       r.low > -kNoLimit ? QStringLiteral("low %1").arg(num(r.low, r.channel)) : QString(),
                                       r.low > -kNoLimit && r.high < kNoLimit ? QStringLiteral(", ") : QString(),
                                       r.high < kNoLimit ? QStringLiteral("high %1").arg(num(r.high, r.channel)) : QString())
                                  .arg(a.inState == State::Start && r.persistStartMs ? r.persistStartMs : r.persistMs);
                }
            }
            addFinding(Severity::Critical, Category::Abort, t, a.channel >= 0 ? a.channel : abortSeries(a.reason),
                       QStringLiteral("ABORT: %1%2").arg(QString::fromUtf8(abortReasonText(a.reason)),
                                                          a.channel >= 0 ? QStringLiteral(" — %1").arg(tag(a.channel)) : QString()),
                       detail);
            d.findings.back().state = a.inState;
            if (d.kind != Kind::SdLog)
                addEvent(t, EventRow::Event, Severity::Critical,
                         QStringLiteral("ABORT — %1%2").arg(QString::fromUtf8(abortReasonText(a.reason)),
                                                            a.channel >= 0 ? QStringLiteral(" [%1]").arg(fmt::channelLabel(a.channel)) : QString()));
        }

        // Channel statistics and sensor faults. Means are over time: the PCU logs
        // SAFE at 50 Hz and a test at 1 kHz, so a mean over samples would count
        // a second of the test 20 times.
        const double weight = std::max(dt, 1e-6);  // a single sample has a mean too
        for (int c = 0; c < kChannelCount; ++c) {
            ChannelStats& st = d.stats[static_cast<size_t>(c)];
            const uint8_t status = s.status[c];
            const float val = s.value[c];
            if (status == static_cast<uint8_t>(ChannelStatus::NotFitted)) st.notFitted = true;
            else st.allNotFitted = false;
            if (status == static_cast<uint8_t>(ChannelStatus::Ok) && std::isfinite(val)) {
                if (!st.n) st.min = st.max = val;
                st.min = std::min(st.min, val);
                st.max = std::max(st.max, val);
                st.sum += val * weight;
                st.sumT += weight;
                ++st.n;
                if (hot) {
                    if (!st.hotN) st.hotMin = st.hotMax = val;
                    st.hotMin = std::min(st.hotMin, val);
                    st.hotMax = std::max(st.hotMax, val);
                    st.hotSum += val * weight;
                    st.hotSumT += weight;
                    ++st.hotN;
                }
            }
            Open& o = sensor[c];
            if (badStatus(status)) {
                ++st.badSamples;
                const Severity sev = isAbortChannel(c) && s.state != State::Safe ? Severity::Critical : Severity::Warning;
                const QString title = QStringLiteral("%1: %2").arg(tag(c), QString::fromUtf8(statusText(static_cast<ChannelStatus>(status))));
                const Finding* cur = finding(o);
                if (!o.on || !cur || cur->title != title) {
                    close(o, t);
                    Finding f;
                    f.category = Category::Sensor;
                    f.severity = sev;
                    f.series = c;
                    f.t = t;
                    f.state = s.state;
                    f.title = title;
                    open(o, t, f);
                }
                extend(o, t, dt);
                Finding& fd = *finding(o);
                if (sev < fd.severity) fd.severity = sev;
                const char* daq = kChannels[c].daq;
                fd.detail = QStringLiteral("%1. %2 channel, wired to %3 (%4). Faulty for %5 in all%6. %7")
                                .arg(fmt::channelLabel(c),
                                     isAbortChannel(c) ? QStringLiteral("An abort") : QStringLiteral("A monitor / control"),
                                     QString::fromUtf8(daq), QString::fromUtf8(busText(daq)), spanText(o.length))
                                .arg(fd.count > 1 ? QStringLiteral(", %1 times").arg(fd.count) : QString())
                                .arg(status == static_cast<uint8_t>(ChannelStatus::WireBroken)
                                         ? QStringLiteral("Wire broken: loop below 3.6 mA / signal below 0.25 V / NTC open.")
                                     : status == static_cast<uint8_t>(ChannelStatus::Short)
                                         ? QStringLiteral("Short: loop above 21 mA / signal above 4.75 V / NTC shorted.")
                                         : QStringLiteral("Stale: no new sample from the chip in time."));
            } else {
                close(o, t);
            }
        }

        // Redundant sensors apart (the PCU's group warning bits).
        for (uint8_t g = 0; g < kGroupCount; ++g) {
            Open& o = groupApart[g];
            if (s.groupWarn & (1u << g)) {
                if (!o.on) {
                    Finding f;
                    f.category = Category::Sensor;
                    f.severity = Severity::Warning;
                    f.series = kGroups[g].member[0];
                    f.t = t;
                    f.state = s.state;
                    f.title = QStringLiteral("%1: redundant sensors disagree").arg(QString::fromUtf8(kGroups[g].tag));
                    open(o, t, f);
                    finding(o)->detail = QStringLiteral("%1. At the start: %2. The PCU votes with the safe side while they "
                                                        "are apart (vote.tolerance_pct %3 %).")
                                             .arg(QString::fromUtf8(kGroups[g].label), fmt::groupText(g, s, tol()))
                                             .arg(static_cast<double>(lim->cfg.votePct), 0, 'g', 3);
                }
                extend(o, t, dt);
            } else {
                close(o, t);
            }
        }

        // A contactor closed without a command: battery on the pump controller.
        if ((s.flags & flag::ContactorStuck) && (!havePrev || !(prev.flags & flag::ContactorStuck))) {
            const bool k1 = (s.inputs & bit(in::K1_AUX)) != 0;
            const bool k2 = (s.inputs & bit(in::K2_AUX)) != 0;
            addFinding(Severity::Critical, Category::Actuator, t, -1,
                       QStringLiteral("Contactor %1 closed without a command")
                           .arg(k1 && k2 ? QStringLiteral("K1 / K2") : k2 ? QStringLiteral("K2") : QStringLiteral("K1")),
                       QStringLiteral("Its aux contact reads closed while the PCU holds it open, in %1: welded, or the aux "
                                      "contact is stuck. The pump controller may have battery voltage. The PCU refuses ARM.")
                           .arg(stateText(s.state)));
        }

        // Actuators.
        const bool healthChanged = !havePrev || s.actHealth != prev.actHealth || s.vescFault[0] != prev.vescFault[0] ||
                                   s.vescFault[1] != prev.vescFault[1];
        if (healthChanged && (havePrev || s.actHealth))
            addEvent(t, EventRow::Actuators, s.actHealth ? Severity::Warning : Severity::Info,
                     QStringLiteral("Actuators: %1").arg(healthText(s.actHealth, s.vescFault)));
        for (int b = 0; b < act::kBits; ++b) {
            const auto m = static_cast<uint16_t>(1u << b);
            Open& o = actBit[b];
            if (!(s.actHealth & m)) {
                close(o, t);
                continue;
            }
            // The VESCs have no power before the contactors close (ARMED): offline there is normal.
            const bool vesc = m == act::Vesc1Offline || m == act::Vesc2Offline;
            const bool stageLost = m == act::OutputsLost || m == act::WdtLatched;
            Severity sev = Severity::Warning;
            if (stageLost) sev = Severity::Critical;
            else if (vesc && (s.state == State::Safe || s.state == State::Armed || s.state == State::Safing))
                sev = Severity::Info;  // contactors open: no power to the VESCs
            else if (static_cast<int>(s.state) >= static_cast<int>(State::Terminal) && s.state != State::Safing &&
                     (vesc || m == act::Vesc1Fault || m == act::Vesc2Fault))
                sev = Severity::Critical;
            QString title = QString::fromUtf8(actuatorBitText(m));
            if (m == act::Vesc1Fault || m == act::Vesc2Fault)
                title += QStringLiteral(": ") + QString::fromUtf8(vescFaultText(s.vescFault[m == act::Vesc1Fault ? 0 : 1]));
            const Finding* cur = finding(o);
            if (!o.on || !cur || cur->title != title) {
                close(o, t);
                Finding f;
                f.category = Category::Actuator;
                f.severity = sev;
                f.series = actuatorSeries(m);
                f.t = t;
                f.state = s.state;
                f.title = title;
                open(o, t, f);
            }
            extend(o, t, dt);
            Finding& fd = *finding(o);
            if (sev < fd.severity) fd.severity = sev;
            fd.detail = QStringLiteral("From %1 (%2) for %3%4.%5")
                            .arg(d.timeText(fd.t), stateText(fd.state), spanText(o.length))
                            .arg(fd.count > 1 ? QStringLiteral(", %1 times").arg(fd.count) : QString())
                            .arg(vesc ? QStringLiteral(" The VESCs have power only while the contactors are closed (ARMED to "
                                                       "SAFING); offline from TERMINAL on aborts the test.")
                                 : stageLost ? QStringLiteral(" Every output is off in hardware (DO_EN low): the PCU aborts.")
                                             : QString());
        }

        // Link: the PCU hears the console's heartbeat.
        if (s.flags & flag::LinkAlive) {
            linkSeen = true;
            close(linkLost, t);
        } else if (linkSeen) {
            if (!linkLost.on) {
                Finding f;
                f.category = Category::Link;
                const State in = havePrev ? prev.state : s.state;
                f.severity = in == State::Safe ? Severity::Info : Severity::Critical;
                f.t = t;
                f.state = in;
                f.title = QStringLiteral("The PCU lost the console's heartbeat");
                open(linkLost, t, f);
            }
            extend(linkLost, t, dt);
            Finding& fd = *finding(linkLost);
            fd.detail = QStringLiteral("No heartbeat for %1 (from %2 in %3). Outside SAFE the PCU aborts after "
                                       "link.heartbeat_timeout_ms.")
                            .arg(spanText(linkLost.length), d.timeText(fd.t), stateText(fd.state));
        }

        // The 1 ms sampling. In SAFE the PCU logs only every safeLogPeriodMs
        // (PcuRuntime::logThisTick): gaps there are by design. Outside SAFE it
        // logs every tick, so a gap is a loop that ran late (the sequencer
        // stepped more than 1 ms). Records really lost come as Overrun records.
        if (havePrev) {
            // After an Overrun record the gap is the records the card lost (reported
            // as such), not a late loop.
            if (tickValid && !afterOverrun && prev.state != State::Safe && s.state != State::Safe &&
                tick > prevTick + 1 && tick - prevTick < 3600000u) {
                const uint32_t late = tick - prevTick - 1;
                d.missingSamples += late;
                Finding f;
                f.category = Category::Data;
                f.severity = Severity::Info;
                f.t = prevT;
                f.state = s.state;
                f.title = QStringLiteral("PCU loop late: samples more than 1 ms apart");
                Finding& fd = open(tickGap, prevT, f);
                if (fd.count == 1) tickGap.extreme = 0;
                tickGap.length += late / 1000.0;
                tickGap.extreme = std::max(tickGap.extreme, static_cast<double>(late + 1));
                if (tickGap.extreme >= 5) fd.severity = Severity::Warning;
                fd.tEnd = t;
                fd.detail = QStringLiteral("%1 ms without a sample outside SAFE%2; the longest step %3 ms (in %4). The PCU "
                                           "loop should run every 1 ms; limits and timings are checked once per step.")
                                .arg(std::llround(tickGap.length * 1000.0))
                                .arg(fd.count > 1 ? QStringLiteral(" in %1 gaps").arg(fd.count) : QString())
                                .arg(tickGap.extreme, 0, 'f', 0)
                                .arg(stateText(s.state));
                close(tickGap, t);
            } else if (!tickValid && t - prevT > kCsvGapS) {
                Finding f;
                f.category = Category::Link;
                f.severity = static_cast<int>(prev.state) > static_cast<int>(State::Safe) ? Severity::Critical : Severity::Warning;
                f.t = prevT;
                f.tEnd = t;
                f.state = prev.state;
                f.title = QStringLiteral("No telemetry for %1").arg(spanText(t - prevT));
                f.detail = QStringLiteral("The console got no packet from %1 to %2 (in %3): the link was down or the PCU "
                                          "restarted. The PCU's SD log has these seconds.")
                               .arg(d.timeText(prevT), d.timeText(t), stateText(prev.state));
                d.findings.push_back(f);
            }
        }

        checkLimits(s, t, dt);
        checkNominal(s, t, dt);

        // Key numbers of the burn.
        if (hot) {
            const Reading pc = readGroup(s.value, s.status, grp::PC, true, tol());
            if (pc.valid) d.pcPeak = std::isfinite(d.pcPeak) ? std::max(d.pcPeak, static_cast<double>(pc.value)) : pc.value;
            if (pc.valid && s.state == State::Mainstage) {
                pcSum += pc.value;
                ++pcN;
            }
            const Reading lox = readGroup(s.value, s.status, grp::ST12, true, tol());
            if (lox.valid) d.loxPumpPeak = std::isfinite(d.loxPumpPeak) ? std::max(d.loxPumpPeak, static_cast<double>(lox.value)) : lox.value;
            const Reading fuel = readGroup(s.value, s.status, grp::ST19, true, tol());
            if (fuel.valid) d.fuelPumpPeak = std::isfinite(d.fuelPumpPeak) ? std::max(d.fuelPumpPeak, static_cast<double>(fuel.value)) : fuel.value;
            if (s.status[ch::WT34] == 0 && std::isfinite(s.value[ch::WT34]))
                d.thrustPeak = std::isfinite(d.thrustPeak) ? std::max(d.thrustPeak, static_cast<double>(s.value[ch::WT34])) : s.value[ch::WT34];
        }

        prev = s;
        prevT = t;
        prevTick = tick;
        havePrev = true;
        afterOverrun = false;
    }

    void finish() {
        const double end = d.duration();
        for (auto& o : sensor) close(o, end);
        for (auto& o : groupApart) close(o, end);
        for (auto& o : actBit) close(o, end);
        for (auto& o : nominal) close(o, end);
        for (auto& side : limitOpen)
            for (auto& o : side) close(o, end);
        close(linkLost, end);
        if (!d.spans.empty()) d.spans.back().t1 = end;
        d.pcMeanMainstage = pcN ? pcSum / static_cast<double>(pcN) : std::nan("");

        QStringList notFitted;
        for (int c = 0; c < kChannelCount; ++c)
            if (d.stats[static_cast<size_t>(c)].notFitted) notFitted << tag(c);
        if (!notFitted.isEmpty())
            addFinding(Severity::Info, Category::Sensor, 0, -1,
                       QStringLiteral("%1 sensors marked not fitted").arg(notFitted.size()),
                       QStringLiteral("No sensor installed (status 4): %1. Their values are not drawn.").arg(notFitted.join(QStringLiteral(", "))));
        if (d.lostRecords)
            addFinding(Severity::Info, Category::Data, 0, -1, QStringLiteral("%1 SD log records lost in total").arg(d.lostRecords),
                       QStringLiteral("The PCU's RAM ring was full (the card was too slow) and dropped these records. "
                                      "Each place is listed with its time. Use a faster card (A1/A2, U3)."));
        if (d.skippedBytes)
            addFinding(d.skippedBytes > 4096 ? Severity::Warning : Severity::Info, Category::Data, 0, -1,
                       QStringLiteral("%1 broken bytes skipped in the file").arg(d.skippedBytes),
                       QStringLiteral("Bytes between good records that failed the CRC or the record layout (a bad sector, "
                                      "or a power cut while writing). The records around them are fine."));
        if (d.linkRecords && (d.badPackets || d.maxHeartbeatGapMs > 200))
            addFinding(d.maxHeartbeatGapMs >= lim->cfg.heartbeatTimeoutMs ? Severity::Warning : Severity::Info, Category::Link, 0, -1,
                       QStringLiteral("Link: longest heartbeat gap %1 ms, %2 bad packets").arg(d.maxHeartbeatGapMs).arg(d.badPackets),
                       QStringLiteral("From the PCU's link statistics (once a second while the console was connected). "
                                      "The PCU aborts after %1 ms without a heartbeat outside SAFE.").arg(lim->cfg.heartbeatTimeoutMs));
        if (d.kind == Kind::SdLog && !d.haveLimits)
            addFinding(Severity::Info, Category::Config, 0, -1, QStringLiteral("No limits in the log"),
                       QStringLiteral("The log has no complete Limits record, so the abort limits here are the built-in ones."));
        if (d.kind != Kind::SdLog)
            addFinding(Severity::Info, Category::Data, 0, -1, QStringLiteral("A CSV, not the PCU's SD log"),
                       QStringLiteral("%1. Checked against: %2. The SD log (LOGnnnn.H1L) has every 1 ms sample, the events, "
                                      "the commands and the limits the PCU really used.")
                           .arg(d.kindText(), d.limitsText));
        // The file should end in SAFE (or at least in SAFING, the test over).
        const State last = d.endState();
        if (d.cutShort())
            addFinding(d.laterBoot || isHot(last) ? Severity::Critical : Severity::Warning, Category::Data, end, -1,
                       d.laterBoot ? QStringLiteral("The PCU restarted in %1").arg(stateText(last))
                                   : QStringLiteral("The file ends in %1").arg(stateText(last)),
                       QStringLiteral("The test was not over: %1. What happened after %2 is not here.")
                           .arg(d.laterBoot ? QStringLiteral("a later boot follows in the same file")
                                            : QStringLiteral("the PCU lost its power, the log or the recording stopped, or the "
                                                             "file was not copied whole"),
                                d.timeText(end)));
        if (d.laterBoot)
            addFinding(Severity::Info, Category::Data, end, -1, QStringLiteral("The file holds a later boot too"),
                       QStringLiteral("The PCU restarted and wrote on in the same file. Only the first boot is shown."));

        // Details of the merged sensor intervals ("n times") were written as they
        // grew; nothing else to do. Critical first, the aborts at the top (the
        // limit crossing that caused one starts a few ms before it), then by time.
        std::stable_sort(d.findings.begin(), d.findings.end(), [](const Finding& a, const Finding& b) {
            if (a.severity != b.severity) return a.severity < b.severity;
            const bool aAbort = a.category == Category::Abort, bAbort = b.category == Category::Abort;
            if (aAbort != bAbort) return aAbort;
            return a.t < b.t;
        });
        std::stable_sort(d.events.begin(), d.events.end(), [](const EventRow& a, const EventRow& b) { return a.t < b.t; });
    }
};

// ------------------------------------------------------------- LogData ----

QString LogData::kindText() const {
    switch (kind) {
        case Kind::SdLog: return QStringLiteral("PCU SD log");
        case Kind::ConsoleCsv: return QStringLiteral("console recording (50 Hz)");
        case Kind::DecoderCsv: return QStringLiteral("decoded SD log CSV");
    }
    return {};
}

uint8_t LogData::statusAt(int channel, size_t sample) const {
    if (channel < 0 || channel >= kChannelCount) return 0;
    const auto& sc = statusChanges[static_cast<size_t>(channel)];
    auto it = std::upper_bound(sc.begin(), sc.end(), sample,
                               [](size_t s, const std::pair<uint32_t, uint8_t>& p) { return s < p.first; });
    return it == sc.begin() ? 0 : std::prev(it)->second;
}

size_t LogData::indexAt(double seconds) const {
    if (t.empty()) return 0;
    auto it = std::upper_bound(t.begin(), t.end(), seconds);
    return it == t.begin() ? 0 : static_cast<size_t>(it - t.begin() - 1);
}

State LogData::stateAt(double seconds) const {
    return state.empty() ? State::Safe : static_cast<State>(state[indexAt(seconds)]);
}

QString LogData::timeText(double seconds) const {
    if (t0 >= 0) {
        const double r = seconds - t0;
        return QStringLiteral("T%1%2 s").arg(r < 0 ? QLatin1Char('-') : QLatin1Char('+')).arg(std::fabs(r), 0, 'f', 3);
    }
    return QStringLiteral("%1 s").arg(seconds, 0, 'f', 3);
}

int LogData::count(Severity s) const {
    return static_cast<int>(std::count_if(findings.begin(), findings.end(), [s](const Finding& f) { return f.severity == s; }));
}

State LogData::endState() const { return state.empty() ? State::Safe : static_cast<State>(state.back()); }

QString LogData::verdict() const {
    // A file that stops in the middle of a test never reads as a finished one.
    const State last = endState();
    const QString cut = cutShort() ? QStringLiteral(" · the file ends in %1").arg(stateText(last)) : QString();
    if (!aborts.empty()) {
        const Abort& a = aborts.front();
        QString s = QStringLiteral("ABORTED in %1 at %2 — %3%4")
                        .arg(stateText(a.inState), timeText(a.t), QString::fromUtf8(abortReasonText(a.reason)),
                             a.channel >= 0 ? QStringLiteral(" (%1)").arg(seriesTag(a.channel)) : QString());
        s += isHot(a.inState) ? QStringLiteral(" · hot abort") : QStringLiteral(" · cold abort");
        if (aborts.size() == 2) s += QStringLiteral(" · 1 more abort");
        if (aborts.size() > 2) s += QStringLiteral(" · %1 more aborts").arg(aborts.size() - 1);
        return s + cut;
    }
    if (t0 >= 0 && burnEnd >= 0)
        return QStringLiteral("Burn completed: T0 to SHUTDOWN in %1 s (burn time set: %2 s)")
                   .arg(burnEnd - t0, 0, 'f', 3)
                   .arg(stageSeconds) +
               cut;
    if (t0 >= 0) return QStringLiteral("Burning when the log ends (the file was cut short)");
    if (cutShort()) return QStringLiteral("The file ends in %1, before ignition: how the test went on is not here").arg(stateText(last));
    if (highestState != State::Safe)
        return QStringLiteral("Test stopped before ignition, without an abort (furthest: %1)").arg(stateText(highestState));
    return abortBefore == AbortReason::None
               ? QStringLiteral("No test in this log: the PCU stayed in SAFE")
               : QStringLiteral("No test in this log: the PCU stayed in SAFE (after an abort before it: %1)")
                     .arg(QString::fromUtf8(abortReasonText(abortBefore)));
}

int LogData::verdictLevel() const {
    if (!aborts.empty() || count(Severity::Critical)) return 2;
    if (count(Severity::Warning)) return 1;
    return 0;
}

bool LogData::load(const QString& file, const Limits* csvLimits, QString* error, const std::function<bool(int)>& progress) {
    *this = LogData();
    path = file;
    fileBytes = static_cast<uint64_t>(QFileInfo(file).size());
    pcPeak = loxPumpPeak = fuelPumpPeak = thrustPeak = std::nan("");
    v.assign(kSeriesCount, {});
    statusChanges.assign(kChannelCount, {});
    stats.assign(kChannelCount, {});
    const bool csv = file.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive);
    kind = csv ? Kind::ConsoleCsv : Kind::SdLog;
    // Room for the samples: an SD log record is about 470 bytes, a CSV row about 900.
    const size_t guess = static_cast<size_t>(fileBytes / (csv ? 900 : 470)) + 16;
    t.reserve(guess);
    state.reserve(guess);
    for (auto& s : v) s.reserve(guess);

    Analyzer a(*this);
    for (double& o : a.outsideSince) o = -1;
    if (csv) {
        a.useLimits(csvLimits ? *csvLimits : a.builtIn, 0);
        haveLimits = true;
        limits = csvLimits ? *csvLimits : a.builtIn;
        a.lim = &limits;
        limitsText = csvLimits ? limitsInfoText(csvLimits->info) : QStringLiteral("built-in values (no limits file given)");
    } else {
        a.useLimits(a.builtIn, 0);
        a.lim = &a.builtIn;
        limitsText = QStringLiteral("built-in values (none in the log)");
    }
    const bool ok = csv ? loadCsv(a, error, progress) : loadSdLog(a, error, progress);
    if (!ok) return false;
    if (t.empty()) {
        if (error) *error = QStringLiteral("no samples in the file");
        return false;
    }
    a.finish();
    for (auto& s : v) s.shrink_to_fit();
    return true;
}

bool LogData::loadSdLog(Analyzer& a, QString* error, const std::function<bool(int)>& progress) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    constexpr qint64 kChunk = 1 << 20;
    std::vector<uint8_t> buf;
    buf.reserve(static_cast<size_t>(kChunk) + kLogMaxRecord);
    size_t pos = 0;
    bool eof = false;
    qint64 consumed = 0, lastGood = 0, prevEnd = 0;
    uint32_t session = 0;
    uint64_t base = 0;  // microseconds since boot without the 32-bit wrap
    uint32_t lastUs = 0;
    bool anyTime = false;
    uint64_t firstUs = 0;
    LimitsAssembler pages;
    int lastPct = -1;

    while (!laterBoot) {
        if (!eof) {
            buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(pos));
            consumed += static_cast<qint64>(pos);
            pos = 0;
            const QByteArray chunk = f.read(kChunk);
            buf.insert(buf.end(), chunk.begin(), chunk.end());
            if (chunk.size() < kChunk) eof = true;
            const int pct = fileBytes ? static_cast<int>(100 * static_cast<uint64_t>(consumed) / fileBytes) : 0;
            if (progress && pct != lastPct) {
                lastPct = pct;
                if (!progress(pct)) {
                    if (error) *error = QStringLiteral("stopped");
                    return false;
                }
            }
        }
        LogRecord r;
        while (logNextRecord(buf.data(), buf.size(), &pos, session, r, eof)) {
            const qint64 end = consumed + static_cast<qint64>(pos);
            const qint64 start = end - static_cast<qint64>(kLogRecordHeader + r.len + kLogRecordCrc);
            if (session != 0 && start > prevEnd) skippedBytes += static_cast<uint64_t>(start - prevEnd);
            prevEnd = end;
            lastGood = end;
            if (anyTime && r.tUs < lastUs && lastUs - r.tUs > 0x80000000u) base += 0x100000000ull;
            lastUs = r.tUs;
            const uint64_t us = base + r.tUs;
            if (!anyTime) firstUs = us;
            anyTime = true;
            const double sec = static_cast<double>(us - firstUs) / 1e6;
            switch (r.type) {
                case LogType::FileHeader: {
                    LogFileHeader h;
                    if (!logDecodeFileHeader(r, h)) {
                        if (error)
                            *error = QStringLiteral("SD log format %1 with %2 channels; this viewer reads format %3 with %4 "
                                                    "(open it with the viewer of the release that wrote it)")
                                         .arg(r.len >= 2 ? r.payload[0] : 0)
                                         .arg(r.len >= 4 ? r.payload[3] : 0)
                                         .arg(kLogFormatVersion)
                                         .arg(kChannelCount);
                        return false;
                    }
                    if (session != 0 && h.sessionId != session) {
                        laterBoot = true;
                        break;
                    }
                    session = h.sessionId;
                    sessionId = h.sessionId;
                    protocolVersion = h.protocolVersion;
                    startUnixMs = h.unixTime ? static_cast<qint64>(h.unixTime) * 1000 : 0;
                    char fw[sizeof h.firmware + 1] = {};
                    std::memcpy(fw, h.firmware, sizeof h.firmware);
                    firmware = QString::fromLatin1(fw);
                    break;
                }
                case LogType::Sample: {
                    uint32_t tick = 0;
                    Telemetry s;
                    if (logDecodeSample(r, tick, s)) a.sample(sec, tick, true, s);
                    break;
                }
                case LogType::Event: {
                    Event e;
                    if (!logDecodeEvent(r, e) || e.code == EventCode::StateChanged) break;
                    Severity sev = Severity::Info;
                    switch (e.code) {
                        case EventCode::Aborted: sev = Severity::Critical; break;
                        case EventCode::CommandRejected:
                        case EventCode::SensorFault:
                        case EventCode::PairDisagree:
                        case EventCode::FlowMismatch:
                        case EventCode::HeartbeatLost:
                        case EventCode::LimitBypassed:
                        case EventCode::ManualOff: sev = Severity::Warning; break;
                        default: break;
                    }
                    a.addEvent(sec, EventRow::Event, sev, fmt::event(e));
                    if (e.code == EventCode::FlowMismatch)
                        a.addFinding(Severity::Warning, Category::Sensor, sec, ch::FT14,
                                     QStringLiteral("FT-14 does not match the LOX level fall"),
                                     QStringLiteral("FT-14 (calculated from the injector pressure drop) and the flow from the LT-06 level "
                                                    "fall were apart for a window (ft14.check_pct): %1 L/s from the level. A warning "
                                                    "only: check the injector CdA and the load cell.")
                                         .arg(static_cast<double>(e.value), 0, 'f', 3));
                    if (e.code == EventCode::ManualOff)
                        a.addFinding(Severity::Info, Category::Command, sec, -1, QStringLiteral("The PCU switched check-out outputs off"),
                                     fmt::event(e));
                    if (e.code == EventCode::StageSet) stageSeconds = e.arg;
                    break;
                }
                case LogType::Command: {
                    LogCommand c;
                    if (!logDecodeCommand(r, c)) break;
                    const bool ok = c.result == AckResult::Ok;
                    const bool argShown = c.cmd.arg && c.cmd.cmd != Cmd::Abort;
                    const QString text = QStringLiteral("%1%2 from %3 (seq %4): %5")
                                             .arg(QString::fromUtf8(cmdName(c.cmd.cmd)),
                                                  argShown ? QStringLiteral(" (%1)").arg(c.cmd.arg) : QString(), ipText(c.fromIp))
                                             .arg(c.seq)
                                             .arg(QString::fromUtf8(ackResultText(c.result)));
                    a.addEvent(sec, EventRow::Command, ok ? Severity::Info : Severity::Warning, text);
                    if (!ok) {
                        QString why = QStringLiteral("%1 in %2.").arg(text, stateText(a.havePrev ? a.prev.state : State::Safe));
                        const QString red = a.havePrev ? redChecks(a.prev.checks) : QString();
                        if (c.result == AckResult::Interlock && !red.isEmpty())
                            why += QStringLiteral(" Red on the go/no-go list then: %1.").arg(red);
                        // The same refusal again and again (a button held, a script): one problem with a count.
                        const auto key = std::make_pair(static_cast<int>(c.cmd.cmd), static_cast<int>(c.result));
                        const auto it = a.refused.find(key);
                        Finding* last = it != a.refused.end() ? &findings[it->second.finding] : nullptr;
                        if (last && sec - last->tEnd <= kMergeGapS) {
                            ++last->count;
                            last->tEnd = sec;
                            last->detail = QStringLiteral("%1 Refused %2 times until %3.")
                                               .arg(it->second.why).arg(last->count).arg(timeText(sec));
                        } else {
                            a.addFinding(Severity::Warning, Category::Command, sec, -1,
                                         QStringLiteral("PCU refused %1: %2").arg(QString::fromUtf8(cmdName(c.cmd.cmd)),
                                                                                  QString::fromUtf8(ackResultText(c.result))),
                                         why, sec);
                            a.refused[key] = {findings.size() - 1, why};
                        }
                    }
                    break;
                }
                case LogType::Limits: {
                    LimitsPage lp;
                    if (!logDecodeLimits(r, lp) || !pages.add(lp)) break;
                    const Limits l = pages.limits();
                    pages.reset();  // the PCU logs them again once a minute
                    a.limitsArrived(l, sec);
                    break;
                }
                case LogType::Text: {
                    char text[300];
                    if (!logDecodeText(r, text, sizeof text)) break;
                    const QString s = QString::fromUtf8(text);
                    const bool bad = s.contains(QStringLiteral("error"), Qt::CaseInsensitive) ||
                                     s.contains(QStringLiteral("fail"), Qt::CaseInsensitive) ||
                                     s.contains(QStringLiteral("cannot"), Qt::CaseInsensitive) ||
                                     s.contains(QStringLiteral("lost"), Qt::CaseInsensitive);
                    a.addEvent(sec, EventRow::Text, bad ? Severity::Warning : Severity::Info, QStringLiteral("PCU: %1").arg(s));
                    if (bad) a.addFinding(Severity::Warning, Category::Data, sec, -1, QStringLiteral("PCU message: %1").arg(s), s);
                    break;
                }
                case LogType::Overrun: {
                    uint32_t n = 0;
                    if (!logDecodeOverrun(r, n)) break;
                    lostRecords += n;
                    const bool hot = a.havePrev && isHot(a.prev.state);
                    a.addEvent(sec, EventRow::Data, hot ? Severity::Critical : Severity::Warning,
                               QStringLiteral("SD log: %1 records lost here (RAM ring full)").arg(n));
                    a.afterOverrun = true;
                    const Severity sev = hot ? Severity::Critical : Severity::Warning;
                    // Losses within kMergeGapS of each other are one problem, with a count.
                    Finding* last = a.overrunFinding >= 0 ? &findings[static_cast<size_t>(a.overrunFinding)] : nullptr;
                    if (last && sec - last->tEnd <= kMergeGapS) {
                        a.overrunRecords += n;
                        ++last->count;
                        last->tEnd = sec;
                        if (sev < last->severity) last->severity = sev;
                    } else {
                        a.overrunRecords = n;
                        a.addFinding(sev, Category::Data, sec, -1, QString(), QString(), sec);
                        a.overrunFinding = static_cast<int>(findings.size() - 1);
                        last = &findings.back();
                    }
                    last->title = QStringLiteral("%1 SD log records lost").arg(a.overrunRecords);
                    last->detail = QStringLiteral("The PCU's RAM ring was full %1, the last time just before %2: the card "
                                                  "did not keep up. The records in between are gone (samples, events).")
                                       .arg(last->count > 1 ? QStringLiteral("%1 times from %2").arg(last->count).arg(timeText(last->t))
                                                            : QStringLiteral("once"))
                                       .arg(timeText(sec));
                    break;
                }
                case LogType::Link: {
                    LogLink l;
                    if (!logDecodeLink(r, l)) break;
                    if (a.linkSeen) {
                        ++linkRecords;
                        badPackets += l.rxBad;
                        maxHeartbeatGapMs = std::max(maxHeartbeatGapMs, l.maxHeartbeatGapMs);
                    }
                    a.addEvent(sec, EventRow::Link, l.rxBad || l.txFailed ? Severity::Warning : Severity::Info,
                               QStringLiteral("Link: %1 good, %2 bad packets, %3 heartbeats, %4 sent (%5 failed), longest "
                                              "heartbeat gap %6 ms")
                                   .arg(l.rxGood)
                                   .arg(l.rxBad)
                                   .arg(l.heartbeats)
                                   .arg(l.txPackets)
                                   .arg(l.txFailed)
                                   .arg(l.maxHeartbeatGapMs));
                    break;
                }
                default:
                    break;
            }
            if (laterBoot) break;
        }
        if (eof || consumed + static_cast<qint64>(pos) - lastGood > kGiveUpBytes) break;
    }
    if (session == 0) {
        if (error) *error = QStringLiteral("no HELIOS 1 SD log header in the file");
        return false;
    }
    if (progress) progress(100);
    return true;
}

bool LogData::loadCsv(Analyzer& a, QString* error, const std::function<bool(int)>& progress) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = f.errorString();
        return false;
    }
    QTextStream in(&f);
    const QStringList head = in.readLine().trimmed().split(QLatin1Char(','));
    auto column = [&](const char* a1, const char* a2 = nullptr) {
        int c = static_cast<int>(head.indexOf(QString::fromLatin1(a1)));
        if (c < 0 && a2) c = static_cast<int>(head.indexOf(QString::fromLatin1(a2)));
        return c;
    };
    const int cGround = column("ground_s"), cTs = column("t_s"), cTick = column("tick_ms", "pcu_ms"),
              cState = column("state"), cTms = column("t_ms"), cOut = column("outputs"), cIn = column("inputs"),
              cFlags = column("flags"), cChecks = column("checks"), cP1 = column("pump1_cmd_krpm", "pump1_krpm"),
              cP2 = column("pump2_cmd_krpm", "pump2_krpm"), cT1 = column("tvc1_cmd_deg", "tvc1_deg"),
              cT2 = column("tvc2_cmd_deg", "tvc2_deg"), cStage = column("stage_s"), cReason = column("abort_reason"),
              cChan = column("abort_channel"), cAct = column("act_health"), cV1 = column("vesc1_fault"),
              cV2 = column("vesc2_fault"), cGw = column("group_warn"), cFt = column("ft14_level_lps");
    const bool decoder = cGround < 0 && cTs >= 0;
    kind = decoder ? Kind::DecoderCsv : Kind::ConsoleCsv;
    const int cTime = decoder ? cTs : cGround;
    if (cTime < 0 || cState < 0 || cReason < 0) {
        if (error)
            *error = QStringLiteral("not a HELIOS 1 recording: no ground_s (console) or t_s (decoder) column, or no "
                                    "state / abort_reason column");
        return false;
    }
    std::vector<int> value(kChannelCount), status(kChannelCount);
    for (int c = 0; c < kChannelCount; ++c) {
        const QString tg = QString::fromUtf8(kChannels[c].tag);
        value[static_cast<size_t>(c)] = static_cast<int>(head.indexOf(tg));
        int s = static_cast<int>(head.indexOf(QStringLiteral("status_") + tg));
        if (s < 0) s = static_cast<int>(head.indexOf(tg + QStringLiteral("_status")));
        status[static_cast<size_t>(c)] = s;
    }
    QHash<QString, int> states, reasons;
    for (int s = 0; s < static_cast<int>(State::COUNT); ++s) states.insert(QString::fromUtf8(stateName(static_cast<State>(s))), s);
    for (int r = 0; r <= static_cast<int>(kLastAbortReason); ++r)
        reasons.insert(QString::fromUtf8(abortReasonText(static_cast<AbortReason>(r))), r);
    const QLocale C = QLocale::c();
    double first = -1;
    qint64 read = 0;
    int lastPct = -1;
    while (!in.atEnd()) {
        const QString line = in.readLine();
        read += line.size() + 1;
        const QStringList r = line.split(QLatin1Char(','));
        if (r.size() != head.size()) continue;
        auto number = [&](int col) { return col >= 0 ? C.toDouble(r[col]) : 0.0; };
        auto u32 = [&](int col) { return col >= 0 ? r[col].toUInt(nullptr, 0) : 0u; };
        Telemetry s;
        s.state = static_cast<State>(states.value(r[cState], 0));
        s.abortReason = static_cast<AbortReason>(reasons.value(r[cReason], 0));
        if (cChan >= 0 && !r[cChan].isEmpty()) {
            const int c = findChannel(r[cChan].toUtf8().constData());
            if (c >= 0) s.abortChannel = static_cast<uint8_t>(c);
        }
        s.tMs = cTms >= 0 ? r[cTms].toInt() : 0;
        s.outputs = static_cast<uint16_t>(u32(cOut));
        s.inputs = static_cast<uint16_t>(u32(cIn));
        s.flags = static_cast<uint16_t>(u32(cFlags));
        s.checks = static_cast<uint16_t>(u32(cChecks));
        s.pumpCmdKrpm[0] = static_cast<float>(number(cP1));
        s.pumpCmdKrpm[1] = static_cast<float>(number(cP2));
        s.tvcCmdDeg[0] = static_cast<float>(number(cT1));
        s.tvcCmdDeg[1] = static_cast<float>(number(cT2));
        s.stageSeconds = static_cast<uint8_t>(cStage >= 0 ? u32(cStage) : 1u);
        s.actHealth = static_cast<uint16_t>(u32(cAct));
        s.vescFault[0] = static_cast<uint8_t>(u32(cV1));
        s.vescFault[1] = static_cast<uint8_t>(u32(cV2));
        s.groupWarn = u32(cGw);
        s.ft14LevelLps = cFt >= 0 ? static_cast<float>(number(cFt)) : std::nanf("");  // not in recordings before v0.10.1
        for (int c = 0; c < kChannelCount; ++c) {
            bool ok = false;
            const int vc = value[static_cast<size_t>(c)], sc = status[static_cast<size_t>(c)];
            const double x = vc >= 0 ? C.toDouble(r[vc], &ok) : 0.0;
            s.value[c] = ok ? static_cast<float>(x) : std::nanf("");
            s.status[c] = static_cast<uint8_t>(sc >= 0 ? r[sc].toUInt() : (vc >= 0 ? 0u : static_cast<unsigned>(ChannelStatus::NotFitted)));
        }
        const double g = C.toDouble(r[cTime]);
        if (first < 0) first = g;
        a.sample(g - first, decoder ? u32(cTick) : 0u, decoder, s);
        const int pct = fileBytes ? static_cast<int>(100 * static_cast<uint64_t>(read) / fileBytes) : 0;
        if (progress && pct != lastPct) {
            lastPct = pct;
            if (!progress(std::min(pct, 99))) {
                if (error) *error = QStringLiteral("stopped");
                return false;
            }
        }
    }
    if (progress) progress(100);
    return true;
}

}  // namespace viewer
