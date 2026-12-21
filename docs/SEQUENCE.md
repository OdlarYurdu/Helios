# Test sequence and abort logic

Source of truth: [`common/src/sequencer.cpp`](../common/src/sequencer.cpp),
[`common/src/redlines.cpp`](../common/src/redlines.cpp) and
[`common/include/helios/config.h`](../common/include/helios/config.h).
Based on HEL1-ELEC-001 Rev A §8–9 ([archived copy](electronics/original/HEL1-ELEC-001_RevA_EN.md)),
updated with the outputs of HEL1-ELEC-002 Rev C.5 §6.4. Where this sequence differs
from Rev A without a team decision: D1–D9 in [TRACEABILITY.md](TRACEABILITY.md#differences-from-rev-a).

The sequencer runs **1000 times a second**: read sensors → check switches and heartbeat →
check abort limits → step the state machine → write outputs.

## States

| # | State | Outputs on | Leaves when | Fails when |
|---|---|---|---|---|
| S0 | SAFE | none (manual check-out only) | operator **ARM** (needs a good limits file on the SD card, and both contactors reading open) | — |
| S1 | ARMED | beacon; KP → K, per motor channel | operator **PRESSURIZE** | bus < 90 % after 2 s, or K aux not closed after 200 ms → SAFING. From then until SAFING: K aux open for 200 ms (`precharge.contactor_confirm_ms`) → abort *contactor failed* (hot abort in START / MAINSTAGE), and that contactor is no longer driven, unless its battery current still flows ([below](#contactor-problems)) |
| S2 | PRESSURIZE | + V1 He, V4/V6 vents closed | both tanks 3.5–4.0 bar for 5 s → S3 | 60 s → SAFING |
| S3 | LOX CHILL-DOWN | + V8 LOX tank outlet, V11 chill-down | TT-10 ≤ −170 °C and PT-11 ≥ 3.0 bar(a) for 3 s → S4 | 300 s → SAFING |
| S4 | READY / HOLD | same as S3 | operator **FIRE** (all checks green) | operator ABORT |
| S5 | TERMINAL COUNT | + V13 fuel tank outlet, siren | T−1.5 s → S6, only with every check green | a check red for 50 ms (`count.check_hold_ms`) → SAFING; any check red at T−1.5 s → SAFING at once; **HOLD** → S4 |
| S6 | IGNITION | spark E1 on, chill valve closes | T0 → S7 | IT-35 below 1 A at T−0.5 s → SAFING (mains never open) |
| S7 | START | T0 fuel main V15; T+0.1 s LOX main V10; pumps ramp T+0.1 → T+0.8 s; spark off T+0.5 s | Pc ≥ 16 bar at T+1.0 s → S8 | Pc ≤ 2 bar at T+0.3 s, or < 16 bar at T+1.0 s → HOT ABORT *Pc low*; no healthy chamber sensor (PT-28, PT-29-1, PT-29-2 all failed) at either check → HOT ABORT *no healthy sensor* |
| S8 | MAINSTAGE | mains open, pumps 26 krpm, all limits active | burn time reached → S9 | any limit → HOT ABORT |
| S9 | SHUTDOWN | pumps → 0 in 0.4 s (a pump whose battery is cut, by the E-stop chain, the ARM key or its own contactor dropping out, is released at once instead: SET_CURRENT 0, it coasts, so its VESC never brakes into a bus with no battery; A20 lost (DO_EN low) counts as its contactor dropping out; released stays released until SAFE; with A21 lost the inputs are unknown, not open, so the ramp goes on and the contactors stay driven); LOX main closes at once, fuel main 0.2 s later; He V1 stays open and the vents closed, **unless a tank is above its limit** (below) | both pumps < 1 krpm → S10 | 3 s → S10 anyway |
| S10 | PURGE | vents still closed (open if a tank is above its limit, also one that goes above it in PURGE) | 5 s → S11 | — |
| S11 | SAFING | every valve off (mains closed, vents open, He closed); contactors open once pumps stop, at the latest after 5 s (`stop.contactor_open_ms`); a pre-charge that had not finished stops at once (KP opens, K never closes) | operator **SAFE** | — |

**HOT ABORT** = an abort in START or MAINSTAGE: the controlled shutdown (S9),
which keeps the chamber fuel-rich. An abort in any other state goes straight to SAFING.

### Valve check-out in SAFE (since v0.9.16)

In SAFE the operator can switch single outputs for the click test
(HEL1-ELEC-002 §7.5 step 4): V10, V15, V8, V13, V11, V1, V4, V6, HL1, HA1
(never the igniter, contactors or pre-charge). A valve needs the E-stop chain
and the VALVES switch on, and an ON needs the console's heartbeat: without it
the PCU answers *interlock* (as for ARM), since it would switch the output off
again at once. They switch off again:

| When | Event log |
|---|---|
| the operator switches it off (one click) | `Manual: … OFF` |
| operator **ABORT**, in SAFE too | `PCU closed the check-out outputs V1 V10: operator pressed ABORT` |
| the PCU stops hearing the console (`link.heartbeat_timeout_ms`, 250 ms built-in) | `… no heartbeat from the ground station` |
| 60 s after its last ON (`Sequencer::kManualMaxMs`); a new ON starts the 60 s again | `… on for 60 s: switched off by itself` |
| ARM, or any return to SAFE | — (all off) |

The console asks for a second click before it sends an ON, as for ARM, so a
hand that slips onto a button opens nothing. The second click counts only
0.5 … 3 s after the first: a double click or a bounce is not a confirmation.
OFF is one click.
Before v0.9.16 a valve opened by hand stayed open after ABORT and after a
lost link (only the VALVES switch or the E-stop closed it).

### Switches the sequencer watches

| Switch off | In states | Result |
|---|---|---|
| E-stop chain (IN6) | ARMED … MAINSTAGE | abort |
| ARM key (IN7) | ARMED … MAINSTAGE | abort |
| VALVES (IN8) | PRESSURIZE … MAINSTAGE | abort |
| IGNITER (IN9) | TERMINAL, IGNITION | abort |

The hardware removes power from those outputs anyway (HEL1-ELEC-002 §6.6); the
software abort makes sure the sequencer agrees with the hardware.

### Output stage lost

The 16 outputs are switched by the A20 board on I2C (wiring Rev B.2). When
A20 stops answering (3 I2C errors in a row, or a read-back that does not
match), the firmware drops DO_EN at once: every output is off **in
hardware**, whatever the expander holds. The PCU then:

| In states | Result |
|---|---|
| ARMED … MAINSTAGE | abort, reason **Output stage lost** (a hot abort in START / MAINSTAGE: the shutdown runs, but its valves cannot move — everything is already de-energised, vents open, mains closed) |
| SAFE | ARM is refused (*blocked by a switch or check*) until A20 answers again |

Only the output chip itself counts for this. A current read-back chip
(ADS7828) that stops answering loses the open-load and switch-fault reports
of its eight outputs and nothing else; the SD log says which outputs.

A closed contactor counts as dropped out: its pump is released at once and
K1/K2 are not asked for again before SAFE, so A20 coming back cannot close
them without the pre-charge. A retry every 100 ms brings A20 back (all off,
then DO_EN high). A lost A21 (inputs) reads every switch as off, so the switch
table above applies; the contactors stay driven and the pumps ramp down
(S9). Open
coils and switch faults on single outputs are reports only.

### Contactor problems

The aux contact of K1 / K2 tells the PCU whether the contactor is closed.

| What the PCU reads | Result |
|---|---|
| aux open for 200 ms (`precharge.contactor_confirm_ms`) after the contactor closed, battery current (IT-36) below 20 A | abort *contactor failed*; the contactor has dropped out: it is no longer driven and its pump is released |
| aux open for 200 ms, but IT-36 of that pack reads 20 A or more | abort *contactor failed*, but the contactor is **closed** and only its aux circuit has failed. Fuse F6 (24V_AUX) feeds both aux contacts and not the coils, so a blown F6 looks like both contactors dropping out. The PCU keeps the contactors driven, ramps the pumps down first, and opens the contactors in SAFING once the pumps have stopped (team decision, 21 Dec) |
| aux **closed** for 200 ms while the PCU holds the contactor open | welded, or the aux contact is stuck. The console shows `K1/K2 CLOSED WITHOUT A COMMAND` in red. The pump controller may have battery voltage in SAFE: disconnect the battery before anyone goes near the pumps |
| aux closed in SAFE | ARM is refused (*blocked by a switch or check*) |
| aux closed during the pre-charge, before the contactor is driven | abort *contactor failed* |

### Pump controller fault (protocol v10)

Each VESC reports a fault code (polled over CAN1). Any code other than 0,
or a VESC that sends no STATUS frame for 100 ms (*offline*: a VESC that
hears nothing releases its motor after its own 100 ms timeout, so START
would open the mains onto a pump that never turns):

| In states | Result |
|---|---|
| SAFE … READY | shown; the go/no-go check *Pump controllers OK* is red, so FIRE is refused (before the pre-charge the VESCs are unpowered and read offline) |
| TERMINAL, IGNITION | cold abort **pump controller (VESC) fault or offline**: the mains never open |
| START, MAINSTAGE | hot abort, the same reason: the controlled shutdown |

A VESC that sends its STATUS frames but does not answer the fault poll for
1 s has an *unknown* fault code (255; an old VESC firmware or a wrong reply
id). It could be hiding a real fault, so it blocks FIRE and aborts the count
like a fault, but it does not stop a burn that already runs.

The abort channel names the pump: ST-12-1 = LOX pump (VESC 1), ST-19-1 =
fuel pump (VESC 2). HEL1-ELEC-001 Rev A §9 row 13; electronics decision of
11 Dec (D2 in [TRACEABILITY.md](TRACEABILITY.md#differences-from-rev-a)).
The telemetry's actuator bits (`act::Vesc1Offline` … `Vesc2Fault`) and the
fault codes say which it was. Offline counts since v0.9.11 (protocol v10
unchanged: same check bit, same abort reason).

### Tank above its limit in a burn

When PT-04 or PT-07 goes above its high limit (MEOP) in START, MAINSTAGE,
SHUTDOWN or PURGE, the PCU stops feeding gas and vents: He valve **V1 closes at once**,
and **both vents open** as soon as the mains are closed (0.2 s,
`stop.fuel_main_lag_ms`) and stay open through PURGE. Before ignition the abort
goes straight to SAFING, which does the same. In SHUTDOWN after a normal burn
the test has already ended, so there is no abort reason: the outputs and PT-04 /
PT-07 in the log show it. The same in PURGE (the tanks still hold pressure
there; until v0.9.13 the limit was not active in PURGE and the vents stayed
shut until SAFING). HEL1-ELEC-001 Rev A §9 row 16 ("vent + abort");
electronics decision of 11 Dec (D6).

**The same when nobody can see the tank pressure**: PT-04 (the LOX tank has
one sensor) or both PT-07 failed in one of these states. The PCU aborts with
*no healthy sensor*, closes V1 at once and vents as above. Before, V1 stayed
open and the vents closed through SHUTDOWN and PURGE, with helium going into a
tank whose pressure nobody knew. Venting costs only gas, and SAFING vents a
few seconds later anyway (decision of 21 Dec on the electronics side; S3 may
still change it).

## Abort limits

Shown live in the console's **Abort limits** tab. **PLACEHOLDER** = no confirmed number yet.

The numbers below are the built-in values. The PCU takes the limit values, the
"for at least" times, the states each limit is active in, the timings and the
pump speeds from `helios1-limits.txt` on its SD card, read once at power-on
([LIMITS.md](LIMITS.md)). The file cannot add or remove a limit.

A **group** is two or three units on one point (sensor list Rev A); the
limit uses their voted value (next section). The limit key is the group tag.

| Sensor (group: units) | Stops the test when | Active in | Persist | Status |
|---|---|---|---|---|
| PT-04 | above 5.0 bar | PRESSURIZE … PURGE | 50 ms | PLACEHOLDER — S3 (MEOP) |
| PT-07: PT-07-1, PT-07-2 | above 5.0 bar | PRESSURIZE … PURGE | 50 ms | PLACEHOLDER — S3 (MEOP) |
| PT-11 | below 2.5 bar(a) | MAINSTAGE | 50 ms | PLACEHOLDER — P4 (NPSH) |
| PT-18: PT-18-1, PT-18-2 | below 2.5 bar(a) | MAINSTAGE | 50 ms | PLACEHOLDER — P3 (NPSH) |
| TT-10: TT-10-1, TT-10-2 | above −165 °C | MAINSTAGE | 100 ms | PLACEHOLDER — P4 |
| LT-06, LT-09 | below 5 % | START, MAINSTAGE | 100 ms | PLACEHOLDER — S3 (new, not in ELEC-002) |
| ST-12, ST-19: -1, -2 each | above 30 krpm | always | 10 ms | PLACEHOLDER — P3/P4 (26 krpm × 1.15) |
| ST-12, ST-19: -1, -2 each | below 22 krpm | MAINSTAGE | 100 ms | PLACEHOLDER — P3/P4 (26 krpm × 0.85) |
| VT-12, VT-19: -1, -2 each | above 40 g rms | MAINSTAGE | 100 ms | PLACEHOLDER — P3/P4 |
| PT-28: PT-28, PT-29-1, PT-29-2 (median) | below 18.2 bar(a) | MAINSTAGE | 20 ms | set — P1/P2 floor |
| PT-28: PT-28, PT-29-1, PT-29-2 (median) | above 26 bar(a) | MAINSTAGE | 10 ms | PLACEHOLDER — P1/P2 |
| TT-26: TT-26-1, TT-26-2 | above 200 °C | MAINSTAGE | 50 ms | PLACEHOLDER — P1 |
| TT-31: TT-31-1, TT-31-2 | above 700 °C | MAINSTAGE | 50 ms | PLACEHOLDER — P1 |
| VT-33 | above 150 g rms | MAINSTAGE | 20 ms | PLACEHOLDER — P2 |
| ET-36-1, ET-36-2: A, B each | below 39.6 V | START, MAINSTAGE | 50 ms | set — EL |
| IT-36-1, IT-36-2: A, B each | above 300 A | not SAFE | 50 ms, **300 ms in START** | PLACEHOLDER — EL (was 150 A) |
| TT-37-1 … 4 | above 60 °C (each can be switched off with `redline.TT-37-N.bypass = 1` while no sensor is fitted) | not SAFE | 500 ms | set — EL |
| TT-38, TT-39: -1, -2 each | above 80 °C | not SAFE | 500 ms | set — EL |

If every unit of an abort group has failed while its limit is active, the
sequencer aborts with "no healthy sensor left".

**Pump overspeed in SAFE.** The overspeed limit is active in every state, but
an abort in SAFE changes nothing: SAFE already has every output off and the
contactors open, so the pumps have no power. A reading above 30 krpm there
shows in the console and the log only. The watchdog checks that the loop
runs, not the pump speed.

**IT-36 in START.** The pumps spin up in START and draw over 250 A from each
pack for a few hundred ms (about 195 A at the end of the discharge), so the
old 150 A / 50 ms limit would abort every start. The limit is 300 A, and in
START it must hold for 300 ms (`redline.IT-36-1.high.start_ms`) before it
aborts; a short circuit far above 300 A still trips the pack fuse. PLACEHOLDER
until EL sets it from the pack and contactor ratings.

## Redundant sensors (vote)

Rule from "Electronics: sensors and communication" §5, extended to the sensor list Rev A
groups (`kGroups` in `channels.cpp`):

- three healthy units (chamber pressure) → the **median**: one stuck unit
  changes nothing;
- two healthy and within tolerance → their average;
- two healthy but further apart than `vote.tolerance_pct` (5 %) of their mean
  and `vote.tolerance_span_pct` (1 %) of the range → the value on the safe
  side: the higher one for a high limit, the lower one for a low limit;
  after `vote.warn_ms` (200 ms) apart: warning *PairDisagree* (group, spread),
  cleared after as long in agreement;
- one healthy (others broken wire, short, no data, not fitted) → that one;
- none → no healthy sensor → abort if that limit is active.

**Dead speed sensor.** A pulse input with no edges reads 0 krpm with status
Ok, so a broken tach looks like a stopped pump, and the safe-side vote would
take its 0 against the underspeed limit and stop the burn. The sequencer
drops a speed sensor (ST-12-1/-2, ST-19-1/-2) that reads below
`pump.stopped_krpm` (1 krpm) for 100 ms while its partner on the same
pump reads at least 5 krpm: status *Stale*, one *SensorFault* event, and the
group goes on with the partner, as for any failed unit (team decision D5;
dropping rather than aborting confirmed by the team on 12 Dec).
It stays dropped until SAFE. If both read 0, neither is dropped (nothing to
compare with) and the underspeed limit stops the burn. A pump that slows
down but still turns is not affected (neither sensor reads below 1 krpm, so
the safe-side vote takes the lower one). The case it trades away: a pump that
really stops while its other sensor is frozen at speed; the true 0 is then
the one dropped. A stopped pump also loses chamber pressure, and the PT-28
low limit (18.2 bar(a), 20 ms) stops the burn.

## Pressure reference (gauge or absolute)

Channels are in bar (gauge: tanks, pump outlets, injectors) or bar(a)
(PT-11, PT-18, PT-28/29: NPSH and chamber). Each pressure transmitter is
`gauge` or `absolute` (`range.TAG.reference`; built-in `absolute` for PT-28, the Keller PAA-21Y, `gauge` for the others); the PCU
adds or takes off `ambient.bar_a` (1.013) so the sequencer always sees the
channel's unit. A wrong setting shifts the value by 1 atm (see LIMITS.md).

## FT-14: calculated LOX flow

FT-14 has no meter in sensor list Rev A. The PCU calculates it every tick from the
injector drop (PT-15 + ambient − Pc median, CdA `ft14.cda_mm2`) and in
MAINSTAGE compares it with the fall of LT-06 over 1 s: more than 20 % apart is
a *FlowMismatch* warning, never an abort. The stand model in the tests gives
0.52 L/s (calculated) against 0.51 L/s (from the level).

## Assumptions to confirm with the team

These are choices made in the code where the documents do not say:

1. **V13 (fuel tank outlet) opens at TERMINAL** to fill the fuel pump inlet; V8 opens at chill-down.
2. **Igniter confirmation** = spark-unit current IT-35 ≥ 1 A. The Deputy CE owes the real method (current or ion probe).
3. **PURGE** has no valve: the ELEC-002 output list has no purge valve. The 5 s state is kept so the sequence is complete. A purge valve added later needs an output on 24V_VALVE: the spare OUT15 is on 24V_AUX, which the E-stop does **not** cut, so no valve may go on it.
4. **Chill-down** must hold for 3 s (like the 5 s tank-pressure hold) so the state does not chatter at the limit.
5. **Pump set point** 26 krpm for both pumps (pump team, Dec 2026; was 46 krpm, and ELEC-002 §2.2 said ≤ 55 krpm). The impellers are redesigned for 26 krpm so the pressure targets stay (LOX out ~27 bar, fuel out ~32 bar, Pc 20 bar). The over- and underspeed limits (30 / 22 krpm) are placeholders until the pump team confirms them. The pump ramp (T+0.1 s to T+0.8 s) and the Pc checks (T+0.3 s, T+1.0 s) are unchanged: the ramp reaches 26 krpm in the same 0.7 s and the stand model in the tests passes both checks.
6. **Start checks** (Pc > 2 bar at T+0.3 s, ≥ 16 bar at T+1.0 s) are from ELEC-001 and are compared with the chamber pressure channels as read (bar(a)).
7. **TVC servos** hold a fixed angle (5° each, to confirm) from ARMED until SAFE. FIRE needs both feedback channels ZT-40-1/2 within ±0.5° of the hold angle (go/no-go "TVC servos at hold angle"); a servo that leaves the window during the count aborts like any other failed check. Servo power is assumed to come from 24V_ARM. There is no abort limit on servo position during the burn yet: that would be a new limit and needs team sign-off.
8. **Propellant for a 10 s burn**: the tanks hold 6.6 L (ELEC-002, LT-06/LT-09 range). In the stand model chill-down and the count use about a third of the LOX, so a 10 s burn does not fit: the new low-level limit (LT-06/LT-09 below 5 %, PLACEHOLDER) stops it after about 7.5 s of mainstage, with a controlled shutdown. Before that limit the model burned on with an empty tank. For the limit, LT-06 and LT-09 are now abort channels (ELEC-002 lists them as monitor only), so a broken level sensor also blocks FIRE. S3 owes the real tank volume and the limit.
9. **Pump head rise at 26 krpm**: the stand model in the tests scales the pump rise with (n / 26 krpm)² and the flow with n / 26 krpm (`pump.design_krpm`). If the real pumps miss their curve by 30 %, the test `pumps_with_30_percent_less_rise_cannot_reach_pc` shows the result: Pc settles near 16 bar(a), under the 18.2 bar floor, and every burn aborts. The pump team owes the real curve at 26 krpm.
