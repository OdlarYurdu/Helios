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

#include <QDateTime>
#include <QFile>
#include <QRandomGenerator>

#include <csignal>
#include <cstring>
#include <vector>

#include "helios/io.h"
#include "helios/pcu_runtime.h"
#include "helios/protocol.h"
#include "helios/sdlog.h"
#include "helios/sequencer.h"
#include "plant.h"

using namespace helios;

namespace {

// Ctrl+C: stop cleanly so the last log sector is written.
volatile std::sig_atomic_t g_stop = 0;
extern "C" void onSignal(int) { g_stop = 1; }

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

// The simulator runs the same PcuRuntime as the Teensy (link protocol,
// heartbeat watch, telemetry, SD log format); only the socket and the plant
// model are different.
class SimPcu : public QObject, PacketSink, PcuObserver {
public:
    SimPcu(quint16 listenPort, quint16 groundPort, const QString& logPath, float tankLitres)
        : groundPort_(groundPort), ring_(256 * kLogSector, 0), log_(ring_.data(), ring_.size()),
          rt_(seq_, *this, logPath.isEmpty() ? nullptr : &log_, simConfig()) {
        rt_.setObserver(this);
        plant_.setTankLitres(tankLitres);
        if (!sock_.bind(QHostAddress::Any, listenPort)) {
            console() << "Cannot listen on UDP port " << listenPort << ": " << sock_.errorString() << Qt::endl;
            QCoreApplication::exit(1);
            return;
        }
        if (!logPath.isEmpty()) openLog(logPath);
        connect(&sock_, &QUdpSocket::readyRead, this, [this] { receive(); });
        tick_.setTimerType(Qt::PreciseTimer);
        tick_.setInterval(1);
        connect(&tick_, &QTimer::timeout, this, [this] { advance(); });
        clock_.start();
        tick_.start();
        console() << "HELIOS 1 simulator: listening on UDP " << listenPort
              << ", telemetry to the ground station on port " << groundPort << Qt::endl;
        console() << "Propellant tanks: " << tankLitres << " L each"
                  << (tankLitres < 7.0f ? " (a 10 s burn stops early on the LOX level limit)" : "") << Qt::endl;
    }

    ~SimPcu() override {
        if (logFile_.isOpen()) {
            log_.padSector();
            drainLog();
        }
    }

private:
    static PcuRuntimeConfig simConfig() {
        PcuRuntimeConfig c;
        c.simMode = true;
        return c;
    }

    void openLog(const QString& path) {
        logFile_.setFileName(path);
        if (!logFile_.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            console() << "Cannot write the log " << path << ": " << logFile_.errorString() << Qt::endl;
            QCoreApplication::exit(1);
            return;
        }
        LogFileHeader h;
        h.sessionId = QRandomGenerator::global()->generate() | 1u;
        h.unixTime = static_cast<uint32_t>(QDateTime::currentSecsSinceEpoch());
        std::memcpy(h.firmware, "sim", 3);
        for (uint8_t i = 0; i < kChannelCount; ++i) std::strncpy(h.tags[i], kChannels[i].tag, kLogTagSize);
        log_.begin(h, 0);
        console() << "Logging like the PCU SD card to " << path << " (decode with helios1-logdecode)" << Qt::endl;
    }

    void drainLog() {
        while (const uint8_t* sec = log_.frontSector()) {
            logFile_.write(reinterpret_cast<const char*>(sec), static_cast<qint64>(kLogSector));
            log_.popSector();
        }
    }

    void advance() {
        if (g_stop) {
            QCoreApplication::quit();
            return;
        }
        const qint64 target = clock_.elapsed();
        if (target - simMs_ > 200) simMs_ = static_cast<uint32_t>(target - 200);  // never spiral
        while (simMs_ < target) {
            ++simMs_;
            plant_.read(snap_);
            rt_.tick(simMs_, simMs_ * 1000u, snap_);
            const float pumps[2] = {seq_.pumpCommandKrpm(0), seq_.pumpCommandKrpm(1)};
            const float tvc[2] = {seq_.tvcCommandDeg(0), seq_.tvcCommandDeg(1)};
            plant_.step(1, seq_.outputs(), pumps, tvc);
        }
        if (logFile_.isOpen()) drainLog();
    }

