// HELIOS 1 PCU — Teensy 4.1 pin map. DRAFT: check against the PCU schematic
// before power-on. One section per subsystem; edit only your own section.
#pragma once

#include <cstdint>

namespace helios::pins {

// ---- [sensors] SPI (fast): 4 x ADS131M08 -------------------------------------
// SPI: MOSI 11, MISO 12, SCK 13. One CS and one DRDY per chip.
// SYNC/RESET is one line to all four chips. CLKIN (8.192 MHz) comes from one
// external oscillator shared by all four, so their samples line up.
constexpr uint8_t kAdcCs[4] = {10, 9, 8, 7};      // S1, S2, S3, F
constexpr uint8_t kAdcDrdy[4] = {6, 5, 4, 3};     // active low
constexpr uint8_t kAdcSyncReset = 2;              // active low

// ---- [sensors] SPI1 (slow): 6 x MAX31865 RTD, 6 x MAX31856 thermocouple -----
// SPI1: MOSI1 26, MISO1 39, SCK1 27. Each chip reads ONE sensor, so the six
// RTD channels R.0..R.5 and six TC channels T.0..T.5 need 12 chips and 12 CS.
constexpr uint8_t kRtdCs[6] = {28, 29, 30, 31, 32, 33};
constexpr uint8_t kTcCs[6] = {34, 35, 36, 37, 38, 40};

// ---- [can] VESC CAN1/CAN2 ----------------------------------------------------
// FlexCAN_T4 default pins. Each bus goes through its own ISOW1044 isolated
// transceiver, 120 Ω at both ends, one VESC per bus.
constexpr uint8_t kCan1Tx = 22, kCan1Rx = 23;  // VESC 1, LOX pump
constexpr uint8_t kCan2Tx = 1, kCan2Rx = 0;    // VESC 2, fuel pump

// ---- [servo] TVC servos ------------------------------------------------------
// PWM channel 0/1 = TVC servo 1/2 (50 Hz, 1000–2000 µs). Channels 2+ are for
// a valve driven by a servo (ActuatorConfig::valve), none fitted yet.
// Position feedback ZT-40-1/2 is read on A4/A5 (pins 18/19) by [sensors].
constexpr uint8_t kServoPwm[] = {24, 25};
constexpr uint8_t kServoCount = sizeof(kServoPwm);

// ---- [io] valves, contactors, switches ---------------------------------------
// Not enough free pins for 16 outputs, so the outputs go through 2 x
// TPIC6B595 (power shift register, open drain) driving the low-side MOSFET
// stages. PROPOSAL: confirm with the PCU schematic. /G has a pull-up, so
// every output is off from power-on until the firmware runs.
constexpr uint8_t kValveSer = 14;   // serial data
constexpr uint8_t kValveSrck = 15;  // shift clock
constexpr uint8_t kValveRck = 16;   // latch
constexpr uint8_t kValveG = 17;     // output enable, active low

}  // namespace helios::pins
