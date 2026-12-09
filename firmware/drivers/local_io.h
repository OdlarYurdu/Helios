// HELIOS 1 firmware — channels the PCU reads itself (not over SPI):
//
//   "CAN 1" / "CAN 2"  TT-38-CAN/TT-39-CAN (controller temp), BUS-1/2 (bus
//                      voltage) from the VESC STATUS frames (VescStatus)
//   "HS0".."HS5"       pulse inputs (sensor list Rev B): HS0 ST-12-1,
//                      HS1 ST-19-1, HS2 FT-21-1 (the three wired today),
//                      HS3 ST-12-2, HS4 ST-19-2, HS5 FT-21-2
//   "A0".."A5"         Teensy ADC: LP-06 point level sensors (25/50/75/100 %),
//                      ZT-40-1/2 TVC position
//
// Rev B has 6 pulse inputs but the Teensy has pins for 3 today (HS0..HS2):
// pulseWired says which are wired; the others report NotFitted until the
// stage 2 board (v0.9) adds them.
//   inputs             the 10 discrete inputs (in::), through 2 x 74HC165
//
// Arduino-free: the Teensy glue samples the pins and hands raw numbers in;
// this file turns them into Snapshot values and statuses.
//
// Calibrations are PLACEHOLDERS (marked below). A channel whose sensor or
// scaling is not chosen yet reports NotFitted, never a made-up value.
#pragma once

#include <cstdint>

#include "helios/limits.h"
#include "helios/sequencer.h"
#include "vesc_can.h"

namespace helios {
namespace fw {

// Linear volts -> engineering value (two points).
struct AnalogCal {
    bool fitted = false;
    float v0 = 0, value0 = 0;
    float v1 = 3.3f, value1 = 3.3f;
};

// Pulse frequency -> engineering value: value = Hz * perHz.
struct PulseCal {
    bool fitted = false;
    float perHz = 0;
    uint16_t timeoutMs = 200;  // no edge this long -> value 0 (stopped)
};

struct LocalIoConfig {
    static constexpr uint8_t kAdcCount = 6;
    static constexpr uint8_t kPulseCount = 6;
    float adcRefV = 3.3f;
    uint16_t adcFullScale = 4095;  // 12 bit
    AnalogCal adc[kAdcCount];
    PulseCal hs[kPulseCount];
    uint8_t pulseWired = (1u << kPulseCount) - 1u;  // bit n: HSn has a pin
    // LP-06 point level sensors on A0..A3: "wet" when the output is below
    // this many volts (limits file: lp06.wet_below_v). 0 = sensor not chosen
    // -> NotFitted.
    float lp06WetBelowV = 0;
    // Raw bit i of the 74HC165 chain = in:: input i. Set a bit here for an
    // input whose optocoupler stage inverts.
    uint16_t inputInvert = 0;

    LocalIoConfig() {
        // TVC feedback pots: PLACEHOLDER 0.3 V = -10°, 3.0 V = +10°.
        adc[4] = AnalogCal{true, 0.3f, -10.0f, 3.0f, 10.0f};
        adc[5] = adc[4];
        // LP-06 A0..A3: threshold not chosen -> NotFitted.
        // Pump speed: PLACEHOLDER 1 pulse per revolution: krpm = Hz * 60 / 1000.
        hs[0] = hs[1] = hs[3] = hs[4] = PulseCal{true, 0.06f, 200};
        // FT-21-1/2 fuel flow meters (HS2, HS5): K factor not known -> NotFitted.
    }
};

// A pulse input as the glue sees it: edges counted by an interrupt.
struct PulseSample {
    uint32_t lastPeriodUs = 0;  // time between the last two edges, 0 = none yet
    uint32_t lastEdgeMs = 0;
    uint32_t edges = 0;
};

// The pulse and Teensy ADC calibrations from the limits file
// (pump.speed_pulses_per_rev, flow.ft21_N_pulses_per_litre, tvc.fb*_v_*,
// lp06.wet_below_v).
LocalIoConfig localIoConfigFrom(const Limits& l);

class LocalInputs {
public:
    explicit LocalInputs(const LocalIoConfig& cfg = LocalIoConfig{});

    // Fill the CAN, pulse, ADC channels and the inputs into the snapshot.
    // adcCounts: kAdcCount raw ADC readings, hs: kPulseCount samples,
    // inputBits: raw 74HC165 bits, vesc: the two VESC statuses.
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
