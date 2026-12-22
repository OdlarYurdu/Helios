#include "Recorder.h"

#include <QDateTime>
#include <QDir>
#include <QStorageInfo>
#include <cmath>

#ifdef Q_OS_WIN
#include <io.h>  // _commit
#else
#include <unistd.h>  // fsync
#endif

using namespace helios;

namespace {
QString stamp(qint64 wallMs) {
    return QDateTime::fromMSecsSinceEpoch(wallMs).toString(QStringLiteral("yyyyMMdd_HHmmss"));
}

// Opens dir/base.ext, or base_2.ext, base_3.ext … if it exists: never an
// existing file (QIODevice::NewOnly), so a clock set back cannot overwrite one.
bool openNew(QFile& f, const QString& dir, const QString& base, const QString& ext) {
    for (int n = 1; n <= 99; ++n) {
        const QString name = n == 1 ? base + ext : QStringLiteral("%1_%2%3").arg(base).arg(n).arg(ext);
        f.setFileName(QDir(dir).filePath(name));
        if (f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::NewOnly)) return true;
        if (!f.exists()) return false;  // not a name clash: a real error
    }
    return false;
}

// The file's bytes to the disk itself, past the operating system's cache.
// False: the disk did not take them (fsync also reports an earlier failed write).
bool toDisk(QFile& f) {
    if (!f.isOpen() || f.handle() < 0) return true;
#ifdef Q_OS_WIN
    return _commit(f.handle()) == 0;
#else
    return ::fsync(f.handle()) == 0;
#endif
}
}  // namespace

Recorder::Recorder(QString directory) : dir_(std::move(directory)) {}

Recorder::~Recorder() { close(); }

qint64 Recorder::freeBytes() const {
    QStorageInfo s(QDir(dir_).exists() ? dir_ : QDir(dir_).absoluteFilePath(QStringLiteral("..")));
    return s.isValid() ? s.bytesAvailable() : -1;
}

bool Recorder::open(Kind k, qint64 nowMs, qint64 wallMs, Change& c) {
    QDir().mkpath(dir_);
    const QString base =
        QStringLiteral("helios1_%1_%2").arg(stamp(wallMs), k == Kind::Test ? QStringLiteral("test") : QStringLiteral("safe"));
    if (!openNew(file_, dir_, base, QStringLiteral(".csv"))) {
        failed(QStringLiteral("cannot open a file in %1: %2").arg(QDir::toNativeSeparators(dir_), file_.errorString()), c);
        return false;
    }
    kind_ = k;
    rows_ = 0;
    startedWallMs_ = wallMs;
    startedMs_ = nowMs;
    lastFlushMs_ = nowMs;
    safeSinceMs_ = -1;
    out_.setDevice(&file_);
    QString head = QStringLiteral(
        "ground_s,pcu_ms,state,t_ms,outputs,inputs,flags,checks,pump1_cmd_krpm,pump2_cmd_krpm,tvc1_cmd_deg,"
        "tvc2_cmd_deg,stage_s,abort_reason,abort_channel,act_health,vesc1_fault,vesc2_fault,group_warn,ft14_level_lps");
    for (int ch = 0; ch < kChannelCount; ++ch) head += QLatin1Char(',') + QString::fromUtf8(kChannels[ch].tag);
    for (int ch = 0; ch < kChannelCount; ++ch) head += QStringLiteral(",status_") + QString::fromUtf8(kChannels[ch].tag);
    head += QLatin1Char('\n');
    out_ << head;
    bytes_ = head.size();
    if (!pushToOs()) {
        // A full disk still lets a new, empty file be made: the header is what
        // fails. Not "Recording to …" then, and no empty file left every kRetryMs.
        const QString name = file_.fileName();
        failed(QStringLiteral("cannot write in %1 (disk full?): %2").arg(QDir::toNativeSeparators(dir_), file_.errorString()), c);
        QFile::remove(name);
        return false;
    }
    c.opened = file_.fileName();
    lastError_.clear();
    return true;
}

void Recorder::failed(const QString& what, Change& c) {
    if (file_.isOpen()) {
        out_.setDevice(nullptr);  // drop the rows that could not be written
        file_.close();
    }
    out_.resetStatus();
    // Said once per failure, not every kRetryMs while the disk stays full.
    if (what != lastError_) c.error = what;
    lastError_ = what;
}

bool Recorder::pushToOs() {
    out_.flush();
    return out_.status() == QTextStream::Ok && file_.flush() && file_.error() == QFileDevice::NoError;
}

void Recorder::closeData(Change& c) {
    if (!file_.isOpen()) return;
    if (!pushToOs()) {
        failed(QStringLiteral("cannot write in %1 (disk full?): %2").arg(QDir::toNativeSeparators(dir_), file_.errorString()), c);
        return;
    }
    if (!toDisk(file_)) {
        failed(QStringLiteral("the disk refused the data of %1").arg(QDir::toNativeSeparators(file_.fileName())), c);
        return;
    }
    file_.close();
    c.saved = file_.fileName();
}

