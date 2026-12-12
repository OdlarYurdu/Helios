// Compile check, run on every PC build: the core headers that the firmware
// includes after <Arduino.h> must survive Arduino's macros. Arduino's
// wiring.h has `#define bit(b) (1UL << (b))`, which breaks helios/io.h's
// bit() function, so io.h must never be pulled in by these headers (the
// v0.9.16 branch did, through sequencer.h, and only the Teensy build saw it).
// Nothing runs: if this file compiles, the check passed.
#define bit(b) (1UL << (b))

#include "helios/crc32.h"
#include "helios/limits.h"
#include "helios/pcu_runtime.h"
#include "helios/sdlog.h"
#include "helios/sequencer.h"
#include "helios/types.h"
