# HELIOS 1 — test stand software

[![build](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml/badge.svg)](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml)

Software for the HELIOS 1 engine test stand (LOX / 90 % ethanol, electric pumps at
**46 krpm**).

**Status (Dec 2026):** there is no hardware yet. The operator console, the link,
the test sequence and the Teensy 4.1 firmware drivers are written and tested on a
PC: the console runs against a simulator, and the firmware drivers are tested
against fake chips. **The firmware has not run on a real Teensy yet.**

![Ground station during a 10 s simulated burn at 46 krpm](docs/screenshot-mainstage.png)

## What is in this repository

| Part | Folder | What it does |
|---|---|---|
| **Shared core** | `common/` | Channel list (53 channels), outputs and inputs, link protocol, abort limits, the test sequencer, SD log format and `PcuRuntime` (link + logging around the sequencer). Plain C++17, no Qt, no heap: the Teensy and the PC compile the same files. |
| **PCU firmware** | `firmware/` | Teensy 4.1 (PlatformIO). Drivers for 4 × ADS131M08, 6 × MAX31865, 6 × MAX31856, VESC over CAN, TVC servos, the valve/input shift chain, SD logging and Ethernet UDP. See [sensors](firmware/SENSORS.md) and [actuators](firmware/ACTUATORS.md). |
| **Simulator** | `sim/` | `helios1-sim` pretends to be the PCU: the real sequencer and `PcuRuntime` at 1 kHz against a simple model of the stand, over real UDP. |
| **Ground station** | `gui/` | `helios1-ground`, the operator console (Qt 6). Flow diagram, live plots, commands, go/no-go list, event log, CSV recording. |
| **SD log decoder** | `tools/` | `helios1-logdecode LOG0001.H1L` turns the PCU's binary SD log into CSV. See [SD log](docs/SDLOG.md). |
| **Tests** | `tests/`, `firmware/test/` | 88 tests in 5 programs: protocol, sensor voting, 3 s and 10 s burns, every abort path, SD log, link, and each firmware driver against fake chips. They run on every push (GitHub Actions). |
| **Docs** | `docs/` | [Protocol](docs/PROTOCOL.md), [SD log](docs/SDLOG.md), [sequence and abort logic](docs/SEQUENCE.md). |

## Get the code and build it

```bash
git clone https://github.com/OdlarYurdu/Helios.git
cd Helios
```

You need a C++17 compiler, CMake 3.16+ and Qt 6 (Core, Network, Widgets).

| System | Install |
|---|---|
| Arch / CachyOS | `sudo pacman -S --needed base-devel cmake ninja qt6-base` |
| Ubuntu / Debian | `sudo apt install build-essential cmake ninja-build qt6-base-dev` |
| Windows | Qt 6 from the Qt online installer (MSVC or MinGW kit); open the folder in Qt Creator, or use CMake with `-DCMAKE_PREFIX_PATH=<Qt folder>` |

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Only the core, the firmware drivers and the tests (no Qt needed):

```bash
cmake -S . -B build -DHELIOS_BUILD_GUI=OFF -DHELIOS_BUILD_SIM=OFF
```

### Teensy 4.1 firmware

```bash
pip install platformio
cd firmware
pio run -e teensy41                 # build
pio run -e teensy41 -t upload       # build and flash (Teensy on USB)
```

The pin map in [`firmware/src/pins.h`](firmware/src/pins.h) is a **draft**: check it
against the PCU schematic before the first power-on.

## Run it on one laptop

Terminal 1 — the pretend PCU:

```bash
./build/helios1-sim                   # add --log run.H1L to also write the PCU SD log format
```

`./build/helios1-logdecode run.H1L` turns that log into the same CSV you will get from the SD card.

Terminal 2 — the console:

```bash
./build/helios1-ground
```

A purple **SIMULATOR** badge shows that the data is not from the stand.

### A full test, step by step

1. **Test stage**: pick the burn time (1, 3, 5 or 10 s) and press **Set**. Only in SAFE.
2. **ARM** (click twice — every risky button asks "Confirm?"). The PCU pre-charges
   both motor controllers and closes the contactors. Beacon on, TVC servos go to their hold angle.
3. **PRESSURIZE**. Vents close, helium opens. When both tanks hold 3.5–4.0 bar for
   5 s, LOX chill-down starts by itself. When the LOX pump inlet is cold, the state
   becomes **READY / HOLD**.
4. Check the **Go / no-go** list. All lamps green → **FIRE** is enabled.
5. **FIRE** starts the T-10 s count. Ignition at T-1.5 s, fuel main at T0, LOX main at
   T+0.1 s, pumps ramp to 46 krpm, burn, controlled shutdown (LOX first), purge.
6. When the pumps stop, **SAFE** returns the stand to SAFE. The simulator then refills
   its tanks, so the next run starts full.

**ABORT** works in every state with one click. **HOLD** stops the count before
ignition.

The **Simulator** box (only visible with the simulator) can flip the operator-box
switches and inject faults: igniter failure, low chamber pressure, LOX tank
overpressure, pump overspeed, a broken sensor wire, slow pre-charge, a stuck TVC servo.
Use it to see every abort path before the real stand exists.

