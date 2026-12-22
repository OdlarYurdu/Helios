// helios1-viewer's log model (viewer/LogData.cpp): what it reads from a real
// SD log and a real console CSV, and the problems it finds. The logs come from
// the PCU's own runtime and LogWriter with the plant model (as test_link_log),
// and the CSV from the console's own Recorder. No window: the one plot test
// draws into a picture (Qt's offscreen platform).
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "../gui/Format.h"
#include "../gui/History.h"
#include "../gui/LimitView.h"
#include "../gui/PlotWidget.h"
#include "../gui/Recorder.h"
#include "../gui/Replay.h"
#include "../gui/SchematicWidget.h"
#include "LogData.h"
#include "Presets.h"
#include "TimePlot.h"
#include "plant/plant.h"
#include "helios/io.h"
#include "helios/pcu_runtime.h"
#include "helios/redlines.h"
#include "helios/sdlog.h"

using namespace helios;
using viewer::Category;
using viewer::Finding;
using viewer::LogData;
using viewer::Severity;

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

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}

struct Register {
    Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

#define TEST(name)                                     \
    void name();                                       \
    const Register reg_##name(#name, name);            \
    void name()

constexpr uint32_t kGroundIp = 10u | (0u << 8) | (0u << 16) | (2u << 24);  // 10.0.0.2

// The console's side: the Acks and the last telemetry packet.
struct GroundSink : PacketSink {
    std::vector<Ack> acks;
    Telemetry last;
    uint32_t telemetry = 0;
    uint32_t token = PcuRuntime::kDefaultTokenSeed;  // replaced by the first packet
    bool send(const uint8_t* data, size_t len, uint32_t) override {
        Header h;
        const uint8_t* p = nullptr;
        size_t n = 0;
        if (decodeFrame(data, len, h, p, n) != DecodeError::None) return true;
        if (h.type == MsgType::Telemetry && decodeTelemetry(p, n, last)) {
            ++telemetry;
            token = last.cmdToken;
        }
        if (h.type == MsgType::Ack) {
            Ack a;
            if (decodeAck(p, n, a)) {
                acks.push_back(a);
                token = a.token;
            }
        }
        return true;
    }
};

LogFileHeader makeHeader(uint32_t session) {
    LogFileHeader h;
    h.sessionId = session;
    h.unixTime = 1796688000u;
    std::memcpy(h.firmware, "test", 4);
    // tags[] starts zeroed; a tag as long as the field needs no terminator.
    for (uint8_t i = 0; i < kChannelCount; ++i)
        std::memcpy(h.tags[i], kChannels[i].tag, std::min(std::strlen(kChannels[i].tag), sizeof h.tags[i]));
    return h;
}

// The SD card: sectors drained from the RAM ring.
struct Card {
    std::vector<uint8_t> bytes;
    void drain(LogWriter& w) {
        while (const uint8_t* s = w.frontSector()) {
            bytes.insert(bytes.end(), s, s + kLogSector);
            w.popSector();
        }
    }
    void close(LogWriter& w) {
        drain(w);
        w.padSector();
        drain(w);
    }
};

// A Teensy without hardware (plant + runtime + log, 1 ms a tick) and a console
// that sends heartbeats and, when asked, records its CSV like the real one.
struct Pad {
    sim::Plant plant{7};
    Sequencer seq;
    GroundSink ground;
    std::vector<uint8_t> ring = std::vector<uint8_t>(64 * kLogSector);
    LogWriter log{ring.data(), ring.size()};
    Card card;
    PcuRuntime rt{seq, ground, &log};
    Snapshot snap;
    uint32_t ms = 0;
    uint32_t groundSeq = 1;
    bool heartbeats = true;
    Recorder* recorder = nullptr;
    bool dropStart = false;  // the console gets no packet in START (link down then)
    QStringList csvFiles;

    Pad() {
        log.begin(makeHeader(0x1234ABCDu), 0);
        rt.setSdOk(true);
    }
    void deliver(const uint8_t* b, size_t n) { rt.onDatagram(b, n, kGroundIp, ms, ms * 1000u); }
    bool telemetryOrAckSeen() const { return ground.telemetry > 0 || !ground.acks.empty(); }
    void heartbeat() {
        uint8_t b[kMaxPacket];
        Header h;
        h.seq = groundSeq++;
        h.timeMs = ms;
        deliver(b, encodeHeartbeat(h, b, sizeof b));
    }
    AckResult cmd(Cmd c, uint32_t arg = 0) {
        uint8_t b[kMaxPacket];
        Header h;
        h.seq = groundSeq++;
        h.timeMs = ms;
        const size_t before = ground.acks.size();
        deliver(b, encodeCommand(h, Command{c, arg, telemetryOrAckSeen() ? ground.token : rt.commandToken()}, b, sizeof b));
        return ground.acks.size() == before + 1 ? ground.acks.back().result : AckResult::Unknown;
    }
    void step() {
        ++ms;
        if (heartbeats && ms % 50 == 0) heartbeat();
        plant.read(snap);
        uint16_t bits = 0;
        uint8_t vf[2] = {0, 0};
        plant.actuatorHealth(bits, vf);  // as the firmware and helios1-pcu-sim do
        rt.setActuatorHealth(bits, vf[0], vf[1]);
        seq.setOutputStageOk(act::outputStageUsable(bits), ms);
        seq.setInputStageOk((bits & act::InputsLost) == 0);
        const uint32_t before = ground.telemetry;
        rt.tick(ms, ms * 1000u, snap);
        const float pumps[2] = {seq.pumpCommandKrpm(0), seq.pumpCommandKrpm(1)};
        const float tvc[2] = {seq.tvcCommandDeg(0), seq.tvcCommandDeg(1)};
        plant.step(1, seq.outputs(), pumps, tvc);
        card.drain(log);
        if (recorder && ground.telemetry != before && !(dropStart && ground.last.state == State::Start)) {
            const Recorder::Change c = recorder->write(1765530000000 + ms, ms / 1000.0, ms, ground.last);
            if (!c.opened.isEmpty()) csvFiles << c.opened;
        }
    }
    void run(uint32_t n) { for (uint32_t i = 0; i < n; ++i) step(); }
    bool runUntil(State s, uint32_t maxMs) {
        for (uint32_t i = 0; i < maxMs && seq.state() != s; ++i) step();
        return seq.state() == s;
    }
    bool toReady() {
        run(100);
        if (cmd(Cmd::Arm) != AckResult::Ok) return false;
        run(1000);
        if (cmd(Cmd::Pressurize) != AckResult::Ok) return false;
        return runUntil(State::Ready, 120000);
    }
    // From SAFING the operator sends SAFE once the pumps have stopped.
    bool toSafe(uint32_t maxMs = 60000) {
        if (!runUntil(State::Safing, maxMs)) return false;
        for (uint32_t i = 0; i < 100 && seq.state() != State::Safe; ++i) {
            run(100);
            cmd(Cmd::Safe);
        }
        return seq.state() == State::Safe;
    }
    bool fireAndFinish() {
        if (cmd(Cmd::Fire) != AckResult::Ok) return false;
        if (!runUntil(State::Start, 20000)) return false;
        return toSafe();
    }
};

// Writes the card to a file and reads it back.
struct Loaded {
    QTemporaryDir dir;
    LogData d;
    bool ok = false;
    QString error;
    explicit Loaded(const std::vector<uint8_t>& bytes) {
        const QString path = dir.filePath(QStringLiteral("LOG0001.H1L"));
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
        f.close();
        ok = d.load(path, nullptr, &error);
        if (!ok) std::printf("    load failed: %s\n", qPrintable(error));
    }
};

const Finding* find(const LogData& d, const QString& part) {
    for (const auto& f : d.findings)
        if (f.title.contains(part)) return &f;
    return nullptr;
}

void dump(const LogData& d) {
    std::printf("    verdict: %s\n", qPrintable(d.verdict()));
    for (const auto& f : d.findings)
        std::printf("    [%s] %s\n", qPrintable(viewer::severityText(f.severity)), qPrintable(f.title));
}

}  // namespace

