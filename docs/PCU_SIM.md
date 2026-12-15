# PCU simulator (`helios1-pcu-sim`)

Try the console and the whole test sequence on one PC, without hardware.

`helios1-pcu-sim` runs **the PCU's own code** — the sequencer (states,
interlocks, abort limits), the link runtime (protocol, heartbeat watch,
telemetry, limits pages) and the SD log writer — with the stand model of the
automated tests (`tests/plant/`) in place of the sensors and actuators. The
console (`helios1-ground`) is the real one, unchanged: it talks the real
protocol over UDP and cannot tell it is not the Teensy.

It is a PC tool for trying things, **not part of the firmware**, and the stand
model is a simple lag model tuned so the sequence runs like the real one: it
says nothing about the real engine.

## Safety

- It listens on **127.0.0.1** only (this PC), so it can never answer on the
  stand network in place of the real PCU (10.10.0.10). The console reaches it
  only with `--pcu 127.0.0.1`.
- The protocol has no simulator commands: faults and switches are set in the
  simulator's own terminal.

## Build (Linux, e.g. CachyOS / Arch)

```bash
sudo pacman -S --needed base-devel cmake ninja git qt6-base
git clone https://github.com/OdlarYurdu/Helios.git
cd Helios
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build          # optional: the automated tests
```

(Ubuntu / Debian: `sudo apt install build-essential cmake ninja-build git qt6-base-dev`.)

## Run

Two terminals, both in the `Helios` folder:

```bash
./build/helios1-pcu-sim                       # terminal 1: the "PCU"
./build/helios1-ground --pcu 127.0.0.1        # terminal 2: the console
```

The console shows **LINK** in green within a second, then live values. Run a
test as on the stand: **Test stage** (burn time) → **Set**, **ARM**,
**PRESSURIZE** (the tanks reach their band, the LOX chill-down runs by itself;
about 35 s in all), **FIRE** (T-10 s count, ignition, start, mainstage),
then **SAFE** once SAFING is reached. Every step is also printed in the
simulator's terminal.

Use your own settings file: `./build/helios1-pcu-sim --limits my-limits.txt`
(an error in it refuses ARM, as on the PCU). Give the console the same file
with `--limits` to see its values before the link is up.

### Commands in the simulator's terminal

| Command | What it does |
|---|---|
| `status` | state, last abort, console heard or not, switches, main readings |
| `switch estop off` / `on` | E-stop pressed / released (also `arm`, `valves`, `igniter`: the operator box switches) |
| `fault NAME on` / `off` | inject a fault (`faults` lists them) |
| `tanks 9` | tank size of the model in litres. At start it is `tank.lox_litres` of the settings file (6.6 built in) |
| `refill` | fill the tanks and the helium bottle (done by itself after each run) |
| `quit` | stop (the SD log is closed) |

`--fault NAME` (may be given more than once) switches a fault on from the
start, as `fault NAME on` would: for scripted runs that have no keyboard. A
name that is not in `faults` stops the simulator with exit code 2 before any
log is opened.

## Things to try

| Try | Expect |
|---|---|
| A 3 s burn, no faults | MAINSTAGE with Pc about 20 bar(a), SHUTDOWN, PURGE, SAFING; then SAFE |
| A 10 s burn with the 6.6 L tanks | the console warns before ARM; the LOX level limit stops the burn early. A settings file with `tank.lox_litres = 9` and `tank.fuel_litres = 9` (for both programs: `--limits`) makes it fit |
| `switch estop off` in any state after ARM | abort *E-stop pressed* at once (hot abort in START / MAINSTAGE) |
| `switch valves off` during PRESSURIZE … MAINSTAGE | abort *VALVES switch off* |
| Close the console during MAINSTAGE | heartbeat lost after 250 ms → hot abort (open the console again to see it) |
| `fault precharge on`, then ARM | abort *pre-charge failed* on BUS-1 after 2 s |
| `fault pack-temps on`, then ARM | TT-37 *not fitted*: abort 0.5 s after ARM (a settings file with `redline.TT-37-N.bypass = 1` lets it run) |
| `fault no-sd on` in SAFE | no limits file and no log: ARM refused ("no valid limits") |
| `fault no-sd on` in READY (or ARMED … TERMINAL) | the SD log stops: cold abort "SD card log stopped before ignition" |
| `fault no-sd on` in MAINSTAGE | the burn goes on; the console warns that the PCU's log stopped |
| `fault gauge-abs on` | PT-04 reads 1 atm low: the tanks never reach their band → PRESSURIZE time-out (60 s) |
| `fault lox-overpressure on` during PRESSURIZE | LOX tank MEOP limit (PT-04) → abort |
| `fault pt04 on` | PT-04 *Broken wire* at once; from PRESSURIZE on (its limit is active with the tanks pressed): no healthy sensor → abort |
| `fault tvc on` | TVC servo 1 stuck: *TVC servos at hold angle* stays red, FIRE refused |
| `fault igniter on`, then FIRE | no igniter current by T-0.5 s → abort; the main valves never open |
| `fault pc-low on` or `fault pump-rise on`, then FIRE | Pc under the 18.2 bar(a) floor → abort at the start or in MAINSTAGE |
| `fault overspeed on`, then FIRE | LOX pump over 30 krpm in MAINSTAGE → abort |
| `fault drift on` | PT-20-2 drifts away from PT-20-1: group warning, the safe value is used |
| `fault vesc1 on` | VESC 1 fault code 5: shown, the go/no-go "Pump controllers OK" is red and FIRE is refused; switched on in TERMINAL or IGNITION → cold abort, in START or MAINSTAGE → hot abort "pump controller (VESC) fault or offline". With the contactors open the VESCs read offline, as on the stand |

## Logs

The simulator writes the SD log the PCU would write, in `helios1-sim-logs/`
(`--log-dir DIR` to change, `--no-log` for none: then ARM is refused, as on a
PCU without a card). Turn it into CSV:

```bash
./build/helios1-logdecode helios1-sim-logs/LOG0001.H1L run1
```

The console also records every packet (50 Hz, SAFE included) as CSV in
`~/helios1-recordings` (a `_test.csv` per test). Either file
gives a report with plots: `python3 tools/analysis/helios1_analyze.py
run1_samples.csv` ([SDLOG.md](SDLOG.md#report-after-a-test)).

## A test without the console

`tools/pcu-sim/scripted_run.py` plays the console's part: heartbeats, SET
STAGE, ARM, PRESSURIZE, FIRE, SAFE, and checks what the PCU did. CI runs it
through `tools/ci/sim_toolchain.sh` (simulator, SD log, decoder, report, and
the viewer cross-check: [VIEWER.md](VIEWER.md#how-we-know-the-viewer-tells-the-truth)).

```bash
./build/helios1-pcu-sim --log-dir logs &
python3 tools/pcu-sim/scripted_run.py                            # nominal, SHUTDOWN at T+3 s
python3 tools/pcu-sim/scripted_run.py --scenario heartbeat-loss  # 1 s without heartbeat in MAINSTAGE
python3 tools/pcu-sim/scripted_run.py --scenario lox-depletion   # 10 s burn: the LT-06 limit aborts it
./build/helios1-pcu-sim --log-dir logs --fault overspeed &       # then:
python3 tools/pcu-sim/scripted_run.py --scenario overspeed       # ST-12 limit abort in START
```

It takes the console's port (5006), so close the console first.
