// HELIOS 1 — PCU simulator: the PCU's own code on a PC, with the test stand
// model (tests/plant) in place of the hardware.
//
//   helios1-pcu-sim                       built-in limits, listens on 127.0.0.1:5005
//   helios1-ground --pcu 127.0.0.1        the real console, unchanged
//
// What runs here is what runs on the Teensy: Sequencer (states, interlocks,
// abort limits), PcuRuntime (protocol, heartbeat watch, telemetry, limits
// pages) and the SD log writer. Only the sensors and actuators are the stand
// model. Faults and switches are set from this program's own terminal: the
// protocol has no simulator commands, so the console cannot tell (and cannot
// change) that it talks to a simulator.
//
// It listens on 127.0.0.1 only (unless --bind is given), so it can never answer
// on the stand network in place of the real PCU (10.10.0.10). It is a PC tool:
// never part of the firmware.
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QTimer>
#include <QNetworkProxy>
#include <QUdpSocket>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iostream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "helios/io.h"
#include "helios/limits.h"
#include "helios/pcu_runtime.h"
#include "helios/sdlog.h"
#include "helios/sequencer.h"
#include "plant.h"

using namespace helios;

namespace {

// IPv4 as the runtime packs it (a | b<<8 | c<<16 | d<<24) <-> QHostAddress.
uint32_t packIp(const QHostAddress& a) {
    const quint32 v = a.toIPv4Address();  // a.b.c.d = a<<24 | ...
    return ((v >> 24) & 0xFF) | (((v >> 16) & 0xFF) << 8) | (((v >> 8) & 0xFF) << 16) | ((v & 0xFF) << 24);
}
QHostAddress unpackIp(uint32_t ip) {
    return QHostAddress(static_cast<quint32>(((ip & 0xFF) << 24) | (((ip >> 8) & 0xFF) << 16) |
                                             (((ip >> 16) & 0xFF) << 8) | ((ip >> 24) & 0xFF)));
}

class UdpSink final : public PacketSink {
public:
    UdpSink(QUdpSocket& s, quint16 port) : s_(s), port_(port) {}
    bool send(const uint8_t* data, size_t len, uint32_t ip) override {
        return s_.writeDatagram(reinterpret_cast<const char*>(data), static_cast<qint64>(len), unpackIp(ip), port_) ==
               static_cast<qint64>(len);
    }

private:
    QUdpSocket& s_;
    quint16 port_;
};

// Prints what the console would show in its event list.
class Printer final : public PcuObserver {
public:
    void onCommand(const Command& c, AckResult r, uint32_t nowMs) override {
        std::printf("\n[%8.3f s] command %s %u -> %s\n", nowMs / 1000.0, cmdName(c.cmd), static_cast<unsigned>(c.arg),
                    ackResultText(r));
        prompt();
    }
    void onEvent(const Event& e, uint32_t nowMs) override {
        const char* ch = e.channel < kChannelCount ? kChannels[e.channel].tag : "";
        switch (e.code) {
            case EventCode::StateChanged:
                std::printf("\n[%8.3f s] state -> %s\n", nowMs / 1000.0, stateName(static_cast<State>(e.arg)));
                break;
            case EventCode::Aborted:
                std::printf("\n[%8.3f s] ABORT: %s %s\n", nowMs / 1000.0,
                            abortReasonText(static_cast<AbortReason>(e.arg)), ch);
                break;
            case EventCode::SensorFault:
                std::printf("\n[%8.3f s] sensor %s: %s\n", nowMs / 1000.0, ch,
                            statusText(static_cast<ChannelStatus>(e.arg)));
                break;
            case EventCode::SensorRecovered:
                std::printf("\n[%8.3f s] sensor %s: OK again\n", nowMs / 1000.0, ch);
                break;
            case EventCode::HeartbeatLost:
                std::printf("\n[%8.3f s] heartbeat lost (console closed or link down)\n", nowMs / 1000.0);
                break;
            case EventCode::HeartbeatBack:
                std::printf("\n[%8.3f s] heartbeat back\n", nowMs / 1000.0);
                break;
            default:
                return;  // the rest: see the console
        }
        prompt();
    }
    static void prompt() {
        std::printf("> ");
        std::fflush(stdout);
    }
};

struct FaultName {
    const char* key;
    SimFault f;
};
const FaultName kFaults[] = {
    {"igniter", SimFault::IgniterFails},        {"pc-low", SimFault::ChamberPressureLow},
    {"lox-overpressure", SimFault::LoxTankOverpressure}, {"overspeed", SimFault::LoxPumpOverspeed},
    {"pt04", SimFault::PT04Fails},               {"precharge", SimFault::SlowPrecharge},
    {"tvc", SimFault::TvcServoStuck},            {"pump-rise", SimFault::PumpRiseLow},
    {"no-sd", SimFault::SdCardMissing},          {"pack-temps", SimFault::PackTempsNotFitted},
    {"vesc1", SimFault::Vesc1Fault},             {"drift", SimFault::PairDrift},
    {"gauge-abs", SimFault::GaugeAsAbsolute},
};
static_assert(sizeof(kFaults) / sizeof(kFaults[0]) == static_cast<size_t>(SimFault::COUNT), "a name per fault");

struct SwitchName {
    const char* key;
    uint8_t input;
    const char* what;
};
const SwitchName kSwitches[] = {
    {"estop", in::SAFE_CHAIN, "E-stop chain (on = healthy, off = E-stop pressed)"},
    {"arm", in::ARM_KEY, "ARM key"},
    {"valves", in::VALVES_SW, "VALVES switch"},
    {"igniter", in::IGNITER_SW, "IGNITER switch"},
};

class Sim {
public:
    Sim(const Limits& limits, QUdpSocket& sock, quint16 groundPort, const QString& logDir)
        : limits_(limits), seq_(limits), sink_(sock, groundPort), ring_(256 * kLogSector),
          log_(ring_.data(), ring_.size()), rt_(seq_, sink_, logDir.isEmpty() ? nullptr : &log_), sock_(sock) {
        plant_.setReferences(limits);
        plant_.setPumpDesignKrpm(limits.cfg.pumpDesignKrpm);
        // The model's tanks are the size the settings file says (tank.lox_litres, tank.fuel_litres),
        // so the console's burn-time estimate and the FT-14 / LT-06 check agree with it.
        plant_.setTankLitres(limits.cfg.tankLitres[0], limits.cfg.tankLitres[1]);
        plant_.refill();
        rt_.setObserver(&printer_);
        rt_.seedCommandToken(QRandomGenerator::global()->generate());  // as the PCU: new every start
        if (!logDir.isEmpty()) openLog(logDir);
        clock_.start();
    }

