# Changelog

What changed, newest first. Dates are 2026. PR = pull request on GitHub.

## 8 Dec (later) — simulator realism, watchdog, Windows build

- **Pump head rise** in the simulator: new fault "Pumps: 30 % less rise" models a 55 krpm
  impeller at 46 krpm (affinity law, (46/55)² = 0.70) through the injector equation.
  Result: Pc near 16 bar(a), under the 18.2 bar floor, so every burn aborts. Test
  `pumps_with_30_percent_less_rise_cannot_reach_pc`. Without the fault nothing changes.
- **Empty tanks**: the simulator no longer burns on with an empty tank (no flow, Pc
  collapses). New abort limit LT-06/LT-09 below 5 % in START and MAINSTAGE (PLACEHOLDER, S3);
  LT-06/LT-09 are now abort channels. With the real 6.6 L tanks a 10 s burn stops after
  about 7.5 s of mainstage (test `ten_second_burn_with_6_6_litre_tanks_stops_on_lox_level`).
  The 10 s nominal tests now use 9 L tanks. `helios1-sim --tank-litres N`.
- **Watchdog kick (L4)**: `firmware/drivers/watchdog.*` toggles WDT_KICK once per 1 ms
  tick, from the end of loop() only (never from an interrupt), with `stop()` for faults
  the firmware cannot handle. 7 host tests with a model of U3 (trips after 10 ms without
  an edge). Pin 54 is a placeholder: ELEC-002 §6.3 says pin 5, which the draft `pins.h`
  uses for a DRDY line.
- **One set point per pump** (`pumpSetpointKrpm[2]`), both 46 krpm for now.
- **Windows zip** built by GitHub Actions (MSVC, Qt 6.8, `windeployqt`), with
  `Start-HELIOS1-simulator.bat` and `README-Windows.txt`; attached to a Release on `v*` tags.

## 8 Dec — review and fixes

- **Underspeed abort limit 45 → 38 krpm** (ST-12, ST-19, still PLACEHOLDER). It was set
  for the old 55 krpm set point and was left at 45 when the set point moved to 46 krpm:
  only 1 krpm (2 %) under the command, so normal speed noise could abort a good burn.
  38 krpm keeps the old ratio (45/55). New test `pump_speed_limits_clear_set_point`
  fails if a pump speed limit is within 10 % of the set point.
- **Simulator refills its tanks on SAFE.** Before, the tanks stayed as the last run
  left them, so a second run in the same session started with a nearly empty LOX tank
  and still burned at full power. New test `plant_refill_restores_tanks`.
- Fuel pump set point: 46 krpm is a placeholder (the fuel pump is being redesigned);
  only the LOX pump's 46 krpm is fixed.
- README rewritten for the current state: firmware folder and how to build it, fixed
  IP addresses, 88 tests, a list of open items before a hot fire, new screenshots
  at 46 krpm.
- Found, **not fixed** (needs the team, listed in the README):
  - the firmware does not kick an external watchdog (L4) and `pins.h` has no pin for it;
  - the simulator burns on with an empty tank (LOX runs dry near T+8 s in a 10 s burn);
  - the overspeed limit is still 62 krpm (+35 % over 46 krpm);
  - from the 8 Dec team report: pump head rise at 46 krpm (~30 % lower) and ADS131M08 stock.

## 8 Dec — PCU firmware (PR #1 – #6)

- **PR #1** Pump set point 55 → 46 krpm (pump team). 10 s burn test. Two TVC servos hold
  5° from ARMED until SAFE, with feedback ZT-40-1/2 and a go/no-go check before FIRE.
  Protocol version 2 (TVC commands in telemetry). PCU bus plan in the README.
- **PR #3** Teensy 4.1 firmware skeleton (PlatformIO, HAL interfaces, host tests, CI job).
  SPI drivers: 4 × ADS131M08 (CRC on every frame, brown-out detection), 6 × MAX31865,
  6 × MAX31856. The F board is read at 32 kSPS with DRDY interrupt + DMA.
- **PR #2** Actuators: VESC over CAN1/CAN2, TVC servo PWM, 16 valve/contactor outputs.
- **PR #4** SD log on the PCU (SDIO, CRC per record) and the Ethernet UDP link
  (10.10.0.10). `PcuRuntime` holds link + heartbeat + sequencer + logging and is shared by
  the Teensy and the simulator. `helios1-logdecode` turns SD logs into CSV.
- **PR #5, #6** Local inputs into the snapshot: VESC temperatures and bus voltage, pump
  speed pulses, Teensy ADC channels, the discrete inputs (without this, ARM would always
  be refused on hardware). Pin map updated.

## 8 Dec — first version

- Shared C++17 core: 51 channels, outputs and inputs, the S0–S11 sequencer with abort
  limits, two-sensor voting and pre-charge.
- Link protocol: UDP over fiber, CRC-32, 50 Hz telemetry, 20 Hz heartbeat, abort after
  250 ms without one.
- PCU simulator with a simple plant model and fault injection.
- Qt 6 operator console: P&ID view, live plots, go/no-go list, two-click commands,
  event log, CSV recording.
- 16 tests, CI on GitHub Actions.
