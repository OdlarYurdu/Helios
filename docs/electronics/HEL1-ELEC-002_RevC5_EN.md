# HELIOS 1 — Electronics

**Channel list, pin map, outputs, inputs and watchdog — for wiring schematic Rev B.5**

| | |
|---|---|
| Document | **HEL1-ELEC-002 Rev C.5** (English). Azerbaijani version: HEL1-ELEC-002_RevC5_AZ |
| Date | 16 December 2026 |
| Prepared by | Electronics team (Hacı Aşurov + teammate) |
| Replaces | Rev C.4, C.3 and C.2 (11 Dec 2026), Rev C.1 and Rev C (10 Dec 2026). Like Rev C, it replaces §5.2 and §6.2–6.6 of Rev A (11 Nov 2026) and adds step 7 to §7.5. All other sections of Rev A stay, with the notes in §0.4. |
| Based on | Sensor list Rev A (11 Dec 2026); wiring schematic Rev B.5 (KiCad, 11 sheets, 15 Dec 2026); PCU software v0.9.21 with the two driver fixes of 15 Dec (AD7606 SPI mode, ADS1220 reset wait) |
| Where to find it | GitHub **OdlarYurdu/Helios**, folder `docs/electronics/`: Markdown source, Word and PDF, in English and Azerbaijani. Schematic: `hardware/`. Software: `common/`, `firmware/`, `gui/`. |

> **Why "Rev C.5".** Rev C was reviewed against the schematic and the software on 10 Dec; three things were fixed in Rev C.1. Rev C.2 corrected the live-zero rule and added the IEPE bias read-back. A review of software v0.9.4 then found two hardware errors that the tests could not see: the AD7606 convert signal was on a Teensy pin without PWM, and the A20 output buffers were enabled the wrong way round; Rev C.3 records the fixes of schematic Rev B.4. An outside review of software v0.9.5 followed. Rev C.4 records what software v0.9.6 changed after it (contactors watched for the whole run, faster vibration RMS, filtered pulse inputs) and the new open items (§0.2). Rev C.5 records schematic Rev B.5: on 15 Dec the schematic was checked net by net against the code, which found the pack NTC returns unconnected and closed open items 17 and 18; the same review fixed two sensor drivers (§0.2). Each document has its own letter: the sensor list is Rev A, the wiring schematic Rev B…B.5 and this document Rev C…C.5, so nobody mixes them up. (The team sensor list of 1 Dec was titled Rev B; on 11 Dec it was brought in line with the schematic and renamed Rev A: `docs/sensors/`.)

## 0. Summary

This document says what the electronics of the HELIOS 1 test stand measure, which pin does what, which outputs and inputs exist, and how the hard-wired watchdog works. The pin map, the channel map, the schematic and the PCU software say the same thing. If one of them changes, all of them change together.

### 0.1 What changed since Rev A

| § | Topic | Rev A (11 Nov) | Rev C … C.5 (10–16 Dec) |
|---|---|---|---|
| 5.2 | Channel list | 46 signals from the 39-ID list | 78 channels from Sensor list Rev A: doubled critical sensors, PT-28 + 2 × PT-29 voted 2-of-3, LP-06 point levels, ZT-40 servo feedback |
| 6.2 | Converters | 5 × ADS131M08 (one at 32 kSPS) + 6 × MAX31865 | 5 × ADS131M08 at 4 kSPS + AD7606 at 20 kSPS + 3 × ADS1220 + 7 × MAX31865 + 8 × MAX31856 |
| 6.3 | Pin map | Proposal, 6 spare pins | Final. No free pin left except CAN2 (reserved). Same as `pins.h` and sheet PCU |
| 6.4 | Outputs | 16 outputs, parts not chosen | Same 16 outputs. TCA9555 + 2 × 74HCT541 + 16 × BTT6050-1ERA; current read-back on 2 × ADS7828 with a clamp on every IS pin |
| 6.5 | Inputs | IN0–IN9, 3 pulse inputs | IN0–IN10 (IN10 = WDT_OK), 6 pulse inputs. TCA9555 + ISO1212 + TLV3201 |
| 6.6 | Watchdog | 10 ms | 57–69 ms (TPS3431, CWD 100 pF). New latch U9: the outputs stay off until S2 WDT RESET |
| 7.5 | Checkout | — | New step 7: watchdog trip test |

### 0.2 What changed after Rev C

**Rev C.4 → Rev C.5 (16 Dec 2026)**

The wiring schematic was checked against the code net by net (Rev B.5, 15 Dec): every Teensy pin of `pins.h`, every DAQ slot of `channels.cpp` through the decoders, and the A20 / A21 maps of `io.cpp`. CI now repeats this check on every change (`tools/ci/wiring_check.py`). No pin and no channel moved.

| § | Rev C.4 said | Rev C.5 says | Why |
|---|---|---|---|
| 6.2.1, 6.3 | TT-37 pack NTCs: 10 k pull-ups to 3.3 V on A5 | Same, and the **NTC returns go to A5 AGND (pin 45)**, next to the pull-ups | In Rev B.4 the four returns ended on a label (NTC_AGND) that no board carried. The dividers were open: A0–A3 would read 3.3 V and all four TT-37 abort channels Broken wire. KiCad ERC could not see it (the net had four pins, all sensors) |
| 6.3, 6.3.1 | U2 bus side powered from VESC 1 | U2 bus side from **PS4** on A5 (isolated 1 W: B0509S-1WR3 5 V → 9 V + LP2985-50, 5.0 V for the ISO1050); the VESC CAN_5V pins are not connected | With channel 1 down, VESC 2 had no CAN either (open item 17, closed) |
| 6.3 | DIO_INT (pin 24), A21 interrupt | Plus a **10 k pull-up** to +3V3_PCU on A5 | The TCA9555 INT is open drain (open item 18, closed) |
| 6.2 | AD7606 serial read (the code used SPI mode 3) | **SPI mode 2** (CPOL 1, CPHA 0) | The AD7606 puts each bit out on the SCLK rising edge; mode 3 sampled on that same edge. Bench check stays (§11 item 1) |
| 6.2 | ADS1220 set up after RESET | The driver **waits 60 µs after RESET** before writing the registers | The chip ignores commands for 50 µs + 32 t(CLK). The write could be lost and every 1 s retry repeated it: the load cells might never have come up |
| 1, 11, App. A | Schematic Rev B.4, software v0.9.6 | Schematic Rev B.5, software v0.9.21 + the two driver fixes; items 17, 18 closed; new part PS4 in the sensor list (Electronics sheet) | — |

**Rev C.3 → Rev C.4 (11 Dec 2026)**

An outside review checked software v0.9.5, the schematic and this document. Each finding was checked against the code, the netlist and the datasheets; the real ones are fixed in software v0.9.6. The schematic is unchanged (Rev B.4).

