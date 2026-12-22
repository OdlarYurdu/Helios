# Changelog

What changed, newest first. Dates are 2026. PR = pull request on GitHub.

Version numbers (from v0.10.0, team decision 17 Dec): the middle number goes
up when an older console, simulator or PCU firmware no longer works with the
new one (protocol, SD log format or settings keys changed): v0.10.0, v0.11.0.
Fixes and additions that keep them compatible raise the last number: v0.10.1,
v0.10.2. Changes are collected under *Unreleased* and released together when
needed, not after every merge.

## v0.10.1 — 21 Dec — Full check: contactors, frozen ADC, SD card wait, console link, AFE boards Rev A.2

Compatible with v0.10.0 (protocol v12, SD log format 4, settings keys
unchanged), but the console **and the PCU firmware** changed: flash the PCU
too.

- **The console follows a PCU restart it could not see.** If the PCU
  restarted within its first seconds, its clock went back less than 1 s and
  the console saw no restart; it kept the old command token until the new
  boot's packet count passed the old one, so ARM, FIRE and the others were
  refused for a few seconds as "an old command". The console now takes the
  token from any packet more than 64 behind the newest (a fiber reorders a
  few at most): that is a new boot. Found in the v0.10.0 full check; the test
  fails on the old rule (`CommandTokenTracker` in `protocol.h`).
- **A21 lost in a burn: the contactors stay closed, the pumps ramp down.**
  With the input stage (A21) not answering, every input reads as off. The
  switch watch aborts as before, but the PCU also took the contactors' aux
  contacts as open: after 200 ms it stopped driving K1/K2, opening them under
  the pump current, and released the pumps. A21 runs from 24V_AUX and +5V,
  not from behind the E-stop, so nothing was really cut. Now the sequencer
  is told A21 is lost (`setInputStageOk`): the contactors stay driven and the
  pumps take the normal 0.4 s ramp-down into the battery. The test fails on
  the old code. (The abort reason is still *safety chain open*, as before;
  the console shows *input stage (A21) not answering* beside it.)
- **A cut seen once stays seen** (v0.10.1 full check, found by Claude and
  five review agents). A real E-stop in a burn, then A21 lost a moment later
  (the contactors breaking the pump current is a likely moment for an I2C
  error): the lost A21 hid the cut again, and the pumps, released at the
  E-stop, were braked into the open contactors (up to 24 krpm asked for
  20 ms after the E-stop). Now a pump released because its battery was cut
  stays released until SAFE or the next ARM. The test fails on the old code.
- **A20 lost: the contactors count as dropped out** (v0.10.1 full check,
  found by the architect agent). A20 and A21 share the I2C bus, so a bus
  fault loses both: DO_EN low opens K1/K2 in hardware, but with A21 lost the
  PCU did not see it and braked the pumps into the open contactors for the
  whole 0.4 s; with A21 answering, for 200 ms until the aux contacts were
  missed (this part was there before). K1/K2 also stayed asked for, so A20
  answering again before SAFING closed them without the pre-charge. Now
  `setOutputStageOk(false)` (A20 lost or the watchdog latch) takes a closed
  contactor for dropped out at once: its pump is released and it is not
  asked for again before SAFE. The test fails on the old code.
- **The console follows a restart in the PCU's first second too.** After 64
  PCU packets or fewer the new boot's first packets look like reordered ones
  and the token rule above passes over them. The PCU's *stale token* answer
  to the console's own command now gives the console the token, so one press
  is refused and the next goes through (it waited for the new count to pass
  the old one). The test fails on the old rule (`CommandTokenTracker::takeAck`).

**Full check of the whole code, 21 Dec** (Claude, 12 review agents and Gemini
4 Helium; every finding checked against the code first). 55 new tests.

*Serious:*

- **Fuse F6 blown in a burn: the pumps ramp down first.** F6 (24V_AUX) feeds
  the aux contacts of both contactors but not their coils. A blown F6 read as
  both contactors dropping out, and after 200 ms the PCU opened them under up
  to 300 A. Now, while IT-36 still shows 20 A or more, the contactor counts as
  closed: abort, normal pump ramp-down, contactors open in SAFING (team
  decision, 21 Dec).
- **AFE boards (A11, A12, A13, A16, A17) Rev A.2.** The BAV99 input clamps sat
  in front of the 1 kΩ filter resistor. A shorted 4-20 mA transmitter could
  push tens of mA into AVDD and lift it over the ADC's 3.9 V maximum. They now
  sit behind the 1 kΩ (4.3 mA). **Do not build Rev A.1.**
- **ADC clock Y1 stopped: the sensors no longer freeze as healthy.** The five
  ADS131M08 answer on SPI with a good CRC without their clock and repeat the
  last reading. A frame with the same eight codes as the last is no longer a
  new sample, so the channels go *No data* after 20 ms.
- **A welded contactor is seen.** K1 or K2 reading closed while the PCU holds
  it open is shown in red (telemetry flag bit 8), refuses ARM, and aborts a
  pre-charge.
- **A slow SD card cannot drop the outputs in ARMED or READY.** The log was
  synced there once a second; a sync may wait up to 1 s and the watchdog trips
  after 57 ms. The logger now waits only in SAFE / SAFING with every output
  off. A card that is busy for 1 s counts as failed, and a failed log is
  closed once so that what it holds can be read.
- **A busy console window does not end a burn.** The link and the heartbeat
  run in their own thread: a slow disk or a heavy redraw stopped the heartbeat
  and the PCU aborted after 250 ms. A window that hangs for 1 s still ends the
  test, because nobody could press ABORT.
- **One dead current read-back chip no longer drops all 16 outputs.** Only the
  output chip decides whether A20 is lost.

*Medium and small:*

- PT-04 or both PT-07 lost in a burn, SHUTDOWN or PURGE: He valve V1 closes at
  once and the vents open once the mains are closed, as for a tank over its
  limit.
- +5V_REF read back off by more than 5 %: the channels on it are *No data*, as
  SENSORS.md said. Until now the nominal 5.000 V was used and they read healthy.
- A VESC that does not answer the fault poll for 1 s has an unknown fault code
  (255): FIRE is blocked, a running burn goes on. Until now it read "no fault".
- FIRE: both PT-07 must be in the band when they disagree (the higher one
  counted); a reading that is not a number is not healthy; a speed sensor
  dropped in SAFE gets a new chance at ARM.
- A20 not answering keeps DO_EN low for the whole 100 ms retry time.
- Console: never uses the laptop's proxy settings for the stand link; takes packets only from its own PCU (a simulator left running mixed
  into the display and the recording); a dead level sensor shows `level ?`, not
  an empty tank; the abort panel names the limit the PCU's vote broke; a
  replayed SD log shows the limits it was made with; the recording has five
  more columns (`act_health`, `vesc1_fault`, `vesc2_fault`, `group_warn`,
  `ft14_level_lps`); a disk that refuses data is reported.
- Log viewer and analysis script: a file that stops in the middle of a test
  says so (it read as a finished burn); a SAFE recording made after an abort is
  not "ABORTED in SAFE"; a CSV without status columns is not "every channel
  healthy"; a half-written last row is skipped; a welded contactor is a
  critical problem.
- `helios1-logdecode` ends with an error when the disk is full or the card
  cannot be read to its end.
- CI: `time_lint.py` and `wiring_check.py` fail when they find nothing to
  check (they passed).
- A lost DMA interrupt no longer holds the 1 kHz loop: the wait for the SPI1
  bus had no end, and the watchdog would have cut every output. After 2 ms the
  AFE, RTD, thermocouple and load cell channels go *No data*, the loop runs on
  and the SD log says `SPI1 lost`.
- After power-on or a chip reset the RTD, thermocouple and load cell chips are
  first read after 250 ms, not before their first conversion; the first
  samples of an ADS131M08 after a SYNC, before its filter has settled, are
  dropped.
- The vote takes the sensor range from the limits file (`range.TAG`), not the
  built-in one, in the PCU, the console and the viewer: with a sensor of
  another range two healthy units could be called *apart*, or two that are
  apart could pass as equal.
- *CAN frame dropped* goes out 1 s after the last drop (it stayed on until a
  restart). Received VESC frames are read straight from the queue; the library
  call skipped some at random.
