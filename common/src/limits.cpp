#include "helios/limits.h"

#include <clocale>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "helios/channels.h"
#include "helios/crc32.h"

namespace helios {
namespace {

// ------------------------------------------------------------ key table ----

enum class Kind : uint8_t { F32, U32, I32 };

struct Key {
    const char* section;  // starts a new block in the written file, or nullptr
    const char* name;
    Kind kind;
    size_t offset;        // into SequencerConfig
    float min;
    float max;
    const char* help;
};

#define OFF(field) offsetof(SequencerConfig, field)
constexpr size_t kF = sizeof(float);

// clang-format off
const Key kKeys[] = {
    // The set points must stay at or below pump.max_krpm (cross-check), the
    // clamp the VESC driver applies to every set point it sends.
    {"Pumps (VESC set points)", "pump.lox_krpm", Kind::F32, OFF(pumpSetpointKrpm), 5, 60,
     "LOX pump (PU1) mainstage speed [krpm]. 26 from the pump team."},
    {nullptr, "pump.fuel_krpm", Kind::F32, OFF(pumpSetpointKrpm) + kF, 5, 60,
     "Fuel pump (PU2) mainstage speed [krpm]. 26 from the pump team."},
    {nullptr, "pump.design_krpm", Kind::F32, OFF(pumpDesignKrpm), 5, 60,
     "Speed the impellers are designed for [krpm]. Simulator pump model only."},
    {nullptr, "pump.max_krpm", Kind::F32, OFF(pumpMaxKrpm), 5, 60,
     "Highest set point sent to a VESC [krpm]. PLACEHOLDER."},
    {nullptr, "pump.stopped_krpm", Kind::F32, OFF(pumpsStoppedKrpm), 0.1f, 5,
     "Below this a pump counts as stopped [krpm]."},

    {"Link", "link.heartbeat_timeout_ms", Kind::U32, OFF(heartbeatTimeoutMs), 50, 2000,
     "No ground-station heartbeat this long -> abort [ms]."},

    {"Pre-charge (ELEC-002 4.3)", "precharge.good_fraction", Kind::F32, OFF(prechargeGoodFraction), 0.5f, 1,
     "Bus / pack voltage that counts as charged."},
    {nullptr, "precharge.fail_fraction", Kind::F32, OFF(prechargeFailFraction), 0.5f, 1,
     "Below this at the time-out -> abort."},
    {nullptr, "precharge.max_ms", Kind::U32, OFF(prechargeMaxMs), 100, 10000, "Pre-charge time-out [ms]."},
    {nullptr, "precharge.overlap_ms", Kind::U32, OFF(prechargeOverlapMs), 10, 1000,
     "K on, then KP off this much later [ms]."},
    {nullptr, "precharge.contactor_confirm_ms", Kind::U32, OFF(contactorConfirmMs), 10, 2000,
     "Contactor aux contact must follow within [ms]."},
    {nullptr, "precharge.min_pack_v", Kind::F32, OFF(minPackVoltage), 10, 60,
     "Below this the pack counts as not connected [V]."},

    {"Pressurize (S2)", "tank.band_low_bar", Kind::F32, OFF(tankBandLowBar), 0.5f, 10, "Tank pressure band, low [bar]."},
    {nullptr, "tank.band_high_bar", Kind::F32, OFF(tankBandHighBar), 0.5f, 10, "Tank pressure band, high [bar]."},
    {nullptr, "tank.band_hold_ms", Kind::U32, OFF(tankBandHoldMs), 0, 60000, "Must stay in the band this long [ms]."},
    {nullptr, "tank.pressurize_timeout_ms", Kind::U32, OFF(pressurizeTimeoutMs), 1000, 600000, "Time-out [ms]."},

    {"LOX chill-down (S3), PLACEHOLDER: owed by P4", "chill.temp_c", Kind::F32, OFF(chillTempC), -200, -100,
     "LOX pump inlet colder than this = chilled [degC]."},
    {nullptr, "chill.npsh_min_bar_a", Kind::F32, OFF(npshMinBarA), 0.5f, 10,
     "LOX pump inlet pressure needed for READY [bar(a)]."},
    {nullptr, "chill.hold_ms", Kind::U32, OFF(chillHoldMs), 0, 60000, "Must stay cold this long [ms]."},
    {nullptr, "chill.timeout_ms", Kind::U32, OFF(chilldownTimeoutMs), 1000, 1800000, "Time-out [ms]."},

    {"Terminal count and ignition (S5, S6), times from T0", "count.countdown_ms", Kind::I32, OFF(countdownMs), 3000, 60000,
     "Length of the automatic count [ms]."},
    {nullptr, "ignition.spark_at_ms", Kind::I32, OFF(ignitionAtMs), -10000, -100, "Spark on [ms]."},
    {nullptr, "ignition.confirm_by_ms", Kind::I32, OFF(igniterConfirmByMs), -10000, 0,
     "Igniter current must be seen by [ms]."},
    {nullptr, "ignition.confirm_a", Kind::F32, OFF(igniterConfirmA), 0.05f, 20,
     "Igniter current that counts as firing [A]. PLACEHOLDER."},

    {"Start (S7), times from T0", "start.lox_main_open_ms", Kind::I32, OFF(loxMainOpenMs), 0, 2000, "LOX main opens [ms]."},
    {nullptr, "start.ramp_start_ms", Kind::I32, OFF(rampStartMs), 0, 2000, "Pumps start to ramp [ms]."},
    {nullptr, "start.ramp_end_ms", Kind::I32, OFF(rampEndMs), 50, 5000, "Pumps at full set point [ms]."},
    {nullptr, "start.spark_off_ms", Kind::I32, OFF(sparkOffMs), 0, 3000, "Spark off [ms]."},
    {nullptr, "start.pc_check1_ms", Kind::I32, OFF(pcCheck1Ms), 50, 3000, "First chamber pressure check [ms]."},
    {nullptr, "start.pc_check1_bar", Kind::F32, OFF(pcCheck1Bar), 0.5f, 30, "... must be above [bar(a)]."},
    {nullptr, "start.pc_check2_ms", Kind::I32, OFF(pcCheck2Ms), 100, 5000, "Second chamber pressure check [ms]."},
    {nullptr, "start.pc_check2_bar", Kind::F32, OFF(pcCheck2Bar), 1, 30, "... must be above [bar(a)]."},

    // +-10: the gimbal's mechanical stops and the ZT-40 feedback range.
    {"TVC servos (hold angle from ARMED until SAFE)", "tvc.hold1_deg", Kind::F32, OFF(tvcHoldDeg), -10, 10,
     "Servo 1 angle [deg]."},
    {nullptr, "tvc.hold2_deg", Kind::F32, OFF(tvcHoldDeg) + kF, -10, 10, "Servo 2 angle [deg]."},
    {nullptr, "tvc.tolerance_deg", Kind::F32, OFF(tvcToleranceDeg), 0.05f, 5, "FIRE needs both servos this close [deg]."},

    {"Shutdown and purge (S9, S10)", "stop.pump_ramp_down_ms", Kind::U32, OFF(pumpRampDownMs), 0, 5000,
     "Pump ramp-down time [ms]."},
    {nullptr, "stop.fuel_main_lag_ms", Kind::U32, OFF(fuelMainLagMs), 0, 2000, "Fuel main closes this long after LOX main [ms]."},
    {nullptr, "stop.timeout_ms", Kind::U32, OFF(shutdownTimeoutMs), 500, 20000, "Shutdown time-out [ms]."},
    {nullptr, "stop.purge_ms", Kind::U32, OFF(purgeMs), 0, 60000, "Purge time [ms]."},

    // Only for the console's burn-time warning: the sequencer does not use them.
    {"Propellant use (console burn-time warning only), PLACEHOLDER: owed by S3 and P3/P4",
     "tank.lox_litres", Kind::F32, OFF(tankLitres), 1, 100, "LOX tank volume at 100 % on LT-06 [L]."},
    {nullptr, "tank.fuel_litres", Kind::F32, OFF(tankLitres) + kF, 1, 100, "Fuel tank volume at 100 % on LT-09 [L]."},
    {nullptr, "burn.lox_lps", Kind::F32, OFF(burnFlowLps), 0.05f, 10, "LOX flow in mainstage [L/s]."},
    {nullptr, "burn.fuel_lps", Kind::F32, OFF(burnFlowLps) + kF, 0.05f, 10, "Fuel flow in mainstage [L/s]."},
    {nullptr, "burn.chill_lox_litres", Kind::F32, OFF(chillLoxLitres), 0, 20,
     "LOX used by the chill-down, before READY [L]."},
    {nullptr, "burn.start_litres", Kind::F32, OFF(startLitres), 0, 20,
     "Used per tank from FIRE until mainstage (count and start) [L]."},
};
// clang-format on
#undef OFF

constexpr size_t kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);
constexpr long kMaxPersistMs = 5000;

void* field(SequencerConfig& c, const Key& k) { return reinterpret_cast<uint8_t*>(&c) + k.offset; }
const void* field(const SequencerConfig& c, const Key& k) { return reinterpret_cast<const uint8_t*>(&c) + k.offset; }

double readField(const SequencerConfig& c, const Key& k) {
    const void* p = field(c, k);
    switch (k.kind) {
        case Kind::F32: { float v; std::memcpy(&v, p, sizeof v); return static_cast<double>(v); }
        case Kind::U32: { uint32_t v; std::memcpy(&v, p, sizeof v); return static_cast<double>(v); }
        case Kind::I32: { int32_t v; std::memcpy(&v, p, sizeof v); return static_cast<double>(v); }
    }
    return 0;
}

// ------------------------------------------------------- redline names ----

bool hasLow(const Redline& r) { return r.low > -kNoLimit; }
bool hasHigh(const Redline& r) { return r.high < kNoLimit; }

// Finds the redline for "TAG.low" / "TAG.high" (with or without ".ms").
// Every entry in kRedlines is one-sided, and TAG + side is unique
// (tests/test_limits.cpp checks this).
int findRedline(const Limits& l, const char* name, bool& high, bool& ms) {
    char buf[48];
    std::snprintf(buf, sizeof buf, "%s", name);
    size_t n = std::strlen(buf);
    ms = n > 3 && std::strcmp(buf + n - 3, ".ms") == 0;
    if (ms) {
        n -= 3;
        buf[n] = '\0';
    }
    char* dot = std::strrchr(buf, '.');
    if (dot == nullptr) return -1;
    *dot = '\0';
    const char* side = dot + 1;
    if (std::strcmp(side, "low") == 0) high = false;
    else if (std::strcmp(side, "high") == 0) high = true;
    else return -1;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const Redline& r = l.redlines[i];
        if (std::strcmp(kChannels[r.channel].tag, buf) != 0) continue;
        if (high ? hasHigh(r) : hasLow(r)) return i;
    }
    return -1;
}

