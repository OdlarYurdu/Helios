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

constexpr uint8_t kRlPlaceholder = 1u << 0;
constexpr uint8_t kRlBypassed = 1u << 1;

void writeLimitsBody(Writer& w, const LimitsPage& p) {
    w.u8(p.source);
    w.u8(p.error);
    w.u16(p.version);
    w.u32(p.crc);
    w.u8(p.page);
    w.u8(p.pageCount);
    w.u8(static_cast<uint8_t>(p.kind));
    if (p.kind == LimitsPageKind::Channels) {
        const uint8_t n = p.count <= kChannelsPerPage ? p.count : kChannelsPerPage;
        w.u8(p.first);
        w.u8(n);
        for (uint8_t i = 0; i < n; ++i) {
            const ChannelSetup& c = p.chan[i];
            w.f32(c.min);
            w.f32(c.max);
            w.f32(c.nomLow);
            w.f32(c.nomHigh);
            w.u16(c.nomStates);
            w.u8(static_cast<uint8_t>(c.reference));
        }
    } else if (p.kind == LimitsPageKind::Keys) {
        const uint8_t n = p.keyCount <= kLimitsMaxKeys ? p.keyCount : kLimitsMaxKeys;
        w.u8(n);
        for (uint8_t i = 0; i < n; ++i) w.u32(p.key[i]);
        w.u8(p.redlineCount);
    } else {
        const uint8_t n = p.count <= kLimitsPerPage ? p.count : kLimitsPerPage;
        w.u8(p.first);
        w.u8(n);
        for (uint8_t i = 0; i < n; ++i) {
            const Redline& r = p.redline[i];
            w.u8(r.channel);
            w.f32(r.low);
            w.f32(r.high);
            w.u16(r.states);
            w.u16(r.persistMs);
            w.u16(r.persistStartMs);
            w.u8(static_cast<uint8_t>((r.placeholder ? kRlPlaceholder : 0) | (r.bypassed ? kRlBypassed : 0)));
        }
    }
}

bool sameSide(const Redline& a, const Redline& b) {
    return a.channel == b.channel && (a.low > -kNoLimit) == (b.low > -kNoLimit) &&
           (a.high < kNoLimit) == (b.high < kNoLimit);
}

}  // namespace

namespace {
// One shared empty page: "out = LimitsPage{}" makes some GCC versions crash
// (internal compiler error on the large aggregate temporary).
const LimitsPage& emptyLimitsPage() {
    static const LimitsPage empty{};
    return empty;
}
uint8_t redlinePages(uint8_t redlineCount) {
    return static_cast<uint8_t>((redlineCount + kLimitsPerPage - 1) / kLimitsPerPage);
}
constexpr uint8_t kChannelPages = (kChannelCount + kChannelsPerPage - 1) / kChannelsPerPage;
}  // namespace

uint8_t limitsPageCount(const Limits& l) {
    return static_cast<uint8_t>(1 + redlinePages(l.redlineCount) + kChannelPages);
}

bool makeLimitsPage(const Limits& l, uint8_t page, LimitsPage& out) {
    const uint8_t pages = limitsPageCount(l);
    if (page >= pages) return false;
    out = emptyLimitsPage();
    out.source = static_cast<uint8_t>(l.info.source);
    out.error = static_cast<uint8_t>(l.info.error);
    out.version = l.info.version;
    out.crc = l.info.crc;
    out.page = page;
    out.pageCount = pages;
    const uint8_t rlPages = redlinePages(l.redlineCount);
    if (page > rlPages) {
        out.kind = LimitsPageKind::Channels;
        out.first = static_cast<uint8_t>((page - 1 - rlPages) * kChannelsPerPage);
        const int left = static_cast<int>(kChannelCount) - out.first;
        out.count = static_cast<uint8_t>(left < kChannelsPerPage ? left : kChannelsPerPage);
        for (uint8_t i = 0; i < out.count; ++i) out.chan[i] = l.chan[out.first + i];
    } else if (page == 0) {
        out.kind = LimitsPageKind::Keys;
        const size_t n = limitsKeyCount();
        out.keyCount = static_cast<uint8_t>(n <= kLimitsMaxKeys ? n : kLimitsMaxKeys);
        for (uint8_t i = 0; i < out.keyCount; ++i) out.key[i] = limitsKeyRaw(l.cfg, i);
        out.redlineCount = l.redlineCount;
    } else {
        out.kind = LimitsPageKind::Redlines;
        out.first = static_cast<uint8_t>((page - 1) * kLimitsPerPage);
        const int left = static_cast<int>(l.redlineCount) - out.first;
        out.count = static_cast<uint8_t>(left < kLimitsPerPage ? left : kLimitsPerPage);
        for (uint8_t i = 0; i < out.count; ++i) {
            out.redline[i] = l.redlines[out.first + i];
            out.redline[i].owner = nullptr;
        }
    }
    return true;
}