| § | Rev C.3 said | Rev C.4 says | Why |
|---|---|---|---|
| 6.5 | IN4 / IN5 = "contactor K1 / K2 closed", checked once after the pre-charge | The aux contacts are **watched from the pre-charge until SAFING**. Open for 200 ms (`precharge.contactor_confirm_ms`) → abort "contactor failed" (hot abort in START / MAINSTAGE), and that contactor is no longer driven | A contactor that dropped out after the pre-charge was not seen: the pre-charge check stayed green and FIRE was allowed. Driving it again would close it onto an empty ESC bank |
| 6.2.1 | AD7606: rms over 50 ms | rms over 50 ms, **a new value every 10 ms** (5 blocks of 10 ms) | In fixed 50 ms blocks the VT-33 limit (20 ms hold) saw a burst up to 50 ms late |
| 6.5 | Pulse inputs at ~433 Hz | Speed = **median of the last 5 periods** | One noise edge between two real ones gives two short periods; it could have shown as an overspeed |
| 6.4, 6.4.1 | OUT15 spare on 24V_AUX; open load = on but < 20 mA | OUT15 is **not cut by the E-stop: never a valve on it**. Open load is reported only for outputs that can draw current (DO_EN not held, supply switch on) | A purge valve was planned on OUT15. A valve with its VALVES switch off was reported "open" |
| 6.6.1 | TPS3431, SET1 = DO_EN | Same; the part has **no SET0 pin** (8 pins: VDD, CWD, EN, GND, SET1, WDI, WDO, ENOUT) | The review asked for SET0 to be tied low. That pin belongs to the TPS3430 (window watchdog) |
| 1, 11, App. A | Software v0.9.5; sensor list "Rev B" (1 Dec) | Software v0.9.6; **sensor list Rev A** (11 Dec, `docs/sensors/`); open items 4 (filter) and 16–18 | The team list of 1 Dec was brought in line with the schematic and renamed Rev A: one letter per document (sensors A, schematic B, this document C) |

**Rev C.2 → Rev C.3 (11 Dec 2026)**

| § | Rev C.2 said | Rev C.3 says | Why |
|---|---|---|---|
| 6.3 | Pin 30 = FAST_CONVST, pin 28 = CS_A0 | **Pin 28 = FAST_CONVST** (FlexPWM3_1_B), **pin 30 = CS_A0** | Pins 30–32 have no PWM on the Teensy 4.1. `analogWrite(30, …)` did nothing, so the AD7606 would never have converted: VT-33, PT-28D, VT-12/19 and the IEPE bias would all have read "Stale" |
| 6.3 | Pins 0 / 1 = CAN2 TX / RX | Pin 0 = CAN2 **RX** (CRX2), pin 1 = CAN2 **TX** (CTX2) | Teensy 4.1 pinout; the schematic was already right |
| 6.4.1 | U2, U3 74HCT541 "enabled by DO_EN_HW" | **/OE = NOT DO_EN_HW** through U4 74LVC1G04, 10 k pull-up on /OE | The 74HCT541 /OE is active low. Wired straight, the outputs would have been off in normal work and live after a watchdog trip |
| 5.2, 6.2.1 | PT-28D 0 … 69 bar rms, VT-33 0 … 350 g rms | Same ranges; the names now say the AD7606 full scale is a **peak**: 69 bar pk, 500 g pk | The ADC clips on the peak. The rms that fits depends on the crest factor (new open item 14) |
| 1, 11, App. A | Schematic Rev B.3, software v0.9.4 | Schematic Rev B.4, software v0.9.5; open items 13, 14 | v0.9.5 has the pin fix and a build-time check that CONVST is on a PWM pin |

**Rev C.1 → Rev C.2 (11 Dec 2026)**

| § | Rev C.1 said | Rev C.2 says | Why |
|---|---|---|---|
| 0.3 item 10, 6.2.1 | Every analog channel that can stop the test has a live zero | True for 4–20 mA, 0.5–4.5 V, ET-36, ZT-40 and the NTCs. **Not** for VT-33 / PT-28D (now covered by the bias read-back) and IT-36 (open item 12) | An IEPE output is AC-coupled: a cut cable reads 0 g rms, like a quiet sensor. IT-36 reads 0 A at 0 A and also with its supply lost |
| 5.2.1, 6.2, 6.2.1 | AD7606 inputs 7 and 8 spare | **D.6 / D.7 = IEPE bias read-back** of PT-28D / VT-33 through R70 / R71 (schematic Rev B.3). Bias < 3 V = short, > 20 V = broken wire (PLACEHOLDER) | Gives the IEPE channels a real fault check. The AD7606 is now 8/8 |
| 6.2.1 | AD7606 range not stated | AD7606 range **±5 V** (RANGE pin low) | The handover notes said ±10 V; schematic and code use ±5 V |
| 1, 11, App. A | Schematic Rev B.2, software v0.9.3 | Schematic Rev B.3, software v0.9.4; new open items 12, 13 | v0.9.4 has the bias check and the settings `dyn.iepe_*` |

**Rev C → Rev C.1 (10 Dec 2026)**


| § | Rev C said | Rev C.1 says | Why |
|---|---|---|---|
| 6.2.1 | ET-36: below −0.02 V = broken wire | Below **30 V = broken wire, pack unplugged or fuse blown** (live zero). Below −0.02 V = the AMC1311B lost its supply. Setting `batt.broken_below_v` | A broken divider wire reads 0 V, not a negative voltage. In Rev C it looked like a healthy 0 V reading |
| 6.6.1 | Power-on RC on /PRE | Plus: right after power-on, WDT_OK must read high | If U3 holds WDO low longer than the RC at power-up, the latch starts tripped |
| 7.5 | "Stop the kick with the bench firmware", "the console shows…" | Bench command **`wdt trip`**, oscilloscope on DO_EN_HW, pass/fail written out | The bench firmware had no such command and has no console link; 57–69 ms cannot be seen by eye |
| 1, 11 | Software v0.9.2 | Software v0.9.3; new open item 11 | v0.9.3 has `wdt trip` and the ET-36 live zero |

### 0.3 Decisions recorded here

These came out of the schematic reviews of 10–15 December (Rev B → B.1 → B.2 → B.3 → B.4 → B.5), of Rev C and C.1, of software v0.9.4 and of the outside review of v0.9.5. They are now in the schematic and the software.

1. Watchdog time 57–69 ms instead of 10 ms. The TPS3431 cannot go shorter: 100 pF is its smallest CWD. We accept it (reasons in §6.6.2).
2. Watchdog latch U9 (74LVC1G74 + 74LVC1G08) and push-button S2 WDT RESET on the PCU box. After a trip the outputs stay off until S2 or power-off.
3. SET1 = DO_EN: U3 only watches while the firmware has enabled the outputs, so a slow boot never trips it.
4. A20 current-sense clamp on every IS pin: BZT52C5V6 zener (SOD-123), 10 kΩ, BAT54S, 100 nF; 680 Ω bleeder on the A20 3.3 V rail.
5. A20 / A21 parts as in §6.4 / §6.5. BTT6050-1ERA kILIS = 1500, so 1.25 A per volt on the 1.2 kΩ sense resistor.
6. All logic on SPI, I2C and DRDY is 3.3 V (the Teensy 4.1 is not 5 V tolerant).
7. +5V_REF read-back on AFE-S3 input 6 through a 5:1 divider (4:1 gave 1.25 V, above the ±1.2 V ADC range).
8. AFE-S2 DRDY on pin 38 as a backup, so one dead ADC board does not stop the others.
9. Power-on states are set by resistors: pull-ups on CS_EN_S / CS_EN_T; pull-downs on DO_EN, FAST_CONVST, FAST_RST and both servo PWM pins.
10. **Live zero (C.1, corrected in C.2):** an analog channel that can stop the test should never read a healthy 0, so that 0 always means a fault (§6.2.1). This holds for the 4–20 mA and 0.5–4.5 V sensors, ET-36, ZT-40 and the NTCs. Two exceptions: (a) the IEPE sensors VT-33 and PT-28D are AC-coupled; they are checked through their DC bias instead (item 11). (b) IT-36 (HASS 400-S, OUT − REF read differentially) reads 0 A both at 0 A and when its supply is lost. This is **not detected yet** (§11 item 12).
11. **New in C.2:** IEPE bias read-back (schematic Rev B.3). R70 / R71 (470 kΩ / 100 kΩ 1 % + 100 nF) take the DC bias of PT-28D / VT-33 at the A18 terminal to AD7606 inputs 7 / 8 (D.6 / D.7). Bias < 3 V = short, > 20 V = broken wire. Both thresholds are placeholders until the sensor datasheets arrive; the divider ratio is measured on the bench.
12. **New in C.3:** FAST_CONVST on pin 28 (FlexPWM3_1_B), CS_A0 on pin 30. A clock pin must be checked against the Teensy core's PWM table, not only against the pinout drawing: the firmware now refuses to build if CONVST is not on a PWM pin. Pin 29 (CS_A1) shares FlexPWM3 submodule 1 with pin 28 and stays a plain GPIO.
13. **New in C.3:** A20 buffer enable = NOT DO_EN_HW (U4 74LVC1G04) with a 10 k pull-up on /OE. Any fault on this path (DO_EN low, watchdog trip, U4 missing) leaves the buffers off and every output off.
14. **New in C.4:** a contactor must stay closed once its aux contact has confirmed it. From the pre-charge until SAFING, its aux contact open for `precharge.contactor_confirm_ms` (200 ms; shorter chatter from vibration is ignored) aborts the test, and the PCU stops driving that contactor.
15. **New in C.4:** only HL1, HA1 and the spare OUT15 are on 24V_AUX, which the E-stop does not cut. No valve may go on an AUX output. A purge valve needs an output on 24V_VALVE (A20 board and `io.cpp`).
16. **New in C.4 (not changed):** the two motor channels share one reference through CAN_GND: the CAN ground of each VESC is its battery negative. This is how VESCs are wired on a common bus. No current flows through CAN_GND, because the two channels have no second connection. The two strings are floating against signal 0 V, not against each other.