- SD log: the timing line has the longest pass of the whole loop (`loop max`);
  new lines for the Ethernet link (`eth:`), lost CAN frames (`can:`) and lost
  ADC frames (`adc:`) ([SDLOG.md](docs/SDLOG.md#how-it-is-written-teensy-41)).
- Bench firmware: `wdt trip` says **NO RESULT** when A21 stops answering during
  the test (the latch cannot be read then).
- Console: an event log file that cannot be written is reported once.
- Log viewer: the mean of a channel is over time, not over samples (SAFE is
  logged at 50 Hz, a test at 1 kHz: the test counted 20 times); the same
  refused command again and again is one problem with a count.
- `helios1-logdecode`: a damaged name in the log cannot break the CSV.
- Simulator: LOX and fuel tank each have their own size from the settings file
  (both took the LOX one); a full disk is reported and shows as *SD not OK*.
- GitHub Actions: read-only rights except for the job that attaches the zip to
  a release; the outside Qt action and PlatformIO are pinned.
- Documents corrected: CS_A0 is pin 30, the spare OUT15 is no place for a purge
  valve (the E-stop does not cut it), VESC faults do abort, the SD card times
  (1 GiB = 39 min, ring 0.29 s).

## v0.10.0 — 17 Dec — Protocol v12: one console per test, replay guard, E-stop pump release, I2C budget

Protocol **v12** (console lock and replay guard, below), SD log format **4**
and the settings keys as in v0.9.24. Console, simulator and PCU firmware must
all be this version: a v11 console and a v12 PCU drop each other's packets.
From a long run of the simulator (35 scenarios: every fault, the E-stop and
the switches in every state, packet loss, duplicates, delay, heartbeat gaps,
wrong commands and garbage during a burn, five tests back to back, a second
console, a 20-minute soak) and from failures other Teensy, Qt and Windows
users have reported, checked against this code:

- **The console says when the PCU restarted.** Every PCU packet carries its
  time since boot; when it goes back by more than 1 s (a power dip, a crash, a
  reset) the event log gets an error line. Before, a restart in a test looked
  like a short LINK DOWN and then SAFE with no abort reason. The 49.7-day wrap
  and a delayed packet do not count (`senderRestarted`, tested).
- **The PCU logs why it restarted.** At boot the firmware writes the Teensy's
  reset cause (power-on, crash, internal watchdog, overheating), the
  CrashReport after a fault and the chip temperature to Serial and the SD log
  ([SDLOG.md](docs/SDLOG.md#how-it-is-written-teensy-41)). Before, a restart in
  a test left no trace of its cause.
- **The log decoder on Windows opens paths with ə, ş, ı.** Windows gave
  `helios1-logdecode.exe` such letters as `?` (the narrow `argv` and `fopen`
  use the ANSI code page), so a log under `C:\Users\Həsən\` or in a folder
  named in Azerbaijani was "not found". A manifest now gives it UTF-8; the
  Windows CI writes a file into `Həsən ı ş` to check it.
- **One console per test (protocol v11).** The simulator showed that with a
  second console open, its heartbeats kept the link alive: the main laptop
  froze 1.5 s into MAINSTAGE and the PCU burned on. Now the console whose ARM
  is accepted owns the test until SAFING. Another address's heartbeats are
  ignored, its commands are answered with the new Ack result 7 *not owner*
  (shown in that console's event log), and only its ABORT runs. In SAFING the
  lock is off, so a backup laptop can take over and send SAFE. The SD log
  names each stranger once per lock. Both tests fail on the old code
  ([PROTOCOL.md](docs/PROTOCOL.md#security-model), [CONSOLE.md](docs/CONSOLE.md#backup-laptop-windows)).
- **An old command played back no longer runs (protocol v12).** The
  simulator run replayed a recorded FIRE datagram after a HOLD, and the PCU
  fired again. Now the PCU sends a command token in its telemetry and acks
  and draws a new one after every command; ARM, PRESSURIZE, FIRE, SET STAGE
  and an output ON must carry the current one, or they are refused with the
  new Ack result 8 *stale token* (counted, and in the SD log). ABORT, HOLD,
  SAFE and an output OFF need no token. The first token after power-on is
  random (the chip's fuses and clocks), so yesterday's log cannot be played
  into today's test. A forger who reads the fiber can still copy the token:
  that needs a key ([PROTOCOL.md](docs/PROTOCOL.md#security-model)). The three
  tests fail on the old code; the campaign's replay scenario now passes.
- **E-stop in a burn: the pumps coast, they are not braked.** The E-stop
  and the ARM key open K1/K2 in hardware, but the PCU then ran its normal
  0.4 s ramp-down over CAN: the VESC speed loop brakes, and with no battery
  connected that energy can only go into the VESC's own capacitor bank
  (over-voltage, a known way to kill a VESC). Now a pump whose battery is
  cut (E-stop chain, ARM key, or its own contactor dropped out) gets
  `SET_CURRENT 0` at once and coasts; the other pump still ramps down into
  its battery. Both tests fail on the old code. The contactor itself is fine
  on paper (LEV200: 2000 A break at 320 V; we break ≤ 300 A at 50.4 V).
  Open item 23 lists the VESC settings and the stand test with a scope.
- **A dead I2C bus no longer trips the watchdog.** Teensy's Wire waited up to
  16 ms for a free bus and 50 ms for a transfer; a shorted SDA or a hung
  expander on A20/A21 could hold the 1 ms loop past the 57 ms watchdog, so
  U9 cut every output at once instead of the ordered abort (pumps down over
  CAN, the reason in the log). The A20/A21 transfers are now our own on the
  LPI2C (`firmware/drivers/lpi2c_master.h`): 0.3 ms for a free bus, 1.5 ms
  in all, then a bus reset (9 SCL pulses and a STOP). A dead bus costs under
  4 ms a tick on the PC model; the output stage is reported lost and the
  sequencer aborts (`OutputStageLost`). The SD log gets an `i2c:` line every
  10 s with errors. Bench step 8 in [firmware/BENCH.md](firmware/BENCH.md)
  checks it on the hardware (not tested on a Teensy yet).

## v0.9.24 — 17 Dec — Board schematics, eight timing fixes, clock-wrap tests

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.23. The
Teensy firmware changed (timing fixes below); build the boards from
`hardware/boards/` after the bench checks in its README.

- **Clock-wrap tests and a time / interrupt lint.** The full-checks kept
  finding the same two kinds of bug one at a time (a time stamp compared
  outside a difference, a variable shared with an interrupt); now each kind
  is checked everywhere on every push.
  - Time-shift tests (`tests/plant/time_shift.h`): the whole console-driven
    run (pre-charge, countdown, burn, safing, heartbeat loss), the burn through
    CAN and PWM (VESC time-outs), the pump speed inputs, the sensor layer (stale,
    chip reset, AD7606, DMA bursts, dead DRDY), the I/O stages and the watchdog
    run from clock 0 and again with `millis()` (49.7 days) or `micros()`
    (71.6 minutes) wrapping inside them; every millisecond must match. Ten
    planted time bugs (`now >= last + T` in the heartbeat, telemetry,
    pre-charge, VESC, output verify, ADC stale, DMA poll, pulse, watchdog
    code) each failed at least one of them.
  - `tools/ci/time_lint.py` (CI, with `--selftest`): raw time-stamp
    comparisons, ms/µs mixes, signed time differences, 8/16-bit stamps, a
    stamp compared with 0, and members written on an interrupt path (from
    `attachInterrupt` and the DMA callbacks into the drivers) that are not
    atomic. A deliberate case carries `time-ok:` / `isr-ok:` with the
    reason: the signed pulse age, `AdcScheduler::current_` and the two
    DMA rings.
  - Found and fixed: the SD log's first Link record came at a time that
    depended on how long `setup()` took (`lastStatsMs_` started at 0 with no
    "started" flag); the +5V_REF reading counted as invalid for one tick
    when its sample came in the millisecond the clock read 0
    (`refLastMs_ != 0` meant "seen"). Each has a test that fails on the old code.
- **Board schematics: every custom board, part by part** (`hardware/boards/`,
  [README](hardware/boards/README.md)). A5 PCU carrier, A20, A21, the AFE
  boards (one PCB, populations for A11 / A12 / A13 / A17; A16 differential),
  ET-36, A18 (+ R70 / R71), A14, A15, A19, U7, Y1, PS3: every resistor,
  filter, clamp, pull-up / pull-down and decoupling capacitor with value,
  rating and package, a PDF and a parts list per board. Written by
  `tools/boards/boards.py`; CI (`--check`) holds each board's connector pins
  to its block in the system netlist and, on A5, every pin of the ten PCU
  blocks to the same net as the system schematic. Found while drawing them:
  - A20: after a reset the TCA9555 pins are inputs with 100 k pull-ups
    inside, so a TCA9555 reset (brown-out, I2C upset) while DO_EN is high
    would have switched **every output on**; 10 k pull-downs on D0..D15 hold
    them off (and on the buffer outputs for /OE high); the buffers are 74HCT541 at +5V,
    because the BTT6050 ground sits ~0.7 V above board ground.
  - PS4: a bare B0505S gives up to 6 V at light load, above the ISO1050's
    5.25 V; now B0509S + LP2985-50.
  - A21: WDT_OK (3.3 V logic) was on the 24 V field terminal; it moves to
    the logic cable from A5, and the pulse cable gets a 0V wire.
  - A5: 100 k pull-downs on HS0..HS5 (an unplugged A21 cable counted false
    pulses), pull-ups on DRDY_S / DRDY_S2 / CS_F / CAN1_TX, 33 R source
    resistors on the 20 MHz SPI1 clock and data.
  - AFE: a shorted 4-20 mA transmitter now drives at most ~4.6 mA into the
    ADC clamp (100 R + 100 mA PTC, 330 R AVDD bleeder); the ADC input filter is
    1 k + 1 k / 10 nF C0G as in the ADS131M08 datasheet.
  The system sheets keep Rev B.5 (same pin map); their notes and the PS4
  value follow these changes, and HEL1-ELEC-002 Rev C.5 and the sensor list
  name the new parts.
- **Firmware and sequencer: eight timing bugs found by the hydrogen
  full-check**, each with a test that fails on the old code:
  - Sequencer: START -> MAINSTAGE -> SHUTDOWN on one tick kept the LOX main
    open one tick into SHUTDOWN; SHUTDOWN now also waits for
    `stop.fuel_main_lag_ms` before PURGE when the pumps already read stopped.
  - ADC scheduler: with both DRDY lines dead the fallback reads stopped for
    35.8 minutes when the us clock age wrapped; a DRDY between releasing the
    bus and reading `pending_` started a second, stale burst.
  - Pulse inputs: a pulse edge stamped after the loop read the time showed the
    pump at 0 krpm for that tick; a stop of 71.6 minutes (us clock wrap) now
    starts a new run.
  - VESC: STATUS 4 / 5 (FET temperature, bus voltage) have their own time-out
    and read Stale, not a frozen value as Ok.
  - Output stage: switching an output on again clears its old open-load bit.
- **CI: a repository that is down no longer stops the package install.** On
  PR #79 the Microsoft package repository answered 403, `apt-get update`
  failed and `update && install` skipped the install, so the sanitizers job
  found no Qt and tested nothing. All jobs now install through
  `tools/ci/apt_install.sh`: a failed update is a warning, the install is
  tried up to three times and decides the step.

## v0.9.23 — 16 Dec — Wiring Rev B.5, two sensor driver fixes, ELEC-002 Rev C.5

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.21. The
Teensy firmware changed (AD7606 SPI mode, ADS1220 reset wait, below). v0.9.22
(same commit as PR #78) was released without the version bump: its programs
call themselves 0.9.21. Use v0.9.23.

### HEL1-ELEC-002 Rev C.5 and PS4 in the sensor list (16 Dec)

- **HEL1-ELEC-002 Rev C.5** (EN + AZ, md/docx/pdf) replaces Rev C.4. It records
  wiring Rev B.5: the TT-37 NTC returns on A5 AGND, U2's bus side from PS4,
  the DIO_INT pull-up, and the two driver fixes (AD7606 SPI mode 2, ADS1220
  60 µs wait after RESET). New §0.2 block "Rev C.4 → Rev C.5"; §1, §6.2.1,
  §6.3, §6.3.1 and §11 follow. No pin and no channel changed.
- Links, code comments and the schematic title blocks now name Rev C.5;
  OPEN_ITEMS item 16 keeps only what is still open (remote WDT RESET, the
  shared CAN_GND).
- **Sensor list:** PS4 (isolated DC-DC 5 V → 5 V, 1 W, B0505S-1WR3 class) added
  to the Electronics sheet and to "Changes Rev A", not priced yet; the budget
  totals do not change. `SENSOR_LIST.md` regenerated.

### Wiring schematic Rev B.5 and two firmware fixes (15 Dec)

The schematic was checked net by net against the code (`channels.cpp`,
`pins.h`, `io.cpp`); no pin or channel moves.

- **Pack NTC returns connected.** TT-37-1..4 returned on a label
  (`NTC_AGND`) that reached no board, so A0..A3 would have read 3.3 V: all
  four pack-temperature abort channels Broken wire. Now A5 AGND (pin 45).
- **CAN transceiver bus side from its own isolated 5 V (PS4)**, not from
  ESC 1: one ESC off no longer silences the other (ELEC-002 §11 item 17).
- **10 k pull-up on DIO_INT** (open-drain TCA9555 INT; item 18).
- Bigger text in every sheet; new PDF `hardware/HELIOS1_wiring_schematic_RevB5.pdf`;
  ERC (KiCad 10.0.9) 0 errors, 0 warnings.
- **CI checks the schematic against the code**: `tools/ci/wiring_check.py`
  reads the committed netlist (1351 checks: Teensy pins, every DAQ slot
  through the decoders, A20/A21 maps, nets with only sensors on them, netlist
  up to date with the sheets). The B.4 netlist fails it on NTC_AGND.
- **Firmware: AD7606 on SPI mode 2** (was 3). The AD7606 shifts each bit on
  the SCLK rising edge, so mode 3 read on the edge where the data changes;
  mode 2 reads on the falling edge (as the Linux driver binding). Bench
  check stays (BENCH_LOG 1c).
- **Firmware: ADS1220 waits 60 µs after RESET** before writing its
  registers (the chip ignores commands for 50 µs + 32 clocks). Before, the
  write could be lost and the load cells never come up; the 1 s retry
  repeated the same mistake. The fake chip in the tests now drops commands
  in that window: the test fails on the old code.

### Whole-project check

From a whole-project check (clean build, all tests, sanitizers, the simulator
chain, CI logs, doc links): nothing broken; these small things are tidied.

- **clang-tidy now checks the console, the log viewer and the simulator too**
  (CI job `static-analysis`, after a build with Qt). Before, only the PCU
  core, the firmware drivers and the decoder were checked. Its 14 first
  findings in those programs were not bugs, and are cleared: grid loops count
  steps instead of adding them (no drift off the round numbers), lists are
  sized before they are filled, row numbers are their own `int`.
- **GitHub actions moved to their Node 24 versions** (checkout v5,
  upload-artifact v6, cache v5, setup-python v6, action-gh-release v3): every
  job had warned that Node 20 is going away. Only the runtime changed.
- **Windows build without warnings.** MSVC's advice to use its non-portable
  `fopen_s` / `strncpy_s` is switched off (`_CRT_SECURE_NO_WARNINGS`); two
  locals in the viewer that shared a name with a class member are renamed;
  two test checks of constants are now `static_assert`.
- **Firmware build without warnings.** A key too long for the settings
  file's error message is cut to fit on purpose; the format now says so
  (GCC warned it might be cut). Test `a_key_too_long_for_the_message_is_cut_to_fit`.
  278 tests.

## v0.9.21 — 15 Dec — CI checks the log viewer against a second program

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.20: the
PCU software is unchanged. The viewer, the simulator and the analysis script
changed; the Windows zip has the new viewer.

- **CI checks the viewer against a second program.** New
  `helios1-viewer FILE --json out.json` writes the viewer's key numbers and
  its problem list. `tools/ci/viewer_crosscheck.py` compares them with the
  summary of `tools/analysis/helios1_analyze.py` (written separately) on the
  same log: samples, T0, state times, abort reason, channel and time (to one
  1.5 ms tick), mean Pc (2 %), the closest approach to each abort limit, and
  that the verdict and problems name what happened. CI does it for four
  simulator runs (`tools/ci/sim_toolchain.sh`): nominal, heartbeat loss, and
  two new ones, a 10 s burn the LT-06 LOX level limit aborts and a LOX pump
  overspeed the ST-12 limit aborts (148 checks, all agree). Fed seven kinds
  of wrong viewer numbers, the check failed on each.
- **The analysis report was one sample short at the end of each state.**
  The cross-check found it on its second run: in a nominal test the
  analysis put the LT-06 level's closest approach to its limit at 41.98 %
  above it, the viewer at 41.90 %. The PCU checks the limits before the
  sequencer, so a sample is judged in the state of the sample before it, and
  the first SHUTDOWN sample still meets the MAINSTAGE limits (the viewer
  does this since v0.9.19). `helios1_analyze.py` now does the same.
- **Simulator `--fault NAME`** switches a fault on from the start, for
  scripted runs; a wrong name stops it (exit code 2) before a log is opened.
  `scripted_run.py` has the scenarios `lox-depletion` and `overspeed`.
- **Plots: a limit label near the bottom of a lane stays inside it.** In
  LOG0004 "LT-06 abort below 5" sat on the time axis over "T+1500"; it now
  goes above its line when there is no room below (and below it at the top),
  and the T0 / ABORT labels keep off it.
- **Verdict: "1 more abort"**, not "1 more aborts" (test extended; fails on
  v0.9.20).

## v0.9.20 — 15 Dec — Viewer: the state shows behind the plot lines again

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.19: the
PCU software is unchanged, so only the viewer needs updating.

- **Plots: the coloured state bands behind the lines were gone.** Since
  v0.9.18 each lane's background was painted after the state bands and hid
  them, on screen and in the PDF report (which says "Coloured bands: the PCU
  state"); only the ribbon above the plot still showed the states. The lane
  background is now painted first. Found by the AI army full-check
  (gemini-hydrogen; of its three claims this run, the other two, from gemma,
  were wrong). Test `a_plot_shows_the_state_behind_its_lines` draws a plot
  offscreen and checks the MAINSTAGE part is red (fails on v0.9.19); the
  viewer test program now links the plot widget and runs with Qt's offscreen
  platform.

## v0.9.19 — 15 Dec — Viewer: one row per limit event, nothing drawn over anything

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.18: the
PCU software is unchanged, so only the viewer needs updating.

- **A value swinging around an abort limit is one problem.** In LOG0004 the
  LOX level (LT-06) went over and back across its low limit seven times in
  0.7 s; each swing gave a "came close" and a "crossed" row: 14 of the 26
  problems. Now the time near the limit and over it is one finding per side,
  "crossed … 7 times", with the time over it, the longest crossing in a row
  and the time just inside. Test
  `a_value_shaking_around_a_limit_is_one_problem_not_one_per_swing` (fails on
  v0.9.18).
- **The crossing that aborted the test now says so.** The same row read "over
  it for 99 ms; the limit needs 100 ms in a row to abort (no abort from
  this)" for the crossing that did abort. The PCU checks its limits before it
  changes state in a step and logs the new state, so the sample that trips is
  logged in SHUTDOWN, where the limit is off; the viewer skipped it. It now
  checks each sample in the state the PCU checked it in (the state of the
  sample before): "100 ms in a row … (it did)", critical. Test
  `the_sample_that_trips_an_abort_counts_though_logged_in_the_next_state`
  (fails on v0.9.18).
- **Viewer and PDF report: nothing drawn over anything else.** Seen in a
  real report (LOG0004):
  - A legend of two or three rows was squeezed into 45 % of a short lane and
    ran over the lines and the y numbers (Burn, Pumps, Power, TVC). Now each
    legend gets all its rows and the lines share the height left; only a very
    small window still shortens a legend, by whole rows. The report makes each
    plot tall enough for 70 px of lines per lane.
  - Marker labels close in time (T0 and an abort on the whole-log Tanks plot)
    covered each other. A label now moves to the other side of its line, then
    a row up.
  - The "y = x" label of the X–Y plots sat on its own line. It now sits beside
    the line where the fewest dots are.
  - Long X–Y axis titles are shown whole in a smaller font, else as tag and
    unit, before anything is cut; the report's Time and Channel columns no
    longer break "T+1621.605 s" and "TT-38-CAN".

## v0.9.18 — 15 Dec — Viewer plots that keep up, X–Y plots, PDF report

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.17: the
PCU software is unchanged (nothing in `firmware/` or `common/` changed), so
only the viewer needs updating. The Windows zip has the new
`helios1-viewer.exe`.

- **Log viewer: the plots no longer freeze, say what they show, and the report
  is a PDF.** Reported on Windows: the Plots tab hung while the mouse moved,
  the TVC set most of all, and a plot did not say what depended on what.
  - Speed: one paint of the Burn set took 0.40 s (a 1.5 px antialiased pen is
    Qt's slow path) and every mouse move painted it all again. Now the plot is
    kept as a picture and the mouse redraws the cursor alone: 16 ms for a full
    redraw, 1.6 ms for a cursor move (60 s log, 1600 × 800).
  - TVC: the command was in "deg", ZT-40 in "°", so position and command were
    on two scales in two lanes. Now one unit, one lane. Test
    `every_quick_set_plots_real_series_and_a_command_shares_its_sensor_unit`
    (fails on the old unit).
  - Clarity: each line is named with tag and name above its lane; lanes say
    what they measure ("pressure, bar(a)"); the time axis says from where;
    abort limits read "PT-28 abort below 18.2"; the cursor box gives each
    value with its unit and marks it on its line; each quick set says what is
    on it and what a good test looks like.
  - X–Y plots: one value against another for the time span shown (TVC and
    pumps against their command with the y = x line, thrust against Pc, …),
    dots coloured by state, hover for the time.
  - **Save report (PDF)**: A4 with the result, key numbers, sequence, the worst
    problems, every quick set and the X–Y plots of the burn, every problem,
    abort limit margins and channel statistics. `--report FILE.pdf` writes it
    without a window; CI checks it. HTML is still offered.
  - A darker, flatter look: tabs underlined, the result as a coloured card,
    key numbers with a coloured edge, Save report as the main button.
  Checked under ASan + UBSan (SD logs with and without a burn, an abort,
  console and decoder CSVs). 274 tests in 11 programs.

## v0.9.17 — 15 Dec — Log viewer

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.16: the
PCU software is unchanged (nothing in `firmware/` or `common/` changed), so
only the console and the new viewer need updating; the SD card keeps the
v0.9.16 `config/helios1-limits.txt`. The Windows zip now has
`helios1-viewer.exe`. Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor list Rev A.
273 tests in 11 programs.

- **CI: the console's recorder and the log viewer tests run under ASan + UBSan
  too.** The sanitizer job built without Qt, so those two programs (the only
  ones that need Qt) never ran there although the docs said "every test". Now
  the job installs Qt and runs all 11 programs; the core-only job still checks
  the build without Qt. The test log headers are copied with `memcpy` instead of
  `strncpy` (MSVC warning C4996; same bytes).
- **Log viewer: four wrong reports fixed.** Found by the AI army full-check of
  `viewer/LogData.cpp` (gemini-4-hydrogen found all four, gemini-3.8-flash the
  first; 4 of its 9 claims held, 1 is open, 4 were wrong), each checked here on
  a real log first.
  - Two crossings of a limit less than 1 s apart were added up against the
    persistence ("ms in a row"): two 30 ms crossings of a 50 ms limit showed as
    CRITICAL "(it did)". Now the longest crossing in a row counts; the detail
    gives both.
  - Records lost on the SD card (RAM ring full) were also reported as "PCU loop
    late" for the gap they leave, and every loss was its own finding (10 lines
    for one slow card). Now one finding with the total, and no late loop.
  - The value read at a low-limit abort used the high-side vote: with two
    chamber sensors apart it showed the higher one, not the one the PCU acted
    on. Now the side of the limit that was broken.
  - A console CSV without a START row (link down in that second) said "stopped
    before ignition". T0 now comes from the PCU's time from T0 in MAINSTAGE,
    with a warning that START is missing.
  Tests (each fails on the old code):
  `two_short_crossings_close_together_are_not_an_abort`,
  `lost_records_are_one_problem_not_a_late_loop`,
  `a_low_limit_abort_reads_the_sensor_the_pcu_voted_with`,
  `a_csv_that_misses_start_still_finds_t0_and_the_burn`. 273 tests in 11
  programs.
- **Log viewer `helios1-viewer`.** A new program (in the Windows zip too) to
  look at a test afterwards: open `LOG0001.H1L` from the SD card, a console
  CSV or a decoder `_samples.csv` (double-click, Ctrl+O or drag the file in).
  Summary (how the test ended, hot or cold abort and why, burn time, Pc, pump
  speeds, thrust, the state sequence), every problem found with its details
  (aborts with the channel, value and limit; over and near a limit with the
  persistence; sensor faults; redundant sensors apart; VESC, TVC, valve and
  output stage faults; refused commands with the go/no-go items red then;
  heartbeat loss; records lost; a late PCU loop), zoomable plots with the
  states, the abort limits and a cursor readout, events, channel statistics,
  how close every abort limit came, several tests compared at T0, and an HTML
  report. `--check FILE` prints the same as text. Reads files only, opens no
  network port. [docs/VIEWER.md](docs/VIEWER.md). New test program
  `helios_viewer_tests` (11 tests, logs written by the PCU runtime and the
  stand model, a CSV by the console's recorder). `helios1-logdecode` is a
  command-line tool (it closes at once when double-clicked): README-Windows
  now says so. 269 tests in 11 programs.
- **Console recording: a disk already full when a file is due.** A full disk
  still lets a new, empty file be made; only its header fails. The console then
  logged "Recording SAFE to …" in green every 10 s while nothing was written
  (the header did show `● NOT RECORDING`) and left an empty file each time,
  about 360 an hour. Now the empty file is removed, nothing says "Recording",
  and `CANNOT RECORD: … (disk full?)` is said once. Found by a Gemini review of
  `gui/Recorder.cpp`, checked here against a real full disk. Test
  `a_disk_full_before_the_header_opens_no_file`. 258 tests in 10 programs.

## v0.9.16 — 12 Dec — Valve check-out made safe; the console records everything

Protocol **v10** (one new event code, 14: a v0.9.15 console shows it as
"Event 14"), SD log format **4** and the settings keys as in v0.9.15: the SD
card keeps the v0.9.15 `config/helios1-limits.txt`. Update the PCU and the
console together (the console's two-click rule and recording are in the
console, the valve safety is in the PCU). Wiring Rev B.4, HEL1-ELEC-002
Rev C.4, sensor list Rev A. 257 tests in 10 programs.

- **Valves opened by hand close on ABORT and on a lost link.** In SAFE the
  check-out outputs (V1, V10 …) stayed on after the operator pressed ABORT
  (abort() does nothing in SAFE) and after the console went silent (the
  heartbeat abort is skipped in SAFE); only the VALVES switch or the E-stop
  closed them. Now ABORT in SAFE and heartbeat loss in SAFE switch every
  check-out output off, and so does a 60 s time limit per output (a new ON
  starts it again). New event *ManualOff* (code 14) says which outputs and
  why. Tests `operator_abort_in_safe_closes_the_valves_opened_by_hand`,
  `link_loss_in_safe_closes_the_valves_opened_by_hand`,
  `a_valve_opened_by_hand_closes_by_itself_after_60_s`. TRACEABILITY R-10, R-27.
- **No valve ON without the heartbeat.** SetOutput ON in SAFE while the PCU
  does not hear the console is refused (*interlock*, as ARM), instead of being
  accepted and switched off again 1 ms later. Test
  `no_valve_opens_by_hand_without_a_heartbeat`. TRACEABILITY R-27.
- **Console: a valve ON needs two clicks, at least 0.5 s apart.** Like ARM:
  the first click turns the button amber and asks, a second click 0.5 … 3 s
  later sends it. OFF is one click. A hand that slips onto a valve button
  opens nothing, and a double click or a bounce is not a confirmation: the
  0.5 s rule holds for ARM, PRESSURIZE, FIRE, SAFE and the second click of
  Set too.
- **Console records everything, SAFE included.** Every telemetry packet
  (50 a second) goes to a CSV file from the first packet on: a `_safe.csv`
  (a new one every hour) and a `_test.csv` from leaving SAFE until 10 s after
  SAFE again. The event log goes to an `_events.txt` file. New **Recording**
  tab: the file being written, rows, size, folder, free space, the list of
  files, *Open the recordings folder*, and whether the PCU's SD card is
  writing; the header shows `● REC SAFE/TEST hh:mm:ss` or `● NOT RECORDING`.
  Before, only ARMED … SAFE was recorded and the event log was not saved.
  New test program `helios_recorder_tests` (10 tests). TRACEABILITY R-28.
- **Recording that holds up for days** (found by a long-run check):
  - *fsync every second*: the rows were only handed to the operating system,
    so a power cut could lose more than the last second, as the docs claimed;
    now they are on the disk itself every second;
  - *a full disk is reported*: before, the header kept showing `● REC` while
    nothing was written. Now `CANNOT RECORD: … (disk full?)` in red, `● NOT
    RECORDING`, a new file tried every 10 s, and `⚠ disk almost full` under
    1 GB (test `a_full_disk_is_reported_and_recording_starts_again`);
  - *the PC clock does not matter*: the TEST / SAFE rules used the PC clock,
    so setting it back an hour kept a TEST file open an hour; now they use the
    console's monotonic clock (test
    `a_clock_set_back_does_not_keep_the_test_file_open`);
  - *never overwrites a file*: an existing name gets `_2`, `_3` … (test
    `a_file_is_never_overwritten`);
  - the Recording tab is in two columns, so nothing is cut off on a small
    screen.
- **ADC: a DRDY just after the loop read the clock is not a stall.** In
  `AdcScheduler::service()` the unsigned difference wrapped when the DRDY
  interrupt updated the edge time after `nowUs` was read, and a needless
  polled burst started (harmless: the bus lock kept it from clashing). Test
  `dma_edge_newer_than_the_loop_clock_is_not_a_stall`.

## v0.9.15 — 12 Dec — T0 clock across the millis() wraps

Protocol **v10**, SD log format **4** and the settings keys as in v0.9.14:
a v0.9.14 console works with this PCU, and the SD card keeps the v0.9.14
`config/helios1-limits.txt`. Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor
list Rev A. 242 tests.

- **T0 clock across the `millis()` wraps.** T−/T+ was computed with signed
  ints: a count or burn crossing 2^31 ms (24.8 days powered) overflowed
  (undefined behaviour; UBSan stopped on it, GCC happened to give the right
  number). T0 is now unsigned and T−/T+ the modular difference, right across
  2^31 and 2^32 (49.7 days). New test
  `the_count_and_the_burn_run_through_the_millis_wraps`. 242 tests.
- **Dead speed sensor: decision recorded.** The team confirmed on 12 Dec that
  a dead speed sensor is dropped (as v0.9.14 does), not an abort: D5 in
  TRACEABILITY.md, OPEN_ITEMS 21, SEQUENCE.md. No code change.

## v0.9.14 — 12 Dec — fixes from the outside code review

Protocol **v10** and SD log format **4** as in v0.9.13; no new settings
key, so a v0.9.13 console and PCU still work with these. Copy the new
`config/helios1-limits.txt` to the SD card: its PT-04 and PT-07 limits now
list PURGE (an older file keeps them off in PURGE). Wiring Rev B.4,
HEL1-ELEC-002 Rev C.4, sensor list Rev A. 241 tests.

- **Tank limit in PURGE.** PT-04 / PT-07 above MEOP in PURGE now opens the
  vents and closes He V1, as in SHUTDOWN; before, the limit was off in PURGE
  and the vents stayed shut until SAFING (up to 5 s).
- **Start checks name a sensor failure.** With PT-28 and both PT-29 failed at
  the T+0.3 s or T+1.0 s check, the hot abort now says *no healthy sensor*
  (channel PT-28), not *Pc low*.
- **Dead speed sensor dropped.** A pulse input with no edges reads 0 krpm
  with status Ok. A tach that reads below `pump.stopped_krpm` for 100 ms
  while its partner on the same pump turns (≥ 5 krpm) is now dropped (Stale,
  one SensorFault) and the group runs on the partner, as for any failed unit
  (D5); until SAFE. Before, the safe-side vote took its 0 and the underspeed
  limit stopped the burn. Both reading 0: nothing is dropped.
- **Event queue 32 → 128.** A whole sensor bank failing at once lost most of
  its SensorFault events; now every channel's event fits, with room to spare.
- **Settings file: hex refused.** `0x1A` was read as 26; now a bad number.
- **Settings file: `redline.states` / `redline.bypass`** (no tag between the
  dots) wrote one byte before a stack buffer; now an unknown key. Found by
  the new fuzzer.
- **Fuzzing.** Every decoder of outside bytes (link, limits file, SD log)
  gets fixed-seed mutation tests in ctest (also under ASan/UBSan) and
  libFuzzer targets (`-DHELIOS_FUZZ=ON`, clang); CI job *fuzz* runs each for
  60 s.
- **Console: PCU HEARS NO HEARTBEAT.** Telemetry arriving while the PCU says
  it does not hear our heartbeat (one fiber direction, a laptop firewall) now
  shows in orange in the header and is logged when it changes.
- **Docs:** link security model (no authentication, one console, ABORT
  always runs) in PROTOCOL.md and README; pump overspeed in SAFE explained in
  SEQUENCE.md.
- **CI:** clang-tidy pinned to version 18.

## v0.9.13 — 11 Dec — grace for go/no-go checks in the count

Protocol **v10** and SD log format **4** as in v0.9.12. Flash the Teensy and
install the console from this release together: the new key
`count.check_hold_ms` moves the keys after it (a v0.9.12 console does not
show this PCU's limits). Copy the new `config/helios1-limits.txt` to the SD
card; an older file still loads and gets the built-in 50 ms, unless its
`start.ramp_end_ms` is later than its `start.pc_check2_ms`. Wiring Rev B.4,
HEL1-ELEC-002 Rev C.4, sensor list Rev A. 230 tests.

- **Grace for a go/no-go check in the count.** In TERMINAL a check that goes
  red now aborts once it has stayed red for 50 ms (new key
  `count.check_hold_ms`, 0 .. 200, 0 = at once as before); a short dip, such
  as the fuel line filling when V13 opens, no longer wastes the chill-down.
  At spark-on (T−1.5 s) every check must be green, so the grace never
  reaches IGNITION. The operator switches and the heartbeat keep their own
  immediate aborts. Like every new key, it moves the keys after it: install
  console and PCU from the same release.
- **Settings file:** refused when `start.ramp_end_ms` is later than
  `start.pc_check2_ms` (the pumps would not be at speed when MAINSTAGE and its
  underspeed limits start).
- **SAFING stops an unfinished pre-charge.** An abort while a pre-charge was
  still running opens KP at once; before, with no healthy speed sensor, the
  pre-charge could go on and close K during the 5 s SAFING wait.
- 230 tests.

## v0.9.12 — 11 Dec — steady console numbers

Console and simulator only: the PCU firmware, protocol **v10**, SD log
format **4**, the settings keys, pins and channels are as in v0.9.11, so a
Teensy flashed with v0.9.11 works with this console (flashing v0.9.12 gives
the same firmware). Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor list
Rev A. 226 tests. Abort detection, limit colours, warnings, plot lines and
the recording still take every raw packet: only the numbers on the screen
are steadier.

- **Readable numbers, no lag.** The schematic, the *All channels* table and
  the go/no-go lamps are redrawn 5 times a second with the latest value
  (were 50: every packet). Changes of state, abort, checks, switches,
  outputs and actuator health are still shown at once; abort detection,
  limit colours, warnings, plots and the recording still take every packet.
  The header no longer re-styles its labels 25 times a second. Against the
  simulator the console uses about a third less CPU.
- **Averaged numbers.** Each number shown is the mean of the healthy
  readings since the last redraw (about 10 packets); the plots, the limit
  colours and the recording keep the raw values. A value that rounds to 0
  shows as 0, not -0.0.
- **Digits the sensor can tell, and a dead band.** Pressures to 0.01 bar on
  a 0–10 bar transmitter, 0.1 on 0–40 / 0–60 bar, 1 bar on the 0–400 bar He
  bottle (were 0.01 everywhere under 100); thermocouples to 1 °C, PT100 and
  NTC to 0.1 °C. A number moves only once the mean is a whole step from what
  is shown. Against the simulator in SAFE the numbers change ~100 times a
  minute in all, instead of ~9600.
- **Plot legends** show the same steady number as the rest of the screen
  (were the newest raw sample, so at rest a pump outlet or chamber pressure
  flipped between two values, e.g. 0.0 / 0.1 bar). The plot lines are still
  drawn from every raw sample.
- **Pump speed plot** 0–35 krpm (was 0–70, from the 46 krpm pumps).
- **Simulator:** a stopped pump reads 0 krpm on ST-12 / ST-19, as the pulse
  inputs do (no edges, no speed); before, noise around 0 gave readings down
  to -0.04 krpm.

## v0.9.11 — 11 Dec — VESC offline abort, hold times in ms, SD log and the watchdog

Protocol **v10** and SD log format **4** as in v0.9.10. Still flash the
Teensy and install the console from this release together: the PCU sends
its settings to the console by position in the key list, and the new key
moves the ones after it (a v0.9.10 console would show the propellant
settings shifted). Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor list Rev A.
226 tests. Copy the new
`config/helios1-limits.txt` to the SD card (one new key,
`stop.contactor_open_ms`; an older file still loads and gets the built-in
5 s). A file with `start.pc_check2_ms` above 1000 is now refused.

- **VESC offline blocks FIRE and aborts.** A VESC with no STATUS frame on
  CAN1 for 100 ms counts like a fault code: *Pump controllers OK* red, FIRE
  refused, from TERMINAL on abort *pump controller (VESC) fault or offline*
  (cold before T0, hot in START / MAINSTAGE). Before, only the console
  showed it, and START would have opened the mains onto a pump that never
  turns (the VESC releases its motor after its own 100 ms timeout; with
  OPEN_ITEMS 16 VESC 2 loses CAN together with VESC 1). Same check bit and
  abort reason, so the protocol stays v10.
- **Abort limit hold times count milliseconds, not loop passes.** A late
  loop pass no longer stretches a 10 ms or 50 ms hold time; the vote
  warning (`vote.warn_ms`) too.
- **SD log and the watchdog.** A new log file is started only in SAFE, once
  the file is half full: closing one and pre-allocating the next waits for
  the card, maybe longer than the 57 ms watchdog, and in ARMED or READY
  that would have dropped the outputs and ended the test. Every 10 s the
  log gets a `timing:` line (worst 1 ms tick, worst SD service call, late
  ticks and the longest kick gap since boot): a bench check (OPEN_ITEMS 5).
- **`start.pc_check2_ms` at most 1000:** MAINSTAGE starts at the second
  chamber check, so a later one made a 1 s stage burn longer than chosen.
- **`stop.contactor_open_ms`** (5000): the SAFING wait for the contactors
  when a pump speed sensor has failed was a constant in the code.
- `vesc_can.h` comment brought up to date (the sequencer aborts on VESC
  faults since v0.9.10).
- 226 tests (new: VESC offline, hold time in ms with a late loop, loop
  timing line; limits and SAFING contactor checks extended).

## v0.9.10 — 11 Dec — VESC fault abort, tank overpressure vents, Rev A archive

**Protocol v10** (PCU firmware and console must come from the same release:
flash the Teensy and install the console from this release together).
SD log format 4 and the settings file are as in v0.9.9: the settings file on
the SD card stays. Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor list Rev A.
223 tests.

- **A pump controller fault stops the test** (D2, electronics decision 11
  Dec, HEL1-ELEC-001 §9 row 13): a VESC fault code keeps the new go/no-go
  check "Pump controllers OK" red, so FIRE is refused; from TERMINAL on it
  aborts with the new reason "pump controller (VESC) fault": cold in
  TERMINAL and IGNITION (the mains never open), hot in START and MAINSTAGE.
  Before, it was only shown. The simulator's `fault vesc1 on` shows it.
- **A tank above its limit vents** (D6, HEL1-ELEC-001 §9 row 16): PT-04 or
  PT-07 above MEOP in START, MAINSTAGE or SHUTDOWN closes He valve V1 at
  once and opens both vents as soon as the mains are closed, also through
  PURGE. Before, V1 stayed open and the vents closed until SAFING, 5.4–8 s
  later; in SHUTDOWN after a normal burn the limit did nothing at all.
- D4 (no thrust limit: the Pc upper limit covers it) and D5 (sensor vote)
  kept as they are, recorded as decided. 5 new tests (223 in all).
- **HEL1-ELEC-001 Rev A and HEL1-ELEC-002 Rev A in the repository** (gap G4
  closed): the first drafts as sent (`.docx`) in
  [docs/electronics/original/](docs/electronics/original/), and a copy of
  their text with a status note under each section (in force / partly /
  superseded) and a link to what replaced it. Still in force: ELEC-001 §8
  sequence, §9 safety layers and HOT ABORT, §10; ELEC-002 §4 battery and
  pre-charge, §5.3–5.5, §7 cables. The pump is built in-house at 26 krpm, so
  the motor sections (Lehner, 55 krpm) are superseded.
- **Nine differences from Rev A** (D1–D9 in
  [docs/TRACEABILITY.md](docs/TRACEABILITY.md#differences-from-rev-a),
  OPEN_ITEMS 17–21) for the team to decide: pump outlet limit, VESC fault,
  motor temperature, thrust limit, sensor vote, tank overpressure vents late
  in a burn, purge valve, ignition confirmation, raw SD logging. D2, D4, D5
  and D6 were decided by electronics in this release (bullets above); D1,
  D3, D7, D8 and D9 are still open.

## v0.9.9 — 11 Dec — SD card log rule (protocol v9), traceability, console replay

**Protocol v9** (PCU firmware and console must come from the same release:
flash the Teensy and install the console from this release together).
SD log format 4 and the settings file are as in v0.9.8: the settings file on
the SD card stays. Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor list Rev A.
218 tests.

- **SD card log rule (gap G3, team decision):** without the SD log ARM is
  refused (`AckResult::NoLog`); if the log stops in ARMED … TERMINAL the PCU
  aborts cold (`AbortReason::SdLogLost`); from IGNITION on the burn goes on,
  since a hot abort is a transient of its own and the console still records
  50 Hz. New go/no-go check "SD card log" (`check::SdLog`, needed for FIRE);
  the console greys ARM and says why, and logs a warning if the log stops
  during the burn. `helios1-pcu-sim --no-log` and `fault no-sd on` act like
  a PCU without a card. 4 new tests (218 in all); R-24 in TRACEABILITY.md;
  [docs/SDLOG.md](docs/SDLOG.md#when-the-card-fails-protocol-v9).

- **Gaps G1 and G2 of TRACEABILITY.md closed: 6 new tests, 214 in all.**
  START: an unlit chamber (Pc 1.0 or exactly 2.0 bar) aborts with
  StartPcLow at T+0.300 s with the controlled shutdown; Pc 2.5 or 15.9 bar
  aborts at T+1.000 s; a good start enters MAINSTAGE at T+1.000 s; both
  times follow `start.pc_check1_ms` / `pc_check2_ms`. SHUTDOWN: pump
  commands at half speed after 0.2 s and zero after 0.4 s, PURGE once both
  pumps read stopped; with a speed sensor stuck at full speed PURGE starts at
  `stop.timeout_ms` (3 s) and SAFING opens the contactors after 5 s; PURGE
  opens only the vents for `stop.purge_ms` (5 s). The times from the limits
  file are used. No code change was needed: every time was already right.

- **HANDOFF said "There is no simulator program any more (removed in
  v0.9.0)"**, out of date since v0.9.7: the console's SIM mode went in
  v0.9.0, the PC tool `helios1-pcu-sim` came in v0.9.7. Now says both.
- `tools/docgen/test_map.py --check` also checks the version: HANDOFF (two
  places), the review request and the newest CHANGELOG release heading
  against `project(... VERSION)` in `CMakeLists.txt`.
- **Backup laptop** ([docs/CONSOLE.md](docs/CONSOLE.md)): one console at a
  time, the Windows laptop as a cold spare (10.10.0.3), Windows firewall
  (Private profile, else LINK DOWN while the PCU still hears heartbeats),
  switching over, and a drill with `helios1-pcu-sim --bind`.
- **CI `static-analysis`**: clang-tidy on `common/src`, `firmware/drivers`
  and the decoder, every finding an error (`.clang-tidy` lists the checks
  left out and why). Its findings needed no behaviour change: two casts in
  `ads131m08.cpp` moved (same values), and two `NOLINT`s with the reason
  (`max31856.cpp`, exact division; `types.h`, 16-bit flags).
- **CI `firmware`**: Teensy memory table in the job summary
  (`tools/ci/teensy_memory.py`); fails when less than 32 KB of RAM1 is left
  for the stack. Today: PCU 59.3 KB, bench 93.7 KB.
- **[docs/TRACEABILITY.md](docs/TRACEABILITY.md)**: 24 safety requirements
  (R-01 … R-24; R-24 is the SD log rule above), each with its source (ELEC-001, ELEC-002, memo), the code,
  the PC tests and the bench step or stand check still to do. CI
  (`test_map.py --check`) fails if a test named there disappears. Gaps found:
  G1 the START check at T+0.3 s has no test of its own, G2 no test times
  SHUTDOWN / PURGE, G3 an SD card failing after ARM is a team decision, G4
  ELEC-001 Rev A and ELEC-002 Rev A are not in the repository. G1–G3 are
  closed in this release (bullets above); G4 is still open.
- **[firmware/BENCH_LOG.md](firmware/BENCH_LOG.md)**: the record for each
  bench session (firmware, boards, instruments, each BENCH.md step with its
  expected value and what was measured).
- **Test report** `tools/analysis/helios1_analyze.py` (Python, matplotlib):
  from the decoder's `_samples.csv` or a console recording, a `report.md`
  (result and abort reason, T+, hot or cold, fuel main delay after the LOX
  main, states, MAINSTAGE statistics, margin to every abort limit, valve
  times, sensor health, commands, longest heartbeat gap), `summary.json` and
  plots; `--compare` for several tests. [docs/SDLOG.md](docs/SDLOG.md#report-after-a-test).
- `tools/pcu-sim/scripted_run.py` runs a test on the simulator without the
  console. **CI `linux`** now runs two (nominal; heartbeat lost in
  MAINSTAGE) through SD log, decoder and report, and checks the report: no
  abort / heartbeat abort, hot, fuel main 200 ms after the LOX main.
- **Console replay**: `helios1-ground --replay LOG0007.H1L` (or a console
  CSV) plays a recorded test back through the same screens: schematic,
  plots with limit lines, abort panel, go/no-go, event log with the
  commands the PCU received. Play / pause, 0.25× to 50×, slider, jump to
  T0 − 10 s or abort − 5 s. Opens no network port, every command button
  off, nothing recorded. `--at S --screenshot F.png` for report pictures;
  CI replays the heartbeat-loss log and keeps the picture.
  [docs/CONSOLE.md](docs/CONSOLE.md#replay-of-a-recorded-test).
- **PROTOCOL.md said "Protocol version (now 7)"**; it is 8 since v0.9.1.
  `test_map.py --check` now compares PROTOCOL.md, SDLOG.md and
  `scripted_run.py` with `kProtocolVersion` and `kLogFormatVersion`.

## v0.9.8 — 11 Dec — abort-reason tests, sanitizer CI, sensor list Rev A

Firmware behaviour, console, protocol **v8**, SD log format **4** and the
settings file are as in v0.9.7: the settings file on the SD card stays.
Wiring Rev B.4, HEL1-ELEC-002 Rev C.4, sensor list Rev A. 208 tests.

### Third outside look (11 Dec): tests, CI, open items

- **Six abort reasons had no test of their own**: the code handled them but
  no test made them happen and checked the reason. New tests in
  `tests/test_main.cpp`: operator ABORT in MAINSTAGE (hot abort, LOX main on
  the next tick, fuel main 200 ms after the abort) and in SAFE (changes
  nothing); ARM key off; VALVES switch off (only from PRESSURIZE on); IGNITER
  switch off in TERMINAL; a go/no-go check going red in the count
  (`FireCheckFailed`); LOX pump never cold (`ChilldownTimeout`, 300 s). Each
  checks that the igniter and the main valves never opened where that
  applies. 201 → **208 tests**.
- **[docs/TESTS.md](docs/TESTS.md)**: what each of the 9 programs covers,
  every abort reason with the tests that assert it, all test names, and
  what the tests cannot show (real chips, Teensy timing, analog front end,
  real numbers, the console screens). The tables are generated by
  `tools/docgen/test_map.py`; with `--check` (in CI) it fails when an abort
  reason has no test, when README / HANDOFF / the review request give
  another test count, or when the page is out of date.
- **CI**: new `sanitizers` job, every test again with AddressSanitizer +
  UndefinedBehaviorSanitizer (any finding fails the job; clean today). Test
  results kept as JUnit XML (`test-results-linux`, `test-results-sanitizers`).
- **[OPEN_ITEMS.md](docs/OPEN_ITEMS.md)**: a status for each item (Numbers,
  Parts, Bench, Calibrate, Decision) with what closes it; no item waits on
  missing software.
- `limits.cpp`, settings-file writer (comment line with a group's members):
  `snprintf` returns the length it wanted, so a group list longer than the
  64-byte buffer would have pushed the write position past its end. Cannot
  happen with today's tags (longest list about 45 characters); now bounded
  anyway. The written file is the same (test
  `committed_example_file_matches_built_in`). Found with clang-tidy; its
  other findings were checked and need no change (enum casts from a byte
  are valid for `uint8_t` enums and already handled as unknown).

### Sensor list Rev A (11 Dec), documents only

- **Sensor list Rev A** in [`docs/sensors/`](docs/sensors/): the team list of
  1 Dec (titled Rev B there) brought in line with wiring schematic Rev B.4,
  HEL1-ELEC-002 Rev C.4 and the software, and renamed **Rev A** so that each
  document has its own letter: sensors A, schematic B, electronics document
  C. Workbook `HELIOS1_SensorList_RevA.xlsx` (47 changes, each in the sheet
  *Changes Rev A*: pump 26 krpm, PT-28 absolute PAA-21Y, AD7606 ±5 V /
  20 kSPS, ET-36 AMC1311B, LP-06 diodes, ZT-40 and the VESC channels, the
  Rev B.4 parts not priced yet, the channel tags of every ID) and
  `SENSOR_LIST.md`, generated by `tools/docgen/sensor_list.py`, which also
  checks the list against the 78 channels of `channels.cpp`.
- The originals as received in `docs/sensors/original/`: the 1 Dec list,
  the 15 Nov memo "Electronics: sensors and communication" and the AZ
  research report on models, suppliers and prices; `docs/sensors/README.md`
  lists what in them is out of date.
- "Sensor list Rev B" is now "sensor list Rev A" everywhere outside this
  changelog (code comments, docs, HEL1-ELEC-002 Rev C.4 EN + AZ rebuilt, the
  11 schematic sheets). Older entries below keep the old name: it is the
  same list.
- Consistency check (11 Dec): the schematic title blocks and two notes still
  gave the pin map as "HEL1-ELEC-002 Rev C.3 sec. 6.3": now Rev C.4. In the
  workbook two notes of 1 Dec (65k rpm = 1,083 Hz; sample at >= 32 kSPS)
  stood next to their Rev A replacement: removed, and the legend says the
  two units are voted, not averaged. HANDOFF §6 and the review request list
  `docs/sensors/`. Also checked: every Markdown link (19 files), test count
  201 everywhere, the list ranges against `channels.cpp` (the differences
  are units or wider display ranges), netlist unchanged.
- Schematic Rev B.4: text only. The title-block note said "pairs with
  HEL1-ELEC-002 Rev A and Sensor list Rev B"; now Rev C.4 and Rev A. The
  netlist is the same before and after (compared); PDF exported again.

## v0.9.7 — 11 Dec — PCU simulator, pulse noise filter, HEL1-ELEC-002 Rev C.4

Protocol **v8**, SD log format **4** and the limits keys as in v0.9.6: the
settings file on the SD card stays. Wiring Rev B.4. The Windows zip now
also holds the PCU simulator (`helios1-pcu-sim.exe`).

### Second outside look (11 Dec)

- **Pulse inputs, noise on a stopped pump:** with the v0.9.6 median, two
  noise edges on a stopped pump (a contactor closing, the igniter spark)
  still gave one short period and so a speed (0.5 ms apart = 120 krpm),
  held for 200 ms: enough for the 10 ms overspeed limit, which is active
  in every state. And after a stop, one noise edge brought back the old
  run's periods (a stopped pump read 26 krpm). Now: edges under 200 µs
  apart are dropped; after 200 ms without an edge a new run starts and the
  old periods are never used; no speed before 4 edges (3 periods). The
  edge logic moved from the interrupt into `PulseSample::edge()`, so the
  host tests drive the same code. 1 new test, the pulse tests now feed
  real edges.
- Console, **All channels**: the VESC channels showed "CAN 2" in *Wired to*
  (CAN2 is reserved); now "VESC 1" / "VESC 2" (both on the CAN1 bus).
- README: the diagram shows the pulse inputs going to Teensy timer pins
  (not over I2C, like the switches); two sentences reworded.
- Open item 16 / HANDOFF 17: the second option for CAN, one isolated
  transceiver per VESC (CAN1 + CAN2), which also keeps the two motor
  strings apart.
- Checked and already done in v0.9.6 (the review read the v0.9.5 zip):
  contactor watch, sliding RMS, OUT15 note, open load, InputStage, repeated
  commands, the ambient check, ADS1220 scale, stale comments. Not taken:
  TPS3431 SET0 (no such pin), current through CAN_GND (no second path).
- 201 tests.

### README for an outside reader

- README shortened (248 → 176 lines) after an outside reading: status in
  plain words, a **Try it without hardware** block (simulator + console),
  a Mermaid **system overview** (PCU, buses, VESCs, watchdog, operator box)
  with the bus table, the safety layers, an MIT badge.
- The 16 open items moved to [docs/OPEN_ITEMS.md](docs/OPEN_ITEMS.md)
  (README keeps a 3-line summary); the step-by-step test and "how the
  console shows a problem" moved to [docs/CONSOLE.md](docs/CONSOLE.md).
- New screenshots, taken with the console against `helios1-pcu-sim`: a
  10 s burn in MAINSTAGE and the Pc floor abort (the old ones were from the
  v0.8 desk model).
- The Windows zip also holds `helios1-pcu-sim.exe`; README-Windows says
  how to try it.
- Simulator: the model's tanks take `tank.lox_litres` from the settings
  file, so the console's burn-time estimate and the FT-14 / LT-06 check
  agree with the model (with `tanks 9` alone the console still assumed
  6.6 L and warned).

### PCU simulator

- New PC tool **`helios1-pcu-sim`** ([docs/PCU_SIM.md](docs/PCU_SIM.md)): the
  PCU's own code (sequencer, link runtime, SD log writer) with the stand
  model of the tests in place of the hardware. The console connects with
  `--pcu 127.0.0.1` and runs the whole sequence; switches (E-stop, ARM,
  VALVES, IGNITER) and the 13 model faults are set in the simulator's
  terminal. The protocol has no simulator command and the console is
  unchanged; the simulator listens on 127.0.0.1 only, so it cannot answer
  in place of the real PCU. It writes the SD log the PCU would
  (`helios1-logdecode` reads it). Checked end to end: a 3 s burn from SAFE
  to SAFE over UDP (Pc 20 bar(a) in mainstage), E-stop abort from ARMED.
  The v0.9.0 decision stands: no simulator inside the console or the firmware.

### HEL1-ELEC-002 Rev C.4

Documents only; software v0.9.6 and wiring Rev B.4 unchanged.

- **HEL1-ELEC-002 Rev C.4** (EN + AZ, md / docx / pdf) replaces C.3: §0.2
  table C.3 → C.4; decisions 14–16 (contactors watched until SAFING, no
  valve on a 24V_AUX output, the two motor strings share CAN_GND); §6.2.1
  RMS every 10 ms; §6.4 OUT15 not cut by the E-stop, open load only on live
  outputs; §6.5 pulse median and the K1 / K2 aux watch; §6.6.1 the TPS3431
  has no SET0; §6.6.3 and open item 4 a filter for a remote WDT RESET; new
  open items 16 (Pc check at T+1.0 s, P1 / P2), 17 (CAN power, EL),
  18 (DIO_INT pull-up, EL).
- Pc check: raising `start.pc_check2_bar` to the 18.2 bar floor was tried
  and dropped. In the stand model Pc is still rising at T+1.0 s, and the
  floor's 20 ms hold lets a slower start through (fuel pump at 24 krpm:
  18.1 bar at T+1.0 s, 18.2 about 15 ms later). Kept at 16; open item 16.
- References to Rev C.3 in the code comments, README, HANDOFF, the review
  request and `build_docs.sh` now say Rev C.4.

## v0.9.6 — 11 Dec — outside review: contactor watch, sliding RMS; ERC on Rev B.4

Protocol **v8**, SD log format **4** and the limits keys as before: a v0.9.5
console works with a v0.9.6 PCU and the other way round, and the
`config/helios1-limits.txt` on the SD card stays (unless it has a pressure
limit the new ambient check refuses: the PCU then says which line). Wiring
Rev B.4 and HEL1-ELEC-002 Rev C.3 are unchanged.

### ERC report for wiring Rev B.4

- KiCad 10.0.8 ERC (`kicad-cli sch erc --severity-all`) on Rev B.4:
  **0 errors, 0 warnings**, all 11 sheets. Reports committed in
  `hardware/wiring/erc/`. No global label is used only once (KiCad skips
  that check by default; checked by script). All symbol pins are passive,
  so ERC covers connectivity, not drivers.
- HEL1-ELEC-002 Rev C.3 (EN + AZ), HANDOFF and `README_EasyEDA.txt` say so;
  open item 13 keeps only the IEPE datasheet and divider work.
- Full check (11 Dec): fresh build with `-Wall -Wextra -Wpedantic -Wshadow
  -Wconversion`, all 9 test programs also under AddressSanitizer and
  UBSan, clang-tidy (`clang-analyzer-*`, `bugprone-*`), the schematic
  netlist against `pins.h` and against the pin table of HEL1-ELEC-002 §6.3
  (all 42 pins match), every relative link in the Markdown files.
- **MAX31856 fix:** the thermocouple and cold-junction readings ignored the
  unused low bits only by dividing, and C++ division rounds toward zero, so
  a negative reading with those bits set came out 1 LSB too warm
  (0.0078 °C TC, 0.0156 °C CJ). The bits are now cleared first; 4 new checks.
- Console: two `qint64` → `double` conversions made explicit (no change).
- Stale text: README said wiring Rev B.3 for the firmware, HANDOFF said
  "state as of v0.9.0", LIMITS.md said the AFE parts are from Rev B.2.
  The original Azerbaijani Rev C is no longer asked for: Rev C.3 AZ is the
  one to use.

### Full check, outside review (11 Dec)

Another AI checked the repo with `docs/REVIEW_REQUEST_AZ.md`. Each finding
was checked against the code, the netlist and the datasheets. Protocol **v8**,
SD log format **4** and the limits keys are as before (one new cross-check).

- **Contactor watched for the whole run:** after the pre-charge the K1 / K2
  aux contact was never read again, so a contactor that dropped out in
  ARMED … READY left *pre-charge* green and FIRE allowed. Now an aux contact
  open for `precharge.contactor_confirm_ms` (200 ms; shorter chatter is
  ignored) aborts with *contactor failed* (hot abort in START / MAINSTAGE),
  and that contactor is no longer driven, so it cannot close again onto an
  empty ESC bank. 2 new tests (fail on the old code).
- **Dynamic RMS slides:** the 50 ms RMS of PT-28D, VT-33, VT-12/19 was
  computed in fixed blocks, so the 20 ms VT-33 limit saw a burst up to
  50 ms late. Now 5 blocks of 10 ms, a new RMS every 10 ms. 1 new test.
- **Pulse inputs:** speed from the median of the last 5 periods; one noise
  spike (two short periods) can no longer show as an overspeed. 1 new test.
- **Repeated command datagram:** answered again with the first Ack, not run
  twice (same sender, sequence number, command and argument within 2 s).
  ABORT always runs. 1 new test.
- **Open-load report** only for live outputs (DO_EN not held by the
  watchdog latch, 24 V supply on): a valve with its VALVES switch off is no
  longer reported "open". 1 new test.
- **Limits file:** a pressure limit the ambient correction would hide is
  refused (a low limit under `ambient.bar_a` on a gauge sensor of a bar(a)
  channel, e.g. `redline.PT-11.low = 0.9`). 1 new test.
- Small: ADS1220 scale uses 2²³ (was 2²³ − 1, 0.12 ppm); `InputStage::begin`
  marks the stage lost until a first read works; OUT15 documented as not cut
  by the E-stop (never a valve); stale comments (5 ADCs, 7 RTD, 8 TC, ZT-40 on
  the AFEs, ELEC-002 Rev C.3); bench `watch` example tag.
- Not taken: TPS3431 "SET0" (the part has no such pin: 8 pins VDD, CWD, EN,
  GND, SET1, WDI, WDO, ENOUT); "tens of amps through CAN_GND" (the two motor
  strings share CAN_GND, but there is no second path, so no current).
- New open items (HANDOFF §5, 16–18): Pc check 16 bar vs the 18.2 bar floor
  (P1/P2), CAN bus side powered from VESC 1 only (EL), DIO_INT pull-up and a
  filtered remote WDT RESET (EL).
- 200 tests; strict-warning build and ASan + UBSan clean.

## v0.9.5 — 11 Dec — AD7606 CONVST on a PWM pin (wiring Rev B.4)

Protocol **v8**, SD log format **4** and the limits keys as before (the
committed `config/helios1-limits.txt` changed in its comments only).

- **Critical fix: the AD7606 never converted.** FAST_CONVST was on Teensy
  pin 30, which has no PWM on the Teensy 4.1 (`pwm_pin_info[]` in the
  Teensy core is empty for pins 30–32), so `analogWrite()` did nothing and
  every D channel — VT-33 (abort), PT-28D, VT-12/19 and the IEPE bias —
  would have stayed *stale*. Host tests use fake chips and the Teensy build
  compiles, so only the bench would have shown it. Wiring Rev B.4 swaps
  pins: **FAST_CONVST → 28** (FlexPWM3_1_B), **CS_A0 → 30** (plain GPIO).
  Pin 29 (CS_A1) shares FlexPWM3 submodule 1 and must stay a GPIO.
- `pins.h`: `isPwmPin()` from the Teensy core table and `static_assert`s on
  CONVST and the servo pins, so this cannot come back silently. A new test
  includes `pins.h` and checks that pins 0–41 are each used exactly once.
- **Wiring Rev B.4, A20:** the 74HC541 /OE is active low; DO_EN_HW went
  straight to it, so the outputs would have been off in normal work and
  live after a watchdog trip. Now /OE = NOT DO_EN_HW (U4 74LVC1G04, 10 k
  pull-up on /OE). Firmware unchanged; `ACTUATORS.md` updated.
- PT-28D / VT-33 names now say the full scale is a peak (69 bar pk,
  500 g pk); values stay rms. New open item: VT-33 crest factor.
- Stale comments fixed: "CAN2 = VESC 2", the bus plan in `channels.h`,
  ET-36 live zero and the 5:1 +5V_REF divider in `sensor_frontend.h`,
  "Rev B.2" in driver headers. The enum casts flagged by clang-analyzer are
  well defined (uint8_t-based enums; unknown values are answered or shown);
  commented.
- **HEL1-ELEC-002 Rev C.3** (EN + AZ, md / docx / pdf): §6.3 pins 28 / 30
  and CAN2 RX / TX (pin 0 = CRX2, pin 1 = CTX2; the document had them the
  wrong way round), §6.4.1 the A20 buffer enable, decisions 12 and 13, open
  items 14 (VT-33 crest factor) and 15 (bench check of CONVST on pin 28).
- 193 tests.

## v0.9.4 — 11 Dec — IEPE bias read-back (wiring Rev B.3)

Protocol **v8** and SD log format **4** as before. Copy the new
`config/helios1-limits.txt` to the SD card (three new keys; an older file
still loads and gets the built-in values).

- **Wiring Rev B.3:** R70 / R71 (470 kΩ / 100 kΩ 1 % + 100 nF, ~1/6) take
  the DC bias of PT-28D and VT-33 at the A18 terminal to the spare AD7606
  inputs V7 / V8 (D.6 / D.7). The IEPE output is AC-coupled, so before this
  a cut or shorted cable read 0 rms and looked healthy.
- **Firmware:** the frontend averages every AD7606 input over the 50 ms
  window; bias = D.6 / D.7 mean ÷ `dyn.iepe_bias_divider` (0.162: 100 kΩ ∥
  1 MΩ AD7606 input over 470 kΩ; measure on the bench). Below
  `dyn.iepe_short_below_v` (3 V) → *Short*, above `dyn.iepe_open_above_v`
  (20 V; open = 24 V compliance, ~22–23 V) → *Broken wire*. Both
  PLACEHOLDER until the sensor datasheets (bias typ. 8–12 V); 0 turns a
  check off; the file is refused unless short < open. VT-33 is an abort
  channel, so a bias fault blocks FIRE (`SensorsOk`).
- **Bench `status`:** prints both bias voltages with OK / SHORT / OPEN.
- **Console:** the bus text of VESC 2 said "CAN2"; both VESCs are on CAN1.
- **Docs:** AD7606 range is ±5 V (RANGE pin low): `HANDOFF.md` and
  `SENSORS.md` said ±10 V. SENSORS, LIMITS, BENCH, HANDOFF updated.
- 192 tests (new: IEPE bias short / open / window / file values; bench
  status; limits cross-check; CAN bus text).
- **HEL1-ELEC-002 Rev C.2** (EN + AZ, md / docx / pdf) replaces C.1: the
  live-zero rule (decision 10) is corrected — VT-33 / PT-28D are covered by
  the bias read-back, IT-36 reads 0 A with its supply lost and is not
  detected yet (open item 12); DAQ map D.6 / D.7; AD7606 8/8; open item 13
  (bias thresholds, divider, KiCad 9 ERC on B.3). `build_docs.sh` and
  `md2docx.js` take the revision from the file name.

## v0.9.3 — 10 Dec — HEL1-ELEC-002 Rev C.1, bench watchdog test, ET-36 live zero

Protocol **v8** and SD log format **4** as before: a v0.9.2 console works
with a v0.9.3 PCU. Copy the new `config/helios1-limits.txt` to the SD card
(one new key, `batt.broken_below_v`; an older file still loads and gets the
built-in 30 V).

- **HEL1-ELEC-002 Rev C.1** in [`docs/electronics/`](docs/electronics/):
  English and Azerbaijani, Markdown source + Word + PDF, rebuilt by
  `tools/docgen/build_docs.sh`. The channel table is generated from
  `channels.cpp`, so the document and the code cannot drift. The team's
  Rev C is kept as received in `docs/electronics/original/`.
- Rev C → C.1 corrections: ET-36 fault detection (below), the power-on
  check of the U9 latch, and §7.5 step 7 rewritten around the new bench
  command.
- **ET-36 live zero:** the divider taps the pack after its fuse and before
  K1, so a healthy 12S pack never reads under ~36 V. Below
  `batt.broken_below_v` (30 V) the channel is `Broken wire`: broken divider
  wire, unplugged pack or blown fuse. Before, 0 V read as a healthy value
  (only < −0.02 V, the AMC1311B fail-safe, was a fault). An unhealthy ET-36
  blocks FIRE (`SensorsOk`).
- **Bench firmware `wdt` / `wdt trip`:** shows the U9 latch (WDT OK) and
  the kick counters; `wdt trip` holds the U3 kicks until WDT OK goes off,
  prints the time, kicks again and switches everything off, so nothing
  comes back after S2. No trip within 500 ms = `FAIL`. Refused while A20 or
  A21 does not answer or the latch is already tripped.
- Docs: `BENCH.md` step 7 and 11 inputs; "Rev B.2" in the comments that
  describe the current wiring; 191 tests.

## v0.9.2 — 10 Dec — schematic passes KiCad 9 ERC

Schematic and docs only: the firmware and the console are the same as
v0.9.1 (protocol **v8**, SD log format **4**, same limits file). A PCU on
v0.9.1 works with a v0.9.2 console and the other way round.

- KiCad 9 ERC (`kicad-cli sch erc --severity-all`) on Rev B.2 found 0
  errors and 16 warnings: on sheet PCU, local labels with the same name as a
  global label (`DO_EN`, `CS_A0..A3`, `CAN1_TX/RX`, `ETH_*`, ...). The 21
  local labels are global now. Netlist compared before and after: the same
  connections. ERC now: **0 violations**.
- The 9 sensor tags that end in a letter (PT-28D, IT-36-1A/1B/2A/2B,
  ET-36-1A/1B/2A/2B) are kept: KiCad 9 does not count them as errors
  (only KiCad 7's netlist export warns).
- A20 IS zener: **BZT52C5V6 in SOD-123** (370–500 mW; alternative
  MMSZ5232B) instead of BZX84C5V6 in SOT-23 (250 mW). In a switch fault the
  zener carries ~35 mA at 5.6 V = 0.20 W, continuously: too close to the
  SOT-23 rating. Leakage ≤ 1 µA at 2 V (≤ 1.2 mV on the 1.2 kΩ).
- `.gitignore`: KiCad `*.kicad_prl`, backups, `erc.rpt`.

## v0.9.1 — 10 Dec — wiring Rev B.2: watchdog latch, A20 current-sense clamp

Protocol **v8** (one more actuator bit and one more input; the layout is the
same), SD log format **4**. Flash the PCU and install the console from the
same release, and copy the new `config/helios1-limits.txt` to the SD card
(only `io.is_amps_per_volt` changed: a v0.9.0 file still loads, but keeps the wrong 1.87).

Wiring (schematic Rev B.2, after a review of Rev B.1):
- **Watchdog U3**: TPS3431 with CWD = 100 pF C0G: **57–69 ms** timeout. The
  10 ms of ELEC-002 §6.6 cannot be set on this part (100 pF is its minimum);
  the electronics team must change the spec. **SET1 = DO_EN**: the watchdog
  only runs while the firmware enables the outputs, so a slow boot (SD,
  Ethernet) never trips it.
- **U9 watchdog latch** (74LVC1G74 + 74LVC1G08): WDO clears it, DO_EN_HW =
  DO_EN AND Q. WDO lets go after ~200 ms, the latch does not: the outputs
  stay off until **S2 WDT RESET** (new push-button on the PCU box) or
  power-off. A frozen loop can no longer switch the valves on and off.
- Q = **WDT_OK → A21 IN10** (3.3 V logic, pull-down: a cut wire reads as
  tripped).
- **A20 IS protection**: a switch fault drives 6–40 mA into IS (7–48 V on
  1.2 kΩ: far above the ADS7828 input). Now per channel a 5V6 zener, 10 kΩ
  series, BAT54S clamp to 3.3 V / 0 V and 100 nF, plus a 680 Ω bleeder on
  A20 +3V3 (the LDO cannot sink the clamp current).
- ERC hygiene: `-15V_A`, `MON_5V`, `MON_24V`, `SPI0_MOSI` were labels on a
  single pin; they are no-connect flags now.

Firmware and core:
- Input 10 **`WDT_OK`**. Low → `act::WdtLatched` (bit 15), DO_EN held low
  (`OutputStage::hold`, which also stops U3), and the sequencer treats it
  like a lost A20: a running test aborts (`Output stage lost or watchdog
  latched`), ARM is refused. After S2 the outputs come back as the sequencer
  wants them.
- DO_EN goes high from `loop()` only (the first `OutputStage::service()`),
  after the watchdog kicking has started.
- **`io.is_amps_per_volt` 1.87 → 1.25**: BTT6050-1ERA k_ILIS is 1500 typ
  (the 2240 used before was wrong). `io.is_fault_v` 2.4 V now means *a switch
  fault or ≥ 3 A*.
- Tests: watchdog model is the TPS3431 (57 ms shortest, latching), slow boot
  with DO_EN low, 40 ms stall; `OutputStage::hold`; `outputStageUsable`.
  188 tests.
- README open item 7: the *ADS131M08 out of stock until June 2027* note was
  never checked; DigiKey US listed the TQFP in stock on 10 Dec. Plan B
  ADS131M04.

## v0.9.0 — 10 Dec — the real PCU on wiring Rev B.1; no simulator

Protocol **v7** (new abort reason and actuator bits; the layout is the same)
and SD log format **4**: flash the PCU and install the console from the same
release. Copy the new `config/helios1-limits.txt` to the SD card: a file
written for v0.8 with `lp06.wet_below_v` (renamed) or the old IT-36 / TVC
feedback values (new ranges) is refused, and ARM stays blocked until the new
file is in.

v0.8.0 was merged but never released: its changes (below) ship in v0.9.0.

**This program runs the real stand.** The simulator program is gone; the
stand model stays only inside the automated tests.

- **Wiring schematic Rev B.1** in [`hardware/`](hardware/) (KiCad + PDF),
  checked and corrected: ZT-40 feedback on AFE-S3/S5 CH7, a second DRDY line
  (AFE-S2, pin 38), 3.3 V logic and the power-on states, the +5V_REF
  read-back through **5:1** (through 4:1 it was 1.25 V, past the ADC's
  ±1.2 V), A20 with **16 single-channel BTT6050-1ERA** (one IS pin per
  output; the dual BTT6030-2ERA shared its IS).
- **Pin map = the schematic** (`firmware/src/pins.h`): every Rev B channel
  now has a pin, nothing reads *not fitted* for lack of wiring.
  - SPI1 with two 74HC154 chip-select decoders: 5 × ADS131M08 at 4 kSPS, all
    five read in **one DMA burst per DRDY** (either DRDY line; a 2 ms stall
    falls back to polling), plus 3 × ADS1220, 7 × MAX31865, 8 × MAX31856,
    which take the bus between bursts.
  - SPI0: **AD7606** (PT-28D, VT-12/19/33) at 20 kSPS, rms over 50 ms.
  - **ADS1220** load cells: LT-06 / LT-09 level from empty / full mV/V, WT-34
    thrust in kN.
  - Pack NTCs TT-37 on Teensy A0..A3; LP-06 and ZT-40 on the AFE boards.
  - Ratiometric sensors, pots and NTCs use the measured +5V_REF.
- **Outputs and inputs on I2C** (A20 / A21, our design): TCA9555 + 74HC541
  + 16 high-side switches with **current read-back** (2 × ADS7828): *open
  load* and *switch fault* reports before the countdown. If A20 stops
  answering, the firmware drops DO_EN (every output off in hardware) and the
  PCU **aborts** with the new reason **Output stage lost** and refuses ARM.
  A lost A21 reads every switch as off. New `act::` bits 11–14.
- **Both VESCs on CAN1** (ids 1 / 2, the PCU answers as 100 / 101; CAN2 is
  spare). The limits file refuses ids that clash.
- **PT-28 is absolute** by default (Keller PAA-21Y, schematic).
- New settings: `lp06.wet_above_v` (was `wet_below_v`: the diode's voltage
  rises when cold), `ntc.load_ohms`, `dyn.*`, `loadcell.*`, `io.*`; Hall
  IT-36 read differentially (`hall.it36_zero_v` = 0, divider 0.5).
- **Console**: no Simulator box and no SIM badge; connects to the PCU at
  `net.pcu_ip` (10.10.0.10) by default. The Windows zip has the console and
  the log decoder only.
- `helios1-logdecode --write-limits FILE` writes a fresh settings file (was
  `helios1-sim --write-limits`).
- Bench firmware `status`: AFE-S1..S5, AD7606, +5V_REF, R.0–6, T.0–7,
  L.0–2, actuator health.
- 183 tests (was 167), among them the I2C stages, the CAN hub, the DMA burst
  scheduler with slow chips on the same bus, and the output-stage abort.

Before a hot fire: build the PCU and A20 / A21 to the schematic, bring it up
with the bench firmware, and calibrate on the stand (README open items 12–13).

## v0.8.0 — 9 Dec — sensor list Rev B, stage 1 (not released: in v0.9.0)

Protocol **v6** and SD log format **4**: flash the PCU and install the console
from the same release. Copy the new `config/helios1-limits.txt` to the SD card:
the channel tags changed, so an old file is refused (*unknown key*). The log
decoder reads only format 4 (use v0.7.x for older logs).

Sensor list Rev B (1 Dec 2026) replaces ELEC-002 Rev A §5.2 for the channels.
Not changed: valve and output map, sequence timing, pump set points (26 krpm),
Pc limit values, TVC, the pressure ranges, the PLACEHOLDER marks.

- **78 channels** (was 53), with **redundant groups**: two units
  (PT-03, PT-07, TT-10, ST-12, VT-12, PT-18, ST-19, VT-19, PT-20, FT-21,
  TT-26, TT-31, IT-35, IT-36-1/2, ET-36-1/2, TT-38, TT-39: 19 groups) or
  three (chamber pressure PT-28, PT-29-1, PT-29-2). New channels include the
  PT-28D dynamic Pc, the LP-06 point levels, thrust WT-34, the VESC
  temperatures as separate monitor channels. FT-14 is calculated (no meter).
- **Vote.** Three units: the median. Two: the average, or the safe side when
  they disagree (`vote.*`). Disagreeing for 200 ms: *PairDisagree* warning
  with the spread, a bit per group in the telemetry, amber *Group* column and
  `≠` on the diagram. Abort limits use the group tag (`redline.PT-28.low`);
  the first unit's tag is accepted too.
- **IT-36 battery current: 300 A, and 300 ms in START** (new key
  `redline.TAG.high.start_ms`): the pumps draw over 250 A while they spin up,
  so the old 150 A / 50 ms limit aborted every start. PLACEHOLDER, owner EL.
- **Gauge or absolute** per pressure transmitter (`range.TAG.reference`,
  built-in `gauge`) and `ambient.bar_a = 1.013`: the PCU converts to the
  channel's unit (bar or bar(a)). New simulator fault *PT-04 gauge set as
  absolute* shows a 1 atm error.
- **FT-14 calculated** from the injector drop (`ft14.cda_mm2` = 16 mm²,
  `density.*`) and cross-checked with the LT-06 fall in MAINSTAGE:
  *FlowMismatch* warning, never an abort.
- **Signal conditioning in the firmware**, all from the settings file:
  4-20 mA on 56 Ω (was 47 Ω), ratiometric 0.5-4.5 V (divider 0.25), Hall
  current sensors (LEM HASS 400-S for IT-36, ACS724 for IT-35), battery
  divider, NTC (TT-37/38/39), LP-06 point levels, FT-21-1/-2 K factors. The
  file is refused when a sensor would not fit the ADC's ±1.2 V.
- **Firmware stage 1**: 5 ADS131M08 (S1..S5; S3 at 8 kSPS for Pc), 7 RTD,
  8 TC, 6 pulse inputs. Only S1..S4, R.0..R.5, T.0..T.5 and HS0..HS2 have
  pins: the rest read *not fitted* on the real PCU. **v0.8 firmware is for
  the simulator and the bench, not for a hot fire** (README open item 12).
- Simulator: outputs per sensor reference, new faults *PT-20-2 drifts high*
  and *PT-04 gauge set as absolute*; *Broken wire PT-04-A* is now
  *PT-04 fails (wire broken)*.
- Limits file may be 64 kB (example ~31 kB), 128 keys. Protocol packets up
  to 1024 bytes.
- PT-28/29 no longer turn amber inside their nominal band (19–21 bar(a)).
- 167 tests (was 149).

Stage 2 (v0.9): AD7606 and ADS1220 drivers, the CS decoder and the final pin
map, so every Rev B channel is read on the real PCU.

## v0.7.0 — 9 Dec — one settings file for everything, pumps at 26 krpm

Protocol **v5** and SD log format **3**: flash the PCU and install the console
from the same release (a mismatch is named in the event log). Copy the new
`config/helios1-limits.txt` to the SD card (an old file still reads: keys it
leaves out keep their built-in values).

- **Every setting in one text file.** `helios1-limits.txt` (SD card; the
  simulator and the console with `--limits`) now also holds:
  - the states each abort limit is active in (`redline.TAG.low.states = MAINSTAGE`, or `ALL`),
  - every sensor range (`range.PT-28 = 0 .. 40`): the PCU scales the 4-20 mA
    transmitters with it, and every abort limit must lie inside it,
  - a nominal band per sensor (`nominal.PT-13 = 24.3 .. 29.7`,
    `nominal.PT-13.states = MAINSTAGE`, or `none`),
  - PCU hardware constants: motor pole pairs, speed pulses per rev, VESC CAN
    ids, FT-21 K factor, TVC servo centres and µs/° (negative = mirrored),
    ZT-40 feedback calibration,
  - the PCU's IP address (`net.pcu_ip`).
  New error *not a state name*, new cross-checks (see docs/LIMITS.md). The
  file may be 32 kB (was 16 kB). The firmware builds its drivers from the file
  at boot instead of from constants.
- **Nominal bands on the console.** New *Nominal* column in **All channels**.
  Outside its band for 0.5 s (not in the first 2 s after a state change) a
  value turns amber, the header shows `⚠ PT-13 off nominal` and the event log
  gets a warning line. Never an abort. Built-in bands are PLACEHOLDERS (±10 %,
  pumps ±5 %).
- **Pumps 26 krpm** for both pumps (was 46). One value per pump in the file
  (`pump.lox_krpm`, `pump.fuel_krpm`); new `pump.design_krpm` (simulator pump
  model: head × (n / 26 krpm)², so the outlet pressures stay LOX ~27 bar, fuel
  ~32 bar, Pc 20 bar) and `pump.max_krpm` (VESC clamp, 28). Overspeed limit
  30 krpm, underspeed in MAINSTAGE 22 krpm: PLACEHOLDER until the pump team
  confirms. The "55 krpm impeller at 46 krpm" model is gone.
- **PT-28 range 0 .. 40 bar(a)** (was 0 .. 30), like PT-29.
- The PCU sends the whole file to the console (6 pages, one every 100 ms) and
  logs it; `helios1-logdecode` writes `_ranges.csv`. Format 2 logs still
  decode, their Limits records are skipped.
- `helios1-ground --limits <file>` without `--pcu` connects to `net.pcu_ip`.
- 9 new tests (149).

## v0.6.0 — 9 Dec — before the hot fire: TT-37 bypass, actuator health, limits on the console

Protocol **v4** and SD log format **2**: flash the PCU and install the console
from the same release (a mismatch is named in the event log).

- **TT-37 "not fitted" bypass.** With no pack temperature sensor fitted, every
  ARM aborted after 0.5 s. `redline.TT-37-N.bypass = 1` in the limits file now
  switches off that one limit (only TT-37-1..4; any other tag is an error and
  ARM is refused). Default `0`: the safe behaviour is unchanged. A bypassed
  limit no longer holds back *Abort sensors OK*. It is shown everywhere:
  orange **BYPASS** in the console header, an event at boot and at every ARM
  (event log, SD log), the `LimitBypass` telemetry flag, the Limits records in
  the SD log and `helios1-logdecode`.
- **Actuator health in telemetry and the SD log.** VESC offline / fault code,
  TVC servo off its command or without feedback, main valve switches against
  the command, CAN frames dropped. The console shows them in amber and logs each
  change; `helios1-logdecode` adds `act_health`, `vesc1_fault`, `vesc2_fault`
  columns and an `actuators,health` row per change. Reports only, no abort.
- **The PCU sends its limits to the console** (new Limits message, one page
  every 200 ms). The limit lines, near-limit colours and the **Abort limits**
  tab now show the PCU's own values for any file; `values unknown here` is gone.
- **Burn time vs propellant.** Under *Test stage* the console shows how long a
  burn the propellant above the LT-06 / LT-09 limits can feed. A burn time that
  does not fit turns amber, **Set** needs a second click and the READY hint
  repeats it. New limits keys `tank.lox_litres`, `tank.fuel_litres`,
  `burn.lox_lps`, `burn.fuel_lps`, `burn.chill_lox_litres`, `burn.start_litres`
  (console only, PLACEHOLDER).
- Simulator faults **pack temps not fitted** and **VESC 1 fault**.
- `helios1-logdecode` writes `_limits.csv` and prints `BYPASS: …`; it still
  reads format 1 logs.
- **MIT license** (`LICENSE`).
- 17 new tests (140).

## v0.5.0 — 9 Dec — console: clearer errors

- **Abort box** under the header: reason, sensor and its value against the limit
  (`PT-28 …: 14.14 bar(a) · limit: below 18.2 bar(a) for 20 ms`), state and T+ time,
  hot shutdown or cold safing. The border blinks until **Got it**.
- The abort sensor (and its pair) **blinks red on the flow diagram**; every plot gets a
  red **ABORT** line at that moment. Both clear at the next ARM.
- **Close to a limit:** within 5 % of the sensor range from an active abort limit the
  value turns amber (diagram, plot legend, channel table); over it, red.
- **Limit lines from the limits in use**, not fixed numbers: built-in, the example file
  (recognised by its CRC) or a file given with the new `--limits` option. Unknown file:
  no lines, and the header says `values unknown here`.
- **One line under the buttons** says what the next step needs
  (`FIRE needs: LOX pump cold, IGNITER switch.`).
- **LINK DOWN:** the header blinks red with the age of the data; plots, diagram and
  channel table are greyed and marked as old.
- **Event log:** aborts white on red, filter (everything / warnings / errors), count of
  new warnings on the tab.
- Fits a 1366 × 768 laptop screen (smaller minimum sizes; maximised on small screens).
- New screenshots.

## v0.4.0 — 8 Dec (review) — full review: 3 bugs, console, limits ranges

Bugs:

- **`stop.pump_ramp_down_ms = 0` sent NaN to the pumps.** The file allows 0, but
  the shutdown ramp divided by it: 0/0 = NaN, and the simulated pump speed stayed
  NaN for good. Now 0 means "stop at once", and `clamp01` turns NaN into 0 so a bad
  division can never reach a pump command (`common/src/sequencer.cpp`).
- **A limits file saved by Windows Notepad ("UTF-8 with BOM") was refused** at
  line 1. The 3 BOM bytes at the start are now skipped (`common/src/limits.cpp`).
- **The simulator hung** when its UDP port was busy (a second `helios1-sim`) or the
  `--log` path could not be opened: it printed the error and waited forever. Now it
  exits with code 1 (`sim/main.cpp`).

Console (`gui/`):

- **ABORT stays enabled with LINK DOWN.** The link can be down one way only, so the
  PCU may still hear us; before, the button went grey exactly when it was needed.
- The ARM tooltip says why ARM is refused (no valid limits file).
- HOLD is only enabled in the T-10 s count (it did nothing elsewhere).
- Abort limits table: "always" only for limits that really are always active;
  the ones not checked in SAFE now say "not SAFE".
- Plot limit lines and the LINK DOWN message say "built-in", because the limits
  file can change them.
- The CSV recording has 3 new columns: `stage_s`, `abort_reason`, `abort_channel`.

Limits file:

- `pump.lox_krpm` / `pump.fuel_krpm`: allowed 5 .. **50** (was 55). The VESC driver
  clamps at 50 krpm, so 55 was accepted but never reached.
- `tvc.hold1_deg` / `tvc.hold2_deg`: allowed −10 .. **10** (was −20 .. 20), the
  servo travel. New check: hold angle ± tolerance must fit in the ZT-40 range.
- Abort messages no longer hold fixed numbers (250 ms, 60 s, 300 s …): the real values
  come from the limits file.

Firmware and small things:

- Bench firmware: **a pump and its pre-charge relay are never on together**
  (pump 1 ↔ KP1, pump 2 ↔ KP2): the motor current would go through the resistor.
- PlatformIO versions pinned (Teensy platform 6.1.0, QNEthernet 0.37.0).
- CMake project version 0.4.0. README: test count, open items 8 (pack temperature
  sensors not chosen → every ARM on the real PCU aborts) and 9 (actuator faults not
  reported yet).
- 5 new tests (123 in total).

## v0.3.1 — 8 Dec (night) — fix: limits file refused on Linux with a comma locale

- **Bug:** on a Linux PC set to Azerbaijani (`az_AZ`), Turkish, German, ... the
  simulator read `0.95` in `helios1-limits.txt` as "not a number": the GUI header
  went red ("LIMITS: not a number, line 24 — ARM refused"). Qt switches the C library
  to the user's locale, and these locales write numbers with a comma.
- The limits file now always reads and writes numbers with a `.`, in every locale
  (`common/src/limits.cpp`). `0,95` stays an error everywhere.
- New test `comma_decimal_locale_reads_the_same_file`; CI installs `az_AZ` and
  `de_DE` so it really runs there.
- Not affected: the Teensy firmware (no locales) and the Windows app.

## v0.3.0 — 8 Dec (evening) — limits file on the SD card, bench firmware

- **Limits file** `helios1-limits.txt` on the PCU's SD card: abort limit values and
  their times, sequence timings and pump speeds (`common/include/helios/limits.h`,
  [docs/LIMITS.md](docs/LIMITS.md), example [config/helios1-limits.txt](config/helios1-limits.txt)).
  Read once at power-on and locked. **No card, no file or any error in it → ARM refused**
  (Ack result 5); the built-in limits still watch the stand in SAFE. Unknown keys,
  bad numbers, values out of range, duplicates and values that do not fit together
  (e.g. a pump set point outside its speed limits) are all errors, reported with the line.
- **Protocol version 3**: telemetry carries the limits source, error, version, error line
  and CRC-32, and two new flag bits, **SD OK** and **limits OK**. Flash the PCU and update
  the laptop together.
- Ground station header shows `Limits: file v1 · CRC …` and `SD ✓`, or in red why ARM is
  refused; the ARM button stays grey without good limits. The Abort limits tab says the
  table is the built-in values.
- Simulator: `--limits FILE` (reads it like the PCU), `--write-limits FILE` (writes the
  built-in values), new fault "SD card missing (ARM refused)".
- **Bench firmware** (`pio run -e bench`, [firmware/BENCH.md](firmware/BENCH.md)): a USB
  serial shell for the first power-on, with no sequencer and no link. `status` (each
  ADC/RTD/TC chip, SD, limits file, Ethernet, VESCs, watchdog), `read`, `watch`, `inputs`,
  `can`, `out`, `pump`, `servo`, `stop`. Igniter and contactors locked off; outputs off
  after 5 s; pumps ≤ 3 krpm for ≤ 3 s; servos ≤ ±10° for ≤ 10 s; empty line = stop all.
  CI builds it next to the PCU firmware.
- Tests: 118 in 8 programs (new: `helios_limits_tests`, `fw_test_bench`). A test checks
  that `config/helios1-limits.txt` matches the built-in values.
- The Windows zip also contains `helios1-limits.txt`.

## v0.2.0 — 8 Dec (later) — simulator realism, watchdog, Windows build

- **Pump head rise** in the simulator: new fault "Pumps: 30 % less rise" models a 55 krpm
  impeller at 46 krpm (affinity law, (46/55)² = 0.70) through the injector equation.
  Result: Pc near 16 bar(a), under the 18.2 bar floor, so every burn aborts. Test
  `pumps_with_30_percent_less_rise_cannot_reach_pc`. Without the fault nothing changes.
- **Empty tanks**: the simulator no longer burns on with an empty tank (no flow, Pc
  collapses). New abort limit LT-06/LT-09 below 5 % in START and MAINSTAGE (PLACEHOLDER, S3);
  LT-06/LT-09 are now abort channels. With the real 6.6 L tanks a 10 s burn stops after
  about 7.5 s of mainstage (test `ten_second_burn_with_6_6_litre_tanks_stops_on_lox_level`).
  The 10 s nominal tests now use 9 L tanks. `helios1-sim --tank-litres N`.
- **Watchdog kick (L4)**: `firmware/drivers/watchdog.*` toggles WDT_KICK once per 1 ms
  tick, from the end of loop() only (never from an interrupt), with `stop()` for faults
  the firmware cannot handle. 7 host tests with a model of U3 (trips after 10 ms without
  an edge). Pin 54 is a placeholder: ELEC-002 §6.3 says pin 5, which the draft `pins.h`
  uses for a DRDY line.
- **One set point per pump** (`pumpSetpointKrpm[2]`), both 46 krpm for now.
- **Windows zip** built by GitHub Actions (MSVC, Qt 6.8, `windeployqt`), with
  `Start-HELIOS1-simulator.bat` and `README-Windows.txt`; attached to a Release on `v*` tags.

## 8 Dec — review and fixes

- **Underspeed abort limit 45 → 38 krpm** (ST-12, ST-19, still PLACEHOLDER). It was set
  for the old 55 krpm set point and was left at 45 when the set point moved to 46 krpm:
  only 1 krpm (2 %) under the command, so normal speed noise could abort a good burn.
  38 krpm keeps the old ratio (45/55). New test `pump_speed_limits_clear_set_point`
  fails if a pump speed limit is within 10 % of the set point.
- **Simulator refills its tanks on SAFE.** Before, the tanks stayed as the last run
  left them, so a second run in the same session started with a nearly empty LOX tank
  and still burned at full power. New test `plant_refill_restores_tanks`.
- Fuel pump set point: 46 krpm is a placeholder (the fuel pump is being redesigned);
  only the LOX pump's 46 krpm is fixed.
- README rewritten for the current state: firmware folder and how to build it, fixed
  IP addresses, 88 tests, a list of open items before a hot fire, new screenshots
  at 46 krpm.
- Found, **not fixed** (needs the team, listed in the README):
  - the firmware does not kick an external watchdog (L4) and `pins.h` has no pin for it;
  - the simulator burns on with an empty tank (LOX runs dry near T+8 s in a 10 s burn);
  - the overspeed limit is still 62 krpm (+35 % over 46 krpm);
  - from the 8 Dec team report: pump head rise at 46 krpm (~30 % lower) and ADS131M08 stock.

## 8 Dec — PCU firmware (PR #1 – #6)

- **PR #1** Pump set point 55 → 46 krpm (pump team). 10 s burn test. Two TVC servos hold
  5° from ARMED until SAFE, with feedback ZT-40-1/2 and a go/no-go check before FIRE.
  Protocol version 2 (TVC commands in telemetry). PCU bus plan in the README.
- **PR #3** Teensy 4.1 firmware skeleton (PlatformIO, HAL interfaces, host tests, CI job).
  SPI drivers: 4 × ADS131M08 (CRC on every frame, brown-out detection), 6 × MAX31865,
  6 × MAX31856. The F board is read at 32 kSPS with DRDY interrupt + DMA.
- **PR #2** Actuators: VESC over CAN1/CAN2, TVC servo PWM, 16 valve/contactor outputs.
- **PR #4** SD log on the PCU (SDIO, CRC per record) and the Ethernet UDP link
  (10.10.0.10). `PcuRuntime` holds link + heartbeat + sequencer + logging and is shared by
  the Teensy and the simulator. `helios1-logdecode` turns SD logs into CSV.
- **PR #5, #6** Local inputs into the snapshot: VESC temperatures and bus voltage, pump
  speed pulses, Teensy ADC channels, the discrete inputs (without this, ARM would always
  be refused on hardware). Pin map updated.

## 8 Dec — first version

- Shared C++17 core: 51 channels, outputs and inputs, the S0–S11 sequencer with abort
  limits, two-sensor voting and pre-charge.
- Link protocol: UDP over fiber, CRC-32, 50 Hz telemetry, 20 Hz heartbeat, abort after
  250 ms without one.
- PCU simulator with a simple plant model and fault injection.
- Qt 6 operator console: P&ID view, live plots, go/no-go list, two-click commands,
  event log, CSV recording.
- 16 tests, CI on GitHub Actions.
