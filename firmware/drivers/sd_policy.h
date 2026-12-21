// HELIOS 1 firmware — when the SD logger may wait for the card, and when it
// must give the card up. Arduino-free, so it is tested on the PC
// (test_watchdog.cpp); src/sd_logger.cpp does the card work.
#pragma once

#include <cstdint>

#include "helios/io.h"
#include "helios/types.h"

namespace helios {
namespace fw {

// SdFat waits inside the call for sync(), close() and the pre-allocation of a
// new file: up to 1 s, on the loop that kicks the 57 ms watchdog. A trip drops
// every output at once, without the ordered abort. So the logger waits only
// where that changes nothing: SAFE or SAFING with every output off but the
// beacon (contactors open, no valve opened by hand). Not in ARMED or READY:
// there the contactors are closed and the tanks may be under pressure.
constexpr bool sdMayWait(State state, uint16_t outputs) {
    return (state == State::Safe || state == State::Safing) &&
           (outputs & static_cast<uint16_t>(~bit(out::HL1_BEACON))) == 0;
}

// A card that stays busy while data waits for it never reports a write error,
// it just writes nothing. An SD card must finish a write within 250 ms
// (SDXC: 500 ms); after limitMs without a pause it has failed.
class SdBusyWatch {
public:
    explicit SdBusyWatch(uint32_t limitMs = 1000) : limitMs_(limitMs) {}

    // Call on every pass. True = the card has failed.
    bool update(bool dataWaiting, bool busy, uint32_t nowMs) {
        if (!dataWaiting || !busy) {
            waiting_ = false;
            return false;
        }
        if (!waiting_) {
            waiting_ = true;
            since_ = nowMs;
        }
        return nowMs - since_ >= limitMs_;
    }

private:
    uint32_t limitMs_;
    uint32_t since_ = 0;
    bool waiting_ = false;
};

}  // namespace fw
}  // namespace helios
