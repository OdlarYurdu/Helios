# Sensor list — HELIOS 1

| File | What it is |
|---|---|
| [`HELIOS1_SensorList_RevA.xlsx`](HELIOS1_SensorList_RevA.xlsx) | **Sensor list Rev A (11 Dec 2026), the one to use.** Every measurement: group, quantity, range, output, part, supplier, link, price, funding, notes; the channel tags of the software in column Q. Sheets: Budget, Changes Rev A, Sensors, Electronics, Spares, To find, Legend. |
| [`SENSOR_LIST.md`](SENSOR_LIST.md) | The same list to read on GitHub, with where each channel is wired. Generated: `python3 tools/docgen/sensor_list.py` (it also checks that the list and the 78 channels of `common/src/channels.cpp` match one to one). |
| [`original/HELIOS1_SensorList_RevB.xlsx`](original/HELIOS1_SensorList_RevB.xlsx) | The team list as received, 1 Dec 2026. It was titled **Rev B**. Kept for the record. |
| [`original/HELIOS1_Electronics_Sensors_EN.pdf`](original/HELIOS1_Electronics_Sensors_EN.pdf) | "Electronics: sensors and communication", memo to management, 15 Nov 2026: why SPI and not I2C, groups A / B / C, the averaging rule. As received. |
| [`original/HELIOS1_Sensor_siyahisi_modeller_techizatcilar_qiymetler_AZ.pdf`](original/HELIOS1_Sensor_siyahisi_modeller_techizatcilar_qiymetler_AZ.pdf) | "Sensor siyahısı: konkret modellər, təchizatçılar, qiymətlər və büdcə" (AZ), the research behind the list: options per point, budget, sponsors, risks. As received. |

## Why Rev A

Each document has its own letter, so they are never mixed up:

| Document | Revision |
|---|---|
| Sensor list | **Rev A** (this folder) |
| Wiring schematic | Rev B … B.4 ([`hardware/`](../../hardware/)) |
| Electronics document HEL1-ELEC-002 | Rev C … C.4 ([`docs/electronics/`](../electronics/)) |

The team list of 1 Dec was titled Rev B. On 11 Dec it was brought in line with the
schematic and the software and renamed Rev A. Older documents and the CHANGELOG
entries before 11 Dec call it "sensor list Rev B": that is this list.

## What Rev A changed

Every change is in the sheet *Changes Rev A* of the workbook and marked `Rev A:` in
the Notes column. In short:

- **Pump speed 26 krpm** (pump team, Dec 2026), not 65–80 krpm: speed pickup 433 Hz,
  blade pass = blades × 433 Hz.
- **ID 28 PT-28 is the absolute Keller PAA-21Y**, 0–40 bar(a) (not the gauge PA-21Y);
  ID 11 / 18 (NPSH) should be absolute too, or a barometer is fitted.
- **AD7606 at ±5 V, 20 kSPS** (was ±10 V; ADXL1001 "≥ 32 kSPS"): PT-28D full scale
  69 bar peak, VT-33 500 g peak; IEPE bias read back on D.6 / D.7.
- **ID 36b battery voltage**: 49.0k / 1.00k divider **+ AMC1311B isolation amplifier**
  (the pack floats), live zero below 30 V.
- **ID 6b level points**: four 1N4148 diodes (LP-06-25 / 50 / 75 / 100) on AFE-S5.
- **New rows**: ID 40 TVC servo position (ZT-40-1/2, from the S1 team) and the VESC
  CAN channels (BUS-1/2, TT-38/39-CAN), which the software already had.
- **Electronics sheet**: the ADS131M08 run at 4 kSPS; the A18 IEPE conditioner; and the
  parts of schematic Rev B.4 that the 1 Dec list did not have (Teensy 4.1, A5 / A20 /
  A21 board parts, 4 × AMC1311B, the 8.192 MHz oscillator, the fiber link). **These are
  not priced yet**, so the budget total (USD 5,100, target 5,000) is low by their cost.
- Column Q: the channel tags of every ID (e.g. ID 36a = IT-36-1A, -1B, -2A, -2B).

## What is out of date in the two PDFs

They are kept as written. Where they differ from today:

| Paper | Says | Today |
|---|---|---|
| Memo of 15 Nov (EN) | About 55 channels | 78 channels (sensor list Rev A, groups voted) |
| | Pump 50–60 krpm, speed sensor up to 1,000 pulses/s | 26 krpm, 433 Hz |
| | Current sensor 200 A | 400 A (LEM HASS 400-S): low pump efficiency can pass 250 A |
| | Order 0–150 PSI and 0–750 PSI sensors | Order in bar: 0–10, 0–40 and 0–60 bar (0–750 PSI is 52 bar, too wide for Pc) |
| | Level sensors (6, 9) not chosen | Load cells (LT-06 / LT-09) + four LOX point diodes; sight tube on the fuel tank |
| | Two readings > 5 % apart: use "the sensible one" | Two units: mean, or the safe side when apart; three (chamber pressure): median; a warning after 0.2 s (`vote.*`, docs/SEQUENCE.md) |
| | I2C not used | Still no sensor on I2C; the A20 outputs and A21 switch inputs use it (never an abort channel) |
| | ~15 spare Teensy pins | None: the pin map is full except CAN2 (HEL1-ELEC-002 Rev C.4 §6.3) |
| Research report (AZ) | Pump 65,000+ rpm, 1,083–1,333 Hz | 26 krpm, 433 Hz |
| | AD7606 ±10 V, dynamic channels 50–100 kSPS | ±5 V, 20 kSPS |
| | IEPE source DIY (24 V + 4 mA) | A18 conditioner + bias read-back (R70 / R71) |
| | ID 35 ACS712 / ACS724 | ACS724 (Pololu 4044) |
| | ID 36 divider only | Divider + AMC1311B isolation amplifier |
| | Chamber static PA-21Y | PAA-21Y (absolute) |
| | Budget "real" plan ≈ USD 5,530 | Rev A plan USD 5,100 before the Rev B.4 parts that are not priced yet |
