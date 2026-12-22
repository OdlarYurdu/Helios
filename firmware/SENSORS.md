# HELIOS 1 PCU — SPI sensor layer (wiring Rev B.5)

Code: `firmware/drivers/{ads131m08,adc_scheduler,ad7606,ads1220,max31865,max31856,sensor_frontend}.*`,
Teensy glue `firmware/src/sensors_teensy.cpp`, pins `firmware/src/pins.h`,
host tests `firmware/test/test_sensors.cpp` (fake chips, no hardware).
The schematic is in [`hardware/`](../hardware/) (sheets SENS_PRESS,
SENS_MIXED, SENS_TEMP, SENS_FAST, PCU).

| Bus | Chips | DAQ slots | Rate |
|---|---|---|---|
| SPI1 (20 MHz, mode 1), decoder U6 Y0..Y4, DMA | 5 × ADS131M08 (AFE-S1..S5), one CLKIN 8.192 MHz, one SYNC | S1..S5 | 4 kSPS each, all five in one burst |
| SPI1 (4 MHz, mode 1), decoder U6 Y5..Y7 | 3 × ADS1220 (bridge, gain 128, ratiometric to AVDD) | L.0 LT-06, L.1 LT-09, L.2 WT-34 | 20 SPS |
| SPI1 (4 MHz, mode 1), decoder U5 Y0..Y6 | 7 × MAX31865 (PT100, 430 Ω; R.0, R.2, R.6 3-wire) | R.0..R.6 | one chip every 4 ms |
| SPI1 (4 MHz, mode 1), decoder U5 Y7..Y14 | 8 × MAX31856 (type K) | T.0..T.7 | one chip every 4 ms |
| SPI0 (15 MHz, mode 2), CS_F, BUSY on DRDY_F | AD7606 (8 ch, ±5 V (RANGE pin low), simultaneous) | D.0 PT-28D, D.1 VT-33, D.2..D.5 VT-12/19, D.6 / D.7 IEPE bias of PT-28D / VT-33 | 20 kSPS (CONVST: hardware PWM on pin 28, FlexPWM3_1_B) |
| Teensy ADC | pack NTCs | A0..A3 TT-37 | see [ACTUATORS.md](ACTUATORS.md) |

**IEPE bias read-back (wiring Rev B.3).** A18 feeds PT-28D and VT-33 with
4 mA at up to 24 V and passes on only the AC part, so a cut or shorted cable
reads 0 rms, the same as a quiet sensor. R70 / R71 (470 kΩ / 100 kΩ + 100 nF)
take the DC bias at the A18 terminal to D.6 / D.7. The frontend averages
every AD7606 input over the 50 ms RMS window; bias = mean ÷
`dyn.iepe_bias_divider` (~0.162 with the AD7606's 1 MΩ input: **measure it
on the bench**). Below `dyn.iepe_short_below_v` (3 V) the channel is
*Short*, above `dyn.iepe_open_above_v` (20 V; an open input sits at the
24 V compliance, ~22–23 V) it is *Broken wire*. Both thresholds are
PLACEHOLDERS until the sponsor's sensor datasheets (bias typically 8–12 V).
VT-33 is an abort channel: a bias fault blocks FIRE and, in a state where
its redline is active, aborts (no healthy sensor). PT-28D is display only.
The bench `status` command prints both bias voltages.

Selecting a SPI1 device: write its 4-bit address on CS_A0..A3 (pins 30, 29,
32, 40), then pull CS_EN_S (pin 41, U6) or CS_EN_T (pin 35, U5) low. Both
enables have pull-ups: nothing is selected at reset.

The channel → chip mapping is read from `kChannels[].daq` in the core
(`common/src/channels.cpp`, the DAQ map of the schematic), the conversion
from `kChannels[].signal`.

## Signal conditioning

Every AFE input has a divider in front of the ±1.2 V ADC input (4:1 for
0–5 V signals, 5:1 for the +5V_REF read-back). Values below are at the sensor.

