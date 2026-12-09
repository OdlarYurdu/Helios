# HELIOS 1 — test stand software

[![build](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml/badge.svg)](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/OdlarYurdu/Helios?label=release)](https://github.com/OdlarYurdu/Helios/releases/latest)

Software for the HELIOS 1 engine test stand (LOX / 90 % ethanol, electric pumps at
**26 krpm**).

**Status (Dec 2026):** there is no hardware yet. The operator console, the link,
the test sequence and the Teensy 4.1 firmware drivers are written and tested on a
PC: the console runs against a simulator, and the firmware drivers are tested
against fake chips. **The firmware has not run on a real Teensy yet.**

The newest version is always on [Releases → latest](https://github.com/OdlarYurdu/Helios/releases/latest)
(the *release* badge above updates by itself). What changed in each version is in [CHANGELOG.md](CHANGELOG.md).

![Ground station during a 10 s simulated burn](docs/screenshot-mainstage.png)

## What is in this repository

| Part | Folder | What it does |
|---|---|---|
| **Shared core** | `common/` | Channel list (78 channels, sensor list Rev B, with redundant groups), outputs and inputs, link protocol, abort limits, the limits file reader, the test sequencer, SD log format and `PcuRuntime` (link + logging around the sequencer). Plain C++17, no Qt, no heap: the Teensy and the PC compile the same files. |
| **PCU firmware** | `firmware/` | Teensy 4.1 (PlatformIO). Drivers for 5 × ADS131M08 (S1..S5), 7 × MAX31865, 8 × MAX31856, 6 pulse inputs, VESC over CAN, TVC servos, the valve/input shift chain, the external watchdog kick, SD logging, the limits file and Ethernet UDP. A separate **bench firmware** checks each chip and output from a terminal for the first power-on. See [sensors](firmware/SENSORS.md), [actuators](firmware/ACTUATORS.md) and [bench](firmware/BENCH.md). |
| **Simulator** | `sim/` | `helios1-sim` pretends to be the PCU: the real sequencer and `PcuRuntime` at 1 kHz against a simple model of the stand, over real UDP. |
| **Ground station** | `gui/` | `helios1-ground`, the operator console (Qt 6). Flow diagram, live plots, commands, go/no-go list, event log, CSV recording. |
| **SD log decoder** | `tools/` | `helios1-logdecode LOG0001.H1L` turns the PCU's binary SD log into CSV. See [SD log](docs/SDLOG.md). |
| **Settings file** | `config/` | [`helios1-limits.txt`](config/helios1-limits.txt): **every setting in one text file**, read at startup by the PCU (from its SD card), the simulator and the console: abort limits and the states they work in, timings, pump speeds, sensor ranges, nominal bands, hardware constants (VESC ids, pole pairs, servo centres, feedback calibration, K factors) and the PCU's IP address. No good file → no ARM. See [settings file](docs/LIMITS.md). |
| **Tests** | `tests/`, `firmware/test/` | 167 tests in 8 programs: protocol, sensor voting (2 and 3 units, drift warning, gauge/absolute), 3 s and 10 s burns, every abort path, tank size and pump rise at 26 krpm, the burn-time estimate, the settings file (every key, ranges, nominal bands, limit states) and its TT-37 bypass, the limits and actuator health sent to the console and the SD log, link, the watchdog kick, the bench shell, and each firmware driver against fake chips. They run on every push (GitHub Actions). |
| **Windows build** | `packaging/windows/` | Ready-to-run zip (no Qt install needed), built by GitHub Actions. See [Windows](#windows-no-build-needed). |
| **Docs** | `docs/` | [Protocol](docs/PROTOCOL.md), [SD log](docs/SDLOG.md), [sequence and abort logic](docs/SEQUENCE.md), [settings file](docs/LIMITS.md). |

## Windows: no build needed

1. Open [Actions → windows](https://github.com/OdlarYurdu/Helios/actions/workflows/windows.yml), click the newest green run,
   and download **HELIOS1-windows** at the bottom (needs a GitHub login). Tagged versions (`v0.2.0` …) also
   attach `HELIOS1-windows.zip` to [Releases](https://github.com/OdlarYurdu/Helios/releases).
2. Unzip it and double-click **`Start-HELIOS1-simulator.bat`**: the simulator and the console open together.
3. SmartScreen may say "Windows protected your PC" (the programs are not signed): **More info → Run anyway**.

`README-Windows.txt` in the zip has the rest.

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
pio run -e bench -t upload          # bench test firmware instead (see firmware/BENCH.md)
```

Copy [`config/helios1-limits.txt`](config/helios1-limits.txt) to the SD card as
`helios1-limits.txt`. Without it (or with any error in it) the PCU refuses ARM.

The pin map in [`firmware/src/pins.h`](firmware/src/pins.h) is a **draft**: check it
against the PCU schematic before the first power-on.

## Run it on one laptop

Terminal 1 — the pretend PCU:

```bash
./build/helios1-sim                   # add --log run.H1L to also write the PCU SD log format
```

`--limits config/helios1-limits.txt` reads the limits file like the PCU does (any error → ARM refused);
without it the simulator uses the built-in limits.

The simulator uses the real 6.6 L tanks, so a 10 s burn stops early on the LOX level limit
(see open items). `--tank-litres 9` tries bigger tanks.

`./build/helios1-logdecode run.H1L` turns that log into the same CSV you will get from the SD card.

Terminal 2 — the console:

```bash
./build/helios1-ground
```

A purple **SIMULATOR** badge shows that the data is not from the stand. Next to it the header shows
which limits the PCU uses (`Limits: file v1 · CRC …`, or in red why ARM is refused) and whether the
SD card is writing.

The PCU sends all the settings it uses to the console within a second of the link coming up
(protocol v5), so the limit lines, the near-limit colours, the sensor ranges, the nominal bands and the
**Abort limits** tab always show the PCU's own numbers. (`--limits my-limits.txt` still works: it is
used until the PCU's values arrive. It also sets the PCU address from `net.pcu_ip`, so with the
simulator add `--pcu 127.0.0.1`.)

### A full test, step by step

1. **Test stage**: pick the burn time (1, 3, 5 or 10 s) and press **Set**. Only in SAFE.
2. **ARM** (click twice — every risky button asks "Confirm?"). The PCU pre-charges
   both motor controllers and closes the contactors. Beacon on, TVC servos go to their hold angle.
3. **PRESSURIZE**. Vents close, helium opens. When both tanks hold 3.5–4.0 bar for
   5 s, LOX chill-down starts by itself. When the LOX pump inlet is cold, the state
   becomes **READY / HOLD**.
4. Check the **Go / no-go** list. All lamps green → **FIRE** is enabled.
5. **FIRE** starts the T-10 s count. Ignition at T-1.5 s, fuel main at T0, LOX main at
   T+0.1 s, pumps ramp to 26 krpm, burn, controlled shutdown (LOX first), purge.
6. When the pumps stop, **SAFE** returns the stand to SAFE. The simulator then refills
   its tanks, so the next run starts full.

**ABORT** works in every state with one click. **HOLD** stops the count before
ignition.

The **Simulator** box (only visible with the simulator) can flip the operator-box
switches and inject faults: igniter failure, low chamber pressure, LOX tank
overpressure, pump overspeed, PT-04 failing (wire broken), slow pre-charge, a stuck TVC servo,
30 % less pump rise, a missing SD card, pack temperature sensors not fitted (like the real PCU today),
a VESC fault, one unit of the PT-20 pair drifting high (disagree warning), and PT-04 set as
absolute while it is a gauge sensor (reads 1 atm low).
Use it to see every abort path before the real stand exists.

![Abort: chamber pressure below the floor 20 ms into mainstage, controlled shutdown, purge](docs/screenshot-abort.png)

**How the console shows a problem:**

| What | Where |
|---|---|
| **Abort** | A red box under the header: the reason, the sensor and its value against the limit, the state and T+ time, and whether it is a hot shutdown or a cold safing. Its border blinks until you press **Got it**; the short form stays in the header. The sensor blinks red on the flow diagram, and every plot gets a red **ABORT** line at that moment. |
| **Close to a limit** | A sensor within 5 % of its sensor range from an active abort limit turns **amber** on the diagram, in the plot legend and in the channel table; over the limit it turns **red** (the PCU aborts after the limit's time filter). A value inside its own nominal band is not amber, even close to a limit: the chamber pressure (Pc 20 bar(a), band 19–21) sits only 1.8 bar above its 18.2 bar floor and turns amber below 19 bar(a). |
| **Limits on the plots** | Red dashed lines with the number (`abort < 18.2`); `?` marks a placeholder number. Cyan is a target, not an abort (`cold enough -170`). |
| **Why a button is grey** | One line under the sequence buttons says what the next step needs, e.g. `FIRE needs: LOX pump cold, IGNITER switch.` |
| **LINK DOWN** | The header blinks red with the age of the last data; plots, diagram and channel table are greyed and marked as old. ABORT stays enabled. |
| **Event log** | Aborts in white on red, errors red, warnings amber, commands blue. **Show** filters to warnings or errors only. Warnings that arrive while another tab is open are counted on the **Event log** tab. |
| **A limit switched off** | Orange **BYPASS TT-37-1,2** in the header (tooltip: the full list), a warning line in the event log at link-up and at every ARM, and "BYPASS" in the **Abort limits** tab. Only the pack temperatures can be bypassed ([docs/LIMITS.md](docs/LIMITS.md)). |
| **Actuators** | Amber in the header, e.g. `⚠ VESC 1: FET over temperature` (tooltip: all of them), and a log line each time one appears or clears: VESC offline or fault code, TVC servo off its command or without feedback, main valve switches against the command. These are reports: the PCU does not abort on them. |
| **Off nominal** | Each channel can have a nominal band in the settings file (`nominal.PT-13 = 24.3 .. 29.7`, in MAINSTAGE). Outside it for 0.5 s: the value turns amber in the **All channels** tab (column *Nominal*), the header shows `⚠ PT-13 off nominal`, and the event log gets a warning line, another when it is back. Not checked in the first 2 s after a state change. A warning only: **never an abort**. The built-in bands are placeholders. |
| **Redundant sensors** | Rev B fits two or three units for many measurements (PT-07-1/-2, ST-12-1/-2, chamber pressure PT-28 / PT-29-1 / PT-29-2 …). The PCU votes them (3: median; 2: mean, or the safe side when they disagree) and the limits use the voted value. **All channels** has a *Group* column; a group whose units disagree for 0.2 s turns amber, the diagram shows `≠` next to it, and the event log gets a *disagree* line with the spread. A warning only. |
| **Gauge or absolute** | The *Range* tooltip in **All channels** says whether a pressure transmitter is `gauge` or `absolute` (`range.TAG.reference`); the PCU converts with `ambient.bar_a` to the channel's unit. |
| **Burn time vs propellant** | Under **Test stage**: `Propellant for about 8.2 s of burn`. If the burn time does not fit, it turns amber (`expect an LT-06 abort near T+8 s`), **Set** needs a second click, and the READY hint repeats it. From the limits file (`tank.*`, `burn.*`) and the tank levels now. |

Every test is recorded to `~/helios1-recordings/helios1_<date>_<time>.csv`
(one row per telemetry packet, 50 per second, with the abort reason and channel). Recording starts when the stand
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
./build/helios1-ground --limits config/helios1-limits.txt   # the same: address from net.pcu_ip
```

The PCU's address is `net.pcu_ip` in the settings file (gateway: .1 of the same /24); the UDP ports are fixed.

## Safety: what this software does and does not do

The software is layers **L1–L3** of the safety design (HEL1-ELEC-001 §9):

- **L1** abort limits checked 1000 times a second, with persistence filters
- **L2** the operator ABORT button
- **L3** heartbeat: if the PCU hears nothing from the console for 250 ms it aborts
  (built-in value; `link.heartbeat_timeout_ms` in the limits file)

The hard-wired layers — the watchdog (L4), the E-stop chain (L5) and the passive
design (L6) — must work **without any software**. Never treat the console as the only
way to stop the stand.

### Open items before a hot fire

**Do not run a hot fire until all of these are closed.**

| # | Item | Owner |
|---|---|---|
| 1 | Many abort limits are **PLACEHOLDER** (tank MEOP, NPSH, pump speed, tank level, vibration, wall temperatures …). See the **Abort limits** tab, [`common/src/redlines.cpp`](common/src/redlines.cpp) and [docs/SEQUENCE.md](docs/SEQUENCE.md). | P1–P4, S3 |
| 2 | Pump speeds: **26 krpm for both pumps** (was 46; set points `pump.lox_krpm`, `pump.fuel_krpm` in the limits file). Speed limits are **PLACEHOLDER**: overspeed 30 krpm (26 × 1.15), underspeed in MAINSTAGE 22 krpm (26 × 0.85), VESC set point clamp 28 krpm (`pump.max_krpm`). | Pump team |
| 3 | **A 10 s burn does not fit in the 6.6 L tanks.** In the simulator the LOX level limit (5 %) stops it about 8.5 s after T0 (7.5 s of mainstage). The console now warns before **Set** and in READY, but the tank still needs to be bigger, the chill-down shorter, or the burn shorter. The console's estimate uses placeholder tank volumes and flows (`tank.*`, `burn.*` in the limits file). | S3, P3/P4 |
| 4 | **Pump team to confirm the outlet pressures at 26 krpm** (LOX ~27 bar, fuel ~32 bar, so Pc reaches 20 bar). The simulator assumes impellers redesigned for 26 krpm (`pump.design_krpm`); if the pumps miss their curve by 30 %, Pc settles near 16 bar(a), **under the 18.2 bar floor: every burn aborts** (simulator fault "Pumps: 30 % less rise"). | Pump team |
| 5 | **Pin map**: [`firmware/src/pins.h`](firmware/src/pins.h) does not match the pin map in ELEC-002 §6.3 (different SPI split, CAN, I/O boards, and pins 5/6 are DRDY lines instead of WDT_KICK/DO_EN). The watchdog kick is written and tested but sits on placeholder pin 54 until the schematic decides. Rev B adds S5, R.6, T.6/T.7, AD7606, ADS1220 and HS3..HS5 with no pins yet: the CS decoder and final map come in stage 2. | EL |
| 6 | Sensor scaling (pulse inputs, ZT-40, FT-21 K factor), servo centres and direction, VESC ids and pole pairs, and the TVC hold angle are placeholders. They are all in the settings file now (`pump.*`, `vesc.*`, `flow.*`, `tvc.*`): set them from the parts and measurements, no firmware change needed. | EL, TVC |
| 7 | **ADS131M08** is out of stock at DigiKey until June 2027: Rev B needs **6** (S1..S5 and a spare; the code uses 5). Order early or choose an alternative. | EL |
| 8 | **Pack temperatures TT-37-1..4**: Rev B chose NTCs on the fifth ADS131M08 (S5), but the v0.8 PCU has no pin for S5 yet (stage 2), so the firmware reports them as "not fitted". With the default limits file **every ARM aborts after 0.5 s** ("no healthy sensor"). Until the sensor is chosen, `redline.TT-37-N.bypass = 1` in the limits file switches off that one limit; the console, the event log and the SD log show it as **BYPASS** ([docs/LIMITS.md](docs/LIMITS.md)). The pack then has **no over-temperature abort**: watch it another way, and choose the sensor and its scaling before a hot fire. | EL |
| 9 | **Nominal bands** in the settings file are placeholders (±10 % of the design point, pumps and Pc ±5 %), and the ranges of the 4-20 mA transmitters must match the parts that are fitted: the PCU scales with `range.TAG` (PT-28 is now 0 .. 40 bar(a)). | P1–P4, EL |
| 10 | **Battery current IT-36: 300 A / 300 ms in START** (the pumps draw over 250 A while they spin up), 50 ms in every other state (`redline.IT-36-1.high.start_ms`). **PLACEHOLDER**: EL to confirm from the pack and contactor ratings. | EL |
| 11 | **Gauge or absolute**: every pressure transmitter is set as `gauge` (built-in). Check each datasheet and set `range.TAG.reference`. Set wrong, the value is 1 atm off: a gauge sensor set as `absolute` reads **low** (a low limit trips early, a high limit late: MEOP is checked too late), the reverse reads **high**. `ambient.bar_a` = 1.013 until a barometric sensor is fitted. | P1–P4, EL |
| 12 | **v0.8 is stage 1 of Rev B, not for a hot fire.** On the real PCU these read *not fitted* until stage 2 (v0.9): S5 (TT-37, TT-38-1, TT-39-1), R.6 (TT-17), T.6/T.7 (TT-31-2, TT-32), the AD7606 channels (PT-28D, VT-12/19/33), the ADS1220 channels (LT-06/09, WT-34) and pulse inputs HS3..HS5. So ARM needs the TT-37 bypass, and FIRE's *sensors OK* stays red while VT-33 / LT-06 are not fitted. The simulator and the bench firmware cover everything. | EL |

The PCU reads every setting from the SD card file ([docs/LIMITS.md](docs/LIMITS.md)); the built-in
values are in [`common/include/helios/config.h`](common/include/helios/config.h),
[`common/src/redlines.cpp`](common/src/redlines.cpp), [`common/src/channels.cpp`](common/src/channels.cpp)
(ranges) and [`common/src/limits.cpp`](common/src/limits.cpp) (nominal bands).

## PCU buses (proposed, Dec 2026)

| Bus | What is on it | Why |
|---|---|---|
| SPI | 5 × ADS131M08 (S1..S5; S3 runs fast for Pc at 8 kSPS; a 6th is the spare) | The ADCs only have SPI; 8 ch × 24 bit at kHz rates needs Mbit/s; CRC on every frame |
| SPI (stage 2) | AD7606 (dynamic Pc, vibration: D.), ADS1220 (load cells, level: L.) | chips chosen in Rev B; driver and chip selects in v0.9 |
| SPI1 | 7 × MAX31865 RTD (R), 8 × MAX31856 thermocouple (T) | SPI-only chips; slow, kept off the fast ADC bus |
| CAN1, CAN2 | VESC 1, VESC 2 | VESC is a smart device with native CAN; one bus each, isolated transceiver (ISOW1044) against ground loops |
| Timer inputs | 6 pulse inputs: pump speed ×2 per pump, fuel flow FT-21 ×2 (HS0..HS5; HS3..HS5 in stage 2) | pulse signals |
| Teensy ADC | LP-06 point levels, TVC servo feedback ZT-40 (A) | slow, on-board |
| SDIO | SD card logging | built-in slot, faster than SPI; SPI2 shares its pins |

No I2C for any abort channel: it is slow, noise-sensitive near the motors and the igniter,
and one stuck device hangs the whole bus. CAN is not used for sensors because each sensor
would need its own MCU board, and classic CAN (1 Mbit/s) is too slow for the fast Pc and
vibration channels. The console's channel table shows the chip and bus of every channel.

## Where the numbers come from

- Sensor list Rev B (1 Dec 2026) — channels, redundant groups, sensor types, DAQ map; replaces ELEC-002 Rev A §5.2 for channels
- HEL1-ELEC-002 Rev A (11 Nov 2026) — ranges, outputs, inputs, safety chain, abort table
- HEL1-ELEC-001 Rev A (5 Nov 2026) — sequencer states, firmware structure, safety layers
- "Electronics: sensors and communication" (15 Nov 2026) — two-sensor averaging rule
- Pump team (Dec 2026) — 26 krpm set point for both pumps, impellers redesigned for it
- Team decision (Dec 2026) — PT-28 range 0 .. 40 bar(a), like PT-29

## Next steps

1. First power-on of the PCU on the bench with the bench firmware ([firmware/BENCH.md](firmware/BENCH.md)):
   check the pin map first, then each bus one by one.
2. Close the open items above.
3. Rev B stage 2 (v0.9): AD7606 and ADS1220 drivers, the chip selects for S5,
   R.6, T.6/T.7, the CS decoder, the final pin map and pulse inputs HS3..HS5.

See [CHANGELOG.md](CHANGELOG.md) for what changed and when.

## License

MIT — see [LICENSE](LICENSE).
