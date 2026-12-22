# On-board SD log (PCU)

Source of truth: [`common/include/helios/sdlog.h`](../common/include/helios/sdlog.h).
The Teensy writes it, `helios1-logdecode` reads it; both compile the same file.

## What is logged

| Record | When | Content |
|---|---|---|
| Sample | **every 1 ms** when not SAFE, and for 10 s after returning to SAFE; 50 Hz in SAFE | state, abort reason, T time, outputs, inputs, flags (incl. *limit bypassed*), checks, pump and TVC commands, actuator health and VESC fault codes, group warnings, FT-14 from the LT-06 level, all 78 channel values and status |
| Event | when it happens | every sequencer event (state change, abort, sensor fault …) |
| Command | each command received | ground sequence number, sender IP, command, argument, result |
| Link | once a second | packets good/bad, heartbeats, packets sent/failed, longest heartbeat gap |
| Raw ADC | if the sensor drivers log it | raw ADC codes of one chip, `LogWriter::rawAdc()` |
| Overrun | after records were lost | how many records the full RAM ring dropped |
| Text | rarely | boot and SD messages |
| Limits | at boot, when they change, once a minute | the settings in use: every key, redline (with its states and START hold time), sensor range, pressure reference and nominal band, BYPASS marks (same pages as the protocol) |

About 450 kB/s at 1 kHz (1 GB ≈ 37 min), 23 kB/s in SAFE.

Log format **4** (v0.8, sensor list Rev A): 78 channels, group warnings and
FT-14 in each sample, the Limits records as in protocol v6 (unchanged in v7;
v0.9 adds only new abort-reason and actuator-health values). The channel table
changed, so the decoder reads **only format 4**: decode older logs with the
`helios1-logdecode` of their own release (v0.7.x for format 3).

## How it is written (Teensy 4.1)

- Built-in SD slot, **SDIO** (4-bit, `SdioConfig(FIFO_SDIO)`), not SPI.
- One file per boot: `LOG0001.H1L`, `LOG0002.H1L` …, pre-allocated to 1 GiB.
  The next file is started **only in SAFE**, once the file is half full
  (~19 min at 1 kHz, more than one test from ARM to SAFE): closing a file and
  pre-allocating the next waits for the card, maybe longer than the 57 ms
  watchdog, and in ARMED or READY that would drop the outputs and end the
  test. A longer run writes on past the 1 GiB. In SAFE a watchdog trip only
  latches the outputs off: press S2 WDT RESET (the timing line below shows
  whether the card is that slow).
- Records go into a 128 kB ring in RAM2. `loop()` writes finished 512-byte
  sectors **only when the card is not busy**, at most 4 per pass, so the 1 kHz
  sequencer tick never waits for the card. If the card stalls longer than
  ~0.29 s at 1 kHz, records are dropped and an Overrun record says how many.