| Signal | Sensors | Conversion | WireBroken / Short |
|---|---|---|---|
| 4-20 mA, 56 Ω shunt | most pressures | `range` min at 4 mA, max at 20 mA | < 3.6 mA / > 21 mA |
| Ratiometric 0.5-4.5 V | PT-03/07/18/20/29 … | `range` min at 0.5 V, max at 4.5 V of +5V_REF | < 0.25 V / > 4.75 V |
| Hall differential (HASS 400-S) | IT-36 (±400 A) | (V − `hall.it36_zero_v`) / V-per-A, divider 0.5 | ADC saturated either way → WireBroken |
| Hall (ACS724) | IT-35 (0-20 A) | (V − zero) / V-per-A | < 0.1 V / > 4.9 V |
| Divider | ET-36 battery voltage | V / `batt.divider` | < `batt.broken_below_v` (30 V: live zero, the pack is tapped after its fuse, before K1) or < −0.02 V at the ADC (AMC1311B supply lost) / ADC saturated |
| NTC, 10 k pull-up to +5V_REF, 40 k divider load | TT-38-1/2, TT-39-1/2 | Beta model (`ntc.*`), the divider's load in parallel | R ≥ 0.95 × load → WireBroken |
| Pot 0.5 / 4.5 V | ZT-40-1/2 (TVC) | −10° / +10° (`tvc.fb*`) | < 0.1 V / > 4.9 V |
| Point level (diode) | LP-06-25/50/75/100 | wet at ≥ `lp06.wet_above_v` (0.80 V) | ADC saturated / < 0.2 V |
| AC rms over 50 ms, sliding: a new value every 10 ms (AD7606) | PT-28D, VT-33, VT-12/19 (ADXL) | `dyn.*` mV per bar / g | ADXL DC level outside 0.5–4.5 V; any peak ≥ 4.95 V → Short; IEPE bias (D.6 / D.7 mean ÷ `dyn.iepe_bias_divider`) < `dyn.iepe_short_below_v` (3 V) → Short, > `dyn.iepe_open_above_v` (20 V) → Broken wire |
| Load cell level (ADS1220) | LT-06, LT-09 | 0–100 % between `loadcell.*_empty_mvv` and `_full_mvv` | NotFitted while empty = full |
| Load cell force (ADS1220) | WT-34 | kN = (mV/V − zero) × `loadcell.wt34_kn_per_mvv` | — |

**Ratiometric:** ratiometric transmitters, pots and NTCs are divided by the
measured +5V_REF (AFE-S3 CH6 through 5:1, `refDivider` 0.2), not by 5.000 V.
The read-back is valid within ±5 % of 5 V and fresh. When it is off by more
than that, either the supply or the read-back is wrong and nobody can say
which: those channels are *Stale* (not healthy). When there is no read-back
(AFE-S3 not answering, or below 1 V: its wire broken), the nominal 5.000 V is
used, so one dead board does not take the sensors of the other four with it.

All coefficients come from the settings file (`adc.*`, `hall.*`, `batt.*`,
`ntc.*`, `lp06.*`, `dyn.*`, `loadcell.*`, `tvc.*`, see
[docs/LIMITS.md](../docs/LIMITS.md)); `calFor()` builds each channel's scaling
from them at boot. The file is refused when a sensor's top would not fit the
±1.2 V input after its shunt or divider, or an NTC at the bottom of its range
could not be told from an open wire.

Pressure transmitters are converted to the channel's unit (bar or bar(a))
in the core (`Sequencer::condition()`, `range.TAG.reference` and
`ambient.bar_a`), not in the driver: the driver reports what the sensor
measures. PT-28 is `absolute` by default (Keller PAA-21Y).

## How the ADCs are read (AdcScheduler)

The five ADS131M08 share CLKIN and SYNC, so they convert at the same instant.
AFE-S1 brings its DRDY to pin 34, AFE-S2 to pin 38 (backup):

1. DRDY falling edge (either line) → interrupt → a burst: DMA reads the
   30-byte frame of each of the five boards in turn (~13 µs each, ~70 µs of
   the 250 µs period). An edge within 125 µs of the last is the same
   conversion and is ignored.
2. Each DMA done → interrupt → frame into a 1024-frame ring, next board.
3. `loop()` → `SensorFrontend::poll()` takes frames from the ring, checks CRC,
   decodes and averages them.

The slow chips (ADS1220, MAX31865, MAX31856) share SPI1: `SharedSpiDevice`
takes the bus between bursts (`lockBus()`), and a DRDY that comes during a
slow transfer starts its burst as soon as the bus is free. If both DRDY
lines are dead (no edge for 2 ms), `service()` from `loop()` reads a burst
every 250 µs instead.

