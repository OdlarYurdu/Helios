// Register-level fakes of the SPI sensor chips, for host tests.
// Each one acts like the real part on the wire: frames, register writes,
// pipelined answers and CRC (ADS131M08), so the drivers run unchanged.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>

#include "crc16.h"
#include "hal.h"

namespace fake {

using helios::fw::crc16Ccitt;

struct Pin : helios::fw::DigitalIn {
    bool level = true;
    bool read() const override { return level; }
};

struct OutPin : helios::fw::DigitalOut {
    int lowPulses = 0;
    bool level = true;
    void write(bool high) override {
        if (level && !high) ++lowPulses;
        level = high;
    }
};

struct Clock : helios::fw::Clock {
    uint32_t us = 0;
    uint32_t micros() const override { return us; }
    void delayMicros(uint32_t d) override { us += d; }
};

// ---- ADS131M08 ---------------------------------------------------------------
struct Ads131m08 : helios::fw::SpiDevice {
    static constexpr int kBytes = 30;
    bool present = true;
    uint16_t reg[64] = {};
    uint16_t pending = 0;
    bool pendingSet = false;
    bool crcErr = false;
    bool corruptNext = false;   // flip a bit in the next output frame
    // CLKIN gone (oscillator Y1 dead): SPI still answers with a valid CRC, but
    // no conversion finishes, so every frame repeats the last samples.
    bool clockStopped = false;
    int32_t held[8] = {};
    uint32_t frameIndex = 0;
    uint32_t badInputCrc = 0;
    // Input voltage per channel at a given frame number.
    std::function<double(int ch, uint32_t frame)> volts = [](int, uint32_t) { return 0.0; };

    Ads131m08() { powerOn(); }

    void powerOn() {
        std::memset(reg, 0, sizeof reg);
        reg[0x00] = 0x2811;  // ID
        reg[0x02] = 0x0510;  // MODE default (RESET flag set)
        reg[0x03] = 0xFF0E;  // CLOCK default
        pending = 0xFF28;
        pendingSet = true;
        crcErr = false;
    }

    uint16_t status() const {
        return static_cast<uint16_t>((crcErr ? 0x1000 : 0) | (reg[0x02] & 0x0400) | 0x0100 | 0x00FF);
    }

    int gainCode(int ch) const {
        const uint16_t g = ch < 4 ? reg[0x04] : reg[0x05];
        return (g >> (4 * (ch & 3))) & 7;
    }

    static void put16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); p[2] = 0; }

    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        uint8_t in[kBytes];
        std::memcpy(in, tx, n < kBytes ? n : kBytes);
        uint8_t out[kBytes] = {};
        if (!present) {
            std::memset(rx, 0, n);
            return;
        }
        // Output frame: answer to the previous command, 8 samples, CRC.
        put16(out, pendingSet ? pending : status());
        for (int ch = 0; ch < 8; ++ch) {
            const double fs = 1.2 / double(1 << gainCode(ch));
            double code = volts(ch, frameIndex) / fs * 8388608.0;
            if (code > 8388607) code = 8388607;
            if (code < -8388608) code = -8388608;
            // A real conversion is never the same twice: 1 LSB of noise.
            int32_t v = static_cast<int32_t>(std::lround(code));
            if (frameIndex & 1) v += v > 0 ? -1 : 1;
            if (!clockStopped) held[ch] = v;
            const uint32_t c = static_cast<uint32_t>(held[ch]) & 0xFFFFFF;
            uint8_t* p = out + 3 * (ch + 1);
            p[0] = uint8_t(c >> 16); p[1] = uint8_t(c >> 8); p[2] = uint8_t(c);
        }
        put16(out + 27, crc16Ccitt(out, 27));
        if (corruptNext) { out[5] ^= 0x01; corruptNext = false; }
        std::memcpy(rx, out, n);
        ++frameIndex;

        // Input frame.
        const uint16_t cmd = uint16_t((in[0] << 8) | in[1]);
        const bool isWreg = (cmd & 0xE000) == 0x6000;
        const int crcWord = isWreg ? 2 : 1;
        if (reg[0x02] & 0x1000) {  // RX_CRC_EN
            const uint16_t want = crc16Ccitt(in, size_t(3 * crcWord));
            const uint16_t got = uint16_t((in[3 * crcWord] << 8) | in[3 * crcWord + 1]);
            if (want != got) {
                ++badInputCrc;
                crcErr = true;
                pendingSet = false;
                return;
            }
        }
        crcErr = false;
        pendingSet = true;
        const uint8_t addr = uint8_t((cmd >> 7) & 0x3F);
        if (cmd == 0x0000) {
            pendingSet = false;
        } else if (cmd == 0x0011) {
            powerOn();
        } else if ((cmd & 0xE000) == 0xA000) {
            pending = reg[addr];
        } else if (isWreg) {
            if (addr >= 0x02) reg[addr] = uint16_t((in[3] << 8) | in[4]);
            pending = uint16_t(0x4000 | (addr << 7));
        } else {
            pendingSet = false;
        }
    }
};