### 0.4 What this document does not change

- §1–§4 (pump power, motor, controller, battery) are not revised here. They still use 55 krpm and the Lehner motor; the pump now runs at 26 krpm, and the motor and controller are the pump team's choice. These sections will be revised when the pump team sends the motor, the controller and the pump curve.
- §5.3–5.5 stay, except where Sensor list Rev A names a different part. Part numbers and prices are in Sensor list Rev A.
- §6.7: the abort limits now live in the settings file `config/helios1-limits.txt`; many are still placeholders. The 62 krpm overspeed of Rev A is now 30 krpm over / 22 krpm under (pump team to confirm).
- §6.6: switches ES1, SW1–SW3 and relays KS1, KA1, KV1, KI1 are unchanged. §7: cables W1–W16 stay; core 7 of W13 is proposed for a remote watchdog reset (§6.6.3).

## 1. Sources

| Source | What we took from it |
|---|---|
| Sensor list Rev A (11 Dec 2026) | Sensor IDs, ranges, parts, which sensors are doubled. It is the latest sensor list and wins over Rev A §5.2. |
| Wiring schematic Rev B.5 (15 Dec 2026). Pins and channels as in Rev B.4; B.5 ties the TT-37 NTC returns to A5 AGND, feeds the U2 bus side from PS4 and adds the DIO_INT pull-up (§0.2). CI checks the netlist against `channels.cpp`, `pins.h` and `io.cpp` (`tools/ci/wiring_check.py`, 1351 checks). | Boards, chips, nets, pin map. 11 sheets. KiCad ERC: 0 errors, 0 warnings on Rev B.5 (KiCad 10.0.9, 15 Dec; report in `hardware/wiring/erc/`). All symbol pins are passive, so ERC checks connectivity only; the pin map is checked by netlist compare (B.4 against B.3: only FAST_CONVST and CS_A0 moved) and by `pins.h`. Opens in KiCad 7/8/9 and imports into EasyEDA Pro. |
| PCU software v0.9.21 (+ the driver fixes of 15 Dec) | `firmware/src/pins.h` (pins), `common/src/channels.cpp` (channel list and DAQ map; the table in §5.2 is generated from it by `tools/docgen/channel_table.py`), `common/include/helios/io.h` (outputs, inputs), `config/helios1-limits.txt` (settings and limits). |
| Datasheets | TI TPS3431 (watchdog time), Infineon BTT6050-1ERA (kILIS), TI ADS131M08, ADI AD7606, TI ADS1220, ADI MAX31865 and MAX31856, TI AMC1311B. |

## 5.2 Channel list (78 channels)

Tags ending in -1 / -2 or A / B are the two units of a doubled sensor. The two units sit on different ADC boards, except the battery set, which is all on AFE-S4.

**Role:** Monitor = logged and shown. Control = used by the sequence. Abort = can stop the test.

**DAQ code:** S1–S5 = ADS131M08 board and input; D = AD7606; L = ADS1220; R = MAX31865; T = MAX31856; HS = pulse input; A = Teensy ADC; CAN1 · ESC = from the VESC; CALC = calculated by the PCU.

