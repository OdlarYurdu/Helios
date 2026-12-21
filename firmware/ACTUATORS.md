# PCU actuators (Teensy 4.1, wiring Rev B.5)

What drives what, once per millisecond after the sequencer step:

| Sequencer output | Driver | Hardware |
|---|---|---|
| `pumpCommandKrpm(0)` | `VescDriver`, CAN1 through `CanHub` port 0 | VESC 75/300 #1 (CAN id 1), LOX pump |
| `pumpCommandKrpm(1)` | `VescDriver`, CAN1 through `CanHub` port 1 | VESC 75/300 #2 (CAN id 2), fuel pump |
| `tvcCommandDeg(0/1)` | `ServoDriver`, PWM pins 7 / 25 (SERVO1/2_PWM) | TVC servos, feedback ZT-40-1/2 (AFE-S3 CH7, AFE-S5 CH7) |
| `outputs()` | `OutputStage` on I2C (A20) | 16 × 24 V high-side switches: valves, contactors, igniter, beacon, siren |

Code: `drivers/vesc_can.*`, `drivers/can_hub.*`, `drivers/servo.*`,
`drivers/io_stage.*`, `drivers/actuators.*` (no Arduino, tested on the PC by
`test/test_actuators.cpp` and `test/test_io_stage.cpp`), Teensy glue in
`src/actuators_teensy.*`, pins in `src/pins.h` (taken from the schematic).

## A20 output stage (schematic IO_OUT)

- U1 TCA9555 at 0x20 → 74HCT541 buffers → 16 × BTT6050-1ERA (PROFET+ 24 V,
  one IS pin each). The buffers' /OE (active low) is NOT DO_EN_HW (DO_EN
  pin 6 AND the U9 watchdog latch) through U4 74LVC1G04, with a 10 k pull-up
  on /OE (wiring Rev B.4): **DO_EN_HW low = buffers Hi-Z = every switch input
  pulled low = all off**, whatever the expander holds. 10 k pull-downs keep every input low at power-on.
- Start-up: DO_EN stays low through `setup()`. The first `service()` from
  `loop()` (after the watchdog kicking has started) sets the expander up:
  outputs all 0, pins as outputs, read back; only then DO_EN high. DO_EN is
  also U3's SET1, so the watchdog runs only from then on.
- **Watchdog latch** (U9, since wiring Rev B.2): U3 timing out once (57–69 ms
  without a kick) clears U9 and DO_EN_HW stays low until S2 WDT RESET or
  power-off. U9 Q comes back as input 10 `WDT_OK` (A21). Low → the firmware
  holds DO_EN low (`OutputStage::hold`), reports `act::WdtLatched`, and
  `main.cpp` treats it like a lost A20: abort, ARM refused. After S2 the
  outputs come back as the sequencer wants them now (all off after an abort).
- Every write is verified: the output register is read back every 50 ms.
- **I2C with a time budget** (`drivers/lpi2c_master.h`, since v0.9.25):
  a transfer gives up after 0.3 ms waiting for a free bus and 1.5 ms in all
  (a normal one takes about 0.1 ms), then resets the LPI2C master and clocks
  a stuck slave free (9 SCL pulses and a STOP, about 0.12 ms). Teensy's Wire
  waited up to 16 + 50 ms per transfer, so a shorted SDA or a hung expander
  could hold the 1 ms loop past the 57 ms watchdog: U9 latched every output
  off and the ordered abort (pumps down over CAN, the reason in the log)
  never ran. Now a dead bus costs at most a few ms per tick
  (`lpi2c_dead_bus_tick_stays_far_below_the_watchdog`), the stages count
  the errors and the rule below aborts. Every 10 s with an I2C error the SD
  log gets a line: `i2c: N bus errors or time-outs …, M NACKs, longest
  transfer … us`.
- **Lost**: 3 I2C errors in a row (or a read-back that does not match) →
  DO_EN low at once, `act::OutputsLost`. `main.cpp` hands it to
  `Sequencer::setOutputStageOk()`: a running test **aborts** with
  `Output stage lost` (the PCU can no longer switch a valve), a closed
  contactor counts as dropped out (its pump is released, and K1/K2 are not
  asked for again before SAFE, so A20 coming back cannot close them without
  the pre-charge) and ARM is refused until A20 answers again. A retry every 100 ms brings it back
  (all off, then DO_EN high).
