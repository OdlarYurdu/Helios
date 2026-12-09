// HELIOS 1 — on-board SD log: binary record format, RAM ring and reader.
//
// The PCU writes every sample (1 kHz) to the SD card. The ground station's
// CSV is only the 50 Hz backup copy. This file is the format both sides use:
// the Teensy writes it, tools/helios1-logdecode turns it into CSV.
//
// Record layout (all little-endian, floats IEEE-754 32-bit):
//   offset size
//   0      2    magic 0x48 0x4C ("HL")
//   2      1    record type (LogType)
//   3      1    reserved, 0
//   4      2    payload length N (<= kLogMaxPayload)
//   6      4    time in microseconds since boot (wraps after ~71 min)
//   10     N    payload
//   10+N   4    CRC-32 over bytes 0 .. 9+N, seeded with the session id
//
// The first record of a file is FileHeader, CRC seeded with 0. It carries the
// session id (random per boot). Every later record's CRC is seeded with that
// id, so stale records left on a re-used card from an older run never pass the
// check. A broken record is skipped and the reader searches for the next magic.
//
// Plain C++17, no heap, no Qt: runs on the Teensy and on the host.
#pragma once

#include <cstddef>
#include <cstdint>

#include "helios/protocol.h"

namespace helios {

// 1: first version. 2: Sample has the actuator health (actHealth,
// vescFault); new Limits record. 3: Limits records are protocol v5 pages
// (page kind, channel ranges and nominal bands, more keys). The reader takes
// all three; format 2 Limits records are not decoded (other page layout).
// 4: sensor list Rev B (78 channels): Sample adds groupWarn and the FT-14
// level-derived flow; Limits records are protocol v6 pages. Older logs have
// another channel table, so the reader takes format 4 only; decode them with
// the helios1-logdecode of the release that wrote them (v0.7.x).
constexpr uint16_t kLogFormatVersion = 4;
constexpr uint16_t kLogFormatMin = 4;
constexpr size_t kLogRecordHeader = 10;
constexpr size_t kLogRecordCrc = 4;
constexpr size_t kLogMaxPayload = 2048;
constexpr size_t kLogMaxRecord = kLogRecordHeader + kLogMaxPayload + kLogRecordCrc;
constexpr size_t kLogSector = 512;      // SD write unit
constexpr size_t kLogTagSize = 12;      // channel tag, zero padded
constexpr size_t kLogMaxRawWords = 480; // int32 values in one RawAdc record

enum class LogType : uint8_t {
    FileHeader = 1,  // format, session id, channel table
    Sample = 2,      // one sequencer tick: state + all channel values (Telemetry layout)
    Event = 3,       // sequencer event
    Command = 4,     // command received from the ground station and its result
    RawAdc = 5,      // block of raw ADC codes from one chip (sensor drivers)
    Overrun = 6,     // records lost because the RAM ring was full
    Text = 7,        // free text (boot messages, SD errors)
    Link = 8,        // link statistics, once a second
    Limits = 9,      // one LimitsPage (protocol.h): the limits in use, at boot and once a minute
};

struct LogFileHeader {
    uint16_t formatVersion = kLogFormatVersion;
    uint8_t protocolVersion = kProtocolVersion;
    uint8_t channelCount = kChannelCount;
    uint32_t sessionId = 0;
    uint32_t unixTime = 0;      // 0 if the RTC is not set
    char firmware[16] = {};     // e.g. git hash, zero padded
    char tags[kChannelCount][kLogTagSize] = {};
};

struct LogCommand {
    uint32_t seq = 0;      // ground station sequence number
    uint32_t fromIp = 0;   // sender, IPv4 in network order as 4 bytes a.b.c.d -> a | b<<8 ...
    Command cmd;
    AckResult result = AckResult::Ok;
};

struct LogLink {
    uint32_t rxGood = 0;      // valid packets received
    uint32_t rxBad = 0;       // dropped: bad magic/version/length/CRC
    uint32_t heartbeats = 0;
    uint32_t txPackets = 0;
    uint32_t txFailed = 0;
    uint32_t maxHeartbeatGapMs = 0;  // since the last Link record
};

struct LogRawAdc {
    uint8_t device = 0;       // driver-defined chip number
    uint8_t channels = 0;     // values per sample
    uint16_t samples = 0;     // samples in this block
    uint32_t firstIndex = 0;  // running sample counter of the first one
    const int32_t* data = nullptr;  // channels * samples values, sample-major
};

// ---------------------------------------------------------------- writer ----
//
// Ring of whole 512-byte sectors in a buffer the caller owns (on the Teensy:
// DMAMEM). Records are appended whole or not at all; a full ring drops the
// record and counts it, and an Overrun record is written as soon as there is
// room again. The SD side takes finished sectors one at a time.
//
// Not thread-safe: call everything from the same loop.
class LogWriter {
public:
    // buf must hold a multiple of kLogSector bytes, at least 4 sectors.
    LogWriter(uint8_t* buf, size_t bytes);

