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
| **Plots** | **Against time:** pick channels (search, or the quick sets Burn, Tanks, Pumps, Power, TVC: each says what is on it and what a good test looks like). One lane per unit, titled with what it measures ("pressure, bar(a)"); every line named with tag, name and colour above its lane; states in the background; the abort limits dashed and labelled ("PT-28 abort below 18.2"). Wheel: zoom at the mouse; drag: move; right-drag: zoom to a span; double-click: whole log. The box at the cursor reads every value with its unit and sensor status, and marks each line. **X–Y:** one value against another for the span of the time plot, a dot per sample in the colour of its state (TVC position against its command, pump speed against its command, thrust against Pc, …), the dashed y = x line for a value against its command; hover a dot for its time. |
| **Events** | Every event, command (and the PCU's answer), limits change, PCU message and data loss, by time. Double-click: plot that moment. |
| **Channels** | All 78 channels: min, max, mean (over time) in the log and during the burn, faulty samples, wiring. Click a header to sort. |
| **Limits** | Every abort limit: where it is active, its persistence, the closest the value came (margin and % of the sensor range), time near it and over it. Sorted closest first. |
| **Compare** | Several logs in one plot, one colour each, lined up at T0 (or at the start). |

**Save report (PDF)…** (Ctrl+S) writes an A4 PDF to keep with the test
record: the result and key numbers, the state sequence, what happened, the
worst problems, every quick set plotted (with what to look for), the X–Y plots
of the burn, every problem with its numbers, how close every abort limit came,
and min / max / mean of every channel. Choose *Web page* in the dialog for the
old one-page HTML (no plots).

![Problems of the same test](screenshot-viewer-problems.png)

![Plots: chamber pressure, pump speeds and thrust around T0](screenshot-viewer-plots.png)

![X–Y: LOX pump speed against its command, START below the line, SHUTDOWN above](screenshot-viewer-xy.png)

![The first two pages of the PDF report](screenshot-viewer-report.png)

### Speed

A plot is drawn once into a picture and drawn again only when what it shows
changes; moving the mouse redraws the cursor alone. Lines are 1 px cosmetic
pens. On the simulator's 60 s log with the Burn set (8 lines), at 1600 × 800:
a full redraw takes about 16 ms (0.40 s in v0.9.17, where a wide
antialiased pen froze the window while the mouse moved), a cursor move
about 1.6 ms.

## What it reports

It goes through every sample with the limits the PCU had at that moment and
uses the PCU's own vote for redundant sensors (`readVoted`), so its numbers
match what the PCU and the console saw.

| Kind | Critical (red) | Warning (amber) | Note (blue) |
|---|---|---|---|
| **Abort** | every abort: reason, state, hot or cold, the channel, its value and the limit | | the test before this file was aborted (a SAFE recording after a test: the PCU keeps the reason until the next ARM) |
| **Limit** | over a limit for its persistence in a row (it aborts; crossings close together, and the time just inside between them, are one row, but not added up; each sample is checked in the state the PCU checked it in, so the one that trips counts) | over a limit too briefly to abort; within 5 % of the sensor range of a limit and outside the nominal band (the console's amber rule) | |
| **Sensor** | wire broken / short / stale on an abort channel outside SAFE | the same in SAFE or on a monitor channel; redundant sensors apart; FT-14 against the LT-06 level fall | sensors not fitted |
| **Nominal** | | outside the nominal band for 500 ms (from 2 s after a state change) | |
| **Actuator** | output stage lost, watchdog latched; a contactor closed without a command (welded); a VESC fault or offline from TERMINAL COUNT on | TVC servo off its command or without feedback, main valve switches against the command, open load or a faulty output, a VESC fault before TERMINAL COUNT | VESC offline in SAFE, ARMED and SAFING (no power: contactors open) |
| **Command** | | a command the PCU refused, with the go/no-go items red at that moment (the same refusal within 1 s of the last is one row with a count) | the PCU switched check-out valves off |
| **Link** | heartbeat lost outside SAFE; in a CSV, no telemetry for more than 0.5 s outside SAFE | longest heartbeat gap at or over the timeout; in a CSV, a gap in SAFE; no START row (T0 is then taken from the PCU's time from T0) | heartbeat lost in SAFE; link statistics |
| **Data** | SD records lost (RAM ring full) while burning (losses within 1 s are one finding; their gap is not a late loop) | the same outside a burn; a PCU message with error / fail / cannot / lost; more than 4 KB of broken bytes; the PCU loop late, samples 5 ms or more apart; the file ends before SAFE / SAFING (critical in START / MAINSTAGE, or when the PCU restarted there) | the PCU loop late (samples more than 1 ms apart outside SAFE); a later boot in the same file |
| **Config** | limits file not usable (ARM refused) | abort limits bypassed | no limits in the log |

Gaps in SAFE are not reported: the PCU logs SAFE at 50 Hz by design
(`PcuRuntime::logThisTick`).

## Without a window

```bash
helios1-viewer --check LOG0001.H1L               # the summary and every problem as text
helios1-viewer --check run.csv --limits helios1-limits.txt
helios1-viewer LOG0001.H1L --tab 2 --size 1600x1000 --screenshot plots.png   # --tab 7: Plots, X–Y
helios1-viewer LOG0001.H1L --report LOG0001_report.pdf   # the PDF report
helios1-viewer LOG0001.H1L --json LOG0001_viewer.json    # key numbers and problems as JSON
```

`--check`, `--report` and `--json` exit 0 when done, 1 when the file could not
be read or written, 2 for a wrong command line. CI runs `--check` and
`--report` on the simulator's heartbeat-loss log (`tools/ci/sim_toolchain.sh`:
the hot abort must be named, the PDF must have its pages).

### How we know the viewer tells the truth

The unit tests (`tests/test_viewer_log.cpp`) check the viewer against logs
whose story is known. On top of that, CI checks it against a second program
written separately: for four simulator runs (nominal; heartbeat lost in
MAINSTAGE; a 10 s burn that runs the LOX tank low, so LT-06 aborts it; a LOX
pump overspeed, so ST-12 aborts it) the viewer's `--json` is compared with
the summary of `tools/analysis/helios1_analyze.py` on the same log by
`tools/ci/viewer_crosscheck.py`:

| Checked | Must agree to |
|---|---|
| Samples in the log | exactly |
| T0, each state's start, abort time | one log tick (1.5 ms) |
| Time in MAINSTAGE | one tick per state change |
| Mean Pc in MAINSTAGE | 2 % |
| Abort reason, channel, state | exactly |
| Closest approach to each abort limit | the viewer may not look safer than the analysis (it reads the healthy sensor of a pair, the analysis the worse one) |
| The verdict and the problem list | names what happened: no abort, the hot heartbeat abort, or the limit that aborted, as a critical problem saying "(it did)" |

The check was proven by feeding it wrong viewer numbers (abort 2 ms late, one
sample lost, Pc 3 % high, a margin too kind, a state 5 ms late, the wrong
channel, "(it did)" missing): each one failed it.

## Source

`viewer/LogData.cpp` reads the file and finds the problems (Qt Core only;
tested by `tests/test_viewer_log.cpp` with logs written by the PCU's own
runtime and the stand model, and a CSV written by the console's own
recorder). `viewer/TimePlot.cpp` is the plot against time, `viewer/XYPlot.cpp`
the X–Y plot, `viewer/Presets.h` the quick sets and what to look for,
`viewer/Report.cpp` the PDF (Qt's own PDF writer), `viewer/ViewerWindow.cpp`
the window.
