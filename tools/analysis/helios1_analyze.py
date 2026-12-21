#!/usr/bin/env python3
"""HELIOS 1: plots and a short report of one test, or a comparison of tests.

    python3 tools/analysis/helios1_analyze.py LOG0007_samples.csv
    python3 tools/analysis/helios1_analyze.py helios1_20261211_101500_test.csv  # console recording
    python3 tools/analysis/helios1_analyze.py --compare run6_samples.csv run7_samples.csv

Input: the decoder's `_samples.csv` (every 1 ms from the PCU's SD card; the
`_events.csv` and `_limits.csv` next to it are read when present), or the
console's recording (50 per second, no events or limits).

Output, in a folder next to the input (or --out): `report.md`, `summary.json`
(the same numbers for scripts) and PNG plots: the whole session, then the
burn from T-2 s: chamber pressure with its limits, pump speeds, feed
pressures, temperatures, levels, battery. --compare draws the chamber
pressure and pump speeds of several tests against time from T0.

An analysis tool for after a test: it reads files only and is not part of
anything that runs the stand. Needs matplotlib and numpy
(`pip install matplotlib`).
"""
import argparse
import csv
import json
import pathlib
import re
import sys

import numpy as np

STATES = ["SAFE", "ARMED", "PRESSURIZE", "LOX CHILL-DOWN", "READY / HOLD", "TERMINAL COUNT",
          "IGNITION", "START", "MAINSTAGE", "SHUTDOWN", "PURGE", "SAFING"]
HOT = {"START", "MAINSTAGE"}
# Bits of the outputs column (common/include/helios/io.h, namespace out).
OUT_BITS = {"V10 LOX main": 0, "V15 fuel main": 1, "V8 LOX tank outlet": 2, "V13 fuel tank outlet": 3,
            "V11 LOX chill": 4, "E1 igniter": 8, "K1 contactor": 9, "K2 contactor": 10}
STATUS_TEXT = {1: "wire broken", 2: "short", 3: "stale", 4: "not fitted"}

# Plots: file name, title, channels (absent ones are skipped), unit.
BURN_PLOTS = [
    ("pumps", "Pump speeds and commands",
     ["ST-12-1", "ST-12-2", "ST-19-1", "ST-19-2", "pump1_krpm", "pump2_krpm"], "krpm"),
    ("feed", "Tank, pump inlet and outlet pressures",
     ["PT-04", "PT-07-1", "PT-07-2", "PT-11", "PT-18-1", "PT-18-2", "PT-13", "PT-20-1", "PT-20-2"], "bar / bar(a)"),
    ("temperatures", "LOX pump inlet, jacket and throat temperatures",
     ["TT-10-1", "TT-10-2", "TT-26-1", "TT-26-2", "TT-31-1", "TT-31-2"], "°C"),
    ("levels", "Tank levels", ["LT-06", "LT-09"], "%"),
    ("battery", "Battery currents and voltages",
     ["IT-36-1A", "IT-36-1B", "IT-36-2A", "IT-36-2B", "ET-36-1A", "ET-36-1B", "ET-36-2A", "ET-36-2B"], "A / V"),
]
STATS = ["PC", "ST-12-1", "ST-12-2", "ST-19-1", "ST-19-2", "PT-13", "PT-20-1", "PT-20-2", "PT-11", "PT-18-1",
         "PT-18-2", "PT-04", "PT-07-1", "PT-07-2", "TT-10-1", "TT-10-2", "LT-06", "LT-09", "IT-36-1A", "IT-36-2A",
         "ET-36-1A", "ET-36-2A"]
CHAMBER = ["PT-28", "PT-29-1", "PT-29-2"]  # group PT-28 in common/src/channels.cpp: the PCU takes the median


