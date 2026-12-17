#include "Link.h"

#include <QNetworkDatagram>

using namespace helios;

namespace {
constexpr int kHeartbeatMs = 50;       // 20 Hz (HEL1-ELEC-001 §6)
constexpr qint64 kLinkDownMs = 500;    // no telemetry for this long = link down
constexpr qint64 kAckTimeoutMs = 1000;
}  // namespace

Link::Link(const QHostAddress& pcu, quint16 pcuPort, quint16 localPort, QObject* parent)
    : QObject(parent), pcu_(pcu), pcuPort_(pcuPort), localPort_(localPort) {
    clock_.start();
    heartbeat_.setTimerType(Qt::PreciseTimer);
    heartbeat_.setInterval(kHeartbeatMs);
    connect(&heartbeat_, &QTimer::timeout, this, &Link::sendHeartbeat);
    watchdog_.setInterval(100);
    connect(&watchdog_, &QTimer::timeout, this, &Link::watch);
    connect(&sock_, &QUdpSocket::readyRead, this, &Link::receive);
}

bool Link::start(QString* error) {
    if (!sock_.bind(QHostAddress::Any, localPort_)) {
        if (error) *error = sock_.errorString();
        return false;
    }
    heartbeat_.start();
    watchdog_.start();
    sendHeartbeat();
    return true;
}

qint64 Link::msSinceTelemetry() const {
    return lastTelemetry_ < 0 ? -1 : clock_.elapsed() - lastTelemetry_;
}

quint32 Link::sendCommand(Cmd cmd, quint32 arg) {
    uint8_t buf[64];
    Header h;
    h.seq = txSeq_++;
    h.timeMs = static_cast<uint32_t>(clock_.elapsed());
    const size_t n = encodeCommand(h, Command{cmd, arg, token_}, buf, sizeof buf);
    sock_.writeDatagram(reinterpret_cast<const char*>(buf), static_cast<qint64>(n), pcu_, pcuPort_);
    pending_.insert(h.seq, Pending{cmd, clock_.elapsed()});
    return h.seq;
}

void Link::takeToken(quint32 token, quint32 pcuSeq) {
    // A packet older than the one that gave the token (reordered) keeps it.
    if (haveToken_ && static_cast<qint32>(pcuSeq - tokenSeq_) < 0) return;
    haveToken_ = true;
    token_ = token;
    tokenSeq_ = pcuSeq;
}

void Link::sendHeartbeat() {
    uint8_t buf[32];
    Header h;
    h.seq = txSeq_++;
    h.timeMs = static_cast<uint32_t>(clock_.elapsed());
    const size_t n = encodeHeartbeat(h, buf, sizeof buf);
    sock_.writeDatagram(reinterpret_cast<const char*>(buf), static_cast<qint64>(n), pcu_, pcuPort_);
}

void Link::receive() {
    while (sock_.hasPendingDatagrams()) {
        const QNetworkDatagram d = sock_.receiveDatagram();
        const QByteArray data = d.data();
        Header h;
        const uint8_t* p = nullptr;
        size_t n = 0;
        const DecodeError err = decodeFrame(reinterpret_cast<const uint8_t*>(data.constData()),
                                            static_cast<size_t>(data.size()), h, p, n);
        if (err == DecodeError::BadVersion && !mismatchReported_ && data.size() > 2) {
            mismatchReported_ = true;
            emit versionMismatch(static_cast<uint8_t>(data[2]));
        }
        if (err != DecodeError::None) continue;
        // Every PCU packet carries its time since boot: going back = restart.
        if (havePcuMs_ && senderRestarted(lastPcuMs_, h.timeMs)) {
            haveToken_ = false;  // a new boot counts its packets from 0 again
            emit pcuRestarted(lastPcuMs_, h.timeMs);
        }
        havePcuMs_ = true;
        lastPcuMs_ = h.timeMs;
        switch (h.type) {
            case MsgType::Telemetry: {
                Telemetry t;
                if (!decodeTelemetry(p, n, t)) break;
                lastTelemetry_ = clock_.elapsed();
                if (!up_) {
                    up_ = true;
                    emit linkChanged(true);
                }
                takeToken(t.cmdToken, h.seq);
                emit telemetryReceived(t, h.timeMs);
                break;
            }
            case MsgType::Event: {
                Event e;
                if (decodeEvent(p, n, e)) emit eventReceived(e, h.timeMs);
                break;
            }
            case MsgType::Ack: {
                Ack a;
                if (!decodeAck(p, n, a)) break;
                pending_.remove(a.commandSeq);
                takeToken(a.token, h.seq);
                emit ackReceived(a);
                break;
            }
            case MsgType::Limits: {
                LimitsPage lp;
                if (!decodeLimitsPage(p, n, lp)) break;
                if (limitsPages_.add(lp)) {
                    emit limitsReceived(limitsPages_.limits());
                    limitsPages_.reset();  // the next round completes again: catches any change
                }
                break;
            }
            default:
                break;
        }
    }
}

void Link::watch() {
    if (up_ && (lastTelemetry_ < 0 || clock_.elapsed() - lastTelemetry_ > kLinkDownMs)) {
        up_ = false;
        emit linkChanged(false);
    }
    const qint64 now = clock_.elapsed();
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now - it->sentAt > kAckTimeoutMs) {
            emit commandUnanswered(it->cmd, it.key());
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
}
