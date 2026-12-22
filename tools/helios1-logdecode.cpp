// helios1-logdecode — turns a PCU SD log (LOGnnnn.H1L) into CSV files.
//
//   helios1-logdecode [--scan-all] LOG0001.H1L [out-prefix]
//   helios1-logdecode --write-limits helios1-limits.txt
//
// Writes <prefix>_samples.csv (one row per logged tick, every channel),
// <prefix>_events.csv (events, commands, link stats, text, overruns,
// actuator health changes, the limits in use), <prefix>_limits.csv (every
// abort limit the PCU used, with BYPASS marks), <prefix>_ranges.csv (sensor
// range and nominal band of every channel) and, if the drivers logged any,
// <prefix>_raw.csv (raw ADC codes).
// <prefix> defaults to the input name without its extension.
//
// The file is read in chunks, so a 1 GB pre-allocated log after a power cut
// is fine: broken or stale records are skipped, and reading stops after
// 16 MB with no valid record (the unused, pre-allocated tail).
//
// --scan-all reads to the end instead: for a raw image of the whole card
// (dd), to recover data written after the last sync before a power cut. Each
// new file header found starts a new session (a "header" row in _events.csv).
//
// --write-limits writes the built-in limits as a limits file for the SD card
// (version 1, with its CRC), e.g. to start config/helios1-limits.txt.
//
// Plain C++17, no Qt: builds in both CI jobs.

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "helios/io.h"
#include "helios/limits.h"
#include "helios/sdlog.h"

using namespace helios;

namespace {

const char* eventName(EventCode c) {
    switch (c) {
        case EventCode::StateChanged: return "StateChanged";
        case EventCode::Aborted: return "Aborted";
        case EventCode::CommandRejected: return "CommandRejected";
        case EventCode::SensorFault: return "SensorFault";
        case EventCode::SensorRecovered: return "SensorRecovered";
        case EventCode::PairDisagree: return "PairDisagree";
        case EventCode::PrechargeDone: return "PrechargeDone";
        case EventCode::HeartbeatLost: return "HeartbeatLost";
        case EventCode::HeartbeatBack: return "HeartbeatBack";
        case EventCode::StageSet: return "StageSet";
        case EventCode::OutputSet: return "OutputSet";
        case EventCode::LimitBypassed: return "LimitBypassed";
        case EventCode::FlowMismatch: return "FlowMismatch";
        case EventCode::ManualOff: return "ManualOff";
    }
    return "Unknown";
}

// Names from the file itself (firmware, channel tags). A damaged record must not
// put a comma, a line end or a control byte into the CSV.
template <size_t N>
std::string fileText(const char (&raw)[N]) {
    std::string s;
    for (size_t i = 0; i < N && raw[i] != '\0'; ++i) {
        const char c = raw[i];
        s += c > ' ' && c < 0x7F && c != ',' && c != '"' ? c : (c == ' ' ? ' ' : '?');
    }
    return s;
}

std::string eventDetail(const Event& e) {
    char b[160];
    switch (e.code) {
        case EventCode::StateChanged:
            std::snprintf(b, sizeof b, "%s", stateName(static_cast<State>(e.arg)));
            break;
        case EventCode::Aborted:
            std::snprintf(b, sizeof b, "%s%s%s", abortReasonText(static_cast<AbortReason>(e.arg)),
                          e.channel < kChannelCount ? " " : "",
                          e.channel < kChannelCount ? kChannels[e.channel].tag : "");
            break;
        case EventCode::CommandRejected:
            std::snprintf(b, sizeof b, "%s: %s", cmdName(static_cast<Cmd>(e.arg)),
                          ackResultText(static_cast<AckResult>(static_cast<int>(e.value))));
            break;
        case EventCode::LimitBypassed:
            std::snprintf(b, sizeof b, "BYPASS %s: abort limit OFF (limits file: sensor not fitted)",
                          e.channel < kChannelCount ? kChannels[e.channel].tag : "?");
            break;
        case EventCode::PairDisagree:
            std::snprintf(b, sizeof b, "%s: sensors disagree (spread %g)",
                          e.arg < kGroupCount ? kGroups[e.arg].tag : "?", static_cast<double>(e.value));
            break;
        case EventCode::FlowMismatch:
            std::snprintf(b, sizeof b, "FT-14 vs LT-06 level: %g L/s from the level", static_cast<double>(e.value));
            break;
        case EventCode::ManualOff: {
            std::string tags;
            for (uint8_t i = 0; i < out::COUNT; ++i) {
                if (!(e.arg & (1u << i))) continue;
                if (!tags.empty()) tags += ' ';
                tags += kOutputs[i].tag;
            }
            std::snprintf(b, sizeof b, "check-out outputs OFF: %s (%s)", tags.c_str(),
                          manualOffReasonText(static_cast<ManualOffReason>(static_cast<int>(e.value))));
            break;
        }
        default:
            std::snprintf(b, sizeof b, "%s arg=%u value=%g",
                          e.channel < kChannelCount ? kChannels[e.channel].tag : "-",
                          static_cast<unsigned>(e.arg), static_cast<double>(e.value));
            break;
    }
    return b;
}

// "VESC 1 (LOX pump) fault: FET over temperature; TVC servo 1 ..." or "OK".
std::string healthText(uint16_t bits, const uint8_t vescFault[2]) {
    std::string out;
    for (int b = 0; b < act::kBits; ++b) {
        const uint16_t m = static_cast<uint16_t>(1u << b);
        if (!(bits & m)) continue;
        if (!out.empty()) out += "; ";
        out += actuatorBitText(m);
        if (m == act::Vesc1Fault || m == act::Vesc2Fault) {
            out += ": ";
            out += vescFaultText(vescFault[m == act::Vesc1Fault ? 0 : 1]);
        }
    }
    return out.empty() ? "OK" : out;
}

std::string bypassList(const Limits& l) {
    std::string out;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        if (!l.redlines[i].bypassed) continue;
        if (!out.empty()) out += " ";
        out += kChannels[l.redlines[i].channel].tag;
    }
    return out;
}