If the interrupt of a DMA transfer never comes, the wait for the bus ends
after 2 ms (`AdcScheduler::kStuckUs`; a frame takes 13 µs): SPI1 is given up
until a restart, its channels go *Stale* and the 1 kHz loop runs on. Without
that end the loop would hang and the watchdog would cut every output.

After `begin()` (power-on or a chip that lost its configuration) a slow chip
is first read after 250 ms (`FrontendConfig::slowFirstMs`): before that its
result register holds no conversion. After a SYNC the first two frames of an
ADS131M08 are dropped (`kAdcSettleFrames`): its filter has not settled yet.

The AD7606 runs on its own SPI0: CONVST at 20 kHz from a PWM pin (28), the BUSY
falling edge (pin 9) reads the 8 channels.

DMA buffers live in normal globals (DTCM on the Teensy 4.1, not cached), so no
cache maintenance is needed. Keep them out of `DMAMEM`.

## Health -> ChannelStatus

| Condition | Status |
|---|---|
| 4–20 mA loop < 3.6 mA / > 21 mA | WireBroken / Short |
| RTD open (REFIN/RTDIN fault or top of range) / < 0.1 R0 | WireBroken / Short |
| TC open / over-under voltage / out of table | WireBroken / Short / Stale |
| ADS1220 does not read back its configuration | Stale (re-configured every 1 s) |
| +5V_REF read-back off by > 5 % | ratiometric, pot and NTC channels Stale |
| +5V_REF read-back missing (AFE-S3 dead, or < 1 V) | nominal 5.000 V used, status unchanged |
| an ADS131M08 repeats all eight codes of its last frame (its clock Y1 stopped) | no new conversion: Stale after 20 ms |
| no good sample for 20 ms (ADC, AD7606) or 500 ms (RTD, TC, load cell) | Stale |
| scaling set to NotFitted | NotFitted |

An ADS131M08 answers on SPI with a good CRC even when its 8.192 MHz clock
(Y1, common to all five boards) has stopped: the last reading comes back for
ever and looks healthy. A running 24-bit ADC never gives the same eight codes
twice, so such a frame counts as no new sample (`staleFrames()`).

ADC frames with a bad CRC are dropped and counted. If an ADS131M08 reports
an unexpected reset (brown-out), the frontend reconfigures it and re-syncs all
five within 1 s. A missing RTD/TC/ADS1220 chip is retried every 1 s.

## Open items (need the team)

- **Scaling is PLACEHOLDER** until the parts are fitted and measured (see the
  open items in the README): Hall zeros, NTC Beta, load cell empty / full /
  zero, vibration sensitivities, FT-21 K factors. The span of each
  transmitter comes from `range.TAG`, so it must match the part that is fitted.
- **6 ADS131M08** (S1..S5 and a spare): order the TQFP ADS131M08IPBS early
  ([open item 7](../docs/OPEN_ITEMS.md); plan B ADS131M04).
- **AD7606 SPI mode**: mode 2 since 15 Dec (was mode 3). The AD7606 puts
  each bit out on the SCLK rising edge, so mode 3 sampled on the same edge
  the data changes; the Linux adi,ad7606 binding also uses CPOL 1, CPHA 0.
  Confirm on the bench: values off by a factor of 2 or with the wrong sign
  mean a lost or extra bit.
- Full-rate raw data is not written to the SD card yet (the SD logger has
  `rawAdc()` records for this).

## Bench bring-up

With the bench firmware ([BENCH.md](BENCH.md)), `status` shows each chip:

1. AFE-S1..S5: `begin()` must return Ok (ID 0x28xx, all writes read back);
   frames counting, no bad frames.
2. `+5V_REF (S3 CH6)` must read 5.00 V ± 5 %.
3. Short an input: ~0 V. Feed 12 mA through the shunt: mid-scale value.
   Ratiometric: 2.5 V at the sensor = mid-scale. NTC: 10 kΩ = 25 °C.
4. Pull a loop wire: WireBroken within 1 ms.
5. RTD: 100 Ω resistor = 0 °C; remove it = WireBroken.
6. TC: ice bath ~0 °C; unplug = WireBroken.
7. ADS1220: empty tank / no load → note the mV/V for `loadcell.*`.
8. AD7606: conversions counting; a 1 kHz sine on D.1 gives its rms.
