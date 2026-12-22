// HELIOS 1 — a simple model of the test stand, for the automated tests only
// (closed-loop sequencer, link and driver tests) and the PC tool
// helios1-pcu-sim (docs/PCU_SIM.md). It is not part of any program that runs the stand, and it is NOT a design tool: first-order lags tuned so the
// sequence runs like the real one (pressures, chill-down, start, burn).
//
// Numbers come from HEL1-ELEC-002 §1–§4 and sensor list Rev A: Pc 20 bar, 0.52 L/s per side,
// 26 krpm pumps (pump team, Dec 2026), 12S packs, pump rise 23.5 / 28.5 bar
// at the design speed.
#pragma once

#include <cstdint>
#include <random>

#include "helios/sequencer.h"
#include "plant_faults.h"

namespace helios::sim {

class Plant {
public:
    explicit Plant(uint32_t seed = 1);

    // Advance the model by dtMs with the PCU's commanded outputs and pump
    // speed commands. The plant applies the hardware switches itself: a
    // valve without 24V_VALVE stays de-energised.
    // tvcCmdDeg: the two TVC servo commands (nullptr = keep the last ones).
    void step(uint32_t dtMs, uint16_t commandedOutputs, const float pumpCmdKrpm[2],
              const float* tvcCmdDeg = nullptr);

    // What the PCU would read right now.
    void read(Snapshot& s);

    void setSwitch(uint8_t input, bool on);  // in::SAFE_CHAIN .. in::IGNITER_SW
    void setFault(SimFault f, bool on);

    // Usable volume of each propellant tank. Default 6.6 L (ELEC-002: LT-06,
    // LT-09 range); a larger value shows a run with more propellant.
    void setTankLitres(float litres) { tankLitres_[0] = tankLitres_[1] = litres; }
    void setTankLitres(float lox, float fuel) { tankLitres_[0] = lox; tankLitres_[1] = fuel; }
    float tankLitres(int tank = 0) const { return tankLitres_[tank & 1]; }  // 0 = LOX, 1 = fuel

    // Ground crew refills both tanks and the helium bottle (the simulator
    // calls this when the stand returns to SAFE, so every run starts full).
    void refill();
    bool fault(SimFault f) const { return (faults_ >> static_cast<uint8_t>(f)) & 1u; }
    uint16_t switches() const { return switches_; }
    uint16_t poweredOutputs() const { return powered_; }

    // What the PCU's actuator drivers would report (act:: bits in
    // helios/types.h, VESC fault codes): a VESC is offline while its
    // contactor is open, plus the TvcServoStuck and Vesc1Fault faults.
    void actuatorHealth(uint16_t& bits, uint8_t vescFault[2]) const;

    // Speed the pump impellers are designed for (limits file:
    // pump.design_krpm). Rise and flow scale from it.
    void setPumpDesignKrpm(float krpm) { if (krpm > 0) designKrpm_ = krpm; }
    float pumpDesignKrpm() const { return designKrpm_; }

    // Gauge or absolute transmitter on each pressure channel (limits file:
    // range.TAG.reference). The plant reads what that transmitter would.
    void setReference(uint8_t c, PressureRef r) { if (c < kChannelCount) ref_[c] = r; }
    void setReferences(const Limits& l) {
        for (uint8_t c = 0; c < kChannelCount; ++c) ref_[c] = l.chan[c].reference;
    }

private:
    float noise(float sd);
    // Pump head rise as a fraction of the design rise (SimFault::PumpRiseLow).
    float riseScale() const { return fault(SimFault::PumpRiseLow) ? 0.70f : 1.0f; }

    std::mt19937 rng_;
    std::normal_distribution<float> gauss_{0.0f, 1.0f};

    uint16_t switches_;
    uint16_t faults_ = 0;
    uint16_t powered_ = 0;

    // Valve and contact positions with a short delay (limit switches, aux).
    float loxMainPos_ = 0, fuelMainPos_ = 0;
    float k1Pos_ = 0, k2Pos_ = 0;

    float heBar_ = 300.0f;
    float loxTank_ = 0.0f, fuelTank_ = 0.0f;  // bar(g)
    float loxLevel_ = 92.0f, fuelLevel_ = 92.0f;  // % of tankLitres_
    float tankLitres_[2] = {6.6f, 6.6f};      // LOX, fuel
    float loxInletC_ = 15.0f, loxInjC_ = 15.0f;
    float rpm_[2] = {0, 0};                    // krpm
    float designKrpm_ = SequencerConfig{}.pumpDesignKrpm;
    float overspeed_ = 0;                      // krpm above rpm_[0] (fault)
    float qLox_ = 0, qFuel_ = 0;               // L/s
    float pc_ = 1.013f, pc2_ = 1.013f;         // bar(a)
    bool burning_ = false;
    float jacketMidC_ = 20, jacketOutC_ = 20;
    float wallC_[3] = {20, 20, 20};
    float packVoc_[2] = {50.2f, 50.1f};
    float packI_[2] = {0, 0};
    float bus_[2] = {0, 0};
    float packC_[4] = {24, 24, 25, 24};
    float escC_[2] = {28, 28};
    float igniterA_ = 0;
    float tvcCmd_[2] = {0, 0};
    float tvcDeg_[2] = {0, 0};
    float drift_ = 0;                          // bar, PT-20-2 (SimFault::PairDrift)
    PressureRef ref_[kChannelCount];           // built-in until setReferences()
};

}  // namespace helios::sim