// ------------------------------------------------------------- whole tests --

TEST(a_nominal_burn_reads_as_completed_with_no_problems) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.fireAndFinish());
    p.run(500);
    p.card.close(p.log);
    Loaded l(p.card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    CHECK(d.kind == LogData::Kind::SdLog);
    CHECK(d.sessionId == 0x1234ABCDu);
    CHECK(d.firmware == QStringLiteral("test"));
    CHECK(d.aborts.empty());
    CHECK(d.t0 > 0);
    CHECK(d.burnEnd > d.t0);
    CHECK(d.stageSeconds == 3);
    CHECK(d.verdict().startsWith(QStringLiteral("Burn completed")));
    CHECK(d.verdictLevel() == 0);
    CHECK(d.count(Severity::Critical) == 0);
    CHECK(d.count(Severity::Warning) == 0);
    CHECK(d.haveLimits);
    CHECK(d.missingSamples == 0);
    CHECK(d.lostRecords == 0);
    CHECK(d.skippedBytes == 0);
    // Chamber pressure and pump speed near the design point (sim: Pc 20 bar, 26 krpm).
    CHECK(d.pcMeanMainstage > 15 && d.pcMeanMainstage < 25);
    CHECK(d.loxPumpPeak > 20 && d.loxPumpPeak < 30);
    CHECK(d.mainstageS > 1.0);
    CHECK(d.highestState == State::Mainstage);
    // Every limit active in the test was watched, none crossed.
    bool anyWatched = false;
    for (const auto& u : d.limitUse) {
        if (u.watched) anyWatched = true;
        CHECK(u.overS == 0);
    }
    CHECK(anyWatched);
    if (d.count(Severity::Warning) || d.count(Severity::Critical)) dump(d);
}

TEST(heartbeat_loss_in_mainstage_is_a_hot_abort_with_the_link_lost) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.runUntil(State::Mainstage, 20000));
    p.run(500);
    p.heartbeats = false;
    CHECK(p.runUntil(State::Shutdown, 400));
    p.run(8000);
    p.card.close(p.log);
    Loaded l(p.card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    CHECK(d.aborts.size() == 1);
    if (d.aborts.empty()) return;
    CHECK(d.aborts[0].reason == AbortReason::HeartbeatLost);
    CHECK(d.aborts[0].inState == State::Mainstage);
    CHECK(d.verdict().startsWith(QStringLiteral("ABORTED in MAINSTAGE")));
    CHECK(d.verdict().contains(QStringLiteral("hot abort")));
    CHECK(d.verdictLevel() == 2);
    // The abort is the first finding (critical first, then by time).
    CHECK(!d.findings.empty() && d.findings[0].category == Category::Abort);
    const Finding* link = find(d, QStringLiteral("lost the console's heartbeat"));
    CHECK(link && link->severity == Severity::Critical && link->state == State::Mainstage);
    // LinkAlive goes low when the PCU gives up: at the abort.
    CHECK(link && std::fabs(d.aborts[0].t - link->t) < 0.002);
    // More aborts later in the log are counted in plain English.
    CHECK(!d.verdict().contains(QStringLiteral("more abort")));
    LogData more = d;
    more.aborts.push_back(d.aborts[0]);
    CHECK(more.verdict().endsWith(QStringLiteral(" · 1 more abort")));
    more.aborts.push_back(d.aborts[0]);
    CHECK(more.verdict().endsWith(QStringLiteral(" · 2 more aborts")));
}

TEST(lox_pump_overspeed_crosses_its_limit_and_aborts) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    CHECK(p.toReady());
    p.plant.setFault(SimFault::LoxPumpOverspeed, true);
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.toSafe());
    p.run(200);
    p.card.close(p.log);
    Loaded l(p.card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    CHECK(!d.aborts.empty());
    if (d.aborts.empty()) return;
    CHECK(d.aborts[0].reason == AbortReason::Redline);
    CHECK(d.aborts[0].channel >= 0 && groupOf(static_cast<uint8_t>(d.aborts[0].channel)) == grp::ST12);
    const Finding* over = find(d, QStringLiteral("crossed its high abort limit"));
    CHECK(over && over->severity == Severity::Critical && over->category == Category::Limit);
    CHECK(over && over->detail.contains(QStringLiteral("(it did)")));
    // The abort finding names the limit and the reading.
    const Finding& a = d.findings[0];
    CHECK(a.category == Category::Abort);
    CHECK(a.detail.contains(QStringLiteral("Limit ")));
    CHECK(a.detail.contains(QStringLiteral("HOT abort")));
    if (!over) dump(d);
}

