#include "ads131m08.h"

#include <cstring>

#include "crc16.h"

namespace helios::fw {

uint32_t Ads131m08::osrRatio(Osr o) {
    static const uint16_t kRatio[8] = {128, 256, 512, 1024, 2048, 4096, 8192, 16256};
    return kRatio[static_cast<uint8_t>(o) & 7u];
}

int32_t Ads131m08::signExtend24(uint32_t v) {
    v &= 0xFFFFFFu;
    if (v & 0x800000u) v |= 0xFF000000u;
    return static_cast<int32_t>(v);
}

uint16_t Ads131m08::word16(const uint8_t* rx, int word) {
    const uint8_t* p = rx + word * kWordBytes;
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

bool Ads131m08::exchange(uint16_t cmd, bool hasArg, uint16_t arg, uint8_t rx[kFrameBytes]) {
    uint8_t tx[kFrameBytes] = {};
    tx[0] = static_cast<uint8_t>(cmd >> 8);
    tx[1] = static_cast<uint8_t>(cmd);
    int crcWord = 1;
    if (hasArg) {
        tx[3] = static_cast<uint8_t>(arg >> 8);
        tx[4] = static_cast<uint8_t>(arg);
        crcWord = 2;
    }
    const uint16_t inCrc = crc16Ccitt(tx, static_cast<size_t>(crcWord) * kWordBytes);
    tx[crcWord * kWordBytes] = static_cast<uint8_t>(inCrc >> 8);
    tx[crcWord * kWordBytes + 1] = static_cast<uint8_t>(inCrc);

    spi_.transfer(tx, rx, kFrameBytes);
    ++frames_;

    const int last = kFrameWords - 1;
    const uint16_t outCrc = crc16Ccitt(rx, static_cast<size_t>(last) * kWordBytes);
    if (word16(rx, last) != outCrc) {
        ++crcErrors_;
        return false;
    }
    return true;
}

bool Ads131m08::readRegister(uint8_t addr, uint16_t& value) {
    uint8_t rx[kFrameBytes];
    exchange(rreg(addr), false, 0, rx);  // answer to the previous command: ignore
    if (!exchange(kCmdNull, false, 0, rx)) return false;
    value = word16(rx, 0);
    return true;
}

bool Ads131m08::writeRegister(uint8_t addr, uint16_t value) {
    uint8_t rx[kFrameBytes];
    exchange(wreg(addr), true, value, rx);
    uint16_t back = 0;
    if (!readRegister(addr, back)) return false;
    return back == value;
}

Ads131m08::Result Ads131m08::begin(const Config& cfg) {
    cfg_ = cfg;
    ready_ = false;
    haveLast_ = false;

    // Flush whatever the chip had queued (the reset answer, 0xFF28).
    uint8_t rx[kFrameBytes];
    exchange(kCmdNull, false, 0, rx);

    uint16_t id = 0;
    bool ok = readRegister(ID, id);
    if (!ok || id == 0x0000 || id == 0xFFFF) return Result::NoChip;
    if ((id >> 8) != kIdHigh) return Result::WrongId;

    const uint16_t clock = static_cast<uint16_t>((cfg.channelEnable << 8) |
                                                 ((static_cast<uint8_t>(cfg.osr) & 7u) << 2) |
                                                 0x2u);  // PWR = high resolution
    uint16_t gain1 = 0;
    uint16_t gain2 = 0;
    for (int ch = 0; ch < 4; ++ch) {
        gain1 = static_cast<uint16_t>(gain1 | ((cfg.gainCode[ch] & 7u) << (4 * ch)));
        gain2 = static_cast<uint16_t>(gain2 | ((cfg.gainCode[ch + 4] & 7u) << (4 * ch)));
    }

    if (!writeRegister(MODE, kModeValue)) return Result::WriteFailed;
    if (!writeRegister(CLOCK, clock)) return Result::WriteFailed;
    if (!writeRegister(GAIN1, gain1)) return Result::WriteFailed;
    if (!writeRegister(GAIN2, gain2)) return Result::WriteFailed;

    ready_ = true;
    return Result::Ok;
}

void Ads131m08::nullFrame(uint8_t tx[kFrameBytes]) {
    for (int i = 0; i < kFrameBytes; ++i) tx[i] = 0;
    const uint16_t crc = crc16Ccitt(tx, kWordBytes);
    tx[kWordBytes] = static_cast<uint8_t>(crc >> 8);
    tx[kWordBytes + 1] = static_cast<uint8_t>(crc);
}

bool Ads131m08::readFrame(int32_t raw[kChannels]) {
    uint8_t tx[kFrameBytes];
    uint8_t rx[kFrameBytes];
    nullFrame(tx);
    spi_.transfer(tx, rx, kFrameBytes);
    return parseFrame(rx, raw);
}

bool Ads131m08::parseFrame(const uint8_t rx[kFrameBytes], int32_t raw[kChannels]) {
    ++frames_;
    const int last = kFrameWords - 1;
    if (word16(rx, last) != crc16Ccitt(rx, static_cast<size_t>(last) * kWordBytes)) {
        ++crcErrors_;
        return false;
    }
    lastStatus_ = word16(rx, 0);
    if (lastStatus_ & kStatusReset) {
        // We cleared MODE.RESET in begin(); seeing it again means the chip
        // lost power or was reset. Its settings are back to default.
        ready_ = false;
        ++resets_;
        return false;
    }
    for (int ch = 0; ch < kChannels; ++ch) {
        const uint8_t* p = rx + (ch + 1) * kWordBytes;
        raw[ch] = signExtend24((static_cast<uint32_t>(p[0]) << 16) |
                               (static_cast<uint32_t>(p[1]) << 8) | p[2]);
    }
    if (haveLast_ && std::memcmp(raw, lastRaw_, sizeof lastRaw_) == 0) {
        ++stale_;
        return false;
    }
    std::memcpy(lastRaw_, raw, sizeof lastRaw_);
    haveLast_ = true;
    return true;
}

float Ads131m08::volts(int32_t raw, int ch) const {
    const float gain = static_cast<float>(1u << (cfg_.gainCode[ch & 7] & 7u));
    return static_cast<float>(raw) * (1.2f / 8388608.0f) / gain;
}

}  // namespace helios::fw
