// Tests for the PCU runtime (link + heartbeat + logging) and the SD log
// format. Same tiny harness as test_main.cpp: prints each test, exits
// non-zero if any check failed.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "fuzz_targets.h"
#include "plant/plant.h"
#include "helios/crc32.h"
#include "helios/io.h"
#include "helios/pcu_runtime.h"
#include "helios/sdlog.h"
#include "time_shift.h"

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
constexpr uint32_t kSecondIp = 10u | (0u << 8) | (0u << 16) | (3u << 24);  // 10.0.0.3: a second laptop

// Everything the PCU sent, decoded like the ground station would.
struct GroundSink : PacketSink {
    uint32_t telemetry = 0, events = 0, bad = 0;
    std::vector<Ack> acks;
    std::vector<uint32_t> ackIps;  // where each ack went
    std::vector<Event> eventList;
    uint32_t lastIp = 0;
    uint32_t lastTelemetryIp = 0;
    CommandTokenTracker tokens;  // the PCU's command token, as the console keeps it
    Telemetry lastTelemetry;
    bool fail = false;
    uint32_t limitsPages = 0;
    uint32_t limitsSets = 0;  // complete sets put together
    LimitsAssembler assembler;
    Limits lastLimits;

    bool send(const uint8_t* data, size_t len, uint32_t ip) override {
        if (fail) return false;
        lastIp = ip;
        Header h;
        const uint8_t* p = nullptr;
        size_t n = 0;
        if (decodeFrame(data, len, h, p, n) != DecodeError::None) { ++bad; return true; }
        if (h.type == MsgType::Telemetry) {
            if (decodeTelemetry(p, n, lastTelemetry)) {
                ++telemetry;
                lastTelemetryIp = ip;
                tokens.take(lastTelemetry.cmdToken, h.seq);
            } else {
                ++bad;
            }
        } else if (h.type == MsgType::Ack) {
            Ack a;
            if (decodeAck(p, n, a)) {
                acks.push_back(a);
                ackIps.push_back(ip);
                tokens.takeAck(a, h.seq, true);  // every ack answers this console's command
            } else {
                ++bad;
            }
        } else if (h.type == MsgType::Event) {
            Event e;
            if (decodeEvent(p, n, e)) { ++events; eventList.push_back(e); } else ++bad;
        } else if (h.type == MsgType::Limits) {
            LimitsPage lp;
            if (!decodeLimitsPage(p, n, lp)) { ++bad; return true; }
            ++limitsPages;
            if (len > kMaxPacket) ++bad;
            if (assembler.add(lp)) {
                ++limitsSets;
                lastLimits = assembler.limits();
                assembler.reset();
            }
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
    // tags[] starts zeroed; a tag as long as the field needs no terminator.
    for (uint8_t i = 0; i < kChannelCount; ++i)
        std::memcpy(h.tags[i], kChannels[i].tag, std::min(std::strlen(kChannels[i].tag), sizeof h.tags[i]));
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
    uint32_t start = 0;  // clock at power-on (time-shift tests start near a wrap)
    uint32_t groundSeq = 1;
    bool heartbeats = true;
    uint32_t secondIp = 0;  // non-zero: a second laptop at this address sends heartbeats too

    explicit Pad(uint32_t startMs = 0) : ms(startMs), start(startMs) {
        log.begin(makeHeader(0x1234ABCDu), startMs);
        rt.setSdOk(true);  // a card that takes the log, as the firmware reports every tick
    }

    // The token a console would send: from the PCU's latest packet (before the
    // first one, as a console that has just seen it).
    uint32_t token() const { return ground.tokens.have ? ground.tokens.token : rt.commandToken(); }
    void deliver(const uint8_t* b, size_t n, uint32_t ip = kGroundIp) { rt.onDatagram(b, n, ip, ms, ms * 1000u); }

    void heartbeat(uint32_t ip = kGroundIp) {
        uint8_t b[kMaxPacket];
        Header h;
        h.seq = groundSeq++;
        h.timeMs = ms;
        deliver(b, encodeHeartbeat(h, b, sizeof b), ip);
    }
    uint32_t command(Cmd c, uint32_t arg = 0, uint32_t ip = kGroundIp) {
        uint8_t b[kMaxPacket];
        Header h;
        h.seq = groundSeq++;
        h.timeMs = ms;
        deliver(b, encodeCommand(h, Command{c, arg, token()}, b, sizeof b), ip);
        return h.seq;
    }
    // Sends a command and returns the PCU's answer from the Ack.
    AckResult cmd(Cmd c, uint32_t arg = 0, uint32_t ip = kGroundIp) {
        const size_t before = ground.acks.size();
        const uint32_t sent = command(c, arg, ip);
        if (ground.acks.size() != before + 1) return AckResult::Unknown;
        const Ack& a = ground.acks.back();
        CHECK(a.commandSeq == sent);
        CHECK(a.cmd == c);
        return a.result;
    }
    void step() {
        ++ms;
        if (heartbeats && (ms - start) % 50 == 0) heartbeat();  // 20 Hz
        if (secondIp != 0 && (ms - start) % 50 == 25) heartbeat(secondIp);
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
    t.pumpCmdKrpm[0] = 26.0f;
    t.pumpCmdKrpm[1] = 45.5f;
    t.tvcCmdDeg[0] = 5.0f;
    t.tvcCmdDeg[1] = -5.0f;
    t.groupWarn = (1u << grp::PT20) | (1u << grp::PC);
    t.ft14LevelLps = 0.51f;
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
    CHECK(back.groupWarn == t.groupWarn && back.ft14LevelLps == 0.51f);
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

// Sample payload: 49 bytes of state and commands, then 5 per channel.
constexpr size_t kSamplePayload = 49 + kChannelCount * 5;

TEST(log_full_ring_drops_and_reports_overrun) {
    std::vector<uint8_t> ring(8 * kLogSector);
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
    CHECK(w.freeBytes() < kLogRecordHeader + kSamplePayload + kLogRecordCrc);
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
    const size_t sampleSize = kLogRecordHeader + kSamplePayload + kLogRecordCrc;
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
    CHECK(!(p.ground.lastTelemetry.flags & 1u));  // bit 0 (old SIM) stays 0
}

// The console tells a PCU restart from a link drop by the PCU's time since
// boot in the packet header going back. The 2^32 ms wrap and a packet the
// network delayed a little must not look like a restart.
TEST(sender_restart_is_told_from_the_wrap_and_reordering) {
    CHECK(senderRestarted(300000, 1500));          // 5 min up, then a restart: 1.5 s since boot
    CHECK(senderRestarted(4000, 900));             // up 4 s, restarted, back after 0.9 s
    CHECK(!senderRestarted(1500, 1520));           // time goes on
    CHECK(!senderRestarted(1520, 1500));           // 20 ms reordered packet
    CHECK(!senderRestarted(5000, 5000 - kRestartBackMs));  // exactly the tolerance
    CHECK(!senderRestarted(0xFFFFFF00u, 0x100u));  // the 49.7-day wrap of millis()
    CHECK(!senderRestarted(0u - 10u, 30u));        // wrap with a reordered packet
    CHECK(!senderRestarted(0x100u, 0xFFFFFF00u));  // a packet 0.5 s late, from before the wrap
    CHECK(senderRestarted(0x800u, 0xFFFFF000u));   // 6 s back across the wrap: a restart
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

// The firmware reports the SD log every tick through PcuRuntime::setSdOk:
// a runtime that was never told has no log; ARM is refused over the link
// with NoLog and the telemetry shows it; a log lost in READY is a cold abort
// the console sees.
TEST(sd_log_state_reaches_the_sequencer_and_the_console) {
    Sequencer seq;
    GroundSink g;
    PcuRuntime rt{seq, g, nullptr};
    CHECK(!seq.sdLogOk());  // nothing reported yet: no log

    Pad p;
    p.rt.setSdOk(false);
    p.run(100);
    CHECK(!(p.ground.lastTelemetry.flags & flag::SdOk));
    CHECK(!(p.ground.lastTelemetry.checks & check::SdLog));
    CHECK(p.cmd(Cmd::Arm) == AckResult::NoLog);
    CHECK(p.seq.state() == State::Safe);

    p.rt.setSdOk(true);
    CHECK(p.toReady());
    p.rt.setSdOk(false);
    p.run(30);  // the next telemetry packet (50 Hz)
    CHECK(p.seq.state() == State::Safing);
    CHECK(p.ground.lastTelemetry.abortReason == AbortReason::SdLogLost);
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

// The network may deliver one datagram twice: the PCU answers the copy with
// the first answer and does not run the command again. A new sequence number,
// The same bytes 2 s later are a new datagram with an old token: refused
// (old_command_played_back_later_is_refused). ABORT always runs.
TEST(repeated_command_datagram_runs_once) {
    Pad p;
    p.run(200);
    uint8_t b[kMaxPacket];
    Header h;
    h.seq = p.groundSeq++;
    h.timeMs = p.ms;
    const size_t n = encodeCommand(h, Command{Cmd::SetStage, 5, p.token()}, b, sizeof b);
    p.deliver(b, n);
    p.deliver(b, n);  // the copy
    CHECK(p.ground.acks.size() == 2);
    CHECK(p.ground.acks[0].result == AckResult::Ok && p.ground.acks[1].result == AckResult::Ok);
    CHECK(p.ground.acks[1].commandSeq == h.seq);
    CHECK(p.rt.duplicateCommands() == 1);
    // ARM, then its copy: the copy is answered Ok (not WrongState), not run.
    h.seq = p.groundSeq++;
    const size_t na = encodeCommand(h, Command{Cmd::Arm, 0, p.token()}, b, sizeof b);
    p.deliver(b, na);
    CHECK(p.seq.state() == State::Armed);
    p.run(5);
    p.deliver(b, na);
    CHECK(p.ground.acks.back().result == AckResult::Ok && p.rt.duplicateCommands() == 2);
    // The same bytes after the 2 s window: not a network copy, and its token
    // is old (ARM ran since): refused as stale, not run.
    p.run(PcuRuntime::kDuplicateWindowMs + 1);
    p.deliver(b, na);
    CHECK(p.ground.acks.back().result == AckResult::StaleToken && p.rt.duplicateCommands() == 2);
    CHECK(p.seq.state() == State::Armed);
    // ABORT is never held back, copy or not.
    h.seq = p.groundSeq++;
    const size_t nb = encodeCommand(h, Command{Cmd::Abort, 0}, b, sizeof b);
    p.deliver(b, nb);
    p.deliver(b, nb);
    CHECK(p.rt.duplicateCommands() == 2);
    CHECK(p.seq.state() == State::Safing);
}

// ------------------------------------------------------- replay guard --

// A command datagram played back later (a capture, a tool, a stuck buffer)
// carries an old token: refused, not run. Up to protocol v11 the simulator
// campaign's replay run had an old FIRE accepted 90 s later in READY.
TEST(old_command_played_back_later_is_refused) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(p.toReady());
    uint8_t fire[kMaxPacket];
    Header h;
    h.seq = p.groundSeq++;
    h.timeMs = p.ms;
    const size_t nf = encodeCommand(h, Command{Cmd::Fire, 0, p.token()}, fire, sizeof fire);
    p.deliver(fire, nf);
    CHECK(p.ground.acks.back().result == AckResult::Ok);
    CHECK(p.seq.state() == State::Terminal);
    CHECK(p.cmd(Cmd::Hold) == AckResult::Ok);
    CHECK(p.seq.state() == State::Ready);
    p.run(PcuRuntime::kDuplicateWindowMs + 1000);
    p.deliver(fire, nf);  // the same bytes, 3 s later
    CHECK(p.ground.acks.back().result == AckResult::StaleToken);
    CHECK(p.ground.acks.back().token == p.rt.commandToken());  // the ack says what is current
    p.run(200);
    CHECK(p.seq.state() == State::Ready);
    CHECK(p.rt.staleCommands() == 1);
    // The console's own FIRE, with the token it has now, runs.
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.seq.state() == State::Terminal);
    CHECK(p.cmd(Cmd::Abort) == AckResult::Ok);
    p.card.close(p.log);
    uint32_t staleLogged = 0;
    for (const auto& r : p.card.records()) {
        LogCommand c;
        if (logDecodeCommand(r, c) && c.cmd.cmd == Cmd::Fire && c.result == AckResult::StaleToken) ++staleLogged;
    }
    CHECK(staleLogged == 1);
}

// Commands that only make the stand safer run with any token; those that
// start something need the current one, also across a PCU restart.
TEST(token_needed_to_start_not_to_stop) {
    Pad p;
    p.run(100);
    uint8_t b[kMaxPacket];
    Header h;
    auto send = [&](Command c) {
        h.seq = p.groundSeq++;
        h.timeMs = p.ms;
        p.deliver(b, encodeCommand(h, c, b, sizeof b));
        return p.ground.acks.back().result;
    };
    const uint32_t wrong = p.token() ^ 0x5A5A5A5Au;
    CHECK(send(Command{Cmd::SetOutput, (5u << 1) | 1u, wrong}) == AckResult::StaleToken);  // ON
    CHECK(send(Command{Cmd::SetOutput, 5u << 1, wrong}) == AckResult::Ok);                 // OFF
    CHECK(send(Command{Cmd::SetStage, 3, wrong}) == AckResult::StaleToken);
    CHECK(send(Command{Cmd::Arm, 0, wrong}) == AckResult::StaleToken);
    CHECK(p.seq.state() == State::Safe);
    CHECK(send(Command{Cmd::Arm, 0, p.token()}) == AckResult::Ok);
    CHECK(send(Command{Cmd::Safe, 0, wrong}) == AckResult::Ok);  // disarm
    CHECK(send(Command{Cmd::Abort, 0, wrong}) == AckResult::Ok);
    // A new boot, a new seed: a token from before the restart does not match.
    const uint32_t before = p.token();
    Pad q;
    q.rt.seedCommandToken(0x0C0FFEE1u);
    q.run(100);
    CHECK(q.token() != before);
    h.seq = q.groundSeq++;
    q.deliver(b, encodeCommand(h, Command{Cmd::Arm, 0, before}, b, sizeof b));
    CHECK(q.ground.acks.back().result == AckResult::StaleToken);
    CHECK(q.cmd(Cmd::Arm) == AckResult::Ok);
}

// The PCU restarts in its first seconds: its clock goes back less than
// kRestartBackMs, so the console sees no restart, but the packet count starts
// at 0 again. Up to v0.10.0 the console kept the old token until the new
// count passed the old one (seconds of "old command, press again").
TEST(token_follows_a_pcu_restart_the_console_did_not_see) {
    Pad a;
    a.run(2000);
    CHECK(a.ground.tokens.seq > kTokenReorderWindow);
    Pad b(1200);  // the same PCU after the restart: new seed, count from 0
    b.rt.seedCommandToken(0x0BADF00Du);
    CHECK(!senderRestarted(a.ms, b.ms));  // invisible from the clock
    b.ground.tokens = a.ground.tokens;    // the same console
    b.run(100);
    CHECK(b.ground.tokens.token == b.rt.commandToken());
    CHECK(b.cmd(Cmd::SetStage, 5) == AckResult::Ok);
    // A packet a few behind the newest (reordered) keeps the newer token.
    CommandTokenTracker t;
    t.take(1, 100);
    t.take(2, 98);
    CHECK(t.token == 1);
    t.take(3, 101);
    CHECK(t.token == 3);
    t.take(4, 3);  // far behind: a new boot
    CHECK(t.token == 4);
    t.take(5, 0xFFFFFFF0u);  // just before the 2^32 wrap of the new count: behind
    CHECK(t.token == 4);
}

// The PCU restarts in its first second, after 64 packets or fewer: the new
// boot's first packets look like reordered ones and are passed over, and the
// console still has the old token. The PCU's StaleToken answer to the
// console's own command carries its token now; the console takes it, so one
// press is refused and the next goes through. Up to the v0.10.1 full check
// the answer was passed over too, until the new count passed the old one.
TEST(token_follows_an_early_pcu_restart_after_one_refusal) {
    Pad a;
    a.run(300);
    CHECK(a.ground.tokens.have);
    CHECK(a.ground.tokens.seq > 3 && a.ground.tokens.seq <= kTokenReorderWindow);
    Pad b(200);  // the same PCU after the restart: new seed, count from 0
    b.rt.seedCommandToken(0x0BADF00Du);
    CHECK(!senderRestarted(a.ms, b.ms));  // invisible from the clock
    b.ground.tokens = a.ground.tokens;    // the same console
    b.run(40);
    CHECK(b.ground.tokens.token != b.rt.commandToken());
    CHECK(b.cmd(Cmd::SetStage, 5) == AckResult::StaleToken);
    CHECK(b.ground.tokens.token == b.rt.commandToken());
    CHECK(b.cmd(Cmd::SetStage, 5) == AckResult::Ok);
}

// CommandTokenTracker at its edges.
TEST(token_tracker_edges) {
    CommandTokenTracker t;
    t.take(1, 100);
    t.take(2, 100 - kTokenReorderWindow);  // 64 behind: reordered, passed over
    CHECK(t.token == 1);
    t.take(3, 100 - kTokenReorderWindow - 1);  // 65 behind: a new boot
    CHECK(t.token == 3 && t.seq == 35);
    CommandTokenTracker w;
    w.take(4, 0xFFFFFFFEu);
    w.take(5, 1);  // newer, across the 2^32 wrap
    CHECK(w.token == 5 && w.seq == 1);
    t.forget();  // a restart seen from the clock: the next packet counts, whatever its seq
    t.take(6, 0xFFFFFFF0u);
    CHECK(t.have && t.token == 6);
    // Acks: a StaleToken answer to this console's own command is the token now.
    CommandTokenTracker k;
    k.take(1, 40);
    Ack ack;
    ack.result = AckResult::Ok;
    ack.token = 7;
    k.takeAck(ack, 3, true);  // an Ok answer 37 behind: reordered, passed over
    CHECK(k.token == 1);
    ack.result = AckResult::StaleToken;
    k.takeAck(ack, 3, false);  // not an answer this console waits for
    CHECK(k.token == 1);
    k.takeAck(ack, 3, true);
    CHECK(k.token == 7 && k.seq == 3);
    ack.token = 8;
    k.takeAck(ack, 4, true);  // newer: taken as any packet
    CHECK(k.token == 8);
}

// ------------------------------------------------- second console lock --

// Two laptops on the stand network, both sending heartbeats. The one whose ARM
// was accepted owns the test until SAFING: the other laptop's heartbeats do
// not keep the link alive, so a frozen owner still makes the PCU abort.
// (Up to protocol v10 any heartbeat counted and the PCU burned on.)
TEST(second_console_heartbeats_do_not_keep_the_test_alive) {
    Pad p;
    p.secondIp = kSecondIp;  // the backup laptop sends heartbeats all along
    CHECK(p.cmd(Cmd::SetStage, 10) == AckResult::Ok);
    CHECK(p.toReady());
    CHECK(p.cmd(Cmd::Fire) == AckResult::Ok);
    CHECK(p.runUntil(State::Mainstage, 20000));
    p.run(500);
    const uint32_t lastHb = p.ms - p.ms % 50;
    p.heartbeats = false;  // the owner freezes
    CHECK(p.runUntil(State::Shutdown, 400));
    CHECK(p.seq.abortReason() == AbortReason::HeartbeatLost);
    CHECK(p.ms - lastHb == p.seq.config().heartbeatTimeoutMs + 1);
    CHECK(p.rt.foreignPackets() > 0);
    CHECK(p.rt.groundIp() == kGroundIp);  // telemetry still went to the owner
}

// While locked a second console's commands are refused with NotOwner (the ack
// goes back to it, telemetry stays with the owner) and its ABORT runs. In
// SAFING the lock is off: the backup laptop takes over and sends SAFE, and the
// next ARM makes it the owner.
TEST(second_console_is_refused_its_abort_runs_it_takes_over_after_safing) {
    Pad p;
    CHECK(p.cmd(Cmd::SetStage, 10, kSecondIp) == AckResult::Ok);  // SAFE: anyone
    CHECK(p.toReady());                                           // the main laptop ARMs
    p.heartbeat(kSecondIp);
    p.run(30);
    CHECK(p.rt.groundIp() == kGroundIp);
    CHECK(p.ground.lastTelemetryIp == kGroundIp);
    CHECK(p.cmd(Cmd::Fire, 0, kSecondIp) == AckResult::NotOwner);
    CHECK(p.ground.ackIps.back() == kSecondIp);
    CHECK(p.cmd(Cmd::Safe, 0, kSecondIp) == AckResult::NotOwner);
    CHECK(p.cmd(Cmd::Fire, 0, kSecondIp) == AckResult::NotOwner);  // not taken as a repeat
    p.run(100);
    CHECK(p.seq.state() == State::Ready);
    CHECK(p.ground.lastTelemetryIp == kGroundIp);
    CHECK(p.rt.duplicateCommands() == 0);

    // ABORT from any console.
    CHECK(p.cmd(Cmd::Abort, 0, kSecondIp) == AckResult::Ok);
    CHECK(p.ground.ackIps.back() == kSecondIp);
    CHECK(p.seq.state() == State::Safing);

    // SAFING: the main laptop is gone, the backup takes over.
    p.heartbeats = false;
    p.secondIp = kSecondIp;
    p.run(100);
    CHECK(p.rt.groundIp() == kSecondIp);
    CHECK(p.ground.lastTelemetryIp == kSecondIp);
    AckResult safe = AckResult::Unknown;
    for (int i = 0; i < 100 && safe != AckResult::Ok; ++i) {  // contactors open first
        safe = p.cmd(Cmd::Safe, 0, kSecondIp);
        p.run(100);
    }
    CHECK(safe == AckResult::Ok);
    CHECK(p.seq.state() == State::Safe);

    // The next ARM makes the backup laptop the owner; the first one is now the stranger.
    p.run(100);
    CHECK(p.cmd(Cmd::Arm, 0, kSecondIp) == AckResult::Ok);
    CHECK(p.cmd(Cmd::Pressurize) == AckResult::NotOwner);
    CHECK(p.ground.ackIps.back() == kGroundIp);
    p.card.close(p.log);

    // The log names the stranger once per lock, and keeps its refused commands.
    uint32_t notes = 0, refusedFire = 0;
    for (const auto& r : p.card.records()) {
        char text[256];
        LogCommand c;
        if (logDecodeText(r, text, sizeof text) && std::strstr(text, "is not the console that ARMED") != nullptr) ++notes;
        if (logDecodeCommand(r, c) && c.cmd.cmd == Cmd::Fire && c.result == AckResult::NotOwner && c.fromIp == kSecondIp)
            ++refusedFire;
    }
    CHECK(notes == 2);  // 10.0.0.3 in the first lock, 10.0.0.2 in the second
    CHECK(refusedFire == 2);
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

// ------------------------------------------------- clock wraps (time shift) --

// A whole run as the console drives it: SET STAGE, ARM, PRESSURIZE, FIRE, the
// burn, safing; optionally the heartbeat stops 500 ms into mainstage. One row
// per millisecond: everything the stand and the console see, without the clock.
struct RunTrace {
    timeshift::Trace rows;
    size_t fireRow = 0;
    size_t mainstageRow = 0;
};

RunTrace wholeRun(uint32_t startMs, bool loseHeartbeat) {
    Pad p(startMs);
    RunTrace t;
    auto record = [&] {
        t.rows.push_back(timeshift::row(
            "st %d out %04x pump %.3f %.3f tvc %.3f %.3f abort %d checks %08lx acks %zu tm %lu ev %lu log %zu drop %lu",
            static_cast<int>(p.seq.state()), static_cast<unsigned>(p.seq.outputs()), p.seq.pumpCommandKrpm(0),
            p.seq.pumpCommandKrpm(1), p.seq.tvcCommandDeg(0), p.seq.tvcCommandDeg(1),
            static_cast<int>(p.seq.abortReason()), static_cast<unsigned long>(p.seq.checks()), p.ground.acks.size(),
            static_cast<unsigned long>(p.ground.telemetry), static_cast<unsigned long>(p.ground.events),
            p.card.bytes.size(), static_cast<unsigned long>(p.log.droppedRecords())));
    };
    auto run = [&](uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            p.step();
            record();
        }
    };
    auto until = [&](State s, uint32_t maxMs) {
        for (uint32_t i = 0; i < maxMs && p.seq.state() != s; ++i) {
            p.step();
            record();
        }
    };
    auto cmd = [&](Cmd c, uint32_t arg = 0) {
        t.rows.push_back(timeshift::row("cmd %d -> %d", static_cast<int>(c), static_cast<int>(p.cmd(c, arg))));
    };
    run(100);
    cmd(Cmd::SetStage, 10);
    cmd(Cmd::Arm);
    run(1000);
    cmd(Cmd::Pressurize);
    until(State::Ready, 120000);
    t.fireRow = t.rows.size();
    cmd(Cmd::Fire);
    until(State::Mainstage, 20000);
    t.mainstageRow = t.rows.size();
    run(500);
    if (loseHeartbeat) p.heartbeats = false;
    until(State::Safing, 40000);
    run(3000);
    return t;
}

void checkSameAcrossWraps(bool loseHeartbeat) {
    const RunTrace base = wholeRun(0, loseHeartbeat);
    CHECK(base.mainstageRow > base.fireRow && base.fireRow > 1000);
    // Wraps in the pre-charge, the countdown, mainstage, and (heartbeat lost) inside the
    // 250 ms heartbeat time-out; the µs clock (link time stamps) in mainstage.
    const uint32_t starts[] = {
        timeshift::msWrapAfter(300),  // ARMED: pre-charge
        timeshift::msWrapAfter(static_cast<uint32_t>(base.fireRow) + 50),
        timeshift::msWrapAfter(static_cast<uint32_t>(base.mainstageRow) + 200),
        timeshift::msWrapAfter(static_cast<uint32_t>(base.mainstageRow) + 600),
        timeshift::usWrapAfter(static_cast<uint32_t>(base.mainstageRow) + 200),
    };
    for (uint32_t s : starts) {
        const std::string diff = timeshift::firstDifference(base.rows, wholeRun(s, loseHeartbeat).rows, s);
        if (!diff.empty()) std::printf("    start %lu: %s\n", static_cast<unsigned long>(s), diff.c_str());
        CHECK(diff.empty());
    }
}

TEST(whole_run_is_the_same_across_the_clock_wraps) { checkSameAcrossWraps(false); }
TEST(heartbeat_loss_is_the_same_across_the_clock_wraps) { checkSameAcrossWraps(true); }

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
    // The cleared card lost the file header, so look for samples directly.
    // Count only ARMED ones: the first sector may still hold a SAFE sample
    // from before the ARM.
    uint32_t armedSamples = 0;
    LogRecord r;
    size_t pos = 0;
    while (logNextRecord(q.card.bytes.data(), q.card.bytes.size(), &pos, 0x1234ABCDu, r, true)) {
        uint32_t tick = 0;
        Telemetry t;
        if (logDecodeSample(r, tick, t) && t.state == State::Armed) ++armedSamples;
    }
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

// ------------------------------------------------ v4: limits, actuators --

namespace {

Limits oddLimits() {
    Limits l = builtInLimits();
    l.cfg.pumpSetpointKrpm[1] = 44.5f;
    l.cfg.countdownMs = 12000;
    l.cfg.tankLitres[0] = 9.5f;
    l.redlines[3].high = 4.25f;
    l.redlines[5].persistMs = 333;
    l.redlines[7].states = stateBit(State::Mainstage) | stateBit(State::Start);
    l.chan[ch::PT28].max = 45.0f;
    l.chan[ch::TT24].nomLow = 40.0f;
    l.chan[ch::TT24].nomHigh = 90.0f;
    l.chan[ch::TT24].nomStates = stateBit(State::Mainstage);
    l.chan[ch::ZT40_2].min = -12.0f;  // the last page
    for (uint8_t i = 0; i < l.redlineCount; ++i)
        if (l.redlines[i].channel == ch::TT37_2) l.redlines[i].bypassed = true;
    l.info.source = LimitsSource::File;
    l.info.version = 42;
    l.info.crc = 0x0BADF00Du;
    return l;
}

bool sameLimits(const Limits& a, const Limits& b) {
    if (std::memcmp(&a.cfg, &b.cfg, sizeof a.cfg) != 0 || a.redlineCount != b.redlineCount) return false;
    if (a.info.source != b.info.source || a.info.error != b.info.error || a.info.version != b.info.version ||
        a.info.crc != b.info.crc)
        return false;
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const ChannelSetup& x = a.chan[c];
        const ChannelSetup& y = b.chan[c];
        if (x.min != y.min || x.max != y.max || x.nomLow != y.nomLow || x.nomHigh != y.nomHigh ||
            x.nomStates != y.nomStates || x.reference != y.reference)
            return false;
    }
    for (uint8_t i = 0; i < a.redlineCount; ++i) {
        const Redline& x = a.redlines[i];
        const Redline& y = b.redlines[i];
        if (x.channel != y.channel || x.persistStartMs != y.persistStartMs || x.low != y.low || x.high != y.high || x.states != y.states ||
            x.persistMs != y.persistMs || x.placeholder != y.placeholder || x.bypassed != y.bypassed)
            return false;
    }
    return true;
}

}  // namespace

TEST(limits_pages_fit_a_packet_and_put_the_limits_back_together) {
    const Limits l = oddLimits();
    const uint8_t pages = limitsPageCount(l);
    CHECK(pages == 1 + (l.redlineCount + kLimitsPerPage - 1) / kLimitsPerPage +
                       (kChannelCount + kChannelsPerPage - 1) / kChannelsPerPage);
    CHECK(limitsKeyCount() <= kLimitsMaxKeys);
    LimitsAssembler a;
    bool done = false;
    // Out of order, with a repeat: the set is only complete once.
    const uint8_t order[] = {5, 2, 0, 0, 6, 4, 1, 3};
    int completions = 0;
    for (uint8_t pg : order) {
        if (pg >= pages) continue;
        LimitsPage p;
        CHECK(makeLimitsPage(l, pg, p));
        uint8_t buf[kMaxPacket];
        Header h;
        const size_t n = encodeLimitsPage(h, p, buf, sizeof buf);
        CHECK(n > 0 && n <= kMaxPacket);
        Header h2;
        const uint8_t* pl = nullptr;
        size_t pn = 0;
        CHECK(decodeFrame(buf, n, h2, pl, pn) == DecodeError::None && h2.type == MsgType::Limits);
        LimitsPage back;
        CHECK(decodeLimitsPage(pl, pn, back));
        if (a.add(back)) ++completions;
        done = a.complete();
    }
    CHECK(done && completions == 1);
    CHECK(sameLimits(a.limits(), l));
    // Owners come from the built-in table.
    CHECK(a.limits().redlines[0].owner != nullptr && std::strcmp(a.limits().redlines[0].owner, kRedlines[0].owner) == 0);
    LimitsPage none;
    CHECK(!makeLimitsPage(l, pages, none));
}

TEST(limits_assembler_starts_over_when_the_limits_change) {
    const Limits a = oddLimits();
    Limits b = a;
    b.info.crc = 0x12345678u;
    b.redlines[0].high = 4.5f;
    LimitsAssembler as;
    LimitsPage p;
    makeLimitsPage(a, 0, p);
    CHECK(!as.add(p));
    makeLimitsPage(b, 1, p);  // other limits: the page of a is dropped
    CHECK(!as.add(p));
    for (uint8_t i = 0; makeLimitsPage(b, i, p); ++i) as.add(p);
    CHECK(as.complete() && sameLimits(as.limits(), b));
}

TEST(pcu_sends_its_limits_and_logs_them) {
    Pad p;
    p.run(1000);
    CHECK(p.ground.limitsSets >= 1);
    CHECK(p.ground.bad == 0);
    CHECK(sameLimits(p.ground.lastLimits, p.seq.limits()));
    // The SD log has every page from the first tick on.
    p.card.close(p.log);
    LimitsAssembler a;
    uint32_t sets = 0;
    for (const auto& r : p.card.records()) {
        LimitsPage lp;
        if (logDecodeLimits(r, lp) && a.add(lp)) ++sets;
    }
    CHECK(sets >= 1);
    CHECK(a.complete() && sameLimits(a.limits(), p.seq.limits()));
}

TEST(bypassed_limit_reaches_console_and_log) {
    Pad p;
    Limits l = builtInLimits();
    for (uint8_t i = 0; i < l.redlineCount; ++i)
        if (l.redlines[i].channel == ch::TT37_1) l.redlines[i].bypassed = true;
    CHECK(p.seq.setLimits(l));
    p.run(1000);
    CHECK(p.ground.lastTelemetry.flags & flag::LimitBypass);
    bool found = false;
    for (uint8_t i = 0; i < p.ground.lastLimits.redlineCount; ++i)
        if (p.ground.lastLimits.redlines[i].channel == ch::TT37_1) found = p.ground.lastLimits.redlines[i].bypassed;
    CHECK(found);
    // Logged: a new Limits set (the limits changed) and the event at boot and at ARM.
    CHECK(p.cmd(Cmd::Arm) == AckResult::Ok);
    p.run(100);
    CHECK(p.ground.sawEvent(EventCode::LimitBypassed));
    p.card.close(p.log);
    int bypassEvents = 0;
    bool loggedBypassedLimits = false;
    LimitsAssembler a;
    for (const auto& r : p.card.records()) {
        Event e;
        if (logDecodeEvent(r, e) && e.code == EventCode::LimitBypassed && e.channel == ch::TT37_1) ++bypassEvents;
        LimitsPage lp;
        if (logDecodeLimits(r, lp) && a.add(lp)) {
            for (uint8_t i = 0; i < a.limits().redlineCount; ++i)
                if (a.limits().redlines[i].channel == ch::TT37_1 && a.limits().redlines[i].bypassed) loggedBypassedLimits = true;
        }
    }
    CHECK(bypassEvents == 2);  // setLimits and ARM
    CHECK(loggedBypassedLimits);
}

TEST(actuator_health_reaches_telemetry_and_log) {
    Pad p;
    p.run(100);
    p.rt.setActuatorHealth(act::Vesc1Fault | act::LoxMainMismatch, 5, 0);
    p.run(100);
    CHECK(p.ground.lastTelemetry.actHealth == (act::Vesc1Fault | act::LoxMainMismatch));
    CHECK(p.ground.lastTelemetry.vescFault[0] == 5 && p.ground.lastTelemetry.vescFault[1] == 0);
    p.card.close(p.log);
    bool logged = false;
    for (const auto& r : p.card.records()) {
        uint32_t tick = 0;
        Telemetry t;
        if (logDecodeSample(r, tick, t) && t.actHealth == (act::Vesc1Fault | act::LoxMainMismatch) && t.vescFault[0] == 5)
            logged = true;
    }
    CHECK(logged);
    CHECK(std::strcmp(vescFaultText(5), "FET over temperature") == 0);
    // The fault codes also reach the sequencer: FIRE blocked (protocol v10).
    CHECK(!(p.ground.lastTelemetry.checks & check::VescOk));
    CHECK(!(p.seq.checks() & check::VescOk));
    // A VESC offline bit reaches the sequencer too (FIRE blocked), and
    // clears with the bit.
    p.rt.setActuatorHealth(act::Vesc2Offline, 0, 0);
    p.run(10);
    CHECK(!(p.seq.checks() & check::VescOk));
    p.rt.setActuatorHealth(0, 0, 0);
    p.run(10);
    CHECK(p.seq.checks() & check::VescOk);
    CHECK(std::strcmp(actuatorBitText(act::Tvc2NoFeedback), "TVC servo 2 no feedback") == 0);
}

TEST(simulated_vesc_and_servo_faults_are_reported) {
    sim::Plant plant{3};
    uint16_t bits = 0;
    uint8_t fault[2] = {9, 9};
    plant.actuatorHealth(bits, fault);
    CHECK(bits == (act::Vesc1Offline | act::Vesc2Offline) && fault[0] == 0 && fault[1] == 0);  // contactors open
    plant.setFault(SimFault::Vesc1Fault, true);
    plant.setFault(SimFault::TvcServoStuck, true);
    const float pumps[2] = {0, 0};
    const float tvc[2] = {5, 5};
    for (int i = 0; i < 300; ++i)
        plant.step(1, bit(out::K1_CONTACTOR) | bit(out::K2_CONTACTOR), pumps, tvc);
    plant.actuatorHealth(bits, fault);
    CHECK(bits == (act::Vesc1Fault | act::Tvc1Fault));
    CHECK(fault[0] == 5);
}

// The sensor list (Rev A) changed the channel table: a log of another format (or another
// channel count) is refused, not read with the channels shifted.
TEST(log_reader_refuses_other_formats) {
    for (uint16_t format : {uint16_t{3}, uint16_t{kLogFormatVersion + 1}}) {
        std::vector<uint8_t> ring(16 * kLogSector);
        LogWriter w(ring.data(), ring.size());
        Card card;
        LogFileHeader h = makeHeader(0x0F0F1234u);
        h.formatVersion = format;
        w.begin(h, 0);
        card.close(w);
        const auto recs = card.records();
        LogFileHeader back;
        CHECK(!recs.empty() && !logDecodeFileHeader(recs[0], back));
    }
    std::vector<uint8_t> ring(16 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0x0F0F1234u), 0);
    card.close(w);
    LogFileHeader back;
    CHECK(logDecodeFileHeader(card.records()[0], back) && back.formatVersion == 4);
}

// ------------------------------------------------------------ fuzzing --
// Mutated copies of valid packets and log files through every decoder
// (tests/fuzz_targets.h). Fixed seed: the same inputs every run. Under
// ASan/UBSan (CI "sanitizers") an out-of-bounds read fails the test.

namespace {
std::vector<std::vector<uint8_t>> seedPackets() {
    std::vector<std::vector<uint8_t>> out;
    uint8_t b[kMaxPacket];
    Header h;
    h.seq = 1234;
    h.timeMs = 5678;
    Telemetry t;
    t.state = State::Mainstage;
    for (uint8_t i = 0; i < kChannelCount; ++i) t.value[i] = 0.5f * i;
    h.type = MsgType::Telemetry;
    out.emplace_back(b, b + encodeTelemetry(h, t, b, sizeof b));
    h.type = MsgType::Event;
    out.emplace_back(b, b + encodeEvent(h, Event{EventCode::Aborted, ch::PT28, 3, 1.5f}, b, sizeof b));
    h.type = MsgType::Ack;
    Ack a;
    out.emplace_back(b, b + encodeAck(h, a, b, sizeof b));
    h.type = MsgType::Command;
    out.emplace_back(b, b + encodeCommand(h, Command{Cmd::SetStage, 5}, b, sizeof b));
    h.type = MsgType::Heartbeat;
    out.emplace_back(b, b + encodeHeartbeat(h, b, sizeof b));
    const Limits l = builtInLimits();
    for (uint8_t page = 0; page < limitsPageCount(l); ++page) {
        LimitsPage p;
        if (!makeLimitsPage(l, page, p)) continue;
        h.type = MsgType::Limits;
        out.emplace_back(b, b + encodeLimitsPage(h, p, b, sizeof b));
    }
    return out;
}
}  // namespace

TEST(fuzz_link_decoders_take_any_bytes) {
    const auto seeds = seedPackets();
    CHECK(seeds.size() >= 6);
    fuzz::Rng g;
    uint8_t buf[kMaxPacket + 64];
    size_t accepted = 0, framed = 0;
    for (const auto& seed : seeds) {
        CHECK(fuzz::link(seed.data(), seed.size()) >= 1);  // the valid packet decodes
        Header h;
        const uint8_t* pl = nullptr;
        size_t pn = 0;
        CHECK(decodeFrame(seed.data(), seed.size(), h, pl, pn) == DecodeError::None);
        for (int i = 0; i < 3000; ++i) {
            // The whole datagram: the CRC must catch the change.
            size_t len = seed.size();
            std::memcpy(buf, seed.data(), len);
            fuzz::mutate(g, buf, len, sizeof buf);
            Header mh;
            const uint8_t* mp = nullptr;
            size_t mn = 0;
            if (decodeFrame(buf, len, mh, mp, mn) == DecodeError::None) {
                ++framed;
                CHECK(len >= seed.size() && std::memcmp(buf, seed.data(), seed.size()) == 0);
            }
            fuzz::link(buf, len);
            // The payload alone, as if the CRC had matched.
            len = pn;
            std::memcpy(buf, pl, len);
            fuzz::mutate(g, buf, len, sizeof buf);
            accepted += fuzz::link(buf, len);
        }
    }
    CHECK(accepted > 0);  // some mutated payloads still decode: the run reached the decoders
    std::printf("    (%zu packets mutated: %zu still framed, %zu payload decodes)\n", seeds.size() * 6000, framed,
                accepted);
}

// The PCU's own entry point: junk on the link changes nothing in SAFE, is
// counted as bad and gets no answer.
TEST(fuzz_junk_datagrams_leave_the_pcu_in_safe) {
    Pad pad;
    const auto seeds = seedPackets();
    fuzz::Rng g;
    g.s = 12345;
    uint8_t buf[kMaxPacket + 64];
    for (int i = 0; i < 4000; ++i) {
        const auto& seed = seeds[g.below(static_cast<uint32_t>(seeds.size()))];
        size_t len = seed.size();
        std::memcpy(buf, seed.data(), len);
        fuzz::mutate(g, buf, len, sizeof buf);
        pad.deliver(buf, len);
        if (i % 50 == 0) pad.step();
    }
    CHECK(pad.seq.state() == State::Safe);
    CHECK(pad.rt.linkStats().rxBad > 3000);
    // Only a mutation that left a whole command intact (SetStage 5) is answered.
    for (const Ack& a : pad.ground.acks) CHECK(a.cmd == Cmd::SetStage);
}

TEST(fuzz_log_reader_takes_any_bytes) {
    std::vector<uint8_t> ring(32 * kLogSector);
    LogWriter w(ring.data(), ring.size());
    Card card;
    w.begin(makeHeader(0xF00Du), 1);
    Telemetry t;
    for (uint8_t i = 0; i < kChannelCount; ++i) t.value[i] = 0.25f * i;
    w.sample(2, 3, t);
    w.event(3, Event{EventCode::SensorFault, ch::PT04, 1, 0.0f});
    LogCommand lc;
    lc.cmd = Command{Cmd::Arm, 0};
    w.command(4, lc);
    w.text(5, "fuzz seed");
    const int32_t raw[4] = {1, -2, 3, 4};
    LogRawAdc ra;
    ra.channels = 2;
    ra.samples = 2;
    ra.data = raw;
    w.rawAdc(6, ra);
    w.link(7, LogLink{});
    LimitsPage p;
    makeLimitsPage(builtInLimits(), 0, p);
    w.limits(8, p);
    card.close(w);
    const std::vector<uint8_t> seed = card.bytes;
    CHECK(fuzz::logFile(seed.data(), seed.size()) >= 8);

    // Record bodies, as if the record CRC had matched.
    std::vector<LogRecord> recs = card.records();
    CHECK(recs.size() == 8);
    fuzz::Rng g;
    g.s = 777;
    std::vector<uint8_t> buf(seed.size() + 256);
    size_t decodes = 0;
    for (int i = 0; i < 3000; ++i) {
        size_t len = seed.size();
        std::memcpy(buf.data(), seed.data(), len);
        fuzz::mutate(g, buf.data(), len, buf.size());
        fuzz::logFile(buf.data(), len);
        for (const LogRecord& r : recs) {
            size_t n = r.len;
            uint8_t body[2048];
            if (n > sizeof body) continue;
            std::memcpy(body, r.payload, n);
            fuzz::mutate(g, body, n, sizeof body);
            decodes += fuzz::logPayload(r.type, body, n);
            // Any type on any body, too.
            decodes += fuzz::logPayload(static_cast<LogType>(g.below(12)), body, n);
        }
    }
    CHECK(decodes > 0);
}

int main() {
    for (const auto& t : registry()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "  ok  " : "  FAIL", t.name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