class Run:
    """One test: columns as numpy arrays, state names, abort texts."""

    def __init__(self, path):
        self.path = pathlib.Path(path)
        with open(self.path, newline="", encoding="utf-8") as f:
            rows = csv.reader(f)
            head = next(rows, None)
            if not head:
                sys.exit(f"{path}: empty file")
            # The last row of a recording that was cut (power, full disk) is
            # often half a row.
            data = [r for r in rows if r]
            whole = [r for r in data if len(r) == len(head)]
            self.bad_rows = len(data) - len(whole)
            data = whole
        col = {name: i for i, name in enumerate(head)}
        if "tick_ms" in col:
            self.kind, tcol = "sd", "t_s"
            self.status_of = lambda tag: f"{tag}_status"
            pump = {"pump1_krpm": "pump1_krpm", "pump2_krpm": "pump2_krpm"}
        elif "ground_s" in col:
            self.kind, tcol = "console", "ground_s"
            self.status_of = lambda tag: f"status_{tag}"
            pump = {"pump1_krpm": "pump1_cmd_krpm", "pump2_krpm": "pump2_cmd_krpm"}
        else:
            sys.exit(f"{path}: neither a decoder _samples.csv nor a console recording")
        if not data:
            sys.exit(f"{path}: no rows")

        def num(name, cast=float):
            i = col[name]
            return np.array([cast(float(r[i])) if r[i] not in ("", "nan") else np.nan for r in data])

        self.t = num(tcol)
        self.state = [r[col["state"]] for r in data]
        self.reason = [r[col["abort_reason"]] for r in data]
        self.channel = [r[col["abort_channel"]] for r in data]
        # The decoder writes the output bits in hex (0x0301), the console in decimal.
        bits = lambda s: int(s, 16) if s.startswith("0x") else int(float(s or 0))
        self.outputs = np.array([bits(r[col["outputs"]]) for r in data])
        first = head.index("PT-01") if "PT-01" in col else len(head)
        self.tags = [h for h in head[first:] if not h.endswith("_status") and not h.startswith("status_")]
        self.cols = {}
        for tag in self.tags:
            self.cols[tag] = num(tag)
            s = self.status_of(tag)
            if s in col:
                self.cols[s] = np.array([int(float(r[col[s]] or 0)) for r in data])
        for name, src in pump.items():
            if src in col:
                self.cols[name] = num(src)
        self.cols["PC"] = self.chamber()
        stem = self.path.name[: -len("_samples.csv")] if self.path.name.endswith("_samples.csv") else None
        self.events = self._read_side(stem, "_events.csv")
        self.limits = self._read_side(stem, "_limits.csv")

    def _read_side(self, stem, suffix):
        if stem is None:
            return []
        p = self.path.with_name(stem + suffix)
        if not p.exists():
            return []
        with open(p, newline="", encoding="utf-8") as f:
            return list(csv.DictReader(f))

    def healthy(self, tag):
        v = self.cols[tag].copy()
        s = self.cols.get(self.status_of(tag))
        if s is not None:
            v[s != 0] = np.nan
        return v

    def chamber(self):
        units = [self.healthy(t) for t in CHAMBER if t in self.cols]
        if not units:
            return np.full_like(self.t, np.nan)
        with np.errstate(all="ignore"):
            return np.nanmedian(np.vstack(units), axis=0) if len(units) > 1 else units[0]

    def group(self, tag, high):
        """A limit's value as the PCU sees it: PT-28 the median of three; a pair
        its worse healthy unit (the higher one for a high limit). Conservative:
        the PCU averages a pair that agrees."""
        if tag == "PT-28":
            return self.cols["PC"]
        members = [c for c in self.tags if c == tag or re.fullmatch(re.escape(tag) + r"(-\d|[AB])", c)]
        if not members:
            return None
        units = np.vstack([self.healthy(c) for c in members])
        with np.errstate(all="ignore"):
            return np.nanmax(units, axis=0) if high else np.nanmin(units, axis=0)

    def segments(self):
        out, start = [], 0
        for i in range(1, len(self.state) + 1):
            if i == len(self.state) or self.state[i] != self.state[start]:
                out.append((self.state[start], float(self.t[start]), float(self.t[i - 1])))
                start = i
        return out


