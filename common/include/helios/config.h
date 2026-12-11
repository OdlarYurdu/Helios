// HELIOS 1 — sequencer timings and set points, and the PCU hardware
// settings (every value of the limits file outside the redlines and the
// per-channel ranges and nominal bands).
//
// Values marked PLACEHOLDER are owed by another team (HEL1-ELEC-002 §6.7
// and §9). These are the BUILT-IN values: the PCU reads the values it uses
// from helios1-limits.txt on its SD card at power-on (helios/limits.h,
// docs/LIMITS.md). After changing a value here, regenerate the example:
//   helios1-logdecode --write-limits config/helios1-limits.txt
#pragma once

#include <cstdint>

namespace helios {

struct SequencerConfig {
    // Pumps
    // Mainstage speed of each pump, [0] = LOX (PU1), [1] = fuel (PU2).
    // 26 krpm for both (pump team, Dec 2026; was 46, and 55 in ELEC-002 §2.2).
    // The impellers are redesigned for 26 krpm, so the pressure targets stay:
    // LOX pump out ~27 bar, fuel pump out ~32 bar, Pc 20 bar. The pump team
    // still has to confirm the outlet pressures and the speed limits at
    // 26 krpm: see redlines.cpp (ST-12 / ST-19).
    float pumpSetpointKrpm[2] = {26.0f, 26.0f};
    // Speed the impellers are designed for. The test plant uses it: pump
    // rise = design rise x (n / design)^2 (affinity law).
    float pumpDesignKrpm = 26.0f;
    // Highest set point the PCU ever sends to a VESC (the driver clamps).
    // Above the set point, below the overspeed limit. PLACEHOLDER.
    float pumpMaxKrpm = 28.0f;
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
    // A go/no-go check lost in TERMINAL aborts once it has stayed lost this
    // long (a short dip, e.g. the fuel line filling when V13 opens, does not
    // waste the chill-down). At spark-on every check must be good: no
    // grace there. Switches and the heartbeat have their own aborts.
    uint32_t fireCheckHoldMs = 50;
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
    // SAFING: the contactors open once both pumps read stopped, or after
    // this long at the latest (a failed speed sensor; the pump command is
    // already zero).
    uint32_t contactorOpenMaxMs = 5000;

    // Propellant use. NOT used by the sequencer: the console uses them to warn
    // when the burn time set does not fit the propellant left above the
    // LT-06 / LT-09 low-level limits (which would end the burn with an abort).
    // PLACEHOLDER: from the old desk model's tanks until S3 (tanks) and
    // P3/P4 (flow at 26 krpm) send numbers.
    float tankLitres[2] = {6.6f, 6.6f};    // [0] LOX, [1] fuel: volume at 100 % level
    float burnFlowLps[2] = {0.52f, 0.52f}; // flow in mainstage [L/s]
    float chillLoxLitres = 1.3f;           // LOX used by the chill-down (S3) before READY
    float startLitres = 0.7f;              // per tank, from FIRE to mainstage (count, start)

    // PCU hardware settings. NOT used by the sequencer: the firmware drivers
    // take them at boot (firmware/drivers/hw_config.h). PLACEHOLDERS until
    // the parts are chosen and measured on the bench.
    uint32_t pumpPolePairs = 1;            // motor pole pairs: VESC ERPM = rpm x pole pairs
    float speedPulsesPerRev = 1.0f;        // ST-12 / ST-19 speed pickup pulses per revolution
    uint32_t vescCanId[2] = {1, 2};        // VESC 1 (LOX), VESC 2 (fuel), both on CAN1: set the same in VESC Tool
    float ft21PulsesPerLitre[2] = {0, 0};  // FT-21-1 / FT-21-2 (LWGY-15) K factor, each calibrated with ethanol; 0 = not known: "not fitted"
    uint32_t tvcCenterUs[2] = {1500, 1500};  // servo pulse at 0 deg
    float tvcUsPerDeg[2] = {10.0f, 10.0f};   // pulse change per degree; negative = servo mirrored
    float tvcFbVoltsAtMinus10[2] = {0.5f, 0.5f};  // ZT-40 feedback wiper (0-5 V on +5V_REF) at -10 deg
    float tvcFbVoltsAtPlus10[2] = {4.5f, 4.5f};   // ... and at +10 deg
    uint32_t pcuIp = (10u << 24) | (10u << 16) | (0u << 8) | 10u;  // 10.10.0.10 on the fiber link

