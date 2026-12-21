# Bench bring-up record

One copy of this page per bring-up session: copy it to
`firmware/bench-logs/YYYY-MM-DD_<board>.md`, fill it in on the bench, commit
it. The steps are those of [BENCH.md](BENCH.md) (*Suggested order for the
first power-on*); the expected values come from there and from HEL1-ELEC-002
Rev C.5. A session is the record that a check was done on real hardware:
[docs/TESTS.md](../docs/TESTS.md) lists what the PC tests cannot show, and
[docs/OPEN_ITEMS.md](../docs/OPEN_ITEMS.md) item 5 closes with these records.

**Write what was measured, not "OK".** A failed step stops the session at
that step: fix, then repeat it in a new row.

## Session

| | |
|---|---|
| Date, place | |
| People (who did it, who checked) | |
| Bench firmware | release `v…` or commit `…` that was flashed (`git describe`) |
| PCU board | revision, serial or marking |
| A20 / A21 | revision, serial or marking |
| AFE boards S1..S5 fitted | |
| Settings file on the SD card | version and CRC as `status` prints them |
| Wiring schematic | Rev B.5 (or what the board was built to) |
| Bench supplies | 24 V: model, current limit; others |
| Instruments | scope model; multimeter model; calibration date |
| Loads | valve test load on A20; VESCs: bench supply, impeller fitted or not |

## Steps

| # | Check (BENCH.md) | Expected | Measured | Pass | By | Note |
|---|---|---|---|---|---|---|
| 0 | Board against the schematic before power | Pin map of `src/pins.h` = Rev B.5 (same pins as B.4); no shorts on the supplies | | | | |
| 1a | `status`, no 24 V: AFE-S1..S5 | All five answer, bad frames 0 | | | | |
| 1b | `status`: +5V_REF read-back | 5.00 V ± 5 % | | | | |
| 1c | `status`: AD7606 | Conversions counting; SPI mode 2 (values off by 2×: a bit lost), CONVST 20 kHz (open item 5) | | | | |
| 1d | `status`: RTD R.0–R.6, TC T.0–T.7, ADS1220 L.0–L.2 | Chips OK | | | | |
| 1e | `status`: SD card, settings file | Card found; file OK (ARM would be allowed) | | | | |
| 1f | `status`: A20 / A21 on I2C | No `Outputs lost` / `Inputs lost` | | | | |
| 1g | Unplug the ADC clock Y1 (its J1), `read`; plug it in again, `read` | Every AFE-S1..S5 channel `No data`; values back within a few seconds | | | | |
| 2a | `read`: all channels | Pressures near 0 bar, temperatures near room | | | | |
| 2b | Pull a 4–20 mA plug (name the channel) | That channel shows `Broken wire` | | | | |
| 3 | `inputs`: each switch on the operator box | Its bit changes (list each switch) | | | | |
| 4a | 24 V on, E-stop closed, VALVES on: `out` each valve | Each valve heard; list V10 V15 V8 V13 V11 V1 V4 V6 | | | | |
| 4b | Mains: `inputs` while switching V10, V15 | ZSO / ZSC follow the command | | | | |
| 5a | VESCs on a bench supply: `can` | Both online, no fault | | | | |
| 5b | `pump 1 1.5` (without impeller or with liquid), `watch ST-12-1` | Speed read ≈ 1.5 krpm; same for pump 2 / ST-19 | | | | |
| 6 | `servo 1 3`, `watch ZT-40-1`; same for servo 2 | Feedback follows, direction right | | | | |
| 7a | `wdt` right after power-on | `OK` (`TRIPPED`: U9 /PRE power-on RC too short for U3) | | | | |
| 7b | `out V10 on`, then within 5 s `wdt trip`; scope CH1 WDT_KICK (pin 5), CH2 DO_EN_HW | DO_EN_HW falls **57–69 ms** after the last kick edge and stays low; V10 off; `WATCHDOG TRIPPED` | | | | |
| 7c | `wdt`, then S2 WDT RESET, then `wdt` | `TRIPPED`, then `OK`; V10 stays off until a new `out V10 on` | | | | |
| 7d | **Every test day**, before the packs are connected: `wdt trip`, then S2 | As 7b, 7c. A shorted S2 or its capacitor would keep the latch from tripping, and `wdt` alone still reads `OK` | | | | |

Add rows for anything else checked (bus by bus, a sensor against a
reference gauge, a calibration value written into the settings file).

## Found and changed

| What was wrong | Where (board, schematic, firmware, settings) | What was changed | Commit / ECO |
|---|---|---|---|
| | | | |

## Result

- [ ] All steps passed: the PCU firmware (`pio run -e teensy41 -t upload`) may be flashed.
- [ ] Not passed: open steps and why:

Signed (who did it / who checked):