def analyse(run):
    seg = run.segments()
    i0 = next((i for i, s in enumerate(run.state) if s == "START"), None)
    t0 = float(run.t[i0]) if i0 is not None else None
    rel = lambda t: round(t - t0, 3) if t0 is not None else None
    res = {"file": str(run.path), "kind": run.kind, "rows": len(run.t),
           "duration_s": round(float(run.t[-1] - run.t[0]), 3),
           "states": [{"state": s, "start_s": round(a, 3), "length_s": round(b - a, 3)} for s, a, b in seg],
           "t0_s": t0}

    # Abort: the first row that carries a reason after one that does not. The
    # PCU keeps the reason until the next ARM, so a file that starts with one
    # (the SAFE recording after a test) did not see that abort.
    none = lambda r: not r or r == "none"
    res["abort_before_file"] = None if none(run.reason[0]) else run.reason[0]
    ab = next((i for i in range(1, len(run.reason)) if not none(run.reason[i]) and none(run.reason[i - 1])), None)
    if ab is not None:
        before = run.state[ab - 1]
        res["abort"] = {"reason": run.reason[ab], "channel": run.channel[ab] or None,
                        "time_s": round(float(run.t[ab]), 3), "in_state": before,
                        "t_from_t0_s": rel(float(run.t[ab])), "hot": before in HOT}
    else:
        res["abort"] = None

    # The file should end with the test over; else it was cut.
    res["ends_in"] = run.state[-1]
    res["cut"] = run.state[-1] not in ("SAFE", "SAFING")
    res["bad_rows"] = run.bad_rows

    # Valves and switches: every change.
    changes = {}
    for name, bit in OUT_BITS.items():
        on = (run.outputs >> bit) & 1
        idx = np.nonzero(np.diff(on))[0] + 1
        changes[name] = [{"t_s": round(float(run.t[i]), 3), "on": bool(on[i]), "t_from_t0_s": rel(float(run.t[i]))}
                         for i in idx]
    res["outputs"] = changes
    lox_close = [c["t_s"] for c in changes["V10 LOX main"] if not c["on"]]
    fuel_close = [c["t_s"] for c in changes["V15 fuel main"] if not c["on"]]
    res["fuel_main_after_lox_main_ms"] = (round((fuel_close[-1] - lox_close[-1]) * 1000)
                                          if lox_close and fuel_close else None)

    # Mainstage: length, and values from 0.5 s in (after the start transient).
    ms = [(a, b) for s, a, b in seg if s == "MAINSTAGE"]
    res["mainstage_s"] = round(sum(b - a for a, b in ms), 3) if ms else 0.0
    res["mainstage"] = {}
    if ms:
        a, b = ms[0]
        sel = (run.t >= a + 0.5) & (run.t <= b)
        if not sel.any():
            sel = (run.t >= a) & (run.t <= b)
        for tag in STATS:
            if tag in run.cols:
                v = run.cols[tag][sel] if tag == "PC" else run.healthy(tag)[sel]
                v = v[np.isfinite(v)]
                if v.size:
                    res["mainstage"][tag] = {"mean": round(float(v.mean()), 3), "min": round(float(v.min()), 3),
                                             "max": round(float(v.max()), 3), "std": round(float(v.std()), 3)}

    # How close each abort limit came, in the states it is active in. The PCU
    # checks the limits before it runs the sequencer, so a sample is judged in
    # the state of the sample before it (the first sample after MAINSTAGE ends
    # still meets the MAINSTAGE limits), as the log viewer does too.
    margins = []
    st_idx = np.array([STATES.index(s) if s in STATES else 0 for s in run.state])
    if st_idx.size > 1:
        st_idx = np.concatenate((st_idx[:1], st_idx[:-1]))
    for lim in run.limits:
        active = ((int(lim["states_mask"], 16) >> st_idx) & 1).astype(bool)
        if not active.any():
            continue
        for side in ("low", "high"):
            if not lim[side]:
                continue
            v = run.group(lim["limit"], side == "high")
            if v is None:
                continue
            v = v[active]
            v = v[np.isfinite(v)]
            if not v.size:
                continue
            limit = float(lim[side])
            worst = float(v.max() if side == "high" else v.min())
            margins.append({"limit": lim["limit"], "side": side, "value": limit, "worst": round(worst, 3),
                            "margin": round(limit - worst if side == "high" else worst - limit, 3),
                            "placeholder": lim["placeholder"] == "1", "bypassed": bool(lim.get("bypass"))})
    res["limit_margins"] = sorted(margins, key=lambda m: m["margin"])

    # Sensor health while the stand is not SAFE.
    live = np.array([s != "SAFE" for s in run.state])
    health = {}
    no_status = []
    for tag in run.tags:
        s = run.cols.get(run.status_of(tag))
        if s is None:
            no_status.append(tag)
            continue
        bad = s[live] if live.any() else s
        codes = {STATUS_TEXT.get(int(c), str(int(c))): int((bad == c).sum()) for c in np.unique(bad) if c != 0}
        if codes:
            health[tag] = codes
    res["sensor_health"] = health
    res["no_status"] = no_status

    # From the events file (SD log only).
    res["commands"] = [{"t_s": float(e["t_s"]), "detail": f'{e["name"]} {e["detail"]}'}
                       for e in run.events if e["type"] == "command"]
    quiet = ("StateChanged", "StageSet", "HeartbeatBack", "PrechargeDone")
    res["warnings"] = [{"t_s": float(e["t_s"]), "detail": f'{e["name"]}: {e["detail"]}'}
                       for e in run.events if e["type"] in ("event", "actuators") and e["name"] not in quiet]
    gaps = [int(m.group(1)) for e in run.events if e["type"] == "link"
            for m in [re.search(r"max_hb_gap_ms=(\d+)", e["detail"])] if m]
    res["max_heartbeat_gap_ms"] = max(gaps) if gaps else None
    res["limits_in_use"] = next((e["detail"] for e in run.events if e["type"] == "limits"), None)
    return res


