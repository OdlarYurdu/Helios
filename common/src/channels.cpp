#include "helios/channels.h"

#include <cstring>

namespace helios {

// Ranges and DAQ slots: HEL1-ELEC-002 Rev A §5.2, except PT-28: 0 .. 40 bar(a)
// like PT-29 (team decision, Dec 2026).
// Vibration channels carry the RMS over one telemetry window, so their
// range starts at 0.
const ChannelInfo kChannels[kChannelCount] = {
    {"PT-01",   "He bottle pressure",             Unit::Bar,     0, 400, Role::Monitor,      "S1.0"},
    {"TT-02",   "He bottle temperature",          Unit::DegC,  -20,  80, Role::Monitor,      "R.0"},
    {"PT-03",   "Regulator outlet pressure",      Unit::Bar,     0,  10, Role::ControlAbort, "S1.1"},
    {"PT-04-1", "LOX tank pressure (A)",          Unit::Bar,     0,  10, Role::Abort,        "S1.2"},
    {"PT-04-2", "LOX tank pressure (B)",          Unit::Bar,     0,  10, Role::Abort,        "S2.0"},
    {"TT-05",   "LOX tank temperature",           Unit::DegC, -200,  30, Role::Monitor,      "R.1"},
    {"LT-06",   "LOX tank level",                 Unit::Percent, 0, 100, Role::Abort,        "S3.0"},  // ELEC-002: Monitor; abort on low level (redlines.cpp)
    {"PT-07-1", "Fuel tank pressure (A)",         Unit::Bar,     0,  10, Role::Abort,        "S1.3"},
    {"PT-07-2", "Fuel tank pressure (B)",         Unit::Bar,     0,  10, Role::Abort,        "S2.1"},
    {"TT-08",   "Fuel tank temperature",          Unit::DegC,  -10,  60, Role::Monitor,      "R.2"},
    {"LT-09",   "Fuel tank level",                Unit::Percent, 0, 100, Role::Abort,        "S3.1"},  // ELEC-002: Monitor; abort on low level (redlines.cpp)
    {"TT-10",   "LOX pump inlet temperature",     Unit::DegC, -200,  30, Role::Abort,        "R.3"},
    {"PT-11",   "LOX pump inlet pressure",        Unit::BarA,    0,  10, Role::Abort,        "S1.4"},
    {"ST-12",   "LOX pump speed",                 Unit::Krpm,    0,  70, Role::ControlAbort, "HS0"},
    {"VT-12",   "LOX pump vibration",             Unit::GRms,    0, 100, Role::ControlAbort, "F.2"},
    {"PT-13",   "LOX pump outlet pressure",       Unit::Bar,     0,  60, Role::ControlAbort, "S1.5"},
    {"FT-14",   "LOX flow",                       Unit::Lps,     0, 1.0f, Role::Control,     "S2.6"},
    {"PT-15",   "LOX injector inlet pressure",    Unit::Bar,     0,  40, Role::Monitor,      "S2.2"},
    {"TT-16",   "LOX injector inlet temperature", Unit::DegC, -200,  30, Role::Monitor,      "R.4"},
    {"TT-17",   "Fuel pump inlet temperature",    Unit::DegC,  -10,  60, Role::Monitor,      "R.5"},
    {"PT-18",   "Fuel pump inlet pressure",       Unit::BarA,    0,  10, Role::Abort,        "S1.6"},
    {"ST-19",   "Fuel pump speed",                Unit::Krpm,    0,  70, Role::ControlAbort, "HS1"},
    {"VT-19",   "Fuel pump vibration",            Unit::GRms,    0, 100, Role::ControlAbort, "F.3"},
    {"PT-20",   "Fuel pump outlet pressure",      Unit::Bar,     0,  60, Role::ControlAbort, "S1.7"},
    {"FT-21",   "Fuel flow",                      Unit::Lps,     0, 1.0f, Role::Control,     "HS2"},
    {"PT-22",   "Jacket inlet pressure",          Unit::Bar,     0,  60, Role::Monitor,      "S2.3"},
    {"TT-23",   "Jacket inlet temperature",       Unit::DegC,  -10,  80, Role::Monitor,      "T.0"},
    {"TT-24",   "Jacket middle temperature",      Unit::DegC,    0, 250, Role::Monitor,      "T.1"},
    {"PT-25",   "Jacket outlet pressure",         Unit::Bar,     0,  40, Role::Monitor,      "S2.4"},
    {"TT-26",   "Jacket outlet temperature",      Unit::DegC,    0, 300, Role::Abort,        "T.2"},
    {"PT-27",   "Fuel injector manifold pressure",Unit::Bar,     0,  40, Role::Monitor,      "S2.5"},
    {"PT-28",   "Chamber pressure 1 (fast)",      Unit::BarA,    0,  40, Role::ControlAbort, "F.0"},
    {"PT-29",   "Chamber pressure 2 (backup)",    Unit::BarA,    0,  40, Role::ControlAbort, "S2.7"},
    {"TT-30",   "Chamber wall temperature",       Unit::DegC,    0, 900, Role::Monitor,      "T.3"},
    {"TT-31",   "Throat wall temperature",        Unit::DegC,    0, 900, Role::Abort,        "T.4"},
    {"TT-32",   "Nozzle wall temperature",        Unit::DegC,    0, 900, Role::Monitor,      "T.5"},
    {"VT-33",   "Injector head vibration",        Unit::GRms,    0, 500, Role::Abort,        "F.1"},
    {"WT-34",   "Thrust",                         Unit::KN,      0,   5, Role::Monitor,      "S3.6"},
    {"IT-35",   "Igniter current",                Unit::A,       0,  20, Role::Control,      "F.4"},
    {"IT-36-1", "Battery 1 current (LOX pump)",   Unit::A,       0, 300, Role::ControlAbort, "S3.2"},
    {"IT-36-2", "Battery 2 current (fuel pump)",  Unit::A,       0, 300, Role::ControlAbort, "S3.3"},
    {"ET-36-1", "Battery 1 voltage (LOX pump)",   Unit::V,       0,  60, Role::ControlAbort, "S3.4"},
    {"ET-36-2", "Battery 2 voltage (fuel pump)",  Unit::V,       0,  60, Role::ControlAbort, "S3.5"},
    {"TT-37-1", "Pack 1 temperature",             Unit::DegC,    0,  80, Role::Abort,        "A0"},
    {"TT-37-2", "Pack 2 temperature",             Unit::DegC,    0,  80, Role::Abort,        "A1"},
    {"TT-37-3", "Pack 3 temperature",             Unit::DegC,    0,  80, Role::Abort,        "A2"},
    {"TT-37-4", "Pack 4 temperature",             Unit::DegC,    0,  80, Role::Abort,        "A3"},
    {"TT-38",   "LOX motor controller temp",      Unit::DegC,    0, 120, Role::Abort,        "CAN 1"},
    {"TT-39",   "Fuel motor controller temp",     Unit::DegC,    0, 120, Role::Abort,        "CAN 2"},
    {"BUS-1",   "Controller 1 bus voltage",       Unit::V,       0,  60, Role::Control,      "CAN 1"},
    {"BUS-2",   "Controller 2 bus voltage",       Unit::V,       0,  60, Role::Control,      "CAN 2"},
    {"ZT-40-1", "TVC servo 1 position",           Unit::Deg,   -10,  10, Role::Control,      "A4"},
    {"ZT-40-2", "TVC servo 2 position",           Unit::Deg,   -10,  10, Role::Control,      "A5"},
};

const char* unitText(Unit u) {
    switch (u) {
        case Unit::Bar: return "bar";
        case Unit::BarA: return "bar(a)";
        case Unit::DegC: return "°C";
        case Unit::Percent: return "%";
        case Unit::Lps: return "L/s";
        case Unit::Krpm: return "krpm";
        case Unit::GRms: return "g rms";
        case Unit::KN: return "kN";
        case Unit::A: return "A";
        case Unit::V: return "V";
        case Unit::Deg: return "°";
    }
    return "";
}

const char* statusText(ChannelStatus s) {
    switch (s) {
        case ChannelStatus::Ok: return "OK";
        case ChannelStatus::WireBroken: return "Broken wire";
        case ChannelStatus::Short: return "Short";
        case ChannelStatus::Stale: return "No data";
        case ChannelStatus::NotFitted: return "Not fitted";
    }
    return "?";
}

const char* busText(const char* daq) {
    if (!daq || !daq[0]) return "";
    auto starts = [daq](const char* p) { return std::strncmp(daq, p, std::strlen(p)) == 0; };
    if (starts("S1.")) return "ADS131M08 #1 · SPI";
    if (starts("S2.")) return "ADS131M08 #2 · SPI";
    if (starts("S3.")) return "ADS131M08 #3 · SPI";
    if (starts("F.")) return "ADS131M08 #4 (fast) · SPI";
    if (starts("R.")) return "MAX31865 RTD · SPI1";
    if (starts("T.")) return "MAX31856 TC · SPI1";
    if (starts("HS")) return "Pulse input · timer";
    if (starts("CAN 1")) return "VESC 1 · CAN1 (isolated)";
    if (starts("CAN 2")) return "VESC 2 · CAN2 (isolated)";
    if (starts("A")) return "Teensy ADC";
    return "?";
}

int findChannel(const char* tag) {
    for (int i = 0; i < kChannelCount; ++i) {
        if (std::strcmp(kChannels[i].tag, tag) == 0) return i;
    }
    return -1;
}

}  // namespace helios
