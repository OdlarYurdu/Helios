# HELIOS 1 — test stand software

[![build](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml/badge.svg)](https://github.com/OdlarYurdu/Helios/actions/workflows/build.yml)
[![release](https://img.shields.io/github/v/release/OdlarYurdu/Helios?label=release)](https://github.com/OdlarYurdu/Helios/releases/latest)

Software for the HELIOS 1 engine test stand (LOX / 90 % ethanol, electric pumps at
**26 krpm**).

**Status (Dec 2026):** this is the software that runs the real stand: the PCU
firmware (Teensy 4.1) and the operator console. To try the console without
hardware, the separate PC tool `helios1-pcu-sim` runs the PCU's code with the
stand model of the tests ([PCU simulator](docs/PCU_SIM.md)); it is never part
of the firmware and answers on 127.0.0.1 only. Since v0.9 the
firmware follows the **wiring schematic Rev B.4** ([`hardware/`](hardware/)) pin for pin.
The hardware is not built yet: every driver is tested on a PC against fake
chips, and the firmware builds for the Teensy in CI, but **it has not run on a
real PCU yet** (first step: the bench firmware, [firmware/BENCH.md](firmware/BENCH.md)).

The newest version is always on [Releases → latest](https://github.com/OdlarYurdu/Helios/releases/latest)
(the *release* badge above updates by itself). What changed in each version is in [CHANGELOG.md](CHANGELOG.md).

![Ground station during a 10 s burn (desk run with the v0.8 stand model)](docs/screenshot-mainstage.png)

## What is in this repository

| Part | Folder | What it does |
|---|---|---|
| **Shared core** | `common/` | Channel list (78 channels, sensor list Rev B, with redundant groups), outputs and inputs, link protocol, abort limits, the limits file reader, the test sequencer, SD log format and `PcuRuntime` (link + logging around the sequencer). Plain C++17, no Qt, no heap: the Teensy and the PC compile the same files. |
| **PCU firmware** | `firmware/` | Teensy 4.1 (PlatformIO), wiring Rev B.4. Drivers for 5 × ADS131M08 (S1..S5, one DMA burst per conversion), AD7606 (dynamic Pc, vibration), 3 × ADS1220 (tank weights, thrust), 7 × MAX31865, 8 × MAX31856, 6 pulse inputs, 4 pack NTCs, both VESCs on CAN1, TVC servos, the A20 output stage (16 × 24 V with current read-back) and A21 inputs on I2C, the external watchdog kick, SD logging, the limits file and Ethernet UDP. A separate **bench firmware** checks each chip and output from a terminal for the first power-on. See [sensors](firmware/SENSORS.md), [actuators](firmware/ACTUATORS.md) and [bench](firmware/BENCH.md). |
| **Ground station** | `gui/` | `helios1-ground`, the operator console (Qt 6). Flow diagram, live plots, commands, go/no-go list, event log, CSV recording. |
| **PCU simulator** | `tools/pcu-sim/` | `helios1-pcu-sim`: the PCU's code (sequencer, link, SD log) with the stand model of the tests, on 127.0.0.1. Run the console against it (`--pcu 127.0.0.1`) to try every step and fault without hardware. See [PCU simulator](docs/PCU_SIM.md). |
| **SD log decoder** | `tools/` | `helios1-logdecode LOG0001.H1L` turns the PCU's binary SD log into CSV. See [SD log](docs/SDLOG.md). `helios1-logdecode --write-limits FILE` writes a fresh settings file with the built-in values. |
| **Wiring** | `hardware/` | KiCad schematic Rev B.4 ([PDF](hardware/HELIOS1_wiring_schematic_RevB4.pdf)): PCU, sensor front ends, power, outputs, inputs. The firmware pin map is taken from it. |
| **Settings file** | `config/` | [`helios1-limits.txt`](config/helios1-limits.txt): **every setting in one text file**, read at startup by the PCU (from its SD card) and the console: abort limits and the states they work in, timings, pump speeds, sensor ranges, nominal bands, hardware constants (VESC ids, pole pairs, servo centres, feedback calibration, K factors, NTC, Hall, load cell and output-stage calibration) and the PCU's IP address. No good file → no ARM. See [settings file](docs/LIMITS.md). |
| **Tests** | `tests/`, `firmware/test/` | 200 tests in 9 programs, run against a simple model of the stand (`tests/plant/`) and fake chips: protocol, sensor voting (2 and 3 units, drift warning, gauge/absolute), 3 s and 10 s burns, every abort path, tank size and pump rise at 26 krpm, the burn-time estimate, the settings file (every key, ranges, nominal bands, limit states) and its TT-37 bypass, the limits and actuator health sent to the console and the SD log, link, the watchdog kick, the bench shell, the A20/A21 I2C stages (lost expander → outputs off → abort), the contactors watched to the end, and each firmware driver against fake chips. They run on every push (GitHub Actions). |
| **Windows build** | `packaging/windows/` | Ready-to-run zip (no Qt install needed), built by GitHub Actions. See [Windows](#windows-no-build-needed). |
| **Docs** | `docs/` | [Handoff for an AI assistant](docs/HANDOFF.md) (start here), [review request for an outside check](docs/REVIEW_REQUEST_AZ.md) (AZ), [Electronics HEL1-ELEC-002 Rev C.4](docs/electronics/) (EN + AZ, Word + PDF), [Protocol](docs/PROTOCOL.md), [SD log](docs/SDLOG.md), [sequence and abort logic](docs/SEQUENCE.md), [settings file](docs/LIMITS.md). |

## Windows: no build needed

1. Open [Actions → windows](https://github.com/OdlarYurdu/Helios/actions/workflows/windows.yml), click the newest green run,
   and download **HELIOS1-windows** at the bottom (needs a GitHub login). Tagged versions (`v0.2.0` …) also
   attach `HELIOS1-windows.zip` to [Releases](https://github.com/OdlarYurdu/Helios/releases).
2. Unzip it, set the laptop to 10.10.0.2/24 on the stand link and double-click **`helios1-ground.exe`**.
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
cmake -S . -B build -DHELIOS_BUILD_GUI=OFF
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

The pin map in [`firmware/src/pins.h`](firmware/src/pins.h) is the one of the wiring
schematic Rev B.4 ([`hardware/`](hardware/)). Run the bench firmware first.

## Run the console

```bash
./build/helios1-ground                       # PCU at net.pcu_ip, built-in 10.10.0.10
./build/helios1-ground --pcu 10.10.0.20      # another address
```

The header shows which limits the PCU uses (`Limits: file v1 · CRC …`, or in red why ARM is
refused), whether the SD card is writing, and any actuator problem.

The PCU sends all the settings it uses to the console within a second of the link coming up
(protocol v5), so the limit lines, the near-limit colours, the sensor ranges, the nominal bands and the
**Abort limits** tab always show the PCU's own numbers. (`--limits my-limits.txt` still works: it is
used until the PCU's values arrive, and it sets the PCU address from `net.pcu_ip`.)

`./build/helios1-logdecode LOG0001.H1L` turns the PCU's SD log into CSV.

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
6. When the pumps stop, **SAFE** returns the stand to SAFE.

**ABORT** works in every state with one click. **HOLD** stops the count before
ignition.

The tests drive every abort path against the stand model (igniter failure, low chamber pressure,
LOX tank overpressure, pump overspeed, a broken wire, slow pre-charge, a stuck TVC servo, weak pumps,
no SD card, a VESC fault, a drifting pair, a gauge sensor set as absolute, a lost output stage), so
`ctest` shows each one before the stand sees it.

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

## Stand network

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
| 3 | **A 10 s burn does not fit in the 6.6 L tanks.** In the stand model the LOX level limit (5 %) stops it about 8.5 s after T0 (7.5 s of mainstage). The console now warns before **Set** and in READY, but the tank still needs to be bigger, the chill-down shorter, or the burn shorter. The console's estimate uses placeholder tank volumes and flows (`tank.*`, `burn.*` in the limits file). | S3, P3/P4 |
| 4 | **Pump team to confirm the outlet pressures at 26 krpm** (LOX ~27 bar, fuel ~32 bar, so Pc reaches 20 bar). The stand model assumes impellers redesigned for 26 krpm (`pump.design_krpm`); if the pumps miss their curve by 30 %, Pc settles near 16 bar(a), **under the 18.2 bar floor: every burn aborts** (test `pumps_with_30_percent_less_rise_cannot_reach_pc`). | Pump team |
| 5 | **Pin map = wiring Rev B.4.** [`firmware/src/pins.h`](firmware/src/pins.h) follows the schematic (decoded SPI1 chip selects U5/U6, DO_EN pin 6, WDT_KICK pin 5, CAN1 for both VESCs, A20/A21 on I2C). Check the board against the schematic, then bring each bus up with the bench firmware. Two bench checks are written in the code: the AD7606 SPI mode (3, else 2) and the CONVST rate (20 kHz). | EL |
| 6 | Sensor scaling (pulse inputs, ZT-40, FT-21 K factor), servo centres and direction, VESC ids and pole pairs, and the TVC hold angle are placeholders. They are all in the settings file now (`pump.*`, `vesc.*`, `flow.*`, `tvc.*`): set them from the parts and measurements, no firmware change needed. | EL, TVC |
| 7 | **ADS131M08**: Rev B.4 needs **5** (S1..S5) plus a spare. The *out of stock until June 2027* note (team report, 8 Dec) was not checked when it was copied here; on 10 Dec DigiKey US listed the TQFP **ADS131M08IPBS** in stock (4,223, lead time 18 weeks), the QFN (IRSNT) at 0 in some regions. Order 6–8 TQFP now. Plan B: **ADS131M04** (same family, frame and registers; 4 channels: 10 boards for 40 channels, U6 Y8–Y15 give the extra chip selects; firmware changes the channel count only). | EL |
| 8 | **Pack temperatures TT-37-1..4** are 10 k NTCs on Teensy A0..A3 (`ntc.*`: 10 k, β 3950 are **PLACEHOLDER** until the part is chosen). `redline.TT-37-N.bypass = 1` still switches off one limit while a sensor is missing; the console, the event log and the SD log show it as **BYPASS** ([docs/LIMITS.md](docs/LIMITS.md)). | EL |
| 9 | **Nominal bands** in the settings file are placeholders (±10 % of the design point, pumps and Pc ±5 %), and the ranges of the 4-20 mA transmitters must match the parts that are fitted: the PCU scales with `range.TAG` (PT-28 is now 0 .. 40 bar(a)). | P1–P4, EL |
| 10 | **Battery current IT-36: 300 A / 300 ms in START** (the pumps draw over 250 A while they spin up), 50 ms in every other state (`redline.IT-36-1.high.start_ms`). **PLACEHOLDER**: EL to confirm from the pack and contactor ratings. | EL |
| 11 | **Gauge or absolute**: PT-28 is `absolute` (Keller PAA-21Y, schematic), every other transmitter `gauge` (built-in). Check each datasheet and set `range.TAG.reference`; PT-11 / PT-18 should be ordered absolute for NPSH. Set wrong, the value is 1 atm off: a gauge sensor set as `absolute` reads **low** (a low limit trips early, a high limit late: MEOP is checked too late), the reverse reads **high**. `ambient.bar_a` = 1.013 until a barometric sensor is fitted. | P1–P4, EL |
| 12 | **Calibrate on the stand before a hot fire.** LT-06 / LT-09 read *not fitted* until their empty and full mV/V are measured (`loadcell.lt06_empty_mvv` …), so FIRE's *sensors OK* stays red until then. WT-34 needs its zero (`loadcell.wt34_zero_mvv`), the Hall sensors their zero (`hall.*`), ZT-40 its two end voltages (`tvc.fb*`), and A20 its current-sense factor (`io.is_amps_per_volt` = kILIS / 1.2 k). | EL, TVC |
| 13 | **A20 / A21 are our own design** (schematic IO_OUT / IO_IN: TCA9555, ADS7828, 16 × BTT6050-1ERA). If A20 stops answering on I2C, the firmware drops DO_EN (every output off in hardware) and the PCU **aborts** (`Output stage lost`) and refuses ARM; open coils and IS faults are reported only. | EL |
| 14 | **VT-33 crest factor.** The AD7606 full scale (±5 V) is a peak: 500 g pk for VT-33 (10 mV/g), 69 bar pk for PT-28D. Broadband vibration has a crest factor of 3–5, so VT-33 can clip at 100–165 g rms, near its 150 g rms redline: a clipped window reads *Short*, which also aborts (safe, but maybe early). Check the expected spectrum with the injector team; if needed, a lower-sensitivity sensor or an attenuator on A18. HEL1-ELEC-002 Rev C.4 §11. | EL |
| 15 | **Pc check at T+1.0 s vs the MAINSTAGE floor.** `start.pc_check2_bar` is 16 bar(a) (ELEC-001), the floor 18.2 bar(a) with a 20 ms hold. In the stand model Pc is still rising at T+1.0 s (19.3 nominal, 18.1 with the fuel pump at 24 krpm, past 18.2 about 15 ms later), so the 20 ms hold works as a short grace; kept. P1 / P2 to confirm the rise time. HEL1-ELEC-002 Rev C.4 §11 item 16. | P1 / P2 |
| 16 | **CAN power and small hardware items.** U2's bus side takes its 5 V from VESC 1 only: with channel 1 down, VESC 2 has no CAN either (option: isolated DC-DC on the PCU). DIO_INT needs an external pull-up on A5. A remote WDT RESET over W13 needs a filter at U9 /PRE. Rev C.4 §11 items 4, 17, 18. | EL |

The PCU reads every setting from the SD card file ([docs/LIMITS.md](docs/LIMITS.md)); the built-in
values are in [`common/include/helios/config.h`](common/include/helios/config.h),
[`common/src/redlines.cpp`](common/src/redlines.cpp), [`common/src/channels.cpp`](common/src/channels.cpp)
(ranges) and [`common/src/limits.cpp`](common/src/limits.cpp) (nominal bands).

## PCU buses (wiring Rev B.4)

| Bus | What is on it | Why |
|---|---|---|
| SPI1, decoded chip selects | 5 × ADS131M08 (S1..S5, 4 kSPS, all read in one DMA burst per DRDY), 3 × ADS1220 (L: tank weights, thrust), 7 × MAX31865 (R), 8 × MAX31856 (T); two 74HC154 decoders U5/U6 | The sensor chips only have SPI; the slow chips take the bus between bursts, so the ADC frames are never late; CRC on every ADC frame |
| SPI0 | AD7606 (D: dynamic Pc PT-28D, vibration VT-12/19/33), CONVST at 20 kHz (hardware PWM, pin 28) | Fast, simultaneous sampling of the AC channels |
| CAN1 | VESC 1 and VESC 2 (ids 1 / 2) | VESC is a smart device with native CAN; isolated transceiver against ground loops; CAN2 is spare |
| I2C (400 kHz) | A20 output stage (TCA9555 0x20, 2 × ADS7828 current read-back), A21 inputs (TCA9555 0x21, DIO_INT) | Outputs and switches only, never a sensor abort channel; a lost A20 drops DO_EN in hardware |
| Timer inputs | 6 pulse inputs HS0..HS5: pump speed ×2 per pump, fuel flow FT-21 ×2 | pulse signals |
| Teensy ADC | TT-37 pack NTCs (A0..A3) | slow, on-board |
| SDIO | SD card logging | built-in slot |

No sensor abort channel uses I2C: it is slow, noise-sensitive near the motors and the igniter,
and one stuck device hangs the whole bus. The console's channel table shows the chip and bus of every channel.

## Where the numbers come from

- Sensor list Rev B (1 Dec 2026) — channels, redundant groups, sensor types, DAQ map; replaces ELEC-002 Rev A §5.2 for channels
- HEL1-ELEC-002 Rev C.4 (11 Dec 2026, [`docs/electronics/`](docs/electronics/)) — channel list, pin map, outputs, inputs, watchdog; replaces Rev A §5.2 and §6.2–6.6
- HEL1-ELEC-002 Rev A (11 Nov 2026) — ranges, outputs, inputs, safety chain, abort table (the sections Rev C.4 does not replace)
- HEL1-ELEC-001 Rev A (5 Nov 2026) — sequencer states, firmware structure, safety layers
- "Electronics: sensors and communication" (15 Nov 2026) — two-sensor averaging rule
- Pump team (Dec 2026) — 26 krpm set point for both pumps, impellers redesigned for it
- Team decision (Dec 2026) — PT-28 range 0 .. 40 bar(a), like PT-29
- Wiring schematic Rev B.4 (Dec 2026, [`hardware/`](hardware/)) — pin map, DAQ map, front-end dividers, A20 / A21

## Next steps

1. Build the PCU and A20 / A21 to the schematic, then the first power-on with the bench firmware
   ([firmware/BENCH.md](firmware/BENCH.md)): each bus one by one.
2. Calibrate on the stand (open item 12) and write the values into the settings file.
3. Close the other open items above.

See [CHANGELOG.md](CHANGELOG.md) for what changed and when.

## License

MIT — see [LICENSE](LICENSE).
