# Log viewer: helios1-viewer

After a test, open the PCU's SD log or a console recording and see **what
happened and what went wrong**, without reading CSV columns. It only reads
files: it opens no network port and can never send anything to the PCU.

![Summary of a test that aborted in MAINSTAGE](screenshot-viewer-summary.png)

## Opening a log

- **Windows:** double-click `helios1-viewer.exe` (in the HELIOS1-windows zip),
  then **Open log…** (Ctrl+O), or drag the file onto the window.
- **Linux:** `helios1-viewer LOG0001.H1L` (or start it and drag the file in).

It reads:

| File | From | What it has |
|---|---|---|
| `LOG0001.H1L` | the PCU's SD card | every 1 ms sample outside SAFE (50 Hz in SAFE), events, commands and the PCU's answer, the limits in use, link statistics, records lost. **The best source.** |
| `helios1_*.csv` | the console's recording folder | the telemetry the console got (50 Hz). No events or limits: it is checked against the built-in limits, or `--limits FILE`. |
| `LOG0001_samples.csv` | `helios1-logdecode` | the SD log's samples as CSV (no events: open the `.H1L` instead when you have it). |

Drag several files at once: the first is shown, the rest go to **Compare**.

## The tabs

| Tab | What it shows |
|---|---|
| **Summary** | How the test ended (completed, or ABORTED in which state, hot or cold, why), burn time, chamber pressure, pump speeds, thrust, the state sequence (click a state to plot it), what happened in order, the most important problems. |
| **Problems** | Every problem found, critical first: filter by severity, kind or text; the details below; **Show on the plot** jumps to that moment with the channel drawn. |
| **Plots** | Pick channels (search, or the quick sets Burn, Tanks, Pumps, Power, TVC); one lane per unit, states in the background, the abort limits dashed. Wheel: zoom at the mouse; drag: move; right-drag: zoom to a span; double-click: whole log. The box at the cursor reads every value and its sensor status. |
| **Events** | Every event, command (and the PCU's answer), limits change, PCU message and data loss, by time. Double-click: plot that moment. |
| **Channels** | All 78 channels: min, max, mean over the log and during the burn, faulty samples, wiring. Click a header to sort. |
| **Limits** | Every abort limit: where it is active, its persistence, the closest the value came (margin and % of the sensor range), time near it and over it. Sorted closest first. |
| **Compare** | Several logs in one plot, one colour each, lined up at T0 (or at the start). |

**Save report…** (Ctrl+S) writes one HTML page (key numbers, sequence,
problems, limits) to keep with the test record.

![Problems of the same test](screenshot-viewer-problems.png)

![Plots: chamber pressure, pump speeds and thrust around T0](screenshot-viewer-plots.png)

## What it reports

It goes through every sample with the limits the PCU had at that moment and
uses the PCU's own vote for redundant sensors (`readVoted`), so its numbers
match what the PCU and the console saw.

| Kind | Critical (red) | Warning (amber) | Note (blue) |
|---|---|---|---|
| **Abort** | every abort: reason, state, hot or cold, the channel, its value and the limit | | |
| **Limit** | over a limit for its persistence in a row (it aborts; crossings close together are shown as one, but not added up) | over a limit too briefly to abort; within 5 % of the sensor range of a limit and outside the nominal band (the console's amber rule) | |
| **Sensor** | wire broken / short / stale on an abort channel outside SAFE | the same in SAFE or on a monitor channel; redundant sensors apart; FT-14 against the LT-06 level fall | sensors not fitted |
| **Nominal** | | outside the nominal band for 500 ms (from 2 s after a state change) | |
| **Actuator** | output stage lost, watchdog latched; a VESC fault or offline from TERMINAL COUNT on | TVC servo off its command or without feedback, main valve switches against the command, open load or a faulty output, a VESC fault before TERMINAL COUNT | VESC offline in SAFE, ARMED and SAFING (no power: contactors open) |
| **Command** | | a command the PCU refused, with the go/no-go items red at that moment | the PCU switched check-out valves off |
| **Link** | heartbeat lost outside SAFE; in a CSV, no telemetry for more than 0.5 s outside SAFE | longest heartbeat gap at or over the timeout; in a CSV, a gap in SAFE; no START row (T0 is then taken from the PCU's time from T0) | heartbeat lost in SAFE; link statistics |
| **Data** | SD records lost (RAM ring full) while burning (losses within 1 s are one finding; their gap is not a late loop) | the same outside a burn; a PCU message with error / fail / cannot / lost; more than 4 KB of broken bytes; the PCU loop late, samples 5 ms or more apart | the PCU loop late (samples more than 1 ms apart outside SAFE); a later boot in the same file |
| **Config** | limits file not usable (ARM refused) | abort limits bypassed | no limits in the log |

Gaps in SAFE are not reported: the PCU logs SAFE at 50 Hz by design
(`PcuRuntime::logThisTick`).

## Without a window

```bash
helios1-viewer --check LOG0001.H1L               # the summary and every problem as text
helios1-viewer --check run.csv --limits helios1-limits.txt
helios1-viewer LOG0001.H1L --tab 2 --size 1600x1000 --screenshot plots.png
```

`--check` exits 0 when the file was read, 1 when it could not be read.
CI runs it on the simulator's heartbeat-loss log (`tools/ci/sim_toolchain.sh`).

## Source

`viewer/LogData.cpp` reads the file and finds the problems (Qt Core only;
tested by `tests/test_viewer_log.cpp` with logs written by the PCU's own
runtime and the stand model, and a CSV written by the console's own
recorder). `viewer/TimePlot.cpp` is the plot, `viewer/ViewerWindow.cpp` the
window.
