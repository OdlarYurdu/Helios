#!/usr/bin/env bash
# Whole tool chain on the simulator: helios1-pcu-sim writes an SD log while
# tools/pcu-sim/scripted_run.py runs a test, helios1-logdecode turns the log into
# CSV, tools/analysis/helios1_analyze.py writes the report, and the report must
# say what really happened. Two runs: nominal (no abort) and heartbeat loss in
# MAINSTAGE (hot abort, fuel main 200 ms after the LOX main). About 2 minutes.
#
#   tools/ci/sim_toolchain.sh [build-dir] [work-dir]      # defaults: build, sim-runs
set -euo pipefail
build=${1:-build}
work=${2:-sim-runs}
here=$(cd "$(dirname "$0")/../.." && pwd)
rm -rf "$work"
mkdir -p "$work"

run() {  # run <name> <scenario>
    local name=$1 scenario=$2
    mkdir -p "$work/$name/logs"
    "$build/helios1-pcu-sim" --log-dir "$work/$name/logs" > "$work/$name/sim.txt" 2>&1 &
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
python3 "$here/tools/analysis/helios1_analyze.py" --compare \
    "$work/nominal/nominal_samples.csv" "$work/hbloss/hbloss_samples.csv" --out "$work/compare"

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
