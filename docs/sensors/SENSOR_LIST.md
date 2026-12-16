# HELIOS 1 — Sensor list Rev A

Generated from [`HELIOS1_SensorList_RevA.xlsx`](HELIOS1_SensorList_RevA.xlsx) and [`common/src/channels.cpp`](../../common/src/channels.cpp) by `tools/docgen/sensor_list.py`: edit the workbook, then run the script. What each file is and what changed: [README.md](README.md).

11 Dec 2026 (the team list of 1 Dec, titled Rev B there, brought in line with wiring schematic Rev B.4, HEL1-ELEC-002 Rev C.4 and PCU software v0.9.7, and renamed Rev A: sensors A, schematic B, electronics document C) · Electronics team · Groups: A = quality x1, B = cheap x2 (voted), C = cheap x1 · Pump: custom, 26 krpm (pump team, Dec 2026)

## Budget

| Item | USD |
|---|---:|
| Group A sensors (buy) | 2,355 |
| Group B sensors (buy) | 1,397.44 |
| Group C sensors (buy) | 439 |
| Signal conditioning + wiring (buy) | 700.56 |
| Spares | 208.12 |
| TOTAL - plan | 5,100.12 |
| Target | 5,000 |
| Left (+) / over (-) | -100.12 |
| Sponsorship items (if we must buy them) | 1,380 |
| Optional items | 1,224 |
| TOTAL if no sponsorship | 6,480.12 |

Prices marked 'Estimate' or 'RFQ target' are guesses until suppliers reply. Blue numbers are inputs; change them when you get real prices and totals update.

Group A RFQ targets (USD 500 each for IDs 11, 13, 15) are the biggest unknown. CPT-20SD1 list price is USD 1,599 each.

Rev A: the Electronics sheet now lists the parts of wiring Rev B.4 and B.5 that the list of 1 Dec did not (Teensy, A5/A20/A21 board parts, AMC1311B, oscillator, fiber link, PS4). They are not priced yet ("To price"), so the plan total is LOW by their cost.

## Sensors

Group A = quality, 1 unit; B = cheap, 2 units, voted; C = cheap, 1 unit. *Channels* are the tags in the software and the schematic, with where each is wired (S = ADS131M08 board, D = AD7606, L = ADS1220, R = MAX31865, T = MAX31856, HS = pulse input, A = Teensy ADC).