    // Every 1 ms tick of wall-clock time since the start, at most 50 at once.
    void run() {
        const qint64 now = clock_.elapsed();
        for (int n = 0; n < 50 && ms_ < now; ++n) step();
    }

    void receive() {
        while (sock_.hasPendingDatagrams()) {
            const QNetworkDatagram d = sock_.receiveDatagram();
            const QByteArray b = d.data();
            rt_.onDatagram(reinterpret_cast<const uint8_t*>(b.constData()), static_cast<size_t>(b.size()),
                           packIp(d.senderAddress()), static_cast<uint32_t>(ms_), static_cast<uint32_t>(ms_ * 1000));
        }
    }

    // One line typed in the terminal. Returns false for "quit".
    bool line(const std::string& text) {
        std::istringstream words(text);
        std::string cmd, a, b;
        words >> cmd >> a >> b;
        if (cmd.empty()) {
        } else if (cmd == "help" || cmd == "?") {
            help();
        } else if (cmd == "quit" || cmd == "exit") {
            return false;
        } else if (cmd == "status" || cmd == "s") {
            status();
        } else if (cmd == "fault") {
            fault(a, b);
        } else if (cmd == "faults") {
            for (const auto& f : kFaults)
                std::printf("  %-17s %-3s %s\n", f.key, plant_.fault(f.f) ? "ON" : "off", simFaultName(f.f));
        } else if (cmd == "switch") {
            sw(a, b);
        } else if (cmd == "tanks") {
            const float l = std::strtof(a.c_str(), nullptr);
            if (l >= 1 && l <= 100) {
                plant_.setTankLitres(l);
                plant_.refill();
                std::printf("model tanks %.1f L each, filled. The console's burn-time estimate and the FT-14 check use\n"
                            "tank.lox_litres / tank.fuel_litres of the settings file: give it the same (--limits).\n",
                            static_cast<double>(l));
            } else {
                std::printf("usage: tanks LITRES (1 .. 100; built-in model 6.6)\n");
            }
        } else if (cmd == "refill") {
            plant_.refill();
            std::printf("tanks and He bottle refilled\n");
        } else {
            std::printf("unknown command '%s' (type help)\n", cmd.c_str());
        }
        Printer::prompt();
        return true;
    }

