// HELIOS 1 firmware — channels the PCU reads itself (not over SPI), wiring
// schematic Rev B.4:
//
//   "CAN 1" / "CAN 2"  TT-38-CAN/TT-39-CAN (controller temp), BUS-1/2 (bus
//                      voltage) from the STATUS frames of VESC 1 / VESC 2
//                      (both on the CAN1 bus, ids vesc.*_can_id)
//   "HS0".."HS5"       pulse inputs (A21 comparators): HS0 ST-12-1, HS1
//                      ST-19-1, HS2 FT-21-1, HS3 ST-12-2, HS4 ST-19-2,
//                      HS5 FT-21-2 (Teensy pins 2, 3, 4, 36, 37, 33)
//   "A0".."A3"         Teensy ADC (pins 14..17): TT-37-1..4 battery pack
//                      NTCs, 10k pull-up to +3V3_PCU on A5, ratiometric to
//                      the Teensy ADC reference (the same 3.3 V)
//   inputs             the 10 discrete inputs (in::), A21 TCA9555 0x21
//
// Arduino-free: the Teensy glue samples the pins and hands raw numbers in;
// this file turns them into Snapshot values and statuses. A channel whose
// scaling is not known reports NotFitted, never a made-up value.
#pragma once

#include <cstdint>

#include "helios/limits.h"
#include "helios/sequencer.h"
#include "vesc_can.h"

namespace helios {
namespace fw {

// NTC on a Teensy ADC pin with a pull-up to the ADC reference.
struct NtcCal {
    bool fitted = true;
    float r25 = 10000.0f;
    float beta = 3950.0f;
    float pullupOhms = 10000.0f;
};

// Pulse frequency -> engineering value: value = Hz * perHz.
struct PulseCal {
    bool fitted = false;
    float perHz = 0;
    uint16_t timeoutMs = 200;  // no edge this long -> value 0 (stopped)
};

struct LocalIoConfig {
    static constexpr uint8_t kAdcCount = 4;
    static constexpr uint8_t kPulseCount = 6;
    uint16_t adcFullScale = 4095;  // 12 bit
    NtcCal ntc[kAdcCount];
    PulseCal hs[kPulseCount];
    uint8_t pulseWired = (1u << kPulseCount) - 1u;  // bit n: HSn has a pin
    // Raw bit i of the input expander = in:: input i. Set a bit here for an
    // input whose isolator stage inverts (ISO1212: it does not).
    uint16_t inputInvert = 0;

    LocalIoConfig() {
        // Pump speed: 1 pulse per revolution: krpm = Hz * 60 / 1000.
        hs[0] = hs[1] = hs[3] = hs[4] = PulseCal{true, 0.06f, 200};
        // FT-21-1/2 fuel flow meters (HS2, HS5): K factor not known -> NotFitted.
    }
};

// A pulse input as the interrupt sees it: edge() once per rising edge.
//   - An edge closer than kMinPeriodUs to the last one is noise and is
//     dropped (5 kHz; the fastest real signal, a pump at 40 krpm with 2
//     pulses per turn, is 1.3 kHz).
//   - After kRestartUs without an edge the input counts as stopped: the next
//     edge starts a new run, and the periods of the old run are not used.
//   - The value is the median of the last kHistory periods of the run, and
//     needs kMinRun edges (3 periods) first: one or two noise edges on a
//     stopped pump give no speed at all, and one spike between two real
//     edges (two short periods) does not move the median.
struct PulseSample {
    static constexpr uint8_t kHistory = 5;
    static constexpr uint32_t kMinPeriodUs = 200;
    static constexpr uint32_t kRestartUs = 200000;
    static constexpr uint32_t kMinRun = 4;
    uint32_t lastPeriodUs = 0;  // time between the last two edges of the run, 0 = none yet
    uint32_t lastEdgeMs = 0;
    uint32_t edges = 0;          // all accepted edges (diagnostics)
    uint32_t run = 0;            // edges in the current run
    uint32_t lastEdgeUs = 0;
    uint32_t periodUs[kHistory] = {};  // period k of the run at [k % kHistory]

    // One rising edge (from the interrupt).
    void edge(uint32_t nowUs, uint32_t nowMs);
    // Median of the last kHistory periods of the run; 0 before kMinRun edges.
    uint32_t medianPeriodUs() const;
};

// The pulse and NTC calibrations from the limits file
// (pump.speed_pulses_per_rev, flow.ft21_N_pulses_per_litre, ntc.*).
LocalIoConfig localIoConfigFrom(const Limits& l);

class LocalInputs {
public:
    explicit LocalInputs(const LocalIoConfig& cfg = LocalIoConfig{});

    // Fill the CAN, pulse, ADC channels and the inputs into the snapshot.
    // adcCounts: kAdcCount raw ADC readings, hs: kPulseCount samples,
    // inputBits: raw input expander bits, vesc: the two VESC statuses.
    void fill(Snapshot& s, uint32_t nowMs, uint16_t inputBits, const uint16_t* adcCounts,
              const PulseSample* hs, const VescStatus& vesc1, const VescStatus& vesc2) const;

    const LocalIoConfig& config() const { return cfg_; }

    // Where a channel comes from, parsed from its daq text. Public for tests.
    enum class Source : uint8_t { None, Can, Pulse, Adc };
    struct Slot {
        Source source = Source::None;
        uint8_t index = 0;  // CAN bus 0/1, HS n, A n
    };
    static Slot parseDaq(const char* daq);

private:
    LocalIoConfig cfg_;
    Slot slot_[kChannelCount];
};

}  // namespace fw
}  // namespace helios