| ID | Measurement | Grp | Qty | Range | Output | What to buy | Channels (wired to) | USD | Funding |
|---|---|---|---:|---|---|---|---|---:|---|
| 1 | He bottle pressure | C | 1 | 0-400 bar | 4-20 mA | 0-40 MPa diffused-silicon transmitter, G1/4, 24 V | PT-01 (S1.0) | 40 | Buy |
| 2 | He bottle temperature | C | 1 | -50...+150 C | PT100 -> MAX31865 | PT100 probe, 3-wire, PTFE cable | TT-02 (R.0) | 10 | Buy |
| 3 | Regulator outlet pressure | B | 2 | 0-10 bar | 0.5-4.5 V | Cheap pressure sensor 0-10 bar, G1/4, +/-0.5% FS, diffused silicon | PT-03-1 (S1.6), PT-03-2 (S2.0) | 70 | Buy |
| 4 | LOX tank pressure | A | 1 | 0-10 bar | 4-20 mA | WIKA S-20, oxygen version (oil- and grease-free) | PT-04 (S1.1) | 650 | Buy |
| 5 | LOX tank temperature | C | 1 | -200...+50 C | PT100 -> MAX31865 | Cryogenic PT100 to -200 C (e.g. WZPT-035), PTFE cable | TT-05 (R.1) | 33 | Buy |
| 6a | LOX tank level - weighing | C | 1 | 0-7.5 kg (6.6 L) | mV/V -> ADS1220 | S-type load cell 50 kg (CALT DYLY-103) | LT-06 (L.0) | 38 | Buy |
| 6b | LOX tank level - point sensors | C | 1 | 25/50/75/100 % | diode Vf -> ADS131M08 (AFE-S5 CH3-6) | 4 x 1N4148 diode on a rod (25/50/75/100 %), 100 uA each from AFE-S5 | LP-06-25 (S5.3), LP-06-50 (S5.4), LP-06-75 (S5.5), LP-06-100 (S5.6) | 20 | Buy |
| 7 | Fuel tank pressure | B | 2 | 0-10 bar | 0.5-4.5 V | Cheap pressure sensor 0-10 bar (same as ID 3) | PT-07-1 (S1.7), PT-07-2 (S2.1) | 70 | Buy |
| 8 | Fuel tank temperature | C | 1 | -20...+80 C | PT100 | PT100 probe, 3-wire | TT-08 (R.2) | 10 | Buy |
| 9a | Fuel tank level - weighing | C | 1 | 0-6.6 L | mV/V -> ADS1220 | S-type load cell 50 kg (CALT DYLY-103) | LT-09 (L.1) | 38 | Buy |
| 9b | Fuel tank level - sight tube | C | 1 | visual | none | Clear PTFE/PFA sight tube + fittings | — | 15 | Buy |
| 10 | LOX pump inlet temperature | B | 2 | -200...0 C | PT100 | Cryogenic PT100 to -200 C (same as ID 5) | TT-10-1 (R.3), TT-10-2 (R.4) | 66 | Buy |
| 11 | LOX pump inlet pressure | A | 1 | 0-10 bar | 4-20 mA | Cryogenic, oil-free thin-film: Eastsensor EST386 or Sino-Inst CPT-20SD1 | PT-11 (S1.2) | 500 | Buy |
| 12a | LOX pump speed | B | 2 | 0-40 krpm shown (26 krpm nominal) | analog Hall -> comparator | Honeywell SS495A + diametric disc magnet on shaft end | ST-12-1 (HS0), ST-12-2 (HS3) | 10 | Buy |
| 12b | LOX pump vibration | B | 2 | +/-100 g, 0-11 kHz | analog | Analog Devices EVAL-ADXL1001Z | VT-12-1 (D.2), VT-12-2 (D.3) | 181.48 | Buy |
| 13 | LOX pump outlet pressure | A | 1 | 0-60 bar | 4-20 mA | Cryogenic, oil-free: EST386 or CPT-20SD1 | PT-13 (S1.3) | 500 | Buy |
| 14 | LOX flow FM1 | A | 1 | 0-1 L/s | calculated | No sensor: injector dP (ID 15 - ID 28) + LOX tank weight (ID 6a) | FT-14 (CALC) | 0 | Buy |
| 14-opt | LOX flow FM1 - optional meter | A | 1 | 0-1 L/s | pulse | Sino-Inst low-temperature turbine (-196...80 C) | — | 899 | Optional |
| 15 | LOX injector inlet pressure | A | 1 | 0-40 bar | 4-20 mA | Cryogenic, oil-free: EST386 or CPT-20SD1 | PT-15 (S1.4) | 500 | Buy |
| 16 | LOX injector inlet temperature | C | 1 | -200...0 C | PT100 | Cryogenic PT100 (same as ID 5) | TT-16 (R.5) | 33 | Buy |
| 17 | Fuel pump inlet temperature | C | 1 | -20...+80 C | PT100 | PT100 probe, 3-wire | TT-17 (R.6) | 10 | Buy |
| 18 | Fuel pump inlet pressure | B | 2 | 0-10 bar | 0.5-4.5 V | Cheap pressure sensor 0-10 bar (same as ID 3) | PT-18-1 (S2.2), PT-18-2 (S3.0) | 70 | Buy |
| 19a | Fuel pump speed | B | 2 | 0-40 krpm shown (26 krpm nominal) | analog Hall | Honeywell SS495A + diametric magnet | ST-19-1 (HS1), ST-19-2 (HS4) | 10 | Buy |
| 19b | Fuel pump vibration | B | 2 | +/-100 g, 0-11 kHz | analog | Analog Devices EVAL-ADXL1001Z | VT-19-1 (D.4), VT-19-2 (D.5) | 181.48 | Buy |
| 20 | Fuel pump outlet pressure | B | 2 | 0-60 bar | 0.5-4.5 V | Cheap pressure sensor 0-6 MPa, G1/4, +/-0.5% | PT-20-1 (S2.3), PT-20-2 (S3.1) | 70 | Buy |
| 21 | Fuel flow FM2 | B | 2 | 0.17-1.67 L/s | pulse (NPN) | LWGY-15 turbine meter, DN15, G1 thread, 6.3 MPa | FT-21-1 (HS2), FT-21-2 (HS5) | 420 | Buy |
| 22 | Jacket inlet pressure | C | 1 | 0-60 bar | 0.5-4.5 V | Cheap pressure sensor 0-6 MPa | PT-22 (S2.5) | 35 | Buy |
| 23 | Jacket inlet temperature | C | 1 | 0-300 C | type K -> MAX31856 | Type K probe, 1.5 mm, mineral insulated | TT-23 (T.0) | 8 | Buy |
| 24 | Jacket middle temperature | C | 1 | 0-300 C | type K | Type K probe, 1.5 mm | TT-24 (T.1) | 8 | Buy |
| 25 | Jacket outlet pressure | C | 1 | 0-40 bar | 0.5-4.5 V | Cheap pressure sensor 0-4 MPa | PT-25 (S2.6) | 35 | Buy |
| 26 | Jacket outlet temperature | B | 2 | 0-300 C | type K | Type K probe, 1.5 mm | TT-26-1 (T.2), TT-26-2 (T.3) | 16 | Buy |
| 27 | Fuel injector manifold pressure | C | 1 | 0-40 bar | 0.5-4.5 V | Cheap pressure sensor 0-4 MPa | PT-27 (S2.7) | 35 | Buy |
| 28 | Chamber pressure 1 (static, abort) | A | 1 | 0-40 bar(a) | 4-20 mA | Keller PAA-21Y (ABSOLUTE version), 0-40 bar(a), G1/4 | PT-28 (S1.5) | 205 | Buy |
| 28-D | Chamber pressure 1 (dynamic, instability) | A | 1 | 0-1000 psi dynamic | IEPE | PCB 113B24 (used) or Kistler 601CBA (sponsor) | PT-28D (D.0) | 650 | Sponsor |
| 29 | Chamber pressure 2 (backup) | B | 2 | 0-40 bar | 0.5-4.5 V | Cheap pressure sensor 0-4 MPa | PT-29-1 (S2.4), PT-29-2 (S3.2) | 70 | Buy |
| 30 | Chamber wall temperature | C | 1 | 0-600 C | type K | Type K probe, 1.5 mm | TT-30 (T.4) | 8 | Buy |
| 31 | Throat wall temperature | B | 2 | 0-900 C | type K | RS PRO type K, 1.5 mm, Inconel 600, 900 C (824-0492) | TT-31-1 (T.5), TT-31-2 (T.6) | 50 | Buy |
| 32 | Nozzle wall temperature | C | 1 | 0-900 C | type K | RS PRO type K, 1.5 mm, Inconel 600 (824-0492) | TT-32 (T.7) | 25 | Buy |
| 33 | Injector head accelerometer | A | 1 | +/-500 g, 5 Hz-60 kHz | IEPE | PCB 352A60 | VT-33 (D.1) | 730 | Sponsor |
| 34 | Thrust load cell | C | 1 | 0-500 kg (4.9 kN) | mV/V -> ADS1220 | S-type load cell 500 kg (CALT DYLY-103) | WT-34 (L.2) | 38 | Buy |
| 35 | Igniter current | B | 2 | 0-20 A | analog | Pololu ACS724 carrier 0-20 A (#4044) | IT-35-1 (S3.3), IT-35-2 (S5.2) | 24 | Buy |
| 36a | Battery current | B | 4 | 0-400 A | analog | LEM HASS 400-S (Hall, 400 A) | IT-36-1A (S4.0), IT-36-1B (S4.4), IT-36-2A (S4.2), IT-36-2B (S4.6) | 72.48 | Buy |
| 36b | Battery voltage | B | 4 | 0-50.4 V | AMC1311B (differential) -> AFE-S4 | 49.0k / 1.00k 0.1 % divider (x0.02) + TI AMC1311B isolation amplifier | ET-36-1A (S4.1), ET-36-1B (S4.5), ET-36-2A (S4.3), ET-36-2B (S4.7) | 8 | Buy |
| 37 | Battery temperature | B | 4 | -20...+80 C | NTC | 10k NTC 3950 (1 per pack, 2 packs x 2) | TT-37-1 (A0), TT-37-2 (A1), TT-37-3 (A2), TT-37-4 (A3) | 4 | Buy |
| 38 | LOX ESC temperature | B | 2 | -20...+120 C | NTC | 10k NTC 3950 | TT-38-1 (S5.0), TT-38-2 (S3.4) | 2 | Buy |
| 39 | Fuel ESC temperature | B | 2 | -20...+120 C | NTC | 10k NTC 3950 | TT-39-1 (S5.1), TT-39-2 (S3.5) | 2 | Buy |
| 40 | TVC servo position (feedback) | - | 2 | -10...+10 deg | pot 0-5 V on +5V_REF | Feedback pot of the TVC servo (part of the servo) | ZT-40-1 (S3.7), ZT-40-2 (S5.7) | 0 | Other team |
| ESC | Motor controller bus voltage and temperature | - | 4 | 0-60 V, -20...+120 C | CAN (VESC STATUS) | Read from the VESCs over CAN1 | BUS-1 (VESC 1), BUS-2 (VESC 2), TT-38-CAN (VESC 1), TT-39-CAN (VESC 2) | 0 | Other team |

### Notes

- **1 He bottle pressure.** Helium side only, no oxygen.
- **2 He bottle temperature.** Glue to outside of the bottle.
- **3 Regulator outlet pressure.** Install BEFORE the check valve (no GOX back-flow). Backup link = DATAQ 0.5% sensor.
- **4 LOX tank pressure.** Ullage port on 20-30 cm standoff tube. Ask WIKA for O2-clean price. Backup link = standard S-20 at RS (price check only, not O2). Rev A: 4-20 mA on AFE-S1 CH1. MEOP abort limit 5 bar (placeholder, S3).
- **5 LOX tank temperature.** Degrease before install. Backup = ELPRO -200 C probe (price on request).
- **6a LOX tank level - weighing.** Tank sits on the load cell. Use flexible lines; zero it with the tank pressurized.
- **6b LOX tank level - point sensors.** Backup level check. Parts are generic; no special link needed. Rev A: Wet (cold) at Vf >= 0.80 V (lp06.wet_above_v, set in LN2 on the bench). PTFE wire, O2-clean.
- **9a Fuel tank level - weighing.** Same method as 6a.
- **9b Fuel tank level - sight tube.** No electronics; visual check only.
- **10 LOX pump inlet temperature.** Degrease; put inside a thermowell.
- **11 LOX pump inlet pressure.** Ask: LOX service, oxygen cleaned, NO silicone oil, G1/4, 4-20 mA, cleaning certificate. Rev A: NPSH is in bar(a): order the ABSOLUTE (sealed) version, or fit a barometer (open item 11).
- **12a LOX pump speed.** Magnet only on shaft end, centred. Rev A: 26 krpm = 433 Hz at 1 pulse/rev (was 65k rpm = 1,083 Hz). SS495A -> A21 comparator (TLV3201) -> Teensy timer pin (HS0/HS3); speed = median of 5 periods, noise edges dropped.
- **12b LOX pump vibration.** Ask pump team for blade count. Rev A: Sampled by the AD7606 at 20 kSPS (wiring Rev B.4), rms over 50 ms every 10 ms. Blade pass at 26 krpm: blades x 433 Hz (6 blades = 2.6 kHz).
- **13 LOX pump outlet pressure.** Control + abort.
- **14 LOX flow FM1.** Find Cd in a cold-flow water test. Rev A: FT-14 = CdA x sqrt(2 dP / rho), dP = PT-15 + ambient - Pc vote; ft14.cda_mm2 = 16 mm2 until the cold-flow test. Checked against the LT-06 fall.
- **14-opt LOX flow FM1 - optional meter.** Only if money allows. Ask for pulse output and O2 cleaning. Rev A: Wiring Rev B.4 has no 7th pulse input (pin 38 is DRDY_S2): ask EL for a pin before buying.
- **15 LOX injector inlet pressure.** Also used for FM1 calculation.
- **16 LOX injector inlet temperature.** Degrease.
- **18 Fuel pump inlet pressure.** Rev A: NPSH is in bar(a): order the ABSOLUTE (sealed) version, or fit a barometer (open item 11).
- **19a Fuel pump speed.** Same as 12a. Rev A: 26 krpm = 433 Hz. A21 comparator -> Teensy pin (HS1/HS4).
- **19b Fuel pump vibration.** Same as 12b. Rev A: Sampled by the AD7606 at 20 kSPS (wiring Rev B.4), rms over 50 ms every 10 ms. Blade pass at 26 krpm: blades x 433 Hz (6 blades = 2.6 kHz).
- **20 Fuel pump outlet pressure.** Order in bar/MPa, not psi.
- **21 Fuel flow FM2.** Put on pump OUTLET side. G1 thread -> needs adapters. Calibrate with ethanol. Rev A: Two meters in series on the fuel pump OUTLET (HS2, HS5). K factor -> flow.ft21_1/2_pulses_per_litre (0 = not fitted).
- **22 Jacket inlet pressure.** On impulse line (15-20 cm).
- **23 Jacket inlet temperature.** Backup = RS PRO 847-1132 (GBP 18.13).
- **25 Jacket outlet pressure.** On impulse line.
- **26 Jacket outlet temperature.** Abort channel.
- **28 Chamber pressure 1 (static, abort).** Link = Keller 21Y datasheet; backup = 25 bar version at Novapart (RFQ). Short standoff. Rev A: Order the absolute PAA-21Y, not the gauge PA-21Y. Static abort channel on AFE-S1 CH5, voted 2-of-3 with 29 x2.
- **28-D Chamber pressure 1 (dynamic, instability).** Try Kistler sponsorship first. Recessed, RTV-coated. Rev A: AD7606 range +-5 V: full scale = 69 bar PEAK (72.52 mV/bar). IEPE 4 mA from A18; bias read back on AD7606 D.6 (R70 470k/100k) to catch a cut or shorted cable. Display only (Monitor).
- **29 Chamber pressure 2 (backup).** On 15-30 cm impulse line. Good for abort, not for instability. Rev A: Gauge sensors: the PCU adds ambient.bar_a (1.013). Voted with 28 (median of 3).
- **31 Throat wall temperature.** Abort. Blind hole in copper wall.
- **33 Injector head accelerometer.** Ask PCB/Kistler for sponsorship first. Needs IEPE conditioner. Rev A: AD7606 range +-5 V: full scale = 500 g PEAK (10 mV/g); broadband crest factor 3-5 clips at 100-165 g rms, near the 150 g rms abort limit (open item 14). IEPE bias read back on D.7 (R71). Abort channel.
- **34 Thrust load cell.** Backup = RobotShop 500 kg S-type. Calibrate with known weights.
- **35 Igniter current.** Rev A: On AFE-S3 CH3 / AFE-S5 CH2 (4:1 divider); about 0.5 V at 0 A: calibrate the zero.
- **36a Battery current.** Changed from 200 A: low pump efficiency can push >250 A. 2 channels x 2. Rev A: Read differentially (OUT - REF, 2:1 divider) on AFE-S4. 300 A abort limit, 300 ms in START (placeholder).
- **36b Battery voltage.** Generic parts. Rev A: Taps the pack after the fuse, before K1: below 30 V = broken wire / pack unplugged / fuse blown (batt.broken_below_v). AMC1311B x4 in the Electronics sheet.
- **37 Battery temperature.** Rev A: Insulated NTC (100 V), taped to each pack; Teensy A0..A3 with 10k pull-ups on A5.
- **38 LOX ESC temperature.** Rev A: On the ESC heatsink, insulated; AFE-S5 / AFE-S3 (10k pull-up to +5V_REF). The VESC CAN temperature is a third source.
- **39 Fuel ESC temperature.** Rev A: On the ESC heatsink, insulated; AFE-S5 / AFE-S3 (10k pull-up to +5V_REF). The VESC CAN temperature is a third source.
- **40 TVC servo position (feedback).** Rev A: AFE-S3 CH7 / AFE-S5 CH7 (4:1 divider). FIRE needs both within 0.5 deg of the hold angle.
- **ESC Motor controller bus voltage and temperature.** Rev A: BUS-1/2 drive the pre-charge check; TT-38/39-CAN are a third controller temperature.

## Signal conditioning and support parts

| Part | Qty | Used for | USD | Funding | Price source |
|---|---:|---|---:|---|---|
| ADS131M08 ADC (8 ch, 24-bit, 32 kSPS) | 6 | Pressures, currents, voltages, NTC | 64.56 | Buy | Mouser (research) |
| AD7606 module (8 ch, 16-bit, 200 kSPS; used at +/-5 V, 20 kSPS) | 1 | PT-28D, VT-33, 4x vibration, 2x IEPE bias (D.6, D.7) | 25 | Buy | Estimate |
| MAX31856 thermocouple board | 8 | Type K x 8 | 56 | Buy | Estimate |
| MAX31865 PT100 board (430 ohm ref) | 7 | PT100 x 7 | 42 | Buy | Estimate |
| ADS1220 board (load cells) | 3 | Thrust + 2 tank weights | 30 | Buy | Estimate |
| A18 fast conditioner: 2x IEPE 4 mA / 24 V (AC out) + 4x 5 V, R70/R71 bias dividers | 1 | 28-D + 33 | 30 | Buy | Estimate |
| PCB 482C05 IEPE conditioner (used) | 1 | 28-D + 33 | 325 | Optional | Research |
| Comparators, REF5050, op-amps, RC filters, TVS, 0.1% resistors | 1 | Speed, protection, ratiometric supply | 60 | Buy | Estimate |
| Isolated DC-DC (24 V -> 5 V, +/-15 V) | 1 | Sensor power | 60 | Buy | Estimate |
| PSRAM 8 MB for Teensy 4.1 | 1 | Data buffer | 3 | Buy | Memo 15 Nov |
| PCB manufacturing | 1 | Analog boards | 80 | Buy | Estimate |
| Connectors (GX16/M12) + shielded cable | 1 | Test site wiring | 250 | Buy | Estimate |
| Teensy 4.1 | 1 | PCU (A5 carrier) | 0 | Buy | To price |
| A5 PCU carrier parts: U2 isolated CAN transceiver (ISO1050 class), U3 TPS3431 + 100 pF C0G, U9 74LVC1G74 + 74LVC1G08, U5/U6 74HC154, U8 74AHCT125, S2 button | 1 | Watchdog, latch, chip-select decoders, CAN, servo buffer | 0 | Buy | To price |
| A20 output board: TCA9555, 2x 74HCT541 (+5V), U4 74LVC1G04, 16x BTT6050-1ERA, 2x ADS7828, 16x BZT52C5V6 + BAT54S clamps | 1 | 16 x 24 V outputs with current read-back | 0 | Buy | To price |
| A21 input board: TCA9555, 5x ISO1212, 6x TLV3201 | 1 | 10 x 24 V inputs, 6 pulse inputs | 0 | Buy | To price |
| TI AMC1311B isolation amplifier | 4 | ET-36 battery voltage x4 | 0 | Buy | To price |
| 8.192 MHz oscillator (Y1) | 1 | ADS131M08 CLKIN for all five | 0 | Buy | To price |
| 100BASE-FX media converter + 2-core multimode fiber (~1 km) | 2 | Operator link (A30, A31, W13-F) | 0 | Buy | To price |
| PS4 isolated DC-DC 5 V -> 9 V, 1 W (B0509S-1WR3) + LP2985-50 regulator (5.0 V for ISO1050 VCC2) | 1 | CAN transceiver U2 bus side, on the A5 carrier | 0 | Buy | To price |

## Links, suppliers, spares

Supplier links, backup links, link status, spares and the search words for AliExpress are in the workbook (sheets *Sensors*, *Spares*, *To find (Haci)*).
