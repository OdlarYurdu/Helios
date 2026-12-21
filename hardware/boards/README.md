# HELIOS 1 board schematics (Rev A.1, 16 Dec 2026; AFE boards Rev A.2, 21 Dec 2026)

The system schematic (`hardware/wiring`, Rev B.5) shows every board as one block.
This folder shows what is **on** each custom board, part by part: every resistor,
capacitor, filter, clamp and decoupling capacitor, with value, rating and package.
Footprints are not chosen yet (board type not decided); the BOM gives the
package size each value was picked for.

Each board folder holds:

| File | What |
|---|---|
| `<board>.pdf` | the drawing to build from: page 1 = notes and why, then one page per section |
| `<board>_BOM.csv` | parts list: Qty, References, Part, Value, Rating / package (`DNP` = leave the place empty) |
| `<board>.kicad_sch`, `<board>_pN.kicad_sch`, `<board>.kicad_pro` | the KiCad 10 project |

| Board | System block(s) | What it does | Fitted parts |
|---|---|---|---|
| [A5](A5/A5.pdf) | A5, U2, U3, U5, U6, U8, U9, PS4, J1, S2 | PCU carrier: Teensy 4.1, isolated CAN, watchdog + latch, SPI1 chip-select decoders, servo buffer, power-on pull-ups/downs, supply monitors, NTC inputs, Ethernet kit | 104 |
| [A20](A20/A20.pdf) | A20 | 16 protected 24 V high-side outputs (BTT6050) with current read-back | 279 |
| [A21](A21/A21.pdf) | A21 | 10 x 24 V inputs (ISO1212), WDT_OK, 6 pulse inputs (TLV3201) | 134 |
| [A11](A11/A11.pdf), [A12](A12/A12.pdf), [A13](A13/A13.pdf), [A17](A17/A17.pdf) | AFE-S1, S2, S3, S5 | ADS131M08 front end, 3-terminal channels. **One PCB**, four populations (see each PDF's channel table) | 82-94 |
| [A16](A16/A16.pdf) | AFE-S4 | ADS131M08 front end, differential channels (HASS 400-S, ET-36) | 103 |
| [ET-36](ET-36/ET-36.pdf) | ET-36-1A, -1B, -2A, -2B | isolated battery voltage (AMC1311B), build 4 | 18 |
| [A18](A18/A18.pdf) | A18, R70, R71 | IEPE 4 mA supplies, ADXL1001 supplies, IEPE bias dividers | 45 |
| [A14](A14/A14.pdf) | A14 | 8 x MAX31856 type K thermocouple | 78 |
| [A15](A15/A15.pdf) | A15 | 7 x MAX31865 PT100 (3-wire / 4-wire jumpers) | 69 |
| [A19](A19/A19.pdf) | A19-1, -2, -3 | ADS1220 load-cell board, build 3 | 20 |
| [U7](U7/U7.pdf) | U7 | +5V_REF 100 mA (REF5050 + OPA197 + BCP56, current limit) | 18 |
| [Y1](Y1/Y1.pdf) | Y1 | 8.192 MHz ADC master clock | 6 |
| [PS3](PS3/PS3.pdf) | PS3 | +3V3_A regulator | 7 |

Bought, not drawn here: A10 (AD7606 module: range +-5 V with RANGE low and serial
mode, HEL1-ELEC-002 sec. 6.2.1; VDRIVE 3.3 V, sheet PCU note 11), PS1 / PS2 DC-DC modules, FB1 fuse block, the
media converters A30 / A31, the ESCs A1 / A2, the PJRC Ethernet kit (on A5).

## How it is made and checked

`tools/boards/boards.py` describes every board in Python and writes these files
(`tools/boards/parts.py` holds the symbols; every pin number there names the
datasheet or reference design it comes from). Do not edit the KiCad files by
hand: change the script and run

    python3 tools/boards/boards.py          # all boards (add --pdf for the PDFs)
    python3 tools/boards/boards.py --check  # what CI runs

The checks:

1. every pin of every part is on a net or marked not connected; no net has a lone pin;
2. the connector pins of each board carry exactly the pin names of its block in the
   system netlist (so a cable from the system drawing plugs into the right pin);
3. on the A5 carrier, every pin of the ten system blocks on it is on the **same net**
   as in the system schematic, and every net that leaves the PCU reaches a connector;
4. KiCad's own netlist of the drawing equals the description, pin by pin, and ERC is
   clean (needs `kicad-cli` 10; CI has no KiCad, so CI runs checks 1-3 and 5);
5. the committed files are exactly what the script writes.

## Before building: check on the bench

- **B0509S pinout** (A5 PS4, ET-36 PS1): SIP-4 pins as in the Mornsun datasheet of the
  part you buy (1 GND, 2 Vin, 3 0V, 4 +Vo assumed).
- **Analog input impedance** of the ADS131M08 (330 kOhm): ~2.8 % low on 4:1 dividers.
  Ratiometric channels cancel it; calibrate 4-20 mA, NTC, diode and HASS channels end to end.
- **SPI1 at 20 MHz** through the cables: look at SCLK at the farthest AFE board.
- **AFE boards from revision A.2 only** (A11, A12, A13, A16, A17; 21 Dec 2026). In A.1 the BAV99
  input clamps sat in front of the 1k filter resistor: a shorted 4-20 mA transmitter pushed tens of
  mA into AVDD, more than the 330R bleeder takes, over the 3.9 V maximum of the ADS131M08.
- **4-20 mA short test** (AFE loop channels): 5 s short, shunt value afterwards within 0.1 %, AVDD < 3.6 V.
- **U7 short circuit**: Q1 copper area >= 4 cm2; check its temperature with +5V_REF shorted.
- **Y1 clock** to five AFE boards: no double edges at the last board.
- **LM334 (A18)** is rated 0-70 C: A18 stays inside the PCU box.
- **A15 jumpers** must match firmware `rtdThreeWire = 0x45` (CH0, CH2, CH6 3-wire).
- **A14**: keep each thermocouple terminal next to its chip (cold junction).
