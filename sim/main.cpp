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
#include "helios/limits.h"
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
        case EventCode::LimitBypassed:
            return QStringLiteral("BYPASS: %1 abort limit is OFF (limits file: sensor not fitted)")
                .arg(e.channel < kChannelCount ? kChannels[e.channel].tag : "?");
        default: return QStringLiteral("event %1").arg(static_cast<int>(e.code));
    }
}

}  // namespace

// The simulator runs the same PcuRuntime as the Teensy (link protocol,
// heartbeat watch, telemetry, SD log format); only the socket and the plant
// model are different.
class SimPcu : public QObject, PacketSink, PcuObserver {
public:
    SimPcu(quint16 listenPort, quint16 groundPort, const QString& logPath, float tankLitres, const Limits& limits)
        : groundPort_(groundPort), limits_(limits), seq_(limits), ring_(256 * kLogSector, 0),
          log_(ring_.data(), ring_.size()), rt_(seq_, *this, logPath.isEmpty() ? nullptr : &log_, simConfig()) {
        plant_.setPumpDesignKrpm(limits.cfg.pumpDesignKrpm);
        plant_.setReferences(limits);
        rt_.setObserver(this);
        rt_.setSdOk(true);
        plant_.setTankLitres(tankLitres);
        // On a failure ok() stays false and main() exits: QCoreApplication::exit()
        // does nothing before the event loop runs, and without the tick timer
        // nothing would ever look at Ctrl+C.
        if (!sock_.bind(QHostAddress::Any, listenPort)) {
            console() << "Cannot listen on UDP port " << listenPort << ": " << sock_.errorString()
                      << " (is another helios1-sim running?)" << Qt::endl;
            return;
        }
        if (!logPath.isEmpty() && !openLog(logPath)) return;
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
        ok_ = true;
    }

    bool ok() const { return ok_; }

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

