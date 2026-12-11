# Operator guide: the console (`helios1-ground`)

How to run a test and how the console shows a problem. To try all of it
without hardware, run the console against the PCU simulator
([PCU_SIM.md](PCU_SIM.md)).

## What the header shows

The header shows which limits the PCU uses (`Limits: file v1 · CRC …`, or in red why ARM is
refused), whether the SD card is writing, and any actuator problem.

The PCU sends all the settings it uses to the console within a second of the link coming up
(protocol v5), so the limit lines, the near-limit colours, the sensor ranges, the nominal bands and the
**Abort limits** tab always show the PCU's own numbers. (`--limits my-limits.txt` still works: it is
used until the PCU's values arrive, and it sets the PCU address from `net.pcu_ip`.)

## A full test, step by step

1. **Test stage**: pick the burn time (1, 3, 5 or 10 s) and press **Set**. Only in SAFE.
2. **ARM** (click twice — every risky button asks "Confirm?"). The PCU pre-charges
   both motor controllers and closes the contactors. Beacon on, TVC servos go to their hold angle.
3. **PRESSURIZE**. Vents close, helium opens. When both tanks hold 3.5–4.0 bar for
   5 s, LOX chill-down starts by itself. When the LOX pump inlet is cold, the state
   becomes **READY / HOLD**.
4. Check the **Go / no-go** list. All lamps green → **FIRE** is enabled.
5. **FIRE** starts the T-10 s count. Ignition at T-1.5 s, fuel main at T0, LOX main at
   T+0.1 s, pumps ramp to 26 krpm, burn, controlled shutdown (LOX first), purge.
6. When the pumps stop, **SAFE** returns the stand to SAFE.

**ABORT** works in every state with one click. **HOLD** stops the count before
ignition.

The tests drive every abort path against the stand model (igniter failure, low chamber pressure,
LOX tank overpressure, pump overspeed, a broken wire, slow pre-charge, a stuck TVC servo, weak pumps,
no SD card, a VESC fault, a drifting pair, a gauge sensor set as absolute, a lost output stage), so
`ctest` shows each one before the stand sees it.

![Abort: chamber pressure below the floor 20 ms into mainstage, controlled shutdown, purge](screenshot-abort.png)

**How the console shows a problem:**

| What | Where |
|---|---|
| **Abort** | A red box under the header: the reason, the sensor and its value against the limit, the state and T+ time, and whether it is a hot shutdown or a cold safing. Its border blinks until you press **Got it**; the short form stays in the header. The sensor blinks red on the flow diagram, and every plot gets a red **ABORT** line at that moment. |
| **Close to a limit** | A sensor within 5 % of its sensor range from an active abort limit turns **amber** on the diagram, in the plot legend and in the channel table; over the limit it turns **red** (the PCU aborts after the limit's time filter). A value inside its own nominal band is not amber, even close to a limit: the chamber pressure (Pc 20 bar(a), band 19–21) sits only 1.8 bar above its 18.2 bar floor and turns amber below 19 bar(a). |
| **Limits on the plots** | Red dashed lines with the number (`abort < 18.2`); `?` marks a placeholder number. Cyan is a target, not an abort (`cold enough -170`). |
| **Why a button is grey** | One line under the sequence buttons says what the next step needs, e.g. `FIRE needs: LOX pump cold, IGNITER switch.` |
| **LINK DOWN** | The header blinks red with the age of the last data; plots, diagram and channel table are greyed and marked as old. ABORT stays enabled. |
| **Event log** | Aborts in white on red, errors red, warnings amber, commands blue. **Show** filters to warnings or errors only. Warnings that arrive while another tab is open are counted on the **Event log** tab. |
| **A limit switched off** | Orange **BYPASS TT-37-1,2** in the header (tooltip: the full list), a warning line in the event log at link-up and at every ARM, and "BYPASS" in the **Abort limits** tab. Only the pack temperatures can be bypassed ([docs/LIMITS.md](LIMITS.md)). |
| **Actuators** | Amber in the header, e.g. `⚠ VESC 1: FET over temperature` (tooltip: all of them), and a log line each time one appears or clears: VESC offline or fault code, TVC servo off its command or without feedback, main valve switches against the command. These are reports: the PCU does not abort on them. |
| **Off nominal** | Each channel can have a nominal band in the settings file (`nominal.PT-13 = 24.3 .. 29.7`, in MAINSTAGE). Outside it for 0.5 s: the value turns amber in the **All channels** tab (column *Nominal*), the header shows `⚠ PT-13 off nominal`, and the event log gets a warning line, another when it is back. Not checked in the first 2 s after a state change. A warning only: **never an abort**. The built-in bands are placeholders. |
| **Redundant sensors** | Sensor list Rev A fits two or three units for many measurements (PT-07-1/-2, ST-12-1/-2, chamber pressure PT-28 / PT-29-1 / PT-29-2 …). The PCU votes them (3: median; 2: mean, or the safe side when they disagree) and the limits use the voted value. **All channels** has a *Group* column; a group whose units disagree for 0.2 s turns amber, the diagram shows `≠` next to it, and the event log gets a *disagree* line with the spread. A warning only. |
| **Gauge or absolute** | The *Range* tooltip in **All channels** says whether a pressure transmitter is `gauge` or `absolute` (`range.TAG.reference`); the PCU converts with `ambient.bar_a` to the channel's unit. |
| **Burn time vs propellant** | Under **Test stage**: `Propellant for about 8.2 s of burn`. If the burn time does not fit, it turns amber (`expect an LT-06 abort near T+8 s`), **Set** needs a second click, and the READY hint repeats it. From the limits file (`tank.*`, `burn.*`) and the tank levels now. |

Every test is recorded to `~/helios1-recordings/helios1_<date>_<time>.csv`
(one row per telemetry packet, 50 per second, with the abort reason and channel). Recording starts when the stand
leaves SAFE and stops when it is SAFE again. The PCU's own SD log keeps every 1 ms sample.
