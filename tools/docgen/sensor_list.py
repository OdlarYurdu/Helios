#!/usr/bin/env python3
"""docs/sensors/SENSOR_LIST.md from the sensor list workbook and the channel table.

    python3 tools/docgen/sensor_list.py            # writes docs/sensors/SENSOR_LIST.md
    python3 tools/docgen/sensor_list.py --check    # only checks the ID -> channel map

The workbook (docs/sensors/HELIOS1_SensorList_RevA.xlsx) owns the parts,
suppliers and prices; common/src/channels.cpp owns the channels and where
they are wired. Every one of the 78 channels must belong to exactly one row:
the script stops if a channel is missing or used twice. Needs openpyxl; the
workbook must hold calculated values (save it once in Excel or LibreOffice).
"""
import pathlib
import re
import sys

import openpyxl

ROOT = pathlib.Path(__file__).resolve().parents[2]
XLSX = ROOT / "docs/sensors/HELIOS1_SensorList_RevA.xlsx"
OUT = ROOT / "docs/sensors/SENSOR_LIST.md"
ROW = re.compile(r'\{"(?P<tag>[^"]+)",\s*"[^"]+",\s*Unit::\w+,\s*[-\d.f]+,\s*[-\d.f]+,\s*Role::(?P<role>\w+),'
                 r'\s*"(?P<daq>[^"]+)",\s*Signal::(?P<sig>\w+)\}')

# Sensor list ID -> channel tags (common/src/channels.cpp).
TAGS = {
    "1": ["PT-01"], "2": ["TT-02"], "3": ["PT-03-1", "PT-03-2"], "4": ["PT-04"], "5": ["TT-05"], "6a": ["LT-06"],
    "6b": ["LP-06-25", "LP-06-50", "LP-06-75", "LP-06-100"], "7": ["PT-07-1", "PT-07-2"], "8": ["TT-08"],
    "9a": ["LT-09"], "9b": [], "10": ["TT-10-1", "TT-10-2"], "11": ["PT-11"], "12a": ["ST-12-1", "ST-12-2"],
    "12b": ["VT-12-1", "VT-12-2"], "13": ["PT-13"], "14": ["FT-14"], "14-opt": [], "15": ["PT-15"], "16": ["TT-16"],
    "17": ["TT-17"], "18": ["PT-18-1", "PT-18-2"], "19a": ["ST-19-1", "ST-19-2"], "19b": ["VT-19-1", "VT-19-2"],
    "20": ["PT-20-1", "PT-20-2"], "21": ["FT-21-1", "FT-21-2"], "22": ["PT-22"], "23": ["TT-23"], "24": ["TT-24"],
    "25": ["PT-25"], "26": ["TT-26-1", "TT-26-2"], "27": ["PT-27"], "28": ["PT-28"], "28-D": ["PT-28D"],
    "29": ["PT-29-1", "PT-29-2"], "30": ["TT-30"], "31": ["TT-31-1", "TT-31-2"], "32": ["TT-32"], "33": ["VT-33"],
    "34": ["WT-34"], "35": ["IT-35-1", "IT-35-2"], "36a": ["IT-36-1A", "IT-36-1B", "IT-36-2A", "IT-36-2B"],
    "36b": ["ET-36-1A", "ET-36-1B", "ET-36-2A", "ET-36-2B"], "37": ["TT-37-1", "TT-37-2", "TT-37-3", "TT-37-4"],
    "38": ["TT-38-1", "TT-38-2"], "39": ["TT-39-1", "TT-39-2"], "40": ["ZT-40-1", "ZT-40-2"],
    "ESC": ["BUS-1", "BUS-2", "TT-38-CAN", "TT-39-CAN"],
}


def channels():
    text = (ROOT / "common/src/channels.cpp").read_text(encoding="utf-8")
    return {m["tag"]: m for m in ROW.finditer(text)}


def check(chan):
    used = [t for tags in TAGS.values() for t in tags]
    missing = sorted(set(chan) - set(used))
    twice = sorted({t for t in used if used.count(t) > 1})
    unknown = sorted(set(used) - set(chan))
    if missing or twice or unknown:
        sys.exit(f"sensor_list: missing {missing}, used twice {twice}, not a channel {unknown}")
    return len(used)


