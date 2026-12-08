// helios1-sim — pretends to be the PCU on the pad.
//
// Runs the real sequencer (common/) against the plant model at 1 kHz and
// talks the real link protocol over UDP, so the ground station cannot tell
// it from the Teensy, except for the SIM flag in every telemetry packet.

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QTextStream>
#include <QTimer>
#include <QUdpSocket>

#include "helios/io.h"
#include "helios/protocol.h"
#include "helios/sequencer.h"
#include "plant.h"

using namespace helios;

namespace {

QTextStream& console() {
    static QTextStream s(stdout);
    return s;
}

QString describe(const Event& e) {
    switch (e.code) {
        case EventCode::StateChanged:
            return QStringLiteral("state -> %1").arg(stateName(static_cast<State>(e.arg)));
        case EventCode::Aborted:
            return QStringLiteral("ABORT: %1%2")
                .arg(abortReasonText(static_cast<AbortReason>(e.arg)))
                .arg(e.channel < kChannelCount ? QStringLiteral(" (%1)").arg(kChannels[e.channel].tag)
                                               : QString());
        case EventCode::CommandRejected:
            return QStringLiteral("command %1 rejected: %2")
                .arg(cmdName(static_cast<Cmd>(e.arg)))
                .arg(ackResultText(static_cast<AckResult>(static_cast<int>(e.value))));
        case EventCode::HeartbeatLost: return QStringLiteral("heartbeat lost");
        case EventCode::HeartbeatBack: return QStringLiteral("heartbeat back");
        default: return QStringLiteral("event %1").arg(static_cast<int>(e.code));
    }
}

}  // namespace

class SimPcu : public QObject {
public:
    SimPcu(quint16 listenPort, quint16 groundPort) : groundPort_(groundPort) {
        if (!sock_.bind(QHostAddress::Any, listenPort)) {
            console() << "Cannot listen on UDP port " << listenPort << ": " << sock_.errorString() << Qt::endl;
            QCoreApplication::exit(1);
            return;
        }
        connect(&sock_, &QUdpSocket::readyRead, this, [this] { receive(); });
        tick_.setTimerType(Qt::PreciseTimer);
        tick_.setInterval(1);
        connect(&tick_, &QTimer::timeout, this, [this] { advance(); });
        clock_.start();
        tick_.start();
        console() << "HELIOS 1 simulator: listening on UDP " << listenPort
              << ", telemetry to the ground station on port " << groundPort << Qt::endl;
    }

private:
    void advance() {
        const qint64 target = clock_.elapsed();
        if (target - simMs_ > 200) simMs_ = static_cast<uint32_t>(target - 200);  // never spiral
        while (simMs_ < target) {
            ++simMs_;
            plant_.read(snap_);
            const bool hbOk = heardHeartbeat_ && simMs_ - lastHeartbeat_ <= seq_.config().heartbeatTimeoutMs;
            seq_.step(simMs_, snap_, hbOk);
            const float pumps[2] = {seq_.pumpCommandKrpm(0), seq_.pumpCommandKrpm(1)};
            const float tvc[2] = {seq_.tvcCommandDeg(0), seq_.tvcCommandDeg(1)};
            plant_.step(1, seq_.outputs(), pumps, tvc);
            if (simMs_ % 20 == 0) sendTelemetry();  // 50 Hz
        }
        Event e;
        while (seq_.popEvent(e)) {
            console() << QStringLiteral("[%1 s] ").arg(simMs_ / 1000.0, 0, 'f', 3) << describe(e) << Qt::endl;
            send([&](const Header& h, uint8_t* b, size_t c) { return encodeEvent(h, e, b, c); });
        }
    }

    void sendTelemetry() {
        Telemetry t;
        t.flags = flag::SimMode;
        seq_.fillTelemetry(t);
        t.inputs = snap_.inputs;
        for (uint8_t i = 0; i < kChannelCount; ++i) {
            t.value[i] = snap_.value[i];
            t.status[i] = snap_.status[i];
        }
        send([&](const Header& h, uint8_t* b, size_t c) { return encodeTelemetry(h, t, b, c); });
    }

    template <typename F>
    void send(F encode) {
        if (ground_.isNull()) return;  // nobody has sent a heartbeat yet
        uint8_t buf[kMaxPacket];
        Header h;
        h.seq = txSeq_++;
        h.timeMs = simMs_;
        const size_t n = encode(h, buf, sizeof buf);
        if (n) sock_.writeDatagram(reinterpret_cast<const char*>(buf), static_cast<qint64>(n), ground_, groundPort_);
    }

    void receive() {
        while (sock_.hasPendingDatagrams()) {
            const QNetworkDatagram d = sock_.receiveDatagram();
            const QByteArray data = d.data();
            Header h;
            const uint8_t* p = nullptr;
            size_t n = 0;
            if (decodeFrame(reinterpret_cast<const uint8_t*>(data.constData()), static_cast<size_t>(data.size()),
                            h, p, n) != DecodeError::None) {
                continue;  // bad packets are dropped, like on the PCU
            }
            if (h.type == MsgType::Heartbeat) {
                ground_ = d.senderAddress();
                heardHeartbeat_ = true;
                lastHeartbeat_ = simMs_;
            } else if (h.type == MsgType::Command) {
                Command c;
                if (!decodeCommand(p, n, c)) continue;
                ground_ = d.senderAddress();
                Ack a;
                a.commandSeq = h.seq;
                a.cmd = c.cmd;
                a.result = handle(c);
                console() << QStringLiteral("[%1 s] command %2 (arg %3): %4")
                             .arg(simMs_ / 1000.0, 0, 'f', 3)
                             .arg(cmdName(c.cmd))
                             .arg(c.arg)
                             .arg(ackResultText(a.result))
                      << Qt::endl;
                send([&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });
            }
        }
    }

    AckResult handle(const Command& c) {
        if (c.cmd == Cmd::SimSwitch) {
            plant_.setSwitch(static_cast<uint8_t>(c.arg >> 1), c.arg & 1u);
            return AckResult::Ok;
        }
        if (c.cmd == Cmd::SimFault) {
            const uint32_t f = c.arg >> 1;
            if (f >= static_cast<uint32_t>(SimFault::COUNT)) return AckResult::BadArgument;
            plant_.setFault(static_cast<SimFault>(f), c.arg & 1u);
            return AckResult::Ok;
        }
        plant_.read(snap_);
        return seq_.command(c, simMs_, snap_);
    }

    QUdpSocket sock_;
    QTimer tick_;
    QElapsedTimer clock_;
    QHostAddress ground_;
    quint16 groundPort_;
    uint32_t simMs_ = 0;
    uint32_t lastHeartbeat_ = 0;
    bool heardHeartbeat_ = false;
    uint32_t txSeq_ = 0;
    sim::Plant plant_;
    Sequencer seq_;
    Snapshot snap_;
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("helios1-sim");

    QCommandLineParser parser;
    parser.setApplicationDescription("HELIOS 1 PCU simulator");
    parser.addHelpOption();
    QCommandLineOption listen("listen-port", "UDP port for commands (default 5005).", "port",
                              QString::number(kPcuPort));
    QCommandLineOption ground("ground-port", "UDP port of the ground station (default 5006).", "port",
                              QString::number(kGroundPort));
    parser.addOption(listen);
    parser.addOption(ground);
    parser.process(app);

    SimPcu pcu(static_cast<quint16>(parser.value(listen).toUInt()),
               static_cast<quint16>(parser.value(ground).toUInt()));
    return app.exec();
}
