// HELIOS 1 — discrete outputs and inputs of the PCU.
//
// Source: HEL1-ELEC-002 Rev C.3 §6.4 (outputs), §6.5 (inputs), §6.6 (safety
// chain). A software command only works if the matching hardware switch is
// on: each output takes its 24 V from one supply group.
#pragma once

#include <cstdint>

namespace helios {

namespace out {
enum : uint8_t {
    V10_LOX_MAIN = 0,
    V15_FUEL_MAIN,
    V8_LOX_TANK_OUTLET,
    V13_FUEL_TANK_OUTLET,
    V11_LOX_CHILL,
    V1_HE_ISOLATION,
    V4_LOX_VENT,     // vent valve: energised = CLOSED, no power = open
    V6_FUEL_VENT,    // vent valve: energised = CLOSED, no power = open
    E1_IGNITER,
    K1_CONTACTOR,
    K2_CONTACTOR,
    KP1_PRECHARGE,
    KP2_PRECHARGE,
    HL1_BEACON,
    HA1_SIREN,
    SPARE15,  // 24V_AUX: not cut by the E-stop. Never a valve (see sequencer.cpp, PURGE)
    COUNT
};
}  // namespace out

namespace in {
enum : uint8_t {
    ZSO10_LOX_MAIN_OPEN = 0,
    ZSC10_LOX_MAIN_CLOSED,
    ZSO15_FUEL_MAIN_OPEN,
    ZSC15_FUEL_MAIN_CLOSED,
    K1_AUX,
    K2_AUX,
    SAFE_CHAIN,  // 24V_SAFE: E-stop chain healthy
    ARM_KEY,     // 24V_ARM
    VALVES_SW,   // 24V_VALVE
    IGNITER_SW,  // 24V_IGN
    WDT_OK,      // U9 watchdog latch Q (3.3 V logic, not a 24 V input): low = tripped
    COUNT
};
}  // namespace in

enum class SupplyGroup : uint8_t { Valve, Igniter, Arm, Aux };

struct OutputInfo {
    const char* tag;
    const char* name;
    SupplyGroup group;
    bool manualAllowed;  // may be clicked from the GUI in SAFE (checkout §7.5 step 4)
};

struct InputInfo {
    const char* tag;
    const char* name;
};

extern const OutputInfo kOutputs[out::COUNT];
extern const InputInfo kInputs[in::COUNT];

constexpr uint16_t bit(uint8_t i) { return static_cast<uint16_t>(1u << i); }

// The input that must be on for an output's supply group to have power.
uint8_t supplyInput(SupplyGroup g);

// Outputs as the hardware sees them: commanded AND supply relay on AND
// E-stop chain healthy. The ground software and the PCU both use this.
uint16_t poweredOutputs(uint16_t commanded, uint16_t inputs);

}  // namespace helios
