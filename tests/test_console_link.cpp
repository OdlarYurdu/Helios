// The console's link (gui/Link.cpp) against a small PCU on the loopback: the
// heartbeat goes on while the window's thread is busy, stops when it hangs,
// and only the PCU's own packets are taken. Qt Core and Network, no window.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QUdpSocket>
#include <atomic>
#include <cstdio>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#include "../gui/Link.h"

using namespace helios;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                        \
    } while (0)

// A PCU in its own thread: notes when heartbeats arrive, answers commands,
// sends telemetry to the console at 50 Hz.
class FakePcu {
public:
    explicit FakePcu(quint8 stage) : stage_(stage) {
        clock_.start();
        thread_ = std::thread([this] { run(); });
        while (port_ == 0) std::this_thread::yield();
    }
    ~FakePcu() {
        stop_ = true;
        thread_.join();
    }
    quint16 port() const { return port_; }
    void sendTo(quint16 consolePort) { console_ = consolePort; }
    int commands() const { return commands_; }
    qint64 now() const { return clock_.elapsed(); }
    int beatsBetween(qint64 a, qint64 b) {
        const std::lock_guard<std::mutex> l(m_);
        int n = 0;
        for (qint64 t : beats_) n += t >= a && t <= b;
        return n;
    }
    qint64 longestGap(qint64 a, qint64 b) {
        const std::lock_guard<std::mutex> l(m_);
        qint64 last = a, gap = 0;
        for (qint64 t : beats_) {
            if (t < a || t > b) continue;
            gap = std::max(gap, t - last);
            last = t;
        }
        return std::max(gap, b - last);
    }

private:
    void run() {
        QUdpSocket s;
        s.setProxy(QNetworkProxy::NoProxy);
        if (!s.bind(QHostAddress::LocalHost, 0)) std::abort();
        port_ = s.localPort();
        quint32 seq = 1;
        qint64 lastTx = -100;
        while (!stop_) {
            s.waitForReadyRead(2);
            while (s.hasPendingDatagrams()) {
                const QByteArray d = s.receiveDatagram().data();
                Header h;
                const uint8_t* p = nullptr;
                size_t n = 0;
                if (decodeFrame(reinterpret_cast<const uint8_t*>(d.constData()), static_cast<size_t>(d.size()), h, p, n) !=
                    DecodeError::None)
                    continue;
                if (h.type == MsgType::Command) ++commands_;
                if (h.type != MsgType::Heartbeat) continue;
                const std::lock_guard<std::mutex> l(m_);
                beats_.push_back(clock_.elapsed());
            }
            if (console_ && clock_.elapsed() - lastTx >= 20) {
                lastTx = clock_.elapsed();
                Telemetry t;
                t.stageSeconds = stage_;
                Header h;
                h.seq = seq++;
                h.timeMs = static_cast<uint32_t>(clock_.elapsed());
                uint8_t buf[kMaxPacket];
                const size_t n = encodeTelemetry(h, t, buf, sizeof buf);
                s.writeDatagram(reinterpret_cast<const char*>(buf), static_cast<qint64>(n), QHostAddress::LocalHost, console_);
            }
        }
    }

    const quint8 stage_;
    QElapsedTimer clock_;
    std::thread thread_;
    std::mutex m_;
    std::vector<qint64> beats_;
    std::atomic<quint16> port_{0}, console_{0};
    std::atomic<int> commands_{0};
    std::atomic<bool> stop_{false};
};

struct Test {
    const char* name;
    void (*fn)();
};
std::vector<Test>& tests() {
    static std::vector<Test> t;
    return t;
}
struct Register {
    Register(const char* n, void (*f)()) { tests().push_back({n, f}); }
};
#define TEST(name)                           \
    void name();                             \
    const Register reg_##name(#name, name);  \
    void name()

quint16 freePort() {
    QUdpSocket s;
    s.setProxy(QNetworkProxy::NoProxy);
    s.bind(QHostAddress::Any, 0);
    return s.localPort();
}