    void finish() {
        if (!logFile_.isOpen()) return;
        log_.padSector();
        drainLog();
        if (!logFile_.isOpen()) return;  // drainLog() met a full disk and said so
        // The last sectors are still in QFile's buffer: a full disk shows here.
        if (!logFile_.flush())
            std::printf("SD log: the end of %s is missing (disk full?): %s\n",
                        qPrintable(QDir::toNativeSeparators(logFile_.fileName())), qPrintable(logFile_.errorString()));
        logFile_.close();
    }

private:
    void step() {
        ++ms_;
        const uint32_t now = static_cast<uint32_t>(ms_);
        Snapshot s;
        plant_.read(s);
        uint16_t bits = 0;
        uint8_t vf[2] = {0, 0};
        plant_.actuatorHealth(bits, vf);
        rt_.setActuatorHealth(bits, vf[0], vf[1]);
        seq_.setOutputStageOk(act::outputStageUsable(bits), now);
        seq_.setInputStageOk((bits & act::InputsLost) == 0);
        rt_.setSdOk(sdOk());
        rt_.tick(now, now * 1000u, s);
        const float pumps[2] = {seq_.pumpCommandKrpm(0), seq_.pumpCommandKrpm(1)};
        const float tvc[2] = {seq_.tvcCommandDeg(0), seq_.tvcCommandDeg(1)};
        plant_.step(1, seq_.outputs(), pumps, tvc);

        const State st = seq_.state();
        if (st == State::Safe && last_ != State::Safe) {
            plant_.refill();  // the crew refills between runs
            applySdFault();
        }
        last_ = st;
        drainLog();
    }

    bool sdOk() const { return logFile_.isOpen() && !plant_.fault(SimFault::SdCardMissing); }

    // No SD card: like the PCU at power-on without a card, the limits are
    // unusable and ARM is refused. Only in SAFE (the limits are locked once ARMED).
    void applySdFault() {
        if (seq_.state() != State::Safe) return;
        if (plant_.fault(SimFault::SdCardMissing)) seq_.setLimits(unusableLimits(LimitsError::NoCard));
        else seq_.setLimits(limits_);
    }

    void openLog(const QString& dir) {
        QDir().mkpath(dir);
        for (int n = 1; n < 10000; ++n) {
            const QString name = QDir(dir).filePath(QStringLiteral("LOG%1.H1L").arg(n, 4, 10, QLatin1Char('0')));
            if (QFile::exists(name)) continue;
            logFile_.setFileName(name);
            if (!logFile_.open(QIODevice::WriteOnly)) break;
            LogFileHeader h;
            h.sessionId = QRandomGenerator::global()->generate() | 1u;
            h.unixTime = static_cast<uint32_t>(QDateTime::currentSecsSinceEpoch());
            std::strncpy(h.firmware, "pcu-sim", sizeof h.firmware);
            for (uint8_t i = 0; i < kChannelCount; ++i) std::strncpy(h.tags[i], kChannels[i].tag, kLogTagSize);
            log_.begin(h, 0);
            std::printf("SD log (as on the PCU's card): %s\n", qPrintable(QDir::toNativeSeparators(name)));
            return;
        }
        std::printf("cannot write a log in %s: running without one\n", qPrintable(dir));
    }

    void drainLog() {
        while (const uint8_t* sec = log_.frontSector()) {
            if (logFile_.isOpen() && !plant_.fault(SimFault::SdCardMissing) &&
                logFile_.write(reinterpret_cast<const char*>(sec), kLogSector) != static_cast<qint64>(kLogSector)) {
                // As a failed card on the PCU: no log from here (sdOk() false).
                std::printf("SD log: cannot write %s (disk full?): %s\n", qPrintable(QDir::toNativeSeparators(logFile_.fileName())),
                            qPrintable(logFile_.errorString()));
                logFile_.close();
            }
            log_.popSector();
        }
    }

    void help() {
        std::printf(
            "In the console (helios1-ground --pcu 127.0.0.1) run the test as on the stand:\n"
            "  SET STAGE, ARM, PRESSURIZE, (chill-down runs by itself), FIRE, SAFE.\n"
            "Here:\n"
            "  status                 state, switches, main readings\n"
            "  switch NAME on|off     estop, arm, valves, igniter (the operator box)\n"
            "  fault NAME on|off      inject a fault; 'faults' lists them\n"
            "  tanks LITRES           both tank sizes of the model (from tank.*_litres, 6.6 L built in)\n"
            "  refill                 fill the tanks and the He bottle\n"
            "  quit\n"
            "Close the console during a test to see the heartbeat-loss abort.\n");
    }