- Current read-back: IS → 1.2 kΩ (5V6 zener; 10 kΩ + BAT54S clamp to 3.3 V)
  → 2 × ADS7828 (0x48 / 0x49, 12 bit, 2.5 V). One channel every 2 ms (a full
  round in 32 ms). Load current = IS volts × `io.is_amps_per_volt`
  (k_ILIS 1500 typ / 1.2 kΩ = 1.25 A/V built-in; a 0.625 A valve reads 0.50 V).
  - Live for 200 ms but under `io.open_load_ma` (20 mA) → `act::OutputOpenLoad`
    (coil open, wire off). Live = commanded, DO_EN not held by the watchdog
    latch, and its 24 V supply on (E-stop chain and the VALVES / IGNITER / ARM
    switch, read on A21): an output without power is not reported open.
  - IS at or above `io.is_fault_v` (2.4 V) → `act::OutputFault`: either the
    switch reports short, overload or over-temperature (its 6–40 mA fault
    current drives IS to the clamp, full scale) or the load draws ≥ 3 A.
  - Both are **reports**: no abort, but the console shows them before the
    countdown. OUT15 (spare) is not checked.
  - An ADS7828 that stops answering takes only these two reports of its eight
    outputs with it (a line in the SD log and on the serial port); the outputs
    go on. Only the TCA9555 decides whether A20 is lost.
- OUT15 (spare) and HL1 / HA1 are on `24V_AUX`, which the E-stop does **not**
  cut. Never put a valve (e.g. a purge valve) on OUT15: it needs an output on
  `24V_VALVE` (`io.cpp` supply group and the A20 board).

## A21 inputs (schematic IO_IN)

TCA9555 at 0x21 behind 24 V optocouplers. Read when DIO_INT (pin 24) goes
low, and every 10 ms anyway. 3 errors in a row → `act::InputsLost`, and every
input reads **off** (SAFE chain, ARM key, valve and igniter switches: the
interlocks then refuse every step, and a running test aborts on the safe
chain). Off here means unknown: the sequencer is told (`setInputStageOk`), so
the contactors stay driven and the pumps ramp down; A21 runs from 24V_AUX and
+5V, so losing it cuts nothing. Retried every 100 ms.

## Local inputs (before the sequencer step)

`actuatorsFill()` / `drivers/local_io.*` fill what is not on the SPI front end:

| Channels | Source | Status |
|---|---|---|
| TT-38-CAN/TT-39-CAN, BUS-1/2 | VESC STATUS 4 / 5 (FET temp, input voltage) | Stale while the VESC is offline |
| ST-12-1, ST-19-1, FT-21-1 | pulse inputs HS0 / HS1 / HS2 (pins 2, 3, 4) | edges under 200 µs apart are noise and dropped; speed from the median of the last 5 periods of the current run, and only after 4 edges (one spike between two edges, or a few noise edges on a stopped pump, never show as a speed); after 200 ms without an edge a new run starts; 0 after 200 ms without an edge; FT-21 NotFitted until `flow.ft21_1_pulses_per_litre` is set |
| ST-12-2, ST-19-2, FT-21-2 | pulse inputs HS3 / HS4 / HS5 (pins 36, 37, 33) | as above |
| TT-37-1..4 | 10 k NTC, 10 k pull-up to 3.3 V, Teensy A0..A3 (pins 14–17) | WireBroken above 98 % of 3.3 V, Short under 2 % |
| inputs (10 used of 16) | A21 | all off while A21 is lost |

LP-06 (point levels) and ZT-40 (TVC feedback) are on the AFE chips now
([SENSORS.md](SENSORS.md)).

## VESC set-up (VESC Tool)

- App Settings → General: CAN baud **500k**, controller id **1** (VESC 1) / **2** (VESC 2).
  The PCU answers as 100 / 101; the limits file refuses ids that clash with those or with each other.