TEST(a_broken_pt04_wire_is_a_sensor_fault_and_the_reason_to_abort) {
    Pad p;
    CHECK(p.toReady());
    p.plant.setFault(SimFault::PT04Fails, true);
    CHECK(p.toSafe());
    p.run(200);
    p.card.close(p.log);
    Loaded l(p.card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    const Finding* f = find(d, QStringLiteral("PT-04: "));
    CHECK(f && f->category == Category::Sensor && f->series == ch::PT04);
    CHECK(f && f->severity == Severity::Critical);  // an abort channel, outside SAFE
    CHECK(!d.aborts.empty());
    CHECK(d.stats[ch::PT04].badSamples > 0);
    if (!f) dump(d);
}

TEST(a_vesc_fault_when_burning_aborts_but_offline_in_safe_is_normal) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.runUntil(State::Mainstage, 20000));
    p.plant.setFault(SimFault::Vesc1Fault, true);
    p.run(300);
    p.plant.setFault(SimFault::Vesc1Fault, false);
    CHECK(p.toSafe());
    p.run(200);
    p.card.close(p.log);
    Loaded l(p.card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    bool vescFault = false, offlineWarned = false;
    for (const auto& f : d.findings) {
        if (f.category != Category::Actuator) continue;
        if (f.title.contains(QStringLiteral("VESC 1")) && f.title.contains(QStringLiteral(": ")) &&
            f.severity == Severity::Critical)
            vescFault = true;
        if (f.title.contains(QStringLiteral("offline")) && f.severity != Severity::Info) offlineWarned = true;
    }
    CHECK(vescFault);
    CHECK(!d.aborts.empty() && d.aborts[0].reason == AbortReason::VescFault && d.aborts[0].inState == State::Mainstage);
    CHECK(!offlineWarned);  // no power before ARMED and after SAFING: normal
    if (!vescFault || offlineWarned) dump(d);
}

TEST(a_refused_fire_names_what_was_red) {
    Pad p;
    p.plant.setFault(SimFault::TvcServoStuck, true);
    CHECK(p.toReady());
    p.run(500);
    CHECK(p.cmd(Cmd::Fire) == AckResult::Interlock);
    p.run(100);
    p.card.close(p.log);
    Loaded l(p.card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    const Finding* f = find(d, QStringLiteral("PCU refused FIRE"));
    CHECK(f && f->category == Category::Command);
    CHECK(f && f->detail.contains(QStringLiteral("TVC")));
    CHECK(d.verdict().startsWith(QStringLiteral("The file ends in READY / HOLD, before ignition")));
    if (!f) dump(d);
}

// ---------------------------------------------------------- written by hand --

namespace {

// A telemetry sample with every sensor "not fitted".
Telemetry quiet(State s) {
    Telemetry t;
    t.state = s;
    t.flags = flag::LinkAlive;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        t.value[c] = 0;
        t.status[c] = static_cast<uint8_t>(ChannelStatus::NotFitted);
    }
    return t;
}

}  // namespace

TEST(gaps_in_safe_are_by_design_gaps_outside_safe_are_a_late_loop) {
    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0001u), 0);
    uint32_t tick = 0;
    for (; tick <= 1000; tick += 20) {  // 50 Hz in SAFE
        CHECK(w.sample(tick * 1000u, tick, quiet(State::Safe)));
        card.drain(w);
    }
    for (tick = 1001; tick <= 1100; ++tick) {
        if (tick >= 1050 && tick < 1056) continue;  // 6 ms without a sample in ARMED
        CHECK(w.sample(tick * 1000u, tick, quiet(State::Armed)));
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    CHECK(l.d.missingSamples == 6);
    const Finding* f = find(l.d, QStringLiteral("PCU loop late"));
    CHECK(f && f->severity == Severity::Warning);  // the longest step 7 ms: >= 5 ms
    CHECK(f && f->count == 1);
}

// SAFE is logged at 50 Hz, a test at 1 kHz: a mean over the samples counted a
// second of the test 20 times.
TEST(channel_means_are_over_time_not_over_samples) {
    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0007u), 0);
    const auto put = [&](uint32_t tick, State s, float bar) {
        Telemetry t = quiet(s);
        t.status[ch::PT04] = static_cast<uint8_t>(ChannelStatus::Ok);
        t.value[ch::PT04] = bar;
        CHECK(w.sample(tick * 1000u, tick, t));
        card.drain(w);
    };
    uint32_t tick = 0;
    for (; tick <= 3000; tick += 20) put(tick, State::Safe, 0.0f);          // 3 s at 0 bar
    for (tick = 3001; tick <= 4000; ++tick) put(tick, State::Armed, 4.0f);  // 1 s at 4 bar
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    const viewer::ChannelStats& st = l.d.stats[ch::PT04];
    CHECK(std::fabs(st.mean() - 1.0) < 0.02);
    CHECK(st.min == 0.0f && st.max == 4.0f);
}

// A held button or a script: 200 refusals a few ms apart are one problem with a
// count, not 200 problems.
TEST(the_same_refusal_again_and_again_is_one_problem) {
    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0008u), 0);
    for (uint32_t tick = 0; tick <= 8000; tick += 20) {
        CHECK(w.sample(tick * 1000u, tick, quiet(State::Safe)));
        if (tick < 4000 || tick == 7000) {  // 200 in 4 s, one 3 s later
            LogCommand c;
            c.seq = tick;
            c.cmd = Command{Cmd::Fire, 0, 0};
            c.result = AckResult::WrongState;
            CHECK(w.command(tick * 1000u + 500u, c));
        }
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    std::vector<const Finding*> refused;
    for (const auto& f : l.d.findings)
        if (f.title.contains(QStringLiteral("PCU refused FIRE"))) refused.push_back(&f);
    CHECK(refused.size() == 2);
    CHECK(refused.size() == 2 && refused[0]->count == 200 && refused[1]->count == 1);
    CHECK(!refused.empty() && refused[0]->detail.contains(QStringLiteral("200 times")));
}

TEST(a_welded_contactor_is_a_critical_problem) {
    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0003u), 0);
    for (uint32_t tick = 0; tick <= 2000; tick += 20) {
        Telemetry t = quiet(State::Safe);
        if (tick >= 1000) {
            t.inputs = bit(in::K2_AUX);
            t.flags = static_cast<uint16_t>(t.flags | flag::ContactorStuck);
        }
        CHECK(w.sample(tick * 1000u, tick, t));
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    const Finding* f = find(l.d, QStringLiteral("Contactor K2 closed without a command"));
    CHECK(f && f->severity == Severity::Critical && f->category == Category::Actuator);
    CHECK(l.d.count(Severity::Critical) == 1);  // once, not once a sample
}

