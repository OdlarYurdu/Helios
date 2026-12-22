#include "helios/redlines.h"

#include <cmath>

namespace helios {
namespace {

constexpr uint16_t sb(State s) { return stateBit(s); }

constexpr uint16_t kAll = static_cast<uint16_t>((1u << static_cast<unsigned>(State::COUNT)) - 1u);  // every state
static_assert(static_cast<unsigned>(State::COUNT) <= 16, "Redline::states is 16 bits");
constexpr uint16_t kMain = sb(State::Mainstage);
constexpr uint16_t kHotRun = sb(State::Start) | sb(State::Mainstage);
constexpr uint16_t kTanksPressed = sb(State::Pressurize) | sb(State::Chilldown) | sb(State::Ready) |
                                   sb(State::Terminal) | sb(State::Ignition) | sb(State::Start) |
                                   sb(State::Mainstage) | sb(State::Shutdown) | sb(State::Purge);
constexpr uint16_t kPowered = kAll & ~sb(State::Safe);

constexpr float N = kNoLimit;

}  // namespace

// clang-format off
const Redline kRedlines[] = {
    // channel (group: first member) low  high    active         ms   placeholder owner                      START ms
    {ch::PT04,    -N,     5.0f,   kTanksPressed,  50, true,  "S3 (LOX tank MEOP)"},
    {ch::PT07_1,  -N,     5.0f,   kTanksPressed,  50, true,  "S3 (fuel tank MEOP)"},
    {ch::PT11,    2.5f,   N,      kMain,          50, true,  "P4 (LOX NPSH)"},
    {ch::PT18_1,  2.5f,   N,      kMain,          50, true,  "P3 (fuel NPSH)"},
    {ch::TT10_1,  -N,     -165.f, kMain,         100, true,  "P4 (LOX too warm)"},
    {ch::LT06,    5.0f,   N,      kHotRun,       100, true,  "S3 (LOX tank low level)"},
    {ch::LT09,    5.0f,   N,      kHotRun,       100, true,  "S3 (fuel tank low level)"},
    // Pump speed: set point 26 krpm; overspeed 26 x 1.15 = 30, underspeed
    // 26 x 0.85 = 22. PLACEHOLDER until the pump team confirms them.
    {ch::ST12_1,  -N,     30.0f,  kAll,           10, true,  "P4 (LOX pump overspeed)"},
    {ch::ST19_1,  -N,     30.0f,  kAll,           10, true,  "P3 (fuel pump overspeed)"},
    {ch::ST12_1,  22.0f,  N,      kMain,         100, true,  "P4 (LOX pump underspeed)"},
    {ch::ST19_1,  22.0f,  N,      kMain,         100, true,  "P3 (fuel pump underspeed)"},
    {ch::VT12_1,  -N,     40.0f,  kMain,         100, true,  "P4 (pump vibration)"},
    {ch::VT19_1,  -N,     40.0f,  kMain,         100, true,  "P3 (pump vibration)"},
    // Chamber pressure: median of PT-28, PT-29-1, PT-29-2 (2 out of 3).
    {ch::PT28,    18.2f,  N,      kMain,          20, false, "P1/P2 (Pc floor)"},
    {ch::PT28,    -N,     26.0f,  kMain,          10, true,  "P1/P2 (Pc maximum)"},
    {ch::TT26_1,  -N,     200.f,  kMain,          50, true,  "P1 (jacket outlet)"},
    {ch::TT31_1,  -N,     700.f,  kMain,          50, true,  "P1 (throat wall)"},
    {ch::VT33,    -N,     150.f,  kMain,          20, true,  "P2 (instability)"},
    {ch::ET36_1A, 39.6f,  N,      kHotRun,        50, false, "EL (battery 1 low)"},
    {ch::ET36_2A, 39.6f,  N,      kHotRun,        50, false, "EL (battery 2 low)"},
    // Battery current: sensor list Rev A expects > 250 A while the pumps spin up and
    // ~195 A at the end of the discharge, so the old 150 A / 50 ms aborted
    // every start. 300 A, and 300 ms in START: PLACEHOLDER until EL sets it.
    {ch::IT36_1A, -N,     300.f,  kPowered,       50, true,  "EL (battery 1 current)",   300},
    {ch::IT36_2A, -N,     300.f,  kPowered,       50, true,  "EL (battery 2 current)",   300},
    {ch::TT37_1,  -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT37_2,  -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT37_3,  -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT37_4,  -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT38_1,  -N,     80.0f,  kPowered,      500, false, "EL (controller hot)"},
    {ch::TT39_1,  -N,     80.0f,  kPowered,      500, false, "EL (controller hot)"},
};
// clang-format on

const size_t kRedlineCount = sizeof(kRedlines) / sizeof(kRedlines[0]);
static_assert(sizeof(kRedlines) / sizeof(kRedlines[0]) <= 32,
              "Sequencer holds 32 redlines (kMaxRedlines in limits.h); make it larger");

bool redlineBypassAllowed(uint8_t channel) {
    return channel == ch::TT37_1 || channel == ch::TT37_2 || channel == ch::TT37_3 || channel == ch::TT37_4;
}

Reading readChannel(const float* value, const uint8_t* status, uint8_t ch) {
    Reading r;
    if (ch >= kChannelCount) return r;
    r.valid = status[ch] == static_cast<uint8_t>(ChannelStatus::Ok) && std::isfinite(value[ch]);
    r.value = value[ch];
    return r;
}

const char* redlineTag(const Redline& r) {
    const uint8_t g = groupOf(r.channel);
    if (g != kNoGroup) return kGroups[g].tag;
    return r.channel < kChannelCount ? kChannels[r.channel].tag : "?";
}

bool redlineCovers(const Redline& r, uint8_t channel) {
    if (r.channel == channel) return true;
    const uint8_t g = groupOf(r.channel);
    return g != kNoGroup && g == groupOf(channel);
}

namespace {
bool apart(float a, float b, float span, const VoteTolerance& tol) {
    const float mean = 0.5f * (std::fabs(a) + std::fabs(b));
    const float tolerance = std::fmax(tol.pct / 100.0f * mean, tol.spanPct / 100.0f * span);
    return std::fabs(a - b) > tolerance;
}
}  // namespace

Reading readGroup(const float* value, const uint8_t* status, uint8_t group, bool safeSideHigh,
                  const VoteTolerance& tol) {
    if (group >= kGroupCount) return Reading{};
    const SensorGroup& g = kGroups[group];
    float v[kMaxGroupSize];
    uint8_t n = 0;
    for (uint8_t m = 0; m < g.count && m < kMaxGroupSize; ++m) {
        const Reading r = readChannel(value, status, g.member[m]);
        if (r.valid) v[n++] = r.value;
    }
    Reading r;
    r.used = n;
    if (n == 0) return r;
    r.valid = true;
    for (uint8_t i = 1; i < n; ++i) r.spread = std::fmax(r.spread, std::fabs(v[i] - v[0]));
    if (n == 3) r.spread = std::fmax(r.spread, std::fabs(v[2] - v[1]));
    const float span = tol.span[group] > 0 ? tol.span[group] : kChannels[g.member[0]].max - kChannels[g.member[0]].min;
    if (n == 1) {
        r.value = v[0];
    } else if (n == 2) {
        if (!apart(v[0], v[1], span, tol)) {
            r.value = 0.5f * (v[0] + v[1]);
        } else {
            r.disagree = true;
            r.value = safeSideHigh ? std::fmax(v[0], v[1]) : std::fmin(v[0], v[1]);
        }
    } else {
        // Median of three (by comparison: exactly one of the readings).
        const float lo = std::fmin(v[0], std::fmin(v[1], v[2]));
        const float hi = std::fmax(v[0], std::fmax(v[1], v[2]));
        const float med = std::fmax(std::fmin(v[0], v[1]), std::fmin(std::fmax(v[0], v[1]), v[2]));
        r.value = med;
        r.disagree = apart(lo, med, span, tol) || apart(hi, med, span, tol);
    }
    return r;
}

Reading readVoted(const float* value, const uint8_t* status, uint8_t channel, bool safeSideHigh,
                  const VoteTolerance& tol) {
    const uint8_t g = groupOf(channel);
    if (g != kNoGroup) return readGroup(value, status, g, safeSideHigh, tol);
    Reading r = readChannel(value, status, channel);
    r.used = r.valid ? 1 : 0;
    return r;
}

}  // namespace helios
