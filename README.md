# HELIOS 1 — test stand software

Software for the HELIOS 1 engine test stand (LOX / 90 % ethanol, electric pumps).

There is **no hardware yet**. Everything here runs on a laptop against a simulator,
so the operator console, the link protocol and the test sequence can be built and
tested now. When the Teensy 4.1 pad control unit (PCU) is ready, it uses the same
core code and the console does not change.

![Ground station during a 5 s simulated burn](docs/screenshot-mainstage.png)

## What is in this repository

| Part | Folder | What it does |
|---|---|---|
| **Shared core** | `common/` | Channel list, outputs and inputs, link protocol, abort limits and the test sequencer. Plain C++17, no Qt, no heap: the Teensy firmware will compile the same files. |
| **Simulator** | `sim/` | `helios1-sim` pretends to be the PCU. It runs the real sequencer at 1 kHz against a simple model of the stand and talks the real protocol over UDP with the same `PcuRuntime` as the Teensy. |
| **Ground station** | `gui/` | `helios1-ground`, the operator console (Qt 6). Flow diagram, live plots, commands, go/no-go list, event log, CSV recording. |
| **Tests** | `tests/` | 20 tests: protocol, sensor voting, 3 s and 10 s burns, TVC servo gate and every abort path. |
| **SD log decoder** | `tools/` | `helios1-logdecode LOG0001.H1L` turns the PCU's binary SD log into CSV. See [SD log](docs/SDLOG.md). |
| **Docs** | `docs/` | [Protocol](docs/PROTOCOL.md), [SD log](docs/SDLOG.md) and [sequence and abort logic](docs/SEQUENCE.md). |

## Build

You need a C++17 compiler, CMake 3.16+ and Qt 6 (Core, Network, Widgets).

**Arch / CachyOS**

```bash
sudo pacman -S --needed base-devel cmake ninja qt6-base
```

**Ubuntu / Debian**

```bash
sudo apt install build-essential cmake ninja-build qt6-base-dev
```

**Windows**: install Qt 6 with the Qt online installer (MSVC or MinGW kit) and open
the folder in Qt Creator, or use CMake with `-DCMAKE_PREFIX_PATH=<Qt folder>`.

Then:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Only the core and the tests (no Qt needed):

```bash
cmake -S . -B build -DHELIOS_BUILD_GUI=OFF -DHELIOS_BUILD_SIM=OFF
```

## Run it on one laptop

Terminal 1 — the pretend PCU:

```bash
./build/helios1-sim                   # add --log run.H1L to also write the PCU SD log format
```

The simulator uses the same link and logging code as the Teensy (`PcuRuntime`), so
`./build/helios1-logdecode run.H1L` gives the same CSV you will get from the SD card.

Terminal 2 — the console:

```bash
./build/helios1-ground
```

A purple **SIMULATOR** badge shows that the data is not from the stand.

### A full test, step by step

1. **Test stage**: pick the burn time (1, 3, 5 or 10 s) and press **Set**. Only in SAFE.
2. **ARM** (click twice — every risky button asks "Confirm?"). The PCU pre-charges
   both motor controllers and closes the contactors. Beacon on.
3. **PRESSURIZE**. Vents close, helium opens. When both tanks hold 3.5–4.0 bar for
   5 s, LOX chill-down starts by itself. When the LOX pump inlet is cold, the state
   becomes **READY / HOLD**.
4. Check the **Go / no-go** list. All lamps green → **FIRE** is enabled.
5. **FIRE** starts the T-10 s count. Ignition at T-1.5 s, fuel main at T0, LOX main at
   T+0.1 s, pumps ramp to 46 krpm, burn, controlled shutdown (LOX first), purge.
6. When the pumps stop, **SAFE** returns the stand to SAFE.

**ABORT** works in every state with one click. **HOLD** stops the count before
ignition.

The **Simulator** box (only visible with the simulator) can flip the operator-box
switches and inject faults: igniter failure, low chamber pressure, LOX tank
overpressure, pump overspeed, a broken sensor wire, slow pre-charge. Use it to see
every abort path before the real stand exists.

![Abort: chamber pressure below the floor 20 ms into mainstage, controlled shutdown, purge](docs/screenshot-abort.png)

Every test is recorded to `~/helios1-recordings/helios1_<date>_<time>.csv`
(one row per telemetry packet, 50 per second). Recording starts when the stand
leaves SAFE and stops when it is SAFE again.

## Run it with the real PCU (later)

The link is UDP over fiber Ethernet (two 100BASE-FX media converters, HEL1-ELEC-002 §6.3):

```bash
./build/helios1-ground --pcu <PCU IP address>
```

| | Port |
|---|---|
| PCU listens for commands and heartbeats | UDP 5005 |
| Ground station listens for telemetry | UDP 5006 |

Give the laptop's Ethernet port an address in the same subnet as the PCU.
The PCU answers to whichever address its heartbeat comes from.

## Safety: what this software does and does not do

The software is layers **L1–L3** of the safety design (HEL1-ELEC-001 §9):

- **L1** abort limits checked 1000 times a second, with persistence filters
- **L2** the operator ABORT button
- **L3** heartbeat: if the PCU hears nothing from the console for 250 ms it aborts

The hard-wired layers — the watchdog (L4), the E-stop chain (L5) and the passive
design (L6) — work **without any software**. Never treat the console as the only
way to stop the stand.

### Numbers that are still placeholders

Many abort limits are owed by other teams (tank MEOP, NPSH, vibration, wall
temperatures, …). They are marked **PLACEHOLDER** in the **Abort limits** tab of the
console, in [`common/src/redlines.cpp`](common/src/redlines.cpp) and in
[docs/SEQUENCE.md](docs/SEQUENCE.md). Timings and set points are in
[`common/include/helios/config.h`](common/include/helios/config.h).
**Do not run a hot fire until every placeholder has a real number.**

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

## Next steps

1. **PCU firmware** (Teensy 4.1, PlatformIO): ADS131M08, MAX31865 and MAX31856 drivers,
   4–20 mA scaling and broken-wire detection, VESC CAN, TVC servo PWM, Ethernet UDP —
   all wired into the `common/` sequencer that is already tested here.
2. Limits and timings from a versioned file on the SD card, locked once ARMED.
3. Fill in the placeholders as the other teams send their numbers.
4. Add the 15 Nov "group B" duplicate sensors to the channel map once their DAQ
   slots are fixed.