TEST(a_full_ram_ring_is_reported_as_lost_records) {
    std::vector<uint8_t> ring(4 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0002u), 0);
    uint32_t tick = 1;
    int refused = 0;
    for (; tick < 200; ++tick)
        if (!w.sample(tick * 1000u, tick, quiet(State::Mainstage))) ++refused;  // the card does not keep up
    CHECK(refused > 0);
    card.drain(w);
    for (; tick < 220; ++tick) {
        CHECK(w.sample(tick * 1000u, tick, quiet(State::Mainstage)));
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    CHECK(l.d.lostRecords == w.droppedRecords());
    CHECK(l.d.lostRecords == static_cast<uint64_t>(refused));
    const Finding* f = find(l.d, QStringLiteral("SD log records lost"));
    CHECK(f && f->severity == Severity::Critical);  // in MAINSTAGE
}

TEST(near_and_over_an_abort_limit_with_its_persistence) {
    // The first built-in limit with a high side that is active in MAINSTAGE.
    const Limits lim = builtInLimits();
    const Redline* r = nullptr;
    for (uint8_t i = 0; i < lim.redlineCount && !r; ++i)
        if (lim.redlines[i].high < kNoLimit && (lim.redlines[i].states & stateBit(State::Mainstage)) &&
            !lim.redlines[i].bypassed && lim.redlines[i].persistMs >= 10)
            r = &lim.redlines[i];
    CHECK(r != nullptr);
    if (!r) return;
    const ChannelSetup& cs = lim.chan[r->channel];
    const float range = cs.max > cs.min ? cs.max - cs.min : kChannels[r->channel].max - kChannels[r->channel].min;
    auto sampleAt = [&](float value) {
        Telemetry t = quiet(State::Mainstage);
        for (uint8_t c = 0; c < kChannelCount; ++c)
            if (redlineCovers(*r, c)) {
                t.value[c] = value;
                t.status[c] = static_cast<uint8_t>(ChannelStatus::Ok);
            }
        return t;
    };

    std::vector<uint8_t> ring(64 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0003u), 0);
    uint32_t tick = 1;
    auto run = [&](uint32_t n, float value) {
        for (uint32_t i = 0; i < n; ++i, ++tick) {
            CHECK(w.sample(tick * 1000u, tick, sampleAt(value)));
            card.drain(w);
        }
    };
    // Near (1 % of the range inside) for 100 ms; over for half the persistence
    // (no abort from it); over for twice the persistence (an abort).
    const float near = r->high - 0.01f * range, over = r->high + 0.01f * range, safe = r->high - 0.5f * range;
    const uint32_t shortOver = r->persistMs / 2u, longOver = 2u * r->persistMs;
    run(100, safe);
    run(100, near);
    run(2000, safe);
    run(shortOver, over);
    run(2000, safe);
    run(longOver, over);
    run(100, safe);
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    const LogData& d = l.d;
    const QString tg = QString::fromUtf8(redlineTag(*r));
    int nearN = 0, overN = 0, overCritical = 0;
    for (const auto& f : d.findings) {
        if (f.category != Category::Limit || !f.title.startsWith(tg)) continue;
        if (f.title.contains(QStringLiteral("came close"))) ++nearN;
        if (f.title.contains(QStringLiteral("crossed"))) {
            ++overN;
            if (f.severity == Severity::Critical) ++overCritical;
        }
    }
    CHECK(nearN == 1);
    CHECK(overN == 2);
    CHECK(overCritical == 1);  // only the long one lasted the persistence
    const viewer::LimitUse* u = nullptr;
    for (const auto& x : d.limitUse)
        if (x.tag == tg) u = &x;
    CHECK(u && u->watched && u->closest < 0);
    CHECK(u && std::fabs(u->overS - (shortOver + longOver) / 1000.0) < 0.005);
    if (nearN != 1 || overN != 2 || overCritical != 1) dump(d);
}

// Found by the AI army full-check (gemini-hydrogen, gemini-flash): episodes
// merged into one finding were added up against "ms in a row".
TEST(two_short_crossings_close_together_are_not_an_abort) {
    const Limits lim = builtInLimits();
    const Redline* r = nullptr;
    for (uint8_t i = 0; i < lim.redlineCount && !r; ++i)
        if (lim.redlines[i].high < kNoLimit && (lim.redlines[i].states & stateBit(State::Mainstage)) &&
            !lim.redlines[i].bypassed && lim.redlines[i].persistMs >= 20)
            r = &lim.redlines[i];
    CHECK(r != nullptr);
    if (!r) return;
    const ChannelSetup& cs = lim.chan[r->channel];
    const float range = cs.max > cs.min ? cs.max - cs.min : kChannels[r->channel].max - kChannels[r->channel].min;
    std::vector<uint8_t> ring(64 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0004u), 0);
    uint32_t tick = 1;
    auto run = [&](uint32_t n, float value) {
        for (uint32_t i = 0; i < n; ++i, ++tick) {
            Telemetry t = quiet(State::Mainstage);
            for (uint8_t c = 0; c < kChannelCount; ++c)
                if (redlineCovers(*r, c)) {
                    t.value[c] = value;
                    t.status[c] = static_cast<uint8_t>(ChannelStatus::Ok);
                }
            CHECK(w.sample(tick * 1000u, tick, t));
            card.drain(w);
        }
    };
    // Two crossings, each 60 % of the persistence, 200 ms apart: together
    // longer than the persistence, but never that long in a row.
    const uint32_t part = r->persistMs * 6u / 10u;
    const float over = r->high + 0.01f * range, safe = r->high - 0.5f * range;
    run(100, safe);
    run(part, over);
    run(200, safe);
    run(part, over);
    run(100, safe);
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    const QString tg = QString::fromUtf8(redlineTag(*r));
    const Finding* f = nullptr;
    int n = 0;
    for (const auto& x : l.d.findings)
        if (x.category == Category::Limit && x.title.startsWith(tg) && x.title.contains(QStringLiteral("crossed"))) {
            f = &x;
            ++n;
        }
    CHECK(n == 1);  // one problem, twice
    CHECK(f && f->count == 2);
    CHECK(f && f->severity == Severity::Warning);
    CHECK(f && f->detail.contains(QStringLiteral("(no abort from this)")));
    CHECK(f && f->detail.contains(QStringLiteral("2 times")));
    if (!f || f->severity != Severity::Warning) dump(l.d);
}

