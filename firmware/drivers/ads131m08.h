// TI ADS131M08 — 8-channel, 24-bit, simultaneous-sampling delta-sigma ADC.
//
// One object per chip. The PCU has five (AFE-S1..S5, wiring schematic Rev
// B.4) on SPI1, selected through decoder U6. CLKIN (8.192 MHz) and
// SYNC/RESET are shared by all five; DRDY comes back from S1 and S2 only
// (AdcScheduler). SensorFrontend drives SYNC/RESET.
//
// Frame format used here (datasheet §8.5.1):
//   24-bit words, 10 words per frame = 30 bytes:
//   word 0     command (in) / response to the PREVIOUS command (out)
//   words 1-8  register data (in) / channel 0-7 conversion data (out)
//   word 9     CRC (in and out)
// We always send a full frame and always append the input CRC, so it works
// both before and after RX_CRC_EN is set. Every received frame's output CRC
// is checked; a bad frame is dropped and counted.
//
// No Arduino, no heap: the host tests drive it through a fake chip.
#pragma once

#include <cstdint>

#include "hal.h"

namespace helios::fw {

class Ads131m08 {
public:
    static constexpr int kChannels = 8;
    static constexpr int kWordBytes = 3;
    static constexpr int kFrameWords = kChannels + 2;
    static constexpr int kFrameBytes = kFrameWords * kWordBytes;

    // Registers (datasheet §8.6).
    enum Reg : uint8_t {
        ID = 0x00,
        STATUS = 0x01,
        MODE = 0x02,
        CLOCK = 0x03,
        GAIN1 = 0x04,
        GAIN2 = 0x05,
        CFG = 0x06,
    };
    static constexpr uint8_t chCfg(int ch) { return static_cast<uint8_t>(0x09 + 5 * ch); }

    // Commands (datasheet §8.5.1.10).
    static constexpr uint16_t kCmdNull = 0x0000;
    static constexpr uint16_t kCmdReset = 0x0011;
    static constexpr uint16_t kCmdStandby = 0x0022;
    static constexpr uint16_t kCmdWakeup = 0x0033;
    static constexpr uint16_t rreg(uint8_t addr) { return static_cast<uint16_t>(0xA000u | (addr << 7)); }
    static constexpr uint16_t wreg(uint8_t addr) { return static_cast<uint16_t>(0x6000u | (addr << 7)); }

    // Response word after a reset (0xFF20 | channel count).
    static constexpr uint16_t kResetResponse = 0xFF28;
    // Upper byte of the ID register for the 8-channel part.
    static constexpr uint8_t kIdHigh = 0x28;

    // STATUS word bits.
    static constexpr uint16_t kStatusCrcErr = 1u << 12;  // last command had a bad input CRC
    static constexpr uint16_t kStatusReset = 1u << 10;   // chip was reset since MODE.RESET was cleared

    // MODE we write: RX_CRC_EN, CCITT CRC, clear RESET flag, 24-bit words,
    // SPI timeout on, DRDY from the most lagging channel, DRDY active low.
    static constexpr uint16_t kModeValue = 0x1110;

    // Oversampling ratio code (CLOCK.OSR). Data rate = fCLKIN / 2 / OSR.
    enum Osr : uint8_t {
        Osr128 = 0,    // 32 kSPS at 8.192 MHz
        Osr256 = 1,    // 16 kSPS
        Osr512 = 2,    // 8 kSPS
        Osr1024 = 3,   // 4 kSPS (chip default)
        Osr2048 = 4,   // 2 kSPS
        Osr4096 = 5,   // 1 kSPS
        Osr8192 = 6,   // 500 SPS
        Osr16256 = 7,  // 252 SPS
    };
    static uint32_t osrRatio(Osr o);

    struct Config {
        Osr osr = Osr2048;
        uint8_t channelEnable = 0xFF;  // bit per channel
        uint8_t gainCode[kChannels] = {};  // PGA gain = 2^code, code 0..7
    };

    enum class Result : uint8_t {
        Ok,
        NoChip,       // ID reads 0x0000 or 0xFFFF: nothing answering
        WrongId,      // something answers but it is not an ADS131M08
        WriteFailed,  // a register did not read back as written
    };

    Ads131m08(SpiDevice& spi, DigitalIn& drdy) : spi_(spi), drdy_(drdy) {}

    // Configure the chip after the shared hardware reset and check every
    // register by reading it back.
    Result begin(const Config& cfg);
    bool ready() const { return ready_; }
    const Config& config() const { return cfg_; }

    // DRDY is active low.
    bool dataReady() const { return !drdy_.read(); }

    // Clock one data frame out of the chip. Returns false (and keeps nothing)
    // if the output CRC is wrong. raw[] gets the eight 24-bit samples,
    // sign-extended. Also notices an unexpected chip reset (brown-out):
    // ready() turns false and the caller must run begin() again.
    // A frame with the same eight 24-bit codes as the one before is no new
    // conversion (false, staleFrames()): the noise of a running ADC always
    // moves some bit. The chip answers on SPI with a good CRC even when its
    // CLKIN (Y1, common to all five) has stopped, and would otherwise look
    // alive with a frozen reading. The STATUS DRDY bits are not used: the
    // datasheet does not say when in the frame they are latched.
    bool readFrame(int32_t raw[kChannels]);

    // Same, split for DMA: nullFrame() is the 30 bytes to clock out (a NULL
    // command with a valid input CRC); parseFrame() checks and decodes the
    // 30 bytes that came back. Used by AdcScheduler.
    static void nullFrame(uint8_t tx[kFrameBytes]);
    bool parseFrame(const uint8_t rx[kFrameBytes], int32_t raw[kChannels]);

    // Input voltage of one channel: ±1.2 V / gain full scale.
    float volts(int32_t raw, int ch) const;

    // Register access. Each takes two frames (the answer comes one frame later).
    bool readRegister(uint8_t addr, uint16_t& value);
    bool writeRegister(uint8_t addr, uint16_t value);

    uint16_t lastStatus() const { return lastStatus_; }
    uint32_t frames() const { return frames_; }
    uint32_t crcErrors() const { return crcErrors_; }
    uint32_t unexpectedResets() const { return resets_; }
    uint32_t staleFrames() const { return stale_; }  // good CRC, but no new conversion

    // Exposed for the tests.
    static int32_t signExtend24(uint32_t v);

private:
    // Send one frame: word 0 = cmd, word 1 = arg (if hasArg), then the input
    // CRC, rest zero. rx gets the chip's answer. Returns the output CRC check.
    bool exchange(uint16_t cmd, bool hasArg, uint16_t arg, uint8_t rx[kFrameBytes]);
    static uint16_t word16(const uint8_t* rx, int word);

    SpiDevice& spi_;
    DigitalIn& drdy_;
    Config cfg_{};
    bool ready_ = false;
    uint16_t lastStatus_ = 0;
    uint32_t frames_ = 0;
    uint32_t crcErrors_ = 0;
    uint32_t resets_ = 0;
    uint32_t stale_ = 0;
    int32_t lastRaw_[kChannels] = {};
    bool haveLast_ = false;
};

}  // namespace helios::fw