    void status() {
        Snapshot s;
        plant_.read(s);
        seq_.condition(s, static_cast<uint32_t>(ms_));
        const LimitsInfo& li = seq_.limitsInfo();
        std::printf("state %s", stateName(seq_.state()));
        if (seq_.abortReason() != AbortReason::None) std::printf("  (last abort: %s)", abortReasonText(seq_.abortReason()));
        std::printf("\nconsole %s, heartbeat %s; limits %s%s\n",
                    rt_.hasGround() ? qPrintable(unpackIp(rt_.groundIp()).toString()) : "not heard yet",
                    rt_.heartbeatOk(static_cast<uint32_t>(ms_)) ? "OK" : "LOST",
                    li.source == LimitsSource::File ? "from file" : "built-in", li.ok() ? "" : " - NOT USABLE: ARM refused");
        std::printf("switches:");
        for (const auto& w : kSwitches) std::printf(" %s=%s", w.key, (plant_.switches() & bit(w.input)) ? "on" : "OFF");
        std::printf("\nfaults on:");
        bool any = false;
        for (const auto& f : kFaults)
            if (plant_.fault(f.f)) {
                std::printf(" %s", f.key);
                any = true;
            }
        std::printf("%s\n", any ? "" : " none");
        auto v = [&](uint8_t c) { return static_cast<double>(s.value[c]); };
        std::printf("PT-04 %.2f bar  PT-07-1 %.2f bar  TT-10-1 %.0f C  LT-06 %.0f %%  LT-09 %.0f %%\n", v(ch::PT04),
                    v(ch::PT07_1), v(ch::TT10_1), v(ch::LT06), v(ch::LT09));
        std::printf("PT-28 %.2f bar(a)  ST-12-1 %.1f krpm  ST-19-1 %.1f krpm  ET-36-1A %.1f V  IT-36-1A %.0f A\n",
                    v(ch::PT28), v(ch::ST12_1), v(ch::ST19_1), v(ch::ET36_1A), v(ch::IT36_1A));
    }

    void fault(const std::string& name, const std::string& onOff) {
        for (const auto& f : kFaults) {
            if (name != f.key) continue;
            if (onOff != "on" && onOff != "off") break;
            plant_.setFault(f.f, onOff == "on");
            std::printf("fault %s: %s\n", simFaultName(f.f), onOff.c_str());
            if (f.f == SimFault::SdCardMissing) {
                applySdFault();
                if (seq_.state() != State::Safe) std::printf("  (the limits part takes effect in SAFE, as on the PCU)\n");
            }
            return;
        }
        std::printf("usage: fault NAME on|off  (names: 'faults')\n");
    }

    void sw(const std::string& name, const std::string& onOff) {
        for (const auto& w : kSwitches) {
            if (name != w.key || (onOff != "on" && onOff != "off")) continue;
            plant_.setSwitch(w.input, onOff == "on");
            std::printf("%s: %s\n", w.what, onOff.c_str());
            return;
        }
        std::printf("usage: switch estop|arm|valves|igniter on|off\n");
    }

