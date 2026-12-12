# Settings file (SD card)

**Every setting of the stand is in one text file**: abort limits and the
states they work in, sequence timings, pump speeds, sensor ranges, nominal
bands, PCU hardware constants and the PCU's IP address. It is
**`helios1-limits.txt`** in the SD card's top folder. The PCU reads it at
power-on; the console reads the same file with `--limits`.
The example with today's values is [`config/helios1-limits.txt`](../config/helios1-limits.txt):
open it in any text editor, every key has a comment with its unit and allowed
range.

## Rules

| What | Rule |
|---|---|
| When it is read | **Once, at power-on.** To change a value: edit the file, raise `version`, restart the PCU. |
| Locked | From then on nothing can change the values. The sequencer also refuses new limits outside SAFE. |
| No card / no file | **ARM refused.** The built-in values still watch the stand in SAFE. |
| Any error in the file | **ARM refused.** The PCU uses the built-in values, never half of the file. |
| A key left out | Keeps its built-in value. |
| Text encoding | Plain ASCII. A file saved by Windows Notepad as "UTF-8 with BOM" is fine (the 3 BOM bytes at the start are skipped). |
| Size | At most 64 kB, lines at most 160 characters. The full example is about 31 kB. |
| Which file is in use | The ground station header shows `Limits: file v7 · CRC 1A2B3C4D`. The CRC changes with any edit, even a comment. |
| Values on the console | The PCU sends everything it uses to the ground station (protocol v6: keys, limits, ranges, pressure references, nominal bands), so the limit lines, the colours, the *All channels* and *Abort limits* tabs show the PCU's numbers. |
| PCU address | `net.pcu_ip`. The console uses it when started with `--limits <file>` and without `--pcu`. |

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
redline.PT-28.low.states = MAINSTAGE
redline.IT-36-1.high.start_ms = 300   hold time in START only
redline.TT-37-1.bypass = 1   only TT-37-1..4: sensor not fitted, limit OFF
range.PT-28 = 0 .. 40
range.PT-28.reference = gauge
nominal.PT-28 = 19 .. 21
nominal.PT-28.states = MAINSTAGE
net.pcu_ip = 10.10.0.10
```

- One `key = value` per line. Spaces around `=` do not matter. Windows
  line ends (CR LF) are fine. Decimal point, not comma. Decimal only: a hex
  number (`0x1A`) is refused as a bad number (the C library would read it as 26).
- Every key has an allowed range; it is written in the comment above the key
  in the example file.
- **Redundant sensors** (sensor list Rev A) are voted as a group: two units
  (PT-07-1 / PT-07-2, ST-12-1 / ST-12-2, IT-36-1A / IT-36-1B, …) or three
  (chamber pressure PT-28, PT-29-1, PT-29-2). A limit key uses the **group
  tag** (`redline.PT-07.high`, `redline.IT-36-1.high`, `redline.PT-28.low`);
  the first unit's tag is accepted as the same key. Ranges, references and
  nominal bands are per sensor (`range.PT-07-2`). The example file lists
  each group's units above its limits.

| Section in the file | Keys | Used by |
|---|---|---|
| Pumps | `pump.lox_krpm`, `pump.fuel_krpm` (set points), `pump.design_krpm` (impeller design speed, test model), `pump.max_krpm` (VESC clamp), `pump.stopped_krpm` | PCU |
| Link, pre-charge, pressurize, chill-down, count, start, TVC, shutdown | sequence timings and thresholds ([SEQUENCE.md](SEQUENCE.md)) | PCU |
| Propellant use | `tank.*_litres`, `burn.*` (next sections) | console only |
| PCU hardware | `pump.pole_pairs`, `pump.speed_pulses_per_rev`, `vesc.lox_can_id`, `vesc.fuel_can_id`, `flow.ft21_1_pulses_per_litre`, `flow.ft21_2_pulses_per_litre`, `tvc.center1_us`/`2`, `tvc.us_per_deg1`/`2` (negative = servo mirrored), `tvc.fb1_v_minus10` … `tvc.fb2_v_plus10` (ZT-40 feedback calibration), `io.is_amps_per_volt`, `io.open_load_ma`, `io.is_fault_v` (A20 current read-back) | PCU drivers |
| Signal conditioning | `adc.loop_shunt_ohms`, `adc.ratio_divider`, `hall.it36_*`, `hall.it35_*`, `batt.divider`, `batt.broken_below_v`, `ntc.*`, `lp06.wet_above_v`, `dyn.*`, `loadcell.*` (next sections) | PCU drivers |
| Redundant sensors | `vote.tolerance_pct`, `vote.tolerance_span_pct`, `vote.warn_ms` | PCU, console |
| Pressure reference and calculated flow | `ambient.bar_a`, `ft14.cda_mm2`, `density.lox_kg_m3`, `density.fuel_kg_m3`, `ft14.check_pct`, `ft14.check_window_ms` | PCU |
| Network | `net.pcu_ip` (the UDP ports stay fixed: PCU 5005, console 5006) | PCU, console |
| Abort limits | `redline.TAG.low` / `.high`, `.ms`, `.start_ms`, `.states`, `.bypass` | PCU |
| Channels | `range.TAG`, `range.TAG.reference`, `nominal.TAG`, `nominal.TAG.states` | PCU, console |

### Abort limits

- `redline.TAG.low` / `.high`: the limit, inside the sensor's range (`range.TAG`).
- `.ms`: how long the value must be out of limits (1 .. 5000 ms). Counted in
  milliseconds of PCU time, not loop passes, so a late loop pass does not
  make it longer (since v0.9.11).
- `.start_ms`: the same, but only in START (0 = use `.ms`; 0 .. 5000 ms).
  Built in for the battery current IT-36: 300 A, 300 ms in START (the pumps
  draw over 250 A while they spin up), 50 ms in every other state.
  PLACEHOLDER until EL sets it.
- `.states`: the states the limit is active in, by name, separated by spaces
  or commas, or `ALL`: `SAFE ARMED PRESSURIZE CHILLDOWN READY TERMINAL IGNITION
  START MAINSTAGE SHUTDOWN PURGE SAFING`. Built-in states: [SEQUENCE.md](SEQUENCE.md).
- The file cannot add or remove a limit, and it can switch off **only** the
  pack temperature limits (next section).

### Channels: sensor range and nominal band

- `range.TAG = min .. max`: the sensor range. For a 4-20 mA transmitter
  **the PCU scales with it** (min at 4 mA, max at 20 mA), and for a
  0.5-4.5 V ratiometric one (min at 0.5 V, max at 4.5 V): it must match the
  transmitter that is fitted. Other channels: the range the console draws.
  Every abort limit must lie inside it.
- `range.TAG.reference = gauge | absolute` (pressure channels only): what
  the transmitter measures. A channel in bar(a) (PT-11, PT-18, PT-28/29)
  with a gauge sensor gets `ambient.bar_a` added; a channel in bar(g) with an
  absolute sensor gets it taken off. Built-in: `absolute` for PT-28 (Keller
  PAA-21Y, wiring Rev B.2), `gauge` for all others (PLACEHOLDER: check each
  datasheet; PT-11 / PT-18 should be ordered absolute for NPSH). The console
  shows it in the *Range* tooltip. Set it wrong and the value is 1 atm off: a
  gauge sensor set as `absolute` reads **low** (a low limit trips early, a
  high limit late), an absolute one set as `gauge` reads **high**. A test
  covers the first case (PT-04: the tanks never reach their band, pressurize
  times out).
- `ambient.bar_a` (0.8 .. 1.1, built-in 1.013): the air pressure. A
  barometric sensor replaces it later.
- `nominal.TAG = low .. high` (or `none`) and `nominal.TAG.states`: where the
  value should be in those states. **Console only, never an abort.** When a
  channel stays outside its band for 0.5 s, the console shows its value in
  amber (diagram, *All channels* tab), the header shows `⚠ PT-13 off nominal`
  and the event log gets a warning line; another line when it is back. The
  first 2 s after each state change are not checked (the plant is still
  settling, e.g. TT-16 at mainstage start). The built-in bands are
  PLACEHOLDERS (±10 % of the design point, pumps and Pc ±5 %) until the owners set them.
  The band also quiets the console's "close to a limit" amber: a value inside
  its active band is never shown as close to a limit.

## Redundant sensors (vote)

| Units healthy | Value the PCU uses |
|---|---|
| 3 (chamber pressure) | the **median**: one unit stuck at 0 or full scale changes nothing |
| 2 that agree | their mean |
| 2 that disagree | the **safe side** for that limit: the higher one for an upper limit (MEOP, overspeed), the lower one for a lower limit (Pc floor, NPSH) |
| 1 | that one |
| 0 | none: **abort "no healthy sensor"** where the limit is active |

Two units *disagree* when they are further apart than `vote.tolerance_pct`
(5 %) of their mean **and** than `vote.tolerance_span_pct` (1 %) of the
sensor range (so two idle sensors near 0 do not disagree). A group that
stays apart for `vote.warn_ms` (200 ms) raises a warning: event
*PairDisagree* (group and spread), the `PairWarning` telemetry flag and a
bit per group; the console marks the group amber (*All channels*, column
*Group*) and the diagram shows `≠`. It clears after the units agree for as
long again. A warning only; the abort uses the voted value. PLACEHOLDER
values.

## Signal conditioning (PCU drivers)

The parts of the AFE boards in the wiring schematic Rev B.4 ([`hardware/`](../hardware/));
see [firmware/SENSORS.md](../firmware/SENSORS.md) for how each signal is read.

| Keys | Built-in | Sensors |
|---|---|---|
| `adc.loop_shunt_ohms` | 56 Ω | 4-20 mA transmitters (21 mA = 1.18 V) |
| `adc.ratio_divider` | 0.25 | 0.5-4.5 V ratiometric sensors: below 0.25 V *wire broken*, above 4.75 V *short* |
| `hall.it36_zero_v`, `_v_per_a`, `_divider` | 0 V (read differentially), 1.5625 mV/A, 0.5 | IT-36 battery current, LEM HASS 400-S |
| `hall.it35_zero_v`, `_v_per_a`, `_divider` | 0.5 V, 0.2 V/A, 0.25 | IT-35 igniter current, ACS724 0-20 A |
| `batt.divider` | 0.02 | ET-36 battery voltage (50.4 V = 1.008 V) |
| `batt.broken_below_v` | 30 | ET-36 live zero: below it = broken wire, pack unplugged or fuse blown (a 12S pack never reads under ~36 V; the divider taps the pack after the fuse, before K1). 0 = off |
| `ntc.r25_ohms`, `ntc.beta`, `ntc.pullup_ohms` | 10 kΩ, 3950 K, 10 kΩ | TT-37 (Teensy A0..A3, 3.3 V) and TT-38/39 (AFE) NTCs |
| `ntc.excite_v`, `ntc.divider`, `ntc.load_ohms` | 5 V, 0.25, 40 kΩ | TT-38/39 on the AFE: +5V_REF excitation (the S3 read-back replaces it when healthy), 4:1 divider, the divider's 40 kΩ in parallel with the NTC. The file is refused when an NTC at the bottom of its range could not be told from an open wire. |
| `lp06.wet_above_v` | 0.80 V (0 = not fitted) | LP-06 point levels (1N4148 at 100 µA): wet (cold) at or above this forward voltage. PLACEHOLDER: set in LN2. |
| `dyn.pt28d_mv_per_bar` | 72.52 mV/bar | PT-28D dynamic chamber pressure (PCB 113B24), AD7606 |
| `dyn.vt33_mv_per_g`, `dyn.adxl_mv_per_g` | 10, 20 mV/g | VT-33 (PCB 352A60), VT-12/19 (ADXL1001), AD7606 |
| `dyn.iepe_bias_divider` | 0.162 | IEPE bias read-back (wiring Rev B.3): AD7606 volts per bias volt on D.6 (PT-28D) / D.7 (VT-33). R70 / R71 470 kΩ / 100 kΩ with the AD7606's 1 MΩ input. **Measure on the bench.** |
| `dyn.iepe_short_below_v`, `dyn.iepe_open_above_v` | 3 V, 20 V | IEPE bias below the first = *Short*, above the second = *Broken wire* (open input sits at the 24 V compliance, ~22–23 V). 0 = that check off; the file is refused unless short < open. **PLACEHOLDERS** until the sensor datasheets (bias typ. 8–12 V). |
| `loadcell.lt06_empty_mvv`, `_full_mvv` (and `lt09_`) | 0, 0 (= *not fitted*) | LT-06 / LT-09 tank weight, ADS1220: 0 % at empty, 100 % at full. Measure on the stand. |
| `loadcell.wt34_zero_mvv`, `loadcell.wt34_kn_per_mvv` | 0, 2.4517 kN per mV/V | WT-34 thrust (500 kg cell at 2 mV/V) |
| `flow.ft21_1_pulses_per_litre`, `flow.ft21_2_pulses_per_litre` | 0 = not fitted | FT-21-1 / FT-21-2 K factors (each calibrated with ethanol) |

The ADS131M08 reads ±1.2 V: the file is refused (*values do not fit
together*) when a sensor's top would not fit after its divider.

## A20 output stage (PCU drivers)

| Keys | Built-in | Meaning |
|---|---|---|
| `io.is_amps_per_volt` | 1.25 A/V | load current per volt on a switch's 1.2 kΩ IS resistor (k_ILIS / 1.2 kΩ; BTT6050-1ERA k_ILIS 1500 typ). PLACEHOLDER: measure |
| `io.open_load_ma` | 20 mA | an output on for 200 ms that draws less reports *open load* (report only) |
| `io.is_fault_v` | 2.4 V | IS at or above this reports a switch fault or ≥ 3 A (report only; a fault drives IS to the clamp, full scale) |

A20 not answering on I2C is not a setting: it always drops DO_EN and aborts
([SEQUENCE.md](SEQUENCE.md), *Output stage lost*).

## FT-14: calculated LOX flow

FT-14 has no flow meter (sensor list Rev A): the PCU calculates it from the injector drop,
`Q = CdA · sqrt(2 · (PT-15 + ambient − Pc) / ρ)`, with `ft14.cda_mm2`
(16 mm², tuned so the stand model gives 0.52 L/s at the design point) and
`density.lox_kg_m3` (1140). Pc is the PT-28 group median. Without a healthy
PT-15 or Pc it reads *stale*. In MAINSTAGE the PCU compares it with the fall
of the LT-06 level over `ft14.check_window_ms` (1 s): more than
`ft14.check_pct` (20 %) apart gives a *FlowMismatch* warning (never an
abort). Measure CdA with water on the injector before a hot fire.

## Switching off a pack temperature limit (sensor not fitted)

The battery pack temperatures TT-37-1 … 4 are NTCs on the Teensy (A0..A3).
Their limit needs a healthy sensor in every state but SAFE, so while a pack
has no sensor fitted (open input: *wire broken*) **every ARM aborts after
0.5 s** ("no healthy sensor", TT-37-1). For that case only, one limit can be
switched off:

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
PLACEHOLDERS until S3 (tanks) and P3/P4 (flow
at 26 krpm) confirm them; with bigger tanks, raise `tank.*_litres` and the
warning goes away.

## Errors

| Error | Example |
|---|---|
| unknown key | `pump.lox_rpm = 26` (typo), `redline.PT-01.high = 5` (no limit on PT-01) |
| not a number | `pump.lox_krpm = 26,5` (use a point), `count.countdown_ms = 10000.5` (whole ms), `range.PT-13 = 0 - 60` (use `..`), `net.pcu_ip = 10.10.0`, `range.PT-28.reference = relative` |
| unknown key (since sensor list Rev A) | `redline.PT-29-1.low = 18` (a group member: use the group tag `PT-28`), `range.TT-24.reference = gauge` (not a pressure) |
| value out of range | `pump.lox_krpm = 70` (allowed 5 .. 60), `redline.PT-28.low = 50` (sensor reads 0 .. 40), `range.PT-13 = 60 .. 0`, `ambient.bar_a = 1.5` |
| key given twice | the same key on two lines |
| line is not 'key = value' | `pump.lox_krpm 26` |
| no 'format = 1' / 'version = N' line | |
| file or line too long | file over 64 kB, line over 160 characters |
| values do not fit together | see below |
| this limit cannot be switched off | `redline.PT-28.bypass = 1` (only TT-37-1..4 have a bypass) |
| not a state name | `redline.PT-28.low.states = MAIN` (use `MAINSTAGE`) |

Checks across keys (each value in range, but together wrong):

- pre-charge fail fraction below the good fraction
- tank band low below high, and high below the tank MEOP limits (PT-04, PT-07)
- each sensor's top inside the ADC's ±1.2 V after its shunt or divider (`adc.*`, `hall.*`, `batt.divider`, `ntc.*`)
- spark after the count starts and before the igniter confirm time
- pump ramp start before ramp end, first Pc check before the second (time and pressure)
- chill-down temperature colder than the LOX-too-warm limit (TT-10)
- NPSH needed for READY above the NPSH abort limit (PT-11)
- each pump set point between its underspeed and overspeed limits (ST-12, ST-19), and at or below `pump.max_krpm`, which stays under the overspeed limit
- "pumps stopped" speed below both pump set points
- TVC hold angle ± tolerance inside the servo position sensor range (ZT-40-1, ZT-40-2), and its servo pulse inside 1000 .. 2000 µs
- `tvc.us_per_deg1`/`2` at least 1 (or -1); feedback volts at -10° and +10° at least 0.1 V apart
- VESC CAN ids different from each other and not 100 / 101 (the PCU's own ids)
- ZT-40 feedback volts at ±10° inside 0.25 .. 4.5 V (inside the pot's healthy band)
- every abort limit inside its sensor range (`redline.TAG.side inside range.TAG`)
- a pressure limit the ambient correction would hide (`redline.TAG.side vs ambient.bar_a`): a gauge sensor on a bar(a) channel never reads under `ambient.bar_a`, so a low limit there must be above it; an absolute sensor on a bar channel never reads over its top minus `ambient.bar_a`
- a nominal band needs both lines: `nominal.TAG = low .. high` (low below high) and `nominal.TAG.states`

## Write a fresh file

```bash
./build/helios1-logdecode --write-limits my-limits.txt     # the built-in values
./build/helios1-ground --limits my-limits.txt              # see its values in the console
```

Without a card (or without the file) the PCU logs nothing and refuses ARM.

## Changing the built-in values

Edit `common/include/helios/config.h`, `common/src/redlines.cpp`,
`common/src/channels.cpp` (ranges) or `kNominalBands` in `common/src/limits.cpp`, then
regenerate the example file so it matches (a test checks this):

```bash
./build/helios1-logdecode --write-limits config/helios1-limits.txt
```

New keys go in the key table in `common/src/limits.cpp` (`kLimitsMaxKeys` = 128:
the PCU sends them all in one page).
