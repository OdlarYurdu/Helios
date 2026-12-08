// Tests for the PCU runtime (link + heartbeat + logging) and the SD log
// format. Same tiny harness as test_main.cpp: prints each test, exits
// non-zero if any check failed.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "../sim/plant.h"
#include "helios/pcu_runtime.h"
#include "helios/sdlog.h"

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

#define TEST(name)                                       \
    static void name();                                  \
    static Register reg_##name(#name, name);             \
    static void name()

constexpr uint32_t kGroundIp = 10u | (0u << 8) | (0u << 16) | (2u << 24);  // 10.0.0.2

// Everything the PCU sent, decoded like the ground station would.
struct GroundSink : PacketSink {
    uint32_t telemetry = 0, events = 0, bad = 0;
    std::vector<Ack> acks;
    std::vector<Event> eventList;
    uint32_t lastIp = 0;
    Telemetry lastTelemetry;
    bool fail = false;

    bool send(const uint8_t* data, size_t len, uint32_t ip) override {
        if (fail) return false;
        lastIp = ip;
        Header h;
        const uint8_t* p = nullptr;
        size_t n = 0;
        if (decodeFrame(data, len, h, p, n) != DecodeError::None) { ++bad; return true; }
        if (h.type == MsgType::Telemetry) {
            if (decodeTelemetry(p, n, lastTelemetry)) ++telemetry; else ++bad;
        } else if (h.type == MsgType::Ack) {
            Ack a;
            if (decodeAck(p, n, a)) acks.push_back(a); else ++bad;
        } else if (h.type == MsgType::Event) {
            Event e;
            if (decodeEvent(p, n, e)) { ++events; eventList.push_back(e); } else ++bad;
        } else {
            ++bad;
        }
        return true;
    }
    bool sawEvent(EventCode c) const {
        for (const auto& e : eventList) if (e.code == c) return true;
        return false;
    }
};

// Drains the log ring into a "card" the way the SD task would.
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
    std::vector<LogRecord> records() const {
        std::vector<LogRecord> out;
        uint32_t session = 0;
        size_t pos = 0;
        LogRecord r;
        while (logNextRecord(bytes.data(), bytes.size(), &pos, session, r, true)) {
            if (r.type == LogType::FileHeader) {
                LogFileHeader h;
                if (logDecodeFileHeader(r, h)) session = h.sessionId;
            }
            out.push_back(r);
        }
        return out;
    }
};

LogFileHeader makeHeader(uint32_t session) {
    LogFileHeader h;
    h.sessionId = session;
    h.unixTime = 1796688000u;
    std::memcpy(h.firmware, "test", 4);
    for (uint8_t i = 0; i < kChannelCount; ++i) std::strncpy(h.tags[i], kChannels[i].tag, kLogTagSize);
    return h;
}

// A Teensy without hardware: plant model + runtime + log, 1 ms per tick,
// with a ground station that sends heartbeats over the real protocol.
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

    Pad() { log.begin(makeHeader(0x1234ABCDu), 0); }

    void deliver(const uint8_t* b, size_t n) { rt.onDatagram(b, n, kGroundIp, ms, ms * 1000u); }

    void heartbeat() {
        uint8_t b[kMaxPacket];
        Header h;
        h.seq = groundSeq++;
        h.timeMs = ms;
        deliver(b, encodeHeartbeat(h, b, sizeof b));
    }
    uint32_t command(Cmd c, uint32_t arg = 0) {
        uint8_t b[kMaxPacket];
        Header h;
        h.seq = groundSeq++;
        h.timeMs = ms;
        deliver(b, encodeCommand(h, Command{c, arg}, b, sizeof b));
        return h.seq;
    }
    // Sends a command and returns the PCU's answer from the Ack.
    AckResult cmd(Cmd c, uint32_t arg = 0) {
        const size_t before = ground.acks.size();
        const uint32_t sent = command(c, arg);
        if (ground.acks.size() != before + 1) return AckResult::Unknown;
        const Ack& a = ground.acks.back();
        CHECK(a.commandSeq == sent);
        CHECK(a.cmd == c);
        return a.result;
    }
    void step() {
        ++ms;
        if (heartbeats && ms % 50 == 0) heartbeat();  // 20 Hz
        plant.read(snap);
        rt.tick(ms, ms * 1000u, snap);
        const float pumps[2] = {seq.pumpCommandKrpm(0), seq.pumpCommandKrpm(1)};
        const float tvc[2] = {seq.tvcCommandDeg(0), seq.tvcCommandDeg(1)};
        plant.step(1, seq.outputs(), pumps, tvc);
        card.drain(log);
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
};

// ------------------------------------------------------------ log format --

