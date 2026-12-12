#include "Recorder.h"

#include <QDateTime>
#include <QDir>

using namespace helios;

namespace {
QString stamp(qint64 wallMs) {
    return QDateTime::fromMSecsSinceEpoch(wallMs).toString(QStringLiteral("yyyyMMdd_HHmmss"));
}
}  // namespace

Recorder::Recorder(QString directory) : dir_(std::move(directory)) {}

Recorder::~Recorder() { close(); }

bool Recorder::open(Kind k, qint64 wallMs, Change& c) {
    QDir().mkpath(dir_);
    const QString name = QStringLiteral("helios1_%1_%2.csv")
                             .arg(stamp(wallMs), k == Kind::Test ? QStringLiteral("test") : QStringLiteral("safe"));
    file_.setFileName(QDir(dir_).filePath(name));
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Text)) {
        lastError_ = QStringLiteral("%1: %2").arg(file_.fileName(), file_.errorString());
        c.error = lastError_;
        return false;
    }
    lastError_.clear();
    kind_ = k;
    rows_ = 0;
    startedMs_ = wallMs;
    lastFlushMs_ = wallMs;
    safeSinceMs_ = -1;
    out_.setDevice(&file_);
    QString head = QStringLiteral(
        "ground_s,pcu_ms,state,t_ms,outputs,inputs,flags,checks,pump1_cmd_krpm,pump2_cmd_krpm,tvc1_cmd_deg,"
        "tvc2_cmd_deg,stage_s,abort_reason,abort_channel");
    for (int ch = 0; ch < kChannelCount; ++ch) head += QLatin1Char(',') + QString::fromUtf8(kChannels[ch].tag);
    for (int ch = 0; ch < kChannelCount; ++ch) head += QStringLiteral(",status_") + QString::fromUtf8(kChannels[ch].tag);
    head += QLatin1Char('\n');
    out_ << head;
    bytes_ = head.size();
    c.opened = file_.fileName();
    return true;
}

void Recorder::closeData(Change& c) {
    if (!file_.isOpen()) return;
    out_.flush();
    file_.close();
    c.saved = file_.fileName();
}

void Recorder::flush() {
    if (!file_.isOpen()) return;
    out_.flush();
    file_.flush();
}

void Recorder::close() {
    Change c;
    closeData(c);
    if (events_.isOpen()) {
        eventsOut_.flush();
        events_.close();
    }
}

Recorder::Change Recorder::write(qint64 wallMs, double groundSec, quint32 pcuMs, const Telemetry& t) {
    Change c;
    const bool safe = t.state == State::Safe;
    if (file_.isOpen()) {
        if (kind_ == Kind::Safe && !safe) {
            closeData(c);  // the stand leaves SAFE: a test file of its own
        } else if (kind_ == Kind::Test && safe) {
            if (safeSinceMs_ < 0) safeSinceMs_ = wallMs;
            if (wallMs - safeSinceMs_ >= kAfterSafeMs) closeData(c);
        } else if (kind_ == Kind::Test) {
            safeSinceMs_ = -1;  // left SAFE again within the 10 s: same test
        } else if (wallMs - startedMs_ >= kSafeFileMs) {
            closeData(c);  // a long SAFE: one file an hour
        }
    }
    // A file that would not open: try again each second, not each packet.
    if (!file_.isOpen() && (lastError_.isEmpty() || wallMs - lastFlushMs_ >= kFlushMs)) {
        lastFlushMs_ = wallMs;
        open(safe ? Kind::Safe : Kind::Test, wallMs, c);
    }
    if (!file_.isOpen()) return c;

    QString row;
    row.reserve(2048);
    row += QString::number(groundSec, 'f', 3) + QLatin1Char(',') + QString::number(pcuMs) + QLatin1Char(',') +
           QString::fromUtf8(stateName(t.state)) + QLatin1Char(',') + QString::number(t.tMs) + QLatin1Char(',') +
           QString::number(t.outputs) + QLatin1Char(',') + QString::number(t.inputs) + QLatin1Char(',') +
           QString::number(t.flags) + QLatin1Char(',') + QString::number(t.checks) + QLatin1Char(',') +
           QString::number(t.pumpCmdKrpm[0]) + QLatin1Char(',') + QString::number(t.pumpCmdKrpm[1]) + QLatin1Char(',') +
           QString::number(t.tvcCmdDeg[0]) + QLatin1Char(',') + QString::number(t.tvcCmdDeg[1]) + QLatin1Char(',') +
           QString::number(t.stageSeconds) + QLatin1Char(',') +
           QString::fromUtf8(abortReasonText(t.abortReason)) + QLatin1Char(',');  // the texts have no commas
    if (t.abortChannel < kChannelCount) row += QString::fromUtf8(kChannels[t.abortChannel].tag);
    for (int ch = 0; ch < kChannelCount; ++ch) row += QLatin1Char(',') + QString::number(t.value[ch]);
    for (int ch = 0; ch < kChannelCount; ++ch) row += QLatin1Char(',') + QString::number(t.status[ch]);
    row += QLatin1Char('\n');
    out_ << row;
    bytes_ += row.size();
    ++rows_;
    lastRowMs_ = wallMs;
    if (wallMs - lastFlushMs_ >= kFlushMs) {
        out_.flush();
        file_.flush();
        lastFlushMs_ = wallMs;
    }
    return c;
}

void Recorder::event(const QString& wallTime, const QString& level, const QString& text) {
    if (!events_.isOpen()) {
        QDir().mkpath(dir_);
        events_.setFileName(QDir(dir_).filePath(
            QStringLiteral("helios1_%1_events.txt").arg(stamp(QDateTime::currentMSecsSinceEpoch()))));
        if (!events_.open(QIODevice::WriteOnly | QIODevice::Text)) return;
        eventsOut_.setDevice(&events_);
    }
    // Events are few: each line reaches the disk at once, link or no link.
    eventsOut_ << wallTime << "  " << level.leftJustified(7) << "  " << text << '\n';
    eventsOut_.flush();
    events_.flush();
}