    // PacketSink
    bool send(const uint8_t* data, size_t len, uint32_t ip) override {
        const quint32 hostOrder = ((ip & 0xFFu) << 24) | (((ip >> 8) & 0xFFu) << 16) | (((ip >> 16) & 0xFFu) << 8) |
                                  (ip >> 24);
        return sock_.writeDatagram(reinterpret_cast<const char*>(data), static_cast<qint64>(len),
                                   QHostAddress(hostOrder), groundPort_) == static_cast<qint64>(len);
    }

    void receive() {
        while (sock_.hasPendingDatagrams()) {
            const QNetworkDatagram d = sock_.receiveDatagram();
            const QByteArray data = d.data();
            bool ok = false;
            const quint32 a = d.senderAddress().toIPv4Address(&ok);
            if (!ok) continue;  // IPv4 only, like the PCU
            const uint32_t ip = ((a >> 24) & 0xFFu) | (((a >> 16) & 0xFFu) << 8) | (((a >> 8) & 0xFFu) << 16) |
                                ((a & 0xFFu) << 24);
            rt_.onDatagram(reinterpret_cast<const uint8_t*>(data.constData()), static_cast<size_t>(data.size()), ip,
                           simMs_, simMs_ * 1000u);
        }
    }

    // PcuObserver
    bool interceptCommand(const Command& c, AckResult& result) override {
        if (c.cmd == Cmd::SimSwitch) {
            plant_.setSwitch(static_cast<uint8_t>(c.arg >> 1), c.arg & 1u);
            result = AckResult::Ok;
            return true;
        }
        if (c.cmd == Cmd::SimFault) {
            const uint32_t f = c.arg >> 1;
            if (f >= static_cast<uint32_t>(SimFault::COUNT)) result = AckResult::BadArgument;
            else {
                plant_.setFault(static_cast<SimFault>(f), c.arg & 1u);
                result = AckResult::Ok;
            }
            return true;
        }
        return false;
    }

    void onCommand(const Command& c, AckResult r, uint32_t nowMs) override {
        if (c.cmd == Cmd::Safe && r == AckResult::Ok) {
            plant_.refill();  // back in SAFE: the next run starts with full tanks
            console() << QStringLiteral("[%1 s] simulator: tanks and helium refilled").arg(nowMs / 1000.0, 0, 'f', 3)
                      << Qt::endl;
        }
        console() << QStringLiteral("[%1 s] command %2 (arg %3): %4")
                         .arg(nowMs / 1000.0, 0, 'f', 3)
                         .arg(cmdName(c.cmd))
                         .arg(c.arg)
                         .arg(ackResultText(r))
                  << Qt::endl;
    }

    void onEvent(const Event& e, uint32_t nowMs) override {
        console() << QStringLiteral("[%1 s] ").arg(nowMs / 1000.0, 0, 'f', 3) << describe(e) << Qt::endl;
    }

    QUdpSocket sock_;
    QTimer tick_;
    QElapsedTimer clock_;
    quint16 groundPort_;
    uint32_t simMs_ = 0;
    sim::Plant plant_;
    Sequencer seq_;
    Snapshot snap_;
    std::vector<uint8_t> ring_;
    LogWriter log_;
    QFile logFile_;
    PcuRuntime rt_;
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
    QCommandLineOption logOpt("log", "Also write the PCU SD log format to this file (e.g. sim.H1L).", "file");
    parser.addOption(listen);
    parser.addOption(ground);
    QCommandLineOption tankOpt("tank-litres", "Usable volume of each propellant tank in litres (default 6.6).",
                               "litres", "6.6");
    parser.addOption(logOpt);
    parser.addOption(tankOpt);
    parser.process(app);
    bool tankOk = false;
    const float tankLitres = parser.value(tankOpt).toFloat(&tankOk);
    if (!tankOk || tankLitres < 1.0f || tankLitres > 100.0f) {
        console() << "--tank-litres must be a number from 1 to 100" << Qt::endl;
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    SimPcu pcu(static_cast<quint16>(parser.value(listen).toUInt()),
               static_cast<quint16>(parser.value(ground).toUInt()), parser.value(logOpt), tankLitres);
    return app.exec();
}