<!-- CHANNEL-TABLE:BEGIN EN -->
| Tag | Name | Range | Signal | DAQ | Role |
|---|---|---|---|---|---|
| PT-01 | He bottle pressure | 0 … 400 bar | 4–20 mA | S1.0 | Monitor |
| TT-02 | He bottle temperature | -50 … 150 °C | PT100 | R.0 | Monitor |
| PT-03-1 | Regulator outlet pressure (1) | 0 … 10 bar | 0.5–4.5 V | S1.6 | Control + abort |
| PT-03-2 | Regulator outlet pressure (2) | 0 … 10 bar | 0.5–4.5 V | S2.0 | Control + abort |
| PT-04 | LOX tank pressure | 0 … 10 bar | 4–20 mA | S1.1 | Abort |
| TT-05 | LOX tank temperature | -200 … 50 °C | PT100 | R.1 | Monitor |
| LT-06 | LOX tank level | 0 … 100 % | Load cell | L.0 | Abort |
| LP-06-25 | LOX level 25 % point | dry / wet | Point level | S5.3 | Monitor |
| LP-06-50 | LOX level 50 % point | dry / wet | Point level | S5.4 | Monitor |
| LP-06-75 | LOX level 75 % point | dry / wet | Point level | S5.5 | Monitor |
| LP-06-100 | LOX level 100 % point | dry / wet | Point level | S5.6 | Monitor |
| PT-07-1 | Fuel tank pressure (1) | 0 … 10 bar | 0.5–4.5 V | S1.7 | Abort |
| PT-07-2 | Fuel tank pressure (2) | 0 … 10 bar | 0.5–4.5 V | S2.1 | Abort |
| TT-08 | Fuel tank temperature | -20 … 80 °C | PT100 | R.2 | Monitor |
| LT-09 | Fuel tank level | 0 … 100 % | Load cell | L.1 | Abort |
| TT-10-1 | LOX pump inlet temperature (1) | -200 … 30 °C | PT100 | R.3 | Abort |
| TT-10-2 | LOX pump inlet temperature (2) | -200 … 30 °C | PT100 | R.4 | Abort |
| PT-11 | LOX pump inlet pressure | 0 … 10 bar(a) | 4–20 mA | S1.2 | Abort |
| ST-12-1 | LOX pump speed (1) | 0 … 40 krpm | Pulse | HS0 | Control + abort |
| ST-12-2 | LOX pump speed (2) | 0 … 40 krpm | Pulse | HS3 | Control + abort |
| VT-12-1 | LOX pump vibration (1) | 0 … 70 g rms | ADXL1001 | D.2 | Control + abort |
| VT-12-2 | LOX pump vibration (2) | 0 … 70 g rms | ADXL1001 | D.3 | Control + abort |
| PT-13 | LOX pump outlet pressure | 0 … 60 bar | 4–20 mA | S1.3 | Control + abort |
| FT-14 | LOX flow (from injector dP) | 0 … 1 L/s | Calculated | CALC | Control |
| PT-15 | LOX injector inlet pressure | 0 … 40 bar | 4–20 mA | S1.4 | Monitor |
| TT-16 | LOX injector inlet temperature | -200 … 30 °C | PT100 | R.5 | Monitor |
| TT-17 | Fuel pump inlet temperature | -20 … 80 °C | PT100 | R.6 | Monitor |
| PT-18-1 | Fuel pump inlet pressure (1) | 0 … 10 bar(a) | 0.5–4.5 V | S2.2 | Abort |
| PT-18-2 | Fuel pump inlet pressure (2) | 0 … 10 bar(a) | 0.5–4.5 V | S3.0 | Abort |
| ST-19-1 | Fuel pump speed (1) | 0 … 40 krpm | Pulse | HS1 | Control + abort |
| ST-19-2 | Fuel pump speed (2) | 0 … 40 krpm | Pulse | HS4 | Control + abort |
| VT-19-1 | Fuel pump vibration (1) | 0 … 70 g rms | ADXL1001 | D.4 | Control + abort |
| VT-19-2 | Fuel pump vibration (2) | 0 … 70 g rms | ADXL1001 | D.5 | Control + abort |
| PT-20-1 | Fuel pump outlet pressure (1) | 0 … 60 bar | 0.5–4.5 V | S2.3 | Control + abort |
| PT-20-2 | Fuel pump outlet pressure (2) | 0 … 60 bar | 0.5–4.5 V | S3.1 | Control + abort |
| FT-21-1 | Fuel flow (1) | 0 … 1.67 L/s | Pulse | HS2 | Control |
| FT-21-2 | Fuel flow (2) | 0 … 1.67 L/s | Pulse | HS5 | Control |
| PT-22 | Jacket inlet pressure | 0 … 60 bar | 0.5–4.5 V | S2.5 | Monitor |
| TT-23 | Jacket inlet temperature | 0 … 300 °C | Type K | T.0 | Monitor |
| TT-24 | Jacket middle temperature | 0 … 300 °C | Type K | T.1 | Monitor |
| PT-25 | Jacket outlet pressure | 0 … 40 bar | 0.5–4.5 V | S2.6 | Monitor |
| TT-26-1 | Jacket outlet temperature (1) | 0 … 300 °C | Type K | T.2 | Abort |
| TT-26-2 | Jacket outlet temperature (2) | 0 … 300 °C | Type K | T.3 | Abort |
| PT-27 | Fuel injector manifold pressure | 0 … 40 bar | 0.5–4.5 V | S2.7 | Monitor |
| PT-28 | Chamber pressure (static) | 0 … 40 bar(a) | 4–20 mA | S1.5 | Control + abort |
| PT-28D | Dyn. chamber pressure (rms, FS 69 bar pk) | 0 … 69 bar rms | IEPE | D.0 | Monitor |
| PT-29-1 | Chamber pressure backup (1) | 0 … 40 bar(a) | 0.5–4.5 V | S2.4 | Control + abort |
| PT-29-2 | Chamber pressure backup (2) | 0 … 40 bar(a) | 0.5–4.5 V | S3.2 | Control + abort |
| TT-30 | Chamber wall temperature | 0 … 600 °C | Type K | T.4 | Monitor |
| TT-31-1 | Throat wall temperature (1) | 0 … 900 °C | Type K | T.5 | Abort |
| TT-31-2 | Throat wall temperature (2) | 0 … 900 °C | Type K | T.6 | Abort |
| TT-32 | Nozzle wall temperature | 0 … 900 °C | Type K | T.7 | Monitor |
| VT-33 | Injector head vibration (rms, FS 500 g pk) | 0 … 350 g rms | IEPE | D.1 | Abort |
| WT-34 | Thrust | 0 … 4.9 kN | Load cell | L.2 | Monitor |
| IT-35-1 | Igniter current (1) | 0 … 20 A | Hall ACS724 | S3.3 | Control |
| IT-35-2 | Igniter current (2) | 0 … 20 A | Hall ACS724 | S5.2 | Control |
| IT-36-1A | Battery 1 current A (LOX pump) | 0 … 400 A | Hall HASS 400-S | S4.0 | Control + abort |
| IT-36-1B | Battery 1 current B (LOX pump) | 0 … 400 A | Hall HASS 400-S | S4.4 | Control + abort |
| IT-36-2A | Battery 2 current A (fuel pump) | 0 … 400 A | Hall HASS 400-S | S4.2 | Control + abort |
| IT-36-2B | Battery 2 current B (fuel pump) | 0 … 400 A | Hall HASS 400-S | S4.6 | Control + abort |
| ET-36-1A | Battery 1 voltage A (LOX pump) | 0 … 50.4 V | Divider + AMC1311B | S4.1 | Control + abort |
| ET-36-1B | Battery 1 voltage B (LOX pump) | 0 … 50.4 V | Divider + AMC1311B | S4.5 | Control + abort |
| ET-36-2A | Battery 2 voltage A (fuel pump) | 0 … 50.4 V | Divider + AMC1311B | S4.3 | Control + abort |
| ET-36-2B | Battery 2 voltage B (fuel pump) | 0 … 50.4 V | Divider + AMC1311B | S4.7 | Control + abort |
| TT-37-1 | Pack 1 temperature | -20 … 80 °C | NTC 10 k | A0 | Abort |
| TT-37-2 | Pack 2 temperature | -20 … 80 °C | NTC 10 k | A1 | Abort |
| TT-37-3 | Pack 3 temperature | -20 … 80 °C | NTC 10 k | A2 | Abort |
| TT-37-4 | Pack 4 temperature | -20 … 80 °C | NTC 10 k | A3 | Abort |
| TT-38-1 | LOX motor controller temp (1) | -20 … 120 °C | NTC 10 k | S5.0 | Abort |
| TT-38-2 | LOX motor controller temp (2) | -20 … 120 °C | NTC 10 k | S3.4 | Abort |
| TT-38-CAN | LOX controller temp (VESC) | -20 … 120 °C | VESC CAN | CAN1 · ESC 1 | Monitor |
| TT-39-1 | Fuel motor controller temp (1) | -20 … 120 °C | NTC 10 k | S5.1 | Abort |
| TT-39-2 | Fuel motor controller temp (2) | -20 … 120 °C | NTC 10 k | S3.5 | Abort |
| TT-39-CAN | Fuel controller temp (VESC) | -20 … 120 °C | VESC CAN | CAN1 · ESC 2 | Monitor |
| BUS-1 | Controller 1 bus voltage | 0 … 60 V | VESC CAN | CAN1 · ESC 1 | Control |
| BUS-2 | Controller 2 bus voltage | 0 … 60 V | VESC CAN | CAN1 · ESC 2 | Control |
| ZT-40-1 | TVC servo 1 position | -10 … 10 ° | Pot | S3.7 | Control |
| ZT-40-2 | TVC servo 2 position | -10 … 10 ° | Pot | S5.7 | Control |
<!-- CHANNEL-TABLE:END -->

- FT-14 has no flow meter: the PCU calculates it from the LOX injector pressure drop.
- PT-28D is the rms of the fast (AC) part of chamber pressure, for combustion instability. It is not the static pressure.
- Chamber pressure: PT-28, PT-29-1 and PT-29-2 are on three different ADCs (S1, S2, S3) and voted 2-of-3 (median). PT-28 must be an absolute sensor (Keller PAA-21Y).
- Vibration channels show g rms over one telemetry window, so their range starts at 0.
- ST ranges are 0–40 krpm around the 26 krpm set point.

### 5.2.1 DAQ map (board × input)