// Seen in a real report (LOG0004): a level shaking around its limit gave a
// "came close" and a "crossed" finding for every swing, 14 rows for one event.
TEST(a_value_shaking_around_a_limit_is_one_problem_not_one_per_swing) {
    const Limits lim = builtInLimits();
    const Redline* r = nullptr;
    for (uint8_t i = 0; i < lim.redlineCount && !r; ++i)
        if (lim.redlines[i].high < kNoLimit && (lim.redlines[i].states & stateBit(State::Mainstage)) &&
            !lim.redlines[i].bypassed && lim.redlines[i].persistMs >= 20)
            r = &lim.redlines[i];
    CHECK(r != nullptr);
    if (!r) return;
    const ChannelSetup& cs = lim.chan[r->channel];
    const float range = cs.max > cs.min ? cs.max - cs.min : kChannels[r->channel].max - kChannels[r->channel].min;
    std::vector<uint8_t> ring(64 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0006u), 0);
    uint32_t tick = 1;
    auto run = [&](uint32_t n, float value) {
        for (uint32_t i = 0; i < n; ++i, ++tick) {
            Telemetry t = quiet(State::Mainstage);
            for (uint8_t c = 0; c < kChannelCount; ++c)
                if (redlineCovers(*r, c)) {
                    t.value[c] = value;
                    t.status[c] = static_cast<uint8_t>(ChannelStatus::Ok);
                }
            CHECK(w.sample(tick * 1000u, tick, t));
            card.drain(w);
        }
    };
    const float near = r->high - 0.01f * range, over = r->high + 0.01f * range, safe = r->high - 0.5f * range;
    // Seven swings: near, then over for a quarter of the persistence; the
    // near time between them does not make the over time "in a row".
    run(100, safe);
    for (int i = 0; i < 7; ++i) {
        run(30, near);
        run(r->persistMs / 4u, over);
    }
    run(30, near);
    run(2000, safe);
    // Then near straight into a crossing twice the persistence: an abort.
    run(50, near);
    run(2u * r->persistMs, over);
    run(100, safe);
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    const QString tg = QString::fromUtf8(redlineTag(*r));
    std::vector<const Finding*> mine;
    for (const auto& x : l.d.findings)
        if (x.category == Category::Limit && x.title.startsWith(tg)) mine.push_back(&x);
    CHECK(mine.size() == 2);
    if (mine.size() != 2) {
        dump(l.d);
        return;
    }
    std::sort(mine.begin(), mine.end(), [](const Finding* a, const Finding* b) { return a->t < b->t; });
    const Finding& shake = *mine[0];
    CHECK(shake.title.contains(QStringLiteral("crossed")));
    CHECK(shake.count == 7);
    CHECK(shake.severity == Severity::Warning);
    CHECK(shake.detail.contains(QStringLiteral("7 times")));
    CHECK(shake.detail.contains(QStringLiteral("(no abort from this)")));
    CHECK(shake.detail.contains(QStringLiteral("Near it")));
    const Finding& trip = *mine[1];
    CHECK(trip.title.contains(QStringLiteral("crossed")));
    CHECK(trip.severity == Severity::Critical);
    CHECK(trip.detail.contains(QStringLiteral("(it did)")));
}

// Seen in the same report: "over it for 99 ms ... (no abort from this)" for
// the crossing that aborted. The PCU checks its limits before it changes
// state and logs the new state, so the sample that trips is logged in
// SHUTDOWN, where this limit is not active.
TEST(the_sample_that_trips_an_abort_counts_though_logged_in_the_next_state) {
    const Limits lim = builtInLimits();
    const Redline* r = nullptr;
    for (uint8_t i = 0; i < lim.redlineCount && !r; ++i)
        if (lim.redlines[i].low > -kNoLimit && (lim.redlines[i].states & stateBit(State::Mainstage)) &&
            !(lim.redlines[i].states & stateBit(State::Shutdown)) && !lim.redlines[i].bypassed && lim.redlines[i].persistMs >= 20)
            r = &lim.redlines[i];
    CHECK(r != nullptr);
    if (!r) return;
    const ChannelSetup& cs = lim.chan[r->channel];
    const float range = cs.max > cs.min ? cs.max - cs.min : kChannels[r->channel].max - kChannels[r->channel].min;
    std::vector<uint8_t> ring(64 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0007u), 0);
    uint32_t tick = 1;
    auto run = [&](uint32_t n, float value, State st) {
        for (uint32_t i = 0; i < n; ++i, ++tick) {
            Telemetry t = quiet(st);
            for (uint8_t c = 0; c < kChannelCount; ++c)
                if (redlineCovers(*r, c)) {
                    t.value[c] = value;
                    t.status[c] = static_cast<uint8_t>(ChannelStatus::Ok);
                }
            CHECK(w.sample(tick * 1000u, tick, t));
            card.drain(w);
        }
    };
    const float over = r->low - 0.01f * range, safe = r->low + 0.5f * range;
    run(100, safe, State::Mainstage);
    run(r->persistMs - 1u, over, State::Mainstage);
    run(1, over, State::Shutdown);  // the PCU's persistMs-th ms over: it aborted
    run(100, safe, State::Shutdown);
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    const QString tg = QString::fromUtf8(redlineTag(*r));
    const Finding* f = nullptr;
    for (const auto& x : l.d.findings)
        if (x.category == Category::Limit && x.title.startsWith(tg) && x.title.contains(QStringLiteral("crossed"))) f = &x;
    CHECK(f && f->severity == Severity::Critical);
    CHECK(f && f->detail.contains(QStringLiteral("(it did)")));
    if (!f || f->severity != Severity::Critical) dump(l.d);
}

// Found by the AI army full-check (gemini-hydrogen): the gap after lost
// records was also blamed on the PCU loop. Each loss was its own finding.
TEST(lost_records_are_one_problem_not_a_late_loop) {
    std::vector<uint8_t> ring(4 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0005u), 0);
    uint32_t tick = 1;
    for (; tick < 200; ++tick) w.sample(tick * 1000u, tick, quiet(State::Mainstage));
    card.drain(w);
    for (; tick < 220; ++tick) {
        CHECK(w.sample(tick * 1000u, tick, quiet(State::Mainstage)));
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    CHECK(l.d.lostRecords == w.droppedRecords());
    CHECK(l.d.missingSamples == 0);
    CHECK(find(l.d, QStringLiteral("PCU loop late")) == nullptr);
    int lost = 0;
    for (const auto& f : l.d.findings)
        if (f.category == Category::Data && f.title.endsWith(QStringLiteral("SD log records lost"))) {
            ++lost;
            CHECK(f.title.startsWith(QString::number(w.droppedRecords()) + QLatin1Char(' ')));
            CHECK(f.count > 1);
            CHECK(f.severity == Severity::Critical);
        }
    CHECK(lost == 1);
    if (lost != 1) dump(l.d);
}

