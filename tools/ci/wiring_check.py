#!/usr/bin/env python3
"""HELIOS 1: check the wiring schematic against the code.

KiCad's ERC only sees connectivity (every symbol pin is passive), so it cannot
tell whether PT-04 really lands on the AFE input the firmware reads. This
script reads the netlist exported from the schematic and checks it against:

  common/src/channels.cpp   every DAQ slot (S1.0, R.3, D.2, HS4, A1, ...)
                            leads to the sensor with that tag
  firmware/src/pins.h       every Teensy pin, the decoder outputs (kAfeY,
                            kLoadCellY, kRtdY0, kTcY0) and the DRDY lines
  common/include/helios/io.h, common/src/io.cpp
                            A20 OUTn drives output n, A21 INn reads input n,
                            each supply group is read back on its input
plus structural rules: no net with a single pin, no sensor return that only
joins other sensors (floating), at most one supply on a rail.

The netlist is committed (hardware/wiring/HELIOS1_wiring.netlist.xml) with
the hashes of the schematic files it came from, so CI needs no KiCad. After
changing the schematic, re-export with KiCad 7 or later:

    python3 tools/ci/wiring_check.py --update      # needs kicad-cli
    python3 tools/ci/wiring_check.py               # the check (CI)
    python3 tools/ci/wiring_check.py --selftest    # breaks the netlist on
                                                   # purpose, expects failures
"""

from __future__ import annotations

import argparse
import copy
import hashlib
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WIRING = Path("hardware/wiring")
NETLIST = WIRING / "HELIOS1_wiring.netlist.xml"
HASHES = WIRING / "HELIOS1_wiring.netlist.sha256"
TOP = WIRING / "HELIOS1_wiring.kicad_sch"

# Field devices carry an ISA-style tag (PT-04, TT-37-1, ZSO-10); boards,
# supplies and chips do not (A11, PS2, U5).
FIELD_TAG = re.compile(r"^[A-Z]{1,3}-\d")


# ---- netlist ------------------------------------------------------------------
class Netlist:
    def __init__(self, root: ET.Element):
        self.parts: dict[str, str] = {}
        for c in root.find("components"):
            self.parts[c.get("ref")] = (c.findtext("value") or "").strip()
        self.nets: dict[str, list[tuple[str, str]]] = {}
        self.pin: dict[tuple[str, str], str] = {}
        for n in root.find("nets"):
            nodes = []
            for node in n:
                ref, num = node.get("ref"), node.get("pin")
                fn = node.get("pinfunction") or num
                if fn.endswith("_" + num):  # KiCad 9+ appends the pin number
                    fn = fn[: -len(num) - 1]
                nodes.append((ref, fn))
                self.pin[(ref, fn)] = n.get("name")
            self.nets[n.get("name")] = nodes

    def net(self, ref: str | None, fn: str) -> str | None:
        return self.pin.get((ref, fn))

    def refs(self, net: str | None) -> set[str]:
        return {r for r, _ in self.nets.get(net, [])} if net else set()

    def nodes(self, net: str | None) -> list[tuple[str, str]]:
        return self.nets.get(net, []) if net else []

    def teensy(self) -> dict[int, tuple[str, str]]:
        """Teensy pin number -> (pin name on A5, net)."""
        out = {}
        for (ref, fn), net in self.pin.items():
            m = re.match(r"^(\d+)_(.+)$", fn)
            if ref == "A5" and m:
                out[int(m.group(1))] = (fn, net)
        return out


# ---- code ---------------------------------------------------------------------
def read(rel: str) -> str:
    return (ROOT / rel).read_text(encoding="utf-8")


def parse_channels(src: str) -> list[tuple[str, str]]:
    body = src.split("kChannels[kChannelCount] = {", 1)[1].split("};", 1)[0]
    rows = re.findall(
        r'\{"([^"]+)",\s*"[^"]*",\s*Unit::\w+,\s*[-\d.f]+,\s*[-\d.f]+,\s*Role::\w+,\s*"([^"]*)",\s*Signal::\w+\}', body
    )
    if len(rows) != body.count('{"'):
        raise SystemExit("wiring_check: could not parse every row of kChannels in channels.cpp")
    return rows