| Board | .0 | .1 | .2 | .3 | .4 | .5 | .6 | .7 |
|---|---|---|---|---|---|---|---|---|
| AFE-S1 (A11) | PT-01 | PT-04 | PT-11 | PT-13 | PT-15 | PT-28 | PT-03-1 | PT-07-1 |
| AFE-S2 (A12) | PT-03-2 | PT-07-2 | PT-18-1 | PT-20-1 | PT-29-1 | PT-22 | PT-25 | PT-27 |
| AFE-S3 (A13) | PT-18-2 | PT-20-2 | PT-29-2 | IT-35-1 | TT-38-2 | TT-39-2 | +5V_REF | ZT-40-1 |
| AFE-S4 (A16), differential | IT-36-1A | ET-36-1A | IT-36-2A | ET-36-2A | IT-36-1B | ET-36-1B | IT-36-2B | ET-36-2B |
| AFE-S5 (A17) | TT-38-1 | TT-39-1 | IT-35-2 | LP-06-25 | LP-06-50 | LP-06-75 | LP-06-100 | ZT-40-2 |
| AD7606 (A10) | PT-28D | VT-33 | VT-12-1 | VT-12-2 | VT-19-1 | VT-19-2 | PT-28D bias | VT-33 bias |
| ADS1220 LC1–3 | LT-06 | LT-09 | WT-34 | — | — | — | — | — |
| MAX31865 × 7 | TT-02 | TT-05 | TT-08 | TT-10-1 | TT-10-2 | TT-16 | TT-17 | — |
| MAX31856 × 8 | TT-23 | TT-24 | TT-26-1 | TT-26-2 | TT-30 | TT-31-1 | TT-31-2 | TT-32 |

- S3.6 is not a channel: it reads +5V_REF so the ratiometric sensors, pots and NTCs can be corrected.
- D.6 and D.7 are not channels either: they read the DC bias of PT-28D and VT-33 (fault check, §6.2.1).
- Pulse inputs: HS0 ST-12-1, HS1 ST-19-1, HS2 FT-21-1, HS3 ST-12-2, HS4 ST-19-2, HS5 FT-21-2. Teensy A0–A3: TT-37-1…4.
- 3-wire RTDs: R.0, R.2, R.6; the rest are 4-wire.

## 6.2 Channel budget

| Block | Device | Rate | Used | Signals |
|---|---|---|---|---|
| AFE-S1 (A11) | ADS131M08 | 4 kSPS | 8/8 | 8 pressures |
| AFE-S2 (A12) | ADS131M08 | 4 kSPS | 8/8 | 8 pressures |
| AFE-S3 (A13) | ADS131M08 | 4 kSPS | 8/8 | 3 pressures, IT-35-1, TT-38-2, TT-39-2, +5V_REF read-back, ZT-40-1 |
| AFE-S4 (A16) | ADS131M08, differential | 4 kSPS | 8/8 | Battery currents and voltages, A and B per string |
| AFE-S5 (A17) | ADS131M08 | 4 kSPS | 8/8 | TT-38-1, TT-39-1, IT-35-2, LP-06 × 4, ZT-40-2 |
| A10 | AD7606 | 20 kSPS | 8/8 | PT-28D, VT-33, VT-12 × 2, VT-19 × 2, IEPE bias × 2 |
| LC1–LC3 | 3 × ADS1220 | 20 SPS | 3/3 | LT-06, LT-09, WT-34 |
| RTD | 7 × MAX31865 | ≈ every 72 ms | 7/7 | 7 × PT100 |
| TC | 8 × MAX31856 | ≈ every 72 ms | 8/8 | 8 × type K |
| Pulse | Teensy timers, A21 comparators | per pulse | 6/6 | ST-12 × 2, ST-19 × 2, FT-21 × 2 |
| Teensy ADC | A0–A3, A6, A7 | — | 6 | TT-37-1…4; 24 V and 5 V monitors (dividers on A5) |
| CAN1 | 2 × VESC | — | — | Bus voltage, controller temperature, speed |
| A20 | 16 × 24 V high-side | — | 15/16 | §6.4 |
| A21 | 24 V inputs | — | 11/16 | §6.5 |

- The five ADS131M08 share one 8.192 MHz clock (Y1) and one SYNC line (pin 8), so all 40 inputs are sampled at the same instant.
- The 18 slow chips (ADS1220, MAX31865, MAX31856) share SPI1. One chip is read every 4 ms, so each is read about every 72 ms.
- No ADS131M08 or AD7606 input is spare. Spare: 1 output (OUT15), 5 inputs on A21.

### 6.2.1 Input stages (values at the sensor)

| Signal | Front end | Fault detection |
|---|---|---|
| 4–20 mA | 56 Ω shunt (21 mA = 1.18 V), 30 mA PTC + BAV99 | < 3.6 mA broken wire, > 21 mA short |
| 0.5–4.5 V ratiometric | 4:1 divider (30.0k / 10.0k, 0.1 %), 1 k / 100 nF filter | Divided by the measured +5V_REF; < 0.25 V or > 4.75 V = fault |
| +5V_REF read-back (S3.6) | 5:1 divider (40.0k / 10.0k) → 1.0 V | Valid within ±5 % of 5 V |
| IT-36 HASS 400-S | Differential input, divider 0.5 | ADC saturated either way = broken wire. **Supply lost → reads 0 A: not detected** (§11 item 12) |
| IT-35 ACS724 | 4:1 divider | < 0.1 V or > 4.9 V = fault |
| ET-36 battery voltage | 49.0k / 1.00k (× 0.02) + AMC1311B isolation amplifier. Taps the pack **after the fuse, before K1** | **< 30 V = broken wire, pack unplugged or fuse blown** (live zero, `batt.broken_below_v`); < −0.02 V at the ADC = AMC1311B lost its supply; saturated = short |
| TT-38 / TT-39 NTC | 10 k pull-up to +5V_REF, 4:1 divider | Open wire detected |
| ZT-40 pot | 0.5 V = −10°, 4.5 V = +10° | < 0.1 V or > 4.9 V = fault |
| LP-06 point level | 1N4148 diode at 100 µA | Wet at ≥ 0.80 V |
| AD7606 | ±5 V range. IEPE (PT-28D, VT-33) through A18 (4 mA, 24 V, AC-coupled output), ADXL1001 (VT-12, VT-19), 20 kSPS | rms over 50 ms, a new value every 10 ms; ADXL DC level outside 0.5–4.5 V = fault; any input at full scale = short. Full scale is a **peak**: PT-28D 69 bar pk, VT-33 500 g pk (§11 item 14) |
| IEPE bias read-back (D.6, D.7) | R70 / R71: 470 kΩ / 100 kΩ 1 % + 100 nF from the A18 terminal. With the AD7606's 1 MΩ input the ratio is ≈ 0.162 (24 V → 3.9 V); setting `dyn.iepe_bias_divider`, **measure on the bench**. Load on the 4 mA source < 20 µA | Bias < 3 V = short, > 20 V = broken wire (an open input sits at the 24 V compliance, ≈ 22–23 V). **PLACEHOLDERS** (`dyn.iepe_short_below_v`, `dyn.iepe_open_above_v`) until the sensor datasheets; typical bias 8–12 V |
| ADS1220 | Bridge, gain 128, ratiometric | Level from empty / full mV/V; thrust from zero |
| TT-37 NTC | 10 k pull-up to 3.3 V on A5, return to A5 AGND | Open and short detected |

> **Live zero — why 0 must never be a healthy reading.** If a healthy sensor can read 0, a broken wire also reads 0 and nobody notices. That is why the pressure transmitters use 4–20 mA: 4 mA is 0 bar and 0 mA is a broken wire. The 0.5–4.5 V sensors use the same idea: below 0.25 V is a fault. ET-36 gets its live zero from the battery itself. The divider sits after the fuse and before K1, so it always sees the pack, and a healthy 12S pack is 36–50.4 V. A reading under 30 V is a fault: a broken divider wire, an unplugged pack or a blown fuse. The PCU marks the channel "Broken wire" and refuses FIRE until it reads healthy again. In Rev C a broken ET-36 wire read as a healthy 0 V.

