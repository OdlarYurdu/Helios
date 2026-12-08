# Limits file (SD card)

The PCU takes its abort limits, sequence timings and pump speeds from a text
file on its SD card: **`helios1-limits.txt`** in the card's top folder.
The example with today's values is [`config/helios1-limits.txt`](../config/helios1-limits.txt).

## Rules

| What | Rule |
|---|---|
| When it is read | **Once, at power-on.** To change a limit: edit the file, raise `version`, restart the PCU. |
| Locked | From then on nothing can change the limits. The sequencer also refuses new limits outside SAFE. |
| No card / no file | **ARM refused.** The built-in limits still watch the stand in SAFE. |
| Any error in the file | **ARM refused.** The PCU uses the built-in values, never half of the file. |
| A key left out | Keeps its built-in value. |
| Text encoding | Plain ASCII. A file saved by Windows Notepad as "UTF-8 with BOM" is fine (the 3 BOM bytes at the start are skipped). |
| Which file is in use | The ground station header shows `Limits: file v7 · CRC 1A2B3C4D`. The CRC changes with any edit, even a comment. |

When ARM is refused, the ground station header turns red and names the
problem and the line, e.g. `⛔ LIMITS: unknown key, line 40 — ARM refused`.
The ARM button stays grey. The PCU also prints it on its USB port at boot,
and the bench firmware shows it with `status`.

## Format

```
# comment (anything after '#')
format = 1              required, must be 1
version = 7             required, 1 .. 65535: your revision number
pump.lox_krpm = 46
redline.PT-28.low = 18.2
redline.PT-28.low.ms = 20
```

- One `key = value` per line. Spaces around `=` do not matter. Windows
  line ends (CR LF) are fine.
- Every key has an allowed range; it is written in the comment above the key
  in the example file.
- `redline.TAG.low` / `.high`: the limit, inside the sensor's range.
  `.ms`: how long the value must be out of limits (1 .. 5000 ms).
  For a sensor pair (PT-04-1 / PT-04-2, PT-07-1 / PT-07-2, PT-28 / PT-29)
  use the first tag.
- The states a limit is active in are fixed in the firmware (see
  [SEQUENCE.md](SEQUENCE.md)). The file cannot add, remove or switch off a limit.

## Errors

| Error | Example |
|---|---|
| unknown key | `pump.lox_rpm = 46` (typo), `redline.PT-01.high = 5` (no limit on PT-01) |
| not a number | `pump.lox_krpm = 46,5` (use a point), `count.countdown_ms = 10000.5` (whole ms) |
| value out of range | `pump.lox_krpm = 70` (allowed 5 .. 50), `redline.PT-28.low = 50` (sensor reads 0 .. 30) |
| key given twice | the same key on two lines |
| line is not 'key = value' | `pump.lox_krpm 46` |
| no 'format = 1' / 'version = N' line | |
| file or line too long | file over 16 kB, line over 160 characters |
| values do not fit together | see below |

Checks across keys (each value in range, but together wrong):

- pre-charge fail fraction below the good fraction
- tank band low below high, and high below the tank MEOP limits (PT-04, PT-07)
- spark after the count starts and before the igniter confirm time
- pump ramp start before ramp end, first Pc check before the second (time and pressure)
- chill-down temperature colder than the LOX-too-warm limit (TT-10)
- NPSH needed for READY above the NPSH abort limit (PT-11)
- each pump set point between its underspeed and overspeed limits (ST-12, ST-19)
- "pumps stopped" speed below both pump set points
- TVC hold angle ± tolerance inside the servo position sensor range (ZT-40-1, ZT-40-2)

## Try it in the simulator

```bash
./build/helios1-sim --limits config/helios1-limits.txt       # like the PCU
./build/helios1-sim --write-limits my-limits.txt             # a fresh file with the built-in values
```

Without `--limits` the simulator uses the built-in limits (the header shows
`Limits: built-in`). The simulator fault **SD card missing** shows what the
PCU does without a card: no log, ARM refused.

## Changing the built-in values

Edit `common/include/helios/config.h` or `common/src/redlines.cpp`, then
regenerate the example file so it matches (a test checks this):

```bash
./build/helios1-sim --write-limits config/helios1-limits.txt
```

New keys go in the key table in `common/src/limits.cpp`.
