#include "Replay.h"

#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QStringList>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <cstring>

#include "helios/sdlog.h"

using namespace helios;

namespace {
constexpr qint64 kShowEveryMs = 20;    // 50 Hz, as the live link
constexpr qint64 kTickMs = 20;         // replay timer
constexpr qint64 kHistoryMs = 60000;   // what the plots hold (History)
constexpr qint64 kGiveUpBytes = 16ll << 20;  // no valid record for this long: end of the log

QString ipText(uint32_t ip) {
    return QStringLiteral("%1.%2.%3.%4").arg(ip & 0xFF).arg((ip >> 8) & 0xFF).arg((ip >> 16) & 0xFF).arg(ip >> 24);
}
}  // namespace

Replay::Replay(QObject* parent) : QObject(parent) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, &Replay::tick);
    wall_.start();
}

bool Replay::load(const QString& path, uint32_t limitsCrc, QString* error) {
    path_ = path;
    const bool csv = path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive);
    kind_ = csv ? Kind::ConsoleCsv : Kind::SdLog;
    const bool ok = csv ? loadConsoleCsv(path, limitsCrc, error) : loadSdLog(path, error);
    if (!ok) return false;
    if (tel_.empty()) {
        if (error) *error = QStringLiteral("no telemetry in the file");
        return false;
    }
    finishLoad();
    return true;
}

void Replay::addTelemetry(qint64 ms, quint32 pcuMs, const Telemetry& t) {
    const bool key = !haveKept_ || t.state != lastKept_.state || t.abortReason != lastKept_.abortReason;
    if (!key && ms - lastKeptMs_ < kShowEveryMs) return;
    if (t0Ms_ < 0 && t.state == State::Start) t0Ms_ = ms;
    if (abortMs_ < 0 && haveKept_ && t.abortReason != AbortReason::None && lastKept_.abortReason == AbortReason::None)
        abortMs_ = ms;
    items_.push_back({ms, pcuMs, Type::Telemetry, key, static_cast<int>(tel_.size())});
    tel_.push_back(t);
    lastKept_ = t;
    lastKeptMs_ = ms;
    haveKept_ = true;
}