    // Signal conditioning on the ADS131M08 boards (wiring schematic Rev B.4,
    // hardware/wiring; the firmware sensor frontend takes them at boot).
    // Input range +-1.2 V. Divider = volts at the ADC per volt at the sensor.
    // Values are the schematic's parts; measure each board on the bench.
    float loopShuntOhms = 56.0f;           // 4-20 mA transmitters (20 mA -> 1.12 V)
    float ratioDivider = 0.25f;            // 0.5-4.5 V sensors (4.75 V -> 1.19 V)
    float hass400ZeroV = 0.0f;             // IT-36: LEM HASS 400-S, OUT - REF read differentially: 0 V at 0 A
    float hass400VPerA = 0.0015625f;       //   0.625 V at 400 A
    float hass400Divider = 0.5f;           //   2:1 on both legs: 0.3125 V at the ADC at 400 A
    float acs724ZeroV = 0.5f;              // IT-35: ACS724 0-20 A output at 0 A
    float acs724VPerA = 0.2f;              //   4.5 V at 20 A
    float acs724Divider = 0.25f;
    float batteryDivider = 0.02f;          // ET-36: 49.0k / 1.00k + AMC1311B (gain 1): 50.4 V -> 1.008 V
    float batteryBrokenBelowV = 30.0f;     // ET-36 live zero: the divider taps the pack after the fuse,
                                           //   before K1, so a healthy 12S pack never reads below ~36 V.
                                           //   Below this = broken wire, pack unplugged or fuse blown. 0 = off.
    float ntcR25Ohms = 10000.0f;           // TT-37/38/39: NTC 10k B3950 to ground,
    float ntcBeta = 3950.0f;               //   10k pull-up to the excitation voltage
    float ntcPullupOhms = 10000.0f;        //   (TT-38/39: +5V_REF, 4:1 divider to the ADS131M08;
    float ntcExciteV = 5.0f;               //    TT-37: 3.3 V on the Teensy ADC, ratiometric)
    float ntcDivider = 0.25f;
    float lp06WetAboveV = 0.80f;           // LP-06 diode (1N4148, 100 uA): wet (cold) at or above this [V]. PLACEHOLDER: set on the bench in LN2
    float ntcLoadOhms = 40000.0f;          // TT-38/39: the AFE 4:1 divider (30k + 10k) in parallel with the NTC; 0 = none

    // Dynamic channels on the AD7606 (+-5 V, 20 kSPS): RMS over a window.
    float pt28dMvPerBar = 72.52f;          // PT-28D: PCB 113B24, 5 mV/psi
    float vt33MvPerG = 10.0f;              // VT-33: PCB 352A60, 10 mV/g
    float adxlMvPerG = 20.0f;              // VT-12/19: ADXL1001, 20 mV/g (2.5 V at 0 g)
    // IEPE bias read-back (wiring Rev B.3): the A18 IEPE output is AC-coupled,
    // so the DC bias at the A18 terminal goes through R70 / R71 (470k / 100k
    // + 100 nF) to AD7606 D.6 (PT-28D) / D.7 (VT-33).
    float iepeBiasDivider = 0.162f;        // ADC volts per bias volt: 100k || 1 M AD7606 input = 90.9k / 560.9k.
                                           //   Measure on the bench (known bias in, D.6 / D.7 out).
    float iepeShortBelowV = 3.0f;          // bias below this = cable or sensor shorted -> Short. PLACEHOLDER. 0 = off
    float iepeOpenAboveV = 20.0f;          // bias above this = open (24 V compliance: open ~22-23 V) -> WireBroken.
                                           //   PLACEHOLDER until the sponsor sensor datasheets (bias typ. 8-12 V). 0 = off

    // Load cells on the ADS1220 (2 mV/V S-type cells), in mV/V of the
    // excitation. Level: empty and full tank readings, measured on the stand
    // (tank in place, pressurised); equal = not calibrated -> NotFitted.
    float lt06EmptyMvV = 0, lt06FullMvV = 0;  // LT-06 LOX tank (50 kg cell, 7.52 kg LOX)
    float lt09EmptyMvV = 0, lt09FullMvV = 0;  // LT-09 fuel tank (50 kg cell, 5.21 kg fuel)
    float wt34ZeroMvV = 0;                 // WT-34 thrust: reading with no thrust
    float wt34KnPerMvV = 2.4517f;          //   500 kg cell at 2 mV/V: 4.903 kN / 2 mV/V

    // A20 output stage: current read-back of each 24 V output (IS -> 1.2k
    // -> ADS7828). PLACEHOLDER until measured on a known load.
    float ioIsAmpsPerVolt = 1.25f;         // load A per IS volt (BTT6050-1ERA k_ILIS 1500 typ / 1.2 kOhm)
    float ioOpenLoadMa = 20.0f;            // on, settled, below this -> open load (report)
    float ioIsFaultV = 2.4f;               // IS at or above this -> switch fault (report)

    // Redundant sensors (kGroups): when two healthy members disagree. PLACEHOLDER.
    float votePct = 5.0f;                  // apart by more than this % of their mean
    float voteSpanPct = 1.0f;              // ... and by more than this % of the sensor range
    uint32_t voteWarnMs = 200;             // for this long -> SensorsDisagree event and console flag

    // Gauge sensors on bar(a) channels (range.TAG.reference = gauge) read
    // this much low: the PCU adds it. A barometric sensor can replace it later.
    float ambientBarA = 1.013f;

    // FT-14 LOX flow is calculated (no flow meter on the LOX side, sensor list Rev A):
    // Q = CdA x sqrt(2 x (PT-15 + ambient - Pc) / rho), Pc = the PT-28 vote.
    // CdA PLACEHOLDER until the cold-flow water test: from 0.52 L/s at a 6 bar
    // injector drop. Cross-checked against the LT-06 level fall (slow).
    float ft14CdAmm2 = 16.0f;              // LOX injector CdA [mm^2]
    float loxDensityKgM3 = 1140.0f;        // LOX density [kg/m^3] (also LT-06 kg -> %)
    float fuelDensityKgM3 = 820.0f;        // 90 % ethanol density [kg/m^3] (LT-09)
    float ft14CheckPct = 20.0f;            // FT-14 vs LT-06 fall apart by more -> event
    uint32_t ft14CheckWindowMs = 1000;     // LT-06 fall measured over this window
};

}  // namespace helios
