// UDP link to the PCU: heartbeat out, telemetry in.
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

#include "helios/protocol.h"

class Link : public QObject {
    Q_OBJECT
public:
    Link(const QHostAddress& pcu, quint16 pcuPort, quint16 localPort, QObject* parent = nullptr);

    bool start(QString* error);
    quint32 sendCommand(helios::Cmd cmd, quint32 arg = 0);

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

private:
    void receive();
    void sendHeartbeat();
    void watch();

    struct Pending {
        helios::Cmd cmd;
        qint64 sentAt;
    };

    QUdpSocket sock_;
    QHostAddress pcu_;
    quint16 pcuPort_;
    quint16 localPort_;
    QTimer heartbeat_;
    QTimer watchdog_;
    QElapsedTimer clock_;
    qint64 lastTelemetry_ = -1;
    quint32 txSeq_ = 1;
    bool up_ = false;
    QHash<quint32, Pending> pending_;
    helios::LimitsAssembler limitsPages_;
    bool mismatchReported_ = false;
    bool havePcuMs_ = false;
    quint32 lastPcuMs_ = 0;
    // The PCU's command token (replay guard, protocol 12) from its newest
    // Telemetry or Ack, told apart by the PCU's packet sequence number.
    void takeToken(quint32 token, quint32 pcuSeq);
    bool haveToken_ = false;
    quint32 token_ = 0;
    quint32 tokenSeq_ = 0;
};
