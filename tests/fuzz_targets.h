// Fuzz targets: every decoder that reads bytes from outside the PCU (the
// link, the limits file on the SD card, the SD log on the PC). Each one takes
// any bytes and must not crash, read out of bounds or loop; the few results
// that can be checked are checked with HELIOS_FUZZ_REQUIRE (abort on fail).
//
// Used twice:
//   - tests/test_link_log.cpp and tests/test_limits.cpp run them on many
//     mutated copies of valid input with a fixed seed (every ctest run, and
//     under ASan/UBSan in CI);
//   - tests/fuzz/*.cpp wrap them for libFuzzer (cmake -DHELIOS_FUZZ=ON, clang).
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "helios/limits.h"
#include "helios/protocol.h"
#include "helios/sdlog.h"

#define HELIOS_FUZZ_REQUIRE(cond)                                                   \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "fuzz check failed %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                           \
        }                                                                           \
    } while (0)

namespace helios {
namespace fuzz {

// One datagram as the PCU or the console gets it: the frame check, then the
// decoder the type names. The payload decoders are also run on the bytes as
// they are, since the CRC stops nearly every mutation before them. Returns
// how many decoders accepted something.
inline size_t link(const uint8_t* d, size_t n) {
    size_t ok = 0;
    Telemetry t;
    Event e;
    Ack a;
    Command c;
    LimitsPage p;
    ok += decodeTelemetry(d, n, t) ? 1u : 0u;
    ok += decodeEvent(d, n, e) ? 1u : 0u;
    ok += decodeAck(d, n, a) ? 1u : 0u;
    ok += decodeCommand(d, n, c) ? 1u : 0u;
    if (decodeLimitsPage(d, n, p)) {
        ++ok;
        LimitsAssembler as;
        as.add(p);
        if (as.complete()) ok += as.limits().redlineCount > 0 ? 1u : 0u;
    }

    Header h;
    const uint8_t* pl = nullptr;
    size_t pn = 0;
    if (decodeFrame(d, n, h, pl, pn) != DecodeError::None) return ok;
    HELIOS_FUZZ_REQUIRE(pl != nullptr && pl >= d && pn <= n && pl + pn <= d + n);
    ++ok;
    switch (h.type) {
        case MsgType::Telemetry: ok += decodeTelemetry(pl, pn, t) ? 1u : 0u; break;
        case MsgType::Event: ok += decodeEvent(pl, pn, e) ? 1u : 0u; break;
        case MsgType::Ack: ok += decodeAck(pl, pn, a) ? 1u : 0u; break;
        case MsgType::Command: ok += decodeCommand(pl, pn, c) ? 1u : 0u; break;
        case MsgType::Limits: ok += decodeLimitsPage(pl, pn, p) ? 1u : 0u; break;
        case MsgType::Heartbeat: break;
    }
    return ok;
}

// A limits file from the SD card. Whatever the text, the result is either
// accepted or an error with a line number inside the text.
inline size_t limitsText(const uint8_t* d, size_t n) {
    Limits l;
    const LimitsResult r = parseLimits(reinterpret_cast<const char*>(d), n, l);
    HELIOS_FUZZ_REQUIRE(std::memchr(r.key, 0, sizeof r.key) != nullptr);  // key is terminated
    size_t lines = 1;
    for (size_t i = 0; i < n; ++i) lines += d[i] == '\n' ? 1u : 0u;
    HELIOS_FUZZ_REQUIRE(r.line <= lines);
    return r.ok() ? 1u : 0u;
}

// Every log payload decoder on one record body.
inline size_t logPayload(LogType type, const uint8_t* d, size_t n) {
    LogRecord r;
    r.type = type;
    r.payload = d;
    r.len = n;
    size_t ok = 0;
    LogFileHeader fh;
    uint32_t tick = 0, lost = 0;
    Telemetry t;
    Event e;
    LogCommand c;
    LogLink l;
    LimitsPage p;
    char text[64];
    LogRawAdc meta;
    static int32_t values[kLogMaxRawWords];
    ok += logDecodeFileHeader(r, fh) ? 1u : 0u;
    ok += logDecodeSample(r, tick, t) ? 1u : 0u;
    ok += logDecodeEvent(r, e) ? 1u : 0u;
    ok += logDecodeCommand(r, c) ? 1u : 0u;
    ok += logDecodeLink(r, l) ? 1u : 0u;
    ok += logDecodeLimits(r, p) ? 1u : 0u;
    ok += logDecodeOverrun(r, lost) ? 1u : 0u;
    if (logDecodeText(r, text, sizeof text)) {
        ++ok;
        HELIOS_FUZZ_REQUIRE(std::memchr(text, 0, sizeof text) != nullptr);
    }
    if (logDecodeRawAdc(r, meta, values)) {
        ++ok;
        HELIOS_FUZZ_REQUIRE(static_cast<size_t>(meta.channels) * meta.samples <= kLogMaxRawWords);
    }
    return ok;
}

// A log file as helios1-logdecode and the console replay read it: find the
// header, then every record, decoding each. The reader must always move
// forward and stay inside the buffer.
inline size_t logFile(const uint8_t* d, size_t n) {
    size_t ok = 0;
    uint32_t session = 0;
    size_t pos = 0;
    LogRecord r;
    for (size_t guard = 0; guard <= n + 1; ++guard) {
        const size_t before = pos;
        if (!logNextRecord(d, n, &pos, session, r, true)) {
            HELIOS_FUZZ_REQUIRE(pos <= n);
            return ok;
        }
        HELIOS_FUZZ_REQUIRE(pos > before && pos <= n);
        HELIOS_FUZZ_REQUIRE(r.payload >= d && r.payload + r.len <= d + n);
        ++ok;
        LogFileHeader fh;
        if (session == 0 && logDecodeFileHeader(r, fh)) session = fh.sessionId;
        ok += logPayload(r.type, r.payload, r.len);
    }
    HELIOS_FUZZ_REQUIRE(false);  // the reader did not move forward
    return ok;
}

// Small fixed-seed generator for the deterministic runs (xorshift32).
struct Rng {
    uint32_t s = 0x9E3779B9u;
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    uint32_t below(uint32_t n) { return n ? next() % n : 0; }
};

// Changes a copy of seed in place: flips bits, sets bytes to edge values,
// copies runs over, cuts or grows the end. len is updated, at most cap.
inline void mutate(Rng& g, uint8_t* buf, size_t& len, size_t cap) {
    static const uint8_t kEdge[] = {0x00, 0x01, 0x7F, 0x80, 0xFF, '0', '-', '.', 'e', 'x', '\n', '=', ','};
    const uint32_t edits = 1 + g.below(4);
    for (uint32_t k = 0; k < edits; ++k) {
        switch (g.below(6)) {
            case 0:
                if (len) buf[g.below(static_cast<uint32_t>(len))] ^= static_cast<uint8_t>(1u << g.below(8));
                break;
            case 1:
                if (len) buf[g.below(static_cast<uint32_t>(len))] = kEdge[g.below(sizeof kEdge)];
                break;
            case 2:
                if (len) buf[g.below(static_cast<uint32_t>(len))] = static_cast<uint8_t>(g.next());
                break;
            case 3:  // cut
                len = g.below(static_cast<uint32_t>(len) + 1);
                break;
            case 4:  // grow with junk
                while (len < cap && g.below(8) != 0) buf[len++] = static_cast<uint8_t>(g.next());
                break;
            default:  // copy a run inside the buffer
                if (len > 2) {
                    const size_t from = g.below(static_cast<uint32_t>(len));
                    const size_t to = g.below(static_cast<uint32_t>(len));
                    const size_t run = g.below(static_cast<uint32_t>(len - (from > to ? from : to)) + 1);
                    std::memmove(buf + to, buf + from, run);
                }
                break;
        }
    }
}

}  // namespace fuzz
}  // namespace helios
