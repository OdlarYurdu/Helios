# HELIOS 1 — test stand software

[![build](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml/badge.svg)](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/OdlarYurdu/Helios?label=release)](https://github.com/OdlarYurdu/Helios/releases/latest)
[![license: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

Software for the HELIOS 1 liquid rocket engine test stand: LOX / 90 % ethanol,
two electric pumps at **26 krpm**. It is the PCU firmware (Teensy 4.1) that
runs the sequence and the abort logic on the pad, and the operator console on
the laptop at the other end of a fiber link.

**Status (Dec 2026).** The firmware matches the wiring schematic Rev B.5
([`hardware/`](hardware/)) pin for pin (checked in CI by
[`tools/ci/wiring_check.py`](tools/ci/wiring_check.py)) and builds for the Teensy in CI. The
hardware is not built yet. Every driver is tested on a PC against fake chips,
and the firmware has not run on a real PCU: the first step is the bench
firmware ([firmware/BENCH.md](firmware/BENCH.md)). What is still open before a
hot fire is listed in [docs/OPEN_ITEMS.md](docs/OPEN_ITEMS.md).

![The console during a 10 s burn, connected to the PCU simulator](docs/screenshot-mainstage.png)

## Try it without hardware

The PCU simulator runs the PCU's own code (sequencer, abort limits, protocol,
SD log) with a simple model of the stand, on 127.0.0.1. The console is the
real one, unchanged. On Linux (Arch / CachyOS: `sudo pacman -S --needed
base-devel cmake ninja git qt6-base`; Ubuntu: `sudo apt install
build-essential cmake ninja-build git qt6-base-dev`):

```bash
git clone https://github.com/OdlarYurdu/Helios.git && cd Helios
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
./build/helios1-pcu-sim                    # terminal 1: the "PCU"
./build/helios1-ground --pcu 127.0.0.1     # terminal 2: the console
```

On Windows the same two programs are in `HELIOS1-windows.zip` on
[Releases](https://github.com/OdlarYurdu/Helios/releases/latest).

In the console: pick the burn time and **Set**, then **ARM**, **PRESSURIZE**
(about 35 s to READY), **FIRE**. In the simulator's terminal, `switch estop
off` or `fault overspeed on` shows an abort. All commands and the faults to
try: [docs/PCU_SIM.md](docs/PCU_SIM.md). The simulator is a PC tool only:
it is never part of the firmware.

The console records **every telemetry packet** (50 a second, SAFE included)
to CSV in `~/helios1-recordings`: a `_test.csv` for each test, a `_safe.csv`
for the time in between, and the event log as `_events.txt`. The
**Recording** tab and the `● REC` line in the header show what is being
written; [docs/CONSOLE.md](docs/CONSOLE.md#recording).

## System overview

```mermaid
flowchart LR
    subgraph OP["Operator box"]
        GUI["Console<br/>helios1-ground<br/>(laptop, Qt 6)"]
        SW["E-stop, ARM key,<br/>VALVES, IGNITER"]
    end
    subgraph PAD["Pad box"]
        PCU["PCU<br/>Teensy 4.1"]
        AFE["5 × ADS131M08<br/>pressures, currents,<br/>voltages, NTCs"]
        SLOW["3 × ADS1220 load cells<br/>7 × MAX31865 RTD<br/>8 × MAX31856 TC"]
        DYN["AD7606<br/>dynamic Pc, vibration"]
        A20["A20: 16 × 24 V outputs<br/>valves, igniter, contactors"]
        A21["A21: switch inputs<br/>+ pulse comparators"]
        VESC["VESC 1 / VESC 2<br/>pump motors"]
        WDT["Watchdog U3<br/>+ latch U9"]
        SD[("SD card<br/>settings + 1 kHz log")]
    end
    GUI <-->|"UDP over fiber, ~1 km"| PCU
    PCU -->|SPI1| AFE
    PCU -->|SPI1| SLOW
    PCU -->|SPI0| DYN
    PCU -->|I2C| A20
    A21 -->|"I2C: switches"| PCU
    A21 -->|"6 pulses to timer pins:<br/>pump speeds, fuel flow"| PCU
    PCU <-->|CAN1| VESC
    PCU -->|"kick, 1 kHz"| WDT
    WDT -->|"DO_EN_HW"| A20
    PCU --- SD
    SW -->|"hard-wired relays:<br/>24 V supply groups"| A20
```

| Bus | What is on it | Why |
|---|---|---|
| SPI1, decoded chip selects | 5 × ADS131M08 (4 kSPS, all five read in one DMA burst per conversion), 3 × ADS1220, 7 × MAX31865, 8 × MAX31856; two 74HC154 decoders | The sensor chips only have SPI; the slow chips take the bus between bursts; CRC on every ADC frame |
| SPI0 | AD7606: PT-28D, VT-12/19/33, IEPE bias; CONVST 20 kHz (hardware PWM, pin 28) | Fast, simultaneous sampling of the AC channels |
| CAN1 | VESC 1 and VESC 2 (ids 1 / 2), isolated transceiver | The motor controllers speak CAN; isolation against ground loops |
| I2C (400 kHz) | A20 output stage (TCA9555, 2 × ADS7828 current read-back), A21 inputs (TCA9555) | Outputs and switches only, **never a sensor abort channel**: I2C is slow, noise-sensitive near the motors and the igniter, and one stuck device hangs the bus |
| Timer inputs, Teensy ADC, SDIO | 6 pulse inputs from the A21 comparators (pump speeds, fuel flow), 4 pack NTCs, SD card | Straight to Teensy pins: the pump speeds (abort channels) never go through I2C |

## Safety: what this software does and does not do

This software implements layers **L1–L3** of the safety design (HEL1-ELEC-001 §9):

- **L1** abort limits checked 1000 times a second, with persistence filters
- **L2** the operator ABORT button
- **L3** heartbeat: if the PCU hears nothing from the console for 250 ms it aborts

Valves opened by hand in SAFE for the click test (**Valve check-out**) need
two clicks at least 0.5 s apart, are refused without the heartbeat, and close
by themselves on ABORT, on a lost link and after 60 s
([sequence](docs/SEQUENCE.md#valve-check-out-in-safe-since-v0916)).

The hard-wired layers — the watchdog (L4), the E-stop chain (L5) and the
passive design (L6) — work **without any software**: a frozen PCU loses every
output within 57–69 ms. Never treat the console as the only way to stop the stand.

## What is in this repository

| Part | Folder | What it does |
|---|---|---|
| **Shared core** | `common/` | Channel list (78 channels, with redundant groups and voting), outputs and inputs, link protocol, abort limits, settings file reader, test sequencer, SD log format, `PcuRuntime`. Plain C++17, **no Qt, no heap**: the Teensy and the PC compile the same files. |
| **PCU firmware** | `firmware/` | Teensy 4.1 (PlatformIO): drivers for every chip above, the output and input stages, both VESCs, TVC servos, watchdog kick, SD log, Ethernet UDP. A separate **bench firmware** checks each chip and output from a terminal. See [sensors](firmware/SENSORS.md), [actuators](firmware/ACTUATORS.md), [bench](firmware/BENCH.md). |
| **Console** | `gui/` | `helios1-ground` (Qt 6): flow diagram, live plots with the limits drawn, commands (two clicks for every risky one), go/no-go list, valve check-out in SAFE, event log; records every packet to CSV (on the disk every second, a full disk is shown, never overwrites a file); `--replay LOG0001.H1L` plays a recorded test back (sends nothing). Operator guide: [docs/CONSOLE.md](docs/CONSOLE.md). |
| **PCU simulator** | `tools/pcu-sim/` | `helios1-pcu-sim`: the PCU's code with the stand model, on 127.0.0.1. [docs/PCU_SIM.md](docs/PCU_SIM.md). |
| **Log viewer** | `viewer/` | `helios1-viewer` (Qt 6): open an SD log or a console CSV (double-click, or drag the file in) and see how the test ended, every abort and why, sensor, actuator, link and data problems, how close each abort limit came, zoomable plots with a cursor readout, and several tests compared. Reads files only. [docs/VIEWER.md](docs/VIEWER.md). |
| **SD log decoder** | `tools/` | `helios1-logdecode LOG0001.H1L run1` turns the PCU's binary log into CSV ([docs/SDLOG.md](docs/SDLOG.md)); `--write-limits FILE` writes a fresh settings file. |
| **Test report** | `tools/analysis/` | `helios1_analyze.py run1_samples.csv`: result, abort, limit margins, valve times and plots of one test, or `--compare` several ([docs/SDLOG.md](docs/SDLOG.md#report-after-a-test)). Python + matplotlib. |
| **Settings file** | `config/` | [`helios1-limits.txt`](config/helios1-limits.txt): **every setting in one text file** — abort limits and their states, timings, pump speeds, sensor ranges, nominal bands, calibrations, the PCU's address. The PCU reads it from its SD card at power-on; no good file → no ARM. [docs/LIMITS.md](docs/LIMITS.md). |
| **Wiring** | `hardware/` | KiCad schematic Rev B.5, 11 sheets ([PDF](hardware/HELIOS1_wiring_schematic_RevB5.pdf)); ERC 0 violations. CI checks its netlist against the code: every channel's DAQ slot, every Teensy pin, the chip-select decoders, A20 / A21 ([`tools/ci/wiring_check.py`](tools/ci/wiring_check.py)). |
| **Boards** | `hardware/boards/` | Every custom board part by part (A5 carrier, A20, A21, AFE ×5, ET-36, A18, A14, A15, A19, U7, Y1, PS3): PDF + parts list each ([README](hardware/boards/README.md)). CI holds their pins and nets to the system schematic ([`tools/boards/boards.py`](tools/boards/boards.py) `--check`). |
| **Tests** | `tests/`, `firmware/test/` | 371 tests in 13 programs, on every push (GitHub Actions), also under AddressSanitizer + UBSan: 3 s and 10 s burns and every abort reason against the stand model, the settings file, protocol and SD log, and each firmware driver against fake chips. Whole runs (burn, heartbeat loss, sensors, I/O, watchdog) also run across the `millis()` / `micros()` wraps and must match the run from clock 0; [`tools/ci/time_lint.py`](tools/ci/time_lint.py) flags raw time-stamp comparisons and variables shared with interrupts. The decoders of the link, the settings file and the SD log are also fuzzed (mutation tests in ctest, libFuzzer 60 s each in CI). What they cover and what they cannot show: [docs/TESTS.md](docs/TESTS.md). |
| **Docs** | `docs/` | [Handoff](docs/HANDOFF.md) (start here), [electronics HEL1-ELEC-002 Rev C.5](docs/electronics/) (EN + AZ), [protocol](docs/PROTOCOL.md), [sequence and abort logic](docs/SEQUENCE.md), [sensor list Rev A](docs/sensors/) (parts, prices, budget), [open items](docs/OPEN_ITEMS.md), [tests](docs/TESTS.md), [safety requirements → code → test](docs/TRACEABILITY.md), [outside review request](docs/REVIEW_REQUEST_AZ.md) (AZ). |

## Build

You need a C++17 compiler, CMake 3.16+ and Qt 6 (Core, Network, Widgets);
the packages are in [Try it without hardware](#try-it-without-hardware).
On Windows use Qt 6 from the Qt online installer, or the ready zip on
[Releases](https://github.com/OdlarYurdu/Helios/releases/latest).

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
cmake -S . -B build -DHELIOS_BUILD_GUI=OFF      # core, drivers and tests only, no Qt
```

Teensy 4.1 firmware:

```bash
pip install platformio
cd firmware
pio run -e teensy41 -t upload       # build and flash (Teensy on USB)
pio run -e bench -t upload          # the bench firmware, for the first power-on
```

Copy [`config/helios1-limits.txt`](config/helios1-limits.txt) to the SD card.
Without it, or with any error in it, the PCU refuses ARM.

## On the stand

UDP over fiber Ethernet (two 100BASE-FX media converters), fixed addresses.
The link has **no authentication**: it must stay a closed point-to-point fiber
with one console on it ([security model](docs/PROTOCOL.md#security-model)).

| | Address | Port |
|---|---|---|
| PCU (Teensy) | 10.10.0.10/24 (`net.pcu_ip` in the settings file) | listens on UDP 5005 |
| Laptop | 10.10.0.2 (any free 10.10.0.x) | listens on UDP 5006 |

```bash
./build/helios1-ground          # the PCU at 10.10.0.10
```

The PCU sends the settings it uses to the console within a second of the
link coming up, so the console always shows the PCU's own limits. How to run
a test and read the console: [docs/CONSOLE.md](docs/CONSOLE.md).

## Before a hot fire

**Do not run a hot fire until every item in [docs/OPEN_ITEMS.md](docs/OPEN_ITEMS.md) is closed.** In short:

- many abort limits and calibrations are placeholders, owed by the propulsion, tank and pump teams;
- the hardware (PCU, A20 / A21) still needs to be built and brought up bus by bus with the bench firmware;
- a 10 s burn does not fit the 6.6 L tanks, and the pump curve at 26 krpm is to be confirmed.

## Where the numbers come from

- Sensor list Rev A (11 Dec 2026, [`docs/sensors/`](docs/sensors/)) — channels, redundant groups, sensor types, parts and prices
- HEL1-ELEC-002 Rev C.5 (16 Dec 2026, [`docs/electronics/`](docs/electronics/)) — channel list, pin map, outputs, inputs, watchdog; replaces Rev A §5.2 and §6.2–6.6
- HEL1-ELEC-002 Rev A (11 Nov 2026) — ranges, outputs, inputs, safety chain, abort table (the sections Rev C.5 does not replace)
- HEL1-ELEC-001 Rev A (5 Nov 2026) — sequencer states, firmware structure, safety layers
- "Electronics: sensors and communication" (15 Nov 2026) — two-sensor averaging rule
- Pump team (Dec 2026) — 26 krpm set point for both pumps
- Wiring schematic Rev B.5 (Dec 2026, [`hardware/`](hardware/)) — pin map, DAQ map, front-end dividers, A20 / A21

What changed in each version: [CHANGELOG.md](CHANGELOG.md).

## License

MIT — see [LICENSE](LICENSE).
