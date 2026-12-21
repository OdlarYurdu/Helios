# Open items before a hot fire

The working list of what is still open on the HELIOS 1 stand software and
its electronics: numbers owed by other teams, parts to order, checks on the
bench. The same items, with more detail, are in [HANDOFF.md](HANDOFF.md) §5
and in HEL1-ELEC-002 Rev C.5 §11 ([electronics/](electronics/)).

Owners: P1–P4 propulsion work packages, S3 structures (tanks, valves), EL
electronics, TVC the thrust-vector team, pump team.

**Do not run a hot fire until all of these are closed.**

Status says what closes the item:

| Status | What closes it | Items |
|---|---|---|
| **Numbers** | The owner gives a value or confirms one; values go into the settings file (no firmware change) | 1, 2, 4, 9, 10, 15 |
| **Parts** | A part is chosen or ordered and its datasheet checked | 6, 7, 8, 11 |
| **Bench** | A check on the built PCU / A20 / A21 with the bench firmware | 5, 13 |
| **Calibrate** | A measurement on the stand, written into the settings file | 12 |
| **Decision** | A design choice by the owner (tank size, sensor, CAN power, the Rev A differences) | 3, 14, 16, 18–21 |

No item waits on missing software: for each one the software already has
the setting, the check or the warning, and what is open is the number, the
part or the hardware behind it (only plan B of item 7 would change the
firmware: the ADC chip count). Items 17–21 are the other way round: the
code does what the settings file says, and the decision is whether to go
back to what HEL1-ELEC-001 Rev A asked; a *yes* there means a code change. When an item closes, mark it **Closed**
with the date and the commit or document that closed it; keep the row.

