#include "helios/sdlog.h"

#include <cstring>

#include "helios/crc32.h"

namespace helios {
namespace {

constexpr uint8_t kMagic0 = 0x48;  // 'H'
constexpr uint8_t kMagic1 = 0x4C;  // 'L'

// Little-endian writer into a fixed buffer. Sets ok=false on overflow.
class Out {
public:
    Out(uint8_t* buf, size_t cap) : buf_(buf), cap_(cap) {}
    void u8(uint8_t v) {
        if (pos_ + 1 > cap_) { ok_ = false; return; }
        buf_[pos_++] = v;
    }
    void u16(uint16_t v) { u8(static_cast<uint8_t>(v & 0xFF)); u8(static_cast<uint8_t>(v >> 8)); }
    void u32(uint32_t v) { u16(static_cast<uint16_t>(v & 0xFFFF)); u16(static_cast<uint16_t>(v >> 16)); }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void f32(float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        u32(u);
    }
    void bytes(const void* p, size_t n) {
        if (pos_ + n > cap_) { ok_ = false; return; }
        std::memcpy(buf_ + pos_, p, n);
        pos_ += n;
    }
    size_t pos() const { return pos_; }
    bool ok() const { return ok_; }

private:
    uint8_t* buf_;
    size_t cap_;
    size_t pos_ = 0;
    bool ok_ = true;
};

class In {
public:
    In(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    uint8_t u8() {
        if (pos_ + 1 > n_) { ok_ = false; return 0; }
        return p_[pos_++];
    }
    uint16_t u16() { uint16_t lo = u8(); return static_cast<uint16_t>(lo | (u8() << 8)); }
    uint32_t u32() { uint32_t lo = u16(); return lo | (static_cast<uint32_t>(u16()) << 16); }
    int32_t i32() { return static_cast<int32_t>(u32()); }
    float f32() {
        uint32_t u = u32();
        float v;
        std::memcpy(&v, &u, 4);
        return v;
    }
    void bytes(void* out, size_t n) {
        if (pos_ + n > n_) { ok_ = false; return; }
        std::memcpy(out, p_ + pos_, n);
        pos_ += n;
    }
    bool ok() const { return ok_; }
    bool atEnd() const { return pos_ == n_; }

private:
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
    bool ok_ = true;
};

void putHeader(uint8_t* h, LogType type, uint16_t len, uint32_t tUs) {
    h[0] = kMagic0;
    h[1] = kMagic1;
    h[2] = static_cast<uint8_t>(type);
    h[3] = 0;
    h[4] = static_cast<uint8_t>(len & 0xFF);
    h[5] = static_cast<uint8_t>(len >> 8);
    h[6] = static_cast<uint8_t>(tUs & 0xFF);
    h[7] = static_cast<uint8_t>((tUs >> 8) & 0xFF);
    h[8] = static_cast<uint8_t>((tUs >> 16) & 0xFF);
    h[9] = static_cast<uint8_t>(tUs >> 24);
}

}  // namespace

// ---------------------------------------------------------------- writer ----

LogWriter::LogWriter(uint8_t* buf, size_t bytes)
    : buf_(buf), cap_(bytes - bytes % kLogSector), sectors_(cap_ / kLogSector) {}

void LogWriter::begin(const LogFileHeader& h, uint32_t tUs) {
    head_ = 0;
    tail_ = 0;
    full_ = 0;
    droppedPending_ = 0;
    session_ = 0;  // the header itself is sealed with seed 0

    uint8_t p[kLogMaxPayload];
    Out w(p, sizeof p);
    w.u16(h.formatVersion);
    w.u8(h.protocolVersion);
    w.u8(h.channelCount);
    w.u32(h.sessionId);
    w.u32(h.unixTime);
    w.bytes(h.firmware, sizeof h.firmware);
    for (uint8_t i = 0; i < h.channelCount && i < kChannelCount; ++i) w.bytes(h.tags[i], kLogTagSize);
    put(LogType::FileHeader, tUs, p, w.pos());
    session_ = h.sessionId;
}

size_t LogWriter::freeBytes() const {
    // fill = finished sectors + bytes in the sector being built
    const size_t fill = full_ * kLogSector + head_ % kLogSector;
    return cap_ - fill;
}

void LogWriter::writeBytes(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        buf_[head_] = p[i];
        head_ = (head_ + 1) % cap_;
        if (head_ % kLogSector == 0) ++full_;
    }
}

bool LogWriter::put(LogType type, uint32_t tUs, const uint8_t* payload, size_t n) {
    if (n > kLogMaxPayload) return false;
    const size_t total = kLogRecordHeader + n + kLogRecordCrc;
    if (total > freeBytes()) return false;
    uint8_t hdr[kLogRecordHeader];
    putHeader(hdr, type, static_cast<uint16_t>(n), tUs);
    uint32_t crc = crc32(hdr, sizeof hdr, session_);
    crc = crc32(payload, n, crc);
    const uint8_t c[4] = {static_cast<uint8_t>(crc & 0xFF), static_cast<uint8_t>((crc >> 8) & 0xFF),
                          static_cast<uint8_t>((crc >> 16) & 0xFF), static_cast<uint8_t>(crc >> 24)};
    writeBytes(hdr, sizeof hdr);
    writeBytes(payload, n);
    writeBytes(c, sizeof c);
    return true;
}

bool LogWriter::append(LogType type, uint32_t tUs, const uint8_t* payload, size_t n) {
    if (droppedPending_ > 0) {
        uint8_t p[4];
        Out w(p, sizeof p);
        w.u32(droppedPending_);
        if (put(LogType::Overrun, tUs, p, w.pos())) droppedPending_ = 0;
    }
    if (droppedPending_ == 0 && put(type, tUs, payload, n)) return true;
    ++droppedPending_;
    ++droppedTotal_;
    return false;
}

const uint8_t* LogWriter::frontSector() const {
    if (full_ == 0) return nullptr;
    return buf_ + tail_ * kLogSector;
}

void LogWriter::popSector() {
    if (full_ == 0) return;
    tail_ = (tail_ + 1) % sectors_;
    --full_;
}

bool LogWriter::padSector() {
    if (head_ % kLogSector == 0) return false;
    const size_t pad = kLogSector - head_ % kLogSector;
    std::memset(buf_ + head_, 0, pad);  // never wraps: a sector never crosses the end
    head_ = (head_ + pad) % cap_;
    ++full_;
    return true;
}

bool LogWriter::sample(uint32_t tUs, uint32_t tickMs, const Telemetry& t) {
    uint8_t p[512];
    // Too small would drop every sample at run time without a word.
    static_assert(49 + 5 * kChannelCount <= sizeof p, "a sample does not fit: make p larger");
    Out w(p, sizeof p);
    w.u32(tickMs);
    w.u8(static_cast<uint8_t>(t.state));
    w.u8(static_cast<uint8_t>(t.abortReason));
    w.u8(t.abortChannel);
    w.u8(t.stageSeconds);
    w.i32(t.tMs);
    w.u16(t.outputs);
    w.u16(t.inputs);
    w.u16(t.flags);
    w.u16(t.checks);
    w.f32(t.pumpCmdKrpm[0]);
    w.f32(t.pumpCmdKrpm[1]);
    w.f32(t.tvcCmdDeg[0]);
    w.f32(t.tvcCmdDeg[1]);
    w.u16(t.actHealth);
    w.u8(t.vescFault[0]);
    w.u8(t.vescFault[1]);
    w.u32(t.groupWarn);
    w.f32(t.ft14LevelLps);
    w.u8(kChannelCount);
    for (uint8_t i = 0; i < kChannelCount; ++i) w.f32(t.value[i]);
    for (uint8_t i = 0; i < kChannelCount; ++i) w.u8(t.status[i]);
    return w.ok() && append(LogType::Sample, tUs, p, w.pos());
}

bool LogWriter::event(uint32_t tUs, const Event& e) {
    uint8_t p[8];
    Out w(p, sizeof p);
    w.u8(static_cast<uint8_t>(e.code));
    w.u8(e.channel);
    w.u16(e.arg);
    w.f32(e.value);
    return w.ok() && append(LogType::Event, tUs, p, w.pos());
}

bool LogWriter::command(uint32_t tUs, const LogCommand& c) {
    uint8_t p[16];
    Out w(p, sizeof p);
    w.u32(c.seq);
    w.u32(c.fromIp);
    w.u8(static_cast<uint8_t>(c.cmd.cmd));
    w.u32(c.cmd.arg);
    w.u8(static_cast<uint8_t>(c.result));
    return w.ok() && append(LogType::Command, tUs, p, w.pos());
}

bool LogWriter::rawAdc(uint32_t tUs, const LogRawAdc& r) {
    const size_t words = static_cast<size_t>(r.channels) * r.samples;
    if (words > kLogMaxRawWords || (words > 0 && r.data == nullptr)) return false;
    uint8_t p[8 + kLogMaxRawWords * 4];
    Out w(p, sizeof p);
    w.u8(r.device);
    w.u8(r.channels);
    w.u16(r.samples);
    w.u32(r.firstIndex);
    for (size_t i = 0; i < words; ++i) w.i32(r.data[i]);
    return w.ok() && append(LogType::RawAdc, tUs, p, w.pos());
}

bool LogWriter::link(uint32_t tUs, const LogLink& l) {
    uint8_t p[24];
    Out w(p, sizeof p);
    w.u32(l.rxGood);
    w.u32(l.rxBad);
    w.u32(l.heartbeats);
    w.u32(l.txPackets);
    w.u32(l.txFailed);
    w.u32(l.maxHeartbeatGapMs);
    return w.ok() && append(LogType::Link, tUs, p, w.pos());
}

bool LogWriter::limits(uint32_t tUs, const LimitsPage& lp) {
    uint8_t p[kMaxPacket];
    const size_t n = writeLimitsPayload(lp, p, sizeof p);
    return n > 0 && append(LogType::Limits, tUs, p, n);
}

bool LogWriter::text(uint32_t tUs, const char* msg) {
    size_t n = 0;
    while (msg[n] != '\0' && n < 255) ++n;
    return append(LogType::Text, tUs, reinterpret_cast<const uint8_t*>(msg), n);
}

// ---------------------------------------------------------------- reader ----

bool logNextRecord(const uint8_t* buf, size_t len, size_t* pos, uint32_t sessionId, LogRecord& r,
                   bool final) {
    size_t i = *pos;
    while (i + kLogRecordHeader <= len) {
        if (buf[i] != kMagic0 || buf[i + 1] != kMagic1) { ++i; continue; }
        const auto type = static_cast<LogType>(buf[i + 2]);
        const size_t n = static_cast<size_t>(buf[i + 4]) | (static_cast<size_t>(buf[i + 5]) << 8);
        const bool isHeader = type == LogType::FileHeader;
        if (buf[i + 3] != 0 || n > kLogMaxPayload || (sessionId == 0 && !isHeader)) { ++i; continue; }
        const size_t total = kLogRecordHeader + n + kLogRecordCrc;
        if (i + total > len) {
            if (final) { ++i; continue; }
            *pos = i;  // wait for more data
            return false;
        }
        const uint32_t seed = isHeader ? 0 : sessionId;
        const uint32_t crc = crc32(buf + i, kLogRecordHeader + n, seed);
        const uint8_t* c = buf + i + kLogRecordHeader + n;
        const uint32_t stored = static_cast<uint32_t>(c[0]) | (static_cast<uint32_t>(c[1]) << 8) |
                                (static_cast<uint32_t>(c[2]) << 16) | (static_cast<uint32_t>(c[3]) << 24);
        if (crc != stored) { ++i; continue; }
        r.type = type;
        r.tUs = static_cast<uint32_t>(buf[i + 6]) | (static_cast<uint32_t>(buf[i + 7]) << 8) |
                (static_cast<uint32_t>(buf[i + 8]) << 16) | (static_cast<uint32_t>(buf[i + 9]) << 24);
        r.payload = buf + i + kLogRecordHeader;
        r.len = n;
        *pos = i + total;
        return true;
    }
    *pos = final ? len : i;
    return false;
}

bool logDecodeFileHeader(const LogRecord& r, LogFileHeader& h) {
    if (r.type != LogType::FileHeader) return false;
    In in(r.payload, r.len);
    h.formatVersion = in.u16();
    h.protocolVersion = in.u8();
    h.channelCount = in.u8();
    h.sessionId = in.u32();
    h.unixTime = in.u32();
    in.bytes(h.firmware, sizeof h.firmware);
    if (!in.ok() || h.formatVersion < kLogFormatMin || h.formatVersion > kLogFormatVersion || h.channelCount != kChannelCount)
        return false;
    for (uint8_t i = 0; i < h.channelCount; ++i) in.bytes(h.tags[i], kLogTagSize);
    return in.ok() && in.atEnd();
}

bool logDecodeSample(const LogRecord& r, uint32_t& tickMs, Telemetry& t) {
    if (r.type != LogType::Sample) return false;
    In in(r.payload, r.len);
    tickMs = in.u32();
    t.state = static_cast<State>(in.u8());
    t.abortReason = static_cast<AbortReason>(in.u8());
    t.abortChannel = in.u8();
    t.stageSeconds = in.u8();
    t.tMs = in.i32();
    t.outputs = in.u16();
    t.inputs = in.u16();
    t.flags = in.u16();
    t.checks = in.u16();
    t.pumpCmdKrpm[0] = in.f32();
    t.pumpCmdKrpm[1] = in.f32();
    t.tvcCmdDeg[0] = in.f32();
    t.tvcCmdDeg[1] = in.f32();
    t.actHealth = in.u16();
    t.vescFault[0] = in.u8();
    t.vescFault[1] = in.u8();
    t.groupWarn = in.u32();
    t.ft14LevelLps = in.f32();
    if (in.u8() != kChannelCount) return false;
    for (uint8_t i = 0; i < kChannelCount; ++i) t.value[i] = in.f32();
    for (uint8_t i = 0; i < kChannelCount; ++i) t.status[i] = in.u8();
    return in.ok() && in.atEnd();
}

bool logDecodeEvent(const LogRecord& r, Event& e) {
    if (r.type != LogType::Event) return false;
    In in(r.payload, r.len);
    e.code = static_cast<EventCode>(in.u8());  // uint8_t-based enum: any byte is a valid value
    e.channel = in.u8();
    e.arg = in.u16();
    e.value = in.f32();
    return in.ok() && in.atEnd();
}

bool logDecodeCommand(const LogRecord& r, LogCommand& c) {
    if (r.type != LogType::Command) return false;
    In in(r.payload, r.len);
    c.seq = in.u32();
    c.fromIp = in.u32();
    c.cmd.cmd = static_cast<Cmd>(in.u8());
    c.cmd.arg = in.u32();
    c.result = static_cast<AckResult>(in.u8());
    return in.ok() && in.atEnd();
}

bool logDecodeLink(const LogRecord& r, LogLink& l) {
    if (r.type != LogType::Link) return false;
    In in(r.payload, r.len);
    l.rxGood = in.u32();
    l.rxBad = in.u32();
    l.heartbeats = in.u32();
    l.txPackets = in.u32();
    l.txFailed = in.u32();
    l.maxHeartbeatGapMs = in.u32();
    return in.ok() && in.atEnd();
}

bool logDecodeOverrun(const LogRecord& r, uint32_t& lost) {
    if (r.type != LogType::Overrun) return false;
    In in(r.payload, r.len);
    lost = in.u32();
    return in.ok() && in.atEnd();
}

bool logDecodeText(const LogRecord& r, char* out, size_t cap) {
    if (r.type != LogType::Text || cap == 0) return false;
    const size_t n = r.len < cap - 1 ? r.len : cap - 1;
    std::memcpy(out, r.payload, n);
    out[n] = '\0';
    return true;
}

bool logDecodeRawAdc(const LogRecord& r, LogRawAdc& meta, int32_t* values) {
    if (r.type != LogType::RawAdc) return false;
    In in(r.payload, r.len);
    meta.device = in.u8();
    meta.channels = in.u8();
    meta.samples = in.u16();
    meta.firstIndex = in.u32();
    const size_t words = static_cast<size_t>(meta.channels) * meta.samples;
    if (!in.ok() || words > kLogMaxRawWords) return false;
    for (size_t i = 0; i < words; ++i) values[i] = in.i32();
    meta.data = values;
    return in.ok() && in.atEnd();
}

bool logDecodeLimits(const LogRecord& r, LimitsPage& p) {
    return r.type == LogType::Limits && decodeLimitsPage(r.payload, r.len, p);
}

const char* logTypeName(LogType t) {
    switch (t) {
        case LogType::FileHeader: return "header";
        case LogType::Sample: return "sample";
        case LogType::Event: return "event";
        case LogType::Command: return "command";
        case LogType::RawAdc: return "raw_adc";
        case LogType::Overrun: return "overrun";
        case LogType::Text: return "text";
        case LogType::Link: return "link";
        case LogType::Limits: return "limits";
    }
    return "unknown";
}

}  // namespace helios
