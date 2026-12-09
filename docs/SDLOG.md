# On-board SD log (PCU)

Source of truth: [`common/include/helios/sdlog.h`](../common/include/helios/sdlog.h).
The Teensy writes it, `helios1-logdecode` reads it; both compile the same file.

## What is logged

| Record | When | Content |
|---|---|---|
| Sample | **every 1 ms** when not SAFE, and for 10 s after returning to SAFE; 50 Hz in SAFE | state, abort reason, T time, outputs, inputs, flags (incl. *limit bypassed*), checks, pump and TVC commands, actuator health and VESC fault codes, all 53 channel values and status |
| Event | when it happens | every sequencer event (state change, abort, sensor fault …) |
| Command | each command received | ground sequence number, sender IP, command, argument, result |
| Link | once a second | packets good/bad, heartbeats, packets sent/failed, longest heartbeat gap |
| Raw ADC | if the sensor drivers log it | raw ADC codes of one chip, `LogWriter::rawAdc()` |
| Overrun | after records were lost | how many records the full RAM ring dropped |
| Text | rarely | boot and SD messages |
| Limits | at boot, when they change, once a minute | the settings in use: every key, redline (with its states), sensor range and nominal band, BYPASS marks (same pages as the protocol) |

About 320 kB/s at 1 kHz (1 GB ≈ 55 min), 16 kB/s in SAFE.

Log format **3** (v0.7): the Limits records carry a page kind and the channel
pages (protocol v5). The decoder reads formats 1 to 3; the Limits records of a
format 2 log (v0.6.x firmware) are counted and skipped ("not decoded"), the
samples and events are read as before. Format 1 logs have actuator health
columns of 0.

## How it is written (Teensy 4.1)

- Built-in SD slot, **SDIO** (4-bit, `SdioConfig(FIFO_SDIO)`), not SPI.
- One file per boot: `LOG0001.H1L`, `LOG0002.H1L` …, pre-allocated to 1 GiB
  (a new file is opened when it is full).
- Records go into a 128 kB ring in RAM2. `loop()` writes finished 512-byte
  sectors **only when the card is not busy**, at most 4 per pass, so the 1 kHz
  sequencer tick never waits for the card. If the card stalls longer than
  ~0.4 s at 1 kHz, records are dropped and an Overrun record says how many.
- The file is synced once a second, but **only in quiet states** (SAFE, ARMED,
  READY, SAFING): a sync can block for milliseconds, so it never happens during
  the count, the burn or the shutdown.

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
plus `act_health` (act:: bits, see PROTOCOL.md), `vesc1_fault` and `vesc2_fault`.
`_events.csv` also has an `actuators,health` row each time the actuator health
changes (in words, e.g. `VESC 1 (LOX pump) fault: FET over temperature`) and a
`limits,in_use` row for each set of limits (file version, CRC, `BYPASS …`).
`_limits.csv` lists every abort limit the PCU used, with `BYPASS` in the last
column for a switched-off one; the decoder also prints `BYPASS: …` at the end.
`_ranges.csv` lists every channel's sensor range and nominal band for each set
of limits (`t_s, limits_crc, channel, unit, range_min, range_max, nominal_low,
nominal_high, nominal_states`).
`_raw.csv` is only written if raw ADC records exist.