def parse_pins(src: str) -> dict[str, list[int]]:
    pins: dict[str, list[int]] = {}
    src = re.sub(r"//[^\n]*", "", src)
    for decl in re.findall(r"constexpr uint8_t ([^;]+);", src):
        if "sizeof" in decl:
            continue
        if m := re.fullmatch(r"\s*(k\w+)\[\d*\]\s*=\s*\{([^}]*)\}\s*", decl):
            pins[m.group(1)] = [int(x) for x in re.findall(r"\d+", m.group(2))]
            continue
        for name, val in re.findall(r"(k\w+)\s*=\s*(\d+)\b", decl):  # also "kI2cSda = 18, kI2cScl = 19"
            pins[name] = [int(val)]
    return pins


def parse_enum(src: str, ns: str) -> list[str]:
    body = re.search(r"namespace %s \{\s*enum : uint8_t \{(.*?)\};" % ns, src, re.S).group(1)
    body = re.sub(r"//[^\n]*", "", body)
    names = [x.split("=")[0].strip() for x in body.split(",")]
    return [n for n in names if n and n != "COUNT"]


def parse_outputs(src: str) -> list[tuple[str, str]]:
    body = src.split("kOutputs[out::COUNT] = {", 1)[1].split("};", 1)[0]
    return re.findall(r'\{"([^"]+)",\s*"[^"]*",\s*SupplyGroup::(\w+)', body)


def parse_supply_inputs(src: str) -> dict[str, str]:
    return dict(re.findall(r"case SupplyGroup::(\w+): return in::(\w+);", src))


# ---- checks -------------------------------------------------------------------
class Report:
    def __init__(self):
        self.errors: list[str] = []
        self.checks = 0

    def check(self, ok: bool, msg: str):
        self.checks += 1
        if not ok:
            self.errors.append(msg)


def decoder_target(nl: Netlist, decoder: str | None, y: int, cs_pin: str) -> str | None:
    """The part whose pin cs_pin sits on output Y<y> of the decoder."""
    for ref, fn in nl.nodes(nl.net(decoder, f"Y{y}")):
        if ref != decoder and fn == cs_pin:
            return ref
    return None


def find_decoder(nl: Netlist, enable_net: str) -> str | None:
    return next((ref for ref, fn in nl.nodes(enable_net) if fn == "~E1"), None)


