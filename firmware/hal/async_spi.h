// HELIOS 1 firmware — SPI bus that moves a frame by DMA in the background.
#pragma once

#include <cstddef>
#include <cstdint>

namespace helios::fw {

// One SPI bus with several chips. start() selects `chip`, starts clocking n
// bytes from tx into rx and returns at once. When the last byte is in, the
// implementation deselects the chip and calls the done-callback it was given
// (on the Teensy: from the DMA interrupt). Only one transfer at a time;
// the caller guarantees that.
class AsyncSpiBus {
public:
    virtual ~AsyncSpiBus() = default;
    virtual void start(uint8_t chip, const uint8_t* tx, uint8_t* rx, size_t n) = 0;
    // Called while waiting for a transfer to finish. Real hardware finishes
    // on its own (nothing to do); a test fake completes the transfer here.
    virtual void spin() {}
    // Clock for the longest such wait (a lost "done" interrupt must not hold
    // the loop until the watchdog drops every output).
    virtual uint32_t micros() const = 0;
};

}  // namespace helios::fw