TEST(log_round_trip_every_record_type) {
    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0xCAFEF00Du), 5);

    Telemetry t;
    t.state = State::Mainstage;
    t.abortReason = AbortReason::None;
    t.stageSeconds = 10;
    t.tMs = 4321;
    t.outputs = 0x1234;
    t.inputs = 0x03FF;
    t.flags = flag::LinkAlive;
    t.checks = check::kAllForFire;
    t.pumpCmdKrpm[0] = 46.0f;
    t.pumpCmdKrpm[1] = 45.5f;
    t.tvcCmdDeg[0] = 5.0f;
    t.tvcCmdDeg[1] = -5.0f;
    for (uint8_t i = 0; i < kChannelCount; ++i) {
        t.value[i] = 0.25f * i - 3.0f;
        t.status[i] = static_cast<uint8_t>(i % 5);
    }
    CHECK(w.sample(1000, 77, t));
    CHECK(w.event(1001, Event{EventCode::Aborted, ch::PT28, static_cast<uint16_t>(AbortReason::Redline), 1.5f}));
    LogCommand lc;
    lc.seq = 99;
    lc.fromIp = kGroundIp;
    lc.cmd = Command{Cmd::SetStage, 10};
    lc.result = AckResult::Ok;
    CHECK(w.command(1002, lc));
    CHECK(w.text(1003, "SD ok"));
    const int32_t raw[2 * 3] = {1, -2, 3, -8388608, 8388607, 0};
    LogRawAdc ra;
    ra.device = 2;
    ra.channels = 2;
    ra.samples = 3;
    ra.firstIndex = 1000000;
    ra.data = raw;
    CHECK(w.rawAdc(1004, ra));
    LogLink ll;
    ll.rxGood = 10;
    ll.rxBad = 1;
    ll.heartbeats = 9;
    ll.txPackets = 50;
    ll.maxHeartbeatGapMs = 61;
    CHECK(w.link(1005, ll));
    card.close(w);
    CHECK(card.bytes.size() % kLogSector == 0);

    const auto recs = card.records();
    CHECK(recs.size() == 7);
    if (recs.size() != 7) return;

    LogFileHeader h;
    CHECK(logDecodeFileHeader(recs[0], h));
    CHECK(h.sessionId == 0xCAFEF00Du && h.protocolVersion == kProtocolVersion);
    CHECK(std::strncmp(h.tags[ch::PT28], "PT-28", kLogTagSize) == 0 ||
          std::strncmp(h.tags[ch::PT28], kChannels[ch::PT28].tag, kLogTagSize) == 0);
    CHECK(recs[0].tUs == 5);

    uint32_t tick = 0;
    Telemetry back;
    CHECK(logDecodeSample(recs[1], tick, back));
    CHECK(tick == 77 && recs[1].tUs == 1000);
    CHECK(back.state == State::Mainstage && back.tMs == 4321 && back.outputs == 0x1234);
    CHECK(back.checks == check::kAllForFire && back.tvcCmdDeg[1] == -5.0f && back.pumpCmdKrpm[1] == 45.5f);
    bool same = true;
    for (uint8_t i = 0; i < kChannelCount; ++i) same = same && back.value[i] == t.value[i] && back.status[i] == t.status[i];
    CHECK(same);

    Event e;
    CHECK(logDecodeEvent(recs[2], e));
    CHECK(e.code == EventCode::Aborted && e.channel == ch::PT28 && e.value == 1.5f);
    LogCommand c;
    CHECK(logDecodeCommand(recs[3], c));
    CHECK(c.seq == 99 && c.fromIp == kGroundIp && c.cmd.cmd == Cmd::SetStage && c.cmd.arg == 10);
    char msg[16];
    CHECK(logDecodeText(recs[4], msg, sizeof msg));
    CHECK(std::strcmp(msg, "SD ok") == 0);
    LogRawAdc rb;
    int32_t vals[kLogMaxRawWords];
    CHECK(logDecodeRawAdc(recs[5], rb, vals));
    CHECK(rb.device == 2 && rb.samples == 3 && rb.firstIndex == 1000000);
    CHECK(vals[3] == -8388608 && vals[4] == 8388607);
    LogLink lb;
    CHECK(logDecodeLink(recs[6], lb));
    CHECK(lb.rxGood == 10 && lb.maxHeartbeatGapMs == 61);
}

TEST(log_full_ring_drops_and_reports_overrun) {
    std::vector<uint8_t> ring(4 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(42), 0);
    Telemetry t;
    int written = 0, dropped = 0;
    for (int i = 0; i < 20; ++i) {
        if (w.sample(static_cast<uint32_t>(i), static_cast<uint32_t>(i), t)) ++written; else ++dropped;
    }
    CHECK(written >= 3 && dropped > 0);
    CHECK(w.droppedRecords() == static_cast<uint32_t>(dropped));
    CHECK(w.freeBytes() < kLogRecordHeader + 301 + kLogRecordCrc);
    card.drain(w);  // the card catches up
    CHECK(w.sample(100, 100, t));
    card.close(w);

    uint32_t lostSeen = 0, samples = 0;
    for (const auto& r : card.records()) {
        uint32_t lost = 0;
        if (logDecodeOverrun(r, lost)) lostSeen += lost;
        if (r.type == LogType::Sample) ++samples;
    }
    CHECK(lostSeen == static_cast<uint32_t>(dropped));
    CHECK(samples == static_cast<uint32_t>(written) + 1);
}