def check_channels(nl: Netlist, rep: Report, rows, pins, teensy):
    dec_s = find_decoder(nl, "CS_EN_S")
    dec_t = find_decoder(nl, "CS_EN_T")
    rep.check(dec_s is not None and dec_t is not None, "decoders: no 74HC154 enable on CS_EN_S / CS_EN_T")
    afe = [decoder_target(nl, dec_s, y, "CS") for y in pins["kAfeY"]]
    lc = [decoder_target(nl, dec_s, y, "CS") for y in pins["kLoadCellY"]]
    for i, ref in enumerate(afe):
        rep.check(ref is not None, f"pins.h kAfeY[{i}]: decoder {dec_s} Y{pins['kAfeY'][i]} reaches no AFE board CS")
    for i, ref in enumerate(lc):
        rep.check(ref is not None, f"pins.h kLoadCellY[{i}]: decoder {dec_s} Y{pins['kLoadCellY'][i]} reaches no ADS1220 CS")
    fast_net = teensy.get(pins["kFastCs"][0], (None, None))[1]
    fast = next((r for r, f in nl.nodes(fast_net) if f == "CS" and r != "A5"), None)
    rep.check(fast is not None, f"pins.h kFastCs (pin {pins['kFastCs'][0]}) reaches no AD7606 CS")

    def lands(net, tag):
        return tag in nl.refs(net)

    def through_conditioner(net, tag):
        # an ADC input fed by a conditioner output OUTm: the sensor sits on CHm_SIG
        for ref, fn in nl.nodes(net):
            m = re.match(r"^OUT(\d+)$", fn)
            if m and lands(nl.net(ref, f"CH{m.group(1)}_SIG"), tag):
                return True
        return False

    for tag, daq in rows:
        where = f"{tag} ({daq})"
        if daq == "CALC" or daq.startswith("CAN"):
            continue
        if m := re.fullmatch(r"S(\d)\.(\d)", daq):
            s = int(m.group(1))
            board = afe[s - 1] if 1 <= s <= len(afe) else None
            k = m.group(2)
            net = nl.net(board, f"CH{k}_IN") or nl.net(board, f"CH{k}_IN+")
            rep.check(board is not None and lands(net, tag), f"{where}: not on {board} CH{k} (net {net})")
        elif m := re.fullmatch(r"R\.(\d)", daq):
            n = int(m.group(1))
            y = pins["kRtdY0"][0] + n
            board = decoder_target(nl, dec_t, y, f"CS{n}")
            rep.check(board is not None and lands(nl.net(board, f"CH{n}_F+"), tag), f"{where}: decoder {dec_t} Y{y} / CH{n} does not reach it")
        elif m := re.fullmatch(r"T\.(\d)", daq):
            n = int(m.group(1))
            y = pins["kTcY0"][0] + n
            board = decoder_target(nl, dec_t, y, f"CS{n}")
            rep.check(board is not None and lands(nl.net(board, f"CH{n}_T+"), tag), f"{where}: decoder {dec_t} Y{y} / CH{n} does not reach it")
        elif m := re.fullmatch(r"L\.(\d)", daq):
            n = int(m.group(1))
            board = lc[n] if n < len(lc) else None
            rep.check(board is not None and lands(nl.net(board, "AIN1"), tag), f"{where}: not on load-cell board {board} AIN1")
        elif m := re.fullmatch(r"D\.(\d)", daq):
            vin = f"V{int(m.group(1)) + 1}"
            net = nl.net(fast, vin)
            rep.check(lands(net, tag) or through_conditioner(net, tag), f"{where}: not on {fast} {vin}")
        elif m := re.fullmatch(r"HS(\d)", daq):
            n = int(m.group(1))
            net = teensy.get(pins["kPulseIn"][n], (None, None))[1]
            board = next((r for r, f in nl.nodes(net) if f == f"HS{n}_OUT"), None)
            rep.check(board is not None and lands(nl.net(board, f"HS{n}_IN"), tag),
                      f"{where}: Teensy pin {pins['kPulseIn'][n]} does not lead to it through HS{n}")
        elif m := re.fullmatch(r"A(\d)", daq):
            n = int(m.group(1))
            net = teensy.get(pins["kNtcIn"][n], (None, None))[1]
            rep.check(lands(net, tag), f"{where}: Teensy pin {pins['kNtcIn'][n]} (A{n}) is not wired to it")
        else:
            rep.check(False, f"{where}: unknown DAQ slot")

    # inputs that are references, not channels
    s3 = afe[2] if len(afe) > 2 else None
    rep.check(nl.net(s3, "CH6_IN") == "+5V_REF", f"S3.6 must read +5V_REF (ratiometric correction), is {nl.net(s3, 'CH6_IN')}")
    dyn = {daq: tag for tag, daq in rows if daq.startswith("D.")}
    for vin, of in (("V7", "D.0"), ("V8", "D.1")):  # IEPE bias read-back (sensor_frontend.cpp)
        ok = any(dyn.get(of) in nl.refs(nl.net(r, "IN_(bias)")) for r, _ in nl.nodes(nl.net(fast, vin)))
        rep.check(ok, f"AD7606 {vin}: must carry the IEPE bias of {dyn.get(of)} ({of})")

    # every field device in the schematic is a channel, an A21 input or an A20 load
    tags = {t for t, _ in rows}
    seen = {r for (ref, fn), net in nl.pin.items() if ref in ("A20", "A21") for r in nl.refs(net)}
    for ref in nl.parts:
        if FIELD_TAG.match(ref) and ref not in tags and ref not in seen:
            rep.check(False, f"{ref}: a sensor in the schematic but not in channels.cpp")


TEENSY_NETS = {  # pins.h name -> net, in order for arrays
    "kCsAddr": ["CS_A0", "CS_A1", "CS_A2", "CS_A3"],
    "kCsEnS": ["CS_EN_S"], "kCsEnT": ["CS_EN_T"],
    "kAdcSync": ["ADC_SYNC"], "kDrdyS": ["DRDY_S"], "kDrdyS2": ["DRDY_S2"],
    "kFastCs": ["CS_F"], "kFastBusy": ["DRDY_F"], "kFastConvst": ["FAST_CONVST"], "kFastReset": ["FAST_RST"],
    "kI2cSda": ["I2C_SDA"], "kI2cScl": ["I2C_SCL"], "kDioInt": ["DIO_INT"], "kDoEn": ["DO_EN"],
    "kWatchdogKick": ["WDT_KICK"], "kCan1Tx": ["CAN1_TX"], "kCan1Rx": ["CAN1_RX"],
    "kServoPwm": ["SERVO1_PWM", "SERVO2_PWM"],
    "kPulseIn": ["HS0", "HS1", "HS2", "HS3", "HS4", "HS5"],
    "kNtcIn": ["NTC1", "NTC2", "NTC3", "NTC4"],
}