| # | Item | Owner | Status |
|---|---|---|---|
| 1 | Many abort limits are **PLACEHOLDER** (tank MEOP, NPSH, pump speed, tank level, vibration, wall temperatures …). See the **Abort limits** tab, [`common/src/redlines.cpp`](../common/src/redlines.cpp) and [docs/SEQUENCE.md](SEQUENCE.md). | P1–P4, S3 | Numbers |
| 2 | Pump speeds: **26 krpm for both pumps** (was 46; set points `pump.lox_krpm`, `pump.fuel_krpm` in the limits file). Speed limits are **PLACEHOLDER**: overspeed 30 krpm (26 × 1.15), underspeed in MAINSTAGE 22 krpm (26 × 0.85), VESC set point clamp 28 krpm (`pump.max_krpm`). | Pump team | Numbers |
| 3 | **A 10 s burn does not fit in the 6.6 L tanks.** In the stand model the LOX level limit (5 %) stops it about 8.5 s after T0 (7.5 s of mainstage). The console now warns before **Set** and in READY, but the tank still needs to be bigger, the chill-down shorter, or the burn shorter. The console's estimate uses placeholder tank volumes and flows (`tank.*`, `burn.*` in the limits file). | S3, P3/P4 | Decision |
| 4 | **Pump team to confirm the outlet pressures at 26 krpm** (LOX ~27 bar, fuel ~32 bar, so Pc reaches 20 bar). The stand model assumes impellers redesigned for 26 krpm (`pump.design_krpm`); if the pumps miss their curve by 30 %, Pc settles near 16 bar(a), **under the 18.2 bar floor: every burn aborts** (test `pumps_with_30_percent_less_rise_cannot_reach_pc`). | Pump team | Numbers |
| 5 | **Pin map = wiring Rev B.4 (unchanged in B.5).** [`firmware/src/pins.h`](../firmware/src/pins.h) follows the schematic (decoded SPI1 chip selects U5/U6, DO_EN pin 6, WDT_KICK pin 5, CAN1 for both VESCs, A20/A21 on I2C). Check the board against the schematic, then bring each bus up with the bench firmware. Two bench checks are written in the code: the AD7606 SPI mode (2 since 15 Dec; a ×2 or sign error means a lost bit) and the CONVST rate (20 kHz). Run the main firmware with the SD card for an hour, ARM and SAFE a few times, and read the `timing:` lines in the log ([SDLOG.md](SDLOG.md)): *sd max* must stay well under the 57 ms watchdog, else use another card. Since v0.10.1 the logger waits for the card only with every output off, so a slow card no longer drops the outputs in ARMED or READY; the time a sync takes on the real card is still to be measured. Unplug the ADC clock Y1 with the AFE boards running: every AFE channel must show *No data* (bench log 1g). | EL | Bench |
| 6 | Sensor scaling (pulse inputs, ZT-40, FT-21 K factor), servo centres and direction, VESC ids and pole pairs, and the TVC hold angle are placeholders. They are all in the settings file now (`pump.*`, `vesc.*`, `flow.*`, `tvc.*`): set them from the parts and measurements, no firmware change needed. | EL, TVC | Parts |
| 7 | **ADS131M08**: Rev B.4 needs **5** (S1..S5) plus a spare. The *out of stock until June 2027* note (team report, 8 Dec) was not checked when it was copied here; on 10 Dec DigiKey US listed the TQFP **ADS131M08IPBS** in stock (4,223, lead time 18 weeks), the QFN (IRSNT) at 0 in some regions. Order 6–8 TQFP now. Plan B: **ADS131M04** (same family, frame and registers; 4 channels: 10 boards for 40 channels, U6 Y8–Y15 give the extra chip selects; firmware changes the channel count only). | EL | Parts |
| 8 | **Pack temperatures TT-37-1..4** are 10 k NTCs on Teensy A0..A3 (`ntc.*`: 10 k, β 3950 are **PLACEHOLDER** until the part is chosen). `redline.TT-37-N.bypass = 1` still switches off one limit while a sensor is missing; the console, the event log and the SD log show it as **BYPASS** ([docs/LIMITS.md](LIMITS.md)). | EL | Parts |
| 9 | **Nominal bands** in the settings file are placeholders (±10 % of the design point, pumps and Pc ±5 %), and the ranges of the 4-20 mA transmitters must match the parts that are fitted: the PCU scales with `range.TAG` (PT-28 is now 0 .. 40 bar(a)). | P1–P4, EL | Numbers |
| 10 | **Battery current IT-36: 300 A / 300 ms in START** (the pumps draw over 250 A while they spin up), 50 ms in every other state (`redline.IT-36-1.high.start_ms`). **PLACEHOLDER**: EL to confirm from the pack and contactor ratings. | EL | Numbers |
| 11 | **Gauge or absolute**: PT-28 is `absolute` (Keller PAA-21Y, schematic), every other transmitter `gauge` (built-in). Check each datasheet and set `range.TAG.reference`; PT-11 / PT-18 should be ordered absolute for NPSH. Set wrong, the value is 1 atm off: a gauge sensor set as `absolute` reads **low** (a low limit trips early, a high limit late: MEOP is checked too late), the reverse reads **high**. `ambient.bar_a` = 1.013 until a barometric sensor is fitted. | P1–P4, EL | Parts |
| 12 | **Calibrate on the stand before a hot fire.** LT-06 / LT-09 read *not fitted* until their empty and full mV/V are measured (`loadcell.lt06_empty_mvv` …), so FIRE's *sensors OK* stays red until then. WT-34 needs its zero (`loadcell.wt34_zero_mvv`), the Hall sensors their zero (`hall.*`), ZT-40 its two end voltages (`tvc.fb*`), and A20 its current-sense factor (`io.is_amps_per_volt` = kILIS / 1.2 k). | EL, TVC | Calibrate |
| 13 | **A20 / A21 are our own design** (schematic IO_OUT / IO_IN: TCA9555, ADS7828, 16 × BTT6050-1ERA). If A20 stops answering on I2C, the firmware drops DO_EN (every output off in hardware) and the PCU **aborts** (`Output stage lost`) and refuses ARM; open coils and IS faults are reported only. | EL | Bench |
| 14 | **VT-33 crest factor.** The AD7606 full scale (±5 V) is a peak: 500 g pk for VT-33 (10 mV/g), 69 bar pk for PT-28D. Broadband vibration has a crest factor of 3–5, so VT-33 can clip at 100–165 g rms, near its 150 g rms redline: a clipped window reads *Short*, which also aborts (safe, but maybe early). Check the expected spectrum with the injector team; if needed, a lower-sensitivity sensor or an attenuator on A18. HEL1-ELEC-002 Rev C.4 §11. | EL | Decision |
| 15 | **Pc check at T+1.0 s vs the MAINSTAGE floor.** `start.pc_check2_bar` is 16 bar(a) (ELEC-001), the floor 18.2 bar(a) with a 20 ms hold. In the stand model Pc is still rising at T+1.0 s (19.3 nominal, 18.1 with the fuel pump at 24 krpm, past 18.2 about 15 ms later), so the 20 ms hold works as a short grace; kept. P1 / P2 to confirm the rise time. HEL1-ELEC-002 Rev C.4 §11 item 16. | P1 / P2 | Numbers |
| 16 | **Remote WDT RESET over W13.** If chosen, it needs an opto-coupler and a filter at U9 /PRE (Rev C.5 §11 item 4). Closed in wiring Rev B.5 (15 Dec): CAN power (PS4 on A5 now feeds U2's bus side, so either VESC answers alone; item 17) and the DIO_INT pull-up on A5 (item 18). Still open with it: the two motor strings' negatives meet at CAN_GND (no current, since there is no second path); one isolated transceiver per VESC on CAN1 + CAN2 would keep them apart. | EL | Decision |
| 17 | **Closed** (11 Dec, EL decision; R-26 in TRACEABILITY.md): V1 closes at once and the vents open once the mains are closed. Was: **Tank overpressure in a burn vents late** (D6). Rev A: vent and abort. The code: the hot abort keeps He valve V1 open and the vents closed through SHUTDOWN and PURGE; the vents open 5.4–8 s after the limit tripped. A regulator failing open keeps filling a tank above MEOP. Proposal: close V1 at once and vent after the mains close. [TRACEABILITY.md](TRACEABILITY.md#differences-from-rev-a) | S3, EL | Closed |
| 18 | **Ignition confirmation** (D8). The spark-unit current IT-35 ≥ 1 A shows the unit runs, not that a flame burns; Rev A used igniter pressure, plume light or igniter temperature (and igniter valves). Needs the igniter type and a flame sensor. | Deputy CE, EL | Decision |
| 19 | **No pump outlet limit** (D1). Rev A: PT-13 / PT-20 above 1.3 × nominal (42 / 36 bar) → hot abort; today they are monitor channels. Pump team to give the values at 26 krpm. | P3/P4, EL | Decision |
| 20 | **SD log at 1 kHz, not every raw sample** (D9). PT-28 and the accelerometers are sampled at 32 kSPS but logged at 1 kHz (vibration as RMS), so instability cannot be studied after a test. Proposal: log the AD7606 raw in START and MAINSTAGE. | P2, EL | Decision |
| 21 | **Smaller Rev A differences.** Closed 11 Dec by EL: D2 (a VESC fault now blocks FIRE and aborts, R-25), D4 (no thrust limit, Pc covers it), D5 (sensor vote kept; 12 Dec: a dead speed sensor is dropped the same way, no abort). Still open: D3 no motor temperature, D7 no purge valve; see [TRACEABILITY.md](TRACEABILITY.md#differences-from-rev-a). | EL, S1, S3, S&O, pump team | Decision |
| 22 | **Board schematics: check on the bench before the first build** ([hardware/boards/README.md](../hardware/boards/README.md#before-building-check-on-the-bench)): B0509S pinout of the part bought; ADS131M08 330 kΩ input gives ~2.8 % on 4:1 dividers (calibrate non-ratiometric channels end to end); SPI1 at 20 MHz through the cables; 4-20 mA short test; U7 short-circuit heat; Y1 clock at the last AFE board; LM334 on A18 rated 0–70 °C; A15 jumpers = `rtdThreeWire` 0x45; A14 cold junction. **AFE boards A11, A12, A13, A16, A17: build only from revision A.2** (21 Dec: in A.1 the input clamps sat in front of the 1 kΩ, so one shorted 4-20 mA transmitter could lift AVDD over the ADC's 3.9 V maximum). Supply monitors MON_24V / MON_5V are wired on A5 but the firmware does not read them yet. | EL | Bench |
| 23 | **E-stop under load** (the E-stop opens K1/K2 with the pumps at up to 300 A). Contactor: TE LEV200 is rated 2000 A break once at 320 V DC (resistive, ≤ 300 µH); 300 A at ≤ 50.4 V is far inside, but count every break under load and inspect the contacts after one. Motor side: since this version the PCU releases a pump whose battery is cut (no regenerative braking into the VESC's capacitors alone; tests `estop_in_a_burn_releases_the_pumps_instead_of_braking`, `lost_contactor_releases_only_its_own_pump`). Still to do: set the VESC maximum input voltage (about 56 V) and regen current limit ([firmware/ACTUATORS.md](../firmware/ACTUATORS.md#vesc-set-up-vesc-tool)); once the VESC is chosen, decide whether a TVS across its bus is worth it (a TVS that passes 50.4 V clamps near 90 V at high current, above a 75 V VESC, so it helps only against short spikes); on the stand, press the E-stop with the pumps on water at full speed and record the VESC bus voltage on a scope. Accepted double fault: A21 lost *and then* the battery cut (or both at once, one harness fault) — the PCU cannot see the cut and ramps the pumps down for 0.4 s; the VESC maximum input voltage is the backstop. The other order (a cut the PCU saw, then A21 lost) keeps the pumps released (`estop_then_input_stage_lost_keeps_the_pumps_released`), and A20 lost releases them too, A21 or not (`output_stage_lost_in_a_burn_releases_the_pumps_and_the_contactors`). | EL, pump team | Bench |
The PCU reads every setting from the SD card file ([docs/LIMITS.md](LIMITS.md)); the built-in
values are in [`common/include/helios/config.h`](../common/include/helios/config.h),
[`common/src/redlines.cpp`](../common/src/redlines.cpp), [`common/src/channels.cpp`](../common/src/channels.cpp)
(ranges) and [`common/src/limits.cpp`](../common/src/limits.cpp) (nominal bands).

## Next steps

1. Build the boards from [hardware/boards](../hardware/boards/README.md) (open item 22), then the first power-on with the bench firmware
   ([firmware/BENCH.md](../firmware/BENCH.md)): each bus one by one, each session recorded
   in a copy of [firmware/BENCH_LOG.md](../firmware/BENCH_LOG.md).
2. Calibrate on the stand (open item 12) and write the values into the settings file.
3. Close the other open items above.

See [CHANGELOG.md](../CHANGELOG.md) for what changed and when.