> **Where there is no live zero.** An IEPE sensor sends only AC to the AD7606, so a cut cable reads 0 g rms, the same as a quiet engine. Since schematic Rev B.3 the PCU also reads the sensor's DC bias: about 8–12 V when healthy, near 0 V when the cable is shorted, about 22–23 V when it is open. Outside 3–20 V the channel is marked "Short" or "Broken wire", and VT-33 (an abort channel) blocks FIRE. IT-36 is still an exception: its output is the difference OUT − REF, which is 0 at 0 A and also when the sensor has no supply (§11 item 12).

## 6.3 Pin map of the PCU (final)

This map is final. It is the same as `firmware/src/pins.h` and sheet PCU of the schematic. A pin may only change in all three places together. **Bold** in the last column = changed since Rev A.

| Teensy pin | Signal | Goes to | In Rev A |
|---|---|---|---|
| 0 / 1 | CAN2 RX / TX (CRX2 / CTX2) | Reserved for S1 (TVC actuators). Not used | same |
| 2, 3, 4 | HS0, HS1, HS2 | Pulse: ST-12-1, ST-19-1, FT-21-1 | same |
| 5 | WDT_KICK | U3 watchdog input | same |
| 6 | DO_EN | AND gate with U9 Q → DO_EN_HW; U3 SET1. 10 k pull-down | **same pin, now also SET1** |
| 7 | SERVO1_PWM | TVC servo 1, 50 Hz. 10 k pull-down | **spare** |
| 8 | ADC_SYNC | SYNC/RESET of AFE-S1…S5 | same |
| 9 | DRDY_F | AD7606 BUSY | **DRDY AFE-F** |
| 10 | CS_F | AD7606 chip select | **CS AFE-F** |
| 11 / 12 / 13 | SPI0 MOSI / MISO / SCK | AD7606 only (MOSI not connected) | **was AFE-F** |
| 14–17 | A0–A3 | Pack NTCs TT-37-1…4, 10 k pull-ups to 3.3 V, returns to A5 AGND (pin 45) | same |
| 18 / 19 | I2C SDA / SCL | A20 and A21, 400 kHz, 2.2 k pull-ups | same |
| 20 / 21 | A6 / A7 | MON_24V / MON_5V (diagnostics, dividers on A5) | same |
| 22 / 23 | CAN1 TX / RX | Isolated transceiver U2 (bus side from PS4) → VESC 1 (id 1), VESC 2 (id 2) | same |
| 24 | DIO_INT | A21 TCA9555 interrupt, active low, 10 k pull-up | same |
| 25 | SERVO2_PWM | TVC servo 2, 50 Hz. 10 k pull-down | **spare** |
| 26 / 27 / 39 | SPI1 MOSI / SCK / MISO | All slow and medium chips through U5, U6 | same |
| 28 | FAST_CONVST | AD7606 convert, hardware PWM 20 kHz (FlexPWM3_1_B). 10 k pull-down | **RTD_A0** |
| 29 | CS_A1 | Address of decoders U5, U6. Plain GPIO (shares FlexPWM3_1 with pin 28) | **RTD_A1** |
| 30 | CS_A0 | Address of decoders U5, U6. No PWM on this pin | **spare** |
| 31 | FAST_RST | AD7606 reset, active high. 10 k pull-down | **spare** |
| 32 | CS_A2 | Address of decoders U5, U6 | **RTD_A2** |
| 33 | HS5 | Pulse: FT-21-2 | **DRDY AFE-T** |
| 34 | DRDY_S | AFE-S1 data ready | DRDY AFE-S (common) |
| 35 | CS_EN_T | Enable of U5 (RTD, TC). 10 k pull-up | **CS AFE-T** |
| 36, 37 | HS3, HS4 | Pulse: ST-12-2, ST-19-2 | **CS AFE-S3, AFE-S2** |
| 38 | DRDY_S2 | AFE-S2 data ready (backup) | **CS AFE-S1** |
| 40 | CS_A3 | Address of decoders U5, U6 | **spare** |
| 41 | CS_EN_S | Enable of U6 (AFE-S, ADS1220). 10 k pull-up | **spare** |
| Ethernet | 100BASE-TX | Magjack → media converter → fiber | same |
| SDIO | microSD | Local log | same |

### 6.3.1 Chip select, I2C and CAN

- SPI1 chip select: write the 4-bit address on CS_A0…A3, then pull CS_EN_S (U6) or CS_EN_T (U5) low. U5 and U6 are 74HC154 4-to-16 decoders. Only one device is selected at a time.
- U6: Y0–Y4 AFE-S1…S5, Y5–Y7 ADS1220 LC1…LC3. U5: Y0–Y6 MAX31865 R.0…R.6, Y7–Y14 MAX31856 T.0…T.7.
- I2C addresses: A20 TCA9555 0x20, ADS7828 0x48 and 0x49; A21 TCA9555 0x21.
- CAN1, 500 kbit/s: both VESCs on one bus, VESC 1 (LOX) id 1, VESC 2 (fuel) id 2. U2's bus side is powered by PS4 on A5 (isolated 5 V → 5 V), not by a VESC: either VESC answers alone. CAN2 stays free for S1.

## 6.4 Outputs (board A20)

The output map is the same as Rev A. What is new is the hardware behind it.

| Ch | Load | What it is | Supply group | Without power |
|---|---|---|---|---|
| OUT0 | V10 | LOX main valve | 24V_VALVE | closed |
| OUT1 | V15 | Fuel main valve | 24V_VALVE | closed |
| OUT2 | V8 | LOX tank outlet valve | 24V_VALVE | closed |
| OUT3 | V13 | Fuel tank outlet valve | 24V_VALVE | closed |
| OUT4 | V11 | LOX chill-down valve | 24V_VALVE | closed |
| OUT5 | V1 | He isolation valve | 24V_VALVE | closed |
| OUT6 | V4 | LOX tank vent (energised = closed) | 24V_VALVE | open |
| OUT7 | V6 | Fuel tank vent (energised = closed) | 24V_VALVE | open |
| OUT8 | E1 | Igniter spark unit | 24V_IGN | off |
| OUT9 | K1 | Main contactor, PU1 channel | 24V_ARM | open |
| OUT10 | K2 | Main contactor, PU2 channel | 24V_ARM | open |
| OUT11 | KP1 | Pre-charge relay, PU1 channel | 24V_ARM | open |
| OUT12 | KP2 | Pre-charge relay, PU2 channel | 24V_ARM | open |
| OUT13 | HL1 | Beacon | 24V_AUX | off |
| OUT14 | HA1 | Siren | 24V_AUX | off |
| OUT15 | — | Spare. **Not cut by the E-stop: never a valve** | 24V_AUX | — |

### 6.4.1 Hardware

