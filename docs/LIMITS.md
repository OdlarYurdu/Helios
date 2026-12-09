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
| Values on the console | The PCU sends the values it uses to the ground station (protocol v4), so the limit lines, the near-limit colours and the *Abort limits* tab show the PCU's numbers. |

When ARM is refused, the ground station header turns red and names the
problem and the line, e.g. `⛔ LIMITS: unknown key, line 40 — ARM refused`.
The ARM button stays grey. The PCU also prints it on its USB port at boot,
and the bench firmware shows it with `status`.

## Format

```
# comment (anything after '#')
format = 1              required, must be 1
version = 7             required, 1 .. 65535: your revision number
pump.lox_krpm = 26
redline.PT-28.low = 18.2
redline.PT-28.low.ms = 20
redline.TT-37-1.bypass = 1   only TT-37-1..4: sensor not fitted, limit OFF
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
  [SEQUENCE.md](SEQUENCE.md)). The file cannot add or remove a limit, and it can
  switch off **only** the pack temperature limits (next section).

## Switching off a pack temperature limit (sensor not fitted)

No sensor has been chosen yet for the battery pack temperatures TT-37-1 … 4.
The firmware reports them as *not fitted*, and their limit needs a healthy
sensor in every state but SAFE, so **without a bypass every ARM aborts after
0.5 s** ("no healthy sensor", TT-37-1).

```
redline.TT-37-1.bypass = 1
redline.TT-37-2.bypass = 1
```

| What | Rule |
|---|---|
| Default | `0` (the limit works). Leaving the key out is the same as `0`. |
| Values | `0` or `1` only. |
| Which limits | TT-37-1, -2, -3, -4, **one key per sensor**. Any other tag is refused (`this limit cannot be switched off`) and ARM is refused. |
| What changes | The PCU skips that limit, and the sensor no longer holds back the *Abort sensors OK* check before FIRE. A fitted pack sensor without a bypass still aborts above 60 °C. |
| Where it shows | Console header: orange **BYPASS TT-37-1,2** (tooltip: full list); event log line at link-up; *Abort limits* tab row "BYPASS". PCU: a `LimitBypassed` event at boot and at **every ARM** (event log, SD log), the `LimitBypass` telemetry flag, the Limits records in the SD log; `helios1-logdecode` prints `BYPASS: …` and marks it in `_limits.csv`. |

Set it back to `0` as soon as the sensor is fitted and scaled.

## Propellant use (console only)

| Key | Built-in | Meaning |
|---|---:|---|
| `tank.lox_litres`, `tank.fuel_litres` | 6.6 | tank volume at 100 % on LT-06 / LT-09 |
| `burn.lox_lps`, `burn.fuel_lps` | 0.52 | flow in mainstage |
| `burn.chill_lox_litres` | 1.3 | LOX the chill-down uses before READY |
| `burn.start_litres` | 0.7 | used per tank from FIRE until mainstage |

The PCU does not use these. The console uses them to estimate how long a burn
the propellant above the LT-06 / LT-09 low-level limits can feed, and warns
(amber, under *Test stage*) when the burn time does not fit: with 6.6 L tanks
a 10 s burn ends in an LT-06 abort about 8 s after T0. *Set* then needs a
second click, and the READY hint repeats the warning. The numbers are
PLACEHOLDERS from the simulator's tank model until S3 (tanks) and P3/P4 (flow
at 26 krpm) confirm them; with bigger tanks, raise `tank.*_litres` and the
warning goes away.

## Errors

| Error | Example |
|---|---|
| unknown key | `pump.lox_rpm = 26` (typo), `redline.PT-01.high = 5` (no limit on PT-01) |
| not a number | `pump.lox_krpm = 26,5` (use a point), `count.countdown_ms = 10000.5` (whole ms) |
| value out of range | `pump.lox_krpm = 70` (allowed 5 .. 60), `redline.PT-28.low = 50` (sensor reads 0 .. 40) |
| key given twice | the same key on two lines |
| line is not 'key = value' | `pump.lox_krpm 26` |
| no 'format = 1' / 'version = N' line | |
| file or line too long | file over 16 kB, line over 160 characters |
| values do not fit together | see below |
| this limit cannot be switched off | `redline.PT-28.bypass = 1` (only TT-37-1..4 have a bypass) |

Checks across keys (each value in range, but together wrong):

- pre-charge fail fraction below the good fraction
- tank band low below high, and high below the tank MEOP limits (PT-04, PT-07)
- spark after the count starts and before the igniter confirm time
- pump ramp start before ramp end, first Pc check before the second (time and pressure)
- chill-down temperature colder than the LOX-too-warm limit (TT-10)
- NPSH needed for READY above the NPSH abort limit (PT-11)
- each pump set point between its underspeed and overspeed limits (ST-12, ST-19), and at or below `pump.max_krpm`, which stays under the overspeed limit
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