- Both on CAN1 (isolated transceiver U2), 120 Ω at both ends of the bus. CAN2 is spare.
- CAN status messages: rate **≥ 50 Hz**, send STATUS 1, 4 and 5.
- **Timeout 100 ms**, timeout brake current 0: if the Teensy stops talking, the motor is released.
- Motor → General → Voltage: **maximum input voltage about 56 V** (12S pack, 50.4 V full), so a VESC
  braking into a bus with no battery stops switching early, far below the 75 V class rating.
  Current: **battery current max regen** no more than the pack's charge rating (the ramp-down in
  SHUTDOWN brakes the pumps into the battery). Open item 23 ([docs/OPEN_ITEMS.md](../docs/OPEN_ITEMS.md)).
- The PCU never brakes a pump whose battery is cut: with the E-stop chain or the ARM key open, its
  contactor dropped out, or A20 lost (DO_EN low), it sends `SET_CURRENT 0` at once instead of the
  ramp-down (`Sequencer::runState`), and keeps doing so until SAFE whatever the inputs read later.
  With A21 lost the switches are unknown, not open: a cut not seen before then is not seen (open
  item 23), and the pumps ramp down.
- Speed set point: `SET_RPM` (ERPM = rpm × pole pairs) at 100 Hz. Below 1 krpm the
  PCU sends `SET_CURRENT 0` (motor coasts) instead of holding 0 rpm.
- Fault code: polled every 100 ms with `COMM_GET_VALUES_SELECTIVE` (mask bit 15).
  Online but no answer for 1 s (`VescConfig::faultReplyMs`) → fault code 255, *not known*: FIRE is
  blocked, a running burn goes on.
- `CanHub` copies every received frame to both drivers (each keeps the frames
  of its own id); a full 64-frame queue counts as dropped.

## Servos

- 50 Hz, 1000–2000 µs, 1500 µs = 0°, 10 µs/° (placeholder: `tvc.center1_us`, `tvc.us_per_deg1` … in the settings file; a negative µs/° mirrors the servo), limits ±10°.
- Feedback ZT-40: 0.5 V = −10°, 4.5 V = +10° (`tvc.fb*`), ratiometric to +5V_REF.
- Slew limit 20 °/s; on power-up the command starts from the measured position.
- No pulses in SAFE (servo limp, also unpowered from 24V_ARM).
- A valve can be switched to a servo in `ActuatorConfig::valve[]`; all are solenoids for now.

## Health bits

VESC offline (no STATUS for 100 ms), VESC fault code ≠ 0, TVC feedback more
than 0.5° off for 300 ms, TVC feedback missing, LOX/fuel main position
switches not matching the command 1 s after a change, CAN TX dropped, A21
lost, output open load, output fault: **reports**, with these exceptions:

- **`act::OutputsLost` and `act::WdtLatched` abort** (see A20 above);
- **the four VESC bits block FIRE and abort from TERMINAL to MAINSTAGE**
  (`AbortReason::VescFault`, [docs/SEQUENCE.md](../docs/SEQUENCE.md#pump-controller-fault-protocol-v10)).

`main.cpp` reads the bits with `actuatorsHealth()` every tick, hands them to
`linkSetActuatorHealth()` (every telemetry packet and SD sample carries them,
with both VESC fault codes) and to `Sequencer::setOutputStageOk()`. The bits
are defined in `common/include/helios/types.h`, shared with the console. See
[docs/PROTOCOL.md](../docs/PROTOCOL.md).

## Settings (limits file, section *PCU hardware*)

`main.cpp` reads the file, then `actuatorsConfigure()` builds the drivers with
`actuatorConfigFrom()`, `localIoConfigFrom()` and `outputStageConfigFrom()`.
No firmware change is needed to set them:

- Pump speed sensor 1 pulse/rev (`pump.speed_pulses_per_rev`); motor pole pairs = 1 until the pump team picks the motor (`pump.pole_pairs`); set point clamp 28 krpm (`pump.max_krpm`).
- VESC CAN ids 1 / 2 (`vesc.lox_can_id`, `vesc.fuel_can_id`).
- TVC servo calibration and feedback end voltages (`tvc.*`): measure on the bench.
- Pack NTCs (`ntc.r25_ohms`, `ntc.beta`, `ntc.pullup_ohms`).
- A20 current read-back (`io.is_amps_per_volt`, `io.open_load_ma`, `io.is_fault_v`).
- Main valve travel time (`valveTravelMs`) = 1 s.