    Limits limits_;
    sim::Plant plant_{QRandomGenerator::global()->generate()};
    Sequencer seq_;
    UdpSink sink_;
    std::vector<uint8_t> ring_;
    LogWriter log_;
    PcuRuntime rt_;
    Printer printer_;
    QUdpSocket& sock_;
    QFile logFile_;
    QElapsedTimer clock_;
    qint64 ms_ = 0;
    State last_ = State::Safe;
};

// Lines from the terminal, read on their own thread (a blocking read must
// not stop the 1 ms loop).
struct Console {
    std::mutex m;
    std::deque<std::string> lines;
    bool closed = false;
};

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("helios1-pcu-sim"));
    QCoreApplication::setApplicationVersion(QStringLiteral(HELIOS_VERSION));

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral(
        "HELIOS 1 PCU simulator: the PCU's code with a model of the stand, for trying the console without "
        "hardware. Start the console with: helios1-ground --pcu 127.0.0.1"));
    p.addHelpOption();
    p.addVersionOption();
    QCommandLineOption limits(QStringLiteral("limits"),
                              QStringLiteral("Settings file, as on the PCU's SD card. Without it: the built-in values."),
                              QStringLiteral("file"));
    QCommandLineOption bind(QStringLiteral("bind"),
                            QStringLiteral("Address to listen on (default 127.0.0.1: this PC only)."),
                            QStringLiteral("ip"), QStringLiteral("127.0.0.1"));
    QCommandLineOption port(QStringLiteral("port"), QStringLiteral("UDP port of the PCU (default 5005)."),
                            QStringLiteral("port"), QString::number(kPcuPort));
    QCommandLineOption groundPort(QStringLiteral("ground-port"),
                                  QStringLiteral("UDP port of the console (default 5006)."), QStringLiteral("port"),
                                  QString::number(kGroundPort));
    QCommandLineOption logDir(QStringLiteral("log-dir"),
                              QStringLiteral("Folder for the SD log (LOGnnnn.H1L, read with helios1-logdecode)."),
                              QStringLiteral("dir"), QDir::current().filePath(QStringLiteral("helios1-sim-logs")));
    QCommandLineOption noLog(QStringLiteral("no-log"), QStringLiteral("Write no SD log: like a PCU without a card, ARM is refused."));
    QCommandLineOption faultOpt(QStringLiteral("fault"),
                                QStringLiteral("Switch a stand fault on from the start, as 'fault NAME on' (names: 'faults'). "
                                               "May be given more than once. For scripted runs (CI) that have no keyboard."),
                                QStringLiteral("name"));
    p.addOptions({limits, bind, port, groundPort, logDir, noLog, faultOpt});
    p.process(app);

    std::printf("HELIOS 1 PCU SIMULATOR %s - the PCU code with a stand model, not the stand.\n", HELIOS_VERSION);
    // Faults asked for on the command line: checked before a log is opened.
    std::vector<std::string> faults;
    for (const QString& f : p.values(faultOpt)) {
        const std::string name = f.toStdString();
        if (std::none_of(std::begin(kFaults), std::end(kFaults), [&](const auto& k) { return name == k.key; })) {
            std::printf("--fault %s: no such fault (names: 'faults')\n", name.c_str());
            return 2;  // a scripted run must not go on without the fault it asked for
        }
        faults.push_back(name);
    }
    Limits lim = builtInLimits();
    if (p.isSet(limits)) {
        QFile f(p.value(limits));
        if (!f.open(QIODevice::ReadOnly)) {
            std::printf("cannot read %s: like the PCU without its file, ARM will be refused\n", qPrintable(f.fileName()));
            lim = unusableLimits(LimitsError::NoFile);
        } else {
            const QByteArray text = f.read(static_cast<qint64>(kMaxLimitsFileBytes) + 1);
            const LimitsResult r = parseLimits(text.constData(), static_cast<size_t>(text.size()), lim);
            if (r.ok()) {
                std::printf("limits: %s version %u, CRC %08X\n", qPrintable(f.fileName()), lim.info.version,
                            static_cast<unsigned>(lim.info.crc));
            } else {
                std::printf("limits: %s line %u: %s (%s): ARM will be refused, as on the PCU\n",
                            qPrintable(f.fileName()), r.line, limitsErrorText(r.error), r.key);
            }
        }
    } else {
        std::printf("limits: built-in values (the real PCU needs helios1-limits.txt on its SD card)\n");
    }

    QUdpSocket sock;
    sock.setProxy(QNetworkProxy::NoProxy);
    const QHostAddress at(p.value(bind));
    const quint16 pcuPort = static_cast<quint16>(p.value(port).toUInt());
    if (at.isNull() || !sock.bind(at, pcuPort)) {
        std::printf("cannot listen on %s:%u: %s\n", qPrintable(p.value(bind)), pcuPort, qPrintable(sock.errorString()));
        return 1;
    }
    std::printf("listening on %s:%u, answering on port %s\n", qPrintable(at.toString()), pcuPort,
                qPrintable(p.value(groundPort)));

    Sim sim(lim, sock, static_cast<quint16>(p.value(groundPort).toUInt()),
            p.isSet(noLog) ? QString() : p.value(logDir));
    for (const std::string& name : faults) sim.line("fault " + name + " on");
    std::printf("Start the console:  helios1-ground --pcu %s\nType help for the commands here.\n",
                qPrintable(at.toString()));
    Printer::prompt();

    QObject::connect(&sock, &QUdpSocket::readyRead, [&] { sim.receive(); });

    Console console;
    std::thread reader([&console] {
        std::string s;
        while (std::getline(std::cin, s)) {
            std::lock_guard<std::mutex> g(console.m);
            console.lines.push_back(s);
        }
        std::lock_guard<std::mutex> g(console.m);
        console.closed = true;
    });
    reader.detach();  // blocked in getline at exit: the process ends it

    QTimer tick;
    tick.setTimerType(Qt::PreciseTimer);
    QObject::connect(&tick, &QTimer::timeout, [&] {
        sim.receive();
        sim.run();
        std::deque<std::string> todo;
        {
            std::lock_guard<std::mutex> g(console.m);
            todo.swap(console.lines);
        }
        for (const std::string& l : todo) {
            if (!sim.line(l)) {
                sim.finish();
                QCoreApplication::quit();
                return;
            }
        }
    });
    tick.start(1);
    const int rc = QCoreApplication::exec();
    sim.finish();
    return rc;
}