Recorder::Change Recorder::sync() {
    Change c;
    if (file_.isOpen()) {
        if (!pushToOs())
            failed(QStringLiteral("cannot write in %1 (disk full?): %2").arg(QDir::toNativeSeparators(dir_), file_.errorString()), c);
        else if (!toDisk(file_))
            failed(QStringLiteral("the disk refused the data of %1").arg(QDir::toNativeSeparators(file_.fileName())), c);
    }
    if (events_.isOpen()) {
        eventsOut_.flush();
        const bool ok = toDisk(events_);
        // Not eventsFailed(): the message itself goes in as a line, which would
        // clear that flag and bring the message back every second.
        if (!ok && !eventsSyncFailed_ && c.error.isEmpty())
            c.error = QStringLiteral("the disk refused the event log %1").arg(QDir::toNativeSeparators(events_.fileName()));
        eventsSyncFailed_ = !ok;
    }
    return c;
}

void Recorder::close() {
    Change c;
    closeData(c);
    if (events_.isOpen()) {
        eventsOut_.flush();
        toDisk(events_);
        events_.close();
    }
}

Recorder::Change Recorder::write(qint64 wallMs, double groundSec, quint32 pcuMs, const Telemetry& t) {
    Change c;
    const qint64 now = std::llround(groundSec * 1000.0);
    const bool safe = t.state == State::Safe;
    if (file_.isOpen()) {
        if (kind_ == Kind::Safe && !safe) {
            closeData(c);  // the stand leaves SAFE: a test file of its own
        } else if (kind_ == Kind::Test && safe) {
            if (safeSinceMs_ < 0) safeSinceMs_ = now;
            if (now - safeSinceMs_ >= kAfterSafeMs) closeData(c);
        } else if (kind_ == Kind::Test) {
            safeSinceMs_ = -1;  // left SAFE again within the 10 s: same test
        } else if (now - startedMs_ >= kSafeFileMs) {
            closeData(c);  // a long SAFE: one file an hour
        }
    }
    // No file (first packet, or the last one failed): open one; after a
    // failure try again every kRetryMs, not every packet.
    if (!file_.isOpen() && (lastError_.isEmpty() || !tried_ || now - lastTryMs_ >= kRetryMs)) {
        tried_ = true;
        lastTryMs_ = now;
        open(safe ? Kind::Safe : Kind::Test, now, wallMs, c);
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
    row += QLatin1Char(',') + QString::number(t.actHealth) + QLatin1Char(',') + QString::number(t.vescFault[0]) +
           QLatin1Char(',') + QString::number(t.vescFault[1]) + QLatin1Char(',') + QString::number(t.groupWarn) +
           QLatin1Char(',') + QString::number(t.ft14LevelLps);
    for (int ch = 0; ch < kChannelCount; ++ch) row += QLatin1Char(',') + QString::number(t.value[ch]);
    for (int ch = 0; ch < kChannelCount; ++ch) row += QLatin1Char(',') + QString::number(t.status[ch]);
    row += QLatin1Char('\n');
    out_ << row;
    bytes_ += row.size();
    ++rows_;
    lastRowMs_ = now;
    if (now - lastFlushMs_ >= kFlushMs) {
        lastFlushMs_ = now;
        if (!pushToOs()) failed(QStringLiteral("cannot write in %1 (disk full?): %2").arg(QDir::toNativeSeparators(dir_), file_.errorString()), c);
    }
    return c;
}

Recorder::Change Recorder::event(const QString& wallTime, const QString& level, const QString& text) {
    Change c;
    if (!events_.isOpen()) {
        QDir().mkpath(dir_);
        const QString base = QStringLiteral("helios1_%1_events").arg(stamp(QDateTime::currentMSecsSinceEpoch()));
        if (!openNew(events_, dir_, base, QStringLiteral(".txt"))) {
            eventsFailed(QStringLiteral("cannot open an event log file in %1: %2").arg(QDir::toNativeSeparators(dir_), events_.errorString()), c);
            return c;
        }
        eventsOut_.setDevice(&events_);
    }
    // Each line to the operating system at once (a crash of the console
    // loses none); to the disk itself with the next sync().
    eventsOut_ << wallTime << "  " << level.leftJustified(7) << "  " << text << '\n';
    eventsOut_.flush();
    if (eventsOut_.status() == QTextStream::Ok && events_.flush() && events_.error() == QFileDevice::NoError) {
        eventsFailed_ = false;
        return c;
    }
    eventsFailed(QStringLiteral("cannot write the event log %1 (disk full?): %2")
                     .arg(QDir::toNativeSeparators(events_.fileName()), events_.errorString()), c);
    eventsOut_.resetStatus();  // the next line tries again
    events_.unsetError();
    return c;
}

// The recording itself goes on; only the text copy of the event log is missing.
void Recorder::eventsFailed(const QString& what, Change& c) {
    if (!eventsFailed_ && c.error.isEmpty()) c.error = what;
    eventsFailed_ = true;
}