def check_teensy(nl: Netlist, rep: Report, pins, teensy):
    for name, nets in TEENSY_NETS.items():
        rep.check(name in pins and len(pins[name]) == len(nets), f"pins.h: {name} missing or of the wrong length")
        for i, want in enumerate(nets):
            have = pins.get(name, [])
            p = have[i] if i < len(have) else None
            got = teensy.get(p, (None, None))[1]
            idx = f"[{i}]" if len(nets) > 1 else ""
            rep.check(got == want, f"pins.h {name}{idx} = pin {p}: schematic net {got}, expected {want}")
    for name, word in (("kMon24V", "24V_MON"), ("kMon5V", "5V_MON")):
        p = pins.get(name, [None])[0]
        rep.check(word in teensy.get(p, ("", ""))[0], f"pins.h {name} = pin {p}: A5 pin is not the {word} input")
    dec_s, dec_t = find_decoder(nl, "CS_EN_S"), find_decoder(nl, "CS_EN_T")
    for dec in (dec_s, dec_t):
        for i in range(4):
            rep.check(nl.net(dec, f"A{i}") == f"CS_A{i}", f"{dec} A{i} not on CS_A{i}")
        rep.check(nl.net(dec, "~E2") == "0V", f"{dec} ~E2 must be tied to 0V")
    afe = [decoder_target(nl, dec_s, y, "CS") for y in pins["kAfeY"]]
    lc = [decoder_target(nl, dec_s, y, "CS") for y in pins["kLoadCellY"]]
    rep.check((afe[0], "DRDY") in nl.nodes("DRDY_S"), "DRDY_S (kDrdyS) must come from AFE-S1 (the firmware paces S1, S3..S5 on it)")
    rep.check((afe[1], "DRDY") in nl.nodes("DRDY_S2"), "DRDY_S2 (kDrdyS2) must come from AFE-S2")
    clk = {nl.net(b, "CLKIN") for b in afe}
    sync = {nl.net(b, "SYNC/RST") for b in afe}
    rep.check(len(clk) == 1 and None not in clk, f"the 5 AFE boards must share one CLKIN net, have {clk}")
    rep.check(sync == {"ADC_SYNC"}, f"the 5 AFE boards must share ADC_SYNC, have {sync}")
    rep.check(any(f == "SET1" for _, f in nl.nodes("DO_EN")), "DO_EN must drive the watchdog SET1 (off while DO_EN is low)")
    rep.check(any(f == "EN_IN" for _, f in nl.nodes("DO_EN")), "DO_EN must go into the watchdog latch AND gate")
    rep.check(("A20", "EN") in nl.nodes("DO_EN_HW"), "A20 EN must be DO_EN_HW (DO_EN AND latch)")
    sck = teensy.get(27, (None, None))[1]
    for board in [b for b in afe + lc if b]:
        rep.check(nl.net(board, "SCLK") == sck, f"{board} SCLK not on SPI1 SCK (pin 27)")


def check_io(nl: Netlist, rep: Report, out_enum, outputs, in_enum, supply):
    rep.check(len(out_enum) == len(outputs) == 16, f"io: {len(out_enum)} outputs in io.h, {len(outputs)} in io.cpp, expected 16")
    for n, (tag, _group) in enumerate(outputs):
        net = nl.net("A20", f"OUT{n}")
        if tag.startswith("OUT"):  # spare
            rep.check(net is None or net.startswith("unconnected"), f"A20 OUT{n} is spare in io.cpp but wired ({net})")
        else:
            rep.check(tag in nl.refs(net), f"A20 OUT{n} must drive {tag} (io.cpp kOutputs[{n}]), net {net} has {sorted(nl.refs(net) - {'A20'})}")
    expect = {  # io.h input name -> how the schematic shows it
        "ZSO10_LOX_MAIN_OPEN": ("ref", "ZSO-10"), "ZSC10_LOX_MAIN_CLOSED": ("ref", "ZSC-10"),
        "ZSO15_FUEL_MAIN_OPEN": ("ref", "ZSO-15"), "ZSC15_FUEL_MAIN_CLOSED": ("ref", "ZSC-15"),
        "K1_AUX": ("node", ("K1", "X2")), "K2_AUX": ("node", ("K2", "X2")),
        "SAFE_CHAIN": ("net", "24V_SAFE"), "ARM_KEY": ("net", "24V_ARM"),
        "VALVES_SW": ("net", "24V_VALVE"), "IGNITER_SW": ("net", "24V_IGN"), "WDT_OK": ("node", ("U9", "Q")),
    }
    a21 = {}
    for (ref, fn), net in nl.pin.items():
        m = re.fullmatch(r"IN(\d+)(_.*)?", fn)
        if ref == "A21" and m and fn != f"IN{m.group(1)}_24V":
            a21[int(m.group(1))] = net
    for n, name in enumerate(in_enum):
        kind, what = expect.get(name, (None, None))
        net = a21.get(n)
        ok = (kind == "ref" and what in nl.refs(net)) or (kind == "node" and what in nl.nodes(net)) or (kind == "net" and net == what)
        rep.check(ok, f"A21 IN{n} must read {name} ({what}), net {net}")
    group_pin = {"Valve": "V_VALVE", "Igniter": "V_IGN", "Arm": "V_ARM"}
    for group, pin in group_pin.items():
        inp = supply.get(group)
        if inp not in in_enum:  # also when io.cpp was rewritten and nothing was read from it
            rep.check(False, f"supply group {group}: no read-back input found in io.cpp (got {inp})")
            continue
        rep.check(nl.net("A20", pin) == a21.get(in_enum.index(inp)),
                  f"supply group {group}: A20 {pin} is not the net read on in::{inp}")