def shade(ax, run, t0):
    colors = {"IGNITION": "#fff3c4", "START": "#ffe0b3", "MAINSTAGE": "#d9f2d9", "SHUTDOWN": "#f2d9d9",
              "PURGE": "#e6e6f2"}
    for s, a, b in run.segments():
        if s in colors:
            ax.axvspan(a - t0, b - t0, color=colors[s], zorder=0, lw=0, label=s.lower())


def plots(run, res, out):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    files = []
    fig, ax = plt.subplots(figsize=(11, 3.2))
    ax.step(run.t, [STATES.index(s) if s in STATES else -1 for s in run.state], where="post", color="#333")
    ax.set_yticks(range(len(STATES)), STATES, fontsize=7)
    ax.set_xlabel("time from the start of the log, s")
    ax.set_title(f"{run.path.name}: states")
    if res["abort"]:
        ax.axvline(res["abort"]["time_s"], color="red", lw=1)
        ax.text(res["abort"]["time_s"], len(STATES) - 1, " ABORT", color="red", va="top", fontsize=8)
    ax.grid(alpha=0.3)
    fig.tight_layout()
    fig.savefig(out / "session.png", dpi=110)
    plt.close(fig)
    files.append("session.png")

    t0 = res["t0_s"]
    if t0 is None:
        t0 = float(run.t[0])
        a, b, xl = float(run.t[0]), float(run.t[-1]), "time from the start of the log, s"
    else:
        end = next((st["start_s"] + st["length_s"] for st in res["states"] if st["state"] == "PURGE"), None)
        a, b, xl = t0 - 2.0, (end if end is not None else float(run.t[-1])) + 0.5, "time from T0, s"
    sel = (run.t >= a) & (run.t <= b)
    x = run.t[sel] - t0

    def finish(fig, ax, name, title, unit):
        shade(ax, run, t0)
        if res["abort"]:
            ax.axvline(res["abort"]["time_s"] - t0, color="red", lw=1, label="abort")
        ax.set_xlim(a - t0, b - t0)
        ax.set_title(title)
        ax.set_xlabel(xl)
        ax.set_ylabel(unit)
        ax.grid(alpha=0.3)
        ax.legend(fontsize=7, ncol=4, loc="best")
        fig.tight_layout()
        fig.savefig(out / name, dpi=110)
        plt.close(fig)
        files.append(name)

    fig, ax = plt.subplots(figsize=(11, 4))
    for tag in CHAMBER:
        if tag in run.cols:
            ax.plot(x, run.cols[tag][sel], lw=0.7, alpha=0.6, label=tag)
    ax.plot(x, run.cols["PC"][sel], color="black", lw=1.4, label="median (what the PCU uses)")
    for lim in run.limits:
        if lim["limit"] == "PT-28":
            for side, style in (("low", "--"), ("high", ":")):
                if lim[side]:
                    ax.axhline(float(lim[side]), color="red", ls=style, lw=1,
                               label=f"abort {'<' if side == 'low' else '>'} {lim[side]}"
                                     + (" (placeholder)" if lim["placeholder"] == "1" else ""))
    finish(fig, ax, "burn_chamber.png", "Chamber pressure", "bar(a)")

    for name, title, tags, unit in BURN_PLOTS:
        tags = [t for t in tags if t in run.cols]
        if not tags:
            continue
        fig, ax = plt.subplots(figsize=(11, 4))
        for tag in tags:
            ax.plot(x, run.cols[tag][sel], lw=0.9, ls="--" if tag.startswith("pump") else "-",
                    label=tag.replace("_krpm", " command"))
        finish(fig, ax, f"burn_{name}.png", title, unit)
    return files


def fmt(v):
    return "–" if v is None else f"{v:g}"


def burn_ended(res):
    """The burn reached SHUTDOWN in this file."""
    return any(s["state"] == "SHUTDOWN" for s in res["states"])