bool Replay::loadSdLog(const QString& path, QString* error) {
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
    qint64 consumed = 0, lastGood = 0;
    uint32_t session = 0;
    uint64_t base = 0;  // microseconds since boot without the 32-bit wrap
    uint32_t lastUs = 0;
    bool anyTime = false;
    uint64_t firstUs = 0;
    LimitsAssembler pages;
    bool haveLimits = false;
    LimitsInfo lastLimits;
    std::vector<size_t> beforeLimits;  // samples (in tel_) read before the first Limits record
    unsigned long samples = 0, lost = 0;
    bool otherSession = false;
    QString firmware;

    while (!otherSession) {
        if (!eof) {
            buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(pos));
            consumed += static_cast<qint64>(pos);
            pos = 0;
            const QByteArray chunk = f.read(kChunk);
            buf.insert(buf.end(), chunk.begin(), chunk.end());
            if (chunk.size() < kChunk) eof = true;
        }
        LogRecord r;
        while (logNextRecord(buf.data(), buf.size(), &pos, session, r, eof)) {
            lastGood = consumed + static_cast<qint64>(pos);
            if (anyTime && r.tUs < lastUs && lastUs - r.tUs > 0x80000000u) base += 0x100000000ull;
            lastUs = r.tUs;
            const uint64_t us = base + r.tUs;
            if (!anyTime) firstUs = us;
            anyTime = true;
            const qint64 ms = static_cast<qint64>((us - firstUs) / 1000);
            const auto pcuMs = static_cast<quint32>(us / 1000);
            switch (r.type) {
                case LogType::FileHeader: {
                    LogFileHeader h;
                    if (!logDecodeFileHeader(r, h)) {
                        if (error)
                            *error = QStringLiteral("SD log format %1 with %2 channels; this console reads format %3 with %4 "
                                                    "(use the console of the release that wrote it)")
                                         .arg(r.len >= 2 ? r.payload[0] : 0)
                                         .arg(r.len >= 4 ? r.payload[3] : 0)
                                         .arg(kLogFormatVersion)
                                         .arg(kChannelCount);
                        return false;
                    }
                    if (session != 0 && h.sessionId != session) {
                        otherSession = true;  // a second boot in the same file: replay the first
                        break;
                    }
                    session = h.sessionId;
                    startUnixMs_ = h.unixTime ? static_cast<qint64>(h.unixTime) * 1000 : 0;
                    char fw[sizeof h.firmware + 1] = {};
                    std::memcpy(fw, h.firmware, sizeof h.firmware);
                    firmware = QString::fromLatin1(fw);
                    summary_ = QStringLiteral("SD log, session %1, firmware %2")
                                   .arg(QString::number(h.sessionId, 16).rightJustified(8, QLatin1Char('0')),
                                        firmware.isEmpty() ? QStringLiteral("?") : firmware);
                    break;
                }
                case LogType::Sample: {
                    uint32_t tick = 0;
                    Telemetry t;
                    if (!logDecodeSample(r, tick, t)) break;
                    ++samples;
                    // A sample record does not say which limits the PCU used; the
                    // Limits records do. Without this the console showed the
                    // built-in limits for a log made with a file.
                    t.limitsSource = static_cast<uint8_t>(lastLimits.source);
                    t.limitsError = static_cast<uint8_t>(lastLimits.error);
                    t.limitsVersion = lastLimits.version;
                    t.limitsLine = lastLimits.line;
                    t.limitsCrc = lastLimits.crc;
                    if (!haveLimits) beforeLimits.push_back(tel_.size());
                    addTelemetry(ms, tick, t);
                    break;
                }
                case LogType::Event: {
                    Event e;
                    if (!logDecodeEvent(r, e)) break;
                    items_.push_back({ms, pcuMs, Type::Event, false, static_cast<int>(ev_.size())});
                    ev_.push_back(e);
                    break;
                }
                case LogType::Command: {
                    LogCommand c;
                    if (!logDecodeCommand(r, c)) break;
                    const bool argShown = c.cmd.arg && c.cmd.cmd != Cmd::Abort;
                    items_.push_back({ms, pcuMs, Type::Command, false, static_cast<int>(text_.size())});
                    text_.push_back(QStringLiteral("> %1%2 from %3 (seq %4): %5")
                                        .arg(QString::fromUtf8(cmdName(c.cmd.cmd)),
                                             argShown ? QStringLiteral(" (%1)").arg(c.cmd.arg) : QString(),
                                             ipText(c.fromIp))
                                        .arg(c.seq)
                                        .arg(QString::fromUtf8(ackResultText(c.result))));
                    accepted_.push_back(c.result == AckResult::Ok);
                    break;
                }
                case LogType::Limits: {
                    LimitsPage lp;
                    if (!logDecodeLimits(r, lp) || !pages.add(lp)) break;
                    const Limits& l = pages.limits();
                    const bool same = haveLimits && l.info.crc == lastLimits.crc && l.info.version == lastLimits.version &&
                                      l.info.source == lastLimits.source && l.info.error == lastLimits.error;
                    if (!same) {
                        items_.push_back({ms, pcuMs, Type::Limits, false, static_cast<int>(lim_.size())});
                        lim_.push_back(l);
                        if (!haveLimits) {
                            for (size_t i : beforeLimits) {  // locked since the boot: the same for the samples before
                                if (i >= tel_.size()) continue;
                                tel_[i].limitsSource = static_cast<uint8_t>(l.info.source);
                                tel_[i].limitsError = static_cast<uint8_t>(l.info.error);
                                tel_[i].limitsVersion = l.info.version;
                                tel_[i].limitsLine = l.info.line;
                                tel_[i].limitsCrc = l.info.crc;
                            }
                            beforeLimits.clear();
                        }
                        haveLimits = true;
                        lastLimits = l.info;
                    }
                    pages.reset();  // the PCU logs them again once a minute
                    break;
                }
                case LogType::Text: {
                    char text[256];
                    if (!logDecodeText(r, text, sizeof text)) break;
                    items_.push_back({ms, pcuMs, Type::Text, false, static_cast<int>(text_.size())});
                    text_.push_back(QStringLiteral("PCU: %1").arg(QString::fromUtf8(text)));
                    accepted_.push_back(true);
                    break;
                }
                case LogType::Overrun: {
                    uint32_t n = 0;
                    if (!logDecodeOverrun(r, n)) break;
                    lost += n;
                    items_.push_back({ms, pcuMs, Type::Text, false, static_cast<int>(text_.size())});
                    text_.push_back(QStringLiteral("SD log: %1 records lost here (RAM ring full)").arg(n));
                    accepted_.push_back(false);
                    break;
                }
                default:
                    break;
            }
            if (otherSession) break;
        }
        if (eof || consumed + static_cast<qint64>(pos) - lastGood > kGiveUpBytes) break;
    }
    if (session == 0) {
        if (error) *error = QStringLiteral("no HELIOS 1 SD log header in the file");
        return false;
    }
    summary_ += QStringLiteral(", %1 samples (1 kHz), shown at 50 Hz").arg(samples);
    if (lost) summary_ += QStringLiteral(", %1 records lost").arg(lost);
    if (otherSession) summary_ += QStringLiteral("; the file holds a later boot too, only the first is replayed");
    return true;
}