# Pins that put a voltage on a net: converter outputs, the reference, the
# Teensy 3.3 V regulator, fuse block outputs and the 5 V of each ESC.
SOURCE_FN = re.compile(r"^(OUT\+|\+5V|\+15V|-15V|\+5V_REF|3V3_OUT|F\d+_\d+A|CAN_5V)$")


def is_source(ref: str, fn: str) -> bool:
    return bool(SOURCE_FN.match(fn)) and (ref.startswith(("PS", "U", "FB")) or ref == "A5" or fn == "CAN_5V")


def check_structure(nl: Netlist, rep: Report):
    for name, nodes in nl.nets.items():
        if name.startswith("unconnected"):
            continue
        rep.check(len(nodes) > 1, f"net {name}: only one pin ({nodes})")
        rep.check(not all(FIELD_TAG.match(r) for r, _ in nodes),
                  f"net {name}: joins only field devices {sorted({r for r, _ in nodes})}: floating, it reaches no board")
        src = [(r, f) for r, f in nodes if is_source(r, f)]
        rep.check(len(src) <= 1, f"net {name}: more than one supply drives it {src}")


def run_checks(nl: Netlist) -> Report:
    rep = Report()
    pins = parse_pins(read("firmware/src/pins.h"))
    teensy = nl.teensy()
    check_channels(nl, rep, parse_channels(read("common/src/channels.cpp")), pins, teensy)
    check_teensy(nl, rep, pins, teensy)
    io_h, io_cpp = read("common/include/helios/io.h"), read("common/src/io.cpp")
    check_io(nl, rep, parse_enum(io_h, "out"), parse_outputs(io_cpp), parse_enum(io_h, "in"), parse_supply_inputs(io_cpp))
    check_structure(nl, rep)
    return rep


# ---- netlist freshness ----------------------------------------------------------
def hashes() -> str:
    files = sorted((ROOT / WIRING).glob("*.kicad_sch")) + [ROOT / WIRING / "helios.kicad_sym"]
    lines = []
    for f in files:
        data = f.read_bytes().replace(b"\r\n", b"\n")
        lines.append(f"{hashlib.sha256(data).hexdigest()}  {f.name}")
    return "\n".join(lines) + "\n"


def update():
    cli = shutil.which("kicad-cli")
    if not cli:
        raise SystemExit("wiring_check --update: kicad-cli not found (KiCad 7 or later)")
    out = ROOT / NETLIST
    subprocess.run([cli, "sch", "export", "netlist", "--format", "kicadxml", "-o", str(out), str(ROOT / TOP)], check=True)
    # drop the export date and tool version: the file then only changes with the schematic
    text = out.read_text(encoding="utf-8")
    text = re.sub(r"\s*<date>[^<]*</date>", "", text)
    text = re.sub(r"\s*<tool>[^<]*</tool>", "", text)
    out.write_text(text, encoding="utf-8")
    (ROOT / HASHES).write_text(hashes(), encoding="utf-8")
    print(f"wrote {NETLIST} and {HASHES}")


