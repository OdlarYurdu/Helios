// Writes every telemetry packet (50 a second) to CSV files on this computer:
// a second record next to the PCU's SD-card log (HEL1-ELEC-001 §6).
//
// Always on while the console runs (not in a replay):
//   - SAFE: a "safe" file, a new one every hour;
//   - leaving SAFE starts a "test" file; it goes on until the stand has been
//     SAFE again for kAfterSafeMs (the end of an abort is in it), then a new
//     "safe" file starts.
// The event log goes to one text file per console session.
//
// Made to run for days:
//   - every time and duration comes from the console's own clock (groundSec,
//     a monotonic timer), so a change of the PC clock (internet time, summer
//     time, the operator) does not split or join files; the PC clock only
//     names the files;
//   - a file is never overwritten: a name that exists gets _2, _3 …;
//   - the rows go to the operating system once a second (a crash of the
//     console loses at most that) and to the disk itself once a second
//     (sync(): a power cut loses at most that);
//   - a write that fails (disk full, USB disk pulled) closes the file and is
//     reported (lastError); a new file is tried every kRetryMs.
#pragma once

#include <QFile>
#include <QString>
#include <QTextStream>

#include "helios/protocol.h"

class Recorder {
public:
    enum class Kind { Safe, Test };
    static constexpr qint64 kAfterSafeMs = 10000;
    static constexpr qint64 kSafeFileMs = 3600000;
    static constexpr qint64 kFlushMs = 1000;
    static constexpr qint64 kRetryMs = 10000;
    // Below this much free space the console warns (about 7 h at 50 Hz).
    static constexpr qint64 kLowDiskBytes = 1000LL * 1000 * 1000;

    explicit Recorder(QString directory);
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // What the recorder did to its files, for the event log.
    struct Change {
        QString saved;   // a file was closed: its path
        QString opened;  // a file was opened: its path
        QString error;   // a file could not be opened or written (said once per failure)
    };
    // One packet. groundSec: the console's monotonic clock [s]; it is the
    // first column and times every rule above. wallMs: the PC clock (ms
    // since 1970), used only for the file names.
    Change write(qint64 wallMs, double groundSec, quint32 pcuMs, const helios::Telemetry& t);
    // One event-log line ("2026-12-12 11:02:03.123", "WARNING", text). It
    // reaches the operating system at once, the disk with the next sync().
    // error: the line could not be written (said once, until a line goes in again).
    Change event(const QString& wallTime, const QString& level, const QString& text);
    // Once a second (MainWindow's timer): everything buffered to the disk
    // itself (fsync), and a write error found on the way is reported.
    Change sync();
    void close();

    bool isRecording() const { return file_.isOpen(); }
    QString fileName() const { return file_.fileName(); }
    QString eventsFileName() const { return events_.fileName(); }
    QString directory() const { return dir_; }
    QString lastError() const { return lastError_; }
    Kind kind() const { return kind_; }
    qint64 rows() const { return rows_; }
    qint64 bytes() const { return bytes_; }
    qint64 startedWallMs() const { return startedWallMs_; }
    // On the console's clock (MainWindow::nowMs()).
    qint64 startedMs() const { return startedMs_; }
    qint64 lastRowMs() const { return lastRowMs_; }
    // Free space where the files go, -1 if unknown.
    qint64 freeBytes() const;

private:
    bool open(Kind k, qint64 nowMs, qint64 wallMs, Change& c);
    void closeData(Change& c);
    bool pushToOs();  // false: a write failed
    void failed(const QString& what, Change& c);
    QString dir_;
    QFile file_;
    QTextStream out_;
    QFile events_;
    QTextStream eventsOut_;
    QString lastError_;
    bool eventsFailed_ = false;      // said; the next line that goes in clears it
    bool eventsSyncFailed_ = false;  // said; the next good fsync clears it (a line that goes in does not)
    void eventsFailed(const QString& what, Change& c);
    Kind kind_ = Kind::Safe;
    qint64 rows_ = 0;
    qint64 bytes_ = 0;
    qint64 startedWallMs_ = 0;
    qint64 startedMs_ = 0;
    qint64 lastRowMs_ = 0;
    qint64 lastFlushMs_ = 0;
    qint64 lastTryMs_ = 0;
    bool tried_ = false;
    qint64 safeSinceMs_ = -1;  // test file: when the stand came back to SAFE
};