TEST(log_reader_skips_corrupt_record_and_resyncs) {
    std::vector<uint8_t> ring(32 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(7), 0);
    Telemetry t;
    for (uint32_t i = 0; i < 10; ++i) {
        t.tMs = static_cast<int32_t>(i);
        w.sample(i, i, t);
    }
    card.close(w);
    // Break the 4th sample (header + 3 samples before it).
    const size_t sampleSize = kLogRecordHeader + 301 + kLogRecordCrc;
    const size_t headerSize = kLogRecordHeader + 2 + 1 + 1 + 4 + 4 + 16 + kChannelCount * kLogTagSize + kLogRecordCrc;
    card.bytes[headerSize + 3 * sampleSize + 40] ^= 0x5A;
    std::vector<int32_t> ticks;
    for (const auto& r : card.records()) {
        uint32_t tick = 0;
        Telemetry b;
        if (logDecodeSample(r, tick, b)) ticks.push_back(static_cast<int32_t>(tick));
    }
    CHECK(ticks.size() == 9);
    bool missing3 = true;
    for (int32_t k : ticks) missing3 = missing3 && k != 3;
    CHECK(missing3);
}

TEST(log_reader_rejects_stale_records_from_another_session) {
    std::vector<uint8_t> ring(32 * kLogSector);
    Card old, fresh;
    {
        LogWriter w(ring.data(), ring.size());
        w.begin(makeHeader(1111), 0);
        Telemetry t;
        for (uint32_t i = 0; i < 5; ++i) w.sample(i, i, t);
        old.close(w);
    }
    {
        LogWriter w(ring.data(), ring.size());
        w.begin(makeHeader(2222), 0);
        Telemetry t;
        w.sample(0, 500, t);
        fresh.close(w);
    }
    // A re-used card: the new file's sectors followed by old data that was
    // never overwritten (pre-allocated file after a power cut).
    Card mixed;
    mixed.bytes = fresh.bytes;
    mixed.bytes.insert(mixed.bytes.end(), old.bytes.begin() + kLogSector, old.bytes.end());
    uint32_t samples = 0;
    for (const auto& r : mixed.records()) if (r.type == LogType::Sample) ++samples;
    CHECK(samples == 1);
}

TEST(log_reader_waits_for_a_cut_record) {
    std::vector<uint8_t> ring(8 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(9), 0);
    w.text(1, "hello");
    card.close(w);
    LogRecord r;
    size_t pos = 0;
    CHECK(logNextRecord(card.bytes.data(), card.bytes.size(), &pos, 0, r));  // header
    const size_t textStart = pos;
    // Only half of the text record is "read from disk" so far.
    size_t p2 = textStart;
    CHECK(!logNextRecord(card.bytes.data(), textStart + 8, &p2, 9, r));
    CHECK(p2 == textStart);
    CHECK(logNextRecord(card.bytes.data(), card.bytes.size(), &p2, 9, r));
    CHECK(r.type == LogType::Text);
}

// --------------------------------------------------------------- runtime --

TEST(no_telemetry_before_the_ground_station_is_heard) {
    Pad p;
    p.heartbeats = false;
    p.run(200);
    CHECK(p.ground.telemetry == 0);
    p.heartbeat();
    p.run(100);
    CHECK(p.ground.telemetry == 5);  // 50 Hz
    CHECK(p.ground.lastIp == kGroundIp);
    CHECK(p.ground.lastTelemetry.flags & flag::LinkAlive);
    CHECK(!(p.ground.lastTelemetry.flags & flag::SimMode));
}

TEST(bad_packets_are_dropped_without_answer) {
    Pad p;
    p.run(100);
    uint8_t b[kMaxPacket];
    Header h;
    h.seq = 5;
    const size_t n = encodeCommand(h, Command{Cmd::Arm, 0}, b, sizeof b);
    b[n - 1] ^= 0xFF;  // CRC broken
    const size_t acks = p.ground.acks.size();
    const uint32_t bad = p.rt.linkStats().rxBad;
    p.deliver(b, n);
    CHECK(p.ground.acks.size() == acks);
    CHECK(p.rt.linkStats().rxBad == bad + 1);
    CHECK(p.seq.state() == State::Safe);
    // A PCU-to-ground packet type sent to the PCU is ignored too.
    Telemetry t;
    const size_t m = encodeTelemetry(h, t, b, sizeof b);
    p.deliver(b, m);
    CHECK(p.rt.linkStats().rxBad == bad + 2);
    CHECK(p.ground.acks.size() == acks);
}

