#!/usr/bin/env bash
# Whole tool chain on the simulator: helios1-pcu-sim writes an SD log while
# tools/pcu-sim/scripted_run.py runs a test, helios1-logdecode turns the log into
# CSV, tools/analysis/helios1_analyze.py writes the report, and the report must
# say what really happened. Four runs: nominal (no abort), heartbeat loss in
# MAINSTAGE (hot abort, fuel main 200 ms after the LOX main), a 10 s burn that
# runs the LOX tank low (LT-06 aborts it) and a LOX pump overspeed (ST-12
# aborts it). Then the console replays the second log and saves a picture
# after the abort, and the log viewer reads every log: its numbers must agree
# with the analysis (tools/ci/viewer_crosscheck.py) and it must name what
# happened. About 4 minutes.
#
#   tools/ci/sim_toolchain.sh [build-dir] [work-dir]      # defaults: build, sim-runs
set -euo pipefail
build=${1:-build}
work=${2:-sim-runs}
here=$(cd "$(dirname "$0")/../.." && pwd)
rm -rf "$work"
mkdir -p "$work"

run() {  # run <name> <scenario> [simulator options, e.g. --fault overspeed]
    local name=$1 scenario=$2
    shift 2
    mkdir -p "$work/$name/logs"
    "$build/helios1-pcu-sim" --log-dir "$work/$name/logs" "$@" > "$work/$name/sim.txt" 2>&1 &
    local sim=$!
    sleep 1
    python3 "$here/tools/pcu-sim/scripted_run.py" --scenario "$scenario" || { kill $sim; exit 1; }
    sleep 0.5
    kill $sim
    wait $sim 2>/dev/null || true
    local log
    log=$(ls "$work/$name/logs"/LOG*.H1L | tail -1)
    "$build/helios1-logdecode" "$log" "$work/$name/$name"
    python3 "$here/tools/analysis/helios1_analyze.py" "$work/$name/${name}_samples.csv"
}

run nominal nominal
run hbloss heartbeat-loss
run lox lox-depletion
run overspeed overspeed --fault overspeed
python3 "$here/tools/analysis/helios1_analyze.py" --compare \
    "$work/nominal/nominal_samples.csv" "$work/hbloss/hbloss_samples.csv" --out "$work/compare"

# The console replays the heartbeat-loss SD log (no network port opened) and
# saves the window 0.5 s after the abort it finds.
if [ -x "$build/helios1-ground" ]; then
    hlog=$(ls "$work/hbloss/logs"/LOG*.H1L | tail -1)
    QT_QPA_PLATFORM=offscreen "$build/helios1-ground" --replay "$hlog" --screenshot "$work/hbloss/replay_start.png" > "$work/hbloss/replay.txt"
    cat "$work/hbloss/replay.txt"
    abort_s=$(sed -n 's/^abort at \([0-9.]*\) s$/\1/p' "$work/hbloss/replay.txt")
    [ -n "$abort_s" ] || { echo "FAILED  replay: the console found no abort in the log"; exit 1; }
    at=$(python3 -c "print($abort_s + 0.5)")
    QT_QPA_PLATFORM=offscreen "$build/helios1-ground" --replay "$hlog" --at "$at" \
        --screenshot "$work/hbloss/replay_after_abort.png"
fi

# The log viewer reads the same SD log: it must name the hot abort and its reason.
if [ -n "${CI:-}" ] && ! [ -x "$build/helios1-viewer" -a -x "$build/helios1-ground" ]; then
    echo "FAILED  no console or viewer in $build: their checks would be skipped"; exit 1
fi
if [ -x "$build/helios1-viewer" ]; then
    hlog=$(ls "$work/hbloss/logs"/LOG*.H1L | tail -1)
    QT_QPA_PLATFORM=offscreen "$build/helios1-viewer" --check "$hlog" > "$work/hbloss/viewer.txt"
    head -8 "$work/hbloss/viewer.txt"
    grep -q '^verdict   ABORTED in MAINSTAGE .*no heartbeat.* · hot abort$' "$work/hbloss/viewer.txt" ||
        { echo "FAILED  viewer: no hot abort for the heartbeat loss"; exit 1; }
    echo "ok      viewer: hot abort in MAINSTAGE, heartbeat"
    QT_QPA_PLATFORM=offscreen "$build/helios1-viewer" "$hlog" --tab 2 --size 1600x1000 \
        --screenshot "$work/hbloss/viewer_plots.png"
    # The PDF report (Save report): a real PDF with the plot pages.
    QT_QPA_PLATFORM=offscreen "$build/helios1-viewer" "$hlog" --report "$work/hbloss/report.pdf"
    python3 - "$work/hbloss/report.pdf" <<'EOF'
import sys
data = open(sys.argv[1], "rb").read()
pages = data.count(b"/Type /Page") - data.count(b"/Type /Pages")
ok = data.startswith(b"%PDF-") and pages >= 6 and len(data) > 100_000
print(("ok      " if ok else "FAILED  ") + f"viewer: PDF report, {pages} pages, {len(data) // 1024} kB")
sys.exit(0 if ok else 1)
EOF
    # Every run: the viewer's numbers against the analysis of the same log.
    check_viewer() {  # check_viewer <name> <none|heartbeat|redline> [channel]
        local name=$1 abort=$2 channel=${3:-}
        local log
        log=$(ls "$work/$name/logs"/LOG*.H1L | tail -1)
        QT_QPA_PLATFORM=offscreen "$build/helios1-viewer" "$log" --json "$work/$name/viewer.json" > /dev/null
        python3 "$here/tools/ci/viewer_crosscheck.py" "$name" "$work/$name/${name}_analysis/summary.json" \
            "$work/$name/viewer.json" --abort "$abort" ${channel:+--channel "$channel"}
    }
    check_viewer nominal none
    check_viewer hbloss heartbeat
    check_viewer lox redline LT-06
    check_viewer overspeed redline ST-12-1
fi

python3 - "$work" <<'EOF'
import json, sys
work = sys.argv[1]
nom = json.load(open(f"{work}/nominal/nominal_analysis/summary.json"))
hbl = json.load(open(f"{work}/hbloss/hbloss_analysis/summary.json"))
errors = []
def want(ok, text):
    print(("ok      " if ok else "FAILED  ") + text)
    if not ok:
        errors.append(text)
want(nom["abort"] is None, "nominal: no abort")
# The stage time counts from T0: START (1 s) plus MAINSTAGE.
want(abs(nom["mainstage_s"] + 1.0 - 3.0) < 0.05, f"nominal: SHUTDOWN at T+{nom['mainstage_s'] + 1.0:.3f} s, stage set to 3 s")
want(19.0 < nom["mainstage"]["PC"]["mean"] < 21.0, f"nominal: Pc mean {nom['mainstage']['PC']['mean']} bar")
want(nom["fuel_main_after_lox_main_ms"] == 200, f"nominal: fuel main {nom['fuel_main_after_lox_main_ms']} ms after LOX")
a = hbl["abort"] or {}
want("heartbeat" in a.get("reason", ""), f"heartbeat loss: abort reason '{a.get('reason')}'")
want(a.get("in_state") == "MAINSTAGE" and a.get("hot") is True, "heartbeat loss: hot abort in MAINSTAGE")
want(hbl["fuel_main_after_lox_main_ms"] == 200, f"heartbeat loss: fuel main {hbl['fuel_main_after_lox_main_ms']} ms after LOX")
want(hbl["max_heartbeat_gap_ms"] >= 250, f"heartbeat loss: longest heartbeat gap {hbl['max_heartbeat_gap_ms']} ms")
sys.exit(1 if errors else 0)
EOF
