# HELIOS 1 PCU — SPI sensor layer

Code: `firmware/drivers/{ads131m08,adc_scheduler,max31865,max31856,sensor_frontend}.*`,
Teensy glue `firmware/src/sensors_teensy.cpp`, pins `firmware/src/pins.h`,
host tests `firmware/test/test_sensors.cpp` (fake chips, no hardware).

| Bus | Chips | DAQ slots | Rate |
|---|---|---|---|
| SPI (20 MHz, mode 1) | 5 x ADS131M08, own CS + DRDY | S1..S5 | 2 kSPS; S3 (chamber pressure) 8 kSPS |
| SPI1 (4 MHz, mode 1) | 7 x MAX31865 (1 RTD each) | R.0..R.6 | ~50 Hz each |
| SPI1 (4 MHz, mode 1) | 8 x MAX31856 (1 TC each, type K) | T.0..T.7 | ~10 Hz each |
| stage 2 | AD7606 (D.: PT-28D, VT-12/19/33), ADS1220 (L.: LT-06/09, WT-34) | D., L. | not in v0.8 |

Sensor list Rev B (1 Dec 2026). The channel -> chip mapping is read from
`kChannels[].daq` in the core, the conversion from `kChannels[].signal`.

**Stage 1 (v0.8):** the Teensy has pins for S1..S4, R.0..R.5 and T.0..T.5
only. Channels on S5, R.6, T.6/T.7, D. and L. read **NotFitted** on the real
PCU (a null chip pointer, or `Source::NoDriver`); the simulator reads them all.
Stage 2 (v0.9) adds the CS decoder, the pins and the AD7606/ADS1220 drivers.

## Signal conditioning (Rev B)

| Signal | Sensors | Conversion | WireBroken / Short |
|---|---|---|---|
| 4-20 mA, 56 Ω shunt | most pressure, flow, thrust | `range` min at 4 mA, max at 20 mA | < 3.6 mA / > 21 mA |
| Ratiometric 0.5-4.5 V, divider 0.25 | some pressures (Rev B list) | `range` min at 0.5 V, max at 4.5 V | < 0.25 V / > 4.75 V at the sensor |
| Hall (HASS 400-S, ACS724) | IT-36 (±400 A), IT-35 (0-20 A) | (V − zero) / (V per A), after the divider | < 0.1 V / > 4.9 V or ADC at 1.19 V |
| Divider | ET-36 battery voltage | V / `batt.divider` | — |
| NTC (Beta model, pull-up to excitation) | TT-37, TT-38-1, TT-39-1 | `ntc.*` | > 98 % of excitation (open) / < 2 % (short) |
| Linear / AC rms | others, vibration | as set | — |

All coefficients come from the settings file (`adc.*`, `hall.*`, `batt.*`,
`ntc.*`, see [docs/LIMITS.md](../docs/LIMITS.md)); `calFor()` builds each
channel's scaling from them at boot. The file is refused when a sensor's top
would not fit the ±1.2 V input after its shunt or divider.

Pressure transmitters are converted to the channel's unit (bar or bar(a))
in the core (`Sequencer::condition()`, `range.TAG.reference` and
`ambient.bar_a`), not in the driver: the driver reports what the sensor
measures.

## How the ADCs are read (AdcScheduler)

After the chips are configured, the main SPI bus belongs to `AdcScheduler`:

Below, F is the fast board: S3 since Rev B (8 kSPS, 125 µs period; the
scheduler also runs at 32 kSPS in the host tests).

1. F DRDY falling edge -> interrupt -> DMA reads F's 30-byte frame (~12 µs at 20 MHz).
2. DMA done -> interrupt -> frame goes into a 512-frame ring buffer, then ONE
   S board whose DRDY is low is read the same way.
3. `loop()` -> `SensorFrontend::poll()` takes frames from the ring, checks CRC,
   decodes and averages them.

So each F period carries at most F + one S frame (~24 µs; fits even at
32 kSPS = 31.25 µs). The S boards keep DRDY low for 500 µs, so all four are
read in time. If the F
board is missing, re-configured or its DRDY line is broken (no F frame for
2 ms), `loop()` reads the S boards itself. If `loop()` stalls for more than
~14 ms the ring overflows: frames are dropped and counted (`dropped()`), and
the channels go Stale if it lasts longer than 20 ms.

DMA buffers live in normal globals (DTCM on the Teensy 4.1, not cached), so no
cache maintenance is needed. Keep them out of `DMAMEM`.

## Health -> ChannelStatus

| Condition | Status |
|---|---|
| 4–20 mA loop < 3.6 mA / > 21 mA | WireBroken / Short |
| RTD open (REFIN/RTDIN fault or top of range) / < 0.1 R0 | WireBroken / Short |
| TC open / over-under voltage / out of table | WireBroken / Short / Stale |
| no good sample for 20 ms (ADC) or 500 ms (RTD, TC) | Stale |
| scaling set to NotFitted | NotFitted |

ADC frames with a bad CRC are dropped and counted. If an ADS131M08 reports
an unexpected reset (brown-out), the frontend reconfigures it and re-syncs all
five within 1 s. A missing RTD/TC chip is retried every 1 s.

## Open items (need the team)

- **Scaling is PLACEHOLDER** (settings file, built-in values in
  `limits.cpp`): 56 Ω shunt, ratiometric divider, Hall zero/gain, battery
  divider, NTC Beta, vibration gain. The span of each transmitter comes from
  `range.TAG` ([docs/LIMITS.md](../docs/LIMITS.md)): `sensorsConfigure()`
  applies it at boot (`calFor(ch, cfg)`), so it must match the part that is
  fitted. FT-21-1/-2 K factors are `flow.ft21_1_pulses_per_litre` and
  `flow.ft21_2_pulses_per_litre` (0 = not fitted).
- **15 chips on SPI1** (7 RTD + 8 TC) plus S5, AD7606 and ADS1220 on SPI: not
  enough pins for one CS each. Stage 2 adds a CS decoder (74HC138 style).
- **6 ADS131M08** needed (S1..S5 and a spare): out of stock until June 2027.
- **CLKIN**: one 8.192 MHz oscillator shared by the five ADS131M08.
  The Teensy cannot make exactly 8.192 MHz from its clocks.
- **8 kSPS on S3** (and 32 kSPS) works through `AdcScheduler` in the host
  tests (every frame read, no overruns). On real hardware check timing with a
  scope: CS low time and the gap between F DRDY and CS must fit in the period.
- Full-rate raw F data is not written to the SD card yet (the SD logger has
  `rawAdc()` records for this).
- Assumptions (user: nothing is final yet): 12 chips/CS on SPI1, external
  8.192 MHz oscillator, placeholder scaling. Change them here when decided.
- RTD type: PT100 with 430 Ω Rref assumed (set PT1000/4300 Ω in `FrontendConfig`).
- Pin map is a DRAFT: check against the PCU schematic before power-on.

## Bench bring-up

1. One ADS131M08 board: `begin()` must return Ok (ID 0x28xx, all writes read back).
2. Short an input: ~0 V. Feed 12 mA through the shunt: mid-scale value.
   Ratiometric: 2.5 V at the sensor = mid-scale. NTC: 10 kΩ = 25 °C.
3. Pull a loop wire: WireBroken within 1 ms.
4. RTD: 100 Ω resistor = 0 °C; remove it = WireBroken.
5. TC: ice bath ~0 °C; unplug = WireBroken.