bool Replay::loadConsoleCsv(const QString& path, uint32_t limitsCrc, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (error) *error = f.errorString();
        return false;
    }
    QTextStream in(&f);
    const QStringList head = in.readLine().split(QLatin1Char(','));
    auto column = [&](const QString& name) { return static_cast<int>(head.indexOf(name)); };
    const int cGround = column(QStringLiteral("ground_s")), cPcu = column(QStringLiteral("pcu_ms")),
              cState = column(QStringLiteral("state")), cTms = column(QStringLiteral("t_ms")),
              cOut = column(QStringLiteral("outputs")), cIn = column(QStringLiteral("inputs")),
              cFlags = column(QStringLiteral("flags")), cChecks = column(QStringLiteral("checks")),
              cP1 = column(QStringLiteral("pump1_cmd_krpm")), cP2 = column(QStringLiteral("pump2_cmd_krpm")),
              cT1 = column(QStringLiteral("tvc1_cmd_deg")), cT2 = column(QStringLiteral("tvc2_cmd_deg")),
              cStage = column(QStringLiteral("stage_s")), cReason = column(QStringLiteral("abort_reason")),
              cChan = column(QStringLiteral("abort_channel")), cAct = column(QStringLiteral("act_health")),
              cV1 = column(QStringLiteral("vesc1_fault")), cV2 = column(QStringLiteral("vesc2_fault")),
              cGw = column(QStringLiteral("group_warn")), cFt = column(QStringLiteral("ft14_level_lps"));
    if (cGround < 0 || cPcu < 0 || cState < 0 || cReason < 0) {
        if (error) *error = QStringLiteral("not a console recording (no ground_s / pcu_ms / state / abort_reason column)");
        return false;
    }
    int value[kChannelCount], status[kChannelCount];
    int found = 0;
    for (int c = 0; c < kChannelCount; ++c) {
        const QString tag = QString::fromUtf8(kChannels[c].tag);
        value[c] = column(tag);
        status[c] = column(QStringLiteral("status_") + tag);
        found += value[c] >= 0;
    }
    const QLocale C = QLocale::c();
    double first = -1;
    long rows = 0;
    while (!in.atEnd()) {
        const QStringList r = in.readLine().split(QLatin1Char(','));
        if (r.size() != head.size()) continue;
        auto num = [&](int col) { return col >= 0 ? C.toDouble(r[col]) : 0.0; };
        auto u16 = [&](int col) { return static_cast<uint16_t>(col >= 0 ? r[col].toUInt() : 0u); };
        Telemetry t;
        for (int s = 0; s < static_cast<int>(State::COUNT); ++s)
            if (r[cState] == QString::fromUtf8(stateName(static_cast<State>(s)))) t.state = static_cast<State>(s);
        for (int a = 0; a <= static_cast<int>(kLastAbortReason); ++a)
            if (r[cReason] == QString::fromUtf8(abortReasonText(static_cast<AbortReason>(a))))
                t.abortReason = static_cast<AbortReason>(a);
        if (cChan >= 0 && !r[cChan].isEmpty()) {
            const int c = findChannel(r[cChan].toUtf8().constData());
            if (c >= 0) t.abortChannel = static_cast<uint8_t>(c);
        }
        t.tMs = cTms >= 0 ? r[cTms].toInt() : 0;
        t.outputs = u16(cOut);
        t.inputs = u16(cIn);
        t.flags = u16(cFlags);
        t.checks = u16(cChecks);
        t.pumpCmdKrpm[0] = static_cast<float>(num(cP1));
        t.pumpCmdKrpm[1] = static_cast<float>(num(cP2));
        t.tvcCmdDeg[0] = static_cast<float>(num(cT1));
        t.tvcCmdDeg[1] = static_cast<float>(num(cT2));
        t.stageSeconds = static_cast<uint8_t>(cStage >= 0 ? r[cStage].toUInt() : 1u);
        t.actHealth = u16(cAct);  // these five: recordings since v0.10.1
        t.vescFault[0] = static_cast<uint8_t>(u16(cV1));
        t.vescFault[1] = static_cast<uint8_t>(u16(cV2));
        t.groupWarn = cGw >= 0 ? r[cGw].toUInt() : 0u;
        t.ft14LevelLps = static_cast<float>(num(cFt));
        // The recording has no limits info: a file with the --limits CRC (or
        // an unknown one, then no limit lines rather than wrong ones).
        t.limitsSource = static_cast<uint8_t>(LimitsSource::File);
        t.limitsCrc = limitsCrc;
        for (int c = 0; c < kChannelCount; ++c) {
            bool ok = false;
            const double v = value[c] >= 0 ? C.toDouble(r[value[c]], &ok) : 0.0;
            t.value[c] = ok ? static_cast<float>(v) : std::nanf("");
            t.status[c] = static_cast<uint8_t>(status[c] >= 0 ? r[status[c]].toUInt() : 0u);
        }
        const double g = C.toDouble(r[cGround]);
        if (first < 0) first = g;
        addTelemetry(std::llround((g - first) * 1000.0), r[cPcu].toUInt(), t);
        ++rows;
    }
    summary_ = QStringLiteral("console recording, %1 rows (50 Hz), %2 of %3 channels; no events, commands or limits")
                   .arg(rows)
                   .arg(found)
                   .arg(kChannelCount);
    return true;
}

