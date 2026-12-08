// HELIOS 1 — measurement channels.
//
// Source: HEL1-ELEC-002 Rev A, §5.2 "The 46 signals" (TT-37 counts as four
// channels here, one per pack) plus the two VESC bus voltages that the
// pre-charge sequence needs (§4.3), and the position feedback of the two
// TVC servos (ZT-40-1/2), which hold the nozzle at a fixed angle.
//
// This file is plain C++17 with no heap and no Qt, so the Teensy firmware
// can use the same table.
#pragma once

#include <cstdint>

namespace helios {

enum class Unit : uint8_t { Bar, BarA, DegC, Percent, Lps, Krpm, GRms, KN, A, V, Deg };

// What the channel is used for. Abort channels must be healthy before FIRE.
enum class Role : uint8_t { Monitor, Control, Abort, ControlAbort };

// Health of one channel, set by the PCU.
enum class ChannelStatus : uint8_t {
    Ok = 0,
    WireBroken = 1,  // 4–20 mA loop below 3.6 mA
    Short = 2,       // 4–20 mA loop above 21 mA
    Stale = 3,       // no new sample in time
    NotFitted = 4,   // sensor not installed yet
};

struct ChannelInfo {
    const char* tag;   // e.g. "PT-04-1"
    const char* name;  // plain English
    Unit unit;
    float min;         // display range
    float max;
    Role role;
    const char* daq;   // where the wire lands, e.g. "S1.2"
};

namespace ch {
enum : uint8_t {
    PT01, TT02, PT03, PT04_1, PT04_2, TT05, LT06, PT07_1, PT07_2, TT08,
    LT09, TT10, PT11, ST12, VT12, PT13, FT14, PT15, TT16, TT17,
    PT18, ST19, VT19, PT20, FT21, PT22, TT23, TT24, PT25, TT26,
    PT27, PT28, PT29, TT30, TT31, TT32, VT33, WT34, IT35, IT36_1,
    IT36_2, ET36_1, ET36_2, TT37_1, TT37_2, TT37_3, TT37_4, TT38, TT39, BUS1,
    BUS2, ZT40_1, ZT40_2,
    COUNT
};
}  // namespace ch

constexpr uint8_t kChannelCount = ch::COUNT;
constexpr uint8_t kNoChannel = 0xFF;

extern const ChannelInfo kChannels[kChannelCount];

const char* unitText(Unit u);
const char* statusText(ChannelStatus s);
int findChannel(const char* tag);  // -1 if not found

// The chip and the Teensy bus behind a DAQ slot, e.g. "S1.2" ->
// "ADS131M08 #1 · SPI". Proposed PCU bus plan (Dec 2026 review):
//   SPI  (fast)  S1, S2, S3, F   4 x ADS131M08, own CS + DRDY, CRC on, shared CLKIN/SYNC
//   SPI1 (slow)  R               MAX31865 RTD
//   SPI1 (slow)  T               MAX31856 thermocouple
//   HS           pulse inputs    pump speed, fuel flow (timer capture)
//   A            Teensy ADC      pack temperatures, TVC servo feedback
//   CAN1, CAN2   VESC 1, VESC 2  one bus each, isolated transceiver (ISOW1044)
// SD card on the built-in SDIO slot (not SPI). No I2C for any abort channel.
const char* busText(const char* daq);

}  // namespace helios
