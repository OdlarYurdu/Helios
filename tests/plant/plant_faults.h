// Faults the test plant (plant.h) can inject, so the tests drive every abort
// path. Tests only: nothing on the wire can set them.
#pragma once

#include <cstdint>

namespace helios {

enum class SimFault : uint8_t {
    IgniterFails = 0,       // spark draws no current, no ignition
    ChamberPressureLow,     // Pc settles near 17 bar: below the 18.2 bar floor
    LoxTankOverpressure,    // regulator fails high on the LOX side
    LoxPumpOverspeed,       // LOX pump loses load and runs 10 krpm above its command
                            // (26 + 10 = 36 > 30 krpm limit)
    PT04Fails,              // PT-04 loop open: the single LOX tank sensor has no
                            // backup, so "no healthy sensor" aborts the run
    SlowPrecharge,          // controller 1 bus charges too slowly
    TvcServoStuck,          // TVC servo 1 does not move: FIRE stays blocked
    PumpRiseLow,            // pumps miss their curve: 30 % less head rise at the
                            // design speed, so less flow and Pc (Pc under the floor)
    SdCardMissing,          // no SD card: no log, no limits file -> ARM refused
                            // (takes effect in SAFE: limits are locked once ARMED)
    PackTempsNotFitted,     // TT-37-1..4 "not fitted", like the real PCU today: ARM
                            // aborts after 0.5 s unless the limits file bypasses them
    Vesc1Fault,             // VESC 1 reports FET over temperature (report only, no abort)
    PairDrift,              // PT-20-2 drifts up to 3 bar above PT-20-1: group
                            // disagreement warning, the safe value is used
    GaugeAsAbsolute,        // PT-04 is a gauge transmitter set as "absolute" in the
                            // limits file: it reads 1 atm low, tanks never reach
                            // their band (the sim fakes the reading, not the file)
    COUNT
};

inline const char* simFaultName(SimFault f) {
    switch (f) {
        case SimFault::IgniterFails: return "Igniter does not fire";
        case SimFault::ChamberPressureLow: return "Chamber pressure low";
        case SimFault::LoxTankOverpressure: return "LOX tank overpressure";
        case SimFault::LoxPumpOverspeed: return "LOX pump overspeed";
        case SimFault::PT04Fails: return "PT-04 fails (wire broken)";
        case SimFault::SlowPrecharge: return "Slow pre-charge, channel 1";
        case SimFault::TvcServoStuck: return "TVC servo 1 stuck";
        case SimFault::PumpRiseLow: return "Pumps: 30 % less rise";
        case SimFault::SdCardMissing: return "SD card missing (ARM refused; before ignition: cold abort)";
        case SimFault::PackTempsNotFitted: return "Pack temps TT-37 not fitted";
        case SimFault::Vesc1Fault: return "VESC 1 fault (FET hot)";
        case SimFault::PairDrift: return "PT-20-2 drifts high";
        case SimFault::GaugeAsAbsolute: return "PT-04 gauge set as absolute";
        case SimFault::COUNT: break;
    }
    return "?";
}

}  // namespace helios
