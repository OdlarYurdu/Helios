# HELIOS 1 — handoff for an AI assistant

**Purpose:** everything another assistant needs to continue work on the HELIOS 1
test-stand software and wiring without the earlier chat history. Read this
first, then the files it points to. State as of **v0.10.1 (21 Dec 2026)**, wiring Rev B.5, HEL1-ELEC-002 Rev C.5, sensor list Rev A.

Repository: `OdlarYurdu/Helios` (GitHub). Default branch `main`.

---

## 1. Working with this team

- Two people share the account: **Hacı** (aerospace engineering / avionics
  student, electronics mentor: assume university-level electronics, embedded,
  Linux, networking) and his partner (biology). This project is Hacı's.
- Reply in the language of the prompt: **Azerbaijani** or English. **Never use
  Russian.** Direct, professional, Markdown, no filler.
- **Ask clarifying questions before a detailed answer or a large change.**
  Once answered, work without asking again.
- **Do not open a pull request unless asked.** Push a branch and give the
  compare link `https://github.com/OdlarYurdu/Helios/compare/main...<branch>?expand=1`;
  the user merges and creates the release on the web
  (`https://github.com/OdlarYurdu/Helios/releases/new?tag=vX.Y.Z&target=main`).
  A `v*` tag makes CI attach the Windows zip to the release.
- **Version numbers** (user, 17 Dec): the middle number goes up when an older
  console / simulator / firmware no longer works with the new one (protocol,
  SD log format or settings keys changed): v0.10.0, v0.11.0. Compatible fixes
  raise the last number: v0.10.1. Collect changes under *Unreleased* and
  release only when the user asks, not after every merge.
- Every change ends with: build, `ctest` green, CHANGELOG entry, docs updated,
  and CI green (`build` and `windows` workflows).
- The user's goal (their words, Dec 2026): *"The schematic must have no errors
  and the code no problems. Our program must not be a simulation — it must be
  the real program that controls this rocket."* So: no simulator features,
  real-hardware defaults, safety first.
- In the cloud sessions, `gh` GraphQL calls were blocked; the REST API
  (`gh api repos/...`) worked.

---

## 2. What the system is

Engine test stand: **LOX / 90 % ethanol**, two electric pumps at **26 krpm**
(VESC 75/300 motor controllers, two 12S LiPo strings), chamber pressure
**20 bar(a)**, TVC with two servos, burn of 1/3/5/10 s.

