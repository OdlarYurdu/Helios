// HELIOS 1 PCU — SD card logging on the Teensy 4.1 built-in slot (SDIO).
//
// The format and the RAM ring are in common/ (helios/sdlog.h) and tested on
// the PC. This file only moves finished 512-byte sectors from the ring to the
// card, and only when the card is not busy, so loop() never waits for it.
// A slow card makes the ring fill up (records are dropped and counted, an
// Overrun record says how many) but never delays the sequencer.
#pragma once

#include <cstdint>

#include <cstddef>

#include "helios/limits.h"
#include "helios/sdlog.h"
#include "helios/types.h"

namespace helios::fw {

// Mounts the card and opens the next free LOGnnnn.H1L. Returns false if there
// is no card or it cannot be written; the PCU still runs without a log (the
// reason is printed on the USB serial port).
bool sdLogBegin();

// Only mounts the card (no log file). For the bench firmware.
bool sdMount();
bool sdMounted();

// nullptr if there is no card. Give this to PcuRuntime and the drivers.
LogWriter* sdLogWriter();

// Call from every loop() pass. state: the sequencer state. The file is only
// synced (directory entry and size written) in quiet states, never during
// the count, the burn or the shutdown, because a sync can block for ms. A
// new file is started only in SAFE, once the file is half full (it can
// block for longer than the watchdog allows).
void sdLogService(State state);

// Pads, writes and truncates the file. For a clean stop (not needed for a
// power cut: everything up to the last sync is readable, and the rest is on
// the card and can be found by running the decoder on a raw card image).
void sdLogClose();

// Reads helios1-limits.txt (helios/limits.h) from the card mounted by
// sdLogBegin(). Call once in setup(), before the 1 kHz loop starts: it waits
// for the card. Returns None and the length in len, or NoCard / NoFile /
// TooLong (len = 0). The PCU refuses ARM for anything but None.
LimitsError sdReadLimitsFile(char* buf, size_t cap, size_t& len);

bool sdLogOk();
uint32_t sdLogBytesWritten();

}  // namespace helios::fw