void Replay::finishLoad() {
    // Items were added in file order; the SD log's records are in time order
    // already, but keep it certain for the seek.
    std::stable_sort(items_.begin(), items_.end(), [](const Item& a, const Item& b) { return a.ms < b.ms; });
    summary_ += QStringLiteral(", %1 s").arg(static_cast<double>(durationMs()) / 1000.0, 0, 'f', 1);
}

void Replay::emitItem(const Item& it) {
    switch (it.type) {
        case Type::Telemetry: emit telemetryReceived(tel_[static_cast<size_t>(it.index)], it.pcuMs); break;
        case Type::Event: emit eventReceived(ev_[static_cast<size_t>(it.index)], it.pcuMs); break;
        case Type::Limits: emit limitsReceived(lim_[static_cast<size_t>(it.index)]); break;
        case Type::Command:
            emit commandLogged(text_[static_cast<size_t>(it.index)], accepted_[static_cast<size_t>(it.index)]);
            break;
        case Type::Text: emit pcuText(text_[static_cast<size_t>(it.index)]); break;
    }
}

void Replay::advanceTo(qint64 ms, bool fast) {
    const qint64 keepFrom = ms - kHistoryMs;
    while (next_ < items_.size() && items_[next_].ms <= ms) {
        const Item& it = items_[next_++];
        pos_ = it.ms;
        if (fast && it.type == Type::Telemetry && !it.key && it.ms < keepFrom) continue;
        emitItem(it);
    }
    pos_ = ms;
}

void Replay::seek(qint64 ms) {
    ms = std::max<qint64>(0, std::min(ms, durationMs()));
    if (ms < pos_ || next_ == 0) {
        if (next_ != 0) emit rewound();
        next_ = 0;
        pos_ = 0;
    }
    advanceTo(ms, true);
    posStart_ = pos_;
    wallStart_ = wall_.elapsed();
    emit positionChanged(pos_);
}

void Replay::play() {
    if (pos_ >= durationMs()) seek(0);
    posStart_ = pos_;
    wallStart_ = wall_.elapsed();
    timer_.start();
    emit playingChanged(true);
}

void Replay::pause() {
    timer_.stop();
    emit playingChanged(false);
}

void Replay::setSpeed(double x) {
    posStart_ = pos_;
    wallStart_ = wall_.elapsed();
    speed_ = x;
}

void Replay::tick() {
    const qint64 target = posStart_ + std::llround(static_cast<double>(wall_.elapsed() - wallStart_) * speed_);
    if (target >= durationMs()) {
        advanceTo(durationMs(), false);
        pause();
    } else {
        advanceTo(target, false);
    }
    emit positionChanged(pos_);
}
