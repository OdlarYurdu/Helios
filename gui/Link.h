// UDP link to the PCU: heartbeat out, telemetry in.
//
// The socket and the heartbeat live in their own thread. The PCU aborts a
// burn after 250 ms without a heartbeat, and the window's thread can stop for
// that long without anything being wrong with the test: a slow disk (the
// recorder's fsync once a second), a heavy repaint, a window dragged on
// Windows. Signals arrive in the receiver's thread, in order.
//
// A window that hangs must still end the test, because then nobody can see it
// or press ABORT: the window calls guiAlive() all the time, and the heartbeat
// stops kGuiFrozenMs after the last call.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <atomic>

#include "helios/protocol.h"

class Link : public QObject {
    Q_OBJECT
public:
    static constexpr qint64 kGuiFrozenMs = 1000;

    Link(const QHostAddress& pcu, quint16 pcuPort, quint16 localPort);
    ~Link() override;

    // These are for the window's thread (the one that made the Link).
    bool start(QString* error);
    void sendCommand(helios::Cmd cmd, quint32 arg = 0);
    void guiAlive() { guiAliveMs_ = clock_.elapsed(); }

    bool isUp() const { return up_; }
    qint64 msSinceTelemetry() const;
    QString pcuText() const { return QStringLiteral("%1:%2").arg(pcu_.toString()).arg(pcuPort_); }

signals:
    void telemetryReceived(const helios::Telemetry& t, quint32 pcuTimeMs);
    void eventReceived(const helios::Event& e, quint32 pcuTimeMs);
    void ackReceived(const helios::Ack& a);
    void commandUnanswered(helios::Cmd cmd, quint32 seq);
    void linkChanged(bool up);
    // All pages of the PCU's limits arrived (again after any change).
    void limitsReceived(const helios::Limits& l);
    // A packet with another protocol version: PCU and console do not match.
    void versionMismatch(int pcuVersion);
    // The PCU's time since boot went back (helios::senderRestarted): it
    // restarted. A restart drops every output in hardware.
    void pcuRestarted(quint32 beforeMs, quint32 nowMs);
    // Packets arrive that are not from the PCU this console is set to (another
    // stand, a simulator left running). They are dropped; said once per sender.
    void foreignSender(const QString& from);
    // Internal, from the window's thread to the link's own: start(), the
    // destructor (both wait for the answer) and sendCommand().
    void openWanted(QString* error, bool* ok);
    void closeWanted(QThread* home);
    void commandWanted(helios::Cmd cmd, quint32 arg);

private:
    void open(QString* error, bool* ok);
    void close(QThread* home);
    void send(helios::Cmd cmd, quint32 arg);
    void receive();
    void sendHeartbeat();
    void watch();

    struct Pending {
        helios::Cmd cmd;
        qint64 sentAt;
    };

    QThread thread_;
    QUdpSocket sock_{this};  // children: they move to the thread with the Link
    QTimer heartbeat_{this};
    QTimer watchdog_{this};
    const QHostAddress pcu_;
    const quint16 pcuPort_;
    const quint16 localPort_;
    QElapsedTimer clock_;  // started once, then only read
    std::atomic<qint64> guiAliveMs_{0};
    std::atomic<qint64> lastTelemetry_{-1};
    std::atomic<bool> up_{false};
    // The link thread's own from here on.
    quint32 txSeq_ = 1;
    QStringList foreign_;
    QHash<quint32, Pending> pending_;
    helios::LimitsAssembler limitsPages_;
    bool mismatchReported_ = false;
    bool havePcuMs_ = false;
    quint32 lastPcuMs_ = 0;
    // The PCU's command token (replay guard, protocol 12) from its newest
    // Telemetry or Ack (helios::CommandTokenTracker).
    helios::CommandTokenTracker tokens_;
};
