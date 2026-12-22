# Bench test firmware

For the **first power-on of the PCU**: check each chip, sensor and output one
at a time from a terminal, before the real firmware runs a sequence.

It is a separate build. It has **no sequencer and no operator link**: it
cannot ARM, pressurize or fire, whatever is typed.

## Flash and connect

```bash
cd firmware
pio run -e bench -t upload           # bench firmware
pio device monitor                   # or any serial terminal on the Teensy USB port
```

Type `help`. When the bench work is done, flash the PCU firmware again:
`pio run -e teensy41 -t upload`.

## Commands

| Command | What it does |
|---|---|
| `status` | AFE-S1..S5 (ADS131M08: answers? frames, bad frames), AD7606 conversions, IEPE bias of PT-28D / VT-33 (D.6 / D.7, OK / SHORT / OPEN), +5V_REF read-back, MAX31865 R.0–R.6, MAX31856 T.0–T.7, ADS1220 L.0–L.2, SD card, limits file (would the PCU allow ARM?), Ethernet cable, VESC 1/2, actuator health (A20/A21 lost, open load), watchdog kicks |
| `read` / `read PT-28` | All 78 channels, or one: value, unit, health |
| `watch PT-04` | One channel 5 times a second. Any typed line stops it. |
| `inputs` | The 11 discrete inputs: valve position switches, K1/K2 aux, E-stop chain, ARM key, VALVES and IGNITER switches, WDT OK (U9 latch) |
| `can` | VESC 1 and 2: speed, currents, voltage, temperatures, fault |
| `out V10 on` / `out V10 off` | One output. Allowed: V10 V15 V8 V13 V11 V1 V4 V6 KP1 KP2 HL1 HA1 OUT15 |
| `pump 1 2.5` | Pump 1 (LOX) or 2 (fuel) at up to 3 krpm; `pump 1 0` stops |
| `servo 1 -4` / `servo 1 off` | TVC servo 1 or 2 to an angle, ±10° at most |
| `wdt` | Watchdog latch U9 (WDT OK on = armed, off = tripped) and the kick counters |
| `wdt trip` | Stops kicking U3 until the latch trips (or 500 ms: FAIL), then kicks again and switches everything off. Watchdog trip test, ELEC-002 §7.5 step 7. **NO RESULT**: A21 stopped answering, so the latch could not be read: repair A21 and repeat |
| `stop` or an empty line | Everything off at once (also cancels a running `wdt trip`) |

## Safety rules (built in, tested on the PC)

- **E1 igniter, K1 and K2 contactors are locked off.** Closing a contactor
  without the pre-charge sequence can weld it; test the VESCs from a
  current-limited bench supply.
- **A pump and its pre-charge relay are never on together** (pump 1 ↔ KP1,
  pump 2 ↔ KP2): the motor current would go through the pre-charge resistor.
  Stop the pump first, or switch the relay off first.
- Every output switches itself off after **5 s**.
- Pumps: at most **3 krpm** for at most **3 s** (a dry pump must not spin fast).
- Servos: at most **±10°**, released after **10 s**. While a pump or servo
  test runs, both TVC servos are powered (the other one holds 0°).
- The hardware still decides: an output only gets power with the E-stop
  chain closed and its supply switch on (`out` says so when it has none).
- The 1 ms loop kicks the watchdog U3, so a hang drops every output and the
  U9 latch keeps them off until S2 WDT RESET (input `WDT OK` shows it).

## Suggested order for the first power-on

1. Without 24 V: `status` — all five AFE boards answer, +5V_REF reads
   5.00 V ± 5 %, AD7606 counts, RTD/TC/ADS1220 chips OK, SD card found,
   limits file OK, no `Outputs lost` / `Inputs lost` (A20 / A21 answer on I2C).
   Unplug the ADC clock Y1: every AFE channel must read `No data` (the chips
   still answer on SPI, with their last value); plug it in again.
2. `read`: values plausible (pressures near 0 bar, temperatures near room).
   Pull a 4–20 mA plug: that channel must show `Broken wire`.
3. `inputs`: work each switch on the operator box and see its bit change.
4. 24 V on, E-stop closed, VALVES switch on: `out` each valve, listen for it,
   check ZSO/ZSC on the mains with `inputs`.
5. VESCs on a bench supply: `can` shows both online; `pump 1 1.5` without the
   impeller (or with liquid), watch `ST-12-1`.
6. TVC: `servo 1 3`, `watch ZT-40-1`.
7. Watchdog trip test (ELEC-002 §7.5 step 7). Right after power-on `wdt`
   must show `OK`; if it shows `TRIPPED`, the power-on RC on U9 /PRE is too
   short for U3. Scope: CH1 WDT_KICK (pin 5), CH2 DO_EN_HW. Valve test load
   on A20, VALVES switch on. `out V10 on`, then within 5 s `wdt trip`.
   DO_EN_HW must fall 57-69 ms after the last kick edge and stay low; V10
   goes off; the shell prints `WATCHDOG TRIPPED`. `wdt` shows `TRIPPED`.
   Press S2 WDT RESET: `wdt` shows `OK`, and V10 stays off until a new
   `out V10 on`. A `FAIL` line means U3, U9 or the WDT OK wire is wrong: do
   not flash the PCU firmware until it is fixed. Repeat `wdt trip` at the
   start of every test day: a shorted S2 or its capacitor keeps the latch
   from tripping, and `wdt` alone still shows `OK`.
8. I2C fault (needs the S2 test above to pass first). Valve test load on
   A20, VALVES switch on, `out V10 on`. Short SDA (Teensy pin 18, or SDA on
   the A20 connector) to 0 V through a 100 Ω resistor for about 1 s, then
   remove it. While shorted, `status` shows `Outputs lost` and `Inputs lost`
   (A20 and A21 share the bus) and V10 goes off (DO_EN low). There must be
   **no** `WATCHDOG TRIPPED`: after the short `wdt` shows `OK` and `Outputs
   lost` clears within a second (V10 may come on again until its 5 s limit:
   the bench still wants it; the PCU firmware has aborted by then and wants
   all off). A tripped latch here means the I2C transfers still block the
   loop: do not flash the PCU firmware.

Record each session in a copy of [BENCH_LOG.md](BENCH_LOG.md) (the same
steps with their expected values, a column for what was measured, the
firmware, boards and instruments used), kept in `firmware/bench-logs/`.

The pin map in `src/pins.h` is the one of the wiring schematic Rev B.5 (same pins as B.4)
([`hardware/`](../hardware/)): check the board against the schematic before
step 1. If A20 is not answering, DO_EN stays low and `out` switches nothing.
