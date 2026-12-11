// Maxim MAX31865 — RTD-to-digital converter (one PT100/PT1000 per chip).
//
// The PCU has seven of these on SPI1 (DAQ slots R.0..R.6, decoder U5). The
// chip runs in automatic conversion mode with the 50 Hz notch (mains in
// Azerbaijan is 50 Hz), so a new result is ready about every 20 ms.
//
// Temperature comes from the Callendar–Van Dusen equation (IEC 60751), with
// the C term below 0 °C, which matters for LOX lines (−183 °C).
#pragma once

#include <cstdint>

#include "hal.h"

namespace helios::fw {

class Max31865 {
public:
    enum Reg : uint8_t {
        CONFIG = 0x00,
        RTD_MSB = 0x01,
        RTD_LSB = 0x02,
        HFT_MSB = 0x03,
        HFT_LSB = 0x04,
        LFT_MSB = 0x05,
        LFT_LSB = 0x06,
        FAULT_STATUS = 0x07,
    };
    static constexpr uint8_t kWrite = 0x80;

    // CONFIG bits
    static constexpr uint8_t kVbias = 0x80;
    static constexpr uint8_t kAuto = 0x40;
    static constexpr uint8_t kThreeWire = 0x10;
    static constexpr uint8_t kFaultClear = 0x02;
    static constexpr uint8_t kFilter50Hz = 0x01;

    // FAULT_STATUS bits
    static constexpr uint8_t kFaultHighThreshold = 0x80;
    static constexpr uint8_t kFaultLowThreshold = 0x40;
    static constexpr uint8_t kFaultRefinHigh = 0x20;   // REFIN- > 0.85 VBIAS
    static constexpr uint8_t kFaultRefinLow = 0x10;    // REFIN- < 0.85 VBIAS, FORCE- open
    static constexpr uint8_t kFaultRtdinLow = 0x08;    // RTDIN- < 0.85 VBIAS, FORCE- open
    static constexpr uint8_t kFaultOverUnderV = 0x04;

    struct Config {
        float rRef = 430.0f;   // reference resistor on the board (430 Ω for PT100)
        float r0 = 100.0f;     // RTD resistance at 0 °C (100 = PT100, 1000 = PT1000)
        bool threeWire = false;
    };

    enum class Health : uint8_t { Ok, Open, Short, Fault };

    struct Reading {
        bool valid = false;    // SPI frame made sense
        Health health = Health::Fault;
        float ohms = 0;
        float tempC = 0;
        uint8_t faultBits = 0;
    };

    explicit Max31865(SpiDevice& spi) : spi_(spi) {}

    // Writes CONFIG and reads it back. False = chip missing or not answering.
    bool begin(const Config& cfg);
    bool ready() const { return ready_; }

    // Reads the latest conversion. Clears a latched fault so the next
    // reading can recover.
    Reading read();

    // Callendar–Van Dusen, solved for temperature. Exposed for the tests.
    static float tempFromOhms(float ohms, float r0);
    static float ohmsFromTemp(float tempC, float r0);

private:
    void writeReg(uint8_t reg, uint8_t value);
    void readRegs(uint8_t first, uint8_t* out, uint8_t n);
    uint8_t configValue() const;

    SpiDevice& spi_;
    Config cfg_{};
    bool ready_ = false;
};

}  // namespace helios::fw