- Chain: U1 TCA9555 (I2C 0x20) → U2, U3 74HCT541 buffers → 16 × BTT6050-1ERA (Infineon PROFET+ 24 V, one channel per chip, own IS pin). 10 k pull-down on every IN; DEN tied high through 10 k.
- Buffer enable (schematic Rev B.4): the 74HCT541 /OE is active low, so it is driven by **NOT DO_EN_HW** through U4 74LVC1G04, with a 10 k pull-up on /OE. DO_EN_HW high → /OE low → the buffers pass the TCA9555 levels. DO_EN_HW low (DO_EN low, watchdog trip, U9 latched, PCU off) → /OE high → buffers Hi-Z → the 10 k pull-downs hold every BTT6050 IN low → all outputs off. U4 missing or its output open → the pull-up keeps /OE high → all off.
- Current read-back: IS → 1.2 kΩ 0.1 % to 0 V → 2 × ADS7828 (Vref 2.5 V). kILIS = 1500 typ, so 1.25 A per volt (setting `io.is_amps_per_volt`). The spread is large (about ±50 % near 50 mA), so the read-back tells load present / open / fault, not an exact current. "Open load" (on for 200 ms, under 20 mA) is reported only for an output that can draw current: DO_EN not held by the watchdog latch and its supply switch on (E-stop chain and VALVES / IGNITER / ARM, read on A21).
- Why the clamp: in a switch fault the IS pin pushes 6–40 mA. On 1.2 kΩ that is 7–48 V, which would kill the ADS7828.
- Clamp per channel: BZT52C5V6 zener (SOD-123, 370–500 mW; alternative MMSZ5232B) to 0 V, then 10 kΩ in series, BAT54S to 3.3 V / 0 V and 100 nF at the ADC input. In a fault the zener carries about 35 mA × 5.6 V ≈ 0.20 W continuously; a SOT-23 part (250 mW) was too close to its limit.
- 680 Ω bleeder on the A20 3.3 V rail: the LDO cannot sink the up to 3.7 mA that the clamps push into the rail.
- Valve types are still an assumption until S3 sends the valve list: main valves closed without power, vents open without power, at most 15 W per coil.

## 6.5 Inputs (board A21)

24 V inputs go through ISO1212 isolated input chips to a TCA9555 (I2C 0x21); its INT line goes to pin 24. The six pulse sensors pass TLV3201 comparators, which give clean 3.3 V edges to the Teensy timer pins.

| Ch | Signal | Meaning when on |
|---|---|---|
| IN0 | ZSO-10 | LOX main valve open |
| IN1 | ZSC-10 | LOX main valve closed |
| IN2 | ZSO-15 | Fuel main valve open |
| IN3 | ZSC-15 | Fuel main valve closed |
| IN4 | K1 aux | Contactor K1 closed |
| IN5 | K2 aux | Contactor K2 closed |
| IN6 | 24V_SAFE | E-stop chain healthy |
| IN7 | 24V_ARM | ARM key on |
| IN8 | 24V_VALVE | VALVES switch on |
| IN9 | 24V_IGN | IGNITER switch on |
| IN10 | WDT_OK | New. U9 latch Q. High = watchdog OK, low = tripped. 3.3 V logic (no opto), 10 k pull-down, so a cut wire reads as tripped |
| HS0 · pin 2 | ST-12-1 | LOX pump speed (1) |
| HS1 · pin 3 | ST-19-1 | Fuel pump speed (1) |
| HS2 · pin 4 | FT-21-1 | Fuel flow (1) |
| HS3 · pin 36 | ST-12-2 | LOX pump speed (2), new |
| HS4 · pin 37 | ST-19-2 | Fuel pump speed (2), new |
| HS5 · pin 33 | FT-21-2 | Fuel flow (2), new |

At 26 krpm and one pulse per turn a speed pickup gives about 433 Hz, well inside what the comparators and timers handle. The speed is the median of the last 5 periods: one noise edge between two real ones (two short periods) does not move it; a real change shows after 3 periods (about 7 ms at 26 krpm).

**K1 / K2 aux (IN4, IN5).** During the pre-charge each contactor must report closed within 200 ms of being switched on. After that the PCU keeps watching: an aux contact that stays open for 200 ms (`precharge.contactor_confirm_ms`) aborts the test (hot abort in START / MAINSTAGE) and that contactor is no longer driven, so it cannot close again onto an empty ESC bank. Shorter openings (chatter from vibration) are ignored.

## 6.6 Hard-wired safety chain and watchdog

| Operator switch | Relay | Bus | What loses power when it opens |
|---|---|---|---|
| ES1 E-stop (NC, through W13) | KS1 | 24V_SAFE | Everything below: contactors, valves, igniter |
| SW1 ARM key | KA1 | 24V_ARM | K1, K2, KP1, KP2 coils: no motor power |
| SW2 VALVES | KV1 | 24V_VALVE | All 8 valves: main valves close, vents open |
| SW3 IGNITER | KI1 | 24V_IGN | Spark unit |
| Watchdog U3 + latch U9 | — | DO_EN_HW | All 16 outputs, if the 1 kHz loop stops for 57–69 ms. They stay off until S2 WDT RESET or power-off |

- A software command only works when the matching switch is on: A20 takes V_ARM, V_VALVE and V_IGN from these relays.
- A cut cable is safe: if W13 is cut or unplugged, KS1 drops and the stand goes to the safe state.
- No wireless anywhere in the command or abort path.

### 6.6.1 How the watchdog works

![Figure 1 — Watchdog path (sheet PCU). Red: the path that turns the outputs off without software.](fig_watchdog_EN.png)

1. The firmware toggles WDT_KICK (pin 5) once at the end of every 1 ms loop, never from a timer interrupt (an interrupt keeps running when the loop hangs).
2. U3 is a TPS3431 with CWD = 100 pF C0G: timeout 57–69 ms (63 ms typical). SET1 = DO_EN, so U3 only watches while the firmware has enabled the outputs. SET1 is the part's only mode pin (it has no SET0; EN is tied to +3V3_PCU, ENOUT is not used).
3. No edge for 57–69 ms → WDO goes low → it clears latch U9 (74LVC1G74, D and CLK tied to 0 V): Q = 0.
4. DO_EN_HW = DO_EN AND Q (74LVC1G08) goes low → A20 turns every output off: main valves close, vents open, contactors open, igniter off.
5. WDO lets go by itself after about 200 ms; U9 does not. Without the latch a hung loop would switch the valves on and off again every few hundred ms.
6. Q also goes to A21 IN10 (WDT_OK). The firmware sees it, holds DO_EN low, aborts a running test and refuses ARM. The console shows "Watchdog latched".
7. At power-on an RC (100 kΩ / 1 µF) on /PRE sets Q = 1, so the stand starts with the latch released. The outputs still stay off until the firmware raises DO_EN. **Check on the bench (§7.5 step 7):** right after power-on WDT_OK must read high. If it reads low, U3 holds WDO low longer than the RC at power-up, and the RC must be made longer.

### 6.6.2 Why 57–69 ms and not 10 ms

- The TPS3431 timeout is tWD ≈ 77.4 × CCWD[nF] + 55 ms. 100 pF is the smallest capacitor the part allows, so about 57 ms is the shortest it can do. 10 ms is impossible with this part.
- The watchdog is the backup layer (L4) for a frozen processor. The fast layers stay as they are: abort limits checked at 1 kHz (L1), operator ABORT (L2), heartbeat loss after 250 ms (L3), and the hard-wired E-stop chain (L5), which needs no software at all.
- Solenoid valves themselves need some tens of milliseconds to close, so 60 ms more on a frozen processor is the same order. We accept 57–69 ms. A faster watchdog would need a different part and a new review; we do not see the need.

### 6.6.3 Using S2 WDT RESET

- S2 is a guarded push-button on the PCU box. It pulls /PRE of U9 low and sets Q = 1 again.
- Press S2 only when the console shows live telemetry and the "Watchdog latched" alarm. If the loop is still hung, the watchdog trips again within 57–69 ms.
- After S2 the outputs come back only as the sequencer commands them. A test that was running has already aborted.
- Proposal, not decided: a second reset button in the operator box over W13 core 7 (spare). It would send 24 V; at the pad end an opto-coupler drives /PRE through a series resistor and an RC filter, so noise on the long cable cannot release the latch. Then nobody needs to walk to the stand after a trip. The team decides (§11 item 4).