// The window's event loop for ms, saying it is alive.
void window(Link& link, int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        link.guiAlive();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// A disk stall in the window's thread (Recorder::sync) used to stop the
// heartbeat: over 250 ms the PCU aborted the burn.
TEST(heartbeat_goes_on_while_the_window_is_busy) {
    FakePcu pcu(1);
    Link link(QHostAddress::LocalHost, pcu.port(), freePort());
    QString error;
    CHECK(link.start(&error));
    window(link, 300);
    const qint64 a = pcu.now();
    std::this_thread::sleep_for(std::chrono::milliseconds(700));  // nothing runs in this thread
    const qint64 b = pcu.now();
    CHECK(pcu.beatsBetween(a, b) >= 8);
    CHECK(pcu.longestGap(a, b) < 250);
}

// A window that hangs for good: the heartbeat ends, so the PCU stops the test.
TEST(heartbeat_stops_when_the_window_hangs) {
    FakePcu pcu(1);
    Link link(QHostAddress::LocalHost, pcu.port(), freePort());
    CHECK(link.start(nullptr));
    window(link, 200);
    const qint64 a = pcu.now();
    std::this_thread::sleep_for(std::chrono::milliseconds(Link::kGuiFrozenMs + 700));
    const qint64 b = pcu.now();
    CHECK(pcu.beatsBetween(a, a + 500) >= 5);
    CHECK(pcu.beatsBetween(a + Link::kGuiFrozenMs + 300, b) == 0);
    window(link, 300);  // it runs again: so does the heartbeat
    CHECK(pcu.beatsBetween(b, pcu.now()) >= 2);
}

TEST(only_the_pcu_is_listened_to) {
    FakePcu pcu(5), other(3);
    const quint16 port = freePort();
    Link link(QHostAddress::LocalHost, pcu.port(), port);
    int mine = 0, wrong = 0;
    QStringList foreign;
    QObject ctx;  // this thread: the signals are queued to it
    QObject::connect(&link, &Link::telemetryReceived, &ctx, [&](const Telemetry& t, quint32) {
        if (t.stageSeconds == 5) ++mine;
        else ++wrong;
    });
    QObject::connect(&link, &Link::foreignSender, &ctx, [&](const QString& from) { foreign << from; });
    CHECK(link.start(nullptr));
    other.sendTo(port);
    window(link, 300);
    CHECK(!link.isUp());  // another PCU's telemetry is not our link
    CHECK(wrong == 0);
    CHECK(foreign.size() == 1 && foreign.value(0).endsWith(QStringLiteral(":%1").arg(other.port())));
    pcu.sendTo(port);
    window(link, 400);
    CHECK(link.isUp());
    CHECK(link.msSinceTelemetry() >= 0 && link.msSinceTelemetry() < 250);
    CHECK(mine >= 5);
    CHECK(wrong == 0);
    link.sendCommand(Cmd::Hold);
    window(link, 200);
    CHECK(pcu.commands() == 1 && other.commands() == 0);
}

// A laptop set to a proxy (office network): the stand is on a direct cable.
TEST(the_laptops_proxy_is_not_used) {
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::Socks5Proxy, QStringLiteral("127.0.0.1"), 1));
    FakePcu pcu(5);
    const quint16 port = freePort();
    Link link(QHostAddress::LocalHost, pcu.port(), port);
    CHECK(link.start(nullptr));
    pcu.sendTo(port);
    window(link, 300);
    CHECK(link.isUp());
    CHECK(pcu.beatsBetween(0, pcu.now()) >= 3);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
}

TEST(a_taken_port_is_reported) {
    QUdpSocket s;
    s.setProxy(QNetworkProxy::NoProxy);
    CHECK(s.bind(QHostAddress::Any, 0, QAbstractSocket::DontShareAddress));
    Link link(QHostAddress::LocalHost, 5005, s.localPort());
    QString error;
    CHECK(!link.start(&error));
    CHECK(!error.isEmpty());
}

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    for (const auto& t : tests()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "  ok  " : "  FAIL", t.name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
