// HELIOS 1 PCU — Teensy 4.1 pin map. DRAFT: check against the PCU schematic
// before power-on. One section per subsystem; edit only your own section.
#pragma once

#include <cstdint>

namespace helios::pins {

// ---- [sensors] SPI (fast): ADS131M08 -----------------------------------------
// SPI: MOSI 11, MISO 12, SCK 13. One CS and one DRDY per chip.
// SYNC/RESET is one line to all chips. CLKIN (8.192 MHz) comes from one
// external oscillator shared by all of them, so their samples line up.
// Sensor list Rev B has five (S1..S5); there are pins for four. S5 (TT-37
// pack temps, TT-38-1/39-1) and the extra RTD/TC chips below wait for the
// chip select decoder of the stage 2 board (v0.9): until then they read
// NotFitted.
constexpr uint8_t kAdcCs[] = {10, 9, 8, 7};       // S1, S2, S3, S4
constexpr uint8_t kAdcDrdy[] = {6, 5, 4, 3};      // active low
constexpr uint8_t kAdcSyncReset = 2;              // active low
constexpr uint8_t kAdcPinned = sizeof(kAdcCs);

// ---- [sensors] SPI1 (slow): MAX31865 RTD, MAX31856 thermocouple ---------------
// SPI1: MOSI1 26, MISO1 39, SCK1 27. Each chip reads ONE sensor. Rev B has
// 7 RTD (R.0..R.6) and 8 TC (T.0..T.7) channels; six of each have a CS today
// (R.6 TT-17, T.6 TT-31-2, T.7 TT-32 wait for stage 2).
constexpr uint8_t kRtdCs[] = {28, 29, 30, 31, 32, 33};
constexpr uint8_t kTcCs[] = {34, 35, 36, 37, 38, 40};
constexpr uint8_t kRtdPinned = sizeof(kRtdCs);
constexpr uint8_t kTcPinned = sizeof(kTcCs);

// ---- [can] VESC CAN1/CAN2 ----------------------------------------------------
// FlexCAN_T4 default pins. Each bus goes through its own ISOW1044 isolated
// transceiver, 120 Ω at both ends, one VESC per bus.
constexpr uint8_t kCan1Tx = 22, kCan1Rx = 23;  // VESC 1, LOX pump
constexpr uint8_t kCan2Tx = 1, kCan2Rx = 0;    // VESC 2, fuel pump

// ---- [servo] TVC servos ------------------------------------------------------
// PWM channel 0/1 = TVC servo 1/2 (50 Hz, 1000–2000 µs, Servo library: any
// digital pin). Channels 2+ are for a valve driven by a servo
// (ActuatorConfig::valve), none fitted yet.
// Pins 48–54 are the bottom pads meant for PSRAM/flash: the PCU Teensy has no
// PSRAM fitted, so they are plain I/O (reach them with a pad breakout).
constexpr uint8_t kServoPwm[] = {49, 50};
constexpr uint8_t kServoCount = sizeof(kServoPwm);

// ---- [io] local inputs: Teensy ADC, pulse inputs -----------------------------
// A0–A5 as in the channel table: LP-06 point levels (25/50/75/100 %),
// ZT-40-1/2 TVC position.
constexpr uint8_t kAnalogIn[6] = {14, 15, 16, 17, 18, 19};  // A0..A5
// HS0 ST-12-1 LOX pump speed, HS1 ST-19-1 fuel pump speed, HS2 FT-21-1 fuel
// flow. HS3..HS5 (ST-12-2, ST-19-2, FT-21-2) have no pin until stage 2.
constexpr uint8_t kPulseIn[] = {51, 52, 53};
constexpr uint8_t kPulsePinned = sizeof(kPulseIn);

// ---- [io] valves, contactors, switches ---------------------------------------
// Too few free pins for 16 outputs + 10 inputs, so both go through one
// shift chain with a shared clock (PROPOSAL, check the PCU schematic):
//   2 x TPIC6B595 power shift register (open drain) -> low-side MOSFET stages
//   2 x 74HC165 <- optocouplers on the 24 V switch and limit-switch inputs
// /G has a pull-up, so every output is off from power-on until begin().
constexpr uint8_t kIoClk = 20;  // shared shift clock (SRCK / CLK)
constexpr uint8_t kIoSer = 21;  // TPIC6B595 serial in
constexpr uint8_t kIoQ7 = 41;   // 74HC165 serial out
constexpr uint8_t kIoRck = 24;  // TPIC6B595 latch
constexpr uint8_t kIoPl = 25;   // 74HC165 parallel load, active low
constexpr uint8_t kIoG = 48;    // TPIC6B595 output enable, active low

// ---- [wdt] external watchdog U3 (safety layer L4) ----------------------------
// WDT_KICK: toggled once per 1 ms loop tick; no edge for > 10 ms and U3 drops
// DO_EN_HW, so all 16 outputs lose power in hardware.
// ELEC-002 §6.3 puts WDT_KICK on pin 5, but this draft map uses pin 5 for an
// ADC DRDY line. Pin 54 (bottom pad, free here) is a PLACEHOLDER until the
// PCU schematic settles the pin map.
constexpr uint8_t kWatchdogKick = 54;

}  // namespace helios::pins