| Part | Folder | Notes |
|---|---|---|
| Shared core (C++17, no Qt, no heap) | `common/` | channel table (78 ch), outputs/inputs, protocol, abort limits (redlines), limits-file parser, sequencer, SD log format, `PcuRuntime`. Compiled by both PC and Teensy. |
| PCU firmware (Teensy 4.1, PlatformIO) | `firmware/` | `src/` = Teensy glue, `drivers/` = Arduino-free drivers (host-tested), `hal/` = interfaces, `bench/` = bench firmware, `test/` = driver tests with fake chips |
| Ground station (Qt 6) | `gui/` | `helios1-ground`: flow diagram, plots, commands with 2-step confirm, go/no-go, event log, CSV recording; `--replay FILE` plays an SD log or recording back with no socket open ([CONSOLE.md](CONSOLE.md#replay-of-a-recorded-test)) |
| Log viewer (Qt 6) | `viewer/` | `helios1-viewer`: an SD log or CSV after the test, with the verdict, every problem found, plots, limit margins and several tests compared; reads files only ([VIEWER.md](VIEWER.md)) |
| SD log decoder | `tools/` | `helios1-logdecode LOG0001.H1L` → CSV; `--write-limits FILE` writes the built-in settings file |
| Test report | `tools/analysis/` | `helios1_analyze.py` (Python): report, limit margins and plots of a test from the decoder's CSV or a console recording ([SDLOG.md](SDLOG.md#report-after-a-test)) |
| Settings file | `config/helios1-limits.txt` | **every** setting (limits, timings, ranges, hardware calibration, IP). Read by the PCU from SD at power-on; no valid file → no ARM |
| Wiring | `hardware/` | KiCad 7 project Rev B.5 + `HELIOS1_wiring_schematic_RevB5.pdf`; CI: `tools/ci/wiring_check.py` |
| Boards | `hardware/boards/` | Every custom board part by part (KiCad 10, PDF, BOM each), written by `tools/boards/boards.py`; CI: `boards.py --check`. Bench checks before building: `hardware/boards/README.md` |
| Tests | `tests/`, `firmware/test/` | 371 tests in 13 programs ([TESTS.md](TESTS.md)); whole runs also across the clock wraps (`tests/plant/time_shift.h`); CI: `tools/ci/time_lint.py` (time stamps, interrupt-shared variables; `--selftest` plants known bugs); `tests/plant/` = stand model used **only** by tests; `tests/fuzz_targets.h` + `tests/fuzz/` = fuzz targets (libFuzzer with `-DHELIOS_FUZZ=ON`) |
| Docs | `docs/`, `firmware/*.md` | PROTOCOL, SDLOG, SEQUENCE, LIMITS; SENSORS, ACTUATORS, BENCH |

**No simulator in the PCU or the firmware.** The v0.8 simulator mode of the
console (SIM box) was removed in v0.9.0. The stand model lives in
`tests/plant/` and is linked into the test programs and, since v0.9.7, into
one PC tool: `helios1-pcu-sim` ([PCU_SIM.md](PCU_SIM.md)), which plays the
PCU on 127.0.0.1 for the unchanged console. It is never built for the Teensy.

Link: UDP over fiber Ethernet (two 100BASE-FX converters). PCU 10.10.0.10:5005,
laptop 10.10.0.2:5006. Console heartbeat every 50 ms; PCU aborts after 250 ms
without one. Protocol **v12**, SD log format **4**.

Safety layers (HEL1-ELEC-001 §9): L1 abort limits at 1 kHz, L2 operator ABORT,
L3 heartbeat — software. L4 watchdog U3, L5 hard-wired E-stop chain, L6 passive
design — **must work without software**.

---

## 3. Wiring plan — schematic Rev B.5 (`hardware/`)

KiCad 7 project, 11 sheets: 1 overview, 2–3 motor power ch1/ch2, 4 24 V +
safety chain, 5 PCU (Teensy pin map), 6 pressures (AFE-S1/S2), 7 mixed
(AFE-S3/S4/S5), 8 AD7606 + load cells, 9 temperatures, 10 outputs (A20),
11 inputs + pulse (A21). Opens in KiCad 7/8/9 and imports into EasyEDA Pro
(`hardware/wiring/README_EasyEDA.txt`, Azerbaijani).

### 3.1 Power and ground domains

- **Signal/control domain:** separate 24 V LiFePO4 (8S, 25.6 V, 10 Ah) for PCU,
  sensors, valves, relay coils. 0 V has **one star point** on the pad-box PE bar.
- **Motor power domain:** two 12S LiPo strings (ch1 = PU1 LOX pump, ch2 = PU2
  fuel pump), floating with respect to 0 V. Crossings are isolated: CAN
  transceiver U2, Hall sensors IT-36, isolation amplifiers (AMC1311B) for
  ET-36, relay and contactor coils.
- PS2 isolated sensor supply, **U7 REF5050 = +5V_REF** for the ratiometric
  sensors, PS3 3.3 V for converter boards.
- **All logic on SPI/I2C/DRDY is 3.3 V** (Teensy 4.1 is not 5 V tolerant):
  AFE DVDD, ADS1220 DVDD, AD7606 VDRIVE, A20/A21 logic, U3 — each from its own
  LDO. I2C pull-ups to +3V3_PCU only.

### 3.2 Hard-wired safety chain (sheet 4)

Operator box E-stop loop → **KS1** (force-guided safety relay) → 24V_SAFE →
KA1 (ARM), KV1 (VALVE), KI1 (IGNITER) relays from operator-box switches.
E-stop pressed or W13 cable cut → everything de-energised, no software
involved. A20 takes **V_ARM, V_VALVE, V_IGN** from these buses, so a software
command acts only when the matching hard switch is on.
Safe state = everything off: mains closed (fail-closed), vents open,
contactors open, igniter off. Fuses F1…F7 per branch.

Watchdog **U3 (TPS3431, 3.3 V, CWD = 100 pF C0G)**: the 1 kHz firmware loop
toggles WDT_KICK (pin 5); 57–69 ms without an edge (the TPS3431 cannot go
shorter: ELEC-002's 10 ms is changed) → WDO clears the **U9 latch**
(74LVC1G74) → DO_EN_HW low → A20 switches all outputs off and **stays off**
until S2 WDT RESET or power-off (WDO itself lets go after ~200 ms).
DO_EN_HW = DO_EN (pin 6) AND U9 Q (74LVC1G08). U3 SET1 = DO_EN: the watchdog
only runs while DO_EN is high, so a slow boot never trips it. U9 Q = WDT_OK →
A21 IN10: the firmware reports `act::WdtLatched`, holds DO_EN low, aborts and
refuses ARM.

### 3.3 Boards

| Ref | Board | Bus |
|---|---|---|
| A5 | PCU carrier: Teensy 4.1, +3V3_PCU, NTC pull-ups, 24 V / 5 V monitors, magjack, microSD (SDIO), 8 MB PSRAM | — |
| AFE-S1..S5 | 5 × ADS131M08 (8 ch, 24 bit, ±1.2 V), one CLKIN Y1 8.192 MHz, one SYNC | SPI1 via decoder U6 |
| A10 | AD7606 (8 ch simultaneous, **±5 V**, RANGE pin low): IEPE (PT-28D, VT-33), ADXL1001 ×4, IEPE bias read-back (D.6/D.7) | SPI0 alone |
| LC1..3 | 3 × ADS1220 (bridge, gain 128, ratiometric AVDD) | SPI1 via U6 |
| RTD | 7 × MAX31865 (PT100, 430 Ω ref) | SPI1 via U5 |
| TC | 8 × MAX31856 (type K) | SPI1 via U5 |
| A20 | 16 × 24 V high-side outputs, current read-back | I2C |
| A21 | 24 V inputs (ISO1212 opto) + 6 pulse comparators (TLV3201) | I2C + GPIO |
| U2 | isolated CAN transceiver, 120 Ω | CAN1 |

### 3.4 Teensy 4.1 pin map (`firmware/src/pins.h` = sheet PCU)

| Pin | Signal | Pin | Signal |
|---|---|---|---|
| 0/1 | CAN2 RX / TX (CRX2 / CTX2) — **reserved, unused** | 22/23 | CAN1 TX/RX (both VESCs) |
| 2, 3, 4 | HS0, HS1, HS2 pulse | 24 | DIO_INT (A21 TCA9555 INT, active low) |
| 5 | WDT_KICK → U3 | 25 | SERVO2_PWM |
| 6 | **DO_EN** (10 k pull-down) | 26 / 27 / 39 | MOSI1 / SCK1 / MISO1 (`SPI1.setMISO(39)` before `begin`) |
| 7 | SERVO1_PWM | 30, 29, 32, 40 | CS_A0..CS_A3 (decoder address) |
| 8 | ADC_SYNC (SYNC/RESET, all five AFEs) | 28 | FAST_CONVST (FlexPWM3_1_B, 20 kHz, pull-down) |
| 9 | DRDY_F = AD7606 BUSY | 31 | FAST_RST (active high, pull-down) |
| 10 | CS_F (AD7606) | 33 | HS5 pulse |
| 11/12/13 | SPI0 MOSI (n.c.) / MISO / SCK | 34 | DRDY_S (AFE-S1) |
| 14–17 (A0–A3) | TT-37-1..4 pack NTCs, 10 k pull-ups to 3.3 V | 35 | CS_EN_T (U5 enable, pull-up) |
| 18/19 | I2C SDA/SCL, 400 kHz, 2k2 | 36, 37 | HS3, HS4 pulse |
| 20/21 (A6/A7) | MON_24V / MON_5V (diagnostics) | 38 | DRDY_S2 (AFE-S2, backup) |
| | | 41 | CS_EN_S (U6 enable, pull-up) |

**SPI1 chip select:** write the 4-bit address on CS_A0..A3, then pull
CS_EN_S (U6) or CS_EN_T (U5) low. Both decoders are **74HC154**.
- U6: Y0..Y4 AFE-S1..S5, Y5..Y7 ADS1220 LC1..3
- U5: Y0..Y6 MAX31865 R.0..R.6, Y7..Y14 MAX31856 T.0..T.7

**I2C:** A20 TCA9555 **0x20**, ADS7828 **0x48 / 0x49**; A21 TCA9555 **0x21**.
**CAN1:** 500 kbit/s, VESC 1 (LOX) id **1**, VESC 2 (fuel) id **2**; the PCU
answers as 100 / 101.

### 3.5 DAQ map (channel → input), from `common/src/channels.cpp`

| Board | .0 | .1 | .2 | .3 | .4 | .5 | .6 | .7 |
|---|---|---|---|---|---|---|---|---|
| **S1** | PT-01 | PT-04 | PT-11 | PT-13 | PT-15 | **PT-28** | PT-03-1 | PT-07-1 |
| **S2** | PT-03-2 | PT-07-2 | PT-18-1 | PT-20-1 | PT-29-1 | PT-22 | PT-25 | PT-27 |
| **S3** | PT-18-2 | PT-20-2 | PT-29-2 | IT-35-1 | TT-38-2 | TT-39-2 | **+5V_REF read-back** | ZT-40-1 |
| **S4** (differential) | IT-36-1A | ET-36-1A | IT-36-2A | ET-36-2A | IT-36-1B | ET-36-1B | IT-36-2B | ET-36-2B |
| **S5** | TT-38-1 | TT-39-1 | IT-35-2 | LP-06-25 | LP-06-50 | LP-06-75 | LP-06-100 | ZT-40-2 |
| **D** (AD7606) | PT-28D | VT-33 | VT-12-1 | VT-12-2 | VT-19-1 | VT-19-2 | PT-28D bias | VT-33 bias |
| **L** (ADS1220) | LT-06 | LT-09 | WT-34 | | | | | |
| **R** (MAX31865) | TT-02 | TT-05 | TT-08 | TT-10-1 | TT-10-2 | TT-16 | TT-17 | |
| **T** (MAX31856) | TT-23 | TT-24 | TT-26-1 | TT-26-2 | TT-30 | TT-31-1 | TT-31-2 | TT-32 |

Pulse: HS0 ST-12-1, HS1 ST-19-1, HS2 FT-21-1, HS3 ST-12-2, HS4 ST-19-2,
HS5 FT-21-2. Teensy A0..A3: TT-37-1..4. VESC CAN status: BUS-1/2 and the
VESC temperatures. FT-14 is **calculated** (no sensor). 3-wire RTDs: R.0,
R.2, R.6 (mask 0x45).

Chamber pressure has three static sensors on three ADCs (PT-28 S1, PT-29-1
S2, PT-29-2 S3), voted 2-of-3 (median). Two-unit groups: mean, or the safe
side when they disagree.

### 3.6 Front-end conditioning (values at the sensor)

| Signal | Front end | Firmware conversion / fault |
|---|---|---|
| 4-20 mA | 56 Ω shunt (21 mA = 1.18 V), 30 mA PTC + BAV99 | < 3.6 mA WireBroken, > 21 mA Short |
| 0.5-4.5 V ratiometric | 4:1 divider (30.0k/10.0k 0.1 %), 1k/100 nF | ÷ measured +5V_REF; < 0.25 V / > 4.75 V |
| +5V_REF read-back (S3.6) | **5:1** (40.0k/10.0k) → 1.0 V | valid within ±5 % of 5 V and fresh |
| IT-36 HASS 400-S | differential, divider 0.5, zero 0 V | ADC saturated either way → WireBroken |
| IT-35 ACS724 | 4:1 | < 0.1 V / > 4.9 V |
| ET-36 | 49.0k/1.00k (×0.02) + AMC1311B | < 30 V (`batt.broken_below_v`, live zero) or < −0.02 V (AMC1311B supply lost) WireBroken, saturated Short |
| TT-38/39 NTC | 10 k pull-up to +5V_REF, 4:1 divider (40 k load ∥ NTC) | Beta model; R ≥ 0.95 × load → WireBroken |
| ZT-40 pot | 0.5 V = −10°, 4.5 V = +10° | < 0.1 V / > 4.9 V |
| LP-06 point level | 1N4148 at 100 µA | wet at ≥ 0.80 V; saturated WireBroken, < 0.2 V Short |
| AD7606 | IEPE / ADXL1001, 20 kSPS | rms over 50 ms; ADXL DC 0.5–4.5 V; peak ≥ 4.95 V Short |
| ADS1220 | bridge, gain 128 | level % from empty/full mV/V (equal → NotFitted); kN = (mV/V − zero) × 2.4517 |
| TT-37 NTC (Teensy) | 10 k pull-up to 3.3 V | q ≥ 0.98 WireBroken, ≤ 0.02 Short |

### 3.7 A20 outputs (sheet IO_OUT, our design)

U1 TCA9555 0x20 → U2/U3 74HCT541 buffers (+5V) (/OE = NOT DO_EN_HW through U4 74LVC1G04, 10 k pull-up on /OE) → **16 ×
BTT6050-1ERA** (PROFET+ 24 V, single channel, own IS pin, DEN tied high via
10 k). 10 k pull-down on every IN. IS per channel: 1.2 kΩ 0.1 % to 0 V,
BZT52C5V6 (SOD-123, 370–500 mW; alt. MMSZ5232B) to 0 V (fault current 6–40 mA
would give 7–48 V; the zener then takes ~0.20 W, too close to SOT-23’s
250 mW), 10 kΩ series,
BAT54S to +3V3 / 0 V, 100 nF → 2 × ADS7828 (Vref 2.5 V). 680 Ω bleeder on
A20 +3V3 (the LDO cannot sink the ≤ 3.7 mA the clamps push in).
k_ILIS 1500 typ → `io.is_amps_per_volt` 1.25 A/V (±50 % spread near 50 mA).
Output map: OUT0 V10 LOX main, OUT1 V15 fuel main, OUT2 V8, OUT3 V13,
OUT4 V11, OUT5 V1, OUT6 V4 (vent, energised = closed), OUT7 V6 (vent),
OUT8 E1 igniter, OUT9 K1, OUT10 K2, OUT11 KP1, OUT12 KP2, OUT13 HL1 beacon,
OUT14 HA1 siren, OUT15 spare.

### 3.8 A21 inputs

TCA9555 0x21 behind 24 V optos: IN0 ZSO-10, IN1 ZSC-10, IN2 ZSO-15,
IN3 ZSC-15, IN4 K1 aux, IN5 K2 aux, IN6 SAFE chain, IN7 ARM key,
IN8 VALVES switch, IN9 IGNITER switch. IN10 WDT_OK: 3.3 V logic from U9 (no
opto), 10 k pull-down, so a cut wire reads as a tripped watchdog.

### 3.9 Rev B.1 corrections (software review, 10 Dec 2026)

Rev B (electronics team) → Rev B.1 (our review):
1. ZT-40-1/-2 (TVC feedback) were missing → added on AFE-S3 CH7 / AFE-S5 CH7.
2. DRDY_S2: AFE-S2 DRDY to pin 38 as backup (one dead board does not stop the ADCs).
3. U3 powered from 3.3 V; all logic 3.3 V (Teensy not 5 V tolerant).
4. Power-on states: pull-ups on CS_EN_T/CS_EN_S, pull-downs on DO_EN, CONVST, RST, servo PWM.
5. A20/A21 parts chosen (TCA9555, 74HCT541, ADS7828, ISO1212).
6. **+5V_REF read-back through 5:1, not 4:1** (4:1 gave 1.25 V > ±1.2 V ADC range).
7. **16 × BTT6050-1ERA instead of 8 × BTT6030-2ERA** (the dual part shares one IS pin and needs DSEL multiplexing).
8. ET-36 49.0k/1.00k + AMC1311B; TT-37 NTC isolated; LT-06B → LP-06-25/50/75/100; 4-20 mA PTC + BAV99 protection.
9. PT-28 must be the absolute Keller PAA-21Y; PT-11/PT-18 should be ordered absolute (NPSH) or a barometric sensor added.

Rev B.1 → **Rev B.2** (review of B.1 by a second assistant, 10 Dec 2026):
1. Watchdog: TPS3431 + CWD 100 pF C0G = **57–69 ms** (10 ms is impossible with
   this part; ELEC-002 §6.6 to be changed). SET1 = DO_EN. **U9 latch**
   (74LVC1G74 + 74LVC1G08) after WDO, **S2 WDT RESET**, WDT_OK → A21 IN10.
2. A20 IS: 5V6 zener, 10 kΩ + BAT54S clamp, 680 Ω bleeder; k_ILIS 1500
   (the earlier 2240 was not from the datasheet).
3. ERC hygiene: -15V_A, MON_5V, MON_24V, SPI0_MOSI were labels on one pin
   only → no-connect flags. Every other spare pin already had one.
4. KiCad 7's *annotation errors* warning comes from 9 sensor-tag references
   ending in a letter (PT-28D, IT-36-1A/1B/2A/2B, ET-36-1A/1B/2A/2B). Kept on
   purpose (refs = sensor list tags). KiCad 9 ERC (`kicad-cli sch erc
   --severity-all`, 10 Dec): 0 errors; its 16 warnings (local and global
   labels with the same name on sheet PCU) are fixed: those labels are global
   now, connectivity unchanged (netlist compared).

Rev B.2 → **Rev B.3** (review of HEL1-ELEC-002 Rev C.1, 10 Dec 2026):
1. **IEPE bias read-back.** The IEPE output of A18 is AC-coupled, so a cut or
   shorted PT-28D / VT-33 cable read 0 g rms / 0 bar dynamic and looked
   healthy. R70 / R71 (470 kΩ / 100 kΩ 1 % + 100 nF, ~1/6) take the DC bias
   at the A18 terminal (nets W17-PT-28D, W17-VT-33) to the spare AD7606
   inputs **V7 / V8 (D.6 / D.7)**. With the AD7606's ~1 MΩ input the ratio is
   ~0.162 (24 V → 3.9 V, inside ±5 V); the real ratio is measured on the bench
   (`dyn.iepe_bias_divider`). Load on the 4 mA source < 20 µA; RC ≈ 7.6 ms.
2. Thresholds (PLACEHOLDER until the sponsor's datasheets): bias < 3 V =
   short, > 20 V = open (24 V compliance: an open input reads ~22–23 V).
   Typical bias 8–12 V. The AD7606 has no spare input any more (8/8).

Rev B.3 → **Rev B.4** (review of v0.9.4, 11 Dec 2026):
1. **FAST_CONVST pin 30 → 28, CS_A0 pin 28 → 30.** Pins 30, 31 and 32 have
   no PWM on the Teensy 4.1 (`pwm_pin_info[]` in the Teensy core is empty
   there), so `analogWrite(30, …)` did nothing: the AD7606 would never have
   converted and every D channel (VT-33 abort included) would have stayed
   stale. Pin 28 is FlexPWM3_1_B. Pin 29 (CS_A1) shares FlexPWM3 submodule 1:
   keep it a plain GPIO. `pins.h` now has a `static_assert` that CONVST is
   on a PWM pin.
2. **A20 /OE inverted.** The 74HC541 /OE is active low; with DO_EN_HW wired
   straight to it the outputs would have been off in normal work and live
   after a watchdog trip. Now /OE = NOT DO_EN_HW through U4 74LVC1G04, with a
   10 k pull-up on /OE (U4 missing or open = buffers Hi-Z = all off).
3. "PROPOSED" pin notes and `*` marks removed: the pin map is final
   (HEL1-ELEC-002 Rev C.4 §6.3).
4. **ERC on Rev B.4:** KiCad 10.0.8, `kicad-cli sch erc --severity-all`,
   11 Dec: **0 errors, 0 warnings** on all 11 sheets. Reports:
   `hardware/wiring/erc/erc_B4.json` and `.rpt`. KiCad skips four checks by
   default; the one that matters here (a global label used only once) was
   checked by script: all 129 global label names appear at least twice.
   Limit: every pin in `helios.kicad_sym` is *passive*, so ERC checks
   connectivity only (unconnected pins, dangling wires and labels, net name
   clashes), not drivers (output against output, undriven input). The pin
   map is guarded by the netlist compare and the `pins.h` checks instead.

Rev B.4 → **Rev B.5** (wiring checked against the code, 15 Dec 2026; no pin
or channel changes):
1. **TT-37 pack NTC returns.** The four NTC returns went to a global label
   `NTC_AGND` that no board carried: the divider was open, A0..A3 would read
   3.3 V, all four abort channels Broken wire, no pack temperature. Now A5
   AGND (pin 45), next to the 10 k pull-ups. ERC could not see it (the net
   had four pins, all of them sensors).
2. **U2 bus side from PS4** (B0505S class, isolated 5 V → 5 V, 1 W, on A5)
   instead of ESC 1's CAN_5V: either ESC answers alone; A1/A2 CAN_5V not
   connected (ELEC-002 §11 item 17).
3. **10 k pull-up on DIO_INT** (A21 TCA9555 INT is open drain; item 18).
4. Bigger text (pin names, values, notes, titles); a few pin names shortened.
5. **`tools/ci/wiring_check.py`** (CI): reads the committed netlist and
   checks every Teensy pin of `pins.h`, every DAQ slot of `channels.cpp`
   (through U5/U6 and A18), the A20/A21 maps of `io.cpp`, and structure
   (no 1-pin nets, no nets of field devices only, one source per net), plus
   the netlist's sha256 against the sheets. B.5: 1351 checks, 0 failed; the
   B.4 netlist fails on exactly NTC_AGND. `--update` re-exports,
   `--selftest` runs 10 mutations. ERC (KiCad 10.0.9): 0 / 0,
   `hardware/wiring/erc/erc_B5.*`.

Firmware found in the same review (code against the chips' datasheets):
AD7606 SPI mode 3 → **2** (the part shifts on the SCLK rising edge; mode 3
sampled on that edge), and **ADS1220 waits 60 µs after RESET** (it ignores
commands for 50 µs + 32 t(CLK); the WREG right after RESET could be lost and
every 1 s retry would repeat it). Test: the fake ADS1220 drops commands in
that window; the test fails on the old code.

---

## 4. Software state (v0.10.1)

### 4.1 Firmware architecture

- `main.cpp` loop at 1 kHz: `sensorsPoll` → link poll → SD → `sensorsRead` →
  `actuatorsFill` → `actuatorsHealth` (→ telemetry and
  `Sequencer::setOutputStageOk`) → `linkTick` (sequencer step, telemetry,
  logging) → `actuatorsApply` → `watchdogKick` (only at the end of a full tick).
- **ADC reading (`drivers/adc_scheduler.*`):** all ADS131M08 at OSR 1024
  (4 kSPS, CLOCK 0xFF0E). A DRDY edge (either line) starts one DMA burst over
  all five boards; edges within 125 µs = same conversion; no DRDY for 2 ms →
  `service()` polls a burst every 250 µs. Slow chips use `SharedSpiDevice`
  (`lockBus/unlockBus`) between bursts. Ring of 1024 frames.
- **AD7606** (`drivers/ad7606.*`) on SPI0, mode 2 (since 15 Dec; was 3), 15 MHz
  (bench check: values ×2 or sign-flipped mean a lost bit). **ADS1220** (`drivers/ads1220.*`): Reg0
  0x0E, Reg1 0x04, Reg2 0xD0, Reg3 0x00, re-checks Reg0 on every read.
- **`drivers/sensor_frontend.*`**: sources None/Adc/Rtd/Tc/Lc/Dyn, all
  conditioning kinds above, stale after 20 ms (ADC, AD7606) / 500 ms (slow),
  chip retry every 1 s.
- **`drivers/io_stage.*`**: `OutputStage` (A20) and `InputStage` (A21).
  Begin: DO_EN low, all off, configure, read back, then DO_EN high. Writes on
  change, read-back every 50 ms, one current channel every 2 ms. **3 I2C
  errors in a row (or a read-back mismatch) → lost → DO_EN low,
  `act::OutputsLost`**; retry every 100 ms. Open load = on ≥ 200 ms and
  < 20 mA; fault = IS ≥ 2.4 V (reports only). A21 lost → all inputs read 0.
- **`drivers/lpi2c_master.*`**: the A20/A21 I2C transfers on the LPI2C1
  registers (Wire only sets the bus up): 0.3 ms for a free bus, 1.5 ms per
  transfer, then a master reset and 9 SCL pulses + STOP. Wire could block
  66 ms per transfer, past the 57 ms watchdog. `i2c:` line in the SD log
  every 10 s with errors. Bench step 8 (SDA shorted) not done yet.
- **`drivers/can_hub.*`**: one CAN1 bus shared by both `VescDriver`s (each
  port has a 64-frame queue; every frame copied to both).
- **Sequencer:** `setOutputStageOk(false)` aborts with
  **`AbortReason::OutputStageLost`** (hot abort in START/MAINSTAGE → controlled
  shutdown), takes a closed contactor for dropped out (pump released, K1/K2
  not asked for again before SAFE) and refuses ARM (Interlock) until A20
  answers again. `setInputStageOk(false)` (A21 lost): inputs unknown, not
  open: contactors stay driven, pumps ramp down; a cut seen before stays.

### 4.2 Main behaviours to keep

- No valid limits file on SD → ARM refused (console says why).
- A go/no-go check red in TERMINAL aborts after `count.check_hold_ms`
  (50 ms); at spark-on (T−1.5 s) every check must be green, no grace.
- A speed sensor reading 0 for 100 ms while its partner turns is dropped
  (Stale) and the burn goes on with the partner (D5); trusted again in SAFE.
- The link has no authentication: one closed point-to-point fiber, one
  console ([PROTOCOL.md](PROTOCOL.md#security-model)).
- Abort limits checked at 1 kHz with time filters (hold times in ms of PCU
  time, not loop passes); most numbers are
  **PLACEHOLDER** (see the Abort limits tab, `common/src/redlines.cpp`).
- Actuator health bits are **reports**, except `OutputsLost` / `WdtLatched`
  (abort) and the four VESC bits:
  A VESC fault code, or a VESC offline on CAN, blocks FIRE and aborts from
  TERMINAL on (protocol v10). A fault code that is not known (255: no answer
  to the poll) blocks FIRE but does not stop a burn.
  A new abort limit needs team sign-off.
- A tank above its high limit in a burn or in SHUTDOWN: He V1 closes at once,
  the vents open once the mains are closed (also through PURGE). The same when
  PT-04 or both PT-07 are lost there (21 Dec).
- Nothing may wait for the SD card (sync, close, new file) unless the state is
  SAFE or SAFING **and** every output but the beacon is off (`sdMayWait()`,
  `sd_policy.h`; the watchdog is 57 ms). A new log file only in SAFE. The
  `timing:` line in the log every 10 s shows how close the loop comes.
- Pressure reference per transmitter (`range.TAG.reference`): **PT-28
  absolute** by default, others gauge; the PCU converts with `ambient.bar_a`.
- Only TT-37-1..4 limits can be bypassed (`redline.TT-37-N.bypass = 1`).
- A contactor's aux contact is watched from the pre-charge until SAFING:
  open for `precharge.contactor_confirm_ms` → abort, contactor no longer driven,
  unless IT-36 shows ≥ 20 A (then only the aux circuit failed, e.g. fuse F6:
  pumps ramp down first, contactors open in SAFING). An aux contact closed
  without a command → `flag::ContactorStuck`, ARM refused.
- The console's link (socket, heartbeat) has its own thread (`gui/Link`): a slow
  disk or repaint does not stop the heartbeat; a window that hangs for 1 s does.
- Pulse speeds: edges < 200 µs apart dropped, median of the last 5 periods of
  the current run, no speed before 4 edges, a new run after 200 ms without an
  edge (noise on a stopped pump cannot trip the overspeed limit); dynamic RMS
  slides in 10 ms steps over 50 ms.
- A command datagram repeated by the network is answered, not run again
  (ABORT always runs).
- **PCU simulator** `helios1-pcu-sim` (`tools/pcu-sim/`, docs/PCU_SIM.md):
  PC tool only, the PCU's code + the test stand model, 127.0.0.1. Never put
  simulator code in the console or the firmware (v0.9.0 decision).

### 4.3 Version history (short)

- v0.7.0: one settings file for everything; pumps 26 krpm.
- v0.8.0: sensor list Rev A, 78 channels, voting, IT-36 300 A/300 ms in
  START, gauge/absolute, FT-14 calculated. **Merged but never released;
  shipped inside v0.9.0.**
- **v0.9.0 (10 Dec 2026):** schematic Rev B.1 fixed and added; pin map =
  schematic; SPI1 DMA burst reading; AD7606 + ADS1220 drivers; A20/A21 on
  I2C with current read-back and the output-stage abort; both VESCs on CAN1;
  PT-28 absolute; simulator program removed (console has no SIM box, default
  PCU address 10.10.0.10); `helios1-logdecode --write-limits`; protocol v7;
  183 tests. Details: `CHANGELOG.md`.
- **v0.9.1:** wiring Rev B.2 (watchdog latch U9 + S2, A20 IS clamp, ERC
  hygiene); input 10 WDT_OK, `act::WdtLatched` aborts; `io.is_amps_per_volt`
  1.25; protocol v8; 188 tests.
- **v0.9.2:** schematic only: KiCad 9 ERC 0 violations (PCU sheet labels
  global); firmware and console as v0.9.1.
- **v0.9.3:** HEL1-ELEC-002 Rev C.1 (EN + AZ, md / docx / pdf) in
  `docs/electronics/`, built by `tools/docgen/build_docs.sh`; bench
  `wdt` / `wdt trip` (ELEC-002 §7.5 step 7); ET-36 live zero
  (`batt.broken_below_v` 30 V: below = broken wire / pack unplugged / fuse
  blown); 191 tests.
- **v0.9.4:** wiring Rev B.3 IEPE bias read-back: PT-28D / VT-33 bias on
  AD7606 D.6 / D.7 → *Short* (< 3 V) / *Broken wire* (> 20 V), keys
  `dyn.iepe_bias_divider`, `dyn.iepe_short_below_v`, `dyn.iepe_open_above_v`
  (thresholds PLACEHOLDER, divider measured on the bench); bench `status`
  shows the bias; console bus text "VESC 2 · CAN1" (was CAN2); 192 tests.
- **v0.9.5:** wiring Rev B.4: FAST_CONVST pin 30 → 28 (pin 30 has no PWM:
  the AD7606 never converted), CS_A0 → 30; `pins.h` static_asserts the
  CONVST pin is a PWM pin and a test checks every pin is used once; A20 /OE
  through an inverter; PT-28D / VT-33 names give the peak full scale;
  stale comments (CAN2, 4:1, ET-36, Rev B.2); 193 tests.
- **v0.9.6:** outside review (other AI, `docs/REVIEW_REQUEST_AZ.md`): K1/K2
  aux watched until SAFING (`ContactorFailed`, contactor no longer driven);
  dynamic RMS slides in 10 ms steps; pulse speed = median of 5 periods;
  repeated command datagram answered, not run again (ABORT always runs);
  open-load only on live outputs; pressure limits hidden by `ambient.bar_a`
  refused; MAX31856 negative rounding; KiCad 10 ERC on B.4 = 0; 200 tests.
- **v0.9.7:** PCU simulator `helios1-pcu-sim` (also in the Windows zip);
  pulse inputs drop edges < 200 µs apart, start a new run after 200 ms and
  give no speed before 4 edges; console shows VESC 1 / 2 for the CAN
  channels; README for outside readers (docs/OPEN_ITEMS.md,
  docs/CONSOLE.md); HEL1-ELEC-002 Rev C.4; 201 tests.
- **v0.9.8:** third outside look: six abort reasons that no test made
  happen now have tests (`Operator`, `ArmKeyOff`, `ValvesSwitchOff`,
  `IgniterSwitchOff`, `FireCheckFailed`, `ChilldownTimeout`); CI job with
  ASan + UBSan, JUnit results kept; `docs/TESTS.md` and
  `tools/docgen/test_map.py --check` (an abort reason without a test fails
  CI); OPEN_ITEMS status per item; sensor list Rev A in `docs/sensors/`;
  schematic pin-map notes say Rev C.4; 208 tests. No change to firmware
  behaviour, protocol, log format or settings keys.
- **v0.9.9:** fourth outside look. SD card log rule (gap G3, protocol v9):
  no ARM without the SD log (`AckResult::NoLog`), cold abort `SdLogLost` if
  the log stops in ARMED … TERMINAL, no abort from IGNITION on; console lamp
  and warning. Tests for the START checks at 0.3 s / 1.0 s and for SHUTDOWN /
  PURGE timing (gaps G1, G2). `docs/TRACEABILITY.md` (R-01 … R-24, only G4
  open), `firmware/BENCH_LOG.md`, backup laptop in CONSOLE.md; CI jobs
  `static-analysis` (clang-tidy) and Teensy memory table; test report
  `tools/analysis/helios1_analyze.py` and a scripted simulator run in CI;
  console replay (`--replay LOG.H1L`); PROTOCOL.md version line fixed;
  218 tests. Log format 4, pins, channels and settings keys unchanged.
- **v0.9.10:** HEL1-ELEC-001 / -002 Rev A archived in
  `docs/electronics/original/` with a status note per section (gap G4);
  nine differences from Rev A recorded (D1–D9). Electronics decisions:
  a VESC fault code blocks FIRE and aborts from TERMINAL on (protocol v10,
  `AbortReason::VescFault`, `check::VescOk`); a tank above its limit in a
  burn or in SHUTDOWN closes He V1 at once and vents once the mains are
  closed; D4, D5 kept. 223 tests. Log format 4, pins, channels and settings
  keys unchanged.
- **v0.9.11:** fixes from a full check: a VESC offline on CAN blocks FIRE
  and aborts like a fault code (protocol v10 unchanged); abort hold times
  count milliseconds, not loop passes; a new SD log file only in SAFE, and a
  `timing:` line every 10 s; `start.pc_check2_ms` at most 1000; new key
  `stop.contactor_open_ms`. 226 tests. Log format 4, pins and channels
  unchanged.
- **v0.9.12:** console only: numbers redrawn 5 times a second, each the mean
  of the healthy readings since the last redraw, with digits per sensor and
  a dead band of one display step; plot legends show the same number; the
  plot lines, limit colours, abort detection and recording stay raw.
  Simulator: a stopped pump reads 0 krpm. Firmware, protocol v10, log
  format 4 and settings keys as in v0.9.11.
- **v0.9.13:** a go/no-go check red in TERMINAL aborts after
  `count.check_hold_ms` (new key, 50 ms), and every check must be green at
  spark-on; the settings file is refused when `start.ramp_end_ms` is later
  than `start.pc_check2_ms`; SAFING stops an unfinished pre-charge. 230
  tests. Protocol v10, log format 4, pins and channels unchanged.
- **v0.9.14 (outside review):** tank limit also in PURGE (vents open);
  start checks say *no healthy sensor* when every chamber sensor failed; a
  dead speed sensor (0 krpm while its partner turns) is dropped; event queue
  128; hex refused in the settings file; fuzz tests and a libFuzzer CI job
  (found and fixed a stack write for the key `redline.states`); console
  shows PCU HEARS NO HEARTBEAT; link security model in PROTOCOL.md. 241
  tests. Protocol v10, log format 4, settings keys unchanged.
- **v0.9.15:** T0 kept unsigned; T−/T+ right across the `millis()` wraps
  (2^31 ms overflowed a signed int before); team decision on a dead speed
  sensor recorded (D5); fuzz job in the CI docs. 242 tests. Protocol v10,
  log format 4, settings keys unchanged.
- **v0.9.16:** valves opened by hand in SAFE close on ABORT, on a lost link
  and after 60 s (event ManualOff, code 14), and ON is refused without the
  heartbeat; every console confirm needs a second click 0.5 … 3 s after the
  first; the console records every packet (50 Hz, SAFE included) with fsync
  each second, a full disk reported and retried, the monotonic clock, never
  overwriting a file; Recording tab; ADC DRDY race fixed; Arduino macro
  check (`tests/arduino_macros.cpp`). 257 tests. Protocol v10, log format 4,
  settings keys unchanged.
- **v0.9.17:** log viewer `helios1-viewer` (summary, every problem found,
  plots, limits, compare, HTML report, `--check`); four wrong viewer reports
  fixed after the AI army full-check; console recording on a disk already
  full; recorder and viewer tests under ASan + UBSan. PCU unchanged. 273
  tests. Protocol v10, log format 4, settings keys unchanged.
- **v0.9.18:** viewer plots no longer freeze (cached picture, 1 px pens:
  0.40 s → 16 ms per redraw); TVC command unit equals ZT-40 so both share a
  lane; named lines, axis titles and a cursor readout; X–Y plots; Save report
  writes a PDF with every plot (`--report`, checked in CI); dark look. PCU
  unchanged. 274 tests. Protocol v10, log format 4, settings keys unchanged.
- **v0.9.19:** viewer: a value swinging around an abort limit is one
  problem (not a "came close" and a "crossed" row per swing); limits are
  checked in the state the PCU checked them in, so the sample that trips an
  abort counts (no more "99 ms ... no abort from this" for the abort);
  legends, marker labels and y = x no longer drawn over data. PCU
  unchanged. 276 tests. Protocol v10, log format 4, settings keys unchanged.
- **v0.9.20:** viewer plots show the PCU state behind the lines again (the
  lane background had been painted over the state bands since v0.9.18);
  found by the AI army full-check, test renders a plot offscreen. PCU
  unchanged. 277 tests. Protocol v10, log format 4, settings keys unchanged.
- **v0.9.21:** CI checks the log viewer against the analysis script on four
  simulator runs (`helios1-viewer --json`, `tools/ci/viewer_crosscheck.py`;
  new runs: LT-06 LOX level abort, ST-12 overspeed abort, via simulator
  `--fault`). It found the analysis judging each sample in its own state, not
  the previous one as the PCU does; fixed. Plot limit labels stay inside
  their lane; verdict "1 more abort". PCU unchanged. 277 tests. Protocol v10,
  log format 4, settings keys unchanged.
- **v0.9.23:** wiring Rev B.5 (NTC returns on A5 AGND, U2 bus side from PS4,
  DIO_INT pull-up; CI checks the netlist against the code,
  `tools/ci/wiring_check.py`); firmware: AD7606 read in SPI mode 2, ADS1220
  waits 60 µs after RESET (the fake chip drops early commands, test fails
  without the wait); HEL1-ELEC-002 Rev C.5; PS4 in the sensor list. 278 tests.
  Protocol v10, log format 4, settings keys unchanged. (v0.9.22 is the same
  code released without the version bump: it calls itself 0.9.21.)
- **v0.9.24:** board schematics for every custom board, part by part
  (`hardware/boards/`, `tools/boards/boards.py --check` in CI; A20 output
  pull-downs, 74HCT541, PS4 B0509S + LP2985-50, A21 WDT_OK on the logic cable,
  A5 pull-ups and SPI source resistors, AFE short protection); eight timing
  fixes from the hydrogen full-checks (sequencer: two transitions on one tick,
  fuel main lag before PURGE; VESC STATUS 4/5 time-outs; ADC scheduler
  35.8-minute stall and double burst; pulse input clock wraps; open-load bit);
  whole runs also across the `millis()` / `micros()` wraps
  (`tests/plant/time_shift.h`) and `tools/ci/time_lint.py` in CI, which found
  the Link record start and the +5V_REF "0 = never" stamp. 295 tests.
  Protocol v10, log format 4, settings keys unchanged.
- **v0.10.0** (new numbering: the middle number = not compatible with older
  versions): protocol v12. One console per test (the console that ARMED owns
  it until SAFING, others get *not owner*, their ABORT runs); replay guard
  (command token, *stale token*); a pump whose battery is cut is released, not
  braked; I2C on our own LPI2C driver with a time budget (a dead bus no longer
  trips the watchdog); the console says when the PCU restarted, the PCU logs
  why; the log decoder opens Azerbaijani paths on Windows. 310 tests.
  Protocol v12, log format 4, settings keys unchanged.
- **v0.10.1** (works with v0.10.0 consoles, but flash the PCU too): A21 lost =
  pumps ramp down, contactors stay driven; a cut seen once stays seen; full
  check of 21 Dec: fuse F6 lost = pumps ramp down before K1/K2 open, PT-04 /
  PT-07 lost in a burn = V1 closed and vents open, a welded contactor is seen,
  a stopped ADC clock (Y1) reads *No data*, the SD logger waits only with every
  output off, the console's link has its own thread and ignores the laptop's
  proxy; AFE boards A11, A12, A13, A16, A17 Rev A.2 (do not build A.1).
  The small findings too: a lost DMA interrupt no longer hangs the loop, the
  vote uses the sensor range of the limits file, `eth:` / `can:` / `adc:` log lines.
  371 tests. Protocol v12, log format 4, settings keys unchanged.

### 4.4 Build and test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release   # -DHELIOS_BUILD_GUI=OFF without Qt
cmake --build build && ctest --test-dir build --output-on-failure
cd firmware && pio run -e teensy41 && pio run -e bench     # Teensy builds (CI does these too)
./build/helios1-logdecode --write-limits config/helios1-limits.txt   # after changing built-in values (a test checks it)
```

CI (`.github/workflows/`): `build.yml` (Linux + Qt, no-Qt build, ASan +
UBSan build, clang-tidy 18 (`.clang-tidy`, pinned), libFuzzer on the link,
limits and SD log decoders (`tests/fuzz/`, 60 s each), both PlatformIO envs with the
Teensy memory table (`tools/ci/teensy_memory.py`, fails under 32 KB of
stack room), `tools/docgen/test_map.py --check`: abort reasons, test count,
version, protocol and log format numbers in the docs; `tools/ci/sim_toolchain.sh`:
four scripted simulator tests through decoder and report, and the viewer's
numbers checked against the report's: `tools/ci/viewer_crosscheck.py`),
`windows.yml` (MSVC, tests, zip; attaches the zip on a `v*` tag). What each
test program covers, every abort reason with its tests, and what the tests
cannot show: [TESTS.md](TESTS.md). A new abort reason needs a test that
checks it, or CI fails.

New settings keys go in the key table in `common/src/limits.cpp`
(`kLimitsMaxKeys` = 128 in `protocol.h`); document them in `docs/LIMITS.md` and
regenerate the example file.

---

## 5. Open items before a hot fire

(For readers outside the team the same list is in `docs/OPEN_ITEMS.md`,
linked from the README; keep both in step.)

1. Many abort limits are **PLACEHOLDER** (tank MEOP, NPSH, pump speed, level, vibration, wall temps).
2. Pump over/underspeed 30/22 krpm and clamp 28 krpm: pump team to confirm.
3. A 10 s burn does not fit the 6.6 L tanks (LOX level abort ~7.5 s into mainstage).
4. Pump outlet pressures at 26 krpm (LOX ~27, fuel ~32 bar) to be confirmed; 30 % less rise → every burn aborts on Pc.
5. **Hardware not built and firmware never run on a real Teensy.** First power-on with the bench firmware (`firmware/BENCH.md`), bus by bus. Bench checks: AD7606 SPI mode, CONVST 20 kHz, +5V_REF = 5.00 V ± 5 %.
6. Placeholder calibration in the settings file: pulse scaling, FT-21 K factors, servo centres/direction, VESC pole pairs, TVC hold angle (5°).
7. ADS131M08: need 5 + spare. The *out of stock until June 2027* note was not
   checked; DigiKey US had the TQFP in stock on 10 Dec. Plan B ADS131M04.
8. TT-37 NTC part (10 k, β 3950 assumed).
9. Nominal bands are placeholders; 4-20 mA ranges must match fitted parts.
10. IT-36 300 A / 300 ms in START: EL to confirm.
11. Gauge/absolute for every transmitter except PT-28: check datasheets; `ambient.bar_a` = 1.013 until a barometer exists.
12. **Calibrate on the stand:** LT-06/LT-09 empty/full mV/V (until then they read *not fitted* and FIRE's *sensors OK* stays red), WT-34 zero, Hall zeros, ZT-40 end voltages, A20 `io.is_amps_per_volt` (k_ILIS / 1.2 kΩ).
13. A20/A21 are our own design: build and verify against the schematic.
14. Owed by other teams: valve types/coil power (S3), spark-unit interface and igniter confirmation method (Deputy CE), motor/ESC/pump curve (pump team), TVC (S1).
15. **VT-33 crest factor:** AD7606 full scale is 500 g pk; broadband vibration (crest factor 3–5) clips at 100–165 g rms, near the 150 g rms redline (clipped = Short = abort). Check with the injector team.
16. **Pc check at T+1.0 s vs the MAINSTAGE floor (P1/P2):** `start.pc_check2_bar` is 16 bar(a) (ELEC-001), the PT-28 floor 18.2 bar(a) with 20 ms. Between 16 and 18.2 the stand enters MAINSTAGE and must cross 18.2 within the 20 ms hold. In the stand model Pc is still rising at T+1.0 s (19.3 nominal; 18.1 with the fuel pump at 24 krpm, past 18.2 about 15 ms later), so the hold works as a short grace: raising the check to 18.2 aborted that burn (tried, tests failed). Kept; P1/P2 to confirm the Pc rise time (Rev C.4 §11 item 16).
17. **CAN bus side power (EL):** U2's bus side takes its 5 V from VESC 1 only (A2 CAN_5V not connected), and both VESCs' CAN grounds are their B- (the two motor strings share a reference through CAN_GND; no current flows, there is no second path). With channel 1 down (LK1 pulled, FU1 blown) VESC 2 has no CAN either. Option: feed U2's bus side from an isolated DC-DC on the PCU, or one isolated transceiver per VESC (CAN1 + CAN2; CAN2 is reserved for the S1 team today), which also keeps the two motor strings apart.
18. **Small hardware items (EL):** external 4.7–10 k pull-up on DIO_INT on A5 (today the Teensy's internal one; A21 is also polled every 10 ms); if the remote WDT RESET over W13 core 7 is built, add a series resistor and an RC filter at U9 /PRE; OUT15 is on 24V_AUX (not cut by the E-stop): no valve on it. ELEC-002 §6.5 should also name A21's supply: 24V_AUX (pin 5) and +5V (pin 4) per the wiring netlist, not behind the E-stop; the A21-lost handling in the sequencer rests on it.
19. **Differences from Rev A (D1–D9, team decision):** reading HEL1-ELEC-001 / -002 Rev A against the code found nine places where the code differs from a section still in force: no pump outlet limit (D1), VESC fault only a warning (D2), no motor temperature (D3), no thrust limit (D4), sensor vote instead of abort (D5), tank overpressure vents only after SHUTDOWN and PURGE (D6), no purge valve (D7), ignition confirmed by spark-unit current (D8), SD log at 1 kHz instead of every raw sample (D9). Table in `docs/TRACEABILITY.md`, OPEN_ITEMS 17–21. EL decided D2, D4, D5, D6 on 11 Dec (D2 and D6 are in the code, protocol v10); on 12 Dec the team extended D5 to a dead speed sensor (dropped, no abort, v0.9.14); D1, D3, D7, D8, D9 wait on the team.
20. **E-stop under load (EL, pump team):** the E-stop opens K1/K2 with the pumps at up to 300 A. LEV200 breaks 2000 A once at 320 V DC, so the contactor is fine on paper. The PCU now releases a pump whose battery is cut instead of braking it into the VESC's capacitors (`Sequencer::runState`, two tests). Still open: VESC maximum input voltage and regen current in VESC Tool, a TVS on the VESC bus once the VESC is chosen, and an E-stop at full speed on water with a scope on the VESC bus (OPEN_ITEMS 23).

---

## 6. Where to look

| Question | File |
|---|---|
| Pin numbers | `firmware/src/pins.h`, sheet PCU |
| Channel list, DAQ map, ranges | `common/src/channels.cpp`, `common/include/helios/channels.h` |
| Sensor parts, suppliers, prices, budget | `docs/sensors/` (sensor list Rev A: workbook, `SENSOR_LIST.md`, originals) |
| What the tests cover, abort reason → test | `docs/TESTS.md` (generated part: `tools/docgen/test_map.py`) |
| Safety requirement → source → code → test → bench step, open gap G4 (G1–G3 closed) | `docs/TRACEABILITY.md` (CI checks the test names) |
| Abort limits | `common/src/redlines.cpp`, `docs/SEQUENCE.md` |
| Settings keys and checks | `common/src/limits.cpp`, `docs/LIMITS.md`, `config/helios1-limits.txt` |
| Built-in hardware constants | `common/include/helios/config.h` |
| States, aborts, interlocks | `common/src/sequencer.cpp`, `docs/SEQUENCE.md` |
| Protocol / SD log | `common/src/protocol.cpp`, `docs/PROTOCOL.md`, `docs/SDLOG.md` |
| Sensor reading | `firmware/drivers/sensor_frontend.*`, `adc_scheduler.*`, `firmware/SENSORS.md` |
| Outputs, inputs, VESC, servos | `firmware/drivers/io_stage.*`, `actuators.*`, `can_hub.*`, `firmware/ACTUATORS.md` |
| Teensy glue | `firmware/src/sensors_teensy.cpp`, `actuators_teensy.cpp`, `main.cpp` |
| Schematic | `hardware/wiring/*.kicad_sch`, `hardware/HELIOS1_wiring_schematic_RevB5.pdf` |

Source documents the numbers come from: Sensor list Rev A (11 Dec 2026, `docs/sensors/`),
HEL1-ELEC-002 Rev C.5 (16 Dec 2026, `docs/electronics/`; replaces Rev A §5.2
and §6.2–6.6), HEL1-ELEC-002 Rev A (11 Nov 2026) and HEL1-ELEC-001 Rev A (5 Nov 2026), both
first drafts kept in `docs/electronics/original/` with a status note per section
(ELEC-001 §8–§9 and ELEC-002 §4 are still in force), pump team
(26 krpm, Dec 2026), wiring schematic Rev B.5 (15 Dec 2026; pins and channels as in B.4).
