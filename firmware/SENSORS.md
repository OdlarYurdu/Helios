# HELIOS 1 PCU — SPI sensor layer

Code: `firmware/drivers/{ads131m08,adc_scheduler,max31865,max31856,sensor_frontend}.*`,
Teensy glue `firmware/src/sensors_teensy.cpp`, pins `firmware/src/pins.h`,
host tests `firmware/test/test_sensors.cpp` (fake chips, no hardware).

| Bus | Chips | DAQ slots | Rate |
|---|---|---|---|
| SPI (20 MHz, mode 1) | 4 x ADS131M08, own CS + DRDY | S1, S2, S3, F | S: 2 kSPS, F: 32 kSPS |
| SPI1 (4 MHz, mode 1) | 6 x MAX31865 (1 RTD each) | R.0..R.5 | ~50 Hz each |
| SPI1 (4 MHz, mode 1) | 6 x MAX31856 (1 TC each, type K) | T.0..T.5 | ~10 Hz each |

The channel -> chip mapping is read from `kChannels[].daq` in the core.

## How the ADCs are read (AdcScheduler)

After the chips are configured, the main SPI bus belongs to `AdcScheduler`:

1. F DRDY falling edge -> interrupt -> DMA reads F's 30-byte frame (~12 µs at 20 MHz).
2. DMA done -> interrupt -> frame goes into a 512-frame ring buffer, then ONE
   S board whose DRDY is low is read the same way.
3. `loop()` -> `SensorFrontend::poll()` takes frames from the ring, checks CRC,
   decodes and averages them.

So each 31.25 µs F period carries at most F + one S frame (~24 µs). The S
boards keep DRDY low for 500 µs, so all three are read in time. If the F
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
four within 1 s. A missing RTD/TC chip is retried every 1 s.

## Open items (need the team)

- **Scaling is PLACEHOLDER** (`defaultCal()` in sensor_frontend.cpp): 47 Ω
  shunt, divider/Hall gains, vibration gain. The span of each 4-20 mA
  transmitter comes from `range.TAG` in the settings file
  ([docs/LIMITS.md](../docs/LIMITS.md)): `sensorsConfigure()` applies it at boot
  (`defaultCal(ch, limits)`), so it must match the part that is fitted. The
  FT-21 K factor is `flow.ft21_pulses_per_litre` (0 = not fitted).
- **12 chips on SPI1**: one MAX31865 per RTD and one MAX31856 per thermocouple,
  so 12 CS lines (pins 28–38, 40). A 74HC138-style decoder would save pins.
- **CLKIN**: one 8.192 MHz oscillator shared by the four ADS131M08.
  The Teensy cannot make exactly 8.192 MHz from its clocks.
- **32 kSPS on F** works through `AdcScheduler` in the host tests (every frame
  read, no overruns). On real hardware check timing with a scope: CS low time
  and the gap between F DRDY and CS must fit in 31.25 µs.
- Full-rate raw F data is not written to the SD card yet (the SD logger has
  `rawAdc()` records for this).
- Assumptions (user: nothing is final yet): 12 chips/CS on SPI1, external
  8.192 MHz oscillator, placeholder scaling. Change them here when decided.
- RTD type: PT100 with 430 Ω Rref assumed (set PT1000/4300 Ω in `FrontendConfig`).
- Pin map is a DRAFT: check against the PCU schematic before power-on.

## Bench bring-up

1. One ADS131M08 board: `begin()` must return Ok (ID 0x28xx, all writes read back).
2. Short an input: ~0 V. Feed 12 mA through the shunt: mid-scale value.
3. Pull a loop wire: WireBroken within 1 ms.
4. RTD: 100 Ω resistor = 0 °C; remove it = WireBroken.
5. TC: ice bath ~0 °C; unplug = WireBroken.