![Abort: chamber pressure below the floor 20 ms into mainstage, controlled shutdown, purge](docs/screenshot-abort.png)

Every test is recorded to `~/helios1-recordings/helios1_<date>_<time>.csv`
(one row per telemetry packet, 50 per second). Recording starts when the stand
leaves SAFE and stops when it is SAFE again. The PCU's own SD log keeps every 1 ms sample.

## Run it with the real PCU (later)

The link is UDP over fiber Ethernet (two 100BASE-FX media converters, HEL1-ELEC-002 §6.3).
Fixed addresses, no DHCP:

| | Address | Port |
|---|---|---|
| PCU (Teensy) | 10.10.0.10/24 | listens on UDP 5005 |
| Laptop | 10.10.0.2 (any free 10.10.0.x) | listens on UDP 5006 |

```bash
./build/helios1-ground --pcu 10.10.0.10
```

## Safety: what this software does and does not do

The software is layers **L1–L3** of the safety design (HEL1-ELEC-001 §9):

- **L1** abort limits checked 1000 times a second, with persistence filters
- **L2** the operator ABORT button
- **L3** heartbeat: if the PCU hears nothing from the console for 250 ms it aborts

The hard-wired layers — the watchdog (L4), the E-stop chain (L5) and the passive
design (L6) — must work **without any software**. Never treat the console as the only
way to stop the stand.

### Open items before a hot fire

**Do not run a hot fire until all of these are closed.**

| # | Item | Owner |
|---|---|---|
| 1 | Many abort limits are **PLACEHOLDER** (tank MEOP, NPSH, pump speed, vibration, wall temperatures …). See the **Abort limits** tab, [`common/src/redlines.cpp`](common/src/redlines.cpp) and [docs/SEQUENCE.md](docs/SEQUENCE.md). | P1–P4, S3 |
| 2 | Pump speeds: LOX pump 46 krpm is fixed; the fuel pump is being redesigned and also runs at 46 krpm until its team answers. Speed limits: underspeed is now 38 krpm (scaled from 45 at 55 krpm), overspeed is still 62 krpm (+35 %). | Pump team, fuel pump team |
| 3 | **Propellant for a 10 s burn**: with the 6.6 L tanks in the simulator the LOX tank runs dry near T+8 s, and the simulator does not model a dry tank. Real tank volumes and a low-level limit (LT-06, LT-09) are needed. | S3 |
| 4 | **Watchdog (L4)**: the firmware does not kick an external watchdog yet, and `pins.h` has no pin for it. | EL |
| 5 | Pin map, sensor scaling (pulse inputs, ZT-40, FT-21 K factor) and the TVC hold angle are placeholders. | EL, TVC |
| 6 | **Pump curve at 46 krpm**: with the same impeller the head rise drops by about 30 % (LOX 23.5 → ~16 bar), so Pc may not reach 20 bar. The simulator still assumes the 55 krpm rise. | Pump team |
| 7 | **ADS131M08** is out of stock at DigiKey until June 2027: order early or choose an alternative. | EL |

Timings and set points are in [`common/include/helios/config.h`](common/include/helios/config.h).

## PCU buses (proposed, Dec 2026)

| Bus | What is on it | Why |
|---|---|---|
| SPI | 4 × ADS131M08 (slots S1, S2, S3, F) | The ADCs only have SPI; 8 ch × 24 bit at kHz rates needs Mbit/s; CRC on every frame |
| SPI1 | MAX31865 RTD (R), MAX31856 thermocouple (T) | SPI-only chips; slow, kept off the fast ADC bus |
| CAN1, CAN2 | VESC 1, VESC 2 | VESC is a smart device with native CAN; one bus each, isolated transceiver (ISOW1044) against ground loops |
| Timer inputs | pump speed, fuel flow (HS) | pulse signals |
| Teensy ADC | pack temperatures, TVC servo feedback (A) | slow, on-board |
| SDIO | SD card logging | built-in slot, faster than SPI; SPI2 shares its pins |

No I2C for any abort channel: it is slow, noise-sensitive near the motors and the igniter,
and one stuck device hangs the whole bus. CAN is not used for sensors because each sensor
would need its own MCU board, and classic CAN (1 Mbit/s) is too slow for the fast Pc and
vibration channels. The console's channel table shows the chip and bus of every channel.

## Where the numbers come from

- HEL1-ELEC-002 Rev A (11 Nov 2026) — channels, ranges, DAQ map, outputs, inputs, safety chain, abort table
- HEL1-ELEC-001 Rev A (5 Nov 2026) — sequencer states, firmware structure, safety layers
- "Electronics: sensors and communication" (15 Nov 2026) — two-sensor averaging rule
- Pump team (Dec 2026) — 46 krpm LOX pump set point (fuel pump: placeholder)

## Next steps

1. First power-on of the PCU on the bench: check the pin map, then each bus one by one
   (SPI ADCs, SPI1 temperature chips, CAN to one VESC, Ethernet, SD).
2. Close the open items above.
3. Limits and timings from a versioned file on the SD card, locked once ARMED.
4. Add the 15 Nov "group B" duplicate sensors to the channel map once their DAQ
   slots are fixed.

See [CHANGELOG.md](CHANGELOG.md) for what changed and when.
