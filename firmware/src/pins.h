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

// ---- [servo] TVC servos ------------------------------------------------------

// ---- [io] valves, contactors, switches ---------------------------------------

}  // namespace helios::pins