std::string limitNumber(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", static_cast<double>(v));
    return b;
}

std::string ipText(uint32_t ip) {
    char b[20];
    std::snprintf(b, sizeof b, "%u.%u.%u.%u", ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, ip >> 24);
    return b;
}

// Microseconds since boot without the 32-bit wrap.
struct Clock {
    uint64_t base = 0;
    uint32_t last = 0;
    bool any = false;
    double seconds(uint32_t tUs) {
        if (any && tUs < last && last - tUs > 0x80000000u) base += 0x100000000ull;
        last = tUs;
        any = true;
        return static_cast<double>(base + tUs) / 1e6;
    }
};

}  // namespace

static int writeBuiltInLimits(const char* path) {
    static char text[helios::kMaxLimitsFileBytes];
    const size_t n = helios::writeLimits(helios::builtInLimits(), 1, text, sizeof text);
    FILE* f = n == 0 ? nullptr : std::fopen(path, "wb");
    if (!f) {
        std::fprintf(stderr, "Cannot write %s\n", path);
        return 1;
    }
    const bool ok = std::fwrite(text, 1, n, f) == n;
    if (std::fclose(f) != 0 || !ok) {
        std::fprintf(stderr, "Cannot write %s\n", path);
        return 1;
    }
    std::printf("Wrote the built-in limits to %s\n", path);
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--write-limits") == 0) return writeBuiltInLimits(argv[2]);
    bool scanAll = false;
    if (argc > 1 && std::strcmp(argv[1], "--scan-all") == 0) {
        scanAll = true;
        --argc;
        ++argv;
    }
    if (argc < 2 || argc > 3 || std::strcmp(argv[1], "-h") == 0 || std::strcmp(argv[1], "--help") == 0) {
        std::fprintf(stderr,
                     "usage: helios1-logdecode [--scan-all] LOG0001.H1L [out-prefix]\n"
                     "       helios1-logdecode --write-limits helios1-limits.txt\n");
        return 2;
    }
    const std::string inPath = argv[1];
    std::string prefix;
    if (argc == 3) {
        prefix = argv[2];
    } else {
        prefix = inPath;
        const size_t dot = prefix.find_last_of('.');
        const size_t slash = prefix.find_last_of("/\\");
        if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) prefix.resize(dot);
    }

    FILE* in = std::fopen(inPath.c_str(), "rb");
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", inPath.c_str());
        return 1;
    }
    FILE* samples = std::fopen((prefix + "_samples.csv").c_str(), "w");
    FILE* events = std::fopen((prefix + "_events.csv").c_str(), "w");
    FILE* raw = nullptr;  // opened on the first raw record
    FILE* limitsCsv = nullptr;  // opened on the first complete set of limits
    FILE* rangesCsv = nullptr;
    unsigned long badLimitsRecords = 0;  // e.g. format 2 pages (v0.6.0 firmware)
    if (!samples || !events) {
        std::fprintf(stderr, "cannot write %s_*.csv\n", prefix.c_str());
        return 1;
    }
    std::fprintf(events, "t_s,type,name,detail\n");

    constexpr size_t kChunk = 1u << 20;
    constexpr uint64_t kGiveUpBytes = 16ull << 20;
    std::vector<uint8_t> buf;
    buf.reserve(kChunk + kLogMaxRecord);
    std::vector<uint8_t> chunk(kChunk);

    uint32_t session = 0;
    Clock clock;
    uint64_t consumed = 0, lastGood = 0;
    unsigned long nSessions = 0, nSamples = 0, nEvents = 0, nRaw = 0, nLost = 0;
    bool eof = false;
    size_t pos = 0;
    std::vector<int32_t> rawValues(kLogMaxRawWords);
    LimitsAssembler limitsPages;
    bool haveLimits = false;
    LimitsInfo lastLimits;
    std::string bypassed;  // of the last limits seen
    bool haveHealth = false;
    uint16_t lastHealth = 0;
    uint8_t lastFault[2] = {0, 0};

    while (true) {
        if (!eof) {
            buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(pos));
            consumed += pos;
            pos = 0;
            const size_t got = std::fread(chunk.data(), 1, chunk.size(), in);
            buf.insert(buf.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
            if (got < chunk.size()) eof = true;
        }
        LogRecord r;
        while (logNextRecord(buf.data(), buf.size(), &pos, session, r, eof)) {
            lastGood = consumed + pos;
            const double t = clock.seconds(r.tUs);
            switch (r.type) {
                case LogType::FileHeader: {
                    LogFileHeader h;
                    if (!logDecodeFileHeader(r, h)) {
                        std::fprintf(stderr, "unsupported log header (format %u, %u channels; this tool: format %u, %u)\n",
                                     r.len >= 2 ? r.payload[0] : 0u, r.len >= 4 ? r.payload[3] : 0u,
                                     kLogFormatVersion, kChannelCount);
                        return 1;
                    }
                    if (h.sessionId == session) break;
                    const bool first = session == 0;
                    session = h.sessionId;
                    ++nSessions;
                    std::fprintf(events, "%.6f,header,session,%08" PRIx32 " protocol v%u firmware %s unix %" PRIu32 "\n",
                                 t, h.sessionId, h.protocolVersion, fileText(h.firmware).c_str(), h.unixTime);
                    if (!first) break;  // the CSV columns are already written
                    std::fprintf(samples, "t_s,tick_ms,state,abort_reason,abort_channel,stage_s,t_ms,outputs,inputs,"
                                          "flags,checks,pump1_krpm,pump2_krpm,tvc1_deg,tvc2_deg,"
                                          "act_health,vesc1_fault,vesc2_fault,group_warn,ft14_level_lps");
                    for (uint8_t i = 0; i < h.channelCount; ++i) {
                        std::fprintf(samples, ",%s", fileText(h.tags[i]).c_str());
                    }
                    for (uint8_t i = 0; i < h.channelCount; ++i) {
                        std::fprintf(samples, ",%s_status", fileText(h.tags[i]).c_str());
                    }
                    std::fprintf(samples, "\n");
                    break;
                }
                case LogType::Sample: {
                    uint32_t tick = 0;
                    Telemetry s;
                    if (!logDecodeSample(r, tick, s)) break;
                    ++nSamples;
                    std::fprintf(samples, "%.6f,%" PRIu32 ",%s,%s,%s,%u,%" PRId32 ",0x%04x,0x%04x,0x%04x,0x%04x,%g,%g,%g,%g",
                                 t, tick, stateName(s.state), abortReasonText(s.abortReason),
                                 s.abortChannel < kChannelCount ? kChannels[s.abortChannel].tag : "",
                                 s.stageSeconds, s.tMs, s.outputs, s.inputs, s.flags, s.checks,
                                 static_cast<double>(s.pumpCmdKrpm[0]), static_cast<double>(s.pumpCmdKrpm[1]),
                                 static_cast<double>(s.tvcCmdDeg[0]), static_cast<double>(s.tvcCmdDeg[1]));
                    std::fprintf(samples, ",0x%04x,%u,%u,0x%08" PRIx32 ",%g", s.actHealth, s.vescFault[0], s.vescFault[1],
                                 s.groupWarn, static_cast<double>(s.ft14LevelLps));
                    for (uint8_t i = 0; i < kChannelCount; ++i) std::fprintf(samples, ",%g", static_cast<double>(s.value[i]));
                    for (uint8_t i = 0; i < kChannelCount; ++i) std::fprintf(samples, ",%u", s.status[i]);
                    std::fprintf(samples, "\n");
                    // Actuator health: one events row each time it changes.
                    if (!haveHealth || s.actHealth != lastHealth || s.vescFault[0] != lastFault[0] ||
                        s.vescFault[1] != lastFault[1]) {
                        std::fprintf(events, "%.6f,actuators,health,%s\n", t, healthText(s.actHealth, s.vescFault).c_str());
                        haveHealth = true;
                        lastHealth = s.actHealth;
                        lastFault[0] = s.vescFault[0];
                        lastFault[1] = s.vescFault[1];
                    }
                    break;
                }
                case LogType::Limits: {
                    LimitsPage lp;
                    if (!logDecodeLimits(r, lp)) {
                        ++badLimitsRecords;
                        break;
                    }
                    if (!limitsPages.add(lp)) break;
                    const Limits l = limitsPages.limits();  // a copy: reset() below clears it
                    const bool same = haveLimits && l.info.crc == lastLimits.crc && l.info.version == lastLimits.version &&
                                      l.info.source == lastLimits.source && l.info.error == lastLimits.error;
                    limitsPages.reset();  // the next periodic copy completes again
                    if (same) break;
                    haveLimits = true;
                    lastLimits = l.info;
                    bypassed = bypassList(l);
                    std::fprintf(events, "%.6f,limits,in_use,%s version %u CRC %08" PRIX32 " %s%s%s\n", t,
                                 l.info.source == LimitsSource::File ? "file" : "built-in", l.info.version, l.info.crc,
                                 limitsErrorText(l.info.error), bypassed.empty() ? "" : " BYPASS ", bypassed.c_str());
                    if (!limitsCsv) {
                        limitsCsv = std::fopen((prefix + "_limits.csv").c_str(), "w");
                        if (!limitsCsv) { std::fprintf(stderr, "cannot write %s_limits.csv\n", prefix.c_str()); return 1; }
                        std::fprintf(limitsCsv, "t_s,limits_crc,limit,low,high,persist_ms,start_ms,states_mask,placeholder,bypass\n");
                    }
                    for (uint8_t i = 0; i < l.redlineCount; ++i) {
                        const Redline& rl = l.redlines[i];
                        std::fprintf(limitsCsv, "%.6f,%08" PRIX32 ",%s,%s,%s,%u,%u,0x%04x,%d,%s\n", t, l.info.crc,
                                     redlineTag(rl), rl.low > -kNoLimit ? limitNumber(rl.low).c_str() : "",
                                     rl.high < kNoLimit ? limitNumber(rl.high).c_str() : "", rl.persistMs,
                                     rl.persistStartMs, rl.states,
                                     rl.placeholder ? 1 : 0, rl.bypassed ? "BYPASS" : "");
                    }
                    if (!rangesCsv) {
                        rangesCsv = std::fopen((prefix + "_ranges.csv").c_str(), "w");
                        if (!rangesCsv) { std::fprintf(stderr, "cannot write %s_ranges.csv\n", prefix.c_str()); return 1; }
                        std::fprintf(rangesCsv, "t_s,limits_crc,channel,unit,reference,range_min,range_max,nominal_low,nominal_high,nominal_states\n");
                    }
                    for (uint8_t c = 0; c < kChannelCount; ++c) {
                        const ChannelSetup& cs = l.chan[c];
                        char states[120] = "";
                        if (cs.nomStates) formatStates(cs.nomStates, states, sizeof states);
                        const bool pressure = kChannels[c].unit == Unit::Bar || kChannels[c].unit == Unit::BarA;
                        std::fprintf(rangesCsv, "%.6f,%08" PRIX32 ",%s,%s,%s,%s,%s,%s,%s,%s\n", t, l.info.crc, kChannels[c].tag,
                                     unitText(kChannels[c].unit),
                                     !pressure ? "" : cs.reference == PressureRef::Gauge ? "gauge" : "absolute",
                                     limitNumber(cs.min).c_str(), limitNumber(cs.max).c_str(),
                                     cs.nomStates ? limitNumber(cs.nomLow).c_str() : "",
                                     cs.nomStates ? limitNumber(cs.nomHigh).c_str() : "", states);
                    }
                    break;
                }
                case LogType::Event: {
                    Event e;
                    if (!logDecodeEvent(r, e)) break;
                    ++nEvents;
                    std::fprintf(events, "%.6f,event,%s,%s\n", t, eventName(e.code), eventDetail(e).c_str());
                    break;
                }
                case LogType::Command: {
                    LogCommand c;
                    if (!logDecodeCommand(r, c)) break;
                    ++nEvents;
                    std::fprintf(events, "%.6f,command,%s,arg=%" PRIu32 " seq=%" PRIu32 " from=%s result=%s\n", t,
                                 cmdName(c.cmd.cmd), c.cmd.arg, c.seq, ipText(c.fromIp).c_str(),
                                 ackResultText(c.result));
                    break;
                }
                case LogType::Link: {
                    LogLink l;
                    if (!logDecodeLink(r, l)) break;
                    std::fprintf(events, "%.6f,link,stats,rx_good=%" PRIu32 " rx_bad=%" PRIu32 " heartbeats=%" PRIu32
                                         " tx=%" PRIu32 " tx_failed=%" PRIu32 " max_hb_gap_ms=%" PRIu32 "\n",
                                 t, l.rxGood, l.rxBad, l.heartbeats, l.txPackets, l.txFailed, l.maxHeartbeatGapMs);
                    break;
                }
                case LogType::Overrun: {
                    uint32_t lost = 0;
                    if (!logDecodeOverrun(r, lost)) break;
                    nLost += lost;
                    std::fprintf(events, "%.6f,overrun,lost_records,%" PRIu32 "\n", t, lost);
                    break;
                }
                case LogType::Text: {
                    char msg[300];
                    if (!logDecodeText(r, msg, sizeof msg)) break;
                    for (char* c = msg; *c; ++c) if (*c == ',' || *c == '\n' || *c == '\r') *c = ' ';
                    std::fprintf(events, "%.6f,text,message,%s\n", t, msg);
                    break;
                }
                case LogType::RawAdc: {
                    LogRawAdc m;
                    if (!logDecodeRawAdc(r, m, rawValues.data())) break;
                    if (!raw) {
                        raw = std::fopen((prefix + "_raw.csv").c_str(), "w");
                        if (!raw) { std::fprintf(stderr, "cannot write %s_raw.csv\n", prefix.c_str()); return 1; }
                        std::fprintf(raw, "t_s,device,sample_index,channel,code\n");
                    }
                    ++nRaw;
                    for (uint16_t s = 0; s < m.samples; ++s)
                        for (uint8_t c = 0; c < m.channels; ++c)
                            std::fprintf(raw, "%.6f,%u,%" PRIu32 ",%u,%" PRId32 "\n", t, m.device, m.firstIndex + s, c,
                                         m.data[static_cast<size_t>(s) * m.channels + c]);
                    break;
                }
            }
        }
        if (eof) break;
        if (!scanAll && session != 0 && consumed + pos - lastGood > kGiveUpBytes) break;  // pre-allocated tail
    }

    // A read error or a full disk must not pass as a short but whole log.
    const bool readOk = std::ferror(in) == 0;
    std::fclose(in);
    bool writeOk = true;
    for (FILE* f : {samples, events, raw, limitsCsv, rangesCsv}) {
        if (!f) continue;
        if (std::ferror(f) != 0) writeOk = false;
        if (std::fclose(f) != 0) writeOk = false;
    }
    if (session == 0) {
        std::fprintf(stderr, "no HELIOS log header found in %s\n", inPath.c_str());
        return 1;
    }
    if (nSessions > 1) std::printf("%lu sessions (see header rows in _events.csv)\n", nSessions);
    std::printf("session %08" PRIx32 ": %lu samples, %lu events/commands, %lu raw blocks, %lu records lost (ring full)\n",
                session, nSamples, nEvents, nRaw, nLost);
    if (haveLimits) {
        std::printf("limits: %s version %u, CRC %08" PRIX32 ", %s\n",
                    lastLimits.source == LimitsSource::File ? "file" : "built-in", lastLimits.version, lastLimits.crc,
                    limitsErrorText(lastLimits.error));
        if (!bypassed.empty()) std::printf("BYPASS: abort limit OFF for %s (limits file: sensor not fitted)\n", bypassed.c_str());
    } else if (badLimitsRecords) {
        std::printf("limits: %lu Limits records in another layout (firmware v0.6.x): not decoded\n", badLimitsRecords);
    } else {
        std::printf("limits: no Limits record (log from firmware before v0.6)\n");
    }
    std::string written = prefix + "_samples.csv, " + prefix + "_events.csv";
    if (limitsCsv) written += ", " + prefix + "_limits.csv";
    if (rangesCsv) written += ", " + prefix + "_ranges.csv";
    if (raw) written += ", " + prefix + "_raw.csv";
    if (!readOk) std::fprintf(stderr, "ERROR: reading %s failed: the rest of the log is missing\n", inPath.c_str());
    if (!writeOk) std::fprintf(stderr, "ERROR: writing failed (disk full?): the CSV files are not complete\n");
    if (!readOk || !writeOk) return 1;
    std::printf("wrote %s\n", written.c_str());
    return 0;
}
