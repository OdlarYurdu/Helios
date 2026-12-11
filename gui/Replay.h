// Replay of a recorded test in the console: the PCU's SD log (LOGnnnn.H1L)
// or the console's own CSV recording, played back through the same screens
// as live telemetry (schematic, plots, abort panel, event log).
//
// helios1-ground --replay FILE opens no UDP socket at all: a replay window
// cannot send anything to a PCU, and it can run next to a live console.
//
// SD log: every record (1 kHz samples, events, commands, limits, PCU texts).
// Samples are shown at 50 Hz like the live link, plus every sample where
// the state or the abort reason changes, so no transition is lost.
// Console CSV: 50 Hz telemetry only; no events, commands or limits (give
// --limits with the PCU's file to see its limit lines).
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <vector>

#include "helios/limits.h"
#include "helios/protocol.h"

class Replay : public QObject {
    Q_OBJECT
public:
    enum class Kind { SdLog, ConsoleCsv };

    explicit Replay(QObject* parent = nullptr);

    // Reads the whole file. limitsCrc: console CSV only, the CRC of the
    // --limits file (0 = none), so the console can match its values.
    bool load(const QString& path, uint32_t limitsCrc, QString* error);

    Kind kind() const { return kind_; }
    QString path() const { return path_; }
    // One line: what was read ("SD log, session …, firmware …, 59729 samples").
    QString summary() const { return summary_; }
    // Wall clock of the log's start in ms since 1970 (0 if the PCU's clock
    // was not set): with positionMs() it gives the time of an event.
    qint64 startUnixMs() const { return startUnixMs_; }

    // Log time in ms from the first record.
    qint64 durationMs() const { return items_.empty() ? 0 : items_.back().ms; }
    qint64 positionMs() const { return pos_; }
    // First START (T0) and first abort, -1 if none.
    qint64 t0Ms() const { return t0Ms_; }
    qint64 abortMs() const { return abortMs_; }

    bool playing() const { return timer_.isActive(); }
    double speed() const { return speed_; }

public slots:
    void play();
    void pause();
    void setSpeed(double x);
    // Jumps to log time ms: forward plays everything up to it at once,
    // backward starts again from the beginning (rewound() first).
    void seek(qint64 ms);

signals:
    void telemetryReceived(const helios::Telemetry& t, quint32 pcuTimeMs);
    void eventReceived(const helios::Event& e, quint32 pcuTimeMs);
    void limitsReceived(const helios::Limits& l);
    // A command the PCU received (SD log): text for the event log.
    void commandLogged(const QString& text, bool accepted);
    // A text record from the PCU (boot messages, SD card errors).
    void pcuText(const QString& text);
    // Playing starts again from the beginning: clear what is shown.
    void rewound();
    void positionChanged(qint64 ms);
    void playingChanged(bool playing);

private:
    enum class Type : uint8_t { Telemetry, Event, Limits, Command, Text };
    struct Item {
        qint64 ms;      // log time from the first record
        quint32 pcuMs;  // PCU time (ms since boot), as the live link gives it
        Type type;
        bool key;       // telemetry where the state or abort reason changes
        int index;      // into the vector for its type
    };

    bool loadSdLog(const QString& path, QString* error);
    bool loadConsoleCsv(const QString& path, uint32_t limitsCrc, QString* error);
    void addTelemetry(qint64 ms, quint32 pcuMs, const helios::Telemetry& t);
    void finishLoad();
    void tick();
    void emitItem(const Item& it);
    // Emits every item up to ms. fast: only key telemetry until the last
    // 60 s (what the plots hold), everything else in full.
    void advanceTo(qint64 ms, bool fast);

    Kind kind_ = Kind::SdLog;
    QString path_;
    QString summary_;
    qint64 startUnixMs_ = 0;
    std::vector<Item> items_;
    std::vector<helios::Telemetry> tel_;
    std::vector<helios::Event> ev_;
    std::vector<helios::Limits> lim_;
    std::vector<QString> text_;   // commands (with their result) and PCU texts
    std::vector<bool> accepted_;  // per text_: command accepted (texts: true)
    qint64 t0Ms_ = -1;
    qint64 abortMs_ = -1;

    qint64 lastKeptMs_ = -1000000;
    helios::Telemetry lastKept_;
    bool haveKept_ = false;

    size_t next_ = 0;  // first item not yet emitted
    qint64 pos_ = 0;
    double speed_ = 1.0;
    QTimer timer_;
    QElapsedTimer wall_;
    qint64 wallStart_ = 0;  // wall_ ms when playing (re)started
    qint64 posStart_ = 0;   // pos_ then
};
