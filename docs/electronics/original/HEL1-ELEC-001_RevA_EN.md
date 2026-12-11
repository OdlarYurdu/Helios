# HEL1-ELEC-001 Rev A — archived copy

> **Archived first draft, not in force as a whole (5 Nov 2026).**
> The team's first electronics design sheet, kept for the record. The original
> Word file is [HEL1-ELEC-001_RevA_EN.docx](HEL1-ELEC-001_RevA_EN.docx) (sent as
> `HELIOS1_Electronics_Design_Sheet_RevA.docx`); this page is its text with a
> status note under each section.
>
> | Sections | Status | Use instead |
> |---|---|---|
> | §0–§5, §7, §11, §13, §14 | superseded | [HEL1-ELEC-002 Rev C.4](../HEL1-ELEC-002_RevC4_EN.md), [Sensor list Rev A](../../sensors/SENSOR_LIST.md), [schematic Rev B.4](../../../hardware/wiring/) |
> | §8 sequencer, §9 safety layers and HOT ABORT, §10 | **in force** | implemented as [SEQUENCE.md](../../SEQUENCE.md) |
> | §6, §12, §15 | partly in force | see the note under each |
>
> Where the code differs from a section still in force and no team decision
> says why: [TRACEABILITY.md, Differences from Rev A](../../TRACEABILITY.md#differences-from-rev-a) (D1–D9).

**HELIOS 1**

Electronics Subsystem — Design & Task Sheet

Pump motors and drives · battery and power · sensors and DAQ · sequencer and abort logic

| **Field**   | **Value**                                                                                                                                                                 |
|-------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Document    | HEL1-ELEC-001, Rev A (draft for team review)                                                                                                                              |
| Date        | 5 November 2026                                                                                                                                                           |
| Team        | Electronics (2 members). E1 Power & Drives and E2 Sensors, DAQ & Control are covered jointly.                                                                             |
| Prepared by | Electronics team (Hacı Aşurov + teammate)                                                                                                                                 |
| Based on    | HELIOS 1 Rev B specs and starting instructions                                                                                                                            |
| Conventions | SI units. Every Rev B number is an estimate (±10–30%). Pressures in bar(a) where NPSH matters, otherwise bar(g) unless noted. TBD = value owed by another team (see §13). |

# 0. Summary

> **Superseded.** Changed since: the pump is built in-house by the pump team and runs at **26 krpm** ([SEQUENCE.md](../../SEQUENCE.md) assumption 5); the Lehner motor was not chosen (the motor is the pump team's choice); the ADCs, sensors and I/O are those of [HEL1-ELEC-002 Rev C.4](../HEL1-ELEC-002_RevC4_EN.md). Kept: two 12S motor channels, a VESC speed controller over CAN, the Teensy 4.1, 4–20 mA transmitters, fiber link with a hard-wired E-stop. The pump-speed question below is closed by the 26 krpm design.

This sheet completes the Rev B Electronics first task (motor spec, sensor list, battery sizing, motor and controller selection with a wiring plan) and adds the DAQ, sequencer and abort logic that the Electronics role also owns. Numbers were re-checked first (§2); every selection below follows from that check.

### Key decisions

| **\#** | **Decision**     | **Choice**                                                                              | **Main reason**                                                                                                                           |
|--------|------------------|-----------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------|
| 1      | Pump motor       | Lehner 2280 inrunner, carbon rotor sleeve, winding for ≈1,700 rpm/V (2 + 1 spare)       | High-speed design (2-pole, confirm with Lehner); the carbon sleeve lifts the 50 krpm mechanical limit by up to 30% (≈65 krpm); 8 mm shaft |
| 2      | Motor controller | VESC 75/300-class FOC controller (2 + 1 spare). Fallback: Castle Phoenix Edge HVF 160   | Closed-loop rpm control over CAN with full telemetry; 75 V rating leaves margin at 12S                                                    |
| 3      | Battery          | Two independent 12S LiPo channels, each 2× 6S 5000 mAh                                  | Power-limited, not energy-limited: ≈99 A + 82 A nominal, 278 A total at the 12 kW peak                                                    |
| 4      | Power switching  | Per channel: 200 A fuse → loop key → TE LEV200 contactor with pre-charge                | Safe connection of controller capacitors; hardware cut-off from the E-stop                                                                |
| 5      | Control and DAQ  | Teensy 4.1 pad control unit + custom analog board (2× ADS131M08, ADS1220, 12× MAX31856) | Deterministic 1 kHz redline loop, local SD logging, native CAN and Ethernet                                                               |
| 6      | Sensors          | 4–20 mA pressure transmitters, K/T thermocouples, 5 kN load cell                        | 4–20 mA flags a broken wire (\< 3.6 mA) instead of reading 0 bar, and rejects drive noise                                                 |
| 7      | Remote link      | Fiber Ethernet + separate hard-wired 24 V E-stop loop                                   | Galvanic isolation; a cut cable puts the stand in a safe state                                                                            |

<table>
<colgroup>
<col style="width: 100%" />
</colgroup>
<tbody>
<tr class="odd">
<td><p><strong>Three items need team decisions</strong></p>
<ul>
<li><p><strong>Pump speed vs motor limit.</strong> High-power hobby inrunners in this class are mechanically limited to 50 krpm (Lehner 22xx/30xx); the carbon sleeve option gives ≈65 krpm. Electronics recommends that P3/P4 design the pumps for <strong>≤ 55 krpm</strong>, so the 62 krpm overspeed abort stays below the motor limit.</p></li>
<li><p><strong>Controller at 60 krpm.</strong> 60 krpm on a 2-pole motor is 60k ERPM (1 kHz electrical). That is inside the VESC FOC theoretical range (~150k ERPM), but users report trouble reaching the theoretical maximum. Buy one motor and one controller first and pass spin test E0.5 (§12) before ordering the rest.</p></li>
<li><p><strong>Redline inputs are owed.</strong> NPSH limits (P3/P4), regen-outlet temperature limit (P1), valve fail states and MEOP (S3), and clearance distance (S&amp;O 1/S2). Until then the limits in §9 are placeholders.</p></li>
</ul></td>
</tr>
</tbody>
</table>

### Where each Rev B task is answered

| **Rev B Electronics item**                                           | **Section**      |
|----------------------------------------------------------------------|------------------|
| Spec pump motors (≈2.75 kW hydraulic, 7–9 kW electrical, 12 kW peak) | §2, §3           |
| List sensors and ranges                                              | §5               |
| Size the battery for 12 kW peak                                      | §4               |
| Pump motors and drives; battery and controllers                      | §3, §4           |
| Sensors and DAQ                                                      | §5, §6, §7       |
| Sequencer and abort logic                                            | §8, §9           |
| Shared pump rule: one pump-to-motor interface with Electronics       | §3.4             |
| Deliverable: motor and controller selection with a wiring plan       | §3, §4, §10, §11 |

# 1. Scope and work packages

> **Historical.** Work packages of November 2026. Today's open work is in [OPEN_ITEMS.md](../../OPEN_ITEMS.md).

Both Electronics members work on both roles together. The work is split into packages so progress can be tracked on the team schedule; each package lists the teams whose input it waits on.

| **WP** | **Work package**                          | **Output** | **Status**                       | **Waits on**                            |
|--------|-------------------------------------------|------------|----------------------------------|-----------------------------------------|
| WP1    | Number check and power budget             | §2         | Done (this sheet)                | —                                       |
| WP2    | Motor and controller selection            | §3         | Proposed; buy 1 set for E0.5     | P3/P4 (speed, coupling)                 |
| WP3    | Battery and power distribution            | §4, Fig. 1 | Proposed                         | S&O 1 (battery rules)                   |
| WP4    | Sensor list and instrumentation           | §5         | Draft                            | P1, P2, S3 (port locations)             |
| WP5    | DAQ and pad control unit (PCB + firmware) | §6, §7     | Architecture fixed; PCB next     | S3 (valve list), Deputy CE (spark unit) |
| WP6    | Sequencer and abort logic                 | §8, §9     | Baseline; timings and limits TBD | P1, P2, P3, P4, S&O 1                   |
| WP7    | Remote operation and wiring               | §10, §11   | Draft                            | S2, S&O 1 (distances, routes)           |
| WP8    | Verification                              | §12        | Plan                             | S&O 2 (checklists)                      |

# 2. Number check (Rev B)

> **Superseded.** Redone in [HEL1-ELEC-002 Rev A](HEL1-ELEC-002_RevA_EN.md) §2 from the RPA numbers. Speeds of 50–60 krpm no longer apply: the in-house pump runs at 26 krpm. Outlet pressures still to be confirmed at 26 krpm ([OPEN_ITEMS.md](../../OPEN_ITEMS.md) items 2 and 4).

Assumptions: 90% ethanol ρ = 830 kg/m³, LOX ρ = 1141 kg/m³, pump efficiency η_p = 0.35–0.45 (0.40 nominal), motor + controller efficiency η_me = 0.88, 12S LiPo at 3.6 V/cell under load (43.2 V). Formulas are in Appendix A.

| **Item**               | **Rev B**        | **Electronics check**                                                                    | **Result**          |
|------------------------|------------------|------------------------------------------------------------------------------------------|---------------------|
| Fuel pump flow         | 0.52 L/s         | 0.424 kg/s ÷ 830 kg/m³ = 0.511 L/s (Rev B implies ρ ≈ 815 kg/m³)                         | OK                  |
| LOX pump flow          | 0.52 L/s         | 0.594 kg/s ÷ 1141 kg/m³ = 0.521 L/s                                                      | OK                  |
| Film cooling           | 10–15% of fuel   | If 0.424 kg/s excludes film fuel, pump flow and power rise 10–15%                        | Confirm with P1     |
| Pump head              | 29 / 24 bar rise | H = Δp/(ρg): fuel 356 m, LOX 214 m                                                       | Info for P3/P4      |
| Hydraulic power        | ≈2.75 kW         | 0.52 L/s × 29 bar = 1.51 kW; 0.52 L/s × 24 bar = 1.25 kW; total 2.76 kW                  | OK                  |
| Shaft power            | —                | Fuel 3.35–4.31 kW, LOX 2.77–3.57 kW (3.77 / 3.12 kW at η_p = 0.40)                       | New                 |
| Electrical, continuous | 7–9 kW           | 6.96–8.95 kW total (7.83 kW nominal: fuel 4.28 kW, LOX 3.55 kW)                          | OK                  |
| Electrical, peak       | 12 kW            | 1.35–1.7× continuous; covers spin-up and speed-loop margin                               | Keep as design peak |
| Specific speed         | 50–60 krpm       | ωs = ω√Q/(gH)^0.75 at 55 krpm: fuel 0.29, LOX 0.42 (low; 35–45% efficiency is plausible) | Info for P3/P4      |
| Shaft torque           | —                | At 55 krpm: fuel 0.65 N·m, LOX 0.54 N·m (0.72 / 0.60 N·m at 50 krpm)                     | Motor sizing input  |
| Battery current        | —                | 12 kW ÷ 43.2 V = 278 A total; nominal fuel ≈ 99 A, LOX ≈ 82 A                            | New                 |
| Battery energy         | —                | 30 s at 12 kW = 360 kJ = 100 Wh total (10 s mainstage only: ≈22 Wh)                      | Power-limited       |
| Pump speed             | 50–60 krpm       | Motor mechanical limit 50 krpm standard, ≈65 krpm with carbon sleeve                     | ⚠ Design ≤ 55 krpm  |

# 3. Pump motors and controllers

> **Superseded.** The pump is made in-house (26 krpm); the motor is the pump team's choice ([Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §0.4). The PCU still drives a **VESC** speed controller over CAN1 (`vesc.*` keys in [the settings file](../../../config/helios1-limits.txt)). The 62 krpm overspeed is now 30 krpm over / 22 krpm under, PLACEHOLDER.

## 3.1 Motor requirements

| **Parameter**   | **Requirement**                                   | **Basis**                                      |
|-----------------|---------------------------------------------------|------------------------------------------------|
| Shaft power     | ≥ 4.5 kW for 30 s per run                         | Fuel pump 3.8 kW nominal + 20% margin          |
| Torque          | ≥ 0.75 N·m for 30 s                               | 0.72 N·m at 50 krpm (§2)                       |
| Speed           | 50–60 krpm operating; mechanical rating ≥ 65 krpm | Rev B + 62 krpm overspeed abort                |
| Supply          | 12S LiPo, 42–50 V                                 | §4                                             |
| Kv              | 1,600–1,800 rpm/V                                 | Kv_min = 60,000 ÷ (0.9 × 42 V) = 1,590 rpm/V   |
| Poles           | 2-pole preferred                                  | Keeps electrical frequency at 1 kHz at 60 krpm |
| Shaft and mount | Identical on both pumps                           | Shared pump rule (P3/P4)                       |
| Thermal         | Housing ≤ 100 °C                                  | Lehner limit; motor redline 90 °C (§9)         |

## 3.2 Selected motor: Lehner 2280 with carbon rotor sleeve

- **Speed rating.** Lehner's 22xx series has a mechanical limit of 50,000 rpm; the carbon rotor sleeve option allows up to 30% more (≈65,000 rpm). The 10xx/15xx/19xx series reach 85,000 rpm but are smaller and lower in power.

- **Size.** 2280: about 800 g, 8 mm shaft. Listed from €469 incl. VAT, plus €50 for the carbon sleeve and €10 for the 6-lead connection option (Lehner shop, checked Nov 2026).

- **Winding.** Order the 6-lead version: star/delta switching changes rpm/V by a factor of 1.73, so one motor covers two Kv points. Ask Lehner for the winding that gives ≈1,700 rpm/V in delta at 12S.

- **Send Lehner the operating point** (12S, 55 krpm, 0.65 N·m, 30 s). Their manual warns that running outside the permitted efficiency range can thermally destroy the magnet rotor through eddy currents.

- **Heating per run.** ≈430 W of loss for 30 s heats a 0.5 kg active mass by ≈57 K. Start each run below 40 °C, allow cool-down between runs, and keep the 90 °C redline.

- **Larger alternative.** Lehner 30-series (3040 / 3060 / 3080, ≈12 / 17 / 30 kW at 50 krpm) has the same 50 krpm limit and is heavier; it is oversized for 4.5 kW.

- **Budget option, bench only.** 40 mm-class EDF inrunners (12S, 1,400–1,800 Kv) are cheap for controller tuning, but many are 4-pole (doubling ERPM) and rpm limits are rarely published. Do not use one on a pump until its rpm rating is confirmed in writing.

## 3.3 Selected controller: VESC 75/300 class

- **Features.** FOC with closed-loop speed (PID) mode commanded over CAN. CAN status messages report ERPM, motor and battery current, duty cycle, input voltage, and FET and motor temperature.

- **Voltage margin.** A full 12S pack is 50.4 V, leaving ≈33% margin on a 75 V controller for switching spikes.

- **ERPM check.** 60 krpm × 1 pole pair = 60k ERPM. At 30 kHz switching that is 30 PWM periods per electrical cycle. The VESC FOC theoretical limit is ~150k ERPM, but forum reports show difficulty reaching it, so test E0.5 is a hard gate before buying more units.

- **Suppliers.** Trampa (original VESC 75/300) or Maytech (75/300-based units).

- **Starting settings.** Switching frequency 30 kHz; software max ERPM 63,000 (backstop behind the 62 krpm PCU abort); battery current limit 150 A; temperature limits 80 °C FET and 90 °C motor. Mount on an aluminium plate with forced air during runs.

- **Fallback: Castle Phoenix Edge HVF 160.** 3S–12S (50.4 V max), rated 160 A continuous under Castle's stated airflow conditions (the same listing also quotes 120 A sustained), logs voltage, rpm, current and temperature, listed at \$349.95. Limits: PWM command only (no CAN), governor-style speed control, less telemetry.

## 3.4 Pump-to-motor interface (shared pump rule)

| **Item**             | **Value / requirement**                                                                                                                                                                                                      | **Owner**           |
|----------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------|
| Motor shaft          | Ø8 mm (Lehner 22xx), identical on both pumps                                                                                                                                                                                 | Electronics → P3/P4 |
| Coupling             | Defined by P3/P4 (flexible or direct); P3/P4 state allowed misalignment                                                                                                                                                      | P3/P4               |
| Mounting             | Front-face screws; maximum thread engagement 3 mm (Lehner manual)                                                                                                                                                            | P3/P4, S1           |
| Speed feedback       | Controller telemetry (primary); optional optical/Hall tachometer on the coupling for an independent overspeed check                                                                                                          | Electronics         |
| Direction            | Set in the controller (swap two phases or software)                                                                                                                                                                          | Electronics         |
| LOX motor isolation  | P4 concept. Electronics needs: motor kept at ambient and dry (no LOX contact), a temperature sensor on the motor flange with an alarm below 0 °C, and space for an optional 24 V heater and dry N2 purge of the motor cavity | P4 + Electronics    |
| Future turbine drive | The PCU commands an abstract 'pump speed' setpoint and reads speed back; only the drive layer changes                                                                                                                        | Electronics         |

# 4. Battery and power distribution

> **Superseded.** Restated in [HEL1-ELEC-002 Rev A](HEL1-ELEC-002_RevA_EN.md) §4 (two 12S channels, K1/K2). The pre-charge logic below is still the one the PCU runs (95 % within 2 s, K on, 100 ms overlap, fault below 90 %): requirement R-03 in [TRACEABILITY.md](../../TRACEABILITY.md).

## 4.1 Battery sizing

| **Quantity**        | **Value**                                                                                    | **Note**                                                               |
|---------------------|----------------------------------------------------------------------------------------------|------------------------------------------------------------------------|
| Channel power       | Fuel 4.28 kW, LOX 3.55 kW nominal; 6 kW each at peak                                         | §2                                                                     |
| 12S voltage         | 50.4 V full · 46.2 V nominal · 43.2 V loaded · 42.0 V end of run · 39.6 V abort (3.3 V/cell) | 3.5–4.2 V/cell                                                         |
| Current per channel | Nominal fuel 99 A, LOX 82 A; peak ≈ 139 A                                                    | 6 kW ÷ 43.2 V                                                          |
| Pack per channel    | 2× 6S 5000 mAh in series = 12S 5 Ah, 222 Wh                                                  | 4 packs + 2 spares                                                     |
| C-rate              | Peak 28 C, nominal 20 C                                                                      | Buy genuine ≥ 50 C packs; log cell internal resistance (target ≤ 3 mΩ) |
| Voltage sag         | 12 × 2.5 mΩ + 5 mΩ wiring = 35 mΩ → 4.9 V at 140 A (46.2 → 41.3 V)                           | Still above the 39.6 V abort                                           |
| Energy per run      | 36–50 Wh per channel (30 s, including spin-up) → 16–23% depth of discharge                   | Recharge between hot fires                                             |

**Why two independent channels:** one pack per motor halves the current per connector, contactor and fuse, and a fault in one channel does not brown out the other. The packs live in the power bay next to the controllers, so the high-current leads stay short; only signals travel to the control position.

![Figure 1 — Motor power channel (one of two) and the contactor coil safety chain](img/elec001_fig1.png)

*Figure 1 — Motor power channel (one of two) and the contactor coil safety chain*

## 4.2 Power components

| **Part**          | **Specification**                                                                                                | **Why**                                                                         |
|-------------------|------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------|
| Fuse              | 200 A ANL or MEGA per channel, at the battery + terminal                                                         | Short-circuit protection above the 139 A peak                                   |
| Loop key          | Pull-to-safe disconnect (anti-spark)                                                                             | Physical lock-out for S&O; nothing can energize the motors without it           |
| Main contactor K1 | TE LEV200, 500 A contacts, 12–900 V DC, 24 V coil (LEV200A5ANA)                                                  | Opened by the E-stop chain; RS lists the 12 V-coil version at £120.90 excl. VAT |
| Pre-charge KP     | Small relay + 50 Ω 25 W wirewound                                                                                | τ = RC = 0.15 s for ≈3 mF; 95% in 0.45 s; 1 A peak, 3.8 J                       |
| Bleed resistor    | 2 kΩ 5 W across the controller input                                                                             | 1.3 W at 50 V; discharges capacitors (τ ≈ 6 s) after K1 opens                   |
| Wiring            | 8 AWG (≈10 mm²) silicone minimum; 6 AWG if longer than 0.5 m; battery–controller ≤ 0.3 m or add a capacitor bank | Low drop and ripple; long leads damage controller capacitors                    |
| Motor phases      | 8 AWG, twisted triplet, ≤ 0.5 m; 6 mm bullets (Lehner)                                                           | Lower EMI                                                                       |
| Connectors        | AS150U anti-spark or 8 mm bullets                                                                                | Rated for 150 A class                                                           |

### Pre-charge logic (PCU)

1.  KP on.

2.  Wait until controller bus voltage ≥ 95% of pack voltage (read from controller telemetry), at most 2 s.

3.  K1 on, wait 100 ms, KP off.

4.  If bus voltage \< 90% at 2 s → FAULT (short or damaged controller); K1 stays open and the state machine goes to SAFING.

## 4.3 Control power (24 V)

- **Separate 24 V LiFePO4 battery** (8S, 25.6 V nominal, 10–20 Ah), isolated from the motor packs so motor current cannot brown out the controller.

- **Load estimate.** About 150 W peak (valves 6 × 10–15 W, 15 sensor loops × 20 mA × 24 V ≈ 7 W, PCU and analog board ≈ 5 W, spark unit TBD, contactor coils) and about 30 W idle. 10 Ah lasts more than 6 h idle.

- **Distribution.** Each branch has its own blade fuse. DC-DC converters supply 24 → 12 V (spark unit, if 12 V) and 24 → 5 V (logic). LDOs supply 3.3 V and 5 V load-cell excitation.

# 5. Sensor list and ranges

> **Superseded.** Tags such as PT-C1 are gone. The sensor set is [Sensor list Rev A](../../sensors/SENSOR_LIST.md) and the 78-channel table of [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §5.2.

Tag convention: **PT** pressure, **TT** temperature, **FT** flow, **LC** load cell, **ST** speed, **OS** optical, **ZS** valve position. Second letter: **C** chamber, **F** fuel, **O** LOX, **N** nitrogen, **I** igniter, **M** motor. Port locations are owed by P1, P2 and S3 for the P&ID.

| **Tag**  | **Measurement**                       | **Range**        | **Sensor / output**                        | **Rate** | **Redline**      |
|----------|---------------------------------------|------------------|--------------------------------------------|----------|------------------|
| PT-C1    | Chamber pressure                      | 0–40 bar         | 4–20 mA, on a standoff tube                | 4 kHz    | Yes              |
| PT-F1    | Fuel tank                             | 0–10 bar         | 4–20 mA                                    | 1 kHz    | Yes              |
| PT-O1    | LOX tank                              | 0–10 bar         | 4–20 mA, O2-cleaned                        | 1 kHz    | Yes              |
| PT-F2    | Fuel pump inlet (NPSH)                | 0–10 bar(a)      | 4–20 mA                                    | 1 kHz    | Yes              |
| PT-O2    | LOX pump inlet (NPSH)                 | 0–10 bar(a)      | 4–20 mA, O2-cleaned, cryo standoff         | 1 kHz    | Yes              |
| PT-F3    | Fuel pump discharge                   | 0–70 bar         | 4–20 mA                                    | 1 kHz    | Yes              |
| PT-O3    | LOX pump discharge                    | 0–70 bar         | 4–20 mA, O2-cleaned                        | 1 kHz    | Yes              |
| PT-F4    | Regen outlet / fuel injector manifold | 0–70 bar         | 4–20 mA                                    | 1 kHz    | —                |
| PT-O4    | LOX injector manifold                 | 0–70 bar         | 4–20 mA, O2-cleaned                        | 1 kHz    | —                |
| PT-F5    | Film-cooling ring (optional)          | 0–70 bar         | 4–20 mA                                    | 1 kHz    | —                |
| PT-N1    | N2 supply bottle                      | 0–300 bar        | 4–20 mA                                    | 10 Hz    | Hold if low      |
| PT-N2    | Regulated N2 (press/purge)            | 0–16 bar         | 4–20 mA                                    | 100 Hz   | —                |
| PT-I1    | Igniter chamber                       | 0–40 bar         | 4–20 mA                                    | 1 kHz    | Ignition confirm |
| FT-F1    | Fuel flow                             | 0–1.0 L/s        | Turbine meter, 4–20 mA                     | 1 kHz    | —                |
| FT-O1    | LOX flow                              | 0–1.0 L/s        | Venturi + ΔP transmitter, water-calibrated | 1 kHz    | —                |
| LC-1     | Thrust                                | 0–5 kN           | S-type load cell, 2 mV/V, ADS1220          | 1–2 kHz  | Yes              |
| TT-O1    | LOX tank liquid                       | −200…+50 °C      | Type T, ungrounded                         | 10 Hz    | —                |
| TT-O2    | LOX pump inlet                        | −200…+50 °C      | Type T, 1.5 mm                             | 20 Hz    | Chill hold       |
| TT-O3    | LOX pump housing                      | −200…+50 °C      | Type T                                     | 10 Hz    | —                |
| TT-F1    | Fuel pump inlet                       | −20…+60 °C       | Type K                                     | 10 Hz    | —                |
| TT-F2    | Regen outlet coolant                  | 0…+250 °C        | Type K, 1.5 mm                             | 20 Hz    | Yes (P1)         |
| TT-C1…C3 | Chamber outer wall, 3 stations        | 0…+600 °C        | Type K, surface                            | 10 Hz    | —                |
| TT-I1    | Igniter body                          | 0…+1000 °C       | Type K                                     | 20 Hz    | Ignition backup  |
| TT-M1/M2 | Motor flange A/B                      | −40…+150 °C      | Type K                                     | 10 Hz    | Yes              |
| OS-C1    | Plume light                           | 0–3.3 V          | Photodiode + amplifier                     | 1 kHz    | Ignition confirm |
| ST-F1/O1 | Pump speed                            | 0–70 krpm        | Controller CAN telemetry                   | 200 Hz   | Yes              |
| EB-A/B   | Battery voltage, current              | 0–60 V / 0–400 A | Controller telemetry                       | 200 Hz   | Yes (V)          |
| ZS-F1/O1 | Main valve open/closed                | Discrete         | Limit switches                             | Event    | Start check      |

### Notes

- **Why 4–20 mA.** Two-wire loops are powered from 24 V. A broken wire reads \< 3.6 mA and is flagged as a fault instead of reading as 0 bar. The loops are immune to motor-drive noise, and a 50 Ω 0.1% shunt turns 4–20 mA into 0.2–1.0 V, directly inside the ADS131M08 ±1.2 V input range.

- **Ranges.** 0–70 bar covers fuel discharge (32 bar) with dead-head and water-hammer margin; choose transmitters with ≥ 3× full-scale burst pressure and ≤ 1–2 ms response.

- **LOX side.** Use oxygen-cleaned transmitters with stainless wetted parts and no hydrocarbon fill, mounted on a 20–30 cm standoff so the electronics stay warm.

- **Chamber pressure.** A standoff tube (≈1/8 in, 30 cm) keeps hot gas away from the sensor at the cost of bandwidth; purge it with N2 after each run. Combustion-instability measurement would need a flush, cooled piezo sensor and is out of scope for Rev A.

- **Thermocouples.** Use ungrounded junctions to avoid ground loops through the plumbing, Type T for cryogenic points, and matching extension wire.

- **Calibration.** Check each PT at 3 points against a reference gauge, the load cell with known masses or a hydraulic calibrator, and TCs in ice water and liquid nitrogen (−196 °C, Type T).

# 6. DAQ and control architecture

> **Partly in force.** Still in force: the 1 kHz loop, the 50 Hz telemetry and 20 Hz heartbeat ([PROTOCOL.md](../../PROTOCOL.md)), the settings file locked once ARMED and its CRC shown in the console and the log ([LIMITS.md](../../LIMITS.md)). Changed: the ADCs and converters ([Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §6.2); the simulation mode is a PC program, not part of the PCU firmware ([PCU_SIM.md](../../PCU_SIM.md)). **Differs without a decision:** the SD card gets 1 kHz values, not every raw sample at full rate ([D9](../../TRACEABILITY.md#differences-from-rev-a)).

![Figure 2 — System architecture: control position, pad box, power bay](img/elec001_fig2.png)

*Figure 2 — System architecture: control position, pad box, power bay*

| **Block**              | **Part**                                      | **Key specs**                                                                                                               | **Note**                                       |
|------------------------|-----------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------|------------------------------------------------|
| Pad control unit (PCU) | Teensy 4.1                                    | 600 MHz Cortex-M7, on-board Ethernet PHY, 3× CAN (1× CAN FD), SD slot                                                       | Hard real-time loop; keep 1 spare              |
| Pressure/flow ADC      | 2× TI ADS131M08                               | 8 ch each, simultaneous, 24-bit, up to 32 kSPS, PGA 1–128, SPI                                                              | 16 ch at 4 kSPS                                |
| Load-cell ADC          | TI ADS1220                                    | 24-bit, ratiometric reference input, up to 2 kSPS                                                                           | 5 V excitation                                 |
| TC converters          | 12× MAX31856                                  | Any TC type incl. K and T, cold-junction compensation, open-circuit detection                                               | One chip-select per channel                    |
| CAN to controllers     | 2× ISO1050                                    | Isolated CAN transceiver, up to 1 Mbit/s                                                                                    | Separates motor power ground from logic ground |
| Outputs                | 16 ch, 24 V                                   | Smart high-side drivers or logic-level MOSFETs + flyback diodes; ≥ 1.5 A per channel; current sense for open-coil detection | Check against valve coil current from S3       |
| Network                | 2× 100BASE-FX media converters + small switch | Multimode fiber up to 2 km                                                                                                  | Cameras can share the switch                   |
| Ground station         | Laptop                                        | Python GUI (e.g., PyQt + pyqtgraph); records the stream as a backup log                                                     | Two-step confirm on commands                   |

### Firmware structure

- **1 kHz control loop** (timer interrupt): read ADC buffers → convert to engineering units → check redlines with persistence counters → step the state machine → write outputs.

- **Logging.** All raw channels go to the SD card at full rate with timestamps: 16 ch × 4 kSPS × 3 B = 192 kB/s, about 23 MB per 2-minute run.

- **Telemetry.** A 50 Hz decimated stream goes to the ground station over UDP. Commands carry a sequence number and CRC. The ground station sends a 20 Hz heartbeat.

- **Configuration.** Limits and timings live in a versioned file on the SD card. Its hash is shown in the GUI and written to the log. Test-stage profiles (1, 3, 5, 10 s) are selectable, and the configuration is locked once ARMED.

- **Simulation mode** replaces sensor inputs for hardware-in-the-loop testing. It is interlocked so the system cannot be ARMED with actuator power while in simulation.

# 7. Discrete I/O list

> **Superseded.** Outputs OUT0–OUT15 and inputs IN0–IN9 are in [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §6.4–6.5. The rule *de-energized = safe* still holds.

Valve fail states must be confirmed by S3. The rule is: **de-energized = safe** (mains and press valves closed, vents open).

| **Ch**  | **Tag** | **Function**                     | **De-energized state** | **Supply**      |
|---------|---------|----------------------------------|------------------------|-----------------|
| DO1     | XV-F1   | Fuel main valve (pilot solenoid) | Closed (NC)            | Actuator rail   |
| DO2     | XV-O1   | LOX main valve (pilot solenoid)  | Closed (NC)            | Actuator rail   |
| DO3     | XV-F2   | Fuel tank pressurization         | Closed (NC)            | Actuator rail   |
| DO4     | XV-O2   | LOX tank pressurization          | Closed (NC)            | Actuator rail   |
| DO5     | XV-F3   | Fuel tank vent                   | OPEN (NO valve)        | Actuator rail   |
| DO6     | XV-O3   | LOX tank vent                    | OPEN (NO valve)        | Actuator rail   |
| DO7     | XV-O4   | LOX chilldown bleed              | Closed (NC)            | Actuator rail   |
| DO8     | XV-N1   | N2 purge, injector/chamber       | Closed (TBD S3/S&O)    | Actuator rail   |
| DO9     | XV-I1   | Igniter oxidizer                 | Closed (NC)            | Actuator rail   |
| DO10    | XV-I2   | Igniter fuel                     | Closed (NC)            | Actuator rail   |
| DO11    | SP-I1   | Spark unit enable                | Off                    | Actuator rail   |
| DO12/13 | KP-A/B  | Pre-charge relays                | Open                   | Safety chain    |
| DO14/15 | K1-A/B  | Main contactor coils             | Open                   | Safety chain    |
| DO16    | BCN     | Beacon and siren                 | Off (on when ARMED)    | Unswitched 24 V |

**Digital inputs (8):** E-stop loop status, arm key, safety-relay feedback, actuator-rail present, ZS-F1 open/closed, ZS-O1 open/closed. Add an output expander if P4's isolation concept needs a motor heater channel.

# 8. Sequencer

> **In force.** This is still the source of the test sequence. The code follows it ([SEQUENCE.md](../../SEQUENCE.md), requirements R-01 … R-10 in [TRACEABILITY.md](../../TRACEABILITY.md)) with these changes: He instead of N₂; pumps 26 krpm; the chill-down condition must hold 3 s; SHUTDOWN goes on to PURGE after 3 s even if a pump speed never falls; a failed igniter confirmation goes straight to SAFING (the mains never open, as here). **Differs without a decision:** no igniter valves and a different ignition confirmation ([D8](../../TRACEABILITY.md#differences-from-rev-a)), no purge valve ([D7](../../TRACEABILITY.md#differences-from-rev-a)).

Baseline proposal for team review. Timings must be confirmed with P1, P2 and the Deputy Chief Engineer; S&O 2 turns the operator steps into checklists.

![Figure 3 — Sequencer state machine](img/elec001_fig3.png)

*Figure 3 — Sequencer state machine*

| **State**        | **Entry actions**                                                                                             | **Exit condition**                                                   | **Timeout / fail**                        |
|------------------|---------------------------------------------------------------------------------------------------------------|----------------------------------------------------------------------|-------------------------------------------|
| S0 SAFE          | Actuator power off, vents open, contactors open, logging on                                                   | Key + ARM + S&O 1 GO                                                 | —                                         |
| S1 ARMED         | Actuator power on, beacon on, pre-charge and K1 on both channels, sensor self-check (all loops 4–20 mA valid) | Operator: PRESSURIZE                                                 | Pre-charge fail → S11                     |
| S2 PRESSURIZE    | Vents close, press valves open                                                                                | Tank pressure 3.5–4.0 bar for 5 s                                    | 60 s → S11                                |
| S3 LOX CHILLDOWN | Chilldown bleed open                                                                                          | TT-O2 ≤ chill limit (P4; placeholder −170 °C) and PT-O2 ≥ NPSH limit | 300 s → S11                               |
| S4 READY/HOLD    | Bleed open or pulsed to keep the pump cold                                                                    | Operator FIRE (key on) and all checks green                          | Operator ABORT → S11                      |
| S5 TERMINAL      | T−10 s automatic count; checks re-run every ms; siren                                                         | T−1.5 s                                                              | Any failed check → S11                    |
| S6 IGNITION      | T−1.5 s spark on; T−1.3 s igniter valves open; bleed closes                                                   | Igniter confirmed by T−0.5 s (PT-I1, OS-C1 or TT-I1)                 | No confirm → HOT ABORT (mains never open) |
| S7 START         | T0 fuel main open; T+0.1 s LOX main open; T+0.1 → T+0.8 s pump ramp to setpoint; T+0.5 s igniter off          | Pc \> 2 bar at T+0.3 s and ≥ 16 bar at T+1.0 s                       | Fail → HOT ABORT                          |
| S8 MAINSTAGE     | All redlines active                                                                                           | Burn time reached (1 / 3 / 5 / 10 s by stage)                        | Redline → HOT ABORT                       |
| S9 SHUTDOWN      | Pumps → 0 rpm (0.4 s ramp); LOX main close; fuel main close 0.2 s later                                       | Both pumps \< 1 krpm                                                 | —                                         |
| S10 N2 PURGE     | Purge valve open 5 s                                                                                          | Timer                                                                | —                                         |
| S11 SAFING       | Press valves close, vents open, K1 open after pumps stop, igniter off                                         | Operator: SAFE                                                       | —                                         |

![Figure 4 — Baseline hot-fire timeline (10 s stage) with the main redlines](img/elec001_fig4.png)

*Figure 4 — Baseline hot-fire timeline (10 s stage) with the main redlines*

### Design notes

- **Tank-head start.** The mains open with the pumps stopped, so the 3.5–4 bar tank pressure feeds a low-flow start into the burning igniter, and the pumps then ramp. This avoids dead-heading spinning pumps against closed valves and avoids a large propellant slug at ignition. P1–P4 must confirm the flow path is open enough with the pumps stationary.

- **Fuel lead at start, LOX first at shutdown.** Both keep the chamber fuel-rich during transients, which protects the walls from hot oxidizer-rich gas. The 0.1 s lag must account for regen-jacket fill time (P1/P2).

- **Speed control is closed-loop** with a ramp-rate limit, so both pumps follow the same profile regardless of battery state.

# 9. Abort logic and safety layers

> **Partly in force.** Layers L1–L6 and the HOT ABORT sequence are in force (watchdog: [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §6.6). The limit values now live in [the settings file](../../../config/helios1-limits.txt) and the list in [SEQUENCE.md](../../SEQUENCE.md#abort-limits). **Differs without a decision:** rows 11, 13, 14 and 17 have no limit in the code ([D1](../../TRACEABILITY.md#differences-from-rev-a), [D2](../../TRACEABILITY.md#differences-from-rev-a), [D3](../../TRACEABILITY.md#differences-from-rev-a), [D4](../../TRACEABILITY.md#differences-from-rev-a)), row 18 works by sensor vote ([D5](../../TRACEABILITY.md#differences-from-rev-a)), row 16 vents only after SHUTDOWN and PURGE ([D6](../../TRACEABILITY.md#differences-from-rev-a)), and the purge of the HOT ABORT has no valve ([D7](../../TRACEABILITY.md#differences-from-rev-a)).

| **Layer** | **Mechanism**                                             | **Acts on**                                        | **Response**                                       |
|-----------|-----------------------------------------------------------|----------------------------------------------------|----------------------------------------------------|
| L1        | Software redlines in the PCU (1 kHz, persistence filters) | Table below                                        | HOT ABORT or SAFING sequence                       |
| L2        | Operator ABORT button (GUI)                               | Network command                                    | Same sequence as L1                                |
| L3        | Heartbeat watchdog                                        | No ground-station heartbeat for 250 ms             | Cold: SAFING · Hot: HOT ABORT                      |
| L4        | PCU watchdog (dynamic enable)                             | Firmware stops toggling the enable pin             | Actuator rail and contactor coils drop in hardware |
| L5        | Hard-wired E-stop loop                                    | Button pressed or cable cut                        | Same as L4, independent of all software            |
| L6        | Passive design                                            | NC mains, NO vents, fuses, tank relief valves (S3) | Safe state without power                           |

L4/L5 close both mains at once (no lead/lag control). That is accepted for an emergency stop; the controlled HOT ABORT is preferred whenever the PCU is alive.

## Redline table (proposed values — final values set with owners and signed off by S&O 1)

| **\#** | **Parameter (sensor)**                    | **Active**       | **Limit**                                      | **Persist** | **Action**                   |
|--------|-------------------------------------------|------------------|------------------------------------------------|-------------|------------------------------|
| 1      | Igniter not confirmed (PT-I1/OS-C1/TT-I1) | T−1.3…−0.5 s     | No confirm by T−0.5 s                          | —           | HOT ABORT, no mains          |
| 2      | Pc low at start (PT-C1)                   | T+0.3 s          | \< 2 bar                                       | 20 ms       | HOT ABORT                    |
| 3      | Pc low, mainstage (PT-C1)                 | T+1.0 s → cutoff | \< 16 bar (80%)                                | 20 ms       | HOT ABORT                    |
| 4      | Pc high (PT-C1)                           | From T0          | \> 26 bar (130%)                               | 5 ms        | HOT ABORT                    |
| 5      | Pc roughness (PT-C1, 4 kHz)               | Mainstage        | \> ±10% peak-to-peak (TBD)                     | 50 ms       | Flag first; abort once tuned |
| 6      | Fuel pump inlet (PT-F2)                   | Pumps running    | \< NPSH limit (P3; placeholder 2.0 bar(a))     | 20 ms       | HOT ABORT                    |
| 7      | LOX pump inlet (PT-O2)                    | Pumps running    | \< NPSH limit (P4; placeholder 2.5 bar(a))     | 20 ms       | HOT ABORT                    |
| 8      | LOX pump not chilled (TT-O2)              | Before T0        | \> chill limit (P4; placeholder −170 °C)       | —           | HOLD                         |
| 9      | Pump overspeed (ST-F1/O1)                 | Always           | \> 62 krpm (motor limit ≈65 krpm)              | 10 ms       | HOT ABORT                    |
| 10     | Pump underspeed (ST-F1/O1)                | Mainstage        | \< 90% of setpoint                             | 50 ms       | HOT ABORT                    |
| 11     | Pump discharge high (PT-F3/O3)            | Always           | \> 42 bar fuel / \> 36 bar LOX (≈1.3× nominal) | 10 ms       | HOT ABORT                    |
| 12     | Regen outlet temperature (TT-F2)          | Mainstage        | \> TBD (P1)                                    | 100 ms      | HOT ABORT                    |
| 13     | Controller fault or overcurrent           | Always           | Fault code or \> 180 A                         | 10 ms       | HOT ABORT                    |
| 14     | Motor temperature (TT-M1/M2)              | Always           | \> 90 °C                                       | 200 ms      | HOT ABORT                    |
| 15     | Motor bus undervoltage (EB-A/B)           | Pumps running    | \< 39.6 V (3.3 V/cell)                         | 50 ms       | HOT ABORT                    |
| 16     | Tank overpressure (PT-F1/O1)              | Always           | \> MEOP (S3; placeholder 5 bar)                | 50 ms       | Vent + ABORT                 |
| 17     | Thrust above structural (LC-1)            | Always           | \> 3.0 kN (S1 designs to 3.3 kN)               | 20 ms       | HOT ABORT                    |
| 18     | Redline sensor fault (any redline PT)     | Always           | Loop \< 3.6 mA or \> 21 mA                     | 10 ms       | Hot: ABORT · Cold: HOLD      |
| 19     | Heartbeat lost                            | ARMED and later  | \> 250 ms                                      | —           | Hot: ABORT · Cold: SAFING    |
| 20     | Operator ABORT / E-stop                   | Always           | Pressed                                        | —           | ABORT / hardware safe        |

**Persistence filter:** a limit must be violated for N consecutive 1 ms samples before it trips. This rejects single-sample noise spikes without hiding real events; the N values above are starting points to tune from cold-flow data.

### HOT ABORT sequence

1.  t = 0: close LOX main, close igniter valves, spark off.

2.  t = 0: pump setpoint 0 rpm (controlled ramp-down).

3.  t = 0.2 s: close fuel main (fuel-rich shutdown).

4.  t = 0.2 s: N2 purge on for 5 s.

5.  Then SAFING: press valves close, vents open, contactors open once both pumps are below 1 krpm.

# 10. Remote operation and communications

> **In force.** Fiber plus a hard-wired E-stop cable (W13 in [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §6.6), heartbeat, two-step confirm in the console ([CONSOLE.md](../../CONSOLE.md)), no wireless in the command path. There is no CHILL command: chill-down starts by itself once the tanks are pressurized.

- **Distance.** The control-position distance is set by S&O 1 and S2. The design supports a 300 m copper E-stop loop and up to 2 km of fiber.

- **Fiber link.** A 2-core outdoor multimode cable with 100BASE-FX media converters carries PCU commands, telemetry and IP-camera video. Fiber gives full galvanic isolation between the stand and the operators.

- **E-stop loop.** 2-core 1.5 mm² cable at 24 V, about 100 mA. A 300 m run is a 600 m loop of ≈7.3 Ω, about 0.7 V drop. The latching NC mushroom button and the arm key are in series; any break drops the safety relay.

- **Heartbeat.** The ground station sends 20 Hz; after 250 ms without one the PCU goes to SAFING (cold) or HOT ABORT (hot).

- **Commands.** ARM, PRESSURIZE, CHILL and FIRE need a two-step confirm in the GUI. FIRE is accepted only with the key switch on.

- **No wireless in the command or abort path.** Wi-Fi or LTE may be used only for non-critical monitoring.

- **Warnings.** The beacon is on whenever ARMED, and the siren sounds at T−10 s (aligned with the S&O 2 countdown script).

# 11. Wiring plan

> **Superseded.** Cables W1–W16 of [HEL1-ELEC-002 Rev A](HEL1-ELEC-002_RevA_EN.md) §7, schematic [Rev B.4](../../../hardware/wiring/).

| **ID** | **From → To**                            | **Cable**                             | **Connector**              | **Notes**                                             |
|--------|------------------------------------------|---------------------------------------|----------------------------|-------------------------------------------------------|
| H1/H2  | Battery A/B → fuse → K1 → controller A/B | 8–6 AWG silicone                      | AS150U                     | ≤ 0.3 m to the controller                             |
| H3/H4  | Controller → motor A/B                   | 3 × 8 AWG, twisted                    | 6 mm bullets               | ≤ 0.5 m; keep away from signals                       |
| H5     | Pad box → pressure transmitters          | 2-core shielded twisted pair, 0.5 mm² | M12 A-coded 4-pin          | Shield grounded at pad box only                       |
| H6     | Pad box → thermocouples                  | Matching K/T extension wire           | Miniature TC plugs         | Colour-coded by type                                  |
| H7     | Pad box → load cell                      | 4-wire (6-wire with sense) shielded   | M12 8-pin                  | Short and fixed to the stand                          |
| H8     | Pad box → valves, igniter                | 2-core 0.75–1.0 mm²                   | M12 or DIN 43650           | Flyback suppression at the driver                     |
| H9     | PCU → controllers (CAN)                  | Twisted pair 120 Ω, shielded          | JST-PH / M8                | Isolated transceivers; terminated both ends           |
| H10    | 24 V distribution                        | 1.0–1.5 mm²                           | Ferrules + terminal blocks | Fused per branch                                      |
| H11    | Pad box ↔ control position               | Fiber 2-core + 2 × 1.5 mm² E-stop     | SC (fiber), M12 (E-stop)   | Armoured or in conduit                                |
| H12    | Bonding                                  | 6 mm² green/yellow                    | Ring lugs                  | Stand frame, pad box and power bay to one earth point |

### Grounding and EMI

- **Two ground domains.** Signal ground has a single star point in the pad box. The motor power domain is tied to it only through the isolated CAN transceivers (no direct connection), so motor current never flows in sensor returns.

- **Earth bonding.** The stand frame, pad box chassis and power bay chassis are bonded to one earth rod.

- **Separation.** Keep sensor cables at least 30 cm from motor and phase leads and cross them at 90°. Twist the phase leads and add ferrites on the CAN lines at the controllers.

- **Labels.** Label every cable at both ends with its tag and channel (e.g., "PT-O2 / AFE CH05"). Keep the pinout in the I/O list.

# 12. Verification and test plan (Electronics)

> **Partly in force.** Still a useful test plan. The bench checks are in [firmware/BENCH.md](../../../firmware/BENCH.md) and recorded in [firmware/BENCH_LOG.md](../../../firmware/BENCH_LOG.md); the watchdog trips in 57–69 ms (E0.4 asks < 100 ms).

| **Test** | **What**                                                        | **Pass criteria**                                                                                                    | **Before**          |
|----------|-----------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------|---------------------|
| E0.1     | Sensor calibration (PT 3-point, load cell masses, TC ice / LN2) | Within transmitter accuracy; calibration file versioned                                                              | Any stand test      |
| E0.2     | Valve function and timing                                       | Command → limit-switch time recorded; every valve goes to its safe state on actuator-rail loss                       | Cold flow           |
| E0.3     | Pre-charge, contactor, E-stop                                   | Pre-charge \< 2 s; E-stop opens K1 and drops the actuator rail in \< 50 ms (measured)                                | Motor runs          |
| E0.4     | PCU watchdog                                                    | Halted firmware → actuator rail drops in \< 100 ms                                                                   | Motor runs          |
| E0.5     | Motor + controller spin test (behind shield)                    | Stable 60 krpm, ERPM telemetry correct, temperatures in limits; then loaded test                                     | Ordering more units |
| E0.6     | Sequencer hardware-in-the-loop                                  | Full sequence in simulation; every redline in §9, heartbeat loss and an unplugged sensor each give the correct abort | Any propellant      |
| E1       | Pump water tests (with P3/P4)                                   | Head, flow and electrical power measured → update η_p and battery sizing                                             | Cold flow           |
| E2       | Water cold flow on the stand                                    | End-to-end over the full cable length; noise check with motors running                                               | LOX                 |
| E3       | LOX chilldown and cold flow (no ignition)                       | Cryogenic sensors valid; NPSH margin and chill time measured                                                         | Igniter on stand    |
| E4       | Igniter tests (with Deputy CE)                                  | Ignition-confirm thresholds tuned on 10+ starts                                                                      | Hot fire            |
| E5       | Hot fire 1 s → 3 s → 5 s → 10 s                                 | Before each: dry abort-injection run (E-stop, heartbeat cut, one simulated redline)                                  | Each step           |

# 13. Interface requests (what Electronics needs from other teams)

> **Superseded.** See [OPEN_ITEMS.md](../../OPEN_ITEMS.md) and §9 of [HEL1-ELEC-002 Rev A](HEL1-ELEC-002_RevA_EN.md).

| **From**       | **We need**                                                                                                                         | **Used for**                                            |
|----------------|-------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------|
| P3 / P4        | NPSH required at 50–60 krpm; pump curve (head vs flow vs speed); design speed (≤ 55 krpm recommended); coupling to the Ø8 mm shaft  | Inlet redlines, speed setpoints, motor interface        |
| P4             | LOX motor isolation concept; chill-complete temperature                                                                             | Motor temperature sensing and heater; S3 hold criterion |
| P1             | Pc port and standoff; wall TC stations; regen-outlet temperature limit; film-ring port; film fraction included in 0.424 kg/s?       | Sensors, redlines, power check                          |
| P2             | Valve lead/lag timing; injector manifold ports; cold-flow rig sensor needs                                                          | Sequencer timing, sensor list                           |
| Deputy CE      | Spark-unit supply voltage and current, trigger input type, ignition-confirm method                                                  | Output driver, PT-I1 / OS-C1                            |
| S1 / S2        | Load-cell mount and range confirmation; pad box and power bay locations behind the barrier; cable routes; control-position distance | Wiring plan, comms design                               |
| S3             | Valve list (type, coil voltage and power, NC/NO), MEOP and relief settings, port locations on the P&ID                              | I/O list, redlines                                      |
| S&O 1          | Go/no-go criteria mapped to sensor tags; battery handling rules; clearances                                                         | Sequencer checks, battery storage                       |
| S&O 2          | Checklist steps and countdown script; incident and change-log format                                                                | Operator procedures                                     |
| Chief Engineer | Electrical interfaces in the interface document; schedule slots for E0 tests                                                        | Integration                                             |

# 14. Bill of materials (indicative)

> **Superseded.** Parts and prices are in [Sensor list Rev A](../../sensors/SENSOR_LIST.md) and §8 of [HEL1-ELEC-002 Rev A](HEL1-ELEC-002_RevA_EN.md).

Prices are shown only where a current listing was found (Nov 2026). Everything else needs a quote; check shipping and import to Azerbaijan for each line.

| **Item**              | **Qty** | **Part / specification**                                                              | **Indicative price**                     |
|-----------------------|---------|---------------------------------------------------------------------------------------|------------------------------------------|
| Pump motor            | 2 + 1   | Lehner 2280, carbon rotor sleeve, 6-lead                                              | €469 + €50 + €10 each (Lehner shop)      |
| Motor controller      | 2 + 1   | VESC 75/300 class (Trampa / Maytech)                                                  | Quote                                    |
| Fallback controller   | 0–2     | Castle Phoenix Edge HVF 160                                                           | \$349.95 (Gator RC)                      |
| LiPo packs            | 4 + 2   | 6S 5000 mAh, genuine ≥ 50 C                                                           | Quote                                    |
| Main contactor        | 2       | TE LEV200, 24 V coil                                                                  | ≈ £121 excl. VAT (12 V-coil version, RS) |
| Fuse + holder         | 2       | 200 A ANL/MEGA                                                                        | Quote                                    |
| Pre-charge parts      | 2       | Relay + 50 Ω 25 W resistor + 2 kΩ 5 W bleed                                           | Quote                                    |
| Loop key              | 2       | Anti-spark pull-to-safe disconnect                                                    | Quote                                    |
| PCU                   | 1 + 1   | Teensy 4.1 + Ethernet magjack kit                                                     | Quote                                    |
| Analog board          | 1       | Custom PCB: 2× ADS131M08, ADS1220, 16× 50 Ω 0.1% shunts, TVS, polyfuses               | Quote                                    |
| TC converters         | 11 + 1  | MAX31856 boards                                                                       | Quote                                    |
| Isolated CAN          | 2       | ISO1050                                                                               | Quote                                    |
| Output drivers        | 16 ch   | 24 V high-side drivers or MOSFET board                                                | Quote                                    |
| Pressure transmitters | 13      | 4–20 mA: 0–10, 0–16, 0–40, 0–70, 0–300 bar; LOX side O2-cleaned                       | Quote                                    |
| Flow                  | 1 + 1   | Fuel turbine meter (DN10–15, 4–20 mA); LOX venturi + ΔP transmitter                   | Quote                                    |
| Thermocouples         | 11 + 1  | K and T, ungrounded, 1.5–3 mm                                                         | Quote                                    |
| Load cell             | 1       | S-type 5 kN, C3, 2 mV/V                                                               | Quote                                    |
| Ignition sensor       | 1       | Photodiode + amplifier                                                                | Quote                                    |
| Network               | 2 + 1   | 100BASE-FX media converters + switch; outdoor multimode 2-core fiber (distance + 20%) | Quote                                    |
| Safety hardware       | 1 set   | Safety relay, latching NC E-stop, key switch, beacon, siren; E-stop cable 2 × 1.5 mm² | Quote                                    |
| Control power         | 1       | 24 V LiFePO4 10–20 Ah; DC-DC 24→12 V and 24→5 V                                       | Quote                                    |
| Enclosures            | 3       | IP65: pad box, power bay, operator box                                                | Quote                                    |
| Cable and connectors  | Lot     | M12 A-coded, AS150U, 6 mm bullets, 8/6 AWG silicone, ferrules                         | Quote                                    |

# 15. Assumptions and references

> **Partly in force.** A8 (Pc nominal 20 bar(a), tanks 3.5–4.0 bar) still holds. A1–A4 belong to the motor and battery sizing that was replaced. A6: the valve list is still owed by S3.

### Assumptions

| **ID** | **Assumption**                                                                              | **Affects**       |
|--------|---------------------------------------------------------------------------------------------|-------------------|
| A1     | Pump efficiency 0.40 (range 0.35–0.45); motor + controller 0.88                             | Power, battery    |
| A2     | Battery sized for 30 s at full power (spin-up + 10 s burn + shutdown + margin)              | Battery           |
| A3     | 12S LiPo: 3.6 V/cell under load, 3.5 V/cell end of run, 3.3 V/cell abort                    | Kv, redlines      |
| A4     | 2-pole motor (ERPM = rpm)                                                                   | Controller choice |
| A5     | Fuel mass flow 0.424 kg/s includes the film-cooling fraction                                | Pump power        |
| A6     | Mains are pneumatic ball valves with 24 V pilot solenoids; small lines use direct solenoids | I/O list          |
| A7     | Control position 50–300 m from the stand                                                    | Comms, E-stop     |
| A8     | Pc nominal 20 bar(a); tank pressure 3.5–4.0 bar                                             | Redlines          |

### References

1.  HELIOS 1 Rev B specs and starting instructions (team document).

2.  Lehner Motoren Technik, operating manual 30-series: 50,000 rpm mechanical limit; ≈12/17/30 kW for 3040/3060/3080 at 50,000 rpm; housing ≤ 100 °C. lehner-motoren.de/doc/man_30_series_de_11_2013.pdf

3.  Lehner Motoren Technik, operating manual small series: 85,000 rpm (10xx/15xx/19xx), 50,000 rpm (22xx); eddy-current warning; star/delta factor 1.73. lehner-motoren.de/doc/man_small_series_de_11_2013.pdf

4.  Lehner shop, motor 2280: ≈800 g, 8 mm shaft, carbon sleeve +30% speed, price. lehner-shop.com/innenlaeufer/serie-22/2280

5.  VESC Project forum, "Problems reaching theoretical max (150k) ERPM on VESC6". vesc-project.com/node/1968

6.  Castle Creations Phoenix Edge HVF 160 listing (Gator RC). gator-rc.com

7.  Texas Instruments, ADS131M08 product page. ti.com/product/ADS131M08

8.  RS Components, TE Kilovac LEV200 contactor, stock no. 781-2620. uk.rs-online.com

9.  Wikipedia, "Rutherford (rocket engine)": electric-pump cycle reference with two 37 kW BLDC motors at about 40,000 rpm. en.wikipedia.org/wiki/Rutherford\_(rocket_engine)

10. Huzel & Huang, Modern Engineering for Design of Liquid-Propellant Rocket Engines; NASA SP-125 (Rev B reading list).

# Appendix A — Calculations

> **Historical.** Calculations for the superseded sizing in §2–§4.

| **Quantity**     | **Formula**                                | **Worked value**                                          |
|------------------|--------------------------------------------|-----------------------------------------------------------|
| Volume flow      | Q = ṁ / ρ                                  | 0.424 / 830 = 0.511 L/s; 0.594 / 1141 = 0.521 L/s         |
| Hydraulic power  | P_hyd = Q · Δp                             | 0.52e-3 × 29e5 = 1,508 W; 0.52e-3 × 24e5 = 1,248 W        |
| Head             | H = Δp / (ρ g)                             | 29e5 / (830 × 9.81) = 356 m; 24e5 / (1141 × 9.81) = 214 m |
| Shaft power      | P_shaft = P_hyd / η_p                      | 1,508 / 0.40 = 3,770 W; 1,248 / 0.40 = 3,120 W            |
| Electrical power | P_el = P_shaft / η_me                      | (3,770 + 3,120) / 0.88 = 7,830 W                          |
| Angular speed    | ω = 2πn / 60                               | 55 krpm → 5,760 rad/s                                     |
| Torque           | τ = P_shaft / ω                            | 3,770 / 5,760 = 0.65 N·m                                  |
| Specific speed   | ωs = ω √Q / (gH)^0.75                      | 5,760 × 0.0228 / 3,494^0.75 = 0.29 (fuel)                 |
| Minimum Kv       | Kv_min = n_max / (0.9 · V_min)             | 60,000 / (0.9 × 42) = 1,587 rpm/V                         |
| Torque constant  | Kt = 60 / (2π · Kv)                        | Kv 1,700 → 0.0056 N·m/A → Iq = 0.65 / 0.0056 = 116 A      |
| Battery current  | I = P / V                                  | 12,000 / 43.2 = 278 A                                     |
| Battery energy   | E = P · t                                  | 12 kW × 30 s = 360 kJ = 100 Wh                            |
| Voltage sag      | ΔV = I · (12 R_cell + R_wire)              | 140 × (0.030 + 0.005) = 4.9 V                             |
| Pre-charge       | τ = R C; 95% at 3τ                         | 50 Ω × 3 mF = 0.15 s → 0.45 s                             |
| Motor heating    | ΔT ≈ P_loss · t / (m c)                    | 428 × 30 / (0.5 × 450) = 57 K                             |
| Data rate        | ch × fs × bytes                            | 16 × 4,000 × 3 = 192 kB/s                                 |
| E-stop loop drop | ΔV = I · R′ · 2L (R′ = 12.1 Ω/km, 1.5 mm²) | 0.1 A × 0.0121 Ω/m × 600 m = 0.73 V                       |
