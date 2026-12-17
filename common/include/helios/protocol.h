// HELIOS 1 — link protocol between the PCU (pad) and the ground station.
//
// Transport: UDP over fiber Ethernet (100BASE-FX media converters).
//   PCU listens on port 5005 for commands and heartbeats.
//   Ground station listens on port 5006 for telemetry, events and acks.
//   The PCU sends to the address the last valid heartbeat came from.
//
// Every packet:
//   offset size
//   0      2    magic 0x48 0x31 ("H1")
//   2      1    protocol version (kProtocolVersion)
//   3      1    message type (MsgType)
//   4      4    sequence number, counts up per sender
//   8      4    sender time in ms since boot
//   12     2    payload length N
//   14     N    payload
//   14+N   4    CRC-32 over bytes 0 .. 13+N
// All numbers little-endian, floats IEEE-754 32-bit.
//
// Plain C++17, no heap, no Qt: the Teensy firmware uses this file too.
#pragma once

#include <cstddef>
#include <cstdint>

#include "helios/channels.h"
#include "helios/limits.h"
#include "helios/types.h"

namespace helios {

// 2: TVC servo commands + ZT-40 channels; 3: limits file status;
// 4: actuator health in Telemetry, Limits message, limit bypass;
// 5: Limits pages carry a kind and the channel ranges / nominal bands, more keys;
// 6: sensor list Rev A: 78 channels, sensor groups, redlines without a pair and with
//    a START hold time, channel pressure reference, group warnings, FT-14 cross-check.
// 7: wiring Rev B.1: abort reason OutputStageLost, act:: bits 11-14 (A20/A21);
//    SIM commands and the SIM flag removed (layout unchanged).
// 8: watchdog latch Rev B.2: act::WdtLatched (bit 15), input 10 WDT_OK (layout unchanged).
// 9: SD log rule: abort reason SdLogLost, AckResult::NoLog, check::SdLog (layout unchanged).
// 10: abort reason VescFault, check::VescOk (layout unchanged).
// 11: console lock: AckResult::NotOwner, from ARMED to PURGE only the console
//     that ARMED counts (layout unchanged).
// 12: replay guard: command token in Command, Ack and Telemetry (layout changed),
//     AckResult::StaleToken.
constexpr uint8_t kProtocolVersion = 12;
constexpr uint16_t kPcuPort = 5005;
constexpr uint16_t kGroundPort = 5006;
constexpr size_t kHeaderSize = 14;
constexpr size_t kCrcSize = 4;
constexpr size_t kMaxPacket = 1024;

enum class MsgType : uint8_t {
    Telemetry = 1,  // PCU -> ground, 50 Hz
    Event = 2,      // PCU -> ground, when something happens
    Ack = 3,        // PCU -> ground, answer to a command
    Limits = 4,     // PCU -> ground, the limits in use, one page every 200 ms
    Command = 16,   // ground -> PCU
    Heartbeat = 17, // ground -> PCU, 20 Hz
};

struct Header {
    MsgType type = MsgType::Telemetry;
    uint32_t seq = 0;
    uint32_t timeMs = 0;
};

// The sender restarted: its time since boot (Header::timeMs) went back by more
// than kRestartBackMs. Modular, so the 49.7-day wrap of the counter is not a
// restart, and a packet the network delayed a little is not either. The
// console uses it to tell a PCU restart (brown-out, crash) from a link drop.
constexpr uint32_t kRestartBackMs = 1000;
inline bool senderRestarted(uint32_t lastMs, uint32_t nowMs) {
    const uint32_t back = lastMs - nowMs;
    return back > kRestartBackMs && back < 0x80000000u;
}

struct Telemetry {
    State state = State::Safe;
    AbortReason abortReason = AbortReason::None;
    uint8_t abortChannel = kNoChannel;
    uint8_t stageSeconds = 1;
    int32_t tMs = 0;          // time from T0 (negative during the count)
    uint16_t outputs = 0;     // commanded outputs, bit per out::
    uint16_t inputs = 0;      // bit per in::
    uint16_t flags = 0;       // flag::
    uint16_t checks = 0;      // check::
    float pumpCmdKrpm[2] = {0, 0};
    float tvcCmdDeg[2] = {0, 0};
    // Limits in use (helios/limits.h): LimitsSource, LimitsError, file
    // "version", line of the first error, CRC-32 of the file.
    uint8_t limitsSource = 0;
    uint8_t limitsError = 0;
    uint16_t limitsVersion = 0;
    uint16_t limitsLine = 0;
    uint32_t limitsCrc = 0;
    // Actuators (firmware drivers/actuators.cpp): act:: bits and the VESC
    // fault codes (0 = none). Reports only, they never abort.
    uint16_t actHealth = 0;
    uint8_t vescFault[2] = {0, 0};
    // Redundant sensors that disagree for vote.warn_ms: bit per group (grp::).
    uint32_t groupWarn = 0;
    // LOX flow from the LT-06 level fall (cross-check of the calculated FT-14).
    float ft14LevelLps = 0;
    // The token the next ARM / PRESSURIZE / FIRE / SET STAGE / output ON must
    // carry (see Command::token). Not in the SD log.
    uint32_t cmdToken = 0;
    float value[kChannelCount] = {};
    uint8_t status[kChannelCount] = {};  // ChannelStatus
};

struct Event {
    EventCode code = EventCode::StateChanged;
    uint8_t channel = kNoChannel;
    uint16_t arg = 0;
    float value = 0;
};

struct Command {
    Cmd cmd = Cmd::Abort;
    uint32_t arg = 0;
    // Replay guard (version 12): the PCU's command token from its newest
    // Telemetry or Ack (CommandTokenTracker). The token changes with every command the PCU runs, so
    // an old datagram played back later carries a stale one and is refused
    // (AckResult::StaleToken) when commandNeedsToken().
    uint32_t token = 0;
};

// Commands that start something or change the plan need the current token;
// those that only make the stand safer (ABORT, HOLD, SAFE, an output OFF)
// run whatever token they carry, so a console never waits to stop.
inline bool commandNeedsToken(const Command& c) {
    switch (c.cmd) {
        case Cmd::Arm:
        case Cmd::Pressurize:
        case Cmd::Fire:
        case Cmd::SetStage: return true;
        case Cmd::SetOutput: return (c.arg & 1u) != 0;  // ON
        default: return false;
    }
}

struct Ack {
    uint32_t commandSeq = 0;
    Cmd cmd = Cmd::Abort;
    AckResult result = AckResult::Ok;
    uint32_t token = 0;  // the PCU's command token now (version 12)
};

// The console's copy of the PCU's command token, kept from the newest PCU
// packet by its sequence number: a Telemetry reordered behind a newer Ack must
// not bring back an older token. A packet more than kTokenReorderWindow behind
// is not a reordered one (a fiber reorders a few packets at most): the PCU has
// restarted and counts from 0 again. That covers a restart the console cannot
// see from the clock (kRestartBackMs or less back, see senderRestarted) once
// the old boot had sent more than 64 packets. After fewer (a restart in the
// PCU's first second) its first packets look reordered; the PCU's StaleToken
// answer to the console's own command then carries the token (takeAck), so
// one press is refused and the next goes through.
constexpr uint32_t kTokenReorderWindow = 64;
struct CommandTokenTracker {
    bool have = false;
    uint32_t token = 0;
    uint32_t seq = 0;  // the PCU packet that gave it
    void forget() { have = false; }
    void take(uint32_t newToken, uint32_t pcuSeq) {
        const uint32_t behind = seq - pcuSeq;  // modular: a newer packet is "far behind"
        if (have && behind != 0 && behind <= kTokenReorderWindow) return;
        have = true;
        token = newToken;
        seq = pcuSeq;
    }
    // An Ack. ownCommand: it answers a command this console sent and still
    // waits for. A StaleToken answer to it is the PCU's token now, whatever
    // its sequence number says.
    void takeAck(const Ack& a, uint32_t pcuSeq, bool ownCommand) {
        if (ownCommand && a.result == AckResult::StaleToken) have = false;
        take(a.token, pcuSeq);
    }
};

// The limits the PCU uses, so the console can draw them without a copy of
// the file. Split in pages that each fit one packet:
//   page 0          every non-redline key (limitsKeyRaw), the redline count
//   then            up to kLimitsPerPage redlines a page
//   then            up to kChannelsPerPage channel setups (range, nominal) a page
// Every page carries the source, error, version and CRC of the limits, so the
// console only puts together pages of the same limits.
constexpr uint8_t kLimitsPerPage = 16;
constexpr uint8_t kChannelsPerPage = 20;
constexpr uint8_t kLimitsMaxKeys = 128;

enum class LimitsPageKind : uint8_t { Keys = 0, Redlines = 1, Channels = 2 };

struct LimitsPage {
    uint8_t source = 0;  // LimitsSource
    uint8_t error = 0;   // LimitsError
    uint16_t version = 0;
    uint32_t crc = 0;
    uint8_t page = 0;
    uint8_t pageCount = 0;
    LimitsPageKind kind = LimitsPageKind::Keys;
    // page 0
    uint8_t keyCount = 0;
    uint32_t key[kLimitsMaxKeys] = {};
    uint8_t redlineCount = 0;
    // Redlines and Channels pages
    uint8_t first = 0;  // index of redline[0] / chan[0] in the full list
    uint8_t count = 0;
    Redline redline[kLimitsPerPage] = {};  // owner = nullptr on the wire
    ChannelSetup chan[kChannelsPerPage] = {};
};

uint8_t limitsPageCount(const Limits& l);
// false if page >= limitsPageCount(l).
bool makeLimitsPage(const Limits& l, uint8_t page, LimitsPage& out);

// Puts the pages back together. A page of other limits (new CRC, version,
// source or error) starts over.
class LimitsAssembler {
public:
    // Returns true when this page completed the set.
    bool add(const LimitsPage& p);
    bool complete() const { return complete_; }
    // Valid once complete(). Redline owners come from kRedlines where the
    // channel and side match, else "".
    const Limits& limits() const { return limits_; }
    void reset();

private:
    Limits limits_;
    uint32_t got_ = 0;  // bit per page
    uint8_t pageCount_ = 0;
    bool haveKeys_ = false;
    bool started_ = false;
    bool complete_ = false;
};

// Encoders return the packet size, or 0 if buf is too small.
size_t encodeTelemetry(const Header& h, const Telemetry& t, uint8_t* buf, size_t cap);
size_t encodeEvent(const Header& h, const Event& e, uint8_t* buf, size_t cap);
size_t encodeAck(const Header& h, const Ack& a, uint8_t* buf, size_t cap);
size_t encodeCommand(const Header& h, const Command& c, uint8_t* buf, size_t cap);
size_t encodeHeartbeat(const Header& h, uint8_t* buf, size_t cap);
size_t encodeLimitsPage(const Header& h, const LimitsPage& p, uint8_t* buf, size_t cap);
// The payload alone (the SD log stores it in a Limits record).
size_t writeLimitsPayload(const LimitsPage& p, uint8_t* buf, size_t cap);

enum class DecodeError : uint8_t { None, TooShort, BadMagic, BadVersion, BadLength, BadCrc, BadPayload };

// Checks magic, version, length and CRC. On success sets the header and
// points payload/payloadLen into buf.
DecodeError decodeFrame(const uint8_t* buf, size_t len, Header& h, const uint8_t*& payload,
                        size_t& payloadLen);

bool decodeTelemetry(const uint8_t* p, size_t n, Telemetry& t);
bool decodeEvent(const uint8_t* p, size_t n, Event& e);
bool decodeAck(const uint8_t* p, size_t n, Ack& a);
bool decodeCommand(const uint8_t* p, size_t n, Command& c);
bool decodeLimitsPage(const uint8_t* p, size_t n, LimitsPage& out);

}  // namespace helios