def cell(v):
    if v is None:
        return ""
    if isinstance(v, bool):
        return str(v)
    if isinstance(v, int):
        return f"{v:,}"
    if isinstance(v, float):
        v = f"{v:,.2f}".rstrip("0").rstrip(".")
    return str(v).replace("|", "/").replace("\n", " ").strip()


def daq(d):
    if d.startswith("CAN "):
        return f"VESC {d[4]}"
    return d


def main():
    chan = channels()
    n = check(chan)
    if "--check" in sys.argv:
        print(f"sensor_list: {len(TAGS)} rows cover all {n} channels once")
        return
    wb = openpyxl.load_workbook(XLSX, data_only=True)
    S, E, B = wb["Sensors"], wb["Electronics"], wb["Budget"]
    if S["M5"].value is None:
        sys.exit("sensor_list: the workbook has no calculated values: open and save it in Excel or LibreOffice")
    out = []
    w = out.append
    w("# HELIOS 1 — Sensor list Rev A\n")
    w("Generated from [`HELIOS1_SensorList_RevA.xlsx`](HELIOS1_SensorList_RevA.xlsx) and "
      "[`common/src/channels.cpp`](../../common/src/channels.cpp) by `tools/docgen/sensor_list.py`: "
      "edit the workbook, then run the script. What each file is and what changed: [README.md](README.md).\n")
    w(f"{cell(S['A2'].value.replace(' | ', ' · '))}\n")
    w("## Budget\n")
    w("| Item | USD |\n|---|---:|")
    for r in range(4, 16):
        a, b = B.cell(r, 1).value, B.cell(r, 2).value
        if a:
            w(f"| {cell(a)} | {cell(b)} |")
    for r in range(18, 21):
        if B.cell(r, 1).value:
            w(f"\n{cell(B.cell(r, 1).value)}")
    w("\n## Sensors\n")
    w("Group A = quality, 1 unit; B = cheap, 2 units, voted; C = cheap, 1 unit. "
      "*Channels* are the tags in the software and the schematic, with where each is wired "
      "(S = ADS131M08 board, D = AD7606, L = ADS1220, R = MAX31865, T = MAX31856, HS = pulse input, "
      "A = Teensy ADC).\n")
    w("| ID | Measurement | Grp | Qty | Range | Output | What to buy | Channels (wired to) | USD | Funding |")
    w("|---|---|---|---:|---|---|---|---|---:|---|")
    notes = []
    for r in range(5, S.max_row + 1):
        i = S.cell(r, 1).value
        if i is None:
            continue
        i = str(i)
        tags = TAGS[i]
        where = ", ".join(f"{t} ({daq(chan[t]['daq'])})" for t in tags) or "—"
        v = [cell(S.cell(r, c).value) for c in range(1, 17)]
        w(f"| {v[0]} | {v[1]} | {v[2]} | {v[3]} | {v[4]} | {v[5]} | {v[6]} | {where} | {v[12]} | {v[13]} |")
        if v[15]:
            notes.append(f"- **{v[0]} {v[1]}.** {v[15]}")
    w("\n### Notes\n")
    w("\n".join(notes))
    w("\n## Signal conditioning and support parts\n")
    w("| Part | Qty | Used for | USD | Funding | Price source |\n|---|---:|---|---:|---|---|")
    for r in range(4, E.max_row + 1):
        if E.cell(r, 1).value:
            v = [cell(E.cell(r, c).value) for c in range(1, 13)]
            w(f"| {v[0]} | {v[1]} | {v[2]} | {v[8]} | {v[9]} | {v[10]} |")
    w("\n## Links, suppliers, spares\n")
    w("Supplier links, backup links, link status, spares and the search words for AliExpress are in the "
      "workbook (sheets *Sensors*, *Spares*, *To find (Haci)*).")
    OUT.write_text("\n".join(out) + "\n", encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)} ({n} channels)")


if __name__ == "__main__":
    main()