def report(run, res, files, out):
    L = [f"# Test report: `{run.path.name}`", ""]
    src = "PCU SD log (decoder, 1 kHz)" if run.kind == "sd" else "console recording (50 Hz)"
    L.append(f"Source: {src}; {res['rows']} rows over {res['duration_s']} s.")
    if res["limits_in_use"]:
        L.append(f"Limits in use: {res['limits_in_use']}.")
    L += ["", "## Result", ""]
    a = res["abort"]
    if a:
        when = f" (T{a['t_from_t0_s']:+g} s)" if a["t_from_t0_s"] is not None else ""
        kind = "hot: controlled shutdown" if a["hot"] else "cold: safing"
        chan = f", channel {a['channel']}" if a["channel"] else ""
        L.append(f"**ABORT** in {a['in_state']} ({kind}): **{a['reason']}**{chan}, at {a['time_s']} s{when}.")
    elif res["t0_s"] is not None:
        L.append("No abort: the burn ran to its end." if burn_ended(res) else "No abort up to the end of the file.")
    else:
        L.append("No abort, no burn (the log has no START).")
    if res["cut"]:
        L += ["", f"**The file ends in {res['ends_in']}**: the test was not over. The PCU lost its power, the log or "
              "the recording stopped, or the file was not copied whole. What happened next is not here."]
    if res["abort_before_file"]:
        L += ["", f"The test before this file was aborted: {res['abort_before_file']} (the PCU keeps the reason until "
              "the next ARM)."]
    if res["bad_rows"]:
        L += ["", f"{res['bad_rows']} incomplete row(s) skipped."]
    L.append("")
    L.append(f"- Mainstage: {res['mainstage_s']} s.")
    if res["fuel_main_after_lox_main_ms"] is not None:
        L.append(f"- Fuel main closed {res['fuel_main_after_lox_main_ms']} ms after the LOX main "
                 "(sequence: LOX first, fuel 200 ms later).")
    if res["max_heartbeat_gap_ms"] is not None:
        L.append(f"- Longest gap between console heartbeats: {res['max_heartbeat_gap_ms']} ms "
                 "(the PCU aborts after 250 ms).")
    L += ["", "## States", "", "| State | Start, s | Length, s |", "|---|---|---|"]
    L += [f"| {s['state']} | {s['start_s']} | {s['length_s']} |" for s in res["states"]]
    if res["mainstage"]:
        L += ["", "## Mainstage (from 0.5 s in)", "", "| Channel | Mean | Min | Max | Std |", "|---|---|---|---|---|"]
        for tag, v in res["mainstage"].items():
            name = "Pc (median of PT-28, PT-29-1, PT-29-2)" if tag == "PC" else tag
            L.append(f"| {name} | {v['mean']:g} | {v['min']:g} | {v['max']:g} | {v['std']:g} |")
    if res["limit_margins"]:
        L += ["", "## How close each abort limit came", "",
              "In the states each limit is active in. A pair counts its worse unit (the PCU averages a pair "
              "that agrees, so its margin is at least this); PT-28 is the median of three, as in the PCU. "
              "Below 0: the value passed the limit (the PCU aborts only after the limit's hold time).", "",
              "| Limit | Abort when | Worst value | Margin | Note |", "|---|---|---|---|---|"]
        for m in res["limit_margins"]:
            note = " ".join(x for x in ("**bypassed**" if m["bypassed"] else "",
                                        "placeholder" if m["placeholder"] else "") if x)
            flag = " ⚠" if m["margin"] < 0 else ""
            L.append(f"| {m['limit']} | {'<' if m['side'] == 'low' else '>'} {m['value']:g} | {m['worst']:g} | "
                     f"{m['margin']:g}{flag} | {note} |")
    L += ["", "## Valves and switches", "",
          "| Output | Changes (on / off at s from T0; from the start of the log if no burn) |", "|---|---|"]
    for name, ch in res["outputs"].items():
        parts = []
        for c in ch:
            t = c["t_from_t0_s"] if c["t_from_t0_s"] is not None else c["t_s"]
            parts.append(f"{'on' if c['on'] else 'off'} {fmt(t)}")
        L.append(f"| {name} | {', '.join(parts) or 'no change'} |")
    L += ["", "## Sensor health (not SAFE)", ""]
    if res["sensor_health"]:
        unit = "ms" if run.kind == "sd" else "rows at 50 Hz"
        L += [f"| Channel | Time not OK ({unit}) |", "|---|---|"]
        for tag, v in res["sensor_health"].items():
            L.append(f"| {tag} | " + ", ".join(f"{k}: {n}" for k, n in v.items()) + " |")
    elif not res["no_status"]:
        L.append("Every channel healthy.")
    if res["no_status"]:
        n = len(res["no_status"])
        L += ["", f"**Not known for {n} of {len(run.tags)} channels**: the file has no status column for "
              + (", ".join(res["no_status"]) if n <= 8 else f"{', '.join(res['no_status'][:8])} …") + "."]
    if res["warnings"]:
        L += ["", "## Events and warnings", ""]
        L += [f"- {w['t_s']:.3f} s: {w['detail']}" for w in res["warnings"]]
    if res["commands"]:
        L += ["", "## Commands", ""]
        L += [f"- {c['t_s']:.3f} s: {c['detail']}" for c in res["commands"]]
    L += ["", "## Plots", ""] + [f"![{f}]({f})" for f in files]
    (out / "report.md").write_text("\n".join(L) + "\n", encoding="utf-8")


