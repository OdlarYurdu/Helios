# PCU actuators (Teensy 4.1)

What drives what, once per millisecond after the sequencer step:

| Sequencer output | Driver | Hardware |
|---|---|---|
| `pumpCommandKrpm(0)` | `VescDriver` on CAN1 | VESC 75/300 #1, LOX pump |
| `pumpCommandKrpm(1)` | `VescDriver` on CAN2 | VESC 75/300 #2, fuel pump |
| `tvcCommandDeg(0/1)` | `ServoDriver`, PWM ch 0/1 (pins 24/25) | TVC servos, feedback ZT-40-1/2 |
| `outputs()` | `OutputPort` (2 x TPIC6B595) | 24 V valves, contactors, igniter, beacon |

Code: `drivers/vesc_can.*`, `drivers/servo.*`, `drivers/actuators.*` (no Arduino,
tested on the PC by `test/test_actuators.cpp`), Teensy glue in
`src/actuators_teensy.*`.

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

## Working assumptions (accepted 8 Dec 2026, change when real data comes)

- Output port: 2 x TPIC6B595 on pins 14–17, /G pulled up (all off at power-on).
- Motor pole pairs (`VescConfig::polePairs`) = 1 until the pump team picks the motor.
- TVC servo calibration (`ServoCal`) = 1500 µs at 0°, 10 µs/°: measure on the bench.
- Main valve travel time (`valveTravelMs`) = 1 s.