## 7.5 Checkout before first power — step 7

Add after step 6 of Rev A. It uses the **bench firmware** (`firmware/BENCH.md`, `pio run -e bench -t upload`), which has no sequencer and no link: it cannot ARM or fire.

**7. Watchdog trip test**

1. Right after power-on type `wdt`. It must show `OK`. If it shows `TRIPPED`, the power-on RC on U9 /PRE is too short (§6.6.1 item 7).
2. Oscilloscope: CH1 on WDT_KICK (pin 5), CH2 on DO_EN_HW.
3. Valve test load on A20 (for example on OUT0), E-stop closed, VALVES switch (SW2) on.
4. Type `out V10 on`. Within 5 s (the bench switches every output off after 5 s) type `wdt trip`. The bench stops kicking U3.
5. **Pass:** DO_EN_HW falls 57–69 ms after the last kick edge and stays low; the load goes off; the terminal prints `WATCHDOG TRIPPED`; `wdt` shows `TRIPPED`. The bench then kicks again, but the latch keeps the outputs off.
6. Press S2 WDT RESET: `wdt` shows `OK`. The load stays off until a new `out V10 on`.
7. **Fail:** the terminal prints `FAIL` (no trip within 500 ms), or DO_EN_HW falls outside 57–69 ms, or the load comes back by itself. Do not flash the PCU firmware until it is fixed.

## 11. Open items after Rev C.5

| # | Item | Who |
|---|---|---|
| 1 | Hardware is not built and the firmware has never run on a real Teensy. Bring up bus by bus with the bench firmware (`firmware/BENCH.md`): AD7606 SPI mode, CONVST 20 kHz, +5V_REF = 5.00 V ± 5 %. | EL |
| 2 | Board-level schematics and PCBs for AFE-S1…S5, A10, A20, A21 and the A5 carrier. This document fixes their channels and interfaces only. | EL |
| 3 | Order 6 × ADS131M08IPBS (5 + 1 spare) early, together with the other long-lead parts. Plan B: ADS131M04. | EL |
| 4 | Remote watchdog reset over W13 core 7 (§6.6.3): yes or no. If yes: opto-coupler, series resistor and RC filter at U9 /PRE (noise must not release the latch). | EL |
| 5 | IT-36 start current is above 250 A: check fuse (200 → 300 A?), 6 AWG lead and the 300 A / 300 ms START window. | EL + pump team |
| 6 | PT-11 and PT-18: order absolute (bar(a)) sensors for NPSH, or add a barometer. Check gauge / absolute for every transmitter. | EL |
| 7 | TT-37 NTC part (10 k, β 3950 assumed). | EL |
| 8 | Calibrate on the stand: LT-06 / LT-09 empty and full, WT-34 zero, Hall zeros, ZT-40 end voltages, A20 current read-back. | EL |
| 9 | Owed by other teams: valve types and coil power (S3), spark-unit interface (Deputy CE), motor / ESC / pump curve (pump team), TVC (S1). | others |
| 10 | Revise §1–§4 (motor, controller, battery) for 26 krpm once item 9 arrives. | EL |
| 11 | **New:** confirm on the bench that WDT_OK reads high after every power-on (TPS3431 WDO at power-up vs. the 100 ms RC on /PRE). Confirm the battery is 12S (36–50.4 V); if not, change `batt.broken_below_v`. | EL |
| 12 | **New:** IT-36 has no live zero: with its supply lost it reads 0 A. Choose a check: read the HASS REF output (2.5 V) single-ended, monitor the HASS supply, or compare with the VESC input current while a pump runs. Until then an IT-36 supply fault is not seen. | EL |
| 13 | **New:** IEPE bias. Get the PT-28D and VT-33 datasheets (bias voltage, A18 compliance) and set `dyn.iepe_short_below_v` / `dyn.iepe_open_above_v`. Measure `dyn.iepe_bias_divider`: a known voltage on the A18 terminal, read D.6 / D.7 with the bench `status` command. (KiCad ERC on Rev B.4: done, 0 violations.) | EL |
| 14 | **New:** VT-33 crest factor. The AD7606 clips at 500 g pk (10 mV/g, ±5 V). A sine reaches that at 350 g rms, but broadband vibration has a crest factor of 3–5, so VT-33 may clip at 100–165 g rms, near its 150 g rms redline. A clipped window reads "Short", which also aborts: safe, but maybe early. Ask the injector team for the expected spectrum; if needed, use a lower-sensitivity sensor or attenuate on A18. PT-28D (69 bar pk) is display only. | EL + injector team |
| 15 | **New:** bench check of FAST_CONVST: 20 kHz on pin 28 with an oscilloscope, and the bench `status` count of AD7606 conversions rising by about 20 000 a second. | EL |
| 16 | **New in C.4:** Pc check at T+1.0 s (`start.pc_check2_bar` 16 bar(a), from ELEC-001) and the MAINSTAGE floor (PT-28 group, 18.2 bar(a), 20 ms). Between 16 and 18.2 bar the stand enters MAINSTAGE and must cross 18.2 within 20 ms, else it aborts. In the stand model Pc is still rising at T+1.0 s: 19.3 bar(a) nominal, 18.1 bar(a) with the fuel pump at 24 krpm, which crosses 18.2 about 15 ms later. So the 20 ms hold works as a short grace; raising the check to 18.2 would abort that burn. Kept as it is. P1 / P2: confirm the Pc rise time and decide whether the check moves (for example 18.2 bar at T+1.1 s). | P1 / P2 |
| 17 | **Closed in wiring Rev B.5 (15 Dec).** CAN power: the bus side of U2 took its 5 V from VESC 1 only, so with channel 1 down VESC 2 had no CAN either. Now PS4 on A5 (isolated 1 W: B0509S-1WR3 5 V → 9 V + LP2985-50, 5.0 V for the ISO1050) feeds it from +5V; the CAN_5V pins of both VESCs are not connected. Each VESC answers on its own. | EL (closed) |
| 18 | **Closed in wiring Rev B.5 (15 Dec).** DIO_INT (pin 24): 10 kΩ pull-up to +3V3_PCU on A5 (PCU sheet note 8). The firmware keeps INPUT_PULLUP as well. Safety never depended on it: A21 is also read every 10 ms. | EL (closed) |

## Appendix A. Where everything is in the repository

| What | File in GitHub OdlarYurdu/Helios |
|---|---|
| This document (EN / AZ; Markdown, Word, PDF) | `docs/electronics/` |
| Rev C as received from the team | `docs/electronics/original/HEL1-ELEC-002_RevC_EN.pdf` |
| Wiring schematic Rev B.5 (KiCad) and its PDF | `hardware/wiring/`, `hardware/HELIOS1_wiring_schematic_RevB5.pdf` |
| Pin map (with the build-time PWM check) | `firmware/src/pins.h` |
| Channel list and DAQ map | `common/src/channels.cpp` |
| Outputs and inputs | `common/include/helios/io.h`, `common/src/io.cpp` |
| Limits and settings (abort limits, dividers, `batt.broken_below_v`, `dyn.iepe_*`) | `config/helios1-limits.txt`, explained in `docs/LIMITS.md` |
| Bench firmware and its commands (`wdt trip`, `status` with the IEPE bias) | `firmware/BENCH.md` |
| Overview for a new team member | `docs/HANDOFF.md` |
| Sensor list Rev A (workbook, Markdown, the originals) | `docs/sensors/` |
| Outside review: request, and what v0.9.6 changed | `docs/REVIEW_REQUEST_AZ.md`, `CHANGELOG.md` (v0.9.6) |
| Rebuild these documents | `tools/docgen/build_docs.sh` |
