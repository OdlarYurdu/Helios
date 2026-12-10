#include "helios/io.h"

namespace helios {

const OutputInfo kOutputs[out::COUNT] = {
    {"V10",  "LOX main valve",            SupplyGroup::Valve,   true},
    {"V15",  "Fuel main valve",           SupplyGroup::Valve,   true},
    {"V8",   "LOX tank outlet valve",     SupplyGroup::Valve,   true},
    {"V13",  "Fuel tank outlet valve",    SupplyGroup::Valve,   true},
    {"V11",  "LOX chill-down valve",      SupplyGroup::Valve,   true},
    {"V1",   "He isolation valve",        SupplyGroup::Valve,   true},
    {"V4",   "LOX tank vent (on=closed)", SupplyGroup::Valve,   true},
    {"V6",   "Fuel tank vent (on=closed)",SupplyGroup::Valve,   true},
    {"E1",   "Igniter spark unit",        SupplyGroup::Igniter, false},
    {"K1",   "Main contactor, LOX pump",  SupplyGroup::Arm,     false},
    {"K2",   "Main contactor, fuel pump", SupplyGroup::Arm,     false},
    {"KP1",  "Pre-charge relay 1",        SupplyGroup::Arm,     false},
    {"KP2",  "Pre-charge relay 2",        SupplyGroup::Arm,     false},
    {"HL1",  "Beacon",                    SupplyGroup::Aux,     true},
    {"HA1",  "Siren",                     SupplyGroup::Aux,     true},
    {"OUT15","Spare",                     SupplyGroup::Aux,     false},
};

const InputInfo kInputs[in::COUNT] = {
    {"ZSO-10", "LOX main valve open"},
    {"ZSC-10", "LOX main valve closed"},
    {"ZSO-15", "Fuel main valve open"},
    {"ZSC-15", "Fuel main valve closed"},
    {"K1 aux", "Contactor K1 closed"},
    {"K2 aux", "Contactor K2 closed"},
    {"SAFE",   "E-stop chain healthy"},
    {"ARM",    "ARM key on"},
    {"VALVES", "VALVES switch on"},
    {"IGN",    "IGNITER switch on"},
    {"WDT OK", "Watchdog latch armed (U9)"},
};

uint8_t supplyInput(SupplyGroup g) {
    switch (g) {
        case SupplyGroup::Valve: return in::VALVES_SW;
        case SupplyGroup::Igniter: return in::IGNITER_SW;
        case SupplyGroup::Arm: return in::ARM_KEY;
        case SupplyGroup::Aux: return 0xFF;  // 24V_AUX is not switched
    }
    return 0xFF;
}

uint16_t poweredOutputs(uint16_t commanded, uint16_t inputs) {
    const bool chain = inputs & bit(in::SAFE_CHAIN);
    uint16_t result = 0;
    for (uint8_t i = 0; i < out::COUNT; ++i) {
        if (!(commanded & bit(i))) continue;
        const uint8_t sw = supplyInput(kOutputs[i].group);
        if (sw == 0xFF) {
            result |= bit(i);
        } else if (chain && (inputs & bit(sw))) {
            result |= bit(i);
        }
    }
    return result;
}

}  // namespace helios