    bool openLog(const QString& path) {
        logFile_.setFileName(path);
        if (!logFile_.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            console() << "Cannot write the log " << path << ": " << logFile_.errorString() << Qt::endl;
            return false;
        }
        LogFileHeader h;
        h.sessionId = QRandomGenerator::global()->generate() | 1u;
        h.unixTime = static_cast<uint32_t>(QDateTime::currentSecsSinceEpoch());
        std::memcpy(h.firmware, "sim", 3);
        for (uint8_t i = 0; i < kChannelCount; ++i) std::strncpy(h.tags[i], kChannels[i].tag, kLogTagSize);
        log_.begin(h, 0);
        console() << "Logging like the PCU SD card to " << path << " (decode with helios1-logdecode)" << Qt::endl;
        return true;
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
            followSdCard();
            plant_.read(snap_);
            uint16_t health = 0;
            uint8_t vescFault[2] = {0, 0};
            plant_.actuatorHealth(health, vescFault);
            rt_.setActuatorHealth(health, vescFault[0], vescFault[1]);
            rt_.tick(simMs_, simMs_ * 1000u, snap_);
            const float pumps[2] = {seq_.pumpCommandKrpm(0), seq_.pumpCommandKrpm(1)};
            const float tvc[2] = {seq_.tvcCommandDeg(0), seq_.tvcCommandDeg(1)};
            plant_.step(1, seq_.outputs(), pumps, tvc);
        }
        if (logFile_.isOpen()) drainLog();
    }

    // The SD card fault: no card -> no limits file -> ARM refused, like the
    // PCU. Limits only change in SAFE (Sequencer::setLimits refuses otherwise).
    void followSdCard() {
        const bool missing = plant_.fault(SimFault::SdCardMissing);
        rt_.setSdOk(!missing);
        const LimitsInfo& now = seq_.limitsInfo();
        const bool usingNoCard = now.error == LimitsError::NoCard;
        if (missing && !usingNoCard && seq_.setLimits(unusableLimits(LimitsError::NoCard))) {
            console() << QStringLiteral("[%1 s] simulator: SD card removed, limits unusable: ARM refused")
                             .arg(simMs_ / 1000.0, 0, 'f', 3)
                      << Qt::endl;
        } else if (!missing && usingNoCard && seq_.setLimits(limits_)) {
            console() << QStringLiteral("[%1 s] simulator: SD card back, limits restored")
                             .arg(simMs_ / 1000.0, 0, 'f', 3)
                      << Qt::endl;
        }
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
    Limits limits_;
    Sequencer seq_;
    Snapshot snap_;
    std::vector<uint8_t> ring_;
    LogWriter log_;
    QFile logFile_;
    PcuRuntime rt_;
    bool ok_ = false;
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
    QCommandLineOption limitsOpt("limits",
                                 "Read the limits like the PCU does from its SD card (e.g. "
                                 "config/helios1-limits.txt). Any error in the file -> ARM refused. "
                                 "Without this option the built-in limits are used.",
                                 "file");
    QCommandLineOption writeLimitsOpt("write-limits",
                                      "Write the built-in limits as a limits file (for the SD card) and exit.",
                                      "file");
    parser.addOption(logOpt);
    parser.addOption(tankOpt);
    parser.addOption(limitsOpt);
    parser.addOption(writeLimitsOpt);
    parser.process(app);

    if (parser.isSet(writeLimitsOpt)) {
        static char text[kMaxLimitsFileBytes];
        const size_t n = writeLimits(builtInLimits(), 1, text, sizeof text);
        QFile f(parser.value(writeLimitsOpt));
        if (n == 0 || !f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            f.write(text, static_cast<qint64>(n)) != static_cast<qint64>(n)) {
            console() << "Cannot write " << parser.value(writeLimitsOpt) << Qt::endl;
            return 1;
        }
        console() << "Wrote the built-in limits to " << parser.value(writeLimitsOpt) << Qt::endl;
        return 0;
    }

    Limits limits = builtInLimits();
    if (parser.isSet(limitsOpt)) {
        QFile f(parser.value(limitsOpt));
        if (!f.open(QIODevice::ReadOnly)) {
            limits = unusableLimits(LimitsError::NoFile);
            console() << "Limits: cannot open " << parser.value(limitsOpt) << ": ARM will be refused" << Qt::endl;
        } else {
            const QByteArray text = f.read(static_cast<qint64>(kMaxLimitsFileBytes) + 1);
            const LimitsResult r = parseLimits(text.constData(), static_cast<size_t>(text.size()), limits);
            if (r.ok()) {
                console() << QStringLiteral("Limits: %1 version %2, CRC %3")
                                 .arg(parser.value(limitsOpt))
                                 .arg(limits.info.version)
                                 .arg(QString::number(limits.info.crc, 16).toUpper().rightJustified(8, QLatin1Char('0')))
                          << Qt::endl;
            } else {
                console() << QStringLiteral("Limits: %1 line %2: %3 (%4): ARM will be refused")
                                 .arg(parser.value(limitsOpt))
                                 .arg(r.line)
                                 .arg(QString::fromUtf8(limitsErrorText(r.error)))
                                 .arg(QString::fromUtf8(r.key))
                          << Qt::endl;
            }
        }
    } else {
        console() << "Limits: built-in (simulator only; the PCU needs the SD card file)" << Qt::endl;
    }
    bool tankOk = false;
    const float tankLitres = parser.value(tankOpt).toFloat(&tankOk);
    if (!tankOk || tankLitres < 1.0f || tankLitres > 100.0f) {
        console() << "--tank-litres must be a number from 1 to 100" << Qt::endl;
        return 1;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    SimPcu pcu(static_cast<quint16>(parser.value(listen).toUInt()),
               static_cast<quint16>(parser.value(ground).toUInt()), parser.value(logOpt), tankLitres, limits);
    if (!pcu.ok()) return 1;
    return app.exec();
}
