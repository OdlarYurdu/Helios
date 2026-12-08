// CRC-16-CCITT (polynomial 0x1021, start 0xFFFF, no reflection, no final XOR).
// The ADS131M08 uses this for its input and output frame CRC (datasheet
// §8.5.1.11, CRC_TYPE = 0).
#pragma once

#include <cstddef>
#include <cstdint>

namespace helios::fw {

inline uint16_t crc16Ccitt(const uint8_t* data, size_t n, uint16_t crc = 0xFFFF) {
    for (size_t i = 0; i < n; ++i) {
        crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(data[i]) << 8));
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000u) ? static_cast<uint16_t>((crc << 1) ^ 0x1021u)
                                  : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

}  // namespace helios::fw
