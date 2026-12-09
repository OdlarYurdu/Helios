# Test sequence and abort logic

Source of truth: [`common/src/sequencer.cpp`](../common/src/sequencer.cpp),
[`common/src/redlines.cpp`](../common/src/redlines.cpp) and
[`common/include/helios/config.h`](../common/include/helios/config.h).
Based on HEL1-ELEC-001 Rev A §8–9, updated with the outputs of HEL1-ELEC-002 Rev A §6.

The sequencer runs **1000 times a second**: read sensors → check switches and heartbeat →
check abort limits → step the state machine → write outputs.

## States

| # | State | Outputs on | Leaves when | Fails when |
|---|---|---|---|---|
| S0 | SAFE | none (manual check-out only) | operator **ARM** (needs a good limits file on the SD card) | — |
| S1 | ARMED | beacon; KP → K, per motor channel | operator **PRESSURIZE** | bus < 90 % after 2 s, or K aux not closed after 200 ms → SAFING |
| S2 | PRESSURIZE | + V1 He, V4/V6 vents closed | both tanks 3.5–4.0 bar for 5 s → S3 | 60 s → SAFING |
| S3 | LOX CHILL-DOWN | + V8 LOX tank outlet, V11 chill-down | TT-10 ≤ −170 °C and PT-11 ≥ 3.0 bar(a) for 3 s → S4 | 300 s → SAFING |
| S4 | READY / HOLD | same as S3 | operator **FIRE** (all checks green) | operator ABORT |
| S5 | TERMINAL COUNT | + V13 fuel tank outlet, siren | T−1.5 s → S6 | any check goes red → SAFING; **HOLD** → S4 |
| S6 | IGNITION | spark E1 on, chill valve closes | T0 → S7 | IT-35 below 1 A at T−0.5 s → SAFING (mains never open) |
| S7 | START | T0 fuel main V15; T+0.1 s LOX main V10; pumps ramp T+0.1 → T+0.8 s; spark off T+0.5 s | Pc ≥ 16 bar at T+1.0 s → S8 | Pc ≤ 2 bar at T+0.3 s, or < 16 bar at T+1.0 s → HOT ABORT |
| S8 | MAINSTAGE | mains open, pumps 26 krpm, all limits active | burn time reached → S9 | any limit → HOT ABORT |
| S9 | SHUTDOWN | pumps → 0 in 0.4 s; LOX main closes at once, fuel main 0.2 s later | both pumps < 1 krpm → S10 | 3 s → S10 anyway |
| S10 | PURGE | vents still closed | 5 s → S11 | — |
| S11 | SAFING | every valve off (mains closed, vents open, He closed); contactors open once pumps stop | operator **SAFE** | — |

**HOT ABORT** = an abort in START or MAINSTAGE: the controlled shutdown (S9),
which keeps the chamber fuel-rich. An abort in any other state goes straight to SAFING.

### Switches the sequencer watches

| Switch off | In states | Result |
|---|---|---|
| E-stop chain (IN6) | ARMED … MAINSTAGE | abort |
| ARM key (IN7) | ARMED … MAINSTAGE | abort |
| VALVES (IN8) | PRESSURIZE … MAINSTAGE | abort |
| IGNITER (IN9) | TERMINAL, IGNITION | abort |

The hardware removes power from those outputs anyway (HEL1-ELEC-002 §6.6); the
software abort makes sure the sequencer agrees with the hardware.

## Abort limits

Shown live in the console's **Abort limits** tab. **PLACEHOLDER** = no confirmed number yet.

The numbers below are the built-in values. The PCU takes the limit values, the
"for at least" times, the states each limit is active in, the timings and the
pump speeds from `helios1-limits.txt` on its SD card, read once at power-on
([LIMITS.md](LIMITS.md)). The file cannot add or remove a limit.