void LimitsAssembler::reset() {
    limits_ = Limits{};
    got_ = 0;
    pageCount_ = 0;
    haveKeys_ = false;
    started_ = false;
    complete_ = false;
}

bool LimitsAssembler::add(const LimitsPage& p) {
    if (p.pageCount == 0 || p.pageCount > 32 || p.page >= p.pageCount) return false;
    const LimitsInfo& i = limits_.info;
    const bool same = started_ && static_cast<uint8_t>(i.source) == p.source &&
                      static_cast<uint8_t>(i.error) == p.error && i.version == p.version && i.crc == p.crc &&
                      pageCount_ == p.pageCount;
    if (!same) {
        reset();
        started_ = true;
        pageCount_ = p.pageCount;
        limits_.info.source = static_cast<LimitsSource>(p.source);
        limits_.info.error = static_cast<LimitsError>(p.error);
        limits_.info.version = p.version;
        limits_.info.crc = p.crc;
    }
    if (p.kind == LimitsPageKind::Channels) {
        if (p.first + p.count > kChannelCount) return false;
        for (uint8_t k = 0; k < p.count; ++k) limits_.chan[p.first + k] = p.chan[k];
    } else if (p.kind == LimitsPageKind::Keys) {
        if (p.page != 0 || p.keyCount != limitsKeyCount() || p.redlineCount > kMaxRedlines) return false;  // other key table
        for (uint8_t k = 0; k < p.keyCount; ++k) setLimitsKeyRaw(limits_.cfg, k, p.key[k]);
        limits_.redlineCount = p.redlineCount;
        haveKeys_ = true;
    } else {
        if (p.first + p.count > kMaxRedlines) return false;
        for (uint8_t k = 0; k < p.count; ++k) {
            Redline r = p.redline[k];
            r.owner = "";
            for (size_t b = 0; b < kRedlineCount; ++b) {
                if (sameSide(kRedlines[b], r)) {
                    r.owner = kRedlines[b].owner;
                    break;
                }
            }
            limits_.redlines[p.first + k] = r;
        }
    }
    got_ |= 1u << p.page;
    const bool was = complete_;
    complete_ = haveKeys_ && got_ == ((pageCount_ >= 32) ? 0xFFFFFFFFu : ((1u << pageCount_) - 1u)) &&
                pageCount_ == 1 + redlinePages(limits_.redlineCount) + kChannelPages;
    return complete_ && !was;
}

size_t writeLimitsPayload(const LimitsPage& p, uint8_t* buf, size_t cap) {
    Writer w(buf, cap);
    writeLimitsBody(w, p);
    return w.ok() ? w.pos() : 0;
}

size_t encodeLimitsPage(const Header& hdr, const LimitsPage& p, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Limits;
    Writer w(buf, cap);
    beginFrame(w, h);
    writeLimitsBody(w, p);
    return endFrame(w);
}

