# Operator guide: the console (`helios1-ground`)

How to run a test and how the console shows a problem. To try all of it
without hardware, run the console against the PCU simulator
([PCU_SIM.md](PCU_SIM.md)).

## What the header shows

The header shows which limits the PCU uses (`Limits: file v1 · CRC …`, or in red why ARM is
refused), whether the SD card is writing (no log: no ARM, and the PCU aborts if it stops before
ignition, see [SDLOG.md](SDLOG.md#when-the-card-fails-protocol-v9)), and any actuator problem.

**PCU HEARS NO HEARTBEAT** (orange): telemetry arrives, but the PCU says it does not hear the
console's heartbeat (one fiber direction broken, or a laptop firewall dropping outgoing UDP 5005).
Commands do not reach it either: ARM is refused, and in a hot state the PCU aborts on the
heartbeat timeout. The log notes when the PCU stops and starts hearing us. LINK DOWN (no
telemetry for 500 ms) still wins over it.

**A busy or hung window.** The link and the heartbeat run apart from the window, so a slow disk, a
heavy redraw or a window being dragged does not end a burn. A window that does not react for
**1 s** stops the heartbeat: nobody could press ABORT then, so the PCU aborts 250 ms later.

**Only its own PCU.** The console takes packets only from the address and port it was started with
(`--pcu`). Others (a simulator left running, another stand) are dropped, with one warning line per
sender in the event log.

The PCU sends all the settings it uses to the console within a second of the link coming up
(protocol v5), so the limit lines, the near-limit colours, the sensor ranges, the nominal bands and the
**Abort limits** tab always show the PCU's own numbers. (`--limits my-limits.txt` still works: it is
used until the PCU's values arrive, and it sets the PCU address from `net.pcu_ip`.)

## How fast the screen changes

The PCU sends 50 packets a second. The console takes every one for what
matters: abort detection, limit colours, warnings, the event log, the plots
(drawn 25 times a second) and the CSV recording. The **numbers** (schematic,
**All channels** table, go/no-go lamps) are redrawn 5 times a second, each
the **mean of the healthy readings since the last redraw** (about 10), so a
noisy reading stays steady and the 78-row table does not slow the console
down; a value that rounds to zero shows as 0, not -0.0. The number beside
each tag in a plot legend is the same steady number. The plot lines, the limit
colours and the recording use the raw values.

Each number has only the digits its sensor can tell: pressures of a 0–10 bar
transmitter to 0.01 bar, 0–40 / 0–60 bar to 0.1, the 0–400 bar He bottle to
1 bar; PT100 and NTC temperatures to 0.1 °C, thermocouples to 1 °C (type K is
good to 1–2 °C). A number moves only once the mean is a whole step away from
what is shown (dead band), so the last digit does not wander with the noise;
a slow change shows at most one step late. Against the simulator in SAFE the
numbers change about 100 times a minute in all, instead of about 9600. A change of state, an abort, a check, a switch,
an output or an actuator problem is shown at once, not 200 ms later.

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
| **PCU restarted** | An error line in the event log, `The PCU RESTARTED: its time since boot went back from 312.4 s to 1.6 s …`, when the PCU's clock in its packets goes back by more than 1 s (a power dip, a crash or a reset; the 49.7-day wrap does not count). Without it a restart looks like a short LINK DOWN followed by SAFE with no abort reason. A restart drops every output in hardware, so a test that was running stopped without the controlled shutdown; the PCU's SD log starts a new file whose first text records say why it restarted ([SDLOG.md](SDLOG.md#how-it-is-written-teensy-41)). |
| **Event log** | Aborts in white on red, errors red, warnings amber, commands blue. **Show** filters to warnings or errors only. Warnings that arrive while another tab is open are counted on the **Event log** tab. |
| **A limit switched off** | Orange **BYPASS TT-37-1,2** in the header (tooltip: the full list), a warning line in the event log at link-up and at every ARM, and "BYPASS" in the **Abort limits** tab. Only the pack temperatures can be bypassed ([docs/LIMITS.md](LIMITS.md)). |
| **Actuators** | Amber in the header, e.g. `⚠ VESC 1: FET over temperature` (tooltip: all of them), and a log line each time one appears or clears: VESC offline or fault code, TVC servo off its command or without feedback, main valve switches against the command. The line says what the PCU does: a VESC fault or a VESC offline blocks FIRE and aborts from the count on; output stage or watchdog lost aborts a running test; the others are reports only. |
| **Contactor stuck closed** | Red `⛔ K1/K2 CLOSED WITHOUT A COMMAND` in the header and an error line: the contactor is welded or its aux contact is stuck, so the pump controller may have battery voltage in SAFE. ARM is refused. Disconnect the battery before anyone goes near the pumps ([SEQUENCE.md](SEQUENCE.md#contactor-problems)). |
| **Dead level sensor** | `level ?` on the tank instead of an empty tank with `0 %`. |
| **Off nominal** | Each channel can have a nominal band in the settings file (`nominal.PT-13 = 24.3 .. 29.7`, in MAINSTAGE). Outside it for 0.5 s: the value turns amber in the **All channels** tab (column *Nominal*), the header shows `⚠ PT-13 off nominal`, and the event log gets a warning line, another when it is back. Not checked in the first 2 s after a state change. A warning only: **never an abort**. The built-in bands are placeholders. |
| **Redundant sensors** | Sensor list Rev A fits two or three units for many measurements (PT-07-1/-2, ST-12-1/-2, chamber pressure PT-28 / PT-29-1 / PT-29-2 …). The PCU votes them (3: median; 2: mean, or the safe side when they disagree) and the limits use the voted value. **All channels** has a *Group* column; a group whose units disagree for 0.2 s turns amber, the diagram shows `≠` next to it, and the event log gets a *disagree* line with the spread. A warning only. |
| **Gauge or absolute** | The *Range* tooltip in **All channels** says whether a pressure transmitter is `gauge` or `absolute` (`range.TAG.reference`); the PCU converts with `ambient.bar_a` to the channel's unit. |
| **Burn time vs propellant** | Under **Test stage**: `Propellant for about 8.2 s of burn`. If the burn time does not fit, it turns amber (`expect an LT-06 abort near T+8 s`), **Set** needs a second click, and the READY hint repeats it. From the limits file (`tank.*`, `burn.*`) and the tank levels now. |

**Valve check-out (SAFE).** The buttons V10 … HA1 switch one output for the
click test. **ON needs two clicks**: the first turns the button amber (`V1 ?`)
and the line under it asks `Open V1 (He isolation valve)? Click it again
(after ½ s, within 3 s).`; OFF is one click. A second click sooner than 0.5 s
(a double click, a bounce, a hand that slips) does not count; the same rule
holds for **ARM**, **PRESSURIZE**, **FIRE**, **SAFE** and the second click of
**Set**. The PCU refuses ON while it does not hear the console's heartbeat,
and switches a check-out output off by itself on ABORT, when it stops hearing
the console, and 60 s after its last ON; the event log says which and why
([SEQUENCE.md](SEQUENCE.md#valve-check-out-in-safe-since-v0916)).

## Recording

The console writes **every telemetry packet** (50 a second: all channels and
their status, state, T time, valves, switches, checks, pump and TVC commands,
abort reason, and since v0.10.1 actuator health, VESC fault codes, group
warnings and the FT-14 check) to CSV files in `~/helios1-recordings` (`--record-dir` to
change), **SAFE included**, from the first packet until the console closes:

| File | When |
|---|---|
| `helios1_<date>_<time>_safe.csv` | while the stand is SAFE; a new one every hour |
| `helios1_<date>_<time>_test.csv` | from the moment the stand leaves SAFE until it has been SAFE again for 10 s (the end of an abort is in it) |
| `helios1_<date>_<time>_events.txt` | the whole event log of this console session, one line each with the date and time |

Every second the console hands the rows to the operating system **and makes
it write them to the disk** (fsync), so a crash of the console, of the laptop or
a power cut loses at most the last second. A lost link leaves a gap: the rows
have the laptop time (`ground_s`) and the PCU time (`pcu_ms`).

- **Never overwrites.** A file that is already there (the PC clock set back,
  two consoles on one folder) is kept, and the new one gets `_2`, `_3` …
- **Clock changes do not matter.** The TEST / SAFE rules (10 s after SAFE, a
  new SAFE file each hour) and every duration on the screen use the console's
  own clock, which a change of the PC clock does not move; the PC clock only
  names the files and stamps the event lines.
- **A full disk is never silent.** If a file cannot be opened or written, or the disk refuses the data, the
  console says `CANNOT RECORD: … (disk full?)` in red in the event log, the
  header shows `● NOT RECORDING`, the Recording tab says why, and a new file is
  tried every 10 s, so recording goes on by itself once there is room. Under
  1 GB of free space the header shows `⚠ disk almost full` and the event log
  warns once. A test at 50 rows a second needs about 145 MB an hour.

![The Recording tab after a 10 s burn and an abort: the SAFE and TEST files, free space, the PCU's SD log](screenshot-recording.png)

The **Recording** tab shows the file being written, its rows and size, the
event log file, the folder and its free space (and how many hours of recording
that is), a list of the files there (double-click opens one) and **Open the
recordings folder**. The header shows `● REC SAFE 00:12:34` or `● REC TEST …`,
and `● NOT RECORDING` in red when nothing is written. The PCU's own SD log
keeps every 1 ms sample outside SAFE ([SDLOG.md](SDLOG.md)); the tab shows
whether it is writing.

## Backup laptop (Windows)

**One console at a time.** The second laptop is a cold spare: its console is
closed, and it is started only when the first laptop has failed and is shut
down or unplugged. Why: in SAFE the PCU sends its telemetry to whichever
laptop sent the last heartbeat or command, so with two consoles open each
would see only part of the data.

From ARM to SAFING the PCU itself keeps to one console (protocol v11): the
laptop whose ARM was accepted owns the test. Another laptop's heartbeats do
not count (a frozen main laptop still makes the PCU abort after 250 ms, even
with the backup open), its commands are refused (*"PCU refused FIRE: another
console ARMED this test"* in its event log), and only its **ABORT** runs. It
gets no telemetry until SAFING, so its header shows LINK DOWN. In SAFING the
lock is off and the backup takes over. The PCU tells the laptops apart by
their addresses, so keep both fixed (below).

**Set up once, before the stand:**

1. **Same release** as the Linux laptop: the Windows zip of that release
   (`helios1-ground.exe`; the simulator and the log decoder are in it too).
2. **Address** `10.10.0.3/24`, no gateway, on the Ethernet port that goes to
   the media converter (the Linux laptop is `10.10.0.2`). The PCU answers
   whichever address talks to it, so nothing changes on the PCU.
3. **Windows firewall**: on the first start Windows asks about
   `helios1-ground.exe`: allow it on **Private** networks, and set the stand
   Ethernet to the Private profile (Settings → Network → Ethernet → Network
   profile type). Check under *Allow an app through Windows Firewall*. If
   UDP 5006 is blocked the console still sends heartbeats, so the PCU is
   satisfied, but no data comes in: the header shows **LINK DOWN** and the
   PCU's limits never arrive. Find this out in the drill below, not on the
   stand.
4. Recordings go to `%USERPROFILE%\helios1-recordings`.

**Switching over:**

1. If the main laptop fails while the stand is not SAFE, the PCU aborts by
   itself 250 ms after the last heartbeat (in a burn a hot abort: LOX main
   first, fuel main 0.2 s later). Nothing on the backup can or needs to
   stop it; the backup is for what comes after.
2. Shut the main laptop down or pull its cable **before** starting the
   backup. With one media converter port, move the cable.
3. Start `helios1-ground.exe` (the PCU at 10.10.0.10 is the default). Within
   a second it shows the PCU's state, the abort reason and the PCU's limits.
   Finish SAFING and press **SAFE** as usual. (Started while the stand is
   still between ARMED and PURGE, it shows LINK DOWN and refused commands,
   but its ABORT works.)
4. The CSV of each laptop holds its part of the test; the PCU's SD card log
   holds all of it.

**Drill with the simulator** (both laptops on the stand network, no PCU):

```bash
# Linux laptop (10.10.0.2): the simulator listens on the stand network
./build/helios1-pcu-sim --bind 10.10.0.2
./build/helios1-ground --pcu 10.10.0.2
```

Run a 10 s test. In MAINSTAGE close the Linux console: the simulator must
abort with *heartbeat lost*. Then on Windows run
`helios1-ground.exe --pcu 10.10.0.2`: it must show SHUTDOWN / SAFING with
that reason and the limits, and **SAFE** must work from it. If it shows LINK
DOWN, fix the firewall (step 3).

## Replay of a recorded test

After a test, the console can play the record back through the same
screens: flow diagram, plots with the limit lines, abort panel, go/no-go
list, event log.

```bash
./build/helios1-ground --replay LOG0007.H1L                 # the PCU's SD log
./build/helios1-ground --replay ~/helios1-recordings/helios1_20261211_101500_test.csv   # the console's own recording
./build/helios1-ground --replay LOG0007.H1L --at 52.5       # start 52.5 s into the log
```

- **A replay sends nothing.** It opens no network port, every command button
  is off (ABORT too), and it records nothing. It can run next to the live
  console on the same laptop.
- The bar under the header: back to the start, Play / Pause (space bar),
  speed 0.25× to 50×, the slider, the log time, and **T0 − 10 s** and
  **Abort − 5 s** when the log has a START or an abort. Going back plays the
  log again from its start (the plots hold the last 60 s, as live).
- The event log shows the log time instead of the clock, and from the SD
  log also every command the PCU received (who sent it, accepted or
  refused) and the PCU's own texts.
- The SD log is the better source: every 1 ms (shown at 50 Hz plus every
  state change), with events, commands and the limits in use. The console's
  CSV has 50 samples a second and no events or limits: give the PCU's file
  with `--limits` to see the limit lines.
- `--screenshot FILE.png` saves the window at `--at` and quits (pictures for
  a test report; CI uses it).

For numbers and plots of the whole test: `tools/analysis/helios1_analyze.py`
([SDLOG.md](SDLOG.md#report-after-a-test)).