// ---- MAX31865 ----------------------------------------------------------------
struct Max31865 : helios::fw::SpiDevice {
    bool present = true;
    uint8_t reg[8] = {0, 0, 0, 0xFF, 0xFF, 0, 0, 0};
    double rRef = 430.0;
    double ohms = 100.0;
    uint8_t fault = 0;  // latched FAULT_STATUS bits to report

    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        if (!present) { std::memset(rx, 0xFF, n); return; }
        const uint8_t a = tx[0];
        if (a & 0x80) {
            const uint8_t r = a & 0x07;
            uint8_t v = tx[1];
            if (r == 0) {
                if (v & 0x02) fault = 0;  // fault clear
                v &= uint8_t(~0x22);      // self-clearing bits
            }
            reg[r] = v;
            rx[0] = 0; rx[1] = 0;
            return;
        }
        uint32_t code = uint32_t(std::lround(ohms / rRef * 32768.0));
        if (code > 0x7FFF) code = 0x7FFF;
        const uint16_t word = uint16_t((code << 1) | (fault ? 1 : 0));
        reg[1] = uint8_t(word >> 8);
        reg[2] = uint8_t(word);
        reg[7] = fault;
        rx[0] = 0;
        for (size_t i = 1; i < n; ++i) rx[i] = reg[(a + i - 1) & 7];
    }
};

// ---- MAX31856 ----------------------------------------------------------------
struct Max31856 : helios::fw::SpiDevice {
    bool present = true;
    uint8_t reg[16] = {0x00, 0x03, 0xFF, 0x7F, 0xC0, 0x7F, 0xFF, 0x80, 0x00, 0, 0, 0, 0, 0, 0, 0};
    double tempC = 25.0;
    double cjC = 25.0;
    uint8_t sr = 0;

    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        if (!present) { std::memset(rx, 0xFF, n); return; }
        const uint8_t a = tx[0];
        if (a & 0x80) {
            const uint8_t r = a & 0x0F;
            uint8_t v = tx[1];
            if (r == 0) v &= uint8_t(~0x42);  // 1SHOT and FAULTCLR self-clear
            reg[r] = v;
            rx[0] = 0; rx[1] = 0;
            return;
        }
        const int32_t tc = int32_t(std::lround(tempC * 128.0)) * 32;
        reg[0x0C] = uint8_t(uint32_t(tc) >> 16);
        reg[0x0D] = uint8_t(uint32_t(tc) >> 8);
        reg[0x0E] = uint8_t(uint32_t(tc));
        const int16_t cj = int16_t(int16_t(std::lround(cjC * 64.0)) * 4);
        reg[0x0A] = uint8_t(uint16_t(cj) >> 8);
        reg[0x0B] = uint8_t(uint16_t(cj));
        reg[0x0F] = sr;
        rx[0] = 0;
        for (size_t i = 1; i < n; ++i) rx[i] = reg[(a + i - 1) & 0x0F];
    }
};

// ---- ADS1220 -----------------------------------------------------------------
struct Ads1220 : helios::fw::SpiDevice {
    bool present = true;
    uint8_t reg[4] = {};
    double mvPerV = 0.0;  // bridge output
    bool started = false;
    // Datasheet: after RESET, commands are ignored for 50 us + 32 t(CLK)
    // (~58 us at 4.096 MHz). With a clock set, the fake drops them too.
    const helios::fw::Clock* clock = nullptr;
    bool inReset = false;
    uint32_t resetUs = 0;
    int ignored = 0;

    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        if (!present) { std::memset(rx, 0xFF, n); return; }
        std::memset(rx, 0, n);
        const uint8_t c = tx[0];
        if (inReset && clock && clock->micros() - resetUs < 58) { ++ignored; return; }
        inReset = false;
        if (c == 0x06) {
            std::memset(reg, 0, sizeof reg);
            started = false;
            inReset = true;
            resetUs = clock ? clock->micros() : 0;
            return;
        }
        if (c == 0x08) { started = true; return; }
        if ((c & 0xF0) == 0x40) {
            const int r0 = (c >> 2) & 3, cnt = (c & 3) + 1;
            for (int i = 0; i < cnt && size_t(i + 1) < n; ++i) reg[(r0 + i) & 3] = tx[i + 1];
            return;
        }
        if ((c & 0xF0) == 0x20) {
            const int r0 = (c >> 2) & 3, cnt = (c & 3) + 1;
            for (int i = 0; i < cnt && size_t(i + 1) < n; ++i) rx[i + 1] = reg[(r0 + i) & 3];
            return;
        }
        if (c == 0x10 && n >= 4) {
            const int gain = 1 << ((reg[0] >> 1) & 7);
            double code = mvPerV / 1000.0 * gain * 8388608.0;
            if (code > 8388607) code = 8388607;
            if (code < -8388608) code = -8388608;
            const uint32_t u = static_cast<uint32_t>(static_cast<int32_t>(std::lround(code))) & 0xFFFFFF;
            rx[1] = uint8_t(u >> 16); rx[2] = uint8_t(u >> 8); rx[3] = uint8_t(u);
        }
    }
};

}  // namespace fake