// Found by the AI army full-check (gemini-hydrogen): the abort's reading
// always used the high-side vote, also for a low limit.
TEST(a_low_limit_abort_reads_the_sensor_the_pcu_voted_with) {
    const Limits lim = builtInLimits();
    // Chamber pressure with one backup lost: PT-28 and PT-29-1 apart, PT-28
    // under the MAINSTAGE low limit. With two sensors the PCU votes with the
    // safe side, the lower one for a low limit (with three it takes the middle).
    auto sampleAt = [&](State st, bool aborted) {
        Telemetry t = quiet(st);
        t.value[ch::PT28] = 16.0f;
        t.value[ch::PT29_1] = 19.8f;
        t.status[ch::PT28] = t.status[ch::PT29_1] = static_cast<uint8_t>(ChannelStatus::Ok);
        if (aborted) {
            t.abortReason = AbortReason::Redline;
            t.abortChannel = ch::PT28;
        }
        return t;
    };
    const Telemetry probe = sampleAt(State::Mainstage, false);
    const VoteTolerance tol{lim.cfg.votePct, lim.cfg.voteSpanPct};
    const Reading lo = readVoted(probe.value, probe.status, ch::PT28, false, tol);
    const Reading hi = readVoted(probe.value, probe.status, ch::PT28, true, tol);
    CHECK(lo.valid && hi.valid && lo.value < hi.value);  // the test means something

    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0006u), 0);
    uint32_t tick = 1;
    for (; tick < 60; ++tick) {
        CHECK(w.sample(tick * 1000u, tick, sampleAt(tick < 50 ? State::Mainstage : State::Shutdown, tick >= 50)));
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    CHECK(!l.d.findings.empty() && l.d.findings[0].category == Category::Abort);
    if (l.d.findings.empty()) return;
    const QString& detail = l.d.findings[0].detail;
    CHECK(detail.contains(QStringLiteral(": %1.").arg(fmt::value(ch::PT28, lo.value))));
    CHECK(!detail.contains(QStringLiteral(": %1.").arg(fmt::value(ch::PT28, hi.value))));
    if (!detail.contains(fmt::value(ch::PT28, lo.value))) std::printf("    %s\n", qPrintable(detail));
}

// Found by the AI army full-check (gemini-hydrogen): a console CSV with no
// START row (the link down in that second) said "stopped before ignition".
TEST(a_csv_that_misses_start_still_finds_t0_and_the_burn) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Pad p;
    p.recorder = &rec;
    p.dropStart = true;
    CHECK(p.cmd(Cmd::SetStage, 3) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.fireAndFinish());
    p.run(500);
    p.recorder = nullptr;
    rec.close();
    CHECK(!p.csvFiles.isEmpty());
    if (p.csvFiles.isEmpty()) return;
    LogData d;
    QString error;
    CHECK(d.load(p.csvFiles.back(), nullptr, &error));
    CHECK(d.verdict().startsWith(QStringLiteral("Burn completed")));
    CHECK(std::fabs((d.burnEnd - d.t0) - 3.0) < 0.05);  // T0 to SHUTDOWN = the stage time
    CHECK(d.stageSeconds == 3);
    CHECK(find(d, QStringLiteral("START is not in this file")) != nullptr);
    if (!d.verdict().startsWith(QStringLiteral("Burn completed"))) dump(d);
}

TEST(the_console_csv_tells_the_same_story) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Pad p;
    p.recorder = &rec;
    CHECK(p.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.runUntil(State::Mainstage, 20000));
    p.run(500);
    p.heartbeats = false;
    CHECK(p.runUntil(State::Shutdown, 400));
    p.run(3000);
    p.recorder = nullptr;
    rec.close();

    // The last file opened is the test file: it holds the burn.
    CHECK(!p.csvFiles.isEmpty());
    if (p.csvFiles.isEmpty()) return;
    LogData d;
    QString error;
    CHECK(d.load(p.csvFiles.back(), nullptr, &error));
    CHECK(d.kind == LogData::Kind::ConsoleCsv);
    CHECK(d.size() > 100);
    CHECK(d.aborts.size() == 1);
    if (d.aborts.empty()) return;
    CHECK(d.aborts[0].reason == AbortReason::HeartbeatLost);
    CHECK(d.aborts[0].inState == State::Mainstage);
    CHECK(d.t0 >= 0);
    CHECK(d.limitsText.startsWith(QStringLiteral("built-in values")));
    CHECK(find(d, QStringLiteral("A CSV, not the PCU's SD log")) != nullptr);
    CHECK(d.missingSamples == 0);  // a CSV is 50 Hz: no "late loop" from it
}

// The plots draw one lane per unit: a command in another unit than its sensor
// put the TVC position and its command on two scales (TVC command was "deg",
// ZT-40 "°"), so the plot could not show one following the other.
TEST(every_quick_set_plots_real_series_and_a_command_shares_its_sensor_unit) {
    using namespace viewer;
    CHECK(seriesUnit(kTvc1Cmd) == seriesUnit(ch::ZT40_1));
    CHECK(seriesUnit(kTvc2Cmd) == seriesUnit(ch::ZT40_2));
    CHECK(seriesUnit(kPump1Cmd) == seriesUnit(ch::ST12_1));
    CHECK(seriesUnit(kPump2Cmd) == seriesUnit(ch::ST19_1));
    for (const Preset& p : presets()) {
        CHECK(!p.series.isEmpty() && !p.what.isEmpty() && !p.lookFor.isEmpty());
        for (int s : p.series) CHECK(s >= 0 && s < kSeriesCount);
        if (p.name == QStringLiteral("TVC"))
            for (int s : p.series) CHECK(seriesUnit(s) == seriesUnit(ch::ZT40_1));  // one lane
    }
    for (const XyPreset& x : xyPresets()) {
        CHECK(x.x >= 0 && x.x < kSeriesCount && x.y >= 0 && x.y < kSeriesCount && x.x != x.y);
        CHECK(!x.lookFor.isEmpty());
        if (x.diagonal) CHECK(seriesUnit(x.x) == seriesUnit(x.y));  // y = x needs one scale
    }
}