| Sensor | Stops the test when | Active in | Persist | Status |
|---|---|---|---|---|
| PT-04-1 / PT-04-2 | above 5.0 bar | PRESSURIZE … SHUTDOWN | 50 ms | PLACEHOLDER — S3 (MEOP) |
| PT-07-1 / PT-07-2 | above 5.0 bar | PRESSURIZE … SHUTDOWN | 50 ms | PLACEHOLDER — S3 (MEOP) |
| PT-11 | below 2.5 bar(a) | MAINSTAGE | 50 ms | PLACEHOLDER — P4 (NPSH) |
| PT-18 | below 2.5 bar(a) | MAINSTAGE | 50 ms | PLACEHOLDER — P3 (NPSH) |
| TT-10 | above −165 °C | MAINSTAGE | 100 ms | PLACEHOLDER — P4 |
| LT-06, LT-09 | below 5 % | START, MAINSTAGE | 100 ms | PLACEHOLDER — S3 (new, not in ELEC-002) |
| ST-12, ST-19 | above 30 krpm | always | 10 ms | PLACEHOLDER — P3/P4 (26 krpm × 1.15) |
| ST-12, ST-19 | below 22 krpm | MAINSTAGE | 100 ms | PLACEHOLDER — P3/P4 (26 krpm × 0.85) |
| VT-12, VT-19 | above 40 g rms | MAINSTAGE | 100 ms | PLACEHOLDER — P3/P4 |
| PT-28 / PT-29 | below 18.2 bar(a) | MAINSTAGE | 20 ms | set — P1/P2 floor |
| PT-28 / PT-29 | above 26 bar(a) | MAINSTAGE | 10 ms | PLACEHOLDER — P1/P2 |
| TT-26 | above 200 °C | MAINSTAGE | 50 ms | PLACEHOLDER — P1 |
| TT-31 | above 700 °C | MAINSTAGE | 50 ms | PLACEHOLDER — P1 |
| VT-33 | above 150 g rms | MAINSTAGE | 20 ms | PLACEHOLDER — P2 |
| ET-36-1, ET-36-2 | below 39.6 V | START, MAINSTAGE | 50 ms | set — EL |
| IT-36-1, IT-36-2 | above 150 A | not SAFE | 50 ms | set — EL |
| TT-37-1 … 4 | above 60 °C (each can be switched off with `redline.TT-37-N.bypass = 1` while no sensor is fitted) | not SAFE | 500 ms | set — EL |
| TT-38, TT-39 | above 80 °C | not SAFE | 500 ms | set — EL |

If an abort sensor (and its partner, if it has one) has failed while its limit is
active, the sequencer aborts with "no healthy sensor left".

## Two sensors on one point

For PT-04, PT-07 and PT-28/PT-29 (rule from "Electronics: sensors and communication" §5):

- both healthy and within 5 % → use the average;
- both healthy but more than 5 % apart → warning (after 200 ms) and use the value on
  the safe side: the higher one for a high limit, the lower one for a low limit;
- one failed (broken wire, short, no data) → use the other one;
- both failed → no healthy sensor → abort if that limit is active.

## Assumptions to confirm with the team

These are choices made in the code where the documents do not say:

1. **V13 (fuel tank outlet) opens at TERMINAL** to fill the fuel pump inlet; V8 opens at chill-down.
2. **Igniter confirmation** = spark-unit current IT-35 ≥ 1 A. The Deputy CE owes the real method (current or ion probe).
3. **PURGE** has no valve: the ELEC-002 output list has no purge valve. The 5 s state is kept so the sequence is complete; OUT15 is the spare for it.
4. **Chill-down** must hold for 3 s (like the 5 s tank-pressure hold) so the state does not chatter at the limit.
5. **Pump set point** 26 krpm for both pumps (pump team, Dec 2026; was 46 krpm, and ELEC-002 §2.2 said ≤ 55 krpm). The impellers are redesigned for 26 krpm so the pressure targets stay (LOX out ~27 bar, fuel out ~32 bar, Pc 20 bar). The over- and underspeed limits (30 / 22 krpm) are placeholders until the pump team confirms them. The pump ramp (T+0.1 s to T+0.8 s) and the Pc checks (T+0.3 s, T+1.0 s) are unchanged: the ramp reaches 26 krpm in the same 0.7 s and the simulator passes both checks.
6. **Start checks** (Pc > 2 bar at T+0.3 s, ≥ 16 bar at T+1.0 s) are from ELEC-001 and are compared with the chamber pressure channels as read (bar(a)).
7. **TVC servos** hold a fixed angle (5° each, to confirm) from ARMED until SAFE. FIRE needs both feedback channels ZT-40-1/2 within ±0.5° of the hold angle (go/no-go "TVC servos at hold angle"); a servo that leaves the window during the count aborts like any other failed check. Servo power is assumed to come from 24V_ARM. There is no abort limit on servo position during the burn yet: that would be a new limit and needs team sign-off.
8. **Propellant for a 10 s burn**: the tanks hold 6.6 L (ELEC-002, LT-06/LT-09 range). In the simulator chill-down and the count use about a third of the LOX, so a 10 s burn does not fit: the new low-level limit (LT-06/LT-09 below 5 %, PLACEHOLDER) stops it after about 7.5 s of mainstage, with a controlled shutdown. Before that limit the simulator burned on with an empty tank. For the limit, LT-06 and LT-09 are now abort channels (ELEC-002 lists them as monitor only), so a broken level sensor also blocks FIRE. S3 owes the real tank volume and the limit.
9. **Pump head rise at 26 krpm**: the simulator scales the pump rise with (n / 26 krpm)² and the flow with n / 26 krpm (`pump.design_krpm`). If the real pumps miss their curve by 30 %, the simulator fault "Pumps: 30 % less rise" shows the result: Pc settles near 16 bar(a), under the 18.2 bar floor, and every burn aborts. The pump team owes the real curve at 26 krpm.