# ---- self-test: the checks must catch broken wiring -------------------------------
def selftest(base: ET.Element) -> int:
    def net_el(root, name):
        return next(x for x in root.find("nets") if x.get("name") == name)

    def move(net_from, ref, net_to):
        def f(root):
            a = net_el(root, net_from)
            nd = next(x for x in a if x.get("ref") == ref)
            a.remove(nd)
            net_el(root, net_to).append(nd)
        return f

    def drop(net, ref):
        def f(root):
            a = net_el(root, net)
            a.remove(next(x for x in a if x.get("ref") == ref))
        return f

    def swap_fn(ref, a, b):
        def f(root):
            for n in root.find("nets"):
                for nd in n:
                    fn = nd.get("pinfunction") or ""
                    base_fn = re.sub(r"_\d+$", "", fn)
                    if nd.get("ref") == ref and base_fn in (a, b):
                        nd.set("pinfunction", fn.replace(base_fn, b if base_fn == a else a, 1))
        return f

    cases = [
        ("TT-37 returns floating (the Rev B.4 error)", drop("NTC_AGND", "A5"), "floating"),
        ("ESC 1 CAN_5V back on the U2 bus side, next to PS4", move("unconnected-(A1-CAN_5V-Pad5)", "A1", "CAN_BUS_5V"), "more than one supply"),
        ("PT-04 moved from AFE-S1 CH1 to CH2", move("/SENS_PRESS/W5-PT-04", "PT-04", "/SENS_PRESS/W5-PT-11"), "PT-04 (S1.1)"),
        ("AFE-S2 DRDY on the S1 line", move("DRDY_S2", "A12", "DRDY_S"), "DRDY_S2"),
        ("U6 outputs Y0 / Y1 swapped", swap_fn("U6", "Y0", "Y1"), "PT-01 (S1.0)"),
        ("U5 outputs Y6 / Y7 swapped (last RTD, first TC)", swap_fn("U5", "Y6", "Y7"), "TT-17 (R.6)"),
        ("A20 OUT0 / OUT1 swapped", swap_fn("A20", "OUT0", "OUT1"), "A20 OUT0"),
        ("A21 IN6 / IN7 swapped", swap_fn("A21", "IN6", "IN7"), "A21 IN6"),
        ("pulse inputs HS0 / HS1 swapped on A21", swap_fn("A21", "HS0_IN", "HS1_IN"), "ST-12-1 (HS0)"),
        ("IEPE bias of PT-28D on V8", lambda r: (swap_fn("A10", "V7", "V8")(r)), "AD7606 V7"),
    ]
    clean = run_checks(Netlist(base))
    print(f"selftest: clean netlist: {clean.checks} checks, {len(clean.errors)} failed")
    for e in clean.errors:
        print("        ", e)
    bad = 1 if clean.errors else 0
    for name, fn, want in cases:
        root = copy.deepcopy(base)
        fn(root)
        rep = run_checks(Netlist(root))
        hit = any(want in e for e in rep.errors)
        print(f"selftest: {'caught' if hit else 'MISSED'}  {name} ({len(rep.errors)} failures)")
        if not hit:
            bad += 1
            for e in rep.errors[:5]:
                print("        ", e)
    return 1 if bad else 0


def main() -> int:
    ap = argparse.ArgumentParser(description="HELIOS 1: check the wiring schematic against the code.")
    ap.add_argument("--update", action="store_true", help="re-export the netlist with kicad-cli and store the hashes")
    ap.add_argument("--selftest", action="store_true", help="break the netlist on purpose and expect each check to fail")
    ap.add_argument("--netlist", type=Path, help="check this netlist instead (skips the freshness check)")
    args = ap.parse_args()
    if args.update:
        update()
    path = args.netlist or ROOT / NETLIST
    if args.selftest:
        return selftest(ET.parse(path).getroot())
    if not args.netlist:
        stored = (ROOT / HASHES).read_text(encoding="utf-8") if (ROOT / HASHES).exists() else ""
        if stored != hashes():
            print(f"wiring_check: {NETLIST} is older than the schematic. Re-export it:\n"
                  "    python3 tools/ci/wiring_check.py --update")
            return 1
    rep = run_checks(Netlist(ET.parse(path).getroot()))
    for e in rep.errors:
        print("FAIL", e)
    print(f"wiring_check: {rep.checks} checks, {len(rep.errors)} failed ({path.name})")
    return 1 if rep.errors else 0


if __name__ == "__main__":
    sys.exit(main())