def compare(runs, out):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    results = [analyse(r) for r in runs]
    fig, axes = plt.subplots(3, 1, figsize=(11, 9), sharex=True)
    for run, res in zip(runs, results):
        if res["t0_s"] is None:
            continue
        x = run.t - res["t0_s"]
        sel = (x >= -2) & (x <= res["mainstage_s"] + 4)
        lbl = run.path.name.replace("_samples.csv", "")
        axes[0].plot(x[sel], run.cols["PC"][sel], lw=1, label=lbl)
        for ax, tags in ((axes[1], ["ST-12-1", "ST-12-2"]), (axes[2], ["ST-19-1", "ST-19-2"])):
            units = [run.healthy(t) for t in tags if t in run.cols]
            if units:
                with np.errstate(all="ignore"):
                    ax.plot(x[sel], np.nanmean(np.vstack(units), axis=0)[sel], lw=1, label=lbl)
    titles = ["Chamber pressure (median)", "LOX pump speed (mean of ST-12)", "Fuel pump speed (mean of ST-19)"]
    for ax, title, unit in zip(axes, titles, ["bar(a)", "krpm", "krpm"]):
        ax.set_title(title)
        ax.set_ylabel(unit)
        ax.grid(alpha=0.3)
        ax.legend(fontsize=7)
    axes[-1].set_xlabel("time from T0, s")
    fig.tight_layout()
    fig.savefig(out / "compare.png", dpi=110)
    plt.close(fig)

    L = ["# Comparison", "", "| Test | Result | Mainstage, s | Pc mean | Pc min | ST-12-1 mean | ST-19-1 mean |",
         "|---|---|---|---|---|---|---|"]
    for run, res in zip(runs, results):
        m = res["mainstage"]

        def g(tag, k):
            return fmt(m[tag][k]) if tag in m else "–"

        if res["abort"]:
            result = f"ABORT: {res['abort']['reason']}"
        else:
            result = ("no burn" if res["t0_s"] is None else "ran to its end" if burn_ended(res)
                      else f"file ends in {res['ends_in']}")
        L.append(f"| {run.path.name} | {result} | {res['mainstage_s']} | {g('PC', 'mean')} | {g('PC', 'min')} | "
                 f"{g('ST-12-1', 'mean')} | {g('ST-19-1', 'mean')} |")
    L += ["", "![compare](compare.png)"]
    (out / "report.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    (out / "summary.json").write_text(json.dumps(results, indent=1, default=str), encoding="utf-8")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("files", nargs="+", help="_samples.csv from the decoder, or a console recording")
    ap.add_argument("--compare", action="store_true", help="compare several tests")
    ap.add_argument("--out", help="output folder (default: next to the first input)")
    a = ap.parse_args()
    first = pathlib.Path(a.files[0])
    stem = first.name.replace("_samples.csv", "").replace(".csv", "")
    out = pathlib.Path(a.out) if a.out else first.with_name(("compare_" if a.compare else "") + stem + "_analysis")
    out.mkdir(parents=True, exist_ok=True)
    if a.compare:
        compare([Run(f) for f in a.files], out)
    else:
        if len(a.files) > 1:
            sys.exit("one file, or --compare for several")
        run = Run(first)
        res = analyse(run)
        files = plots(run, res, out)
        report(run, res, files, out)
        (out / "summary.json").write_text(json.dumps(res, indent=1, default=str), encoding="utf-8")
    print(f"wrote {out / 'report.md'}")


if __name__ == "__main__":
    main()
