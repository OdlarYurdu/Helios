#include "sd_logger.h"

#include "helios/crc32.h"
#include "sd_policy.h"  // before Arduino.h: that defines a macro bit()

#include <Arduino.h>
#include <SdFat.h>

#include <cstdio>
#include <cstring>

namespace helios::fw {
namespace {

// 1 GiB per file: about 39 min at 1 kHz (453 bytes a sample), ~13 h at the
// 50 Hz SAFE rate.
// A new file is opened in SAFE once this one is half full (kRolloverBytes).
constexpr uint64_t kPreallocateBytes = 1ull << 30;
constexpr uint64_t kRolloverBytes = kPreallocateBytes / 2;  // in SAFE: start the next file
// Ring in RAM2 (DMAMEM): 128 kB = ~0.29 s of 1 kHz samples. Covers the usual
// SD write pauses (tens to a few hundred ms on a good card).
constexpr size_t kRingBytes = 256 * kLogSector;
constexpr uint32_t kSyncPeriodMs = 1000;
constexpr int kMaxSectorsPerPass = 4;

DMAMEM uint8_t g_ring[kRingBytes] __attribute__((aligned(32)));
LogWriter g_writer(g_ring, sizeof g_ring);

SdFs g_sd;
FsFile g_file;
bool g_mounted = false;  // card answered (the log may still have failed)
bool g_ok = false;
uint32_t g_fileNo = 0;
uint64_t g_written = 0;
uint32_t g_lastSyncMs = 0;
bool g_dirty = false;
SdBusyWatch g_busy;
// The log failed with the file open: its size in the directory is still that
// of the last sync. One try to put that right, when the logger may wait.
bool g_closePending = false;

void fail(const char* why) {
    Serial.printf("SD: %s, logging stopped\n", why);
    g_ok = false;
    g_closePending = true;
}

uint32_t makeSessionId(uint32_t fileNo) {
    // File number + chip unique id + cycle counter: different for every boot
    // and every file, so stale data on a re-used card never matches.
    uint32_t words[4] = {fileNo, HW_OCOTP_CFG0, HW_OCOTP_CFG1, ARM_DWT_CYCCNT};
    uint32_t id = crc32(reinterpret_cast<const uint8_t*>(words), sizeof words);
    return id != 0 ? id : 1;
}

bool openNext() {
    char name[16];
    for (uint32_t n = g_fileNo + 1; n < 10000; ++n) {
        std::snprintf(name, sizeof name, "LOG%04lu.H1L", static_cast<unsigned long>(n));
        if (g_sd.exists(name)) continue;
        if (!g_file.open(name, O_RDWR | O_CREAT | O_TRUNC)) return false;
        if (!g_file.preAllocate(kPreallocateBytes)) {
            g_file.close();
            return false;
        }
        g_fileNo = n;
        g_written = 0;

        LogFileHeader h;
        h.sessionId = makeSessionId(n);
        h.unixTime = static_cast<uint32_t>(rtc_get());
#ifdef HELIOS_GIT_HASH
        std::strncpy(h.firmware, HELIOS_GIT_HASH, sizeof h.firmware);
#else
        std::strncpy(h.firmware, "dev", sizeof h.firmware);
#endif
        for (uint8_t i = 0; i < kChannelCount; ++i) std::strncpy(h.tags[i], kChannels[i].tag, kLogTagSize);
        g_writer.begin(h, micros());
        Serial.printf("SD: logging to %s (session %08lx)\n", name, static_cast<unsigned long>(h.sessionId));
        return true;
    }
    return false;
}

void finishFile() {
    g_writer.padSector();
    while (const uint8_t* s = g_writer.frontSector()) {
        if (g_file.write(s, kLogSector) != kLogSector) break;
        g_written += kLogSector;
        g_writer.popSector();
    }
    g_file.truncate();
    g_file.sync();
    g_file.close();
}

}  // namespace

bool sdMount() {
    g_mounted = g_sd.begin(SdioConfig(FIFO_SDIO));
    return g_mounted;
}

bool sdMounted() { return g_mounted; }

bool sdLogBegin() {
    g_ok = sdMount() && openNext();
    if (!g_ok) Serial.println("SD: no card or cannot write: running WITHOUT on-board log");
    return g_ok;
}

LogWriter* sdLogWriter() { return g_ok ? &g_writer : nullptr; }

void sdLogService(State state, uint16_t outputs) {
    const bool mayWait = sdMayWait(state, outputs);
    if (!g_ok) {
        if (g_closePending && mayWait && !g_sd.card()->isBusy()) {
            g_closePending = false;
            const bool saved = g_file.sync();  // no truncate: the sectors past the end may hold data
            g_file.close();
            Serial.println(saved ? "SD: failed log file closed, readable up to the failure"
                                 : "SD: failed log file could not be closed");
        }
        return;
    }
    const uint32_t now = millis();
    if (g_busy.update(g_writer.frontSector() != nullptr, g_sd.card()->isBusy(), now)) {
        fail("card busy for too long");
        return;
    }
    for (int i = 0; i < kMaxSectorsPerPass; ++i) {
        const uint8_t* s = g_writer.frontSector();
        if (s == nullptr || g_sd.card()->isBusy()) break;
        if (g_file.write(s, kLogSector) != kLogSector) {
            fail("write failed");
            return;
        }
        g_writer.popSector();
        g_written += kLogSector;
        g_dirty = true;
    }

    // Closing a file, pre-allocating the next and a sync all wait for the
    // card, maybe longer than the 57 ms watchdog (main.cpp logs the worst
    // time): only where a trip changes nothing (sd_policy.h).
    // The next file in SAFE only, already once this one is half full: half a
    // file is ~19 min at 1 kHz, more than one test from ARM to SAFE; a longer
    // one writes on past the 1 GiB (the file grows a cluster at a time).
    if (g_written >= kRolloverBytes && state == State::Safe && mayWait) {
        finishFile();
        if (!openNext()) {
            Serial.println("SD: cannot open the next file, logging stopped");
            g_ok = false;
        }
        return;
    }

    if (g_dirty && mayWait && now - g_lastSyncMs >= kSyncPeriodMs && !g_sd.card()->isBusy()) {
        if (!g_file.sync()) {  // makes the data readable after a power cut
            fail("sync failed");
            return;
        }
        g_dirty = false;
        g_lastSyncMs = now;
    }
}

void sdLogClose() {
    if (!g_ok) return;
    finishFile();
    g_ok = false;
}

LimitsError sdReadLimitsFile(char* buf, size_t cap, size_t& len) {
    len = 0;
    if (!g_mounted) return LimitsError::NoCard;
    FsFile f;
    if (!f.open(kLimitsFileName, O_RDONLY)) return LimitsError::NoFile;
    const uint64_t size = f.fileSize();
    if (size > kMaxLimitsFileBytes || size > cap) {
        f.close();
        return LimitsError::TooLong;
    }
    const int n = f.read(buf, static_cast<size_t>(size));
    f.close();
    if (n != static_cast<int>(size)) return LimitsError::NoCard;  // read error: treat as a bad card
    len = static_cast<size_t>(n);
    return LimitsError::None;
}

bool sdLogOk() { return g_ok; }
uint32_t sdLogBytesWritten() { return static_cast<uint32_t>(g_written); }

}  // namespace helios::fw
