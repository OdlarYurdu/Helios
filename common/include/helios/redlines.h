// HELIOS 1 — abort limits (redlines).
//
// Source: HEL1-ELEC-002 Rev A §6.7. Limits the electronics team has set
// are marked final; all others are PLACEHOLDERS until the owning team
// sends a number. The PCU checks every redline 1000 times a second.
#pragma once

#include <cstddef>
#include <cstdint>

#include "helios/channels.h"
#include "helios/types.h"

namespace helios {

constexpr float kNoLimit = 1e9f;

constexpr uint16_t stateBit(State s) { return static_cast<uint16_t>(1u << static_cast<uint8_t>(s)); }

struct Redline {
    uint8_t channel;     // primary channel
    uint8_t pair;        // redundant partner, or kNoChannel
    float low;           // abort below this (-kNoLimit = none)
    float high;          // abort above this (+kNoLimit = none)
    uint16_t states;     // stateBit() mask: where the limit is active
    uint16_t persistMs;  // must be out of limits this long
    bool placeholder;    // true = number not confirmed yet
    const char* owner;   // team that owes / owns the number
    // true = switched off by the limits file ("redline.TAG.bypass = 1"),
    // because the sensor is not fitted. Only where redlineBypassAllowed().
    // The console and the SD log show every bypassed limit.
    bool bypassed = false;
};

// Limits the limits file may switch off. Only the battery pack temperatures
// TT-37-1..4: no sensor has been chosen for them yet, and with the sensor
// missing their limit aborts every test 0.5 s after ARM. All other limits
// can only be moved, never switched off.
bool redlineBypassAllowed(uint8_t channel);

extern const Redline kRedlines[];
extern const size_t kRedlineCount;

// Result of reading one channel, or a redundant pair.
struct Reading {
    bool valid = false;     // at least one healthy sensor
    float value = 0;
    bool disagree = false;  // both healthy, but more than 5 % apart
};

// Two-sensor rule from "HELIOS 1 — Electronics: sensors and communication"
// §5: if both read within 5 % take the average; if not, raise a warning and
// use the reading on the safe side (higher for a high limit, lower for a
// low limit); if one has failed, use the other.
Reading readPair(const float* value, const uint8_t* status, uint8_t a, uint8_t b, bool safeSideHigh);
Reading readChannel(const float* value, const uint8_t* status, uint8_t ch);

}  // namespace helios
