#include "Link.h"

#include <QNetworkDatagram>
#include <QNetworkProxy>

using namespace helios;

namespace {
constexpr int kHeartbeatMs = 50;       // 20 Hz (HEL1-ELEC-001 §6)
constexpr qint64 kLinkDownMs = 500;    // no telemetry for this long = link down
constexpr qint64 kAckTimeoutMs = 1000;
}  // namespace

Link::Link(const QHostAddress& pcu, quint16 pcuPort, quint16 localPort)
    : pcu_(pcu), pcuPort_(pcuPort), localPort_(localPort) {
    clock_.start();
    // The stand network is direct: never ask for or use the laptop's proxy.
    sock_.setProxy(QNetworkProxy::NoProxy);
    heartbeat_.setTimerType(Qt::PreciseTimer);
    heartbeat_.setInterval(kHeartbeatMs);
    connect(&heartbeat_, &QTimer::timeout, this, &Link::sendHeartbeat);
    watchdog_.setInterval(100);
    connect(&watchdog_, &QTimer::timeout, this, &Link::watch);
    connect(&sock_, &QUdpSocket::readyRead, this, &Link::receive);
    connect(this, &Link::commandWanted, this, &Link::send, Qt::QueuedConnection);
    connect(this, &Link::openWanted, this, &Link::open, Qt::BlockingQueuedConnection);
    connect(this, &Link::closeWanted, this, &Link::close, Qt::BlockingQueuedConnection);
}

Link::~Link() {
    if (!thread_.isRunning()) return;
    // Close in the link's own thread, then come back to be destroyed here.
    emit closeWanted(QThread::currentThread());
    thread_.quit();
    thread_.wait();
}

bool Link::start(QString* error) {
    guiAlive();
    thread_.setObjectName(QStringLiteral("link"));
    thread_.start(QThread::TimeCriticalPriority);
    moveToThread(&thread_);
    bool ok = false;
    emit openWanted(error, &ok);  // waits for open()
    return ok;
}

void Link::close(QThread* home) {
    heartbeat_.stop();
    watchdog_.stop();
    sock_.close();
    moveToThread(home);
}

void Link::open(QString* error, bool* ok) {
    if (!sock_.bind(QHostAddress::Any, localPort_)) {
        if (error) *error = sock_.errorString();
        return;
    }
    heartbeat_.start();
    watchdog_.start();
    sendHeartbeat();
    *ok = true;
}

qint64 Link::msSinceTelemetry() const {
    return lastTelemetry_ < 0 ? -1 : clock_.elapsed() - lastTelemetry_;
}

void Link::sendCommand(Cmd cmd, quint32 arg) {
    emit commandWanted(cmd, arg);
}

void Link::send(Cmd cmd, quint32 arg) {
    uint8_t buf[64];
    Header h;
    h.seq = txSeq_++;
    h.timeMs = static_cast<uint32_t>(clock_.elapsed());
    const size_t n = encodeCommand(h, Command{cmd, arg, tokens_.token}, buf, sizeof buf);
    sock_.writeDatagram(reinterpret_cast<const char*>(buf), static_cast<qint64>(n), pcu_, pcuPort_);
    pending_.insert(h.seq, Pending{cmd, clock_.elapsed()});
}

void Link::sendHeartbeat() {
    if (clock_.elapsed() - guiAliveMs_ > kGuiFrozenMs) return;  // the window hangs: nobody can press ABORT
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
        // Only the PCU this console is set to: telemetry of another stand or
        // of a simulator left running would mix into the display, the
        // recording and the command token.
        if (d.senderPort() != pcuPort_ || !d.senderAddress().isEqual(pcu_, QHostAddress::ConvertV4MappedToIPv4)) {
            const QString from = QStringLiteral("%1:%2").arg(d.senderAddress().toString()).arg(d.senderPort());
            if (foreign_.size() < 16 && !foreign_.contains(from)) {
                foreign_ << from;
                emit foreignSender(from);
            }
            continue;
        }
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
            tokens_.forget();  // a new boot counts its packets from 0 again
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
                tokens_.take(t.cmdToken, h.seq);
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
                const bool ownCommand = pending_.remove(a.commandSeq) != 0;
                tokens_.takeAck(a, h.seq, ownCommand);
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
