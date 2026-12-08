#include "helios/protocol.h"

#include <cstring>

#include "helios/crc32.h"

namespace helios {
namespace {

constexpr uint8_t kMagic0 = 0x48;  // 'H'
constexpr uint8_t kMagic1 = 0x31;  // '1'

// Little-endian writer into a fixed buffer. Sets ok=false on overflow.
class Writer {
public:
    Writer(uint8_t* buf, size_t cap) : buf_(buf), cap_(cap) {}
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
    size_t pos() const { return pos_; }
    bool ok() const { return ok_; }
    uint8_t* data() { return buf_; }
    void patchU16(size_t at, uint16_t v) {
        if (at + 2 <= cap_) { buf_[at] = static_cast<uint8_t>(v & 0xFF); buf_[at + 1] = static_cast<uint8_t>(v >> 8); }
    }

private:
    uint8_t* buf_;
    size_t cap_;
    size_t pos_ = 0;
    bool ok_ = true;
};

class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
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
    bool ok() const { return ok_; }
    bool atEnd() const { return pos_ == n_; }

private:
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
    bool ok_ = true;
};

void beginFrame(Writer& w, const Header& h) {
    w.u8(kMagic0);
    w.u8(kMagic1);
    w.u8(kProtocolVersion);
    w.u8(static_cast<uint8_t>(h.type));
    w.u32(h.seq);
    w.u32(h.timeMs);
    w.u16(0);  // payload length, patched in endFrame
}

size_t endFrame(Writer& w) {
    if (!w.ok() || w.pos() < kHeaderSize) return 0;
    const size_t payloadLen = w.pos() - kHeaderSize;
    w.patchU16(12, static_cast<uint16_t>(payloadLen));
    w.u32(crc32(w.data(), w.pos()));
    return w.ok() ? w.pos() : 0;
}

template <typename E>
uint8_t u8of(E e) { return static_cast<uint8_t>(e); }

}  // namespace

size_t encodeTelemetry(const Header& hdr, const Telemetry& t, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Telemetry;
    Writer w(buf, cap);
    beginFrame(w, h);
    w.u8(u8of(t.state));
    w.u8(u8of(t.abortReason));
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
    w.u8(t.limitsSource);
    w.u8(t.limitsError);
    w.u16(t.limitsVersion);
    w.u16(t.limitsLine);
    w.u32(t.limitsCrc);
    w.u8(kChannelCount);
    for (uint8_t i = 0; i < kChannelCount; ++i) w.f32(t.value[i]);
    for (uint8_t i = 0; i < kChannelCount; ++i) w.u8(t.status[i]);
    return endFrame(w);
}

size_t encodeEvent(const Header& hdr, const Event& e, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Event;
    Writer w(buf, cap);
    beginFrame(w, h);
    w.u8(u8of(e.code));
    w.u8(e.channel);
    w.u16(e.arg);
    w.f32(e.value);
    return endFrame(w);
}

size_t encodeAck(const Header& hdr, const Ack& a, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Ack;
    Writer w(buf, cap);
    beginFrame(w, h);
    w.u32(a.commandSeq);
    w.u8(u8of(a.cmd));
    w.u8(u8of(a.result));
    return endFrame(w);
}

size_t encodeCommand(const Header& hdr, const Command& c, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Command;
    Writer w(buf, cap);
    beginFrame(w, h);
    w.u8(u8of(c.cmd));
    w.u32(c.arg);
    return endFrame(w);
}

size_t encodeHeartbeat(const Header& hdr, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Heartbeat;
    Writer w(buf, cap);
    beginFrame(w, h);
    return endFrame(w);
}

DecodeError decodeFrame(const uint8_t* buf, size_t len, Header& h, const uint8_t*& payload,
                        size_t& payloadLen) {
    if (len < kHeaderSize + kCrcSize) return DecodeError::TooShort;
    if (buf[0] != kMagic0 || buf[1] != kMagic1) return DecodeError::BadMagic;
    if (buf[2] != kProtocolVersion) return DecodeError::BadVersion;
    Reader r(buf + 3, len - 3);
    const uint8_t type = r.u8();
    h.seq = r.u32();
    h.timeMs = r.u32();
    const uint16_t n = r.u16();
    if (kHeaderSize + n + kCrcSize != len) return DecodeError::BadLength;
    Reader c(buf + kHeaderSize + n, kCrcSize);
    if (c.u32() != crc32(buf, kHeaderSize + n)) return DecodeError::BadCrc;
    h.type = static_cast<MsgType>(type);
    payload = buf + kHeaderSize;
    payloadLen = n;
    return DecodeError::None;
}

bool decodeTelemetry(const uint8_t* p, size_t n, Telemetry& t) {
    Reader r(p, n);
    const uint8_t state = r.u8();
    if (state >= static_cast<uint8_t>(State::COUNT)) return false;
    t.state = static_cast<State>(state);
    t.abortReason = static_cast<AbortReason>(r.u8());
    t.abortChannel = r.u8();
    t.stageSeconds = r.u8();
    t.tMs = r.i32();
    t.outputs = r.u16();
    t.inputs = r.u16();
    t.flags = r.u16();
    t.checks = r.u16();
    t.pumpCmdKrpm[0] = r.f32();
    t.pumpCmdKrpm[1] = r.f32();
    t.tvcCmdDeg[0] = r.f32();
    t.tvcCmdDeg[1] = r.f32();
    t.limitsSource = r.u8();
    t.limitsError = r.u8();
    t.limitsVersion = r.u16();
    t.limitsLine = r.u16();
    t.limitsCrc = r.u32();
    if (r.u8() != kChannelCount) return false;  // channel table out of step
    for (uint8_t i = 0; i < kChannelCount; ++i) t.value[i] = r.f32();
    for (uint8_t i = 0; i < kChannelCount; ++i) t.status[i] = r.u8();
    return r.ok() && r.atEnd();
}

bool decodeEvent(const uint8_t* p, size_t n, Event& e) {
    Reader r(p, n);
    e.code = static_cast<EventCode>(r.u8());
    e.channel = r.u8();
    e.arg = r.u16();
    e.value = r.f32();
    return r.ok() && r.atEnd();
}

bool decodeAck(const uint8_t* p, size_t n, Ack& a) {
    Reader r(p, n);
    a.commandSeq = r.u32();
    a.cmd = static_cast<Cmd>(r.u8());
    a.result = static_cast<AckResult>(r.u8());
    return r.ok() && r.atEnd();
}

bool decodeCommand(const uint8_t* p, size_t n, Command& c) {
    Reader r(p, n);
    c.cmd = static_cast<Cmd>(r.u8());
    c.arg = r.u32();
    return r.ok() && r.atEnd();
}

}  // namespace helios