    // Starts a new file: clears the ring and writes the FileHeader.
    void begin(const LogFileHeader& h, uint32_t tUs);

    bool sample(uint32_t tUs, uint32_t tickMs, const Telemetry& t);
    bool event(uint32_t tUs, const Event& e);
    bool command(uint32_t tUs, const LogCommand& c);
    bool rawAdc(uint32_t tUs, const LogRawAdc& r);
    bool link(uint32_t tUs, const LogLink& l);
    bool limits(uint32_t tUs, const LimitsPage& p);
    bool text(uint32_t tUs, const char* msg);

    // Finished sectors waiting for the card.
    size_t sectorsReady() const { return full_; }
    // The oldest finished sector (kLogSector bytes), or nullptr.
    const uint8_t* frontSector() const;
    void popSector();

    // Pads the sector being filled with zeros so it can be written (before
    // closing the file). Returns false if nothing was pending.
    bool padSector();

    uint32_t droppedRecords() const { return droppedTotal_; }
    size_t freeBytes() const;
    size_t capacity() const { return cap_; }
    uint32_t sessionId() const { return session_; }

private:
    bool append(LogType type, uint32_t tUs, const uint8_t* payload, size_t n);
    bool put(LogType type, uint32_t tUs, const uint8_t* payload, size_t n);
    void writeBytes(const uint8_t* p, size_t n);

    uint8_t* buf_;
    size_t cap_;
    size_t sectors_;
    size_t head_ = 0;  // write position in bytes
    size_t tail_ = 0;  // first sector not yet taken, in sectors
    size_t full_ = 0;  // finished sectors
    uint32_t session_ = 0;
    uint32_t droppedPending_ = 0;
    uint32_t droppedTotal_ = 0;
};

// ---------------------------------------------------------------- reader ----

struct LogRecord {
    LogType type = LogType::Text;
    uint32_t tUs = 0;
    const uint8_t* payload = nullptr;
    size_t len = 0;
};

// Finds the next valid record in buf starting at *pos. Skips junk and broken
// records. sessionId: 0 to look for a FileHeader, else the id from it.
// Returns false if no complete valid record starts before buf+len; then *pos
// is where the caller should resume once more data is available.
// final = true: buf ends at the end of the file, so a record cut short there
// is junk and skipped (then *pos = len on false).
bool logNextRecord(const uint8_t* buf, size_t len, size_t* pos, uint32_t sessionId, LogRecord& r,
                   bool final = false);

bool logDecodeFileHeader(const LogRecord& r, LogFileHeader& h);
bool logDecodeSample(const LogRecord& r, uint32_t& tickMs, Telemetry& t);
bool logDecodeEvent(const LogRecord& r, Event& e);
bool logDecodeCommand(const LogRecord& r, LogCommand& c);
bool logDecodeLink(const LogRecord& r, LogLink& l);
bool logDecodeLimits(const LogRecord& r, LimitsPage& p);
bool logDecodeOverrun(const LogRecord& r, uint32_t& lost);
// Copies at most cap-1 characters and terminates.
bool logDecodeText(const LogRecord& r, char* out, size_t cap);
// values must hold kLogMaxRawWords.
bool logDecodeRawAdc(const LogRecord& r, LogRawAdc& meta, int32_t* values);

const char* logTypeName(LogType t);

}  // namespace helios