const Redline* redlineFor(const Limits& l, uint8_t channel, bool high) {
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const Redline& r = l.redlines[i];
        if (r.channel == channel && (high ? hasHigh(r) : hasLow(r))) return &r;
    }
    return nullptr;
}

// --------------------------------------------------------------- parse ----

char* trim(char* s) {
    while (*s == ' ' || *s == '\t') ++s;
    char* e = s + std::strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) --e;
    *e = '\0';
    return s;
}

// The decimal point of the C library's current locale. Qt programs (the GUI)
// switch the C library to the user's locale, and az_AZ, tr_TR, de_DE, ... use a
// comma. The file always uses a '.', so convert before strtof and after %g.
char localeDecimalPoint() {
    const std::lconv* lc = std::localeconv();
    return (lc && lc->decimal_point && lc->decimal_point[0]) ? lc->decimal_point[0] : '.';
}

bool parseFloat(const char* s, float& out) {
    // "0,95" is an error in every locale: the file format uses '.' only.
    if (std::strchr(s, ',') != nullptr) return false;
    char tmp[64];
    const size_t n = std::strlen(s);
    if (n == 0 || n >= sizeof tmp) return false;
    std::memcpy(tmp, s, n + 1);
    const char dp = localeDecimalPoint();
    if (dp != '.') {
        for (char* c = tmp; *c; ++c) {
            if (*c == dp) return false;  // a locale point is not ours
            if (*c == '.') *c = dp;
        }
    }
    char* end = nullptr;
    const float v = std::strtof(tmp, &end);
    if (end == tmp || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

// %g of v, always with a '.' as the decimal point.
struct Num {
    char s[32];
    explicit Num(double v) {
        std::snprintf(s, sizeof s, "%g", v);
        const char dp = localeDecimalPoint();
        if (dp != '.')
            for (char* c = s; *c; ++c)
                if (*c == dp) *c = '.';
    }
};

bool parseInt(const char* s, long& out) {
    char* end = nullptr;
    const long v = std::strtol(s, &end, 10);
    if (end == s || *end != '\0') return false;
    out = v;
    return true;
}

bool endsWith(const char* s, const char* tail) {
    const size_t n = std::strlen(s), t = std::strlen(tail);
    return n > t && std::strcmp(s + n - t, tail) == 0;
}

void fail(LimitsResult& res, LimitsError e, uint16_t line, const char* key) {
    res.error = e;
    res.line = line;
    std::snprintf(res.key, sizeof res.key, "%s", key ? key : "");
}

// Values that are each in range but do not fit together.
const char* crossCheck(const Limits& l) {
    const SequencerConfig& c = l.cfg;
    if (!(c.prechargeFailFraction < c.prechargeGoodFraction)) return "precharge.fail_fraction < good_fraction";
    if (!(c.tankBandLowBar < c.tankBandHighBar)) return "tank.band_low_bar < band_high_bar";
    const uint8_t tankCh[2] = {ch::PT04_1, ch::PT07_1};
    for (uint8_t t : tankCh) {
        const Redline* meop = redlineFor(l, t, true);
        if (meop && !(c.tankBandHighBar < meop->high)) return "tank.band_high_bar < tank MEOP redline";
    }
    if (!(-c.countdownMs < c.ignitionAtMs)) return "ignition.spark_at_ms after the count starts";
    if (!(c.ignitionAtMs < c.igniterConfirmByMs)) return "ignition.spark_at_ms < confirm_by_ms";
    if (!(c.rampStartMs < c.rampEndMs)) return "start.ramp_start_ms < ramp_end_ms";
    if (!(c.pcCheck1Ms < c.pcCheck2Ms)) return "start.pc_check1_ms < pc_check2_ms";
    if (!(c.pcCheck1Bar < c.pcCheck2Bar)) return "start.pc_check1_bar < pc_check2_bar";
    const Redline* tooWarm = redlineFor(l, ch::TT10, true);
    if (tooWarm && !(c.chillTempC < tooWarm->high)) return "chill.temp_c < redline.TT-10.high";
    const Redline* npsh = redlineFor(l, ch::PT11, false);
    if (npsh && !(c.npshMinBarA > npsh->low)) return "chill.npsh_min_bar_a > redline.PT-11.low";
    const uint8_t speedCh[2] = {ch::ST12, ch::ST19};
    for (int p = 0; p < 2; ++p) {
        const Redline* under = redlineFor(l, speedCh[p], false);
        const Redline* over = redlineFor(l, speedCh[p], true);
        const float set = c.pumpSetpointKrpm[p];
        if (under && !(under->low < set)) return p ? "redline.ST-19.low < pump.fuel_krpm" : "redline.ST-12.low < pump.lox_krpm";
        if (over && !(set < over->high)) return p ? "pump.fuel_krpm < redline.ST-19.high" : "pump.lox_krpm < redline.ST-12.high";
        if (!(c.pumpsStoppedKrpm < set)) return "pump.stopped_krpm < pump set points";
        if (!(set <= c.pumpMaxKrpm)) return p ? "pump.fuel_krpm <= pump.max_krpm" : "pump.lox_krpm <= pump.max_krpm";
        if (over && !(c.pumpMaxKrpm < over->high))
            return p ? "pump.max_krpm < redline.ST-19.high" : "pump.max_krpm < redline.ST-12.high";
    }
    // FIRE needs each servo within the tolerance of its hold angle, read on
    // ZT-40-1/2: the whole window must be inside what the sensor can read.
    const uint8_t tvcCh[2] = {ch::ZT40_1, ch::ZT40_2};
    for (int i = 0; i < 2; ++i) {
        const ChannelInfo& z = kChannels[tvcCh[i]];
        if (!(c.tvcHoldDeg[i] - c.tvcToleranceDeg >= z.min && c.tvcHoldDeg[i] + c.tvcToleranceDeg <= z.max))
            return i ? "tvc.hold2_deg +- tolerance inside ZT-40-2" : "tvc.hold1_deg +- tolerance inside ZT-40-1";
    }
    return nullptr;
}

}  // namespace

const char* limitsErrorText(LimitsError e) {
    switch (e) {
        case LimitsError::None: return "OK";
        case LimitsError::NoCard: return "no SD card";
        case LimitsError::NoFile: return "no helios1-limits.txt on the SD card";
        case LimitsError::TooLong: return "file or line too long";
        case LimitsError::BadLine: return "line is not 'key = value'";
        case LimitsError::UnknownKey: return "unknown key";
        case LimitsError::BadNumber: return "not a number";
        case LimitsError::OutOfRange: return "value out of range";
        case LimitsError::Duplicate: return "key given twice";
        case LimitsError::MissingFormat: return "no 'format = 1' line";
        case LimitsError::MissingVersion: return "no 'version = N' line";
        case LimitsError::CrossCheck: return "values do not fit together";
        case LimitsError::NotBypassable: return "this limit cannot be switched off";
        case LimitsError::COUNT: break;
    }
    return "?";
}

Limits builtInLimits() {
    Limits l;
    l.cfg = SequencerConfig{};
    static_assert(kMaxRedlines <= 255, "redlineCount is a uint8_t");
    const size_t n = kRedlineCount < kMaxRedlines ? kRedlineCount : kMaxRedlines;
    for (size_t i = 0; i < n; ++i) l.redlines[i] = kRedlines[i];
    l.redlineCount = static_cast<uint8_t>(n);
    l.info = LimitsInfo{};
    return l;
}

Limits unusableLimits(LimitsError why, uint16_t line, uint32_t crc) {
    Limits l = builtInLimits();
    l.info.source = LimitsSource::File;
    l.info.error = why == LimitsError::None ? LimitsError::NoFile : why;
    l.info.line = line;
    l.info.crc = crc;
    return l;
}

LimitsResult parseLimits(const char* text, size_t len, Limits& out) {
    LimitsResult res;
    const uint32_t crc = crc32(reinterpret_cast<const uint8_t*>(text), len);
    Limits l = builtInLimits();
    bool seenKey[kKeyCount] = {};
    bool seenRedline[kMaxRedlines][2] = {};  // [i][0] limit, [i][1] ms
    bool seenBypass[kMaxRedlines] = {};
    bool seenFormat = false;
    bool seenVersion = false;
    uint16_t version = 0;

    auto done = [&]() {
        if (res.ok()) {
            l.info.source = LimitsSource::File;
            l.info.error = LimitsError::None;
            l.info.version = version;
            l.info.crc = crc;
            l.info.line = 0;
            out = l;
        } else {
            out = unusableLimits(res.error, res.line, crc);
        }
        return res;
    };

    if (len > kMaxLimitsFileBytes) {
        fail(res, LimitsError::TooLong, 0, "");
        return done();
    }

    // Windows Notepad may start the file with a UTF-8 byte order mark: skip it
    // (the CRC above still covers the whole file).
    size_t pos = 0;
    if (len >= 3 && static_cast<uint8_t>(text[0]) == 0xEF && static_cast<uint8_t>(text[1]) == 0xBB &&
        static_cast<uint8_t>(text[2]) == 0xBF) {
        pos = 3;
    }
    uint16_t lineNo = 0;
    while (pos < len) {
        ++lineNo;
        char line[161];
        size_t n = 0;
        bool tooLong = false;
        while (pos < len && text[pos] != '\n') {
            if (n < sizeof line - 1) line[n++] = text[pos];
            else tooLong = true;
            ++pos;
        }
        if (pos < len) ++pos;  // the '\n'
        line[n] = '\0';
        if (tooLong) { fail(res, LimitsError::TooLong, lineNo, ""); return done(); }

        if (char* hash = std::strchr(line, '#')) *hash = '\0';
        char* s = trim(line);
        if (*s == '\0') continue;
        char* eq = std::strchr(s, '=');
        if (eq == nullptr) { fail(res, LimitsError::BadLine, lineNo, s); return done(); }
        *eq = '\0';
        char* key = trim(s);
        char* value = trim(eq + 1);
        if (*key == '\0' || *value == '\0' || std::strlen(key) >= sizeof res.key) {
            fail(res, LimitsError::BadLine, lineNo, key);
            return done();
        }

        if (std::strcmp(key, "format") == 0 || std::strcmp(key, "version") == 0) {
            const bool isFormat = key[0] == 'f';
            bool& seen = isFormat ? seenFormat : seenVersion;
            if (seen) { fail(res, LimitsError::Duplicate, lineNo, key); return done(); }
            seen = true;
            long v = 0;
            if (!parseInt(value, v)) { fail(res, LimitsError::BadNumber, lineNo, key); return done(); }
            if (isFormat ? v != 1 : (v < 1 || v > 65535)) { fail(res, LimitsError::OutOfRange, lineNo, key); return done(); }
            if (!isFormat) version = static_cast<uint16_t>(v);
            continue;
        }

        if (std::strncmp(key, "redline.", 8) == 0 && endsWith(key, ".bypass")) {
            char tag[48];
            std::snprintf(tag, sizeof tag, "%s", key + 8);
            tag[std::strlen(tag) - 7] = '\0';
            int i = -1;
            for (uint8_t j = 0; j < l.redlineCount && i < 0; ++j)
                if (std::strcmp(kChannels[l.redlines[j].channel].tag, tag) == 0) i = j;
            if (i < 0) { fail(res, LimitsError::UnknownKey, lineNo, key); return done(); }
            const uint8_t channel = l.redlines[i].channel;
            if (!redlineBypassAllowed(channel)) { fail(res, LimitsError::NotBypassable, lineNo, key); return done(); }
            if (seenBypass[i]) { fail(res, LimitsError::Duplicate, lineNo, key); return done(); }
            seenBypass[i] = true;
            long v = 0;
            if (!parseInt(value, v)) { fail(res, LimitsError::BadNumber, lineNo, key); return done(); }
            if (v != 0 && v != 1) { fail(res, LimitsError::OutOfRange, lineNo, key); return done(); }
            for (uint8_t j = 0; j < l.redlineCount; ++j)
                if (l.redlines[j].channel == channel) l.redlines[j].bypassed = v == 1;
            continue;
        }

        if (std::strncmp(key, "redline.", 8) == 0) {
            bool high = false, ms = false;
            const int i = findRedline(l, key + 8, high, ms);
            if (i < 0) { fail(res, LimitsError::UnknownKey, lineNo, key); return done(); }
            bool& seen = seenRedline[i][ms ? 1 : 0];
            if (seen) { fail(res, LimitsError::Duplicate, lineNo, key); return done(); }
            seen = true;
            Redline& r = l.redlines[i];
            if (ms) {
                long v = 0;
                if (!parseInt(value, v)) { fail(res, LimitsError::BadNumber, lineNo, key); return done(); }
                if (v < 1 || v > kMaxPersistMs) { fail(res, LimitsError::OutOfRange, lineNo, key); return done(); }
                r.persistMs = static_cast<uint16_t>(v);
            } else {
                float v = 0;
                if (!parseFloat(value, v)) { fail(res, LimitsError::BadNumber, lineNo, key); return done(); }
                // A limit outside the sensor's range could never trip (or always would).
                const ChannelInfo& c = kChannels[r.channel];
                if (v < c.min || v > c.max) { fail(res, LimitsError::OutOfRange, lineNo, key); return done(); }
                (high ? r.high : r.low) = v;
            }
            continue;
        }

        size_t k = 0;
        while (k < kKeyCount && std::strcmp(kKeys[k].name, key) != 0) ++k;
        if (k == kKeyCount) { fail(res, LimitsError::UnknownKey, lineNo, key); return done(); }
        if (seenKey[k]) { fail(res, LimitsError::Duplicate, lineNo, key); return done(); }
        seenKey[k] = true;
        const Key& d = kKeys[k];
        void* p = field(l.cfg, d);
        if (d.kind == Kind::F32) {
            float v = 0;
            if (!parseFloat(value, v)) { fail(res, LimitsError::BadNumber, lineNo, key); return done(); }
            if (v < d.min || v > d.max) { fail(res, LimitsError::OutOfRange, lineNo, key); return done(); }
            std::memcpy(p, &v, sizeof v);
        } else {
            long v = 0;
            if (!parseInt(value, v)) { fail(res, LimitsError::BadNumber, lineNo, key); return done(); }
            if (static_cast<double>(v) < static_cast<double>(d.min) || static_cast<double>(v) > static_cast<double>(d.max)) {
                fail(res, LimitsError::OutOfRange, lineNo, key);
                return done();
            }
            if (d.kind == Kind::U32) {
                const uint32_t u = static_cast<uint32_t>(v);
                std::memcpy(p, &u, sizeof u);
            } else {
                const int32_t iv = static_cast<int32_t>(v);
                std::memcpy(p, &iv, sizeof iv);
            }
        }
    }

    if (!seenFormat) { fail(res, LimitsError::MissingFormat, 0, "format"); return done(); }
    if (!seenVersion) { fail(res, LimitsError::MissingVersion, 0, "version"); return done(); }
    if (const char* bad = crossCheck(l)) { fail(res, LimitsError::CrossCheck, 0, bad); return done(); }
    return done();
}

// --------------------------------------------------------------- write ----

namespace {

class Out {
public:
    Out(char* buf, size_t cap) : buf_(buf), cap_(cap), overflow_(cap == 0) {
        if (cap_) buf_[0] = '\0';
    }
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    void printf(const char* fmt, ...) {
        if (overflow_) return;
        va_list ap;
        va_start(ap, fmt);
        const int n = std::vsnprintf(buf_ + len_, cap_ - len_, fmt, ap);
        va_end(ap);
        if (n < 0 || len_ + static_cast<size_t>(n) >= cap_) {
            overflow_ = true;
            return;
        }
        len_ += static_cast<size_t>(n);
    }
    size_t result() const { return overflow_ ? 0 : len_; }

private:
    char* buf_;
    size_t cap_;
    size_t len_ = 0;
    bool overflow_;
};

}  // namespace

size_t limitsKeyCount() { return kKeyCount; }

const char* limitsKeyName(size_t i) { return i < kKeyCount ? kKeys[i].name : ""; }

uint32_t limitsKeyRaw(const SequencerConfig& c, size_t i) {
    uint32_t v = 0;
    if (i < kKeyCount) std::memcpy(&v, field(c, kKeys[i]), sizeof v);
    return v;
}

void setLimitsKeyRaw(SequencerConfig& c, size_t i, uint32_t raw) {
    if (i < kKeyCount) std::memcpy(field(c, kKeys[i]), &raw, sizeof raw);
}

size_t writeLimits(const Limits& l, uint16_t version, char* buf, size_t cap) {
    Out o(buf, cap);
    o.printf("# HELIOS 1 - PCU limits file. Copy to the SD card as %s.\n", kLimitsFileName);
    o.printf("# The PCU reads it once at power-on and keeps it until the next restart.\n");
    o.printf("# Any error in this file (or no file) -> the PCU refuses ARM.\n");
    o.printf("# Change a value, raise 'version', restart the PCU. Format: docs/LIMITS.md.\n");
    o.printf("# A key you leave out keeps the built-in value.\n\n");
    o.printf("format = 1\n");
    o.printf("version = %u\n", static_cast<unsigned>(version));

    for (size_t k = 0; k < kKeyCount; ++k) {
        const Key& d = kKeys[k];
        if (d.section) o.printf("\n# --- %s ---\n", d.section);
        o.printf("# %s Allowed %s .. %s.\n", d.help, Num(d.min).s, Num(d.max).s);
        const double v = readField(l.cfg, d);
        if (d.kind == Kind::F32) o.printf("%s = %s\n", d.name, Num(v).s);
        else o.printf("%s = %ld\n", d.name, static_cast<long>(v));
    }

    o.printf("\n# --- Abort limits (redlines), checked 1000 times a second ---\n");
    o.printf("# redline.TAG.low / .high = the limit, inside the sensor range.\n");
    o.printf("# redline.TAG.low.ms / .high.ms = must be out of limits this long [ms], 1 .. %ld.\n", kMaxPersistMs);
    o.printf("# The states a limit is active in are fixed in the firmware (docs/SEQUENCE.md).\n");
    o.printf("# redline.TAG.bypass = 1 switches a limit OFF because its sensor is not fitted.\n");
    o.printf("# Only the pack temperatures TT-37-1..4 allow it. The console and the SD log\n");
    o.printf("# show every limit that is off. 0 = the limit works (the safe default).\n");
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const Redline& r = l.redlines[i];
        const ChannelInfo& c = kChannels[r.channel];
        const bool high = hasHigh(r);
        o.printf("\n# %s%s%s: %s, %s. Sensor range %s .. %s %s.\n", c.tag, r.pair != kNoChannel ? " / " : "",
                 r.pair != kNoChannel ? kChannels[r.pair].tag : "", r.owner, r.placeholder ? "PLACEHOLDER" : "set",
                 Num(c.min).s, Num(c.max).s, unitText(c.unit));
        o.printf("redline.%s.%s = %s\n", c.tag, high ? "high" : "low", Num(high ? r.high : r.low).s);
        o.printf("redline.%s.%s.ms = %u\n", c.tag, high ? "high" : "low", static_cast<unsigned>(r.persistMs));
        if (redlineBypassAllowed(r.channel)) {
            o.printf("# bypass = 1 only while no %s sensor is fitted: then this limit is OFF.\n", c.tag);
            o.printf("redline.%s.bypass = %d\n", c.tag, r.bypassed ? 1 : 0);
        }
    }
    return o.result();
}

}  // namespace helios
