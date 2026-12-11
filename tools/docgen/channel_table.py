#!/usr/bin/env python3
"""Channel table of HEL1-ELEC-002 §5.2, generated from common/src/channels.cpp.

    python3 tools/docgen/channel_table.py EN   > table.md
    python3 tools/docgen/channel_table.py AZ
    python3 tools/docgen/channel_table.py --fill docs/electronics/*.md

The code is the source: change a channel in channels.cpp, then run this and
paste the table into docs/electronics/HEL1-ELEC-002_RevC*_*.md
(tools/docgen/build_docs.sh does it between the CHANNEL-TABLE markers).
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
ROW = re.compile(
    r'\{"(?P<tag>[^"]+)",\s*"(?P<name>[^"]+)",\s*Unit::(?P<unit>\w+),\s*(?P<lo>[-\d.f]+),\s*(?P<hi>[-\d.f]+),'
    r'\s*Role::(?P<role>\w+),\s*"(?P<daq>[^"]+)",\s*Signal::(?P<sig>\w+)\}')

UNIT = {"Bar": "bar", "BarA": "bar(a)", "DegC": "°C", "Percent": "%", "Krpm": "krpm", "GRms": "g rms",
        "Lps": "L/s", "BarRms": "bar rms", "KN": "kN", "A": "A", "V": "V", "Deg": "°"}

SIG = {
    "EN": {"Loop4to20mA": "4–20 mA", "Rtd": "PT100", "Ratiometric": "0.5–4.5 V", "LoadCell": "Load cell",
           "PointLevel": "Point level", "Pulse": "Pulse", "Accel": "ADXL1001", "Calculated": "Calculated",
           "Thermocouple": "Type K", "Iepe": "IEPE", "HallAcs724": "Hall ACS724", "HallHass400": "Hall HASS 400-S",
           "Divider": "Divider + AMC1311B", "Ntc": "NTC 10 k", "Can": "VESC CAN", "Pot": "Pot"},
    "AZ": {"Loop4to20mA": "4–20 mA", "Rtd": "PT100", "Ratiometric": "0.5–4.5 V", "LoadCell": "Yük hücrəsi",
           "PointLevel": "Nöqtəvi səviyyə", "Pulse": "İmpuls", "Accel": "ADXL1001", "Calculated": "Hesablanır",
           "Thermocouple": "K tipli termocüt", "Iepe": "IEPE", "HallAcs724": "Hall ACS724",
           "HallHass400": "Hall HASS 400-S", "Divider": "Bölücü + AMC1311B", "Ntc": "NTC 10 k", "Can": "VESC CAN",
           "Pot": "Potensiometr"},
}
ROLE = {
    "EN": {"Monitor": "Monitor", "Control": "Control", "Abort": "Abort", "ControlAbort": "Control + abort"},
    "AZ": {"Monitor": "İzləmə", "Control": "İdarə", "Abort": "Abort", "ControlAbort": "İdarə + abort"},
}
HEAD = {
    "EN": "| Tag | Name | Range | Signal | DAQ | Role |",
    "AZ": "| Teq | Ad | Diapazon | Siqnal | DAQ | Rol |",
}
WET = {"EN": "dry / wet", "AZ": "quru / yaş"}

# Azerbaijani names, by the English name without the "(1)" / "A" suffix.
AZ_NAME = {
    "He bottle pressure": "He balonunun təzyiqi",
    "He bottle temperature": "He balonunun temperaturu",
    "Regulator outlet pressure": "Tənzimləyici çıxışında təzyiq",
    "LOX tank pressure": "LOX çəninin təzyiqi",
    "LOX tank temperature": "LOX çəninin temperaturu",
    "LOX tank level": "LOX çənində səviyyə",
    "Fuel tank pressure": "Yanacaq çəninin təzyiqi",
    "Fuel tank temperature": "Yanacaq çəninin temperaturu",
    "Fuel tank level": "Yanacaq çənində səviyyə",
    "LOX pump inlet temperature": "LOX nasosu girişində temperatur",
    "LOX pump inlet pressure": "LOX nasosu girişində təzyiq",
    "LOX pump speed": "LOX nasosunun sürəti",
    "LOX pump vibration": "LOX nasosunun vibrasiyası",
    "LOX pump outlet pressure": "LOX nasosu çıxışında təzyiq",
    "LOX flow (from injector dP)": "LOX sərfi (injektor dP-dən)",
    "LOX injector inlet pressure": "LOX injektoru girişində təzyiq",
    "LOX injector inlet temperature": "LOX injektoru girişində temperatur",
    "Fuel pump inlet temperature": "Yanacaq nasosu girişində temperatur",
    "Fuel pump inlet pressure": "Yanacaq nasosu girişində təzyiq",
    "Fuel pump speed": "Yanacaq nasosunun sürəti",
    "Fuel pump vibration": "Yanacaq nasosunun vibrasiyası",
    "Fuel pump outlet pressure": "Yanacaq nasosu çıxışında təzyiq",
    "Fuel flow": "Yanacaq sərfi",
    "Jacket inlet pressure": "Soyutma köynəyi girişində təzyiq",
    "Jacket inlet temperature": "Soyutma köynəyi girişində temperatur",
    "Jacket middle temperature": "Soyutma köynəyinin ortasında temperatur",
    "Jacket outlet pressure": "Soyutma köynəyi çıxışında təzyiq",
    "Jacket outlet temperature": "Soyutma köynəyi çıxışında temperatur",
    "Fuel injector manifold pressure": "Yanacaq injektor kollektorunda təzyiq",
    "Chamber pressure (static)": "Kamera təzyiqi (statik)",
    "Dyn. chamber pressure (rms, FS 69 bar pk)": "Kamera təzyiqi, dinamik (rms, FS 69 bar pk)",
    "Chamber pressure backup": "Kamera təzyiqi, ehtiyat",
    "Chamber wall temperature": "Kamera divarının temperaturu",
    "Throat wall temperature": "Boğaz divarının temperaturu",
    "Nozzle wall temperature": "Ucluq (nozzle) divarının temperaturu",
    "Injector head vibration (rms, FS 500 g pk)": "İnjektor başlığının vibrasiyası (rms, FS 500 g pk)",
    "Thrust": "Dartı qüvvəsi",
    "Igniter current": "Alışdırıcı cərəyanı",
    "Battery 1 current (LOX pump)": "Batareya 1 cərəyanı (LOX nasosu)",
    "Battery 2 current (fuel pump)": "Batareya 2 cərəyanı (yanacaq nasosu)",
    "Battery 1 voltage (LOX pump)": "Batareya 1 gərginliyi (LOX nasosu)",
    "Battery 2 voltage (fuel pump)": "Batareya 2 gərginliyi (yanacaq nasosu)",
    "Pack 1 temperature": "Batareya bloku 1 temperaturu",
    "Pack 2 temperature": "Batareya bloku 2 temperaturu",
    "Pack 3 temperature": "Batareya bloku 3 temperaturu",
    "Pack 4 temperature": "Batareya bloku 4 temperaturu",
    "LOX motor controller temp": "LOX mühərrik kontrollerinin temperaturu",
    "LOX controller temp (VESC)": "LOX kontrollerinin temperaturu (VESC)",
    "Fuel motor controller temp": "Yanacaq mühərrik kontrollerinin temperaturu",
    "Fuel controller temp (VESC)": "Yanacaq kontrollerinin temperaturu (VESC)",
    "Controller 1 bus voltage": "Kontroller 1 şin gərginliyi",
    "Controller 2 bus voltage": "Kontroller 2 şin gərginliyi",
    "TVC servo 1 position": "TVC servo 1 mövqeyi",
    "TVC servo 2 position": "TVC servo 2 mövqeyi",
    "LOX level 25 % point": "LOX səviyyəsi, 25 % nöqtəsi",
    "LOX level 50 % point": "LOX səviyyəsi, 50 % nöqtəsi",
    "LOX level 75 % point": "LOX səviyyəsi, 75 % nöqtəsi",
    "LOX level 100 % point": "LOX səviyyəsi, 100 % nöqtəsi",
}


def az_name(name):
    m = re.match(r"^(.*?) \((\d)\)$", name)  # "... (1)"
    if m:
        return f"{AZ_NAME[m.group(1)]} ({m.group(2)})"
    m = re.match(r"^(Battery \d (?:current|voltage)) ([AB]) (\(.*\))$", name)  # "Battery 1 current A (LOX pump)"
    if m:
        base = AZ_NAME[f"{m.group(1)} {m.group(3)}"]
        head, tail = base.split(" (", 1)
        return f"{head} {m.group(2)} ({tail}"
    return AZ_NAME[name]


def num(s):
    v = float(s.rstrip("f"))
    return f"{v:g}"


def rows():
    src = (ROOT / "common" / "src" / "channels.cpp").read_text(encoding="utf-8")
    body = src[src.index("const ChannelInfo kChannels"):src.index("const SensorGroup kGroups")]
    return [m.groupdict() for m in ROW.finditer(body)]


def daq(d):
    m = re.match(r"CAN (\d)", d)
    return f"CAN1 · ESC {m.group(1)}" if m else d


def table(lang):
    out = [HEAD[lang], "|---|---|---|---|---|---|"]
    for r in rows():
        name = r["name"] if lang == "EN" else az_name(r["name"])
        rng = WET[lang] if r["unit"] == "Wet" else f'{num(r["lo"])} … {num(r["hi"])} {UNIT[r["unit"]]}'
        out.append(f'| {r["tag"]} | {name} | {rng} | {SIG[lang][r["sig"]]} | {daq(r["daq"])} | {ROLE[lang][r["role"]]} |')
    return "\n".join(out)


def fill(path):
    """Replace the table between the CHANNEL-TABLE markers of a Markdown file."""
    p = pathlib.Path(path)
    text = p.read_text(encoding="utf-8")
    m = re.search(r"<!-- CHANNEL-TABLE:BEGIN (EN|AZ) -->\n.*?<!-- CHANNEL-TABLE:END -->", text, re.S)
    if not m:
        sys.exit(f"{path}: no CHANNEL-TABLE markers")
    new = f"<!-- CHANNEL-TABLE:BEGIN {m.group(1)} -->\n{table(m.group(1))}\n<!-- CHANNEL-TABLE:END -->"
    p.write_text(text[:m.start()] + new + text[m.end():], encoding="utf-8")


if __name__ == "__main__":
    if len(sys.argv) > 2 and sys.argv[1] == "--fill":
        for f in sys.argv[2:]:
            fill(f)
        sys.exit(0)
    lang = sys.argv[1] if len(sys.argv) > 1 else "EN"
    t = table(lang)
    n = t.count("\n") - 1
    assert n == 78, f"expected 78 channels, found {n}"
    print(t)