bool decodeLimitsPage(const uint8_t* p, size_t n, LimitsPage& out) {
    Reader r(p, n);
    out = emptyLimitsPage();
    out.source = r.u8();
    out.error = r.u8();
    out.version = r.u16();
    out.crc = r.u32();
    out.page = r.u8();
    out.pageCount = r.u8();
    const uint8_t kind = r.u8();
    if (kind > static_cast<uint8_t>(LimitsPageKind::Channels)) return false;
    out.kind = static_cast<LimitsPageKind>(kind);
    if (out.kind == LimitsPageKind::Channels) {
        out.first = r.u8();
        out.count = r.u8();
        if (out.count > kChannelsPerPage) return false;
        for (uint8_t i = 0; i < out.count; ++i) {
            ChannelSetup& c = out.chan[i];
            c.min = r.f32();
            c.max = r.f32();
            c.nomLow = r.f32();
            c.nomHigh = r.f32();
            c.nomStates = r.u16();
            const uint8_t ref = r.u8();
            if (ref > static_cast<uint8_t>(PressureRef::Gauge)) return false;
            c.reference = static_cast<PressureRef>(ref);
        }
    } else if (out.kind == LimitsPageKind::Keys) {
        out.keyCount = r.u8();
        if (out.keyCount > kLimitsMaxKeys) return false;
        for (uint8_t i = 0; i < out.keyCount; ++i) out.key[i] = r.u32();
        out.redlineCount = r.u8();
    } else {
        out.first = r.u8();
        out.count = r.u8();
        if (out.count > kLimitsPerPage) return false;
        for (uint8_t i = 0; i < out.count; ++i) {
            Redline& rl = out.redline[i];
            rl.channel = r.u8();
            rl.low = r.f32();
            rl.high = r.f32();
            rl.states = r.u16();
            rl.persistMs = r.u16();
            rl.persistStartMs = r.u16();
            const uint8_t f = r.u8();
            rl.placeholder = (f & kRlPlaceholder) != 0;
            rl.bypassed = (f & kRlBypassed) != 0;
            rl.owner = nullptr;
            if (rl.channel >= kChannelCount) return false;
        }
    }
    return r.ok() && r.atEnd() && out.pageCount > 0 && out.page < out.pageCount;
}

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
    w.u16(t.actHealth);
    w.u8(t.vescFault[0]);
    w.u8(t.vescFault[1]);
    w.u32(t.groupWarn);
    w.f32(t.ft14LevelLps);
    w.u8(kChannelCount);
    for (uint8_t i = 0; i < kChannelCount; ++i) w.f32(t.value[i]);
    for (uint8_t i = 0; i < kChannelCount; ++i) w.u8(t.status[i]);
    w.u32(t.cmdToken);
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
    w.u32(a.token);
    return endFrame(w);
}

size_t encodeCommand(const Header& hdr, const Command& c, uint8_t* buf, size_t cap) {
    Header h = hdr;
    h.type = MsgType::Command;
    Writer w(buf, cap);
    beginFrame(w, h);
    w.u8(u8of(c.cmd));
    w.u32(c.arg);
    w.u32(c.token);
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
    t.actHealth = r.u16();
    t.vescFault[0] = r.u8();
    t.vescFault[1] = r.u8();
    t.groupWarn = r.u32();
    t.ft14LevelLps = r.f32();
    if (r.u8() != kChannelCount) return false;  // channel table out of step
    for (uint8_t i = 0; i < kChannelCount; ++i) t.value[i] = r.f32();
    for (uint8_t i = 0; i < kChannelCount; ++i) t.status[i] = r.u8();
    t.cmdToken = r.u32();
    return r.ok() && r.atEnd();
}

bool decodeEvent(const uint8_t* p, size_t n, Event& e) {
    Reader r(p, n);
    e.code = static_cast<EventCode>(r.u8());  // uint8_t-based enum: any byte is a valid value; unknown codes show as "Event N"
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
    a.token = r.u32();
    return r.ok() && r.atEnd();
}

bool decodeCommand(const uint8_t* p, size_t n, Command& c) {
    Reader r(p, n);
    c.cmd = static_cast<Cmd>(r.u8());  // uint8_t-based enum: an unknown command is answered AckResult::Unknown
    c.arg = r.u32();
    c.token = r.u32();
    return r.ok() && r.atEnd();
}

}  // namespace helios
