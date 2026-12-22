#!/usr/bin/env python3
"""The log viewer and tools/analysis/helios1_analyze.py read the same SD log
by different roads (the viewer reads the .H1L in C++; the analysis reads
helios1-logdecode's CSV in Python). Their numbers must agree, and the viewer
must name what the scenario made happen. Used by tools/ci/sim_toolchain.sh.

    viewer_crosscheck.py NAME ANALYSIS_SUMMARY.json VIEWER.json --abort none|heartbeat|redline [--channel TAG]

Exit code 0 when everything agrees; each check prints one ok/FAILED line.
"""
import argparse
import json
import sys

TICK = 0.0015  # one sample (1 ms) and rounding


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("name")
    ap.add_argument("analysis")
    ap.add_argument("viewer")
    ap.add_argument("--abort", choices=["none", "heartbeat", "redline"], required=True)
    ap.add_argument("--channel", help="redline: the channel the PCU must name, e.g. LT-06 or ST-12-1")
    a = ap.parse_args()
    an = json.load(open(a.analysis))
    vw = json.load(open(a.viewer))
    failed = []

    def want(ok, text):
        print(("ok      " if ok else "FAILED  ") + f"{a.name}: {text}")
        if not ok:
            failed.append(text)

    # The same samples, the same T0 and the same state sequence.
    want(vw["samples"] == an["rows"], f"samples: viewer {vw['samples']}, analysis {an['rows']}")
    if an["t0_s"] is None or vw["t0_s"] is None:
        want(an["t0_s"] is None and vw["t0_s"] is None, f"T0: viewer {vw['t0_s']}, analysis {an['t0_s']}")
    else:
        want(abs(vw["t0_s"] - an["t0_s"]) <= TICK, f"T0: viewer {vw['t0_s']:.3f} s, analysis {an['t0_s']:.3f} s")
    vs = [(s["state"], s["start_s"]) for s in vw["states"]]
    as_ = [(s["state"], s["start_s"]) for s in an["states"]]
    same = len(vs) == len(as_) and all(x[0] == y[0] and abs(x[1] - y[1]) <= TICK for x, y in zip(vs, as_))
    want(same, f"states: {len(vs)} in the viewer, {len(as_)} in the analysis, same names and starts")
    if not same:
        for x, y in zip(vs, as_):
            print(f"        viewer {x[0]:>16} {x[1]:10.3f}   analysis {y[0]:>16} {y[1]:10.3f}")

    # The burn: time in MAINSTAGE (the viewer adds each step, the analysis
    # takes first to last sample of each span: one sample apart per span) and
    # the chamber pressure (the viewer over all of MAINSTAGE, the analysis
    # from 0.5 s in: both the median of PT-28, PT-29-1, PT-29-2).
    spans = sum(1 for s in an["states"] if s["state"] == "MAINSTAGE")
    want(abs(vw["mainstage_s"] - an["mainstage_s"]) <= TICK * max(1, spans),
         f"MAINSTAGE: viewer {vw['mainstage_s']:.3f} s, analysis {an['mainstage_s']:.3f} s")
    pa = an.get("mainstage", {}).get("PC", {}).get("mean")
    pv = vw["pc_mean_mainstage"]
    want((pa is None) == (pv is None), f"Pc mean in MAINSTAGE in both or in none: viewer {pv}, analysis {pa}")
    if pa is not None and pv is not None:
        want(abs(pv - pa) <= 0.02 * abs(pa) + 0.05, f"Pc mean in MAINSTAGE: viewer {pv:.3f}, analysis {pa:.3f} bar(a)")

    # The abort: what the PCU wrote, read twice.
    ab = an["abort"]
    first = vw["aborts"][0] if vw["aborts"] else None
    if ab is None or first is None:
        want(ab is None and first is None, f"abort: viewer {first and first['reason']}, analysis {ab and ab['reason']}")
    else:
        want(first["reason"] == ab["reason"], f"abort reason: viewer '{first['reason']}', analysis '{ab['reason']}'")
        want((first["channel"] or None) == (ab["channel"] or None),
             f"abort channel: viewer {first['channel']}, analysis {ab['channel']}")
        want(abs(first["time_s"] - ab["time_s"]) <= TICK, f"abort time: viewer {first['time_s']:.3f} s, analysis {ab['time_s']:.3f} s")
        want(first["in_state"] == ab["in_state"], f"abort in: viewer {first['in_state']}, analysis {ab['in_state']}")

    # Abort limits: the analysis takes a pair's worse healthy sensor, the PCU
    # (and the viewer) its vote, which is never worse: the analysis margin is
    # at most the viewer's. PT-28 is the median of three in both: equal.
    compared = 0
    for lim in vw["limits"]:
        if lim["margin"] > 1e29:
            continue
        rows = [m for m in an["limit_margins"] if m["limit"] == lim["limit"] and
                ((m["side"] == "low" and lim["low"] is not None and abs(m["value"] - lim["low"]) < 1e-3) or
                 (m["side"] == "high" and lim["high"] is not None and abs(m["value"] - lim["high"]) < 1e-3))]
        if not rows:
            want(False, f"limit {lim['limit']}: watched in the viewer, not in the analysis")
            continue
        compared += 1
        ma = min(m["margin"] for m in rows)
        tol = 0.005 * abs(rows[0]["value"]) + 0.02
        bound = f"low {lim['low']:g}" if lim["low"] is not None else f"high {lim['high']:g}"
        if lim["limit"] == "PT-28":
            want(abs(lim["margin"] - ma) <= tol, f"limit PT-28 {bound}: margin viewer {lim['margin']:.3f}, analysis {ma:.3f}")
        else:
            want(ma <= lim["margin"] + tol, f"limit {lim['limit']} {bound}: margin viewer {lim['margin']:.3f} >= analysis {ma:.3f}")

    want(compared > 0, f"{compared} abort limits compared")
    # The other way round: a limit the analysis checked must be in the viewer, and evaluated.
    for m in an["limit_margins"]:
        side = "low" if m["side"] == "low" else "high"
        want(any(l["limit"] == m["limit"] and l["margin"] <= 1e29 and l[side] is not None and
                 abs(m["value"] - l[side]) < 1e-3 for l in vw["limits"]),
             f"limit {m['limit']} {side} {m['value']:g}: watched in the viewer too")

    # What the scenario made happen, as the viewer tells it.
    if a.abort == "none":
        want(first is None and not vw["verdict"].startswith("ABORTED"), f"verdict: {vw['verdict']}")
    elif a.abort == "heartbeat":
        want(first is not None and "heartbeat" in first["reason"] and "hot abort" in vw["verdict"], f"verdict: {vw['verdict']}")
    else:
        want(first is not None and first["reason"] == "a sensor crossed its limit" and first["channel"] == a.channel,
             f"abort by the {a.channel} limit: {vw['verdict']}")
        # The crossing that tripped the abort must say so (fixed in v0.9.19).
        tripped = [p for p in vw["problems"] if p["category"] == "Abort limit" and "crossed" in p["title"] and
                   a.channel.startswith(p["title"].split(" ")[0]) and p["severity"] == "CRITICAL" and "(it did)" in p["detail"]]
        want(bool(tripped), f"the {a.channel} crossing is critical and says it aborted: "
                            f"{tripped[0]['title'] if tripped else 'no such problem'}")

    if failed:
        sys.exit(f"{a.name}: {len(failed)} disagreements between the viewer and the analysis")


if __name__ == "__main__":
    main()
