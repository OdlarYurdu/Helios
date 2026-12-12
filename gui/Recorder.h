// Writes every telemetry packet (50 a second) to CSV files on this computer:
// a second record next to the PCU's SD-card log (HEL1-ELEC-001 §6).
//
// Always on while the console runs (not in a replay):
//   - SAFE: a "safe" file, a new one every hour;
//   - leaving SAFE starts a "test" file; it goes on until the stand has been
//     SAFE again for kAfterSafeMs (the end of an abort is in it), then a new
//     "safe" file starts.
// The event log goes to one text file per console session.
// Both reach the disk at least once a second.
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

    explicit Recorder(QString directory);
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // What write() did to the files, for the event log.
    struct Change {
        QString saved;   // a file was closed: its path
        QString opened;  // a file was opened: its path
        QString error;   // a file could not be opened
    };
    // One packet. wallMs: this computer's clock (ms since 1970).
    Change write(qint64 wallMs, double groundSec, quint32 pcuMs, const helios::Telemetry& t);
    // One event-log line ("2026-12-12 11:02:03.123", "WARNING", text).
    void event(const QString& wallTime, const QString& level, const QString& text);
    // Push what is buffered to the disk (MainWindow calls it every second, so
    // the last rows are safe even when no packet comes any more).
    void flush();
    void close();

    bool isRecording() const { return file_.isOpen(); }
    QString fileName() const { return file_.fileName(); }
    QString eventsFileName() const { return events_.fileName(); }
    QString directory() const { return dir_; }
    QString lastError() const { return lastError_; }
    Kind kind() const { return kind_; }
    qint64 rows() const { return rows_; }
    qint64 bytes() const { return bytes_; }
    qint64 startedWallMs() const { return startedMs_; }
    qint64 lastRowWallMs() const { return lastRowMs_; }

private:
    bool open(Kind k, qint64 wallMs, Change& c);
    void closeData(Change& c);
    QString dir_;
    QFile file_;
    QTextStream out_;
    QFile events_;
    QTextStream eventsOut_;
    QString lastError_;
    Kind kind_ = Kind::Safe;
    qint64 rows_ = 0;
    qint64 bytes_ = 0;
    qint64 startedMs_ = 0;
    qint64 lastRowMs_ = 0;
    qint64 lastFlushMs_ = 0;
    qint64 safeSinceMs_ = -1;  // test file: when the stand came back to SAFE
};
