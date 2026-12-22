// HELIOS 1 — abort limits (redlines).
//
// Source: HEL1-ELEC-002 Rev C.5 §6.7, channels from sensor list Rev A. A limit
// on a redundant group (kGroups) is checked against the group's vote
// (readGroup). Limits the electronics team has set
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
    uint8_t channel;     // the channel, or the first member of its group (kGroups)
    float low;           // abort below this (-kNoLimit = none)
    float high;          // abort above this (+kNoLimit = none)
    uint16_t states;     // stateBit() mask: where the limit is active
    uint16_t persistMs;  // must be out of limits this long
    bool placeholder;    // true = number not confirmed yet
    const char* owner;   // team that owes / owns the number
    // In START only: must be out of limits this long instead (0 = persistMs).
    // The battery current runs high while the pumps spin up.
    uint16_t persistStartMs = 0;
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

// The tag a limit is written for in the limits file and shown on the
// console: the group tag ("PT-20") for a group, else the channel tag.
const char* redlineTag(const Redline& r);
// True if the limit watches this channel (itself or a member of its group).
bool redlineCovers(const Redline& r, uint8_t channel);

// Result of reading one channel, or a redundant group.
struct Reading {
    bool valid = false;     // at least one healthy sensor
    float value = 0;
    bool disagree = false;  // two or more healthy, but further apart than the tolerance
    uint8_t used = 0;       // healthy members the value came from
    float spread = 0;       // highest minus lowest healthy member
};

// When two healthy readings disagree: further apart than tolerancePct of
// their mean, and further than toleranceSpanPct of the sensor range (the
// second keeps readings near zero from "disagreeing" by noise).
// vote.tolerance_pct / vote.tolerance_span_pct in the limits file.
struct VoteTolerance {
    float pct = 5.0f;
    float spanPct = 1.0f;
    // Sensor range (max - min) of each group from range.TAG of the limits
    // file; 0 = the built-in range. Filled by voteToleranceOf (limits.h).
    float span[kGroupCount] = {};
};

// Voting rule ("HELIOS 1 — Electronics: sensors and communication" §5,
// sensor list Rev A group B):
//   one healthy member      its value
//   two healthy, agreeing   the average
//   two healthy, apart      disagree; the value on the safe side (higher for
//                           a high limit, lower for a low limit)
//   three healthy           the median: one wrong sensor can neither trip nor
//                           hide a limit; disagree if any is apart from it
//   none healthy            not valid (an abort limit then aborts: "no
//                           healthy sensor")
Reading readGroup(const float* value, const uint8_t* status, uint8_t group, bool safeSideHigh,
                  const VoteTolerance& tol = VoteTolerance{});
// The vote of the channel's group, or the channel alone if it has none.
Reading readVoted(const float* value, const uint8_t* status, uint8_t channel, bool safeSideHigh,
                  const VoteTolerance& tol = VoteTolerance{});
Reading readChannel(const float* value, const uint8_t* status, uint8_t ch);

}  // namespace helios