// The SAFE recording after an aborted test starts with the old reason (the PCU
// keeps it until the next ARM). It used to read "ABORTED in SAFE at 0.000 s".
TEST(a_safe_recording_after_an_abort_is_not_an_abort) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Pad p;
    p.recorder = &rec;
    CHECK(p.toReady());
    CHECK(p.cmd(Cmd::Abort) == AckResult::Ok);
    CHECK(p.toSafe());
    p.run(12000);  // 10 s after SAFE the test file ends, a SAFE file begins
    p.recorder = nullptr;
    rec.close();
    CHECK(p.csvFiles.size() == 3);  // SAFE, the test, SAFE
    if (p.csvFiles.size() != 3) return;
    QString error;
    LogData test, safe;
    CHECK(test.load(p.csvFiles[1], nullptr, &error));
    CHECK(test.aborts.size() == 1 && test.verdict().startsWith(QStringLiteral("ABORTED in")));
    CHECK(safe.load(p.csvFiles[2], nullptr, &error));
    CHECK(safe.aborts.empty());
    CHECK(safe.abortBefore == AbortReason::Operator);
    CHECK(safe.verdict().startsWith(QStringLiteral("No test in this log")));
    CHECK(safe.verdictLevel() == 0);
    if (safe.verdictLevel() != 0) dump(safe);
}

// A log that stops in the middle of a test says so, wherever it stops.
TEST(a_log_cut_in_the_middle_says_where_it_ends) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 1) == AckResult::Ok);
    CHECK(p.runUntil(State::Safe, 1));
    std::vector<std::pair<State, std::vector<uint8_t>>> cuts;
    auto cut = [&](State s) {
        CHECK(p.runUntil(s, 120000));
        p.run(200);
        CHECK(p.seq.state() == s);
        cuts.push_back({s, p.card.bytes});
    };
    p.run(100);
    CHECK(p.cmd(Cmd::Arm) == AckResult::Ok);
    p.run(1000);
    CHECK(p.cmd(Cmd::Pressurize) == AckResult::Ok);
    cut(State::Chilldown);
    CHECK(p.runUntil(State::Ready, 120000));
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    cut(State::Start);
    cut(State::Purge);
    CHECK(p.toSafe());
    p.run(300);
    p.card.close(p.log);
    for (const auto& c : cuts) {
        Loaded l(c.second);
        CHECK(l.ok);
        CHECK(l.d.cutShort() && l.d.endState() == c.first);
        const QString name = QString::fromUtf8(stateName(c.first));
        const Finding* f = find(l.d, QStringLiteral("The file ends in %1").arg(name));
        CHECK(f != nullptr);
        if (f) CHECK(f->severity == (isHot(c.first) ? Severity::Critical : Severity::Warning));
        CHECK(l.d.verdictLevel() >= 1);
        const QString v = l.d.verdict();
        CHECK(v.contains(name) || v.contains(QStringLiteral("the file was cut short")));
        CHECK(!v.contains(QStringLiteral("stopped before ignition")));
        CHECK(v.startsWith(QStringLiteral("Burn completed")) == (c.first == State::Purge));
    }
    Loaded whole(p.card.bytes);
    CHECK(whole.ok && !whole.d.cutShort());
    CHECK(find(whole.d, QStringLiteral("The file ends in")) == nullptr);
    CHECK(whole.d.verdict().startsWith(QStringLiteral("Burn completed")) && !whole.d.verdict().contains(QStringLiteral("ends in")));
}

// The console's recording has what the PCU says about its actuators, too.
TEST(the_console_csv_has_the_actuator_health) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Telemetry t;
    t.state = State::Ready;
    t.actHealth = act::Vesc2Fault;
    t.vescFault[1] = kVescFaultUnknown;
    t.groupWarn = 1u << grp::PT07;
    t.ft14LevelLps = 0.5f;
    QString file;
    for (int i = 0; i < 100; ++i) {
        const auto c = rec.write(1765530000000 + i * 20, i * 0.02, static_cast<quint32>(i * 20), t);
        if (!c.opened.isEmpty()) file = c.opened;
    }
    rec.close();
    LogData d;
    QString error;
    CHECK(d.load(file, nullptr, &error));
    const Finding* f = find(d, QStringLiteral("VESC 2"));
    CHECK(f != nullptr);
    if (f) CHECK(f->title.contains(QString::fromUtf8(vescFaultText(kVescFaultUnknown))));
    CHECK(find(d, QStringLiteral("redundant sensors disagree")) != nullptr);
    CHECK(d.v[viewer::kFt14Level].back() == 0.5f);

    Replay r;
    CHECK(r.load(file, 0, &error));
    Telemetry seen;
    QObject::connect(&r, &Replay::telemetryReceived, &r, [&](const Telemetry& x, quint32) { seen = x; });
    r.seek(1000);
    CHECK(seen.actHealth == act::Vesc2Fault && seen.vescFault[1] == kVescFaultUnknown && seen.groupWarn == t.groupWarn);
}

// Replay of an SD log made with a limits file: the console must show the
// file's limits. A sample does not name them, so it used to show the built-in.
TEST(replay_shows_the_limits_the_log_was_made_with) {
    Limits l = builtInLimits();
    for (uint8_t i = 0; i < l.redlineCount; ++i)
        if (l.redlines[i].channel == ch::PT04) l.redlines[i].high = 4.6f;
    std::vector<char> text(kMaxLimitsFileBytes);
    const size_t n = writeLimits(l, 7, text.data(), text.size());
    Limits file;
    CHECK(n > 0 && parseLimits(text.data(), n, file).ok());
    Pad p;
    p.seq.setLimits(file);
    p.run(3000);
    p.card.close(p.log);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("LOG0001.H1L"));
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(reinterpret_cast<const char*>(p.card.bytes.data()), static_cast<qint64>(p.card.bytes.size()));
    f.close();
    Replay r;
    QString error;
    CHECK(r.load(path, 0, &error));
    LimitView view;
    int builtIn = 0, right = 0;
    QObject::connect(&r, &Replay::limitsReceived, &r, [&](const Limits& x) { view.setFromPcu(x); });
    QObject::connect(&r, &Replay::telemetryReceived, &r, [&](const Telemetry& t, quint32) {
        const Limits* a = view.active(t);
        if (!a) return;  // before the Limits record: not known, no lines
        const Redline* red = LimitView::redlineFor(*a, ch::PT04, State::Ready, t);
        if (red && red->high == 4.6f) ++right;
        else ++builtIn;
    });
    for (qint64 ms = 0; ms <= r.durationMs(); ms += 100) r.seek(ms);
    CHECK(right > 10);
    CHECK(builtIn == 0);
}

