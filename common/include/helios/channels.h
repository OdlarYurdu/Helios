// HELIOS 1 — measurement channels.
//
// Source: HELIOS 1 sensor list Rev A (docs/sensors/HELIOS1_SensorList_RevA.xlsx, 11 Dec
// 2026), which replaces HEL1-ELEC-002 Rev A §5.2. Group B measurements are
// two cheap units each (-1 / -2, averaged, see kGroups); TT-37 is one channel
// per pack. Not in the sensor list but still needed: the two VESC bus voltages for the
// pre-charge (ELEC-002 §4.3), the VESC's own controller temperatures (an extra
// reading next to the TT-38 / TT-39 NTCs) and the position feedback of the two
// TVC servos (ZT-40-1/2).
//
// This file is plain C++17 with no heap and no Qt, so the Teensy firmware
// can use the same table.
#pragma once

#include <cstdint>

namespace helios {

enum class Unit : uint8_t { Bar, BarA, DegC, Percent, Lps, Krpm, GRms, KN, A, V, Deg, BarRms, Wet };

// What the channel is used for. Abort channels must be healthy before FIRE.
enum class Role : uint8_t { Monitor, Control, Abort, ControlAbort };

// Health of one channel, set by the PCU.
enum class ChannelStatus : uint8_t {
    Ok = 0,
    WireBroken = 1,  // 4–20 mA loop below 3.6 mA, 0.5-4.5 V sensor below 0.25 V, NTC open
    Short = 2,       // 4–20 mA loop above 21 mA, 0.5-4.5 V sensor above 4.75 V, NTC shorted
    Stale = 3,       // no new sample in time
    NotFitted = 4,   // sensor not installed yet
};

// What kind of part and signal a channel is: picks the conditioning in the
// firmware (sensor_frontend.cpp), not the unit.
enum class Signal : uint8_t {
    Loop4to20mA,  // 4-20 mA transmitter through a shunt into an ADS131M08
    Ratiometric,  // 0.5-4.5 V sensor (5 V supply) through a divider into an ADS131M08
    HallHass400,  // LEM HASS 400-S: OUT - REF read differentially (0.625 V at 400 A), 2:1 divider
    HallAcs724,   // ACS724 0-20 A: about 0.5 V at 0 A, through a divider
    Divider,      // battery voltage: x0.02 divider + AMC1311B isolation amp (differential)
    Ntc,          // NTC 10k B3950 with a pull-up: ADS131M08 (TT-38/39) or Teensy ADC (TT-37)
    Rtd,          // PT100 on a MAX31865
    Thermocouple, // type K on a MAX31856
    Iepe,         // IEPE sensor (4 mA source) on the AD7606
    Accel,        // ADXL1001 analog accelerometer on the AD7606
    LoadCell,     // strain gauge bridge on an ADS1220
    Pulse,        // pulse input (Hall speed sensor, flow meter): timer capture
    PointLevel,   // LOX point-level diode (1N4148, 100 uA) on an ADS131M08: cold = wet
    Pot,          // TVC servo feedback potentiometer on +5V_REF, into an ADS131M08
    Can,          // VESC STATUS frame
    Calculated,   // computed by the PCU from other channels
};

struct ChannelInfo {
    const char* tag;   // e.g. "PT-07-1"
    const char* name;  // plain English
    Unit unit;
    float min;         // display range
    float max;
    Role role;
    const char* daq;   // where the wire lands, e.g. "S1.2"
    Signal signal;
};

namespace ch {
// clang-format off
enum : uint8_t {
    PT01, TT02, PT03_1, PT03_2, PT04, TT05, LT06, LP06_25, LP06_50, LP06_75,
    LP06_100, PT07_1, PT07_2, TT08, LT09, TT10_1, TT10_2, PT11, ST12_1, ST12_2,
    VT12_1, VT12_2, PT13, FT14, PT15, TT16, TT17, PT18_1, PT18_2, ST19_1,
    ST19_2, VT19_1, VT19_2, PT20_1, PT20_2, FT21_1, FT21_2, PT22, TT23, TT24,
    PT25, TT26_1, TT26_2, PT27, PT28, PT28D, PT29_1, PT29_2, TT30, TT31_1,
    TT31_2, TT32, VT33, WT34, IT35_1, IT35_2, IT36_1A, IT36_1B, IT36_2A, IT36_2B,
    ET36_1A, ET36_1B, ET36_2A, ET36_2B, TT37_1, TT37_2, TT37_3, TT37_4, TT38_1, TT38_2,
    TT38_CAN, TT39_1, TT39_2, TT39_CAN, BUS1, BUS2, ZT40_1, ZT40_2,
    COUNT
};
// clang-format on
}  // namespace ch

constexpr uint8_t kChannelCount = ch::COUNT;
constexpr uint8_t kNoChannel = 0xFF;

extern const ChannelInfo kChannels[kChannelCount];

// Redundant sensors that measure the same thing (sensor list Rev A group B:
// two cheap units, averaged; the chamber pressure: PT-28 and two PT-29). The
// PCU votes over the members (readGroup, redlines.h); an abort limit on a
// group is written for its tag (`redline.PT-20.high`).
constexpr uint8_t kMaxGroupSize = 3;
struct SensorGroup {
    const char* tag;    // "PT-20": the limits file key, also the console label
    const char* label;  // "Fuel pump outlet pressure"
    uint8_t count;      // 2 or 3
    uint8_t member[kMaxGroupSize];
};

namespace grp {
// clang-format off
enum : uint8_t {
    PT03, PT07, TT10, ST12, VT12, PT18, ST19, VT19, PT20, FT21,
    TT26, PC, TT31, IT35, IT36_1, IT36_2, ET36_1, ET36_2, TT38, TT39,
    COUNT
};
// clang-format on
}  // namespace grp

constexpr uint8_t kGroupCount = grp::COUNT;
constexpr uint8_t kNoGroup = 0xFF;
extern const SensorGroup kGroups[kGroupCount];

// The group a channel belongs to, or kNoGroup.
uint8_t groupOf(uint8_t channel);
// The group whose tag this is ("PT-20"), or kNoGroup.
uint8_t findGroup(const char* tag);

const char* unitText(Unit u);
const char* statusText(ChannelStatus s);
const char* signalText(Signal s);
int findChannel(const char* tag);  // -1 if not found

// The chip and the Teensy bus behind a DAQ slot, e.g. "S1.2" ->
// "ADS131M08 #1 · SPI". PCU buses (wiring schematic Rev B.4, firmware/src/pins.h):
//   SPI1         S1..S5          5 x ADS131M08 through decoder U6, CRC on, shared
//                                CLKIN / SYNC, 4 kSPS: pressures, currents, voltages,
//                                NTCs, LP-06 point levels, ZT-40 servo feedback
//   SPI0         D.0..D.5        AD7606, 8 ch simultaneous, +-5 V, 20 kSPS: PT-28D,
//                                VT-33, VT-12, VT-19; D.6 / D.7 IEPE bias (no channel)
//   SPI1 (slow)  R.0..R.6        7 x MAX31865 RTD (decoder U5)
//   SPI1 (slow)  T.0..T.7        8 x MAX31856 thermocouple (decoder U5)
//   SPI1 (slow)  L.0..L.2        3 x ADS1220 load cell: LT-06, LT-09, WT-34 (decoder U6)
//   HS0..HS5     pulse inputs    pump speed x 2 each, fuel flow x 2 (timer capture)
//   A0..A3       Teensy ADC      TT-37 pack NTCs x 4
//   CAN1         VESC 1, VESC 2  both on CAN1 (ids 1 / 2), isolated transceiver; CAN2 reserved
//   CALC         computed        FT-14 from the LOX injector pressure drop
// SD card on the built-in SDIO slot (not SPI). No I2C for any abort channel.
const char* busText(const char* daq);

}  // namespace helios
