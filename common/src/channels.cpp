#include "helios/channels.h"

#include <cstring>

namespace helios {

// Ranges and parts: HELIOS 1 sensor list Rev A (11 Dec 2026). The pressure
// ranges are the sensor list's (PT-28 0 .. 40 bar(a)); some display ranges are the
// sensor's useful range rather than its rating: ST 0 .. 40 krpm (26 krpm set
// point), a +-100 g / +-500 g accelerometer cannot reach 100 / 500 g rms, so
// VT-12 / VT-19 0 .. 70 and VT-33 0 .. 350 g rms.
// DAQ slots (S = ADS131M08 board, D = AD7606, L = ADS1220, R = MAX31865,
// T = MAX31856, HS = pulse input, A = Teensy ADC, CAN 1 / CAN 2 = VESC 1 / VESC 2,
// both on the CAN1 bus; CAN2 is reserved) are the wiring schematic
// Rev B.4 (hardware/wiring, 11 Dec 2026): S1 = A11, S2 = A12, S3 = A13,
// S4 = A16 (battery), S5 = A17. The two units of a pair sit on different
// boards, except IT-36 / ET-36 (all on S4, the power board). S3 input 6
// reads +5V_REF for the ratiometric correction (not a channel).
// Vibration channels carry the RMS over one telemetry window, so their range
// starts at 0. PT-28D is the RMS of the AC part of the chamber pressure
// (combustion instability), not the static pressure.
// Full scale of the AD7606 (+-5 V) is a PEAK: PT-28D 5 V / 72.52 mV/bar =
// 69 bar pk, VT-33 5 V / 10 mV/g = 500 g pk. A peak at full scale marks the
// channel Short. What rms that allows depends on the crest factor: 1.41 for
// a sine (69 bar pk = 49 bar rms), 3-5 for broadband vibration (500 g pk =
// 100-165 g rms, near the VT-33 redline of 150 g rms; ELEC-002 sec. 11).
// clang-format off
const ChannelInfo kChannels[kChannelCount] = {
    {"PT-01",    "He bottle pressure",              Unit::Bar,     0, 400, Role::Monitor,      "S1.0", Signal::Loop4to20mA},
    {"TT-02",    "He bottle temperature",           Unit::DegC,  -50, 150, Role::Monitor,      "R.0",  Signal::Rtd},
    {"PT-03-1",  "Regulator outlet pressure (1)",   Unit::Bar,     0,  10, Role::ControlAbort, "S1.6", Signal::Ratiometric},
    {"PT-03-2",  "Regulator outlet pressure (2)",   Unit::Bar,     0,  10, Role::ControlAbort, "S2.0", Signal::Ratiometric},
    {"PT-04",    "LOX tank pressure",               Unit::Bar,     0,  10, Role::Abort,        "S1.1", Signal::Loop4to20mA},
    {"TT-05",    "LOX tank temperature",            Unit::DegC, -200,  50, Role::Monitor,      "R.1",  Signal::Rtd},
    {"LT-06",    "LOX tank level",                  Unit::Percent, 0, 100, Role::Abort,        "L.0",  Signal::LoadCell},  // sensor list: Monitor; abort on low level (redlines.cpp)
    {"LP-06-25", "LOX level 25 % point",            Unit::Wet,     0,   1, Role::Monitor,      "S5.3",   Signal::PointLevel},
    {"LP-06-50", "LOX level 50 % point",            Unit::Wet,     0,   1, Role::Monitor,      "S5.4",   Signal::PointLevel},
    {"LP-06-75", "LOX level 75 % point",            Unit::Wet,     0,   1, Role::Monitor,      "S5.5",   Signal::PointLevel},
    {"LP-06-100","LOX level 100 % point",           Unit::Wet,     0,   1, Role::Monitor,      "S5.6",   Signal::PointLevel},
    {"PT-07-1",  "Fuel tank pressure (1)",          Unit::Bar,     0,  10, Role::Abort,        "S1.7", Signal::Ratiometric},
    {"PT-07-2",  "Fuel tank pressure (2)",          Unit::Bar,     0,  10, Role::Abort,        "S2.1", Signal::Ratiometric},
    {"TT-08",    "Fuel tank temperature",           Unit::DegC,  -20,  80, Role::Monitor,      "R.2",  Signal::Rtd},
    {"LT-09",    "Fuel tank level",                 Unit::Percent, 0, 100, Role::Abort,        "L.1",  Signal::LoadCell},  // sensor list: Monitor; abort on low level (redlines.cpp)
    {"TT-10-1",  "LOX pump inlet temperature (1)",  Unit::DegC, -200,  30, Role::Abort,        "R.3",  Signal::Rtd},
    {"TT-10-2",  "LOX pump inlet temperature (2)",  Unit::DegC, -200,  30, Role::Abort,        "R.4",  Signal::Rtd},
    {"PT-11",    "LOX pump inlet pressure",         Unit::BarA,    0,  10, Role::Abort,        "S1.2", Signal::Loop4to20mA},
    {"ST-12-1",  "LOX pump speed (1)",              Unit::Krpm,    0,  40, Role::ControlAbort, "HS0",  Signal::Pulse},
    {"ST-12-2",  "LOX pump speed (2)",              Unit::Krpm,    0,  40, Role::ControlAbort, "HS3",  Signal::Pulse},
    {"VT-12-1",  "LOX pump vibration (1)",          Unit::GRms,    0,  70, Role::ControlAbort, "D.2",  Signal::Accel},
    {"VT-12-2",  "LOX pump vibration (2)",          Unit::GRms,    0,  70, Role::ControlAbort, "D.3",  Signal::Accel},
    {"PT-13",    "LOX pump outlet pressure",        Unit::Bar,     0,  60, Role::ControlAbort, "S1.3", Signal::Loop4to20mA},
    {"FT-14",    "LOX flow (from injector dP)",     Unit::Lps,     0, 1.0f, Role::Control,     "CALC", Signal::Calculated},
    {"PT-15",    "LOX injector inlet pressure",     Unit::Bar,     0,  40, Role::Monitor,      "S1.4", Signal::Loop4to20mA},
    {"TT-16",    "LOX injector inlet temperature",  Unit::DegC, -200,  30, Role::Monitor,      "R.5",  Signal::Rtd},
    {"TT-17",    "Fuel pump inlet temperature",     Unit::DegC,  -20,  80, Role::Monitor,      "R.6",  Signal::Rtd},
    {"PT-18-1",  "Fuel pump inlet pressure (1)",    Unit::BarA,    0,  10, Role::Abort,        "S2.2", Signal::Ratiometric},
    {"PT-18-2",  "Fuel pump inlet pressure (2)",    Unit::BarA,    0,  10, Role::Abort,        "S3.0", Signal::Ratiometric},
    {"ST-19-1",  "Fuel pump speed (1)",             Unit::Krpm,    0,  40, Role::ControlAbort, "HS1",  Signal::Pulse},
    {"ST-19-2",  "Fuel pump speed (2)",             Unit::Krpm,    0,  40, Role::ControlAbort, "HS4",  Signal::Pulse},
    {"VT-19-1",  "Fuel pump vibration (1)",         Unit::GRms,    0,  70, Role::ControlAbort, "D.4",  Signal::Accel},
    {"VT-19-2",  "Fuel pump vibration (2)",         Unit::GRms,    0,  70, Role::ControlAbort, "D.5",  Signal::Accel},
    {"PT-20-1",  "Fuel pump outlet pressure (1)",   Unit::Bar,     0,  60, Role::ControlAbort, "S2.3", Signal::Ratiometric},
    {"PT-20-2",  "Fuel pump outlet pressure (2)",   Unit::Bar,     0,  60, Role::ControlAbort, "S3.1", Signal::Ratiometric},
    {"FT-21-1",  "Fuel flow (1)",                   Unit::Lps,     0, 1.67f, Role::Control,    "HS2",  Signal::Pulse},
    {"FT-21-2",  "Fuel flow (2)",                   Unit::Lps,     0, 1.67f, Role::Control,    "HS5",  Signal::Pulse},
    {"PT-22",    "Jacket inlet pressure",           Unit::Bar,     0,  60, Role::Monitor,      "S2.5", Signal::Ratiometric},
    {"TT-23",    "Jacket inlet temperature",        Unit::DegC,    0, 300, Role::Monitor,      "T.0",  Signal::Thermocouple},
    {"TT-24",    "Jacket middle temperature",       Unit::DegC,    0, 300, Role::Monitor,      "T.1",  Signal::Thermocouple},
    {"PT-25",    "Jacket outlet pressure",          Unit::Bar,     0,  40, Role::Monitor,      "S2.6", Signal::Ratiometric},
    {"TT-26-1",  "Jacket outlet temperature (1)",   Unit::DegC,    0, 300, Role::Abort,        "T.2",  Signal::Thermocouple},
    {"TT-26-2",  "Jacket outlet temperature (2)",   Unit::DegC,    0, 300, Role::Abort,        "T.3",  Signal::Thermocouple},
    {"PT-27",    "Fuel injector manifold pressure", Unit::Bar,     0,  40, Role::Monitor,      "S2.7", Signal::Ratiometric},
    {"PT-28",    "Chamber pressure (static)",       Unit::BarA,    0,  40, Role::ControlAbort, "S1.5", Signal::Loop4to20mA},
    {"PT-28D",   "Dyn. chamber pressure (rms, FS 69 bar pk)", Unit::BarRms,  0,  69, Role::Monitor,      "D.0",  Signal::Iepe},
    {"PT-29-1",  "Chamber pressure backup (1)",     Unit::BarA,    0,  40, Role::ControlAbort, "S2.4", Signal::Ratiometric},
    {"PT-29-2",  "Chamber pressure backup (2)",     Unit::BarA,    0,  40, Role::ControlAbort, "S3.2", Signal::Ratiometric},
    {"TT-30",    "Chamber wall temperature",        Unit::DegC,    0, 600, Role::Monitor,      "T.4",  Signal::Thermocouple},
    {"TT-31-1",  "Throat wall temperature (1)",     Unit::DegC,    0, 900, Role::Abort,        "T.5",  Signal::Thermocouple},
    {"TT-31-2",  "Throat wall temperature (2)",     Unit::DegC,    0, 900, Role::Abort,        "T.6",  Signal::Thermocouple},
    {"TT-32",    "Nozzle wall temperature",         Unit::DegC,    0, 900, Role::Monitor,      "T.7",  Signal::Thermocouple},
    {"VT-33",    "Injector head vibration (rms, FS 500 g pk)", Unit::GRms,    0, 350, Role::Abort,        "D.1",  Signal::Iepe},
    {"WT-34",    "Thrust",                          Unit::KN,      0, 4.9f, Role::Monitor,     "L.2",  Signal::LoadCell},
    {"IT-35-1",  "Igniter current (1)",             Unit::A,       0,  20, Role::Control,      "S3.3", Signal::HallAcs724},
    {"IT-35-2",  "Igniter current (2)",             Unit::A,       0,  20, Role::Control,      "S5.2", Signal::HallAcs724},
    {"IT-36-1A", "Battery 1 current A (LOX pump)",  Unit::A,       0, 400, Role::ControlAbort, "S4.0", Signal::HallHass400},
    {"IT-36-1B", "Battery 1 current B (LOX pump)",  Unit::A,       0, 400, Role::ControlAbort, "S4.4", Signal::HallHass400},
    {"IT-36-2A", "Battery 2 current A (fuel pump)", Unit::A,       0, 400, Role::ControlAbort, "S4.2", Signal::HallHass400},
    {"IT-36-2B", "Battery 2 current B (fuel pump)", Unit::A,       0, 400, Role::ControlAbort, "S4.6", Signal::HallHass400},
    {"ET-36-1A", "Battery 1 voltage A (LOX pump)",  Unit::V,       0, 50.4f, Role::ControlAbort, "S4.1", Signal::Divider},
    {"ET-36-1B", "Battery 1 voltage B (LOX pump)",  Unit::V,       0, 50.4f, Role::ControlAbort, "S4.5", Signal::Divider},
    {"ET-36-2A", "Battery 2 voltage A (fuel pump)", Unit::V,       0, 50.4f, Role::ControlAbort, "S4.3", Signal::Divider},
    {"ET-36-2B", "Battery 2 voltage B (fuel pump)", Unit::V,       0, 50.4f, Role::ControlAbort, "S4.7", Signal::Divider},
    {"TT-37-1",  "Pack 1 temperature",              Unit::DegC,  -20,  80, Role::Abort,        "A0", Signal::Ntc},
    {"TT-37-2",  "Pack 2 temperature",              Unit::DegC,  -20,  80, Role::Abort,        "A1", Signal::Ntc},
    {"TT-37-3",  "Pack 3 temperature",              Unit::DegC,  -20,  80, Role::Abort,        "A2", Signal::Ntc},
    {"TT-37-4",  "Pack 4 temperature",              Unit::DegC,  -20,  80, Role::Abort,        "A3", Signal::Ntc},
    {"TT-38-1",  "LOX motor controller temp (1)",   Unit::DegC,  -20, 120, Role::Abort,        "S5.0", Signal::Ntc},
    {"TT-38-2",  "LOX motor controller temp (2)",   Unit::DegC,  -20, 120, Role::Abort,        "S3.4", Signal::Ntc},
    {"TT-38-CAN","LOX controller temp (VESC)",      Unit::DegC,  -20, 120, Role::Monitor,      "CAN 1", Signal::Can},
    {"TT-39-1",  "Fuel motor controller temp (1)",  Unit::DegC,  -20, 120, Role::Abort,        "S5.1", Signal::Ntc},
    {"TT-39-2",  "Fuel motor controller temp (2)",  Unit::DegC,  -20, 120, Role::Abort,        "S3.5", Signal::Ntc},
    {"TT-39-CAN","Fuel controller temp (VESC)",     Unit::DegC,  -20, 120, Role::Monitor,      "CAN 2", Signal::Can},
    {"BUS-1",    "Controller 1 bus voltage",        Unit::V,       0,  60, Role::Control,      "CAN 1", Signal::Can},
    {"BUS-2",    "Controller 2 bus voltage",        Unit::V,       0,  60, Role::Control,      "CAN 2", Signal::Can},
    {"ZT-40-1",  "TVC servo 1 position",            Unit::Deg,   -10,  10, Role::Control,      "S3.7",   Signal::Pot},
    {"ZT-40-2",  "TVC servo 2 position",            Unit::Deg,   -10,  10, Role::Control,      "S5.7",   Signal::Pot},
};

const SensorGroup kGroups[kGroupCount] = {
    {"PT-03",   "Regulator outlet pressure",     2, {ch::PT03_1, ch::PT03_2, kNoChannel}},
    {"PT-07",   "Fuel tank pressure",            2, {ch::PT07_1, ch::PT07_2, kNoChannel}},
    {"TT-10",   "LOX pump inlet temperature",    2, {ch::TT10_1, ch::TT10_2, kNoChannel}},
    {"ST-12",   "LOX pump speed",                2, {ch::ST12_1, ch::ST12_2, kNoChannel}},
    {"VT-12",   "LOX pump vibration",            2, {ch::VT12_1, ch::VT12_2, kNoChannel}},
    {"PT-18",   "Fuel pump inlet pressure",      2, {ch::PT18_1, ch::PT18_2, kNoChannel}},
    {"ST-19",   "Fuel pump speed",               2, {ch::ST19_1, ch::ST19_2, kNoChannel}},
    {"VT-19",   "Fuel pump vibration",           2, {ch::VT19_1, ch::VT19_2, kNoChannel}},
    {"PT-20",   "Fuel pump outlet pressure",     2, {ch::PT20_1, ch::PT20_2, kNoChannel}},
    {"FT-21",   "Fuel flow",                     2, {ch::FT21_1, ch::FT21_2, kNoChannel}},
    {"TT-26",   "Jacket outlet temperature",     2, {ch::TT26_1, ch::TT26_2, kNoChannel}},
    {"PT-28",   "Chamber pressure (PT-28, PT-29-1, PT-29-2)", 3, {ch::PT28, ch::PT29_1, ch::PT29_2}},
    {"TT-31",   "Throat wall temperature",       2, {ch::TT31_1, ch::TT31_2, kNoChannel}},
    {"IT-35",   "Igniter current",               2, {ch::IT35_1, ch::IT35_2, kNoChannel}},
    {"IT-36-1", "Battery 1 current (LOX pump)",  2, {ch::IT36_1A, ch::IT36_1B, kNoChannel}},
    {"IT-36-2", "Battery 2 current (fuel pump)", 2, {ch::IT36_2A, ch::IT36_2B, kNoChannel}},
    {"ET-36-1", "Battery 1 voltage (LOX pump)",  2, {ch::ET36_1A, ch::ET36_1B, kNoChannel}},
    {"ET-36-2", "Battery 2 voltage (fuel pump)", 2, {ch::ET36_2A, ch::ET36_2B, kNoChannel}},
    {"TT-38",   "LOX motor controller temp",     2, {ch::TT38_1, ch::TT38_2, kNoChannel}},
    {"TT-39",   "Fuel motor controller temp",    2, {ch::TT39_1, ch::TT39_2, kNoChannel}},
};
// clang-format on

uint8_t groupOf(uint8_t channel) {
    for (uint8_t g = 0; g < kGroupCount; ++g)
        for (uint8_t m = 0; m < kGroups[g].count; ++m)
            if (kGroups[g].member[m] == channel) return g;
    return kNoGroup;
}

uint8_t findGroup(const char* tag) {
    if (!tag) return kNoGroup;
    for (uint8_t g = 0; g < kGroupCount; ++g)
        if (std::strcmp(kGroups[g].tag, tag) == 0) return g;
    return kNoGroup;
}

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
        case Unit::BarRms: return "bar rms";
        case Unit::Wet: return "wet";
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

const char* signalText(Signal s) {
    switch (s) {
        case Signal::Loop4to20mA: return "4-20 mA";
        case Signal::Ratiometric: return "0.5-4.5 V";
        case Signal::HallHass400: return "Hall HASS 400-S";
        case Signal::HallAcs724: return "Hall ACS724";
        case Signal::Divider: return "divider";
        case Signal::Ntc: return "NTC 10k";
        case Signal::Rtd: return "PT100";
        case Signal::Thermocouple: return "type K";
        case Signal::Iepe: return "IEPE";
        case Signal::Accel: return "ADXL1001";
        case Signal::LoadCell: return "load cell";
        case Signal::Pulse: return "pulse";
        case Signal::PointLevel: return "point level";
        case Signal::Pot: return "pot";
        case Signal::Can: return "VESC CAN";
        case Signal::Calculated: return "calculated";
    }
    return "";
}

const char* busText(const char* daq) {
    if (!daq || !daq[0]) return "";
    auto starts = [daq](const char* p) { return std::strncmp(daq, p, std::strlen(p)) == 0; };
    if (starts("S1.")) return "ADS131M08 #1 · SPI";
    if (starts("S2.")) return "ADS131M08 #2 · SPI";
    if (starts("S3.")) return "ADS131M08 #3 · SPI";
    if (starts("S4.")) return "ADS131M08 #4 · SPI";
    if (starts("S5.")) return "ADS131M08 #5 · SPI";
    if (starts("D.")) return "AD7606 (fast) · SPI";
    if (starts("R.")) return "MAX31865 RTD · SPI1";
    if (starts("T.")) return "MAX31856 TC · SPI1";
    if (starts("L.")) return "ADS1220 load cell · SPI1";
    if (starts("CALC")) return "Calculated by the PCU";
    if (starts("HS")) return "Pulse input · timer";
    if (starts("CAN 1")) return "VESC 1 · CAN1 (isolated)";
    if (starts("CAN 2")) return "VESC 2 · CAN1 (isolated)";  // both VESCs share CAN1 (ids 1 / 2)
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