// The abort panel names the limit the PCU's vote broke. The first sensor of
// the pair is stuck in between: with its raw value the panel chose "above 30".
TEST(the_abort_panel_names_the_limit_that_was_broken) {
    const Limits l = builtInLimits();
    Telemetry t;
    for (auto& s : t.status) s = 0;
    t.value[ch::ST12_1] = 24.0f;
    t.value[ch::ST12_2] = 15.0f;
    const Redline* r = LimitView::redlineFor(l, ch::ST12_1, State::Mainstage, t);
    CHECK(r && r->low == 22.0f);
    t.value[ch::ST12_1] = 24.0f;
    t.value[ch::ST12_2] = 35.0f;
    r = LimitView::redlineFor(l, ch::ST12_1, State::Mainstage, t);
    CHECK(r && r->high == 30.0f);
}

namespace {
QImage draw(QWidget& w, QSize size) {
    w.resize(size);
    QImage img(size, QImage::Format_RGB32);
    w.render(&img);
    return img;
}
int differing(const QImage& a, const QImage& b) {
    int n = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) n += a.pixel(x, y) != b.pixel(x, y);
    return n;
}
}  // namespace

// LT-06 not fitted or dead: the tank must not look empty ("0 %"), and a dead
// first speed sensor must not stop the drawn pump.
TEST(the_schematic_does_not_draw_dead_sensors_as_zero) {
    Telemetry t;
    for (auto& s : t.status) s = 0;
    t.value[ch::LT06] = 0;
    SchematicWidget w;
    const QSize size(560, 520);
    w.setTelemetry(t);
    const QImage empty = draw(w, size);
    t.status[ch::LT06] = static_cast<uint8_t>(ChannelStatus::NotFitted);
    w.setTelemetry(t);
    CHECK(differing(empty, draw(w, size)) > 20);  // another text than "0 %"

    // PU1: the second sensor alone still shows it turning. Compared with both
    // sensors good, only the value's red outline may differ, not the pump.
    for (auto& s : t.status) s = 0;
    t.value[ch::ST12_1] = t.value[ch::ST12_2] = 20.0f;
    w.setTelemetry(t);
    const QImage turning = draw(w, size);
    t.value[ch::ST12_1] = 0.0f;
    t.status[ch::ST12_1] = static_cast<uint8_t>(ChannelStatus::Stale);
    w.setTelemetry(t);
    const QImage one = draw(w, size);
    t.value[ch::ST12_2] = 0.0f;
    w.setTelemetry(t);
    const QImage stopped = draw(w, size);
    CHECK(differing(turning, one) + 500 < differing(turning, stopped));
}

// One value that is not a number leaves a gap in the line. Qt's own drawing of
// such a line filled a block over the whole plot.
TEST(a_plot_survives_a_value_that_is_no_number) {
    float v[kChannelCount] = {};
    History good, bad;
    for (int i = 0; i < 1000; ++i) {
        v[ch::PT28] = 10.0f + 5.0f * std::sin(static_cast<float>(i) * 0.05f);
        good.add(i * 0.02, v);
        if (i == 500) v[ch::PT28] = std::nanf("");
        bad.add(i * 0.02, v);
    }
    PlotWidget a(QStringLiteral("Pc"), &good), b(QStringLiteral("Pc"), &bad);
    for (PlotWidget* p : {&a, &b}) {
        p->addSeries(ch::PT28, QColor(0x42, 0xa5, 0xf5));
        p->setRange(0, 30);
    }
    const QSize size(420, 220);
    CHECK(differing(draw(a, size), draw(b, size)) < 200);
}

TEST(a_file_that_is_not_a_log_is_refused_with_a_reason) {
    QTemporaryDir dir;
    const QString csv = dir.filePath(QStringLiteral("x.csv"));
    QFile f(csv);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write("a,b,c\n1,2,3\n");
    f.close();
    LogData d;
    QString error;
    CHECK(!d.load(csv, nullptr, &error));
    CHECK(error.contains(QStringLiteral("not a HELIOS 1 recording")));

    const QString bin = dir.filePath(QStringLiteral("x.H1L"));
    QFile g(bin);
    CHECK(g.open(QIODevice::WriteOnly));
    g.write(QByteArray(8192, 'x'));
    g.close();
    error.clear();
    CHECK(!d.load(bin, nullptr, &error));
    CHECK(!error.isEmpty());
}

// Found by the AI army full-check (gemini-hydrogen): in v0.9.18 each lane's
// background was painted over the state bands, so no lane showed its state
// (the report says "Coloured bands: the PCU state").
TEST(a_plot_shows_the_state_behind_its_lines) {
    std::vector<uint8_t> ring(64 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x55AA0008u), 0);
    uint32_t tick = 1;
    for (; tick <= 1000; ++tick) {
        CHECK(w.sample(tick * 1000u, tick, quiet(tick <= 500 ? State::Safe : State::Mainstage)));
        card.drain(w);
    }
    card.close(w);
    Loaded l(card.bytes);
    CHECK(l.ok);
    if (!l.ok) return;

    viewer::TimePlot tp;
    tp.setTraces({{&l.d, ch::PT28, QColor(0x1e, 0x88, 0xe5), 0, {}}});
    tp.setStateLog(&l.d);
    tp.fitAll();
    for (const auto theme : {viewer::TimePlot::Theme::Print, viewer::TimePlot::Theme::Screen}) {
        const QImage img = tp.render(QSize(800, 300), 1, theme).convertToFormat(QImage::Format_RGB32);
        // Two columns of the lane: in SAFE (no band) and in MAINSTAGE (red).
        // The MAINSTAGE one must be redder over most of the lane's height.
        const int xSafe = 70 + (800 - 84) / 4, xMain = 70 + (800 - 84) * 3 / 4;
        int rows = 0, redder = 0;
        for (int y = 60; y < 300 - 50; ++y) {
            const QColor a = img.pixelColor(xSafe, y), b = img.pixelColor(xMain, y);
            ++rows;
            if ((b.red() - b.blue()) - (a.red() - a.blue()) >= 4) ++redder;
        }
        CHECK(redder > rows / 2);
        if (redder <= rows / 2) std::printf("    %d of %d rows show MAINSTAGE\n", redder, rows);
    }
}

int main(int argc, char** argv) {
    // The plot test needs a GUI application; no screen: draw offscreen.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    for (const auto& t : registry()) {
        std::printf("%s\n", t.name);
        const int before = g_failures;
        t.fn();
        if (g_failures != before) std::printf("  -> FAILED\n");
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
