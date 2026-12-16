// HELIOS 1 PCU — Teensy 4.1 pin map: wiring schematic Rev B.5 (pins as in B.4),
// HEL1-ELEC-002 Rev C.5 §6.3 (hardware/wiring, sheet PCU, A5 carrier). Pin
// numbers are Teensy 4.1 pin numbers. Change a pin here only together with the
// schematic: CI runs tools/ci/wiring_check.py, which reads these constants and
// fails when the schematic's netlist disagrees.
#pragma once

#include <cstdint>

namespace helios::pins {

// ---- SPI1: every slow and medium device, through two 74HC154 decoders ------
// MOSI1 26, SCK1 27, MISO1 39 (SPI1.setMISO(39) before SPI1.begin()).
// Select: write the 4-bit address on CS_A0..A3, then pull CS_EN_S (U6) or
// CS_EN_T (U5) low. Both enables have 10k pull-ups: nothing selected at
// power-on. Only one device is selected at a time.
constexpr uint8_t kCsAddr[4] = {30, 29, 32, 40};  // CS_A0..CS_A3 (plain GPIO; 29 must stay GPIO, see kFastConvst)
constexpr uint8_t kCsEnS = 41;                    // U6: Y0..Y4 AFE-S1..S5, Y5..Y7 ADS1220 LC1..3
constexpr uint8_t kCsEnT = 35;                    // U5: Y0..Y6 MAX31865 RTD0..6, Y7..Y14 MAX31856 TC0..7
constexpr uint8_t kAfeY[5] = {0, 1, 2, 3, 4};
constexpr uint8_t kLoadCellY[3] = {5, 6, 7};
constexpr uint8_t kRtdY0 = 0;   // RTD n = Y(0 + n)
constexpr uint8_t kTcY0 = 7;    // TC n = Y(7 + n)

// ADS131M08 (AFE-S1..S5): one CLKIN (Y1, 8.192 MHz) and one SYNC/RESET for
// all five, so their samples line up. Two DRDY lines come back.
constexpr uint8_t kAdcSync = 8;    // ADC_SYNC, SYNC/RESET, active low
constexpr uint8_t kDrdyS = 34;     // AFE-S1 DRDY, active low
constexpr uint8_t kDrdyS2 = 38;    // AFE-S2 DRDY, the backup

// ---- SPI0: AD7606 (A10) alone, read only ------------------------------------
// MOSI 11 (not connected on A10), MISO 12, SCK 13.
constexpr uint8_t kFastCs = 10;       // CS_F
constexpr uint8_t kFastBusy = 9;      // DRDY_F = AD7606 BUSY, falls when data is ready
// FAST_CONVST: a hardware PWM at the sample rate (10k pull-down). Must be a
// FlexPWM / QuadTimer pin: pin 28 = FlexPWM3_1_B. (Rev B.3 had pin 30, which
// has no PWM on the Teensy 4.1: analogWrite() did nothing and the AD7606
// never converted.) Pin 29 shares FlexPWM3 submodule 1: never analogWrite it.
constexpr uint8_t kFastConvst = 28;
constexpr uint8_t kFastReset = 31;    // FAST_RST, active high (10k pull-down)

// ---- I2C: A20 outputs, A21 inputs ------------------------------------------
// SDA 18, SCL 19 (Wire), 400 kHz, 2k2 pull-ups to +3V3_PCU.
// A20: TCA9555 0x20, ADS7828 0x48 / 0x49. A21: TCA9555 0x21.
constexpr uint8_t kI2cSda = 18, kI2cScl = 19;
constexpr uint8_t kDioInt = 24;       // A21 TCA9555 INT, active low (open drain)
constexpr uint8_t kDoEn = 6;          // DO_EN: high = outputs may switch (AND U9 latch); also U3 SET1. 10k pull-down

// ---- [wdt] external watchdog U3 (TPS3431 on 3.3 V) ----------------------------
// Toggled once per 1 ms loop tick. U3 runs while DO_EN is high (SET1 = DO_EN);
// no edge for 57-69 ms (CWD = 100 pF) and WDO clears the U9 latch: DO_EN_HW
// stays low, every output loses its drive in hardware, until S2 WDT RESET or
// power-off. The latch state comes back on A21 IN10 (in::WDT_OK).
constexpr uint8_t kWatchdogKick = 5;

// ---- CAN: both VESCs on CAN1, 500 kbit/s -------------------------------------
constexpr uint8_t kCan1Tx = 22, kCan1Rx = 23;  // ESC 1 id 1 (LOX), ESC 2 id 2 (fuel)
// CAN2 (pins 0/1) is reserved (S1 team): not used.

// ---- [servo] TVC servos ------------------------------------------------------
// 50 Hz, 1000-2000 µs. 10k pull-downs: no pulses (servo limp) until set.
constexpr uint8_t kServoPwm[] = {7, 25};  // SERVO1_PWM, SERVO2_PWM
constexpr uint8_t kServoCount = sizeof(kServoPwm);

// ---- [io] pulse inputs (A21 TLV3201 comparators, 3.3 V) ---------------------
// HS0 ST-12-1, HS1 ST-19-1, HS2 FT-21-1, HS3 ST-12-2, HS4 ST-19-2, HS5 FT-21-2.
constexpr uint8_t kPulseIn[6] = {2, 3, 4, 36, 37, 33};
constexpr uint8_t kPulsePinned = sizeof(kPulseIn);

// ---- [io] Teensy ADC ----------------------------------------------------------
// A0..A3: TT-37-1..4 pack NTCs, 10k pull-ups to +3V3_PCU on A5.
constexpr uint8_t kNtcIn[4] = {14, 15, 16, 17};
// A6 / A7: supply monitors through dividers on A5 (diagnostics only).
constexpr uint8_t kMon24V = 20;
constexpr uint8_t kMon5V = 21;

// ---- checks -----------------------------------------------------------------
// Teensy 4.1 pins with a PWM (FlexPWM or QuadTimer): pwm_pin_info[] of the
// Teensy core (teensy4/pwm.c). analogWrite() on any other pin does nothing,
// without an error, so a wrong pin here only shows on the bench.
constexpr bool isPwmPin(uint8_t p) {
    return p <= 15 || p == 18 || p == 19 || (p >= 22 && p <= 25) || p == 28 || p == 29 || p == 33 ||
           p == 36 || p == 37 || (p >= 42 && p <= 47) || p == 51 || p == 54;
}
static_assert(isPwmPin(kFastConvst), "FAST_CONVST needs a hardware PWM pin (the AD7606 would never convert)");
static_assert(isPwmPin(kServoPwm[0]) && isPwmPin(kServoPwm[1]), "servo PWM pins need a hardware PWM");
static_assert(!isPwmPin(30) && !isPwmPin(31) && !isPwmPin(32), "pins 30-32 have no PWM on the Teensy 4.1");

}  // namespace helios::pins