- The file is synced once a second, but **only in SAFE and SAFING with every
  output off** (the beacon does not count; `sd_policy.h`). A sync waits for the
  card, for up to 1 s, and the watchdog trips after 57 ms: in ARMED or READY
  that would drop every output at once, without the ordered abort. So after a
  **power cut** in the middle of a test the file reads up to the last sync, in
  SAFE before the ARM; the rest needs `--scan-all` ([below](#power-cut)).
- A card that stays busy for **1 s** while data waits has failed: the log
  stops as for a write error. (A card must finish a write in 0.25 s, SDXC
  0.5 s. Before, such a card counted as working while nothing was written.)
- After a failure the logger closes the file once, in SAFE or SAFING with
  every output off, so what was written before the failure can be read.
- Every 10 s a text record gives the loop timing (since v0.9.11), e.g.
  `timing: tick max 412 us, loop max 2010 us, sd max 1830 us; since boot 0 late ticks, worst gap 1 ms`:
  the longest 1 ms tick, the longest pass of the whole loop (with the
  Ethernet, the slow sensor chips and the SD card; since v0.10.1) and the
  longest SD service call of the last 10 s,
  and from the watchdog kick the ticks more than 3 ms apart and the longest
  gap since boot. An *sd max* near 50 000 us is close to the watchdog
  (57 ms): try another card. Bench check (OPEN_ITEMS 5).
- Other text records, only when there is something to say (since v0.10.1):
  `eth: cable up` / `eth: cable link lost …` / `eth: no link since boot …` and `eth: begin failed …`;
  `can: N received VESC frames lost …`; `adc: N AFE frames and N AD7606 frames
  lost in 10 s …`; `SPI1 lost: …` when a DMA interrupt never came (AFE, RTD,
  thermocouple and load cell channels are *No data* until a restart).
- At boot the first text records say why the Teensy restarted (since
  v0.9.25), from the chip's reset status register: `boot: SRSR 001`,
  `reset: power-on` (normal), or `reset: crash (fault, auto reboot)`,
  `internal watchdog`, `CHIP OVERHEATED (temperature panic)` with
  `boot: WARNING: the last restart was not a plain power-on`. After a crash
  the Teensy's CrashReport follows, one record per line (the code address
  of the fault), then `boot: chip temperature 41.5 C`. A power dip shows as
  a power-on. The console says when the PCU restarted
  ([CONSOLE.md](CONSOLE.md#a-full-test-step-by-step)); this file says why.

## When the card fails (protocol v9)

The firmware reports every tick whether the log is being written
(`sdLogOk()`: card mounted, file open, no write or sync error, not busy for 1 s; such an error stops
the log until the next boot). The PCU then:

| When | Without the log |
|---|---|
| SAFE | ARM is refused (`NoLog`); the console says why |
| ARMED, PRESSURIZE, LOX CHILL-DOWN, READY, TERMINAL | **cold abort** (`SdLogLost`): nothing has burned yet |
| IGNITION, START, MAINSTAGE and after | the burn goes on: a hot abort is a transient of its own, and the console's CSV (50 Hz) is the record; the console logs a warning |

The go/no-go list has an "SD card log" check, and FIRE needs it.

## Power cut

Everything up to the last sync is readable on a PC. Data written after it is on
the card but outside the file size: copy the raw card (`dd if=/dev/sdX of=card.img`)
and run the decoder with `--scan-all` on the image. Every record has a CRC-32 seeded with a
per-boot session id, so stale records from older runs on the same card are
ignored. Use a good card (A1/A2, U3) and format it **FAT32** (≤ 32 GB) or exFAT.

## Decoding

```bash
./build/helios1-logdecode LOG0001.H1L          # -> LOG0001_samples.csv, LOG0001_events.csv
./build/helios1-logdecode --scan-all card.img run7   # raw card image after a power cut
```

`_samples.csv` has one row per logged tick with a column per channel tag and a
`<tag>_status` column (0 OK, 1 wire broken, 2 short, 3 stale, 4 not fitted),
plus `act_health` (act:: bits, see PROTOCOL.md), `vesc1_fault`, `vesc2_fault`,
`group_warn` (bit per redundant group that disagrees) and `ft14_level_lps`
(the LOX flow from the LT-06 fall; compare with the `FT-14` column).
`_events.csv` also has an `actuators,health` row each time the actuator health
changes (in words, e.g. `VESC 1 (LOX pump) fault: FET over temperature`) and a
`limits,in_use` row for each set of limits (file version, CRC, `BYPASS …`).
`_limits.csv` lists every abort limit the PCU used, with `BYPASS` in the last
column for a switched-off one (`limit, low, high, persist_ms, start_ms, …`:
the limit is the group tag for redundant sensors); the decoder also prints
`BYPASS: …` at the end. `_events.csv` writes a disagreeing group and a
FT-14 mismatch in words.
`_ranges.csv` lists every channel's sensor range and nominal band for each set
of limits (`t_s, limits_crc, channel, unit, reference, range_min, range_max,
nominal_low, nominal_high, nominal_states`; `reference` is `gauge` or
`absolute` for pressure channels).
`_raw.csv` is only written if raw ADC records exist.

## Report after a test

```bash
python3 tools/analysis/helios1_analyze.py LOG0007_samples.csv          # -> LOG0007_analysis/
python3 tools/analysis/helios1_analyze.py helios1_20261211_101500_test.csv  # a console recording
python3 tools/analysis/helios1_analyze.py --compare run6_samples.csv run7_samples.csv --out cmp
```

A file that stops in the middle of a test (power lost, card pulled) says so:
**The file ends in MAINSTAGE**, not *the burn ran to its end*. A SAFE recording
made after an abort says that the test **before** it was aborted; the PCU keeps
the reason until the next ARM.

Needs Python 3 with matplotlib (`pip install matplotlib`, or the
`python-matplotlib` package). It writes, in a folder next to the input:

- `report.md`: the result (no abort, or the abort reason, the channel, the
  state, T+ and whether it was a hot abort), how long after the LOX main the
  fuel main closed, the states with their times, mean / min / max / std of
  the chamber pressure (median of PT-28, PT-29-1, PT-29-2, as the PCU votes)
  and the pump speeds in MAINSTAGE (from 0.5 s in), the margin to every
  abort limit in the states where it is checked, closest first, each valve
  and switch with its on / off times from T0, channels that were not
  healthy, warnings, commands (with the sender) and the longest gap between
  console heartbeats;
- `summary.json`: the same numbers for scripts;
- plots: the whole session, then from T-2 s to the end of PURGE: chamber
  pressure with its abort limits, pump speeds and commands, feed pressures,
  temperatures, tank levels, battery. Each has the states shaded and the
  abort marked.

`--compare` draws the chamber pressure and both pump speeds of several tests
against the time from T0, with a table.

The SD log gives the most: every 1 ms, with the events, commands and limits
(`_events.csv`, `_limits.csv` next to `_samples.csv`). A console recording
is 50 per second and has no events or limits, so its report has no limit
margins, commands or heartbeat gaps.

To watch the test again in the console instead: `helios1-ground --replay
LOG0007.H1L` ([CONSOLE.md](CONSOLE.md#replay-of-a-recorded-test)).

The script only reads files; nothing that runs the stand uses it. CI runs it
on four simulator tests each time, and checks the log viewer's numbers
against its own (`tools/ci/sim_toolchain.sh`, see [TESTS.md](TESTS.md)).
