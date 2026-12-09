#include "helios/redlines.h"

#include <cmath>

namespace helios {
namespace {

constexpr uint16_t sb(State s) { return stateBit(s); }

constexpr uint16_t kAll = 0x0FFF;
constexpr uint16_t kMain = sb(State::Mainstage);
constexpr uint16_t kHotRun = sb(State::Start) | sb(State::Mainstage);
constexpr uint16_t kTanksPressed = sb(State::Pressurize) | sb(State::Chilldown) | sb(State::Ready) |
                                   sb(State::Terminal) | sb(State::Ignition) | sb(State::Start) |
                                   sb(State::Mainstage) | sb(State::Shutdown);
constexpr uint16_t kPowered = kAll & ~sb(State::Safe);

constexpr float N = kNoLimit;

}  // namespace

// clang-format off
const Redline kRedlines[] = {
    // channel     pair         low     high    active         ms   placeholder owner
    {ch::PT04_1,  ch::PT04_2,   -N,     5.0f,   kTanksPressed,  50, true,  "S3 (LOX tank MEOP)"},
    {ch::PT07_1,  ch::PT07_2,   -N,     5.0f,   kTanksPressed,  50, true,  "S3 (fuel tank MEOP)"},
    {ch::PT11,    kNoChannel,   2.5f,   N,      kMain,          50, true,  "P4 (LOX NPSH)"},
    {ch::PT18,    kNoChannel,   2.5f,   N,      kMain,          50, true,  "P3 (fuel NPSH)"},
    {ch::TT10,    kNoChannel,   -N,     -165.f, kMain,         100, true,  "P4 (LOX too warm)"},
    {ch::LT06,    kNoChannel,   5.0f,   N,      kHotRun,       100, true,  "S3 (LOX tank low level)"},
    {ch::LT09,    kNoChannel,   5.0f,   N,      kHotRun,       100, true,  "S3 (fuel tank low level)"},
    // Pump speed: set point 26 krpm; overspeed 26 x 1.15 = 30, underspeed
    // 26 x 0.85 = 22. PLACEHOLDER until the pump team confirms them.
    {ch::ST12,    kNoChannel,   -N,     30.0f,  kAll,           10, true,  "P4 (LOX pump overspeed)"},
    {ch::ST19,    kNoChannel,   -N,     30.0f,  kAll,           10, true,  "P3 (fuel pump overspeed)"},
    {ch::ST12,    kNoChannel,   22.0f,  N,      kMain,         100, true,  "P4 (LOX pump underspeed)"},
    {ch::ST19,    kNoChannel,   22.0f,  N,      kMain,         100, true,  "P3 (fuel pump underspeed)"},
    {ch::VT12,    kNoChannel,   -N,     40.0f,  kMain,         100, true,  "P4 (pump vibration)"},
    {ch::VT19,    kNoChannel,   -N,     40.0f,  kMain,         100, true,  "P3 (pump vibration)"},
    {ch::PT28,    ch::PT29,     18.2f,  N,      kMain,          20, false, "P1/P2 (Pc floor)"},
    {ch::PT28,    ch::PT29,     -N,     26.0f,  kMain,          10, true,  "P1/P2 (Pc maximum)"},
    {ch::TT26,    kNoChannel,   -N,     200.f,  kMain,          50, true,  "P1 (jacket outlet)"},
    {ch::TT31,    kNoChannel,   -N,     700.f,  kMain,          50, true,  "P1 (throat wall)"},
    {ch::VT33,    kNoChannel,   -N,     150.f,  kMain,          20, true,  "P2 (instability)"},
    {ch::ET36_1,  kNoChannel,   39.6f,  N,      kHotRun,        50, false, "EL (battery 1 low)"},
    {ch::ET36_2,  kNoChannel,   39.6f,  N,      kHotRun,        50, false, "EL (battery 2 low)"},
    {ch::IT36_1,  kNoChannel,   -N,     150.f,  kPowered,       50, false, "EL (battery 1 current)"},
    {ch::IT36_2,  kNoChannel,   -N,     150.f,  kPowered,       50, false, "EL (battery 2 current)"},
    {ch::TT37_1,  kNoChannel,   -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT37_2,  kNoChannel,   -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT37_3,  kNoChannel,   -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT37_4,  kNoChannel,   -N,     60.0f,  kPowered,      500, false, "EL (pack hot)"},
    {ch::TT38,    kNoChannel,   -N,     80.0f,  kPowered,      500, false, "EL (controller hot)"},
    {ch::TT39,    kNoChannel,   -N,     80.0f,  kPowered,      500, false, "EL (controller hot)"},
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

Reading readPair(const float* value, const uint8_t* status, uint8_t a, uint8_t b, bool safeSideHigh) {
    if (b == kNoChannel) return readChannel(value, status, a);
    const Reading ra = readChannel(value, status, a);
    const Reading rb = readChannel(value, status, b);
    if (ra.valid && !rb.valid) return ra;
    if (!ra.valid && rb.valid) return rb;
    if (!ra.valid && !rb.valid) return Reading{};

    Reading r;
    r.valid = true;
    const float span = kChannels[a].max - kChannels[a].min;
    const float mean = 0.5f * (std::fabs(ra.value) + std::fabs(rb.value));
    const float tolerance = std::fmax(0.05f * mean, 0.01f * span);
    if (std::fabs(ra.value - rb.value) <= tolerance) {
        r.value = 0.5f * (ra.value + rb.value);
    } else {
        r.disagree = true;
        r.value = safeSideHigh ? std::fmax(ra.value, rb.value) : std::fmin(ra.value, rb.value);
    }
    return r;
}

}  // namespace helios
