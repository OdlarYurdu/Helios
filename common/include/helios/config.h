// HELIOS 1 — sequencer timings and set points.
//
// Values marked PLACEHOLDER are owed by another team (HEL1-ELEC-002 §6.7
// and §9). These are the BUILT-IN values: the PCU reads the values it uses
// from helios1-limits.txt on its SD card at power-on (helios/limits.h,
// docs/LIMITS.md). After changing a value here, regenerate the example:
//   helios1-sim --write-limits config/helios1-limits.txt
#pragma once

#include <cstdint>

namespace helios {

struct SequencerConfig {
    // Pumps
    // Mainstage speed of each pump, [0] = LOX (PU1), [1] = fuel (PU2).
    // LOX: 46 krpm, fixed by the pump team (Dec 2026); ELEC-002 §2.2 said
    // ≤ 55 krpm. Fuel: the pump is being redesigned, 46 krpm is a PLACEHOLDER
    // until its team answers. Head rise and rpm limits at 46 krpm are still
    // owed by the pump team: see redlines.cpp.
    float pumpSetpointKrpm[2] = {46.0f, 46.0f};
    float pumpsStoppedKrpm = 1.0f;

    // Link
    uint32_t heartbeatTimeoutMs = 250;  // ELEC-002 §6.7

    // Pre-charge (ELEC-002 §4.3)
    float prechargeGoodFraction = 0.95f;
    float prechargeFailFraction = 0.90f;
    uint32_t prechargeMaxMs = 2000;
    uint32_t prechargeOverlapMs = 100;  // K on -> 100 ms -> KP off
    uint32_t contactorConfirmMs = 200;  // aux contact must follow
    float minPackVoltage = 30.0f;       // below this the pack is not connected

    // Pressurize (ELEC-001 §8, S2)
    float tankBandLowBar = 3.5f;
    float tankBandHighBar = 4.0f;
    uint32_t tankBandHoldMs = 5000;
    uint32_t pressurizeTimeoutMs = 60000;

    // LOX chill-down (S3) — PLACEHOLDER, owed by P4
    float chillTempC = -170.0f;
    float npshMinBarA = 3.0f;
    uint32_t chillHoldMs = 3000;        // must stay cold this long (no chatter at the limit)
    uint32_t chilldownTimeoutMs = 300000;

    // Terminal count and ignition (S5, S6)
    int32_t countdownMs = 10000;        // T-10 s
    int32_t ignitionAtMs = -1500;       // spark on
    int32_t igniterConfirmByMs = -500;
    float igniterConfirmA = 1.0f;       // PLACEHOLDER, owed by Deputy CE

    // Start (S7)
    int32_t loxMainOpenMs = 100;
    int32_t rampStartMs = 100;
    int32_t rampEndMs = 800;
    int32_t sparkOffMs = 500;
    int32_t pcCheck1Ms = 300;
    float pcCheck1Bar = 2.0f;
    int32_t pcCheck2Ms = 1000;
    float pcCheck2Bar = 16.0f;

    // TVC servos (2 x PWM from the Teensy). For the static fire they hold a
    // fixed angle from ARMED until SAFE; FIRE needs both within tolerance.
    // Angle per servo is an assumption: confirm with the TVC team.
    float tvcHoldDeg[2] = {5.0f, 5.0f};
    float tvcToleranceDeg = 0.5f;

    // Shutdown and purge (S9, S10)
    uint32_t pumpRampDownMs = 400;
    uint32_t fuelMainLagMs = 200;       // LOX main first, fuel 0.2 s later
    uint32_t shutdownTimeoutMs = 3000;
    uint32_t purgeMs = 5000;

    // Propellant use. NOT used by the sequencer: the console uses them to warn
    // when the burn time set does not fit the propellant left above the
    // LT-06 / LT-09 low-level limits (which would end the burn with an abort).
    // PLACEHOLDER: from the simulator's tank model until S3 (tanks) and
    // P3/P4 (flow at 46 krpm) send numbers.
    float tankLitres[2] = {6.6f, 6.6f};    // [0] LOX, [1] fuel: volume at 100 % level
    float burnFlowLps[2] = {0.52f, 0.52f}; // flow in mainstage [L/s]
    float chillLoxLitres = 1.3f;           // LOX used by the chill-down (S3) before READY
    float startLitres = 0.7f;              // per tank, from FIRE to mainstage (count, start)
};

}  // namespace helios
