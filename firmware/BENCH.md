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
| `status` | Each ADS131M08 (answers? frames, bad frames), MAX31865 1–6, MAX31856 1–6, SD card, limits file (would the PCU allow ARM?), Ethernet cable, VESC 1/2, watchdog kicks |
| `read` / `read PT-28` | All 53 channels, or one: value, unit, health |
| `watch PT-04-1` | One channel 5 times a second. Any typed line stops it. |
| `inputs` | The 10 discrete inputs: valve position switches, K1/K2 aux, E-stop chain, ARM key, VALVES and IGNITER switches |
| `can` | VESC 1 and 2: speed, currents, voltage, temperatures, fault |
| `out V10 on` / `out V10 off` | One output. Allowed: V10 V15 V8 V13 V11 V1 V4 V6 KP1 KP2 HL1 HA1 OUT15 |
| `pump 1 2.5` | Pump 1 (LOX) or 2 (fuel) at up to 3 krpm; `pump 1 0` stops |
| `servo 1 -4` / `servo 1 off` | TVC servo 1 or 2 to an angle, ±10° at most |
| `stop` or an empty line | Everything off at once |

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
- The 1 ms loop kicks the watchdog U3, so a hang drops every output.

## Suggested order for the first power-on

1. Without 24 V: `status` — all four ADCs answer, RTD/TC chips OK, SD card
   found, limits file OK.
2. `read`: values plausible (pressures near 0 bar, temperatures near room).
   Pull a 4–20 mA plug: that channel must show `Broken wire`.
3. `inputs`: work each switch on the operator box and see its bit change.
4. 24 V on, E-stop closed, VALVES switch on: `out` each valve, listen for it,
   check ZSO/ZSC on the mains with `inputs`.
5. VESCs on a bench supply: `can` shows both online; `pump 1 1.5` without the
   impeller (or with liquid), watch `ST-12`.
6. TVC: `servo 1 3`, `watch ZT-40-1`.

The pin map in `src/pins.h` is still a placeholder and differs from ELEC-002:
check it against the schematic before step 1.
