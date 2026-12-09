#include "helios/propellant.h"

#include <cmath>

#include "helios/channels.h"
#include "helios/redlines.h"

namespace helios {

BurnFit burnTimeAvailable(const Limits& l, State state, const float* value, const uint8_t* status) {
    BurnFit fit;
    // Once the igniter fires the count and start are spent; the burn itself
    // is watched by the redlines.
    if (static_cast<uint8_t>(state) >= static_cast<uint8_t>(State::Ignition)) return fit;
    const bool beforeReady = static_cast<uint8_t>(state) < static_cast<uint8_t>(State::Ready);
    const uint8_t levelCh[2] = {ch::LT06, ch::LT09};
    float best = 0;
    for (uint8_t i = 0; i < 2; ++i) {
        const Reading r = readChannel(value, status, levelCh[i]);
        if (!r.valid) return fit;
        float limit = 0;
        for (uint8_t k = 0; k < l.redlineCount; ++k) {
            const Redline& rl = l.redlines[k];
            if (rl.channel == levelCh[i] && rl.low > -kNoLimit && !rl.bypassed &&
                (rl.states & stateBit(State::Mainstage)))
                limit = rl.low;
        }
        float litres = (r.value - limit) / 100.0f * l.cfg.tankLitres[i] - l.cfg.startLitres;
        if (i == 0 && beforeReady) litres -= l.cfg.chillLoxLitres;
        const float flow = l.cfg.burnFlowLps[i] > 0 ? l.cfg.burnFlowLps[i] : 1.0f;
        const float seconds = std::fmax(0.0f, litres / flow);
        if (i == 0 || seconds < best) {
            best = seconds;
            fit.tank = i;
        }
    }
    // The stage counts from T0; mainstage starts at the second Pc check.
    fit.known = true;
    fit.seconds = best + static_cast<float>(l.cfg.pcCheck2Ms) / 1000.0f;
    return fit;
}

}  // namespace helios
