# HEL1-ELEC-002 Rev A — archived copy

> **Archived first draft, partly replaced (11 Nov 2026).**
> Kept for the record. The original Word file is
> [HEL1-ELEC-002_RevA_EN.docx](HEL1-ELEC-002_RevA_EN.docx); this page is its
> text with a status note under each section. The current revision is
> **[HEL1-ELEC-002 Rev C.4](../HEL1-ELEC-002_RevC4_EN.md)** (11 Dec 2026).
>
> | Sections | Status | Use instead |
> |---|---|---|
> | §0, §1, §5.1–5.2, §6.2–6.6, §8, §9, Appendix A | superseded | [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md), [Sensor list Rev A](../../sensors/SENSOR_LIST.md), [schematic Rev B.4](../../../hardware/wiring/), [OPEN_ITEMS.md](../../OPEN_ITEMS.md) |
> | §4 battery and pre-charge, §5.3–5.5, §6.1, §6.8, §7.1–7.3, §7.5 steps 1–6 | **in force** | — |
> | §2, §3 (pump speed now 26 krpm, motor not chosen), §6.7, §7 | partly in force | see the note under each |
>
> Where the code differs without a team decision: [TRACEABILITY.md,
> Differences from Rev A](../../TRACEABILITY.md#differences-from-rev-a) (D1–D9).

**HELIOS 1 — Electronics**

Sensor set, pump drive, battery, control unit and wiring

|                 |                                                                                                                                 |
|-----------------|---------------------------------------------------------------------------------------------------------------------------------|
| **Document**    | HEL1-ELEC-002 Rev A                                                                                                             |
| **Date**        | 11 November 2026                                                                                                                |
| **Prepared by** | Electronics team (Hacı Aşurov + teammate)                                                                                       |
| **Based on**    | Helios1SensorList.xlsx (39 sensors), helios1diagram.pdf, heliosrpa0.pdf (RPA case Helios1, 8 Nov 2026), Rev B first task        |
| **Replaces**    | §3–5 and §11 of HEL1-ELEC-001 Rev A. The sequencer and abort logic of Rev A stay valid; the pressurant is now He instead of N₂. |
| **Comes with**  | KiCad project HELIOS1_wiring (9 sheets) and its PDF plot                                                                        |

# 0. Summary

> **Superseded.** Replaced by §0 of [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md). Pump speed: the in-house pump runs at **26 krpm**, not ≤ 55 krpm. The three sensor deviations below were accepted and then replaced by [Sensor list Rev A](../../sensors/SENSOR_LIST.md).

This sheet answers the Rev B Electronics first task with the numbers from the three new team files. Every selection below follows from the calculation in §2.

| **Task**                        | **Result**                                                                                                                                                                                 | **§** |
|---------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-------|
| Spec pump motors                | Hydraulic power **2.71 kW** (fuel 1.49 + LOX 1.23). Electrical **7.7 kW** nominal (6.9–8.8 kW), **12 kW** peak. Per motor: up to 3.7 kW shaft, 0.65 N·m at 55 krpm; peak 5.3 kW, 0.92 N·m. | 2     |
| List sensors and ranges         | The 39 team IDs become **46 tagged signals**. Each one has a range, a sensor, an electrical signal, a sample rate and a DAQ channel.                                                       | 5     |
| Size the battery for 12 kW peak | Two independent **12S** strings, each 2× 6S 5000 mAh (≥ 50 C). Peak 139 A per string (28 C), 278 A in total; sag 4.9 V; one run uses 13–23 % of a string.                                  | 4     |
| Motor and controller selection  | **Lehner 2280** with carbon rotor sleeve, ≈1700 rpm/V, Ø8 mm shaft (2 + 1 spare). **VESC 75/300** over isolated CAN (2 + 1 spare).                                                         | 3     |
| Wiring plan                     | KiCad project **HELIOS1_wiring**: 9 sheets, 110 units, 251 nets. The netlist KiCad extracts from the drawing matches the channel map with 0 mismatches.                                    | 7     |
| Main control unit               | **Teensy 4.1** PCU + analog board with five 8-channel 24-bit ADCs and six PT100 converters; 16 outputs and 10 + 3 inputs; a hard-wired safety chain that needs no software.                | 6     |

<table>
<colgroup>
<col style="width: 100%" />
</colgroup>
<tbody>
<tr class="odd">
<td><p><strong>What changed since HEL1-ELEC-001 Rev A</strong></p>
<ul>
<li><p><strong>Sensor list:</strong> 28 → 39 IDs. New: He bottle, tank levels, the regen-jacket set, a second chamber pressure, three accelerometers, igniter current, battery and controller temperatures.</p></li>
<li><p><strong>Fast channels:</strong> the list asks for 5–20 kHz on six signals and 100 Hz on thermocouples. The analog board grows from 2 to 5 ADCs, and thermocouples go straight to an ADC.</p></li>
<li><p><strong>Pressurant:</strong> He at about 300 bar instead of N₂, so PT-01 is a 0–400 bar transmitter.</p></li>
<li><p><strong>Hard-wired switches:</strong> ES1, SW1, SW2 and SW3 from the diagram each drive their own relay and their own 24 V supply group.</p></li>
<li><p><strong>Kept:</strong> two independent 12S channels. The diagram shows one battery (12–14S) and one K1; §4.2 records why we keep two.</p></li>
<li><p><strong>Naming:</strong> channel 1 = PU1 (LOX pump), channel 2 = PU2 (fuel pump). Every sensor tag carries the team ID.</p></li>
</ul></td>
</tr>
</tbody>
</table>

<table>
<colgroup>
<col style="width: 100%" />
</colgroup>
<tbody>
<tr class="odd">
<td><p><strong>Three decisions the team has to make</strong></p>
<ul>
<li><p><strong>Pump speed.</strong> The motor is mechanically limited to 50 krpm, about 65 krpm with the carbon sleeve. We ask P3/P4 to design the pumps for <strong>≤ 55 krpm</strong> so that the 62 krpm overspeed abort stays below the motor limit.</p></li>
<li><p><strong>Buy one set first.</strong> One motor, one VESC and two packs, then a spin test to 60 krpm (60 000 ERPM). Order the rest only after it passes.</p></li>
<li><p><strong>Accept three deviations from the sensor list</strong> (§5.3): PT-29 as a 4–20 mA transmitter at 4 kSPS, PT100 channels at 50 Hz, and a 0–30 bar(a) range for the fast PT-28.</p></li>
</ul></td>
</tr>
</tbody>
</table>

# 1. Inputs

> **Historical.** The sources of today's numbers are listed in §1 of [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md).

| **Source**             | **What we took from it**                                                                                                                                                                       |
|------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| heliosrpa0.pdf (RPA)   | Chamber pressure 2.0 MPa, O/F 1.4, 90 % ethanol + LOX. Mass flow 1.021 kg/s: oxidizer **0.5954 kg/s**, fuel **0.4253 kg/s**. Delivered sea-level thrust 2.20 kN. Chamber temperature 3131 K.   |
| Helios1SensorList.xlsx | 39 sensors with expected values, suggested ranges, sample rates and roles. Tank pressure 3.5–4 bar, pump inlet 3.5 bar, pump outlet 32 bar (fuel) and 27 bar (LOX), 0.52 L/s per side.         |
| helios1diagram.pdf     | He bottle → V1 → R1 → two tanks. Valves V1–V16, pumps PU1/PU2, flow meters FM1/FM2. Control box: ES1 Stop, SW1 Arm, SW2 Valves, SW3 Igniter, K1 contactor, battery 12–14S. Engine on a gimbal. |
| HEL1-ELEC-001 Rev A    | Motor, controller and battery choices, the pre-charge circuit, the abort philosophy and the wiring conventions.                                                                                |

# 2. Pump power and motor specification

> **Partly in force.** The hydraulic power holds while the outlet pressures stay at about 27 bar (LOX) and 32 bar (fuel). The speed and the motor figures (55 krpm, Lehner) do not: the pump is built in-house at 26 krpm ([Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §0.4, [OPEN_ITEMS.md](../../OPEN_ITEMS.md) items 2 and 4).

## 2.1 Power chain

| **Quantity**      | **PU1, LOX**        | **PU2, fuel**       | **Total**   | **Basis**                      |
|-------------------|---------------------|---------------------|-------------|--------------------------------|
| Mass flow         | 0.595 kg/s          | 0.425 kg/s          | 1.021 kg/s  | RPA                            |
| Density           | 1141 kg/m³          | 815 kg/m³           | —           | LOX at 90 K; 90 % ethanol      |
| Volume flow       | 0.52 L/s            | 0.52 L/s            | —           | Q = ṁ / ρ                      |
| Pressure rise     | 27 − 3.5 = 23.5 bar | 32 − 3.5 = 28.5 bar | —           | Sensor list                    |
| Hydraulic power   | 1.23 kW             | 1.49 kW             | **2.71 kW** | P = Q · Δp                     |
| Shaft power       | 3.07 kW             | 3.72 kW             | 6.78 kW     | Pump efficiency 40 % (assumed) |
| Electrical power  | 3.48 kW             | 4.23 kW             | **7.71 kW** | Motor + controller 88 %        |
| Band              | —                   | —                   | 6.9–8.8 kW  | Pump efficiency 45–35 %        |
| Peak              | 6.0 kW              | 6.0 kW              | **12 kW**   | Rev B                          |
| Torque at 55 krpm | 0.53 N·m            | 0.65 N·m            | —           | T = P / ω                      |
| Peak torque       | 0.92 N·m            | 0.92 N·m            | —           | 5.3 kW at the shaft            |
| Heat              | —                   | —                   | ≈ 5.0 kW    | Mostly in the pumps            |

- Rev B quotes about 2.75 kW hydraulic. We get 2.71 kW because the sensor list sets the pump inlet at 3.5 bar. The difference is under 2 %.

- All electrical figures are battery-side power, with both efficiencies included. Overall efficiency is about 35 %.

- The pump efficiency is the largest unknown. When P3/P4 have a pump curve, only this one number changes and the table rescales.

## 2.2 Motor specification

| **Parameter**        | **Requirement**                                                          | **Why**                                                                                                      |
|----------------------|--------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------|
| Shaft power          | 3.7 kW for 30 s; 5.3 kW for a few seconds                                | Fuel pump is the larger load; 6 kW electrical peak per channel                                               |
| Speed                | 50–60 krpm; design point ≤ 55 krpm; abort at 62 krpm                     | Rev B pump speed; motor limit ≈65 krpm with sleeve                                                           |
| Torque               | 0.65 N·m nominal, 0.92 N·m peak                                          | §2.1                                                                                                         |
| Speed constant       | ≈1700 rpm/V on 12S                                                       | No-load 68–70 krpm at 42–43 V. 55 krpm needs ≥ 1530 rpm/V with a 10 % load margin, 60 krpm needs 1671 rpm/V. |
| Phase current        | 95–115 A nominal, 163 A peak                                             | Kt = 60 / (2π · 1700) = 5.6 mN·m/A                                                                           |
| Electrical frequency | 917 Hz at 55 krpm, 1 kHz at 60 krpm (2-pole rotor)                       | 60 000 ERPM for the controller                                                                               |
| Shaft and mounting   | Ø8 mm, identical on both pumps; front-face screws ≤ 3 mm deep            | Shared pump rule; Lehner manual                                                                              |
| Cooling              | Aluminium mounting plate and forced air; runs ≤ 30 s; NTC on the housing | About 12 % of the input becomes heat in motor and controller                                                 |
| LOX pump motor       | Kept dry and above 0 °C; no LOX contact                                  | Isolation concept owed by P4                                                                                 |

# 3. Motor and controller selection

> **Partly in force.** Lehner 2280: not chosen; the motor is the pump team's choice. VESC: still the speed controller the PCU drives over CAN1; its ids, pole pairs and the set-point clamp are settings (`vesc.*`, `pump.*` in [the settings file](../../../config/helios1-limits.txt)). The starting settings below (63 000 ERPM) were for 55 krpm.

## 3.1 Motor: Lehner 2280 with carbon rotor sleeve

| **Item**                            | **Value**                                                                 | **Source**          |
|-------------------------------------|---------------------------------------------------------------------------|---------------------|
| Mechanical speed limit, series 22xx | 50 000 rpm                                                                | Lehner manual \[2\] |
| With carbon sleeve                  | Up to 30 % more (≈65 000 rpm); includes fine balancing                    | Lehner shop \[1\]   |
| Shaft                               | Ø8 mm                                                                     | \[1\]               |
| Weight                              | ≈ 800 g                                                                   | \[1\]               |
| Winding                             | Chosen for ≈1700 rpm/V with Lehner’s rpm table; 3 to 40 turns are offered | \[1\]               |
| Price                               | From €469 + €50 carbon sleeve (incl. 19 % VAT); 6 leads +€10              | \[1\], Nov 2026     |
| Quantity                            | 2 + 1 spare                                                               | —                   |

- **Why this motor:** it is a 2-pole high-speed inrunner in the right power class, the sleeve lifts the speed limit above the Rev B pump speed, and the Ø8 mm shaft is the same for both pumps.

- **Still to confirm with Lehner:** the winding number for ≈1700 rpm/V and the allowed power at 55 krpm. The manual says the usable power depends mainly on speed and cooling and gives no fixed figure.

## 3.2 Controller: VESC 75/300

| **Need**      | **VESC 75/300**                                                              | **Margin**                                          |
|---------------|------------------------------------------------------------------------------|-----------------------------------------------------|
| Voltage       | 75 V class, listed for up to 16S \[11\]                                      | 12S is 50.4 V full                                  |
| Phase current | 300 A class \[11\]                                                           | 163 A peak needed                                   |
| Speed         | VESC-based 75 V controllers are specified to 150 000 ERPM \[12\]             | 60 000 ERPM needed; must be proven in the spin test |
| Control       | Closed-loop speed control (FOC), setpoint over CAN                           | The PCU commands rpm and reads it back              |
| Telemetry     | ERPM, motor and battery current, input voltage, MOSFET and motor temperature | Feeds ST-12/19, TT-38/39 and the abort logic        |

- **Starting settings:** switching frequency 30 kHz; maximum ERPM 63 000; battery current limit 150 A; motor current limit 200 A; MOSFET limit 80 °C, motor limit 90 °C; CAN 500 kbit/s, status at 200 Hz; command timeout 100 ms.

- **Mounting:** on an aluminium plate with forced air, within 0.3 m of the contactor. The motor NTC goes to the VESC temperature input.

- **Fallback** (from Rev A): Castle Phoenix Edge HVF 160. It takes only a PWM command and gives less telemetry.

# 4. Battery sizing for the 12 kW peak

> **In force.** Not revised yet ([Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §0.4). §4.3 pre-charge is what the PCU runs (R-03 in [TRACEABILITY.md](../../TRACEABILITY.md)). The 150 A current limit of §6.7 is now 300 A, with 300 ms allowed in START ([OPEN_ITEMS.md](../../OPEN_ITEMS.md) item 10).

## 4.1 Motor batteries

| **Quantity**       | **Value**                                                                           | **Note**                                                      |
|--------------------|-------------------------------------------------------------------------------------|---------------------------------------------------------------|
| Architecture       | Two independent strings: channel 1 → PU1 (LOX), channel 2 → PU2 (fuel)              | §4.2                                                          |
| String             | 2 × 6S 5000 mAh LiPo in series = 12S, 5 Ah, 222 Wh                                  | 4 packs + 2 spare                                             |
| Voltage            | 50.4 V full · 44.4 V nominal · 43.2 V under load · 42.0 V end of run · 39.6 V abort | 4.20 / 3.70 / 3.60 / 3.50 / 3.30 V per cell                   |
| Nominal current    | 81 A (PU1), 98 A (PU2)                                                              | Power ÷ 43.2 V                                                |
| Peak current       | **139 A per string**, 278 A in total                                                | 12 kW ÷ 43.2 V                                                |
| C-rate             | 16–20 C nominal, 28 C peak                                                          | Buy genuine ≥ 50 C packs; log cell resistance (target ≤ 3 mΩ) |
| Voltage sag        | 2.8–3.4 V nominal, 4.9 V at peak                                                    | 12 × 2.5 mΩ + 5 mΩ wiring = 35 mΩ                             |
| Energy per run     | 29–35 Wh nominal, 50 Wh at peak, per string                                         | 30 s powered: spin-up + 10 s burn + margin                    |
| Depth of discharge | 13–23 %                                                                             | Recharge after every hot fire                                 |

**The pack is sized by current, not by energy.** One run at full 12 kW takes about 100 Wh out of 444 Wh. What the packs must do is deliver 139 A each without sagging below the 39.6 V abort line.

## 4.2 Why two 12S channels and not one 12–14S battery

- **Half the current in every part:** 139 A instead of 278 A through each fuse, contactor and connector. 200 A fuses and AS150U connectors are standard parts at this level.

- **Independence:** a weak pack or a fault in one channel does not brown out the other pump, and each pump can be spin-tested alone.

- **12S, not 14S:** 6S packs with a high C rating are the most common. 14S needs 7S packs and another winding, and saves only 14 % of the current.

- **On the diagram:** K1 becomes K1 and K2, and sensor 36 becomes two current and two voltage channels. ES1 and SW1 act on both channels at once.

## 4.3 Protection and switching, per channel

| **Part**             | **Specification**                                    | **Numbers**                                                  |
|----------------------|------------------------------------------------------|--------------------------------------------------------------|
| Fuse FU1, FU2        | 200 A ANL or MEGA, at the battery positive           | Above the 139 A peak; protects the wiring in a short circuit |
| Loop key LK1, LK2    | Pull-to-safe disconnect, anti-spark                  | Physical lock-out while people are at the stand              |
| Contactor K1, K2     | TE LEV200, 500 A, 900 V DC, 24 V coil \[3\]          | Coil 40 Ω \[14\]: 0.6 A, 14.4 W                              |
| Pre-charge KP + RP   | 24 V relay + 50 Ω 25 W wirewound                     | τ = 0.15 s for ≈3 mF; 95 % in 0.45 s; 1.0 A peak; 3.8 J      |
| Bleed RB             | 2 kΩ 5 W across the VESC input                       | 1.3 W at 50 V; τ ≈ 6 s                                       |
| Battery leads W1, W2 | 6 AWG (13.3 mm²) silicone; contactor to VESC ≤ 0.3 m | 0.18 V/m at 139 A; +16 K after 30 s                          |
| Phase leads W3, W4   | 3 × 8 AWG (8.4 mm²) silicone, twisted, ≤ 0.5 m       | +41 K after 30 s at 139 A (worst case, no cooling)           |

**Pre-charge sequence (PCU):** KP on → wait until the VESC bus reaches 95 % of the pack voltage, at most 2 s → K on → 100 ms → KP off. If the bus is below 90 % after 2 s, the PCU reports a fault and K stays open.

## 4.4 Control battery (24 V)

| **Load**                                      | **Power**   | **Basis**                         |
|-----------------------------------------------|-------------|-----------------------------------|
| 8 valves                                      | 120 W       | 15 W per coil assumed; owed by S3 |
| Contactor coils K1, K2                        | 29 W        | 2 × 14.4 W                        |
| Igniter spark unit                            | 30 W        | Assumed; owed by the Deputy CE    |
| 18 current loops                              | 12 W        | 22 × 22 mA × 24 V (with spares)   |
| Beacon and siren                              | 15 W        | —                                 |
| PCU, boards, fiber converter, relays, sensors | 26 W        | —                                 |
| **Worst case, everything on**                 | **≈ 231 W** | ≈ 10 A at 24 V                    |
| Idle (no valves, no coils)                    | ≈ 34 W      | 7.6 h from 256 Wh                 |

**Choice:** one 24 V LiFePO₄ battery (8S, 25.6 V, 10 Ah, 256 Wh), separate from the motor packs. Motor current can then never pull the supply of the PCU, the sensors or the valves down.

# 5. Sensor set

## 5.1 How to read the table

- **Tag** = type + team ID. PT pressure, TT temperature, LT level, FT flow, ST speed, VT vibration, WT thrust, IT current, ET voltage. The number is the ID in Helios1SensorList.xlsx and on the diagram.

- **Suffix -1 / -2** = a redundant unit (PT-04, PT-07) or power channel 1 / 2 (IT-36, ET-36).

- **DAQ** = where the wire lands. S1.4 is channel 4 of AFE-S1; F = AFE-F (fast); T = AFE-T (thermocouples); R = RTD-6; HS = pulse input; A0–A3 = PCU analog pins; CAN = VESC telemetry.

- **O₂** marks instruments that touch LOX: oxygen-cleaned, with compatible seals, on a warm standoff tube.

## 5.2 The 46 signals

> **Superseded.** Replaced by the 78-channel table of [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §5.2 and [Sensor list Rev A](../../sensors/SENSOR_LIST.md).

| **ID** | **Tag**   | **Measurement**                     | **Expected**          | **Range**    | **Sensor**                                                                   | **Signal**      | **Rate**      | **DAQ**  | **Role**        |
|--------|-----------|-------------------------------------|-----------------------|--------------|------------------------------------------------------------------------------|-----------------|---------------|----------|-----------------|
| 1      | PT-01     | He bottle pressure                  | ≈300 bar              | 0–400 bar    | Sealed-gauge transmitter                                                     | 4–20 mA         | 4 kSPS        | S1.0     | Monitor         |
| 2      | TT-02     | He bottle gas temperature           | ambient               | −20…+80 °C   | PT100 class A, strap-on, 4-wire                                              | PT100           | 50 Hz         | R.0      | Monitor         |
| 3      | PT-03     | Regulator outlet pressure           | 3.5–4 bar             | 0–10 bar     | Gauge transmitter                                                            | 4–20 mA         | 4 kSPS        | S1.1     | Control / abort |
| 4      | PT-04-1   | LOX tank pressure (primary)         | 3.5–4 bar             | 0–10 bar     | Gauge transmitter on warm standoff · **O₂**                                  | 4–20 mA         | 4 kSPS        | S1.2     | Abort           |
| 4      | PT-04-2   | LOX tank pressure (redundant)       | 3.5–4 bar             | 0–10 bar     | Same type, separate port and ADC · **O₂**                                    | 4–20 mA         | 4 kSPS        | S2.0     | Abort           |
| 5      | TT-05     | LOX tank temperature                | ≈ −183 °C             | −200…+30 °C  | Cryogenic PT100 probe, 3 mm sheath, 4-wire · **O₂**                          | PT100           | 50 Hz         | R.1      | Monitor         |
| 6      | LT-06     | LOX tank level                      | 0–6.6 L               | 0–100 %      | Coaxial capacitive probe + transmitter · **O₂**                              | 4–20 mA         | 4 kSPS        | S3.0     | Monitor         |
| 7      | PT-07-1   | Fuel tank pressure (primary)        | 3.5–4 bar             | 0–10 bar     | Gauge transmitter                                                            | 4–20 mA         | 4 kSPS        | S1.3     | Abort           |
| 7      | PT-07-2   | Fuel tank pressure (redundant)      | 3.5–4 bar             | 0–10 bar     | Same type, separate port and ADC                                             | 4–20 mA         | 4 kSPS        | S2.1     | Abort           |
| 8      | TT-08     | Fuel tank temperature               | ambient               | −10…+60 °C   | PT100 class A probe, 4-wire                                                  | PT100           | 50 Hz         | R.2      | Monitor         |
| 9      | LT-09     | Fuel tank level                     | 0–6.6 L               | 0–100 %      | Capacitive probe (insulated rod) + transmitter                               | 4–20 mA         | 4 kSPS        | S3.1     | Monitor         |
| 10     | TT-10     | LOX pump inlet temperature          | ≈ −183 °C             | −200…+30 °C  | Cryogenic PT100, 1.5–3 mm sheath, 4-wire · **O₂**                            | PT100           | 50 Hz         | R.3      | Abort           |
| 11     | PT-11     | LOX pump inlet pressure             | 3.5 bar               | 0–10 bar(a)  | Absolute transmitter on warm standoff · **O₂**                               | 4–20 mA         | 4 kSPS        | S1.4     | Abort           |
| 12     | ST-12     | LOX pump speed                      | 50–60 krpm            | 0–70 krpm    | VESC telemetry + Hall/optical pickup, 1 pulse/rev                            | Pulse 5 V       | 1 / rev + CAN | HS0      | Control / abort |
| 12     | VT-12     | LOX pump vibration                  | TBD                   | ±100 g       | MEMS accelerometer (ADXL1001 class) on the motor-side bearing housing        | 0–5 V           | 32 kSPS       | F.2      | Control / abort |
| 13     | PT-13     | LOX pump outlet pressure            | ≈27 bar               | 0–60 bar     | Gauge transmitter on warm standoff · **O₂**                                  | 4–20 mA         | 4 kSPS        | S1.5     | Control / abort |
| 14     | FT-14     | LOX flow (FM1)                      | 0.52 L/s (0.595 kg/s) | 0–1.0 L/s    | Venturi + ΔP transmitter (ΔP ≈ 0.8 bar at nominal, range 0–1.6 bar) · **O₂** | 4–20 mA         | 4 kSPS        | S2.6     | Control         |
| 15     | PT-15     | LOX injector inlet pressure         | ≈25 bar               | 0–40 bar     | Gauge transmitter on warm standoff · **O₂**                                  | 4–20 mA         | 4 kSPS        | S2.2     | Monitor         |
| 16     | TT-16     | LOX injector inlet temperature      | −170…−183 °C          | −200…+30 °C  | Cryogenic PT100, 1.5–3 mm sheath, 4-wire · **O₂**                            | PT100           | 50 Hz         | R.4      | Monitor         |
| 17     | TT-17     | Fuel pump inlet temperature         | ambient               | −10…+60 °C   | PT100 class A probe, 4-wire                                                  | PT100           | 50 Hz         | R.5      | Monitor         |
| 18     | PT-18     | Fuel pump inlet pressure            | 3.5 bar               | 0–10 bar(a)  | Absolute transmitter                                                         | 4–20 mA         | 4 kSPS        | S1.6     | Abort           |
| 19     | ST-19     | Fuel pump speed                     | 50–60 krpm            | 0–70 krpm    | VESC telemetry + Hall/optical pickup, 1 pulse/rev                            | Pulse 5 V       | 1 / rev + CAN | HS1      | Control / abort |
| 19     | VT-19     | Fuel pump vibration                 | TBD                   | ±100 g       | MEMS accelerometer (ADXL1001 class) on the bearing housing                   | 0–5 V           | 32 kSPS       | F.3      | Control / abort |
| 20     | PT-20     | Fuel pump outlet pressure           | ≈32 bar               | 0–60 bar     | Gauge transmitter                                                            | 4–20 mA         | 4 kSPS        | S1.7     | Control / abort |
| 21     | FT-21     | Fuel flow (FM2)                     | 0.52 L/s (0.425 kg/s) | 0–1.0 L/s    | Turbine meter DN10–15, pulse output                                          | Pulse 24 V      | 1 / pulse     | HS2      | Control         |
| 22     | PT-22     | Jacket inlet pressure               | ≈30 bar               | 0–60 bar     | Gauge transmitter                                                            | 4–20 mA         | 4 kSPS        | S2.3     | Monitor         |
| 23     | TT-23     | Jacket inlet temperature            | ambient               | −10…+80 °C   | Type K, 1.5 mm, ungrounded                                                   | TC K            | 1 kSPS        | T.0      | Monitor         |
| 24     | TT-24     | Jacket mid temperature              | TBD (thermal model)   | 0…+250 °C    | Type K, 1.5 mm, ungrounded                                                   | TC K            | 1 kSPS        | T.1      | Monitor         |
| 25     | PT-25     | Jacket outlet pressure              | ≈25 bar               | 0–40 bar     | Gauge transmitter, standoff (hot ethanol)                                    | 4–20 mA         | 4 kSPS        | S2.4     | Monitor         |
| 26     | TT-26     | Jacket outlet temperature           | TBD, below saturation | 0…+300 °C    | Type K, 1.5 mm, ungrounded, in the flow                                      | TC K            | 1 kSPS        | T.2      | Abort           |
| 27     | PT-27     | Fuel injector manifold pressure     | ≈25 bar               | 0–40 bar     | Gauge transmitter, standoff                                                  | 4–20 mA         | 4 kSPS        | S2.5     | Monitor         |
| 28     | PT-28     | Chamber pressure 1 (fast)           | 20 bar (floor 18.2)   | 0–30 bar(a)  | Fast piezoresistive, ≥ 20 kHz (Keller M5 HB class), recessed port            | 0–10 V          | 32 kSPS       | F.0      | Control / abort |
| 29     | PT-29     | Chamber pressure 2 (redundant)      | 20 bar                | 0–40 bar     | Industrial transmitter, \< 4 ms, on a standoff tube                          | 4–20 mA         | 4 kSPS        | S2.7     | Control / abort |
| 30     | TT-30     | Hot-wall temperature, chamber       | TBD (thermal model)   | 0…+900 °C    | Type K, 1.0 mm, ungrounded, in the wall                                      | TC K            | 1 kSPS        | T.3      | Monitor         |
| 31     | TT-31     | Hot-wall temperature, throat        | TBD (thermal model)   | 0…+900 °C    | Type K, 1.0 mm, ungrounded, in the wall                                      | TC K            | 1 kSPS        | T.4      | Abort           |
| 32     | TT-32     | Hot-wall temperature, nozzle        | TBD (thermal model)   | 0…+900 °C    | Type K, 1.0 mm, ungrounded, in the wall                                      | TC K            | 1 kSPS        | T.5      | Monitor         |
| 33     | VT-33     | Injector head acceleration          | TBD                   | ±500 g       | MEMS accelerometer, 24 kHz (ADXL1004 class) on an isolating stud             | 0–5 V           | 32 kSPS       | F.1      | Abort           |
| 34     | WT-34     | Thrust                              | 2.2 kN                | 0–5 kN       | S-type load cell, 2 mV/V, 6-wire                                             | mV bridge       | 4 kSPS        | S3.6     | Monitor         |
| 35     | IT-35     | Igniter current                     | TBD (DC)              | 0–20 A (TBD) | Hall sensor on the spark-unit supply lead                                    | 0–5 V           | 32 kSPS       | F.4      | Control         |
| 36     | IT-36-1   | Battery 1 current (PU1)             | 81 A, peak 139 A      | 0–300 A      | Open-loop Hall sensor (LEM HASS 300-S class)                                 | 2.5 V ± 0.625 V | 4 kSPS        | S3.2     | Control / abort |
| 36     | IT-36-2   | Battery 2 current (PU2)             | 98 A, peak 139 A      | 0–300 A      | Open-loop Hall sensor (LEM HASS 300-S class)                                 | 2.5 V ± 0.625 V | 4 kSPS        | S3.3     | Control / abort |
| 36     | ET-36-1   | Battery 1 voltage (PU1)             | 42–50 V               | 0–60 V       | Divider + isolation amplifier                                                | 0–2 V           | 4 kSPS        | S3.4     | Control / abort |
| 36     | ET-36-2   | Battery 2 voltage (PU2)             | 42–50 V               | 0–60 V       | Divider + isolation amplifier                                                | 0–2 V           | 4 kSPS        | S3.5     | Control / abort |
| 37     | TT-37-1…4 | Battery pack temperature (4 packs)  | ambient               | 0…+80 °C     | NTC 10 kΩ taped to each pack                                                 | NTC             | 10 Hz         | A0–A3    | Abort           |
| 38     | TT-38     | LOX controller (ESC 1) temperature  | TBD                   | 0…+120 °C    | VESC internal MOSFET sensor                                                  | CAN             | CAN           | CAN id 1 | Abort           |
| 39     | TT-39     | Fuel controller (ESC 2) temperature | TBD                   | 0…+120 °C    | VESC internal MOSFET sensor                                                  | CAN             | CAN           | CAN id 2 | Abort           |

## 5.3 Where we deviate from the team list

> **In force.** §5.3–5.5 stay except where [Sensor list Rev A](../../sensors/SENSOR_LIST.md) names a different part ([Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §0.4).

| **Item**            | **Team list**                | **This design**                                      | **Why**                                                                                                                                           |
|---------------------|------------------------------|------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------|
| PT-01               | 0–350 bar                    | 0–400 bar                                            | Next standard transmitter range                                                                                                                   |
| PT-13, PT-20, PT-22 | 0–50 bar                     | 0–60 bar                                             | Next standard range; 32 bar is 53 % of scale                                                                                                      |
| PT-28               | 0–40 bar, 10 kHz             | 0–30 bar(a), 32 kSPS                                 | Fast sensors of this class stop at 30 bar(a) with 90 bar proof \[9\]. If a Pc redline above 28 bar is needed, another fast sensor must be chosen. |
| PT-29               | Flush piezoresistive, 10 kHz | 4–20 mA transmitter, \< 4 ms, 4 kSPS, on another ADC | A different sensor type on a different ADC cannot fail the same way as PT-28; a broken wire is detected; lower cost                               |
| TT-10, TT-16        | 100 Hz                       | 50 Hz                                                | Converter limit. A sheathed probe needs 0.3–1 s to respond, so 50 Hz loses nothing.                                                               |
| VT-33               | ±200 g                       | ±500 g sensor, 24 kHz                                | The 24 kHz MEMS part of this family has a ±500 g range \[5\]                                                                                      |
| 12, 19              | One row: speed and vibration | ST (speed) + VT (accelerometer)                      | Two different sensors and two different inputs                                                                                                    |
| 36                  | One battery, 0–300 A         | Per channel: IT-36-1/-2 and ET-36-1/-2               | Two independent strings (§4.2)                                                                                                                    |
| 37                  | One NTC                      | One NTC per pack (4)                                 | A single hot pack must be seen                                                                                                                    |
| 38, 39              | NTC thermistor               | VESC internal sensor over CAN                        | Already measured at the MOSFETs                                                                                                                   |
| 4, 7                | Second unit suggested        | PT-04-2 and PT-07-2 added                            | As the list notes; each pair sits on two ADCs                                                                                                     |

## 5.4 What to buy, by type

| **Type**              | **Specification**                                        | **Qty**  | **For**                       |
|-----------------------|----------------------------------------------------------|----------|-------------------------------|
| Pressure transmitter  | 0–10 bar gauge, 4–20 mA, M12                             | 5 (2 O₂) | PT-03, PT-04-1/-2, PT-07-1/-2 |
|                       | 0–10 bar absolute                                        | 2 (1 O₂) | PT-11, PT-18                  |
|                       | 0–40 bar                                                 | 4 (1 O₂) | PT-15, PT-25, PT-27, PT-29    |
|                       | 0–60 bar                                                 | 3 (1 O₂) | PT-13, PT-20, PT-22           |
|                       | 0–400 bar                                                | 1        | PT-01                         |
| Differential pressure | 0–1.6 bar ΔP, 4–20 mA, matched to the venturi            | 1 (O₂)   | FT-14                         |
| Fast pressure sensor  | 0–30 bar(a), ≥ 20 kHz, 0–10 V (Keller M5 HB class \[9\]) | 1        | PT-28                         |
| Level transmitter     | Capacitive, 4–20 mA; one cryogenic                       | 2 (1 O₂) | LT-06, LT-09                  |
| PT100                 | Class A, 4-wire; three cryogenic probes                  | 6 (3 O₂) | TT-02, 05, 08, 10, 16, 17     |
| Thermocouple type K   | Ungrounded; 3 × 1.5 mm, 3 × 1.0 mm                       | 6        | TT-23, 24, 26, 30, 31, 32     |
| Accelerometer         | MEMS, analog out: 1 × ±500 g 24 kHz, 2 × ±100 g          | 3        | VT-33, VT-12, VT-19           |
| Load cell             | S-type 5 kN, 2 mV/V                                      | 1        | WT-34                         |
| Hall current sensor   | 300 A (LEM HASS 300-S class \[7\]); 1 × 20 A             | 2 + 1    | IT-36-1/-2, IT-35             |
| Isolation amplifier   | With a 60 V divider                                      | 2        | ET-36-1/-2                    |
| NTC 10 kΩ             | Pack surface; motor housing                              | 4 + 2    | TT-37-1…4, motors             |
| Speed pickup          | Hall or optical, 1 pulse per revolution                  | 2        | ST-12, ST-19                  |
| Turbine flow meter    | DN10–15, 0.1–1.0 L/s, pulse output                       | 1        | FT-21                         |
| Limit switch          | On the two main valves, open and closed                  | 4        | ZSO/ZSC-10, ZSO/ZSC-15        |

## 5.5 Installation notes

- **4–20 mA:** below 3.6 mA the channel is flagged as a broken wire, above 21 mA as a short. The loop is immune to motor noise and to the cable length.

- **LOX side:** transmitters sit on a warm standoff tube so the sensor body stays within its temperature limit. Cryogenic temperatures are measured with PT100, which is about 26 Ω at −183 °C.

- **PT-28:** the sensor head survives 180 °C, the gas is at 3100 K, so it needs a short recessed port. A 20 mm port resonates at roughly 4–6 kHz, which caps the useful bandwidth. P1 owes the port geometry.

- **Accelerometers:** the MEMS parts work down to −40 °C. VT-33 and VT-12 are close to LOX and go on a thermally isolating stud.

- **Thermocouples:** ungrounded junctions, type KX extension wire all the way to the board, cold junction measured at the terminal block.

- **Calibration:** every loop is checked with a 4–20 mA simulator at 4, 12 and 20 mA; the load cell with known weights; the LOX venturi with water.

# 6. Main control unit

One unit commands everything: the pad control unit (PCU). It reads all sensors, runs the sequence, checks the abort limits 1000 times a second, drives the valves, the igniter and the pump speed, and logs every sample.

![Figure 1 — Control architecture. Red: hard-wired safety path that works without software.](img/elec002_fig1.png)

*Figure 1 — Control architecture. Red: hard-wired safety path that works without software.*

## 6.1 Why a Teensy 4.1

> **In force.** **Differs without a decision:** this section counts on logging every sample (1.1 MB/s); the SD log holds 1 kHz values ([D9](../../TRACEABILITY.md#differences-from-rev-a)).

- **Enough speed:** a 600 MHz Cortex-M7 runs the 1 kHz abort loop with a fixed timing, with no operating system in the way \[6\].

- **The right ports on one board:** three CAN buses, Ethernet, an SD slot on SDIO and several SPI ports \[6\].

- **Data rate fits:** 8 × 32 kSPS + 24 × 4 kSPS + 8 × 1 kSPS = 360 000 samples/s, about 1.1 MB/s, or 65 MB for a 60 s record.

- **Known to the team:** it is programmed like an Arduino, which matches the microcontrollers we already use.

## 6.2 Channel budget

> **Superseded.** §6.2–6.6 are replaced by [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §6.2–6.6 (AD7606 fast ADC, five ADS131M08, the final pin map, A20/A21 boards, watchdog 57–69 ms).

| **Block**     | **Device**          | **Rate**  | **Used** | **Signals**                                                |
|---------------|---------------------|-----------|----------|------------------------------------------------------------|
| AFE-F (A10)   | ADS131M08 \[4\]     | 32 kSPS   | 5 / 8    | PT-28, VT-33, VT-12, VT-19, IT-35                          |
| AFE-S1 (A11)  | ADS131M08           | 4 kSPS    | 8 / 8    | 8 pressure loops                                           |
| AFE-S2 (A12)  | ADS131M08           | 4 kSPS    | 8 / 8    | 6 pressure loops, FT-14, PT-29                             |
| AFE-S3 (A13)  | ADS131M08           | 4 kSPS    | 7 / 8    | LT-06, LT-09, IT-36-1/-2, ET-36-1/-2, WT-34                |
| AFE-T (A14)   | ADS131M08           | 1 kSPS    | 6 / 8    | 6 type K thermocouples                                     |
| RTD-6 (A15)   | 6 × MAX31865 \[8\]  | 50 Hz     | 6 / 6    | 6 PT100                                                    |
| Pulse inputs  | Teensy              | per pulse | 3 / 3    | ST-12, ST-19, FT-21                                        |
| PCU analog    | Teensy ADC          | 10 Hz     | 4        | TT-37-1…4                                                  |
| CAN           | 2 × VESC            | 200 Hz    | —        | Speed, currents, voltage, TT-38, TT-39, motor temperatures |
| Outputs (A20) | 16 × 24 V high-side | —         | 15 / 16  | §6.4                                                       |
| Inputs (A21)  | 24 V, I²C           | —         | 10 / 16  | §6.5                                                       |

- **Each ADC channel is one sensor.** All eight channels of an ADS131M08 are sampled at the same instant, so pressures can be compared sample by sample.

- **Input stages:** current loops end in a 50 Ω 0.1 % shunt (0.2–1.0 V); thermocouples use gain 16; the load cell uses gain 64 with 5 V excitation; 0–10 V and 0–5 V sensors pass a divider.

- **Spare:** 3 fast, 1 slow and 2 thermocouple channels, 1 output and 6 inputs.

## 6.3 Pin map of the PCU

| **Teensy pin**        | **Function**           | **Goes to**                                           |
|-----------------------|------------------------|-------------------------------------------------------|
| 11 / 12 / 13          | SPI0 MOSI / MISO / SCK | AFE-F (32 kSPS)                                       |
| 10, 9                 | CS, DRDY               | AFE-F chip select and data-ready                      |
| 26 / 39 / 27          | SPI1 MOSI / MISO / SCK | AFE-S1…S3, AFE-T, RTD-6                               |
| 38, 37, 36, 35        | CS ×4                  | AFE-S1, AFE-S2, AFE-S3, AFE-T                         |
| 34, 33                | DRDY ×2                | AFE-S (common, synchronised), AFE-T                   |
| 28, 29, 32            | RTD_A0…A2              | 3-to-8 decoder: chip select of the six RTD converters |
| 8                     | ADC_SYNC               | Common SYNC/RESET of all ADCs                         |
| 22 / 23               | CAN1 TX / RX           | Isolated transceiver → VESC 1 and VESC 2              |
| 1 / 0                 | CAN2 TX / RX           | Reserved (gimbal actuators, S1)                       |
| 2, 3, 4               | HS0…HS2                | Pulse inputs: ST-12, ST-19, FT-21                     |
| 18 / 19               | I2C SDA / SCL          | Output board A20 and input board A21                  |
| 24                    | DIO_INT                | Input-change interrupt from A21                       |
| 5, 6                  | WDT_KICK, DO_EN        | External watchdog and global output enable            |
| 14–17                 | A0…A3                  | Pack NTCs TT-37-1…4                                   |
| 20, 21                | A6, A7                 | 24 V and 5 V rail monitors                            |
| Ethernet              | 100BASE-TX             | Magjack → media converter → fiber                     |
| SDIO                  | microSD                | Local log of every raw sample                         |
| 7, 25, 30, 31, 40, 41 | —                      | Spare                                                 |

## 6.4 Outputs

| **Ch** | **Load** | **What it is**                | **Supply group** | **Without power** |
|--------|----------|-------------------------------|------------------|-------------------|
| OUT0   | V10      | LOX main valve                | 24V_VALVE        | closed            |
| OUT1   | V15      | Fuel main valve               | 24V_VALVE        | closed            |
| OUT2   | V8       | LOX tank outlet valve         | 24V_VALVE        | closed            |
| OUT3   | V13      | Fuel tank outlet valve        | 24V_VALVE        | closed            |
| OUT4   | V11      | LOX chill-down valve          | 24V_VALVE        | closed            |
| OUT5   | V1       | He isolation valve            | 24V_VALVE        | closed            |
| OUT6   | V4       | LOX tank vent                 | 24V_VALVE        | open              |
| OUT7   | V6       | Fuel tank vent                | 24V_VALVE        | open              |
| OUT8   | E1       | Igniter spark unit            | 24V_IGN          | off               |
| OUT9   | K1       | Main contactor, PU1 channel   | 24V_ARM          | open              |
| OUT10  | K2       | Main contactor, PU2 channel   | 24V_ARM          | open              |
| OUT11  | KP1      | Pre-charge relay, PU1 channel | 24V_ARM          | open              |
| OUT12  | KP2      | Pre-charge relay, PU2 channel | 24V_ARM          | open              |
| OUT13  | HL1      | Beacon                        | 24V_AUX          | off               |
| OUT14  | HA1      | Siren                         | 24V_AUX          | off               |
| OUT15  | —        | Spare                         | 24V_AUX          | —                 |

The valve types are an assumption until S3 sends the valve list: main valves closed without power, vents open without power, at most 15 W per coil. Check valves, relief valves, burst discs and fill couplings on the diagram need no wiring.

## 6.5 Inputs

| **Ch** | **Signal** | **Meaning when on**    |
|--------|------------|------------------------|
| IN0    | ZSO-10     | LOX main valve open    |
| IN1    | ZSC-10     | LOX main valve closed  |
| IN2    | ZSO-15     | Fuel main valve open   |
| IN3    | ZSC-15     | Fuel main valve closed |
| IN4    | K1 aux     | Contactor K1 closed    |
| IN5    | K2 aux     | Contactor K2 closed    |
| IN6    | 24V_SAFE   | E-stop chain healthy   |
| IN7    | 24V_ARM    | ARM key on             |
| IN8    | 24V_VALVE  | VALVES switch on       |
| IN9    | 24V_IGN    | IGNITER switch on      |
| HS0    | ST-12      | LOX pump speed pickup  |
| HS1    | ST-19      | Fuel pump speed pickup |
| HS2    | FT-21      | Fuel turbine meter     |

## 6.6 Hard-wired safety chain

| **Operator switch**          | **Relay** | **Bus**   | **What loses power when it opens**                          |
|------------------------------|-----------|-----------|-------------------------------------------------------------|
| ES1 E-stop (NC, through W13) | KS1       | 24V_SAFE  | Everything below: contactors, valves, igniter               |
| SW1 ARM key                  | KA1       | 24V_ARM   | K1, K2, KP1, KP2 coils: no motor power                      |
| SW2 VALVES                   | KV1       | 24V_VALVE | All 8 valves: main valves close, vents open                 |
| SW3 IGNITER                  | KI1       | 24V_IGN   | Spark unit                                                  |
| Watchdog U3                  | —         | DO_EN_HW  | All 16 outputs, if the 1 kHz loop stops for more than 10 ms |

- **A software command only works when the matching switch is on.** The output board takes each supply group from its own relay.

- **A cut cable is safe.** If W13 is cut or unplugged, KS1 drops and the stand goes to the safe state.

- **No wireless** anywhere in the command or abort path. The link is fiber Ethernet plus W13.

## 6.7 Abort inputs and who owes the limit

> **Partly in force.** Owners still hold. Values now live in [the settings file](../../../config/helios1-limits.txt); the list is in [SEQUENCE.md](../../SEQUENCE.md#abort-limits). 62 krpm overspeed → 30 krpm over / 22 krpm under; battery current 150 A → 300 A. This table also dropped four limits of HEL1-ELEC-001 §9 without saying so ([D1](../../TRACEABILITY.md#differences-from-rev-a), [D2](../../TRACEABILITY.md#differences-from-rev-a), [D3](../../TRACEABILITY.md#differences-from-rev-a), [D4](../../TRACEABILITY.md#differences-from-rev-a)).

| **Signal**          | **Abort when**                                        | **Limit**                      | **Owner**  |
|---------------------|-------------------------------------------------------|--------------------------------|------------|
| PT-28, PT-29        | Chamber pressure below the floor or above the maximum | 18.2 bar floor; maximum TBD    | P1, P2     |
| PT-04, PT-07        | Tank overpressure                                     | MEOP, TBD                      | S3         |
| PT-11, PT-18        | Pump inlet below the NPSH limit                       | TBD                            | P3, P4     |
| TT-10               | LOX at the pump inlet too warm                        | TBD                            | P4         |
| ST-12, ST-19        | Overspeed, or speed not reached                       | 62 krpm; underspeed TBD        | EL, P3, P4 |
| VT-12, VT-19        | Pump vibration                                        | TBD                            | P3, P4     |
| TT-26, TT-31        | Jacket outlet or throat wall too hot                  | TBD, thermal model             | P1         |
| VT-33               | Combustion instability                                | TBD: g rms in a frequency band | P2         |
| ET-36, IT-36        | Battery below 39.6 V, or current above 150 A          | Set                            | EL         |
| TT-37, TT-38, TT-39 | Pack above 60 °C, controller above 80 °C              | Set                            | EL         |
| Heartbeat, E-stop   | No heartbeat for 250 ms; E-stop pressed               | Set                            | EL, SO     |

## 6.8 Build it in three stages

> **In force.** Still the build order.

1.  **Spin test:** Teensy + isolated CAN + one VESC, one motor and two packs. No analog board is needed.

2.  **Cold flow:** add AFE-S1, AFE-S2, RTD-6, the output and input boards and the safety chain. This covers every pressure, flow and tank signal.

3.  **Hot fire:** add AFE-F, AFE-T and AFE-S3 for chamber pressure, wall temperatures, accelerometers and thrust.

The analog board is a custom PCB and the largest piece of new work here. This document fixes its channels and interfaces; the board-level schematic is the next design step.

# 7. Wiring plan

> **Partly in force.** Cables W1–W16 and §7.1–7.3 stay ([Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §0.4). §7.4: the KiCad project is now [Rev B.4](../../../hardware/wiring/) with 11 sheets. §7.5 steps 1–6 stay; step 7 (watchdog trip test) is in [Rev C.4](../HEL1-ELEC-002_RevC4_EN.md) §7.5.

## 7.1 Cable schedule

| **ID** | **From → to**                                               | **Cable**                                           | **Connector**             |
|--------|-------------------------------------------------------------|-----------------------------------------------------|---------------------------|
| W1, W2 | Battery → fuse → loop key → contactor → VESC (channel 1, 2) | 6 AWG silicone; contactor to VESC ≤ 0.3 m           | AS150U                    |
| W3, W4 | VESC → motor (channel 1, 2)                                 | 3 × 8 AWG silicone, twisted, ≤ 0.5 m                | 6 mm bullets              |
| W5     | 4–20 mA transmitters: pressure, ΔP, level (18)              | 2 × 0.5 mm² shielded twisted pair                   | M12 A-coded, 4-pin        |
| W6     | PT100, 4-wire (6)                                           | 4 × 0.25 mm² shielded                               | M12 A-coded, 4-pin        |
| W7     | Thermocouples type K (6)                                    | KX extension pair, shielded                         | Miniature K plug          |
| W8     | Load cell                                                   | 6 × 0.25 mm² shielded                               | M12, 8-pin                |
| W9     | Fast sensors: PT-28, accelerometers, IT-35 (5)              | 3 × 0.25 mm² shielded                               | M12 / M8                  |
| W10    | Valves, igniter, beacon, siren (11)                         | 2 × 1.0 mm²                                         | DIN 43650-A on valves     |
| W11    | CAN: PCU → VESC 1 → VESC 2                                  | 120 Ω shielded pair + GND + 5 V; 120 Ω at both ends | JST / M8                  |
| W12    | 24 V distribution                                           | 1.5 mm², one fuse per branch                        | Ferrules, terminal blocks |
| W13    | Pad box ↔ operator box                                      | 2-core multimode fiber + 8 × 1.5 mm² control cable  | SC; M12 / terminal        |
| W14    | Bonding                                                     | 6 mm² green/yellow to one earth point               | Ring lugs                 |
| W15    | Pulse sensors: ST-12, ST-19, FT-21                          | 3 × 0.25 mm² shielded                               | M8 / M12                  |
| W16    | Pack NTCs (4)                                               | 2 × 0.25 mm² twisted pair each                      | JST                       |

## 7.2 Pin assignments

| **Connector**            | **Pins**                                                                                                                               |
|--------------------------|----------------------------------------------------------------------------------------------------------------------------------------|
| 4–20 mA transmitter, M12 | 1 = supply (+24 V through the board fuse), 3 = signal (to the shunt). Check against the transmitter data sheet \[10\].                 |
| PT100, M12               | 1 = F+, 2 = S+, 3 = S−, 4 = F−                                                                                                         |
| Thermocouple type K      | \+ NiCr (green), − NiAl (white), IEC colours                                                                                           |
| Load cell                | EXC+, SIG+, SIG−, EXC−; on a 6-wire cell join SEN+ to EXC+ and SEN− to EXC− at the terminal                                            |
| Valve plug               | 1 = OUTn, 2 = RTNn (own return wire to the board)                                                                                      |
| W13 control cable        | 1 = +24 V to ES1 · 2 = ES1 return to KS1 · 3 = 24V_SAFE feed to SW1–SW3 · 4 = SW1 → KA1 · 5 = SW2 → KV1 · 6 = SW3 → KI1 · 7, 8 = spare |

## 7.3 Grounding and noise

- **Two domains.** The signal domain (24 V battery, PCU, sensors, valves) has one star point on the pad box earth bar. The motor power domain floats.

- **Only isolated crossings:** the CAN transceiver, the Hall current sensors, the isolation amplifiers and the relay and contactor coils. Motor current never flows in a sensor return.

- **Shields** connect to the pad box earth bar at one end only; the sensor end stays open.

- **Separation:** sensor cables stay at least 30 cm from battery and phase leads and cross them at 90°. Phase leads are twisted and short.

- **Labels:** every cable carries its ID and tag at both ends, for example "W5-PT-11 / S1.4".

## 7.4 The KiCad project

The wiring is drawn as a KiCad project, **HELIOS1_wiring**. It is a block-level wiring schematic: every box is a unit or a board, every line is a wire in a cable. It is not a PCB schematic. Open HELIOS1_wiring.kicad_pro with KiCad 7 or newer; the symbol library helios.kicad_sym is in the same folder.

| **Sheet** | **File**                 | **Content**                                                                                  |
|-----------|--------------------------|----------------------------------------------------------------------------------------------|
| 1         | HELIOS1_wiring.kicad_sch | Overview, cable schedule, ground domains                                                     |
| 2, 3      | pwr_ch1, pwr_ch2         | Motor power channels: packs, fuse, loop key, contactor, pre-charge, Hall sensor, VESC, motor |
| 4         | ctrl_pwr_safety          | 24 V battery, fuse block, safety relays, operator switches, W13                              |
| 5         | pcu                      | Teensy 4.1 pin map, isolated CAN, watchdog, fiber link to the ground station                 |
| 6         | sens_loop                | 16 current loops on AFE-S1 and AFE-S2                                                        |
| 7         | sens_fast                | AFE-F and AFE-S3: fast pressure, accelerometers, levels, battery sensors, load cell          |
| 8         | sens_temp                | Six PT100 and six thermocouples                                                              |
| 9         | io                       | 16 outputs with valves and igniter; inputs with limit switches and pulse sensors             |

**Checked:** KiCad exported the netlist from the drawn wires, and a script compared it with the channel map of this document: 110 units, 251 nets, 588 pin connections, no mismatch and no unconnected pin without a flag. Appendix A shows the sheets.

## 7.5 Checkout before first power

1.  Continuity of every cable against the KiCad sheets, with all batteries disconnected.

2.  Insulation between the motor power domain and signal 0V: more than 1 MΩ.

3.  24 V on: check each fuse branch, then each loop with the 4–20 mA simulator.

4.  Valve click test from the GUI, one output at a time; check the current read-back.

5.  E-stop, ARM, VALVES and IGNITER switches: each one must remove its bus.

6.  Pre-charge and contactor test on one channel with the motor disconnected, then the spin test.

# 8. Changes to the shopping list of 8 November

> **Superseded.** Parts and prices: [Sensor list Rev A](../../sensors/SENSOR_LIST.md).

| **Item**                      | **Was**                               | **Now**                    | **Indicative price**                           |
|-------------------------------|---------------------------------------|----------------------------|------------------------------------------------|
| Pressure transmitters 4–20 mA | 13                                    | 15 + 1 ΔP (ranges in §5.4) | Quote                                          |
| Fast chamber pressure sensor  | —                                     | 1                          | Quote                                          |
| Level transmitters            | —                                     | 2                          | Quote                                          |
| Cryogenic temperature         | Type T thermocouples                  | 6 PT100 + 6 MAX31865       | Quote                                          |
| Thermocouples                 | 12, K and T                           | 6, type K                  | Quote                                          |
| Accelerometers                | —                                     | 3                          | ADXL1004 from \$42.96 (1000-piece list) \[5\]  |
| Hall current sensors          | —                                     | 2 × 300 A + 1 × 20 A       | HASS 300-S ≈ £18–20 (RS) \[7\]                 |
| Isolation amplifiers          | —                                     | 2                          | Quote                                          |
| ADC                           | 2 × ADS131M08, ADS1220, 12 × MAX31856 | 5 × ADS131M08              | Quote                                          |
| Safety relays                 | 1 safety relay                        | KS1 + KA1, KV1, KI1        | Quote                                          |
| Operator switches             | E-stop, key switch                    | \+ SW2 VALVES, SW3 IGNITER | Quote                                          |
| Control cable W13             | 2 × 1.5 mm²                           | 8 × 1.5 mm²                | Quote                                          |
| Contactor LEV200, 24 V coil   | 2                                     | 2                          | £144.82 excl. VAT each (RS, LEV200A5ANA) \[3\] |
| Motor Lehner 2280 + sleeve    | 2 + 1                                 | 2 + 1                      | From €519 each incl. VAT \[1\]                 |
| Teensy 4.1                    | 1 + 1                                 | 1 + 1                      | \$31.50 (SparkFun) \[13\]                      |

Unchanged: VESC 75/300 (2 + 1), LiPo packs (4 + 2), fuses, loop keys, pre-charge parts, the 24 V battery, the fiber converters and the load cell. Shipping and customs to Azerbaijan are extra on every line.

# 9. What Electronics needs from the other teams

> **Superseded.** See [OPEN_ITEMS.md](../../OPEN_ITEMS.md).

| **From**  | **We need**                                                                                                                                                                                       | **Used for**                                           |
|-----------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------|
| P3, P4    | Design speed (≤ 55 krpm asked), NPSH limit, vibration limit, coupling to the Ø8 mm shaft, a target for the speed pickup, a flat for the accelerometer; P4: how the LOX motor is kept dry and warm | Abort limits for PT-11, PT-18, ST, VT; motor interface |
| P1        | Limits for TT-26 and TT-31 from the thermal model; thermocouple stations and depth; port geometry for PT-28 and PT-29; maximum chamber pressure                                                   | Abort limits; sensor choice for PT-28                  |
| P2        | Instability criterion for VT-33 (level and frequency band); accelerometer mount; manifold ports                                                                                                   | Abort logic; filter settings                           |
| S3        | Valve list: which of V1–V16 are actuated, coil voltage and power, open or closed without power, limit switches; MEOP and relief settings; level probe ports; regulator set point                  | Output board, fuses, safe state, PT-04/07 limits       |
| S1        | Does the gimbal need actuators driven by the PCU? Type and interface                                                                                                                              | CAN2 is reserved for it                                |
| S2        | Load-cell mount; positions of the pad box and the power bay; cable routes and lengths; distance to the operators                                                                                  | Cable lengths, W13 and fiber length                    |
| Deputy CE | Spark unit: supply voltage and current, trigger input, how ignition is confirmed (current or ion probe)                                                                                           | OUT8, IT-35 range                                      |
| SO        | Go/no-go criteria mapped to sensor tags; where ES1 and the key are; battery handling rules                                                                                                        | Sequencer checks, procedures                           |

# 10. References

\[1\] Lehner Motoren Technik — 2280 product page (price, weight, shaft, carbon sleeve) — [<u>https://www.lehner-shop.com/en/inrunner/series-22/2280</u>](https://www.lehner-shop.com/en/inrunner/series-22/2280)

\[2\] Lehner Motoren Technik — manual for series 10xx–22xx (speed limit, screw depth) — [<u>https://www.lehner-motoren.de/doc/man_small_series_de_11_2013.pdf</u>](https://www.lehner-motoren.de/doc/man_small_series_de_11_2013.pdf)

\[3\] TE Connectivity Kilovac LEV200A5ANA — RS Components listing (ratings, price) — [<u>https://uk.rs-online.com/p/contactors/7194969</u>](https://uk.rs-online.com/p/contactors/7194969)

\[4\] Texas Instruments ADS131M08 — product page — [<u>https://www.ti.com/product/ADS131M08</u>](https://www.ti.com/product/ADS131M08)

\[5\] Analog Devices ADXL1004 — product page — [<u>https://www.analog.com/ADXL1004</u>](https://www.analog.com/ADXL1004)

\[6\] PJRC — Teensy 4.1 specifications — [<u>https://pjrc.com/store/teensy41.html</u>](https://pjrc.com/store/teensy41.html)

\[7\] LEM HASS 300-S — RS Components listing — [<u>https://uk.rs-online.com/web/p/current-transformers/0521932</u>](https://uk.rs-online.com/web/p/current-transformers/0521932)

\[8\] Analog Devices (Maxim) — design note on PT100 measurement with the MAX31865 — [<u>https://wcm-cce.cldnet.analog.com/media/en/reference-design-documentation/design-notes/ds67-achieve-high-accuracy-temperature-measurement-in-your-precision-designs.pdf</u>](https://wcm-cce.cldnet.analog.com/media/en/reference-design-documentation/design-notes/ds67-achieve-high-accuracy-temperature-measurement-in-your-precision-designs.pdf)

\[9\] KELLER Pressure — Series M5HB — [<u>https://keller-druck.com/en/products/pressure-transmitters/high-temperature-pressure-transmitters/series-m5hb</u>](https://keller-druck.com/en/products/pressure-transmitters/high-temperature-pressure-transmitters/series-m5hb)

\[10\] WIKA — pressure transmitter model A-10, data sheet PE 81.60 — [<u>https://www.rg-group.com/images/document/WIKA/Wika-A-10-Catalog.pdf</u>](https://www.rg-group.com/images/document/WIKA/Wika-A-10-Catalog.pdf)

\[11\] esk8.news — list of VESC-based controllers (Trampa VESC 75/300: 16S, 300 A) — [<u>https://forum.esk8.news/t/escs-based-on-the-vesc/60389/1</u>](https://forum.esk8.news/t/escs-based-on-the-vesc/60389/1)

\[12\] Makerbase MKSESC 75200 V2 manual — VESC 75/300-based controller, 150 000 ERPM — [<u>https://manuals.plus/ae/1005005049899411</u>](https://manuals.plus/ae/1005005049899411)

\[13\] SparkFun — Teensy 4.1 listing (price) — [<u>https://www.sparkfun.com/teensy-4-1.html</u>](https://www.sparkfun.com/teensy-4-1.html)

\[14\] TE Connectivity — Kilovac LEV200 product sheet, 24 V coil (40 Ω) — [<u>https://www.farnell.com/datasheets/4159405.pdf</u>](https://www.farnell.com/datasheets/4159405.pdf)

# Appendix A — KiCad sheets

> **Superseded.** The sheets of the first wiring drawing. Today's drawing is [Rev B.4](../../../hardware/wiring/) ([PDF](../../../hardware/HELIOS1_wiring_schematic_RevB4.pdf)). The plots are in the Word file [HEL1-ELEC-002_RevA_EN.docx](HEL1-ELEC-002_RevA_EN.docx); they are not copied here.

Plots of the nine sheets of HELIOS1_wiring. The same sheets are in HELIOS1_wiring_schematic.pdf at full A3 size.
