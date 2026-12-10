#include "local_io.h"

#include <cmath>

#include "helios/channels.h"
#include "helios/io.h"

namespace helios {
namespace fw {

namespace {
constexpr uint8_t st(ChannelStatus s) { return static_cast<uint8_t>(s); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
}  // namespace

LocalInputs::Slot LocalInputs::parseDaq(const char* d) {
    Slot s;
    if (!d) return s;
    if (d[0] == 'C' && d[1] == 'A' && d[2] == 'N' && d[3] == ' ' && (d[4] == '1' || d[4] == '2') && d[5] == 0) {
        s.source = Source::Can;
        s.index = static_cast<uint8_t>(d[4] - '1');
    } else if (d[0] == 'H' && d[1] == 'S' && isDigit(d[2]) && d[3] == 0 && d[2] - '0' < LocalIoConfig::kPulseCount) {
        s.source = Source::Pulse;
        s.index = static_cast<uint8_t>(d[2] - '0');
    } else if (d[0] == 'A' && isDigit(d[1]) && d[2] == 0 && d[1] - '0' < LocalIoConfig::kAdcCount) {
        s.source = Source::Adc;
        s.index = static_cast<uint8_t>(d[1] - '0');
    }
    return s;
}

LocalIoConfig localIoConfigFrom(const Limits& l) {
    LocalIoConfig c;
    const SequencerConfig& s = l.cfg;
    // krpm = Hz * 60 / pulses per rev / 1000
    const float ppr = s.speedPulsesPerRev > 0 ? s.speedPulsesPerRev : 1.0f;
    // Each pulse channel by its tag, wherever the channel table puts it:
    // ST-12/19 pump speed, FT-21-1/2: L/s = Hz / pulses per litre (0 = K
    // factor not known -> NotFitted).
    for (uint8_t ch = 0; ch < kChannelCount; ++ch) {
        const LocalInputs::Slot sl = LocalInputs::parseDaq(kChannels[ch].daq);
        if (sl.source != LocalInputs::Source::Pulse) continue;
        PulseCal& pc = c.hs[sl.index];
        if (kChannels[ch].unit == Unit::Krpm) {
            pc = PulseCal{true, 0.06f / ppr, pc.timeoutMs};
        } else if (ch == helios::ch::FT21_1 || ch == helios::ch::FT21_2) {
            const float k = s.ft21PulsesPerLitre[ch - helios::ch::FT21_1];
            pc = k > 0 ? PulseCal{true, 1.0f / k, pc.timeoutMs} : PulseCal{};
        }
    }
    for (auto& n : c.ntc) n = NtcCal{true, s.ntcR25Ohms, s.ntcBeta, s.ntcPullupOhms};
    return c;
}

LocalInputs::LocalInputs(const LocalIoConfig& cfg) : cfg_(cfg) {
    for (uint8_t c = 0; c < kChannelCount; ++c) slot_[c] = parseDaq(kChannels[c].daq);
}

void LocalInputs::fill(Snapshot& s, uint32_t nowMs, uint16_t inputBits, const uint16_t* adcCounts,
                       const PulseSample* hs, const VescStatus& vesc1, const VescStatus& vesc2) const {
    const uint16_t mask = static_cast<uint16_t>((1u << in::COUNT) - 1u);
    s.inputs = static_cast<uint16_t>((inputBits ^ cfg_.inputInvert) & mask);

    for (uint8_t c = 0; c < kChannelCount; ++c) {
        const Slot& sl = slot_[c];
        float& v = s.value[c];
        uint8_t& status = s.status[c];
        switch (sl.source) {
            case Source::None:
                break;
            case Source::Can: {
                const VescStatus& vs = sl.index ? vesc2 : vesc1;
                if (!vs.online) {
                    status = st(ChannelStatus::Stale);
                    break;
                }
                const Unit u = kChannels[c].unit;
                if (u == Unit::DegC) {
                    v = vs.tempFetC;
                } else if (u == Unit::V) {
                    v = vs.inputVoltageV;
                } else {
                    status = st(ChannelStatus::NotFitted);
                    break;
                }
                status = st(ChannelStatus::Ok);
                break;
            }
            case Source::Pulse: {
                const PulseCal& pc = cfg_.hs[sl.index];
                if (!pc.fitted || !hs || !(cfg_.pulseWired & (1u << sl.index))) {
                    status = st(ChannelStatus::NotFitted);
                    break;
                }
                const PulseSample& p = hs[sl.index];
                const bool moving = p.edges >= 2 && p.lastPeriodUs > 0 && nowMs - p.lastEdgeMs <= pc.timeoutMs;
                v = moving ? (1.0e6f / static_cast<float>(p.lastPeriodUs)) * pc.perHz : 0.0f;
                status = st(ChannelStatus::Ok);
                break;
            }
            case Source::Adc: {
                const NtcCal& nc = cfg_.ntc[sl.index];
                if (!nc.fitted || !adcCounts || kChannels[c].signal != Signal::Ntc) {
                    status = st(ChannelStatus::NotFitted);
                    break;
                }
                // Pull-up and ADC share the 3.3 V: the count is the ratio.
                const float q = static_cast<float>(adcCounts[sl.index]) / static_cast<float>(cfg_.adcFullScale);
                if (q >= 0.98f) {
                    status = st(ChannelStatus::WireBroken);  // NTC open: pulled to 3.3 V
                } else if (q <= 0.02f) {
                    status = st(ChannelStatus::Short);
                } else {
                    const float r = nc.pullupOhms * q / (1.0f - q);
                    v = 1.0f / (1.0f / 298.15f + std::log(r / nc.r25) / nc.beta) - 273.15f;
                    status = st(ChannelStatus::Ok);
                }
                break;
            }
        }
    }
}

}  // namespace fw
}  // namespace helios