TEST(arm_needs_heartbeat_through_the_link) {
    Pad p;
    p.heartbeats = false;
    p.run(100);
    // A command alone sets the reply address but is not a heartbeat.
    CHECK(p.cmd(Cmd::Arm) == AckResult::Interlock);
    CHECK(p.seq.state() == State::Safe);
    p.heartbeats = true;
    p.run(100);
    CHECK(p.cmd(Cmd::Arm) == AckResult::Ok);
    CHECK(p.seq.state() == State::Armed);
}

TEST(heartbeat_gap_under_timeout_does_not_abort) {
    Pad p;
    CHECK(p.toReady());
    p.heartbeat();
    p.heartbeats = false;
    p.run(250);  // exactly at the timeout: still alive
    CHECK(p.seq.state() == State::Ready);
    p.heartbeat();
    p.heartbeats = true;
    p.run(1000);
    CHECK(p.seq.state() == State::Ready);
    CHECK(p.seq.abortReason() == AbortReason::None);
}

TEST(heartbeat_loss_when_ready_aborts_cold) {
    Pad p;
    CHECK(p.toReady());
    const uint32_t lastHb = p.ms - p.ms % 50;
    p.heartbeats = false;
    p.runUntil(State::Safing, 400);
    CHECK(p.seq.state() == State::Safing);
    CHECK(p.seq.abortReason() == AbortReason::HeartbeatLost);
    CHECK(p.ms - lastHb == p.seq.config().heartbeatTimeoutMs + 1);
    CHECK(p.ground.sawEvent(EventCode::Aborted));
}

TEST(heartbeat_loss_in_mainstage_hot_abort_is_logged) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.runUntil(State::Mainstage, 20000));
    p.run(500);
    p.heartbeats = false;
    CHECK(p.runUntil(State::Shutdown, 400));
    CHECK(p.seq.abortReason() == AbortReason::HeartbeatLost);
    p.run(8000);
    p.card.close(p.log);

    // The SD log holds the whole story at 1 kHz while not SAFE.
    bool loggedAbort = false, loggedFire = false;
    uint32_t mainstageSamples = 0, prevTick = 0, gaps = 0;
    for (const auto& r : p.card.records()) {
        Event e;
        LogCommand c;
        uint32_t tick = 0;
        Telemetry t;
        if (logDecodeEvent(r, e) && e.code == EventCode::Aborted &&
            e.arg == static_cast<uint16_t>(AbortReason::HeartbeatLost)) loggedAbort = true;
        if (logDecodeCommand(r, c) && c.cmd.cmd == Cmd::Fire && c.result == AckResult::Ok) loggedFire = true;
        if (logDecodeSample(r, tick, t) && t.state == State::Mainstage) {
            if (mainstageSamples > 0 && tick != prevTick + 1) ++gaps;
            prevTick = tick;
            ++mainstageSamples;
        }
    }
    CHECK(loggedAbort);
    CHECK(loggedFire);
    CHECK(mainstageSamples >= 500);
    CHECK(gaps == 0);
    CHECK(p.log.droppedRecords() == 0);
}

TEST(safe_logging_is_decimated_hot_logging_is_full_rate) {
    Pad p;
    p.run(1000);
    p.card.close(p.log);
    uint32_t safeSamples = 0;
    for (const auto& r : p.card.records()) if (r.type == LogType::Sample) ++safeSamples;
    CHECK(safeSamples == 50);  // 50 Hz while SAFE

    Pad q;
    q.run(100);
    CHECK(q.cmd(Cmd::Arm) == AckResult::Ok);
    q.card.bytes.clear();
    q.run(1000);
    q.card.close(q.log);
    uint32_t armedSamples = 0;
    for (const auto& r : q.card.records()) if (r.type == LogType::Sample) ++armedSamples;
    // The cleared card lost the file header, so look for samples directly.
    LogRecord r;
    size_t pos = 0;
    while (logNextRecord(q.card.bytes.data(), q.card.bytes.size(), &pos, 0x1234ABCDu, r, true))
        if (r.type == LogType::Sample) ++armedSamples;
    CHECK(armedSamples == 1000);
}

TEST(send_failures_are_counted_not_fatal) {
    Pad p;
    p.run(100);
    p.ground.fail = true;
    p.run(100);
    CHECK(p.rt.linkStats().txFailed >= 5);
    CHECK(p.seq.state() == State::Safe);
}

}  // namespace

int main() {
    for (const auto& t : registry()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "  ok  " : "  FAIL", t.name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
