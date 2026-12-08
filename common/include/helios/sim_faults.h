// Faults the simulator can inject, so the abort paths can be tested on a
// desk. The real PCU ignores Cmd::SimFault.
#pragma once

#include <cstdint>

namespace helios {

enum class SimFault : uint8_t {
    IgniterFails = 0,       // spark draws no current, no ignition
    ChamberPressureLow,     // Pc settles near 17 bar: below the 18.2 bar floor
    LoxTankOverpressure,    // regulator fails high on the LOX side
    LoxPumpOverspeed,       // LOX pump loses load and runs 20 krpm above its command
                            // (the 62 krpm limit was set for 55 krpm: +10 is not caught)
    BrokenWirePT04A,        // PT-04-1 loop open: the pair falls back to PT-04-2
    SlowPrecharge,          // controller 1 bus charges too slowly
    TvcServoStuck,          // TVC servo 1 does not move: FIRE stays blocked
    PumpRiseLow,            // pumps keep a 55 krpm impeller at 46 krpm: head rise
                            // x (46/55)^2 = 0.70 (affinity law), so less flow and Pc
    SdCardMissing,          // no SD card: no log, no limits file -> ARM refused
                            // (takes effect in SAFE: limits are locked once ARMED)
    COUNT
};

inline const char* simFaultName(SimFault f) {
    switch (f) {
        case SimFault::IgniterFails: return "Igniter does not fire";
        case SimFault::ChamberPressureLow: return "Chamber pressure low";
        case SimFault::LoxTankOverpressure: return "LOX tank overpressure";
        case SimFault::LoxPumpOverspeed: return "LOX pump overspeed";
        case SimFault::BrokenWirePT04A: return "Broken wire on PT-04-1";
        case SimFault::SlowPrecharge: return "Slow pre-charge, channel 1";
        case SimFault::TvcServoStuck: return "TVC servo 1 stuck";
        case SimFault::PumpRiseLow: return "Pumps: 30 % less rise (55k impeller)";
        case SimFault::SdCardMissing: return "SD card missing (ARM refused)";
        case SimFault::COUNT: break;
    }
    return "?";
}

}  // namespace helios
