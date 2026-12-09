# PCU actuators (Teensy 4.1)

What drives what, once per millisecond after the sequencer step:

| Sequencer output | Driver | Hardware |
|---|---|---|
| `pumpCommandKrpm(0)` | `VescDriver` on CAN1 | VESC 75/300 #1, LOX pump |
| `pumpCommandKrpm(1)` | `VescDriver` on CAN2 | VESC 75/300 #2, fuel pump |
| `tvcCommandDeg(0/1)` | `ServoDriver`, PWM ch 0/1 (pins 49/50) | TVC servos, feedback ZT-40-1/2 |
| `outputs()` | `OutputPort` (2 x TPIC6B595 in the shift chain) | 24 V valves, contactors, igniter, beacon |

Code: `drivers/vesc_can.*`, `drivers/servo.*`, `drivers/actuators.*` (no Arduino,
tested on the PC by `test/test_actuators.cpp`), Teensy glue in
`src/actuators_teensy.*`.

## Local inputs (before the sequencer step)

`actuatorsFill()` / `drivers/local_io.*` fill what is not on SPI:

| Channels | Source | Status |
|---|---|---|
| TT-38/39, BUS-1/2 | VESC STATUS 4 / 5 (FET temp, input voltage) | Stale while the VESC is offline |
| ST-12, ST-19 | pulse inputs HS0/HS1 (pins 51/52), 1 pulse/rev (placeholder) | 0 after 200 ms without an edge |
| FT-21 | pulse input HS2 (pin 53) | NotFitted: K factor unknown |
| ZT-40-1/2 | Teensy ADC A4/A5, 0.3 V = −10°, 3.0 V = +10° (placeholder) | WireBroken / Short outside the travel |
| TT-37-1..4 | Teensy ADC A0–A3 | NotFitted: sensor not chosen (`redline.TT-37-N.bypass = 1` in the limits file, or every ARM aborts) |
| inputs (10) | 2 x 74HC165 behind 24 V optocouplers, same shift chain | — |

Pins (DRAFT, see `src/pins.h`): shift chain CLK 20, TPIC SER 21, 165 Q7 41,
TPIC RCK 24, 165 PL 25, TPIC /G 48. Servos 49/50, pulse inputs 51–53. Pins
48–54 are the PSRAM pads: the PCU Teensy must have no PSRAM fitted.

## VESC set-up (VESC Tool)

- App Settings → General: CAN baud **500k**, controller id **10** (VESC 1) / **11** (VESC 2).
- CAN status messages: rate **≥ 50 Hz**, send STATUS 1, 4 and 5.
- **Timeout 100 ms**, timeout brake current 0: if the Teensy stops talking, the motor is released.
- Speed set point: `SET_RPM` (ERPM = rpm × pole pairs) at 100 Hz. Below 1 krpm the
  PCU sends `SET_CURRENT 0` (motor coasts) instead of holding 0 rpm.
- Fault code: polled every 100 ms with `COMM_GET_VALUES_SELECTIVE` (mask bit 15).

## Servos

- 50 Hz, 1000–2000 µs, 1500 µs = 0°, 10 µs/° (placeholder), limits ±10°.
- Slew limit 20 °/s; on power-up the command starts from the measured position.
- No pulses in SAFE (servo limp, also unpowered from 24V_ARM).
- A valve can be switched to a servo in `ActuatorConfig::valve[]`; all are solenoids for now.

## Health bits (report only, no abort)

VESC offline (no STATUS for 100 ms), VESC fault code ≠ 0, TVC feedback more
than 0.5° off for 300 ms, TVC feedback missing, LOX/fuel main position
switches not matching the command 1 s after a change, CAN TX dropped.
None of these aborts the test: a new abort limit needs team sign-off.

Since v0.6 they reach the console and the SD log: `main.cpp` reads them with
`actuatorsHealth()` every tick and hands them to `linkSetActuatorHealth()`, so
every telemetry packet and SD sample carries the `act::` bits (defined in
`common/include/helios/types.h`, shared with the console) and both VESC fault
codes. See [docs/PROTOCOL.md](../docs/PROTOCOL.md).

## Working assumptions (accepted 8 Dec 2026, change when real data comes)

- I/O: 2 x TPIC6B595 + 2 x 74HC165 shift chain (pins above), /G pulled up (all off at power-on).
- Pump speed sensor 1 pulse/rev; TVC pot 0.3–3.0 V over ±10°.
- Motor pole pairs (`VescConfig::polePairs`) = 1 until the pump team picks the motor.
- TVC servo calibration (`ServoCal`) = 1500 µs at 0°, 10 µs/°: measure on the bench.
- Main valve travel time (`valveTravelMs`) = 1 s.
