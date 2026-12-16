"""Small KiCad schematic writer for the HELIOS 1 board schematics.

A board is described in Python (tools/boards/boards.py): every part with its
value, rating and the net on each pin. This module draws it as a KiCad
project (one root sheet with the notes, one sub-sheet per page): every pin
gets a short wire and a global label with its net name, parts flow in
columns under section headings. The description is the design; the drawing
is generated from it. check() exports the netlist with kicad-cli and compares
every pin's net with the description, so a drawing error cannot hide.

Symbols are drawn here too (pin numbers from the manufacturer's datasheet or
from KiCad's own library), so the project needs no outside library.
"""

from __future__ import annotations

import csv
import json
import re
import subprocess
import uuid
import xml.etree.ElementTree as ET
from dataclasses import dataclass
from pathlib import Path

NS = uuid.UUID("6f1d2b8e-3c4a-4e8f-9a51-48454c494f53")
LIB = "helios_boards"
G = 1.27  # grid
FONT = 1.27
CHAR_W = 1.1  # mm per character at FONT, a little generous
PAPER = {"A4": (297, 210), "A3": (420, 297), "A2": (594, 420), "A1": (841, 594)}
PINLEN = 2.54


def uid(*parts) -> str:
    return str(uuid.uuid5(NS, "/".join(str(p) for p in parts)))


def snap(v: float) -> float:
    return round(round(v / G) * G, 4)


def q(s: str) -> str:
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")


def fmt(v: float) -> str:
    s = f"{v:.4f}".rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


# ---- symbols ------------------------------------------------------------------
@dataclass
class Pin:
    num: str
    name: str
    side: str  # L or R
    x: float = 0.0  # connection point, library coordinates (y up)
    y: float = 0.0
    angle: int = 0


@dataclass
class Sym:
    name: str
    prefix: str
    pins: list
    kind: str = "ic"  # ic, conn, r, c, cp, d, z, tvs, led, fuse, ptc, fb
    w: float = 0.0
    top: float = 0.0
    bottom: float = 0.0
    descr: str = ""

    def pin(self, key: str) -> list:
        hits = [p for p in self.pins if p.num == key]
        if not hits:
            hits = [p for p in self.pins if p.name == key]
        if not hits:
            raise KeyError(f"{self.name}: no pin {key!r}")
        return hits

    @property
    def boxed(self) -> bool:
        return self.kind in ("ic", "conn")


def ic(name: str, prefix: str, left: list, right: list, descr: str = "", kind: str = "ic") -> Sym:
    """left/right: lists of (number, name), or None for a gap."""
    longest_l = max((len(p[1]) for p in left if p), default=0)
    longest_r = max((len(p[1]) for p in right if p), default=0)
    w = max(10.16, (longest_l + longest_r) * CHAR_W + 5.08)
    w = snap(w / 2 + 0.6) * 2
    rows = max(len(left), len(right))
    pins = []
    y0 = snap((rows - 1) * 2.54 / 2)
    for i, p in enumerate(left):
        if p:
            pins.append(Pin(str(p[0]), p[1], "L", -w / 2 - PINLEN, snap(y0 - i * 2.54), 0))
    for i, p in enumerate(right):
        if p:
            pins.append(Pin(str(p[0]), p[1], "R", w / 2 + PINLEN, snap(y0 - i * 2.54), 180))
    nums = [p.num for p in pins]
    if len(nums) != len(set(nums)):
        raise ValueError(f"{name}: duplicate pin number")
    return Sym(name, prefix, pins, kind, w, y0 + 2.54, y0 - (rows - 1) * 2.54 - 2.54, descr)


def two(name: str, prefix: str, kind: str, n1: str = "1", n2: str = "2", descr: str = "",
        nums: tuple = ("1", "2")) -> Sym:
    """Two-pin part: first pin left, second right. Diodes: left = A, right = K."""
    pins = [Pin(nums[0], n1, "L", -5.08, 0, 0), Pin(nums[1], n2, "R", 5.08, 0, 180)]
    return Sym(name, prefix, pins, kind, 5.08, 1.905, -1.905, descr)


def conn(name: str, names: list, prefix: str = "J", descr: str = "") -> Sym:
    return ic(name, prefix, [(i + 1, n) for i, n in enumerate(names)], [], descr, kind="conn")


def body(sym: Sym) -> str:
    """Graphics of a symbol (library coordinates)."""
    k = sym.kind
    st = "(stroke (width 0.254) (type default))"
    nf = "(fill (type none))"

    def line(*pts):
        return f'(polyline (pts {" ".join(f"(xy {fmt(x)} {fmt(y)})" for x, y in pts)}) {st} {nf})'

    if sym.boxed:
        fill = "background" if k == "ic" else "none"
        return f'(rectangle (start {fmt(-sym.w / 2)} {fmt(sym.top)}) (end {fmt(sym.w / 2)} {fmt(sym.bottom)}) {st} (fill (type {fill})))'
    if k in ("r", "ptc", "fuse", "fb"):
        out = f'(rectangle (start -2.54 -1.016) (end 2.54 1.016) {st} (fill (type {"outline" if k == "fb" else "none"})))'
        if k == "fuse":
            out += " " + line((-2.54, 0), (2.54, 0))
        if k == "ptc":
            out += " " + line((-3.302, -1.778), (-1.778, -1.778), (1.778, 1.778))
        return out
    if k in ("c", "cp"):
        out = " ".join([line((-0.508, -1.524), (-0.508, 1.524)), line((0.508, -1.524), (0.508, 1.524)),
                        line((-2.54, 0), (-0.508, 0)), line((0.508, 0), (2.54, 0))])
        if k == "cp":
            out += ' (text "+" (at -1.524 1.27 0) (effects (font (size 1.016 1.016))))'
        return out
    if k in ("d", "z", "led", "tvs"):
        out = line((-1.27, 1.27), (-1.27, -1.27), (1.27, 0), (-1.27, 1.27))
        if k in ("d", "led"):
            out += " " + line((1.27, 1.27), (1.27, -1.27))
        else:
            out += " " + line((0.762, 1.524), (1.27, 1.27), (1.27, -1.27), (1.778, -1.524))
        out += " " + line((-2.54, 0), (-1.27, 0)) + " " + line((1.27, 0), (2.54, 0))
        if k == "led":
            out += " " + line((0, 1.778), (1.016, 2.794))
        return out
    raise ValueError(k)


def lib_symbol(sym: Sym) -> str:
    hide_num = "" if sym.boxed else "(pin_numbers hide) "
    hide_names = "" if sym.boxed else "(pin_names hide) "
    lines = [f'(symbol "{LIB}:{q(sym.name)}" {hide_num}{hide_names}(pin_names (offset 0.508)) (in_bom yes) (on_board yes)',
             f'  (property "Reference" "{sym.prefix}" (at 0 {fmt(sym.top + 2.54)} 0) (effects (font (size {FONT} {FONT}))))',
             f'  (property "Value" "{q(sym.name)}" (at 0 {fmt(sym.bottom - 2.54)} 0) (effects (font (size {FONT} {FONT}))))',
             f'  (property "Footprint" "" (at 0 0 0) (effects (font (size {FONT} {FONT})) hide))',
             f'  (property "Datasheet" "" (at 0 0 0) (effects (font (size {FONT} {FONT})) hide))',
             f'  (symbol "{q(sym.name)}_0_1" {body(sym)})',
             f'  (symbol "{q(sym.name)}_1_1"']
    for p in sym.pins:
        lines.append(f'    (pin passive line (at {fmt(p.x)} {fmt(p.y)} {p.angle}) (length {fmt(PINLEN)}) '
                     f'(name "{q(p.name)}" (effects (font (size {FONT} {FONT})))) '
                     f'(number "{q(p.num)}" (effects (font (size {FONT} {FONT})))))')
    lines.append("  )")
    lines.append(")")
    return "\n".join(lines)


# ---- board description -----------------------------------------------------------
@dataclass
class Part:
    ref: str
    sym: Sym
    value: str
    spec: str
    nets: dict  # pin number -> net
    nc: set
    page: int
    section: str
    x: float = 0.0
    y: float = 0.0


@dataclass
class Item:  # one thing in the flow of a page: a part, a heading or a text
    kind: str
    part: Part | None = None
    text: str = ""
    w: float = 0.0
    h: float = 0.0
    ext_l: float = 0.0
    x: float = 0.0
    y: float = 0.0


class Board:
    def __init__(self, name: str, title: str, rev: str, date: str, paper: str = "A3"):
        self.name, self.title, self.rev, self.date, self.paper = name, title, rev, date, paper
        self.parts: list[Part] = []
        self.pages: list[tuple[str, list[Item]]] = []
        self.notes: list[str] = []
        self.refs: set[str] = set()
        self.section = ""
        self.single_ok: set[str] = set()  # nets allowed to have one pin (test points ...)

    # -- building
    def page(self, title: str):
        self.pages.append((title, []))

    def head(self, text: str):
        self.section = text
        self.pages[-1][1].append(Item("head", text=text))

    def text(self, text: str):
        self.pages[-1][1].append(Item("text", text=text))

    def add(self, ref: str, sym: Sym, value: str, spec: str, nets: dict, nc=()) -> Part:
        if ref in self.refs:
            raise ValueError(f"{self.name}: duplicate {ref}")
        self.refs.add(ref)
        bynum: dict[str, str] = {}
        for key, net in nets.items():
            for p in sym.pin(str(key)):
                if p.num in bynum and bynum[p.num] != net:
                    raise ValueError(f"{self.name} {ref}: pin {p.num} on {bynum[p.num]} and {net}")
                bynum[p.num] = net
        ncs: set[str] = set()
        for key in nc:
            for p in sym.pin(str(key)):
                ncs.add(p.num)
        for p in sym.pins:
            if p.num not in bynum and p.num not in ncs:
                raise ValueError(f"{self.name} {ref} ({sym.name}): pin {p.num} {p.name} has no net and is not NC")
            if p.num in bynum and p.num in ncs:
                raise ValueError(f"{self.name} {ref}: pin {p.num} both NC and on {bynum[p.num]}")
        part = Part(ref, sym, value, spec, bynum, ncs, len(self.pages) - 1, self.section)
        self.parts.append(part)
        self.pages[-1][1].append(Item("part", part))
        return part

    def part(self, ref: str) -> Part:
        for p in self.parts:
            if p.ref == ref:
                return p
        raise KeyError(ref)

    # -- checks on the description
    def nets(self) -> dict:
        out: dict[str, list] = {}
        for p in self.parts:
            for num, net in p.nets.items():
                out.setdefault(net, []).append((p.ref, num))
        return out

    def lint(self) -> list[str]:
        errs = []
        for net, nodes in sorted(self.nets().items()):
            if len(nodes) < 2 and net not in self.single_ok:
                errs.append(f"{self.name}: net {net} has one pin only ({nodes[0][0]}.{nodes[0][1]})")
            if not re.fullmatch(r"[A-Za-z0-9_+\-./~]+", net):
                errs.append(f"{self.name}: net name {net!r} has odd characters")
        return errs

    # -- layout
    def _measure(self, it: Item):
        if it.kind == "head":
            it.w, it.h = len(it.text) * 2.0 * 0.95, 6.35
            return
        if it.kind == "text":
            lines = it.text.split("\n")
            it.w, it.h = max(len(x) for x in lines) * 1.5 * 0.9, len(lines) * 2.6 + 2.54
            return
        p = it.part
        s = p.sym
        lab_l = max((len(p.nets.get(x.num, "")) for x in s.pins if x.side == "L"), default=0) * CHAR_W
        lab_r = max((len(p.nets.get(x.num, "")) for x in s.pins if x.side == "R"), default=0) * CHAR_W
        left = s.w / 2 + PINLEN + 2.54 + lab_l + 3.81
        right = s.w / 2 + PINLEN + 2.54 + lab_r + 3.81
        text_w = max(len(p.value) * CHAR_W, len(p.spec) * 0.85, len(p.ref) * CHAR_W)
        if s.boxed:
            h = (s.top - s.bottom) + 10.16
            right = max(right, text_w - left + s.w / 2 + 2)
        else:
            h = 12.7
            right = max(right, text_w - 6)
        it.ext_l, it.w, it.h = left, left + right, h

    def layout(self):
        pw, ph = PAPER[self.paper]
        x0, y0, ymax = 15.24, 20.32, ph - 42.0
        for pi, (title, items) in enumerate(self.pages):
            for it in items:
                self._measure(it)
            x, y, colw = x0, y0, 0.0
            for it in items:
                if y + it.h > ymax and y > y0:
                    x, y, colw = snap(x + colw + 5.08), y0, 0.0
                it.x, it.y = snap(x), snap(y)
                if it.kind == "part":
                    p = it.part
                    p.x = snap(x + it.ext_l)
                    p.y = snap(y + (p.sym.top + 3.81 if p.sym.boxed else 5.08))
                colw = max(colw, it.w)
                y = snap(y + it.h)
            if x + colw > pw - 8:
                raise ValueError(f"{self.name} page {pi + 1} '{title}': {x + colw:.0f} mm wide, "
                                 f"paper {self.paper} is {pw} mm")

    # -- writing
    def _title_block(self, sub: str) -> str:
        return (f'(title_block\n  (title "{q(self.title + (" - " + sub if sub else ""))}")\n  (date "{self.date}")\n'
                f'  (rev "{self.rev}")\n  (company "HELIOS 1 - Electronics team")\n'
                f'  (comment 1 "Generated by tools/boards/boards.py: edit the script, not this file")\n'
                f'  (comment 2 "System wiring: hardware/wiring (block level). Parts list: {self.name}_BOM.csv")\n)')

    def _sheet_text(self, pi: int, root_uuid: str, sheet_uuid: str) -> str:
        title, items = self.pages[pi]
        used = {}
        for it in items:
            if it.kind == "part":
                used[it.part.sym.name] = it.part.sym
        out = ['(kicad_sch (version 20230121) (generator eeschema)', f'(uuid {sheet_uuid})',
               f'(paper "{self.paper}")', self._title_block(title), "(lib_symbols"]
        out += [lib_symbol(s) for s in used.values()]
        out.append(")")
        path = f"/{root_uuid}/{sheet_uuid}"
        for n, it in enumerate(items):
            if it.kind == "head":
                out.append(f'(text "{q(it.text)}" (at {fmt(it.x)} {fmt(it.y + 4.5)} 0) '
                           f'(effects (font (size 2 2) bold) (justify left bottom)) (uuid {uid(self.name, pi, n, "h")}))')
                continue
            if it.kind == "text":
                out.append(f'(text "{q(it.text)}" (at {fmt(it.x)} {fmt(it.y + 1.27)} 0) '
                           f'(effects (font (size 1.5 1.5)) (justify left top)) (uuid {uid(self.name, pi, n, "t")}))')
                continue
            p = it.part
            out.append(self._instance(p, path))
            for pin in p.sym.pins:
                px, py = p.x + pin.x, p.y - pin.y
                if pin.num in p.nc:
                    out.append(f'(no_connect (at {fmt(px)} {fmt(py)}) (uuid {uid(self.name, p.ref, pin.num, "nc")}))')
                    continue
                net = p.nets[pin.num]
                ex = px + (-2.54 if pin.side == "L" else 2.54)
                out.append(f'(wire (pts (xy {fmt(px)} {fmt(py)}) (xy {fmt(ex)} {fmt(py)})) (stroke (width 0) (type default)) '
                           f'(uuid {uid(self.name, p.ref, pin.num, "w")}))')
                ang, just = (180, "right") if pin.side == "L" else (0, "left")
                out.append(f'(global_label "{q(net)}" (shape passive) (at {fmt(ex)} {fmt(py)} {ang}) (fields_autoplaced) '
                           f'(effects (font (size {FONT} {FONT})) (justify {just})) (uuid {uid(self.name, p.ref, pin.num, "l")})\n'
                           f'  (property "Intersheetrefs" "${{INTERSHEET_REFS}}" (at {fmt(ex)} {fmt(py)} 0) '
                           f'(effects (font (size {FONT} {FONT})) hide)))')
        out.append(")")
        return "\n".join(out)

    def _instance(self, p: Part, path: str) -> str:
        s = p.sym
        if s.boxed:
            rx, ry = p.x - s.w / 2, p.y - s.top - 1.0
            vx, vy = p.x - s.w / 2, p.y - s.bottom + 2.2
        else:
            rx, ry = p.x - 3.81, p.y - 2.2
            vx, vy = p.x - 3.81, p.y + 3.4
        sx, sy = vx, vy + 2.0
        lines = [f'(symbol (lib_id "{LIB}:{q(s.name)}") (at {fmt(p.x)} {fmt(p.y)} 0) (unit 1) (in_bom yes) (on_board yes) (dnp no) '
                 f'(uuid {uid(self.name, p.ref)})',
                 f'  (property "Reference" "{p.ref}" (at {fmt(rx)} {fmt(ry)} 0) (effects (font (size {FONT} {FONT}) bold) (justify left)))',
                 f'  (property "Value" "{q(p.value)}" (at {fmt(vx)} {fmt(vy)} 0) (effects (font (size {FONT} {FONT})) (justify left)))',
                 f'  (property "Footprint" "" (at {fmt(p.x)} {fmt(p.y)} 0) (effects (font (size {FONT} {FONT})) hide))',
                 f'  (property "Datasheet" "" (at {fmt(p.x)} {fmt(p.y)} 0) (effects (font (size {FONT} {FONT})) hide))',
                 f'  (property "Spec" "{q(p.spec)}" (at {fmt(sx)} {fmt(sy)} 0) (effects (font (size 1.0 1.0)) (justify left)))']
        for pin in s.pins:
            lines.append(f'  (pin "{q(pin.num)}" (uuid {uid(self.name, p.ref, "pin", pin.num)}))')
        lines.append(f'  (instances (project "{self.name}" (path "{path}" (reference "{p.ref}") (unit 1))))')
        lines.append(")")
        return "\n".join(lines)

    def write(self, outdir: Path):
        self.layout()
        outdir.mkdir(parents=True, exist_ok=True)
        root_uuid = uid(self.name, "root")
        sheets = []
        for pi, (title, _) in enumerate(self.pages):
            su = uid(self.name, "sheet", pi)
            fname = f"{self.name}_p{pi + 1}.kicad_sch"
            (outdir / fname).write_text(self._sheet_text(pi, root_uuid, su) + "\n")
            sheets.append((su, title, fname))
        _, ph = PAPER["A3"]
        root = ['(kicad_sch (version 20230121) (generator eeschema)', f'(uuid {root_uuid})', '(paper "A3")',
                self._title_block(""), "(lib_symbols)"]
        x, y = 15.24, 25.4
        for i, (su, title, fname) in enumerate(sheets):
            root.append(f'(sheet (at {fmt(x)} {fmt(y)}) (size 63.5 10.16) (fields_autoplaced)\n'
                        f'  (stroke (width 0.1524) (type solid)) (fill (color 0 0 0 0.0000))\n  (uuid {su})\n'
                        f'  (property "Sheetname" "{q(title)}" (at {fmt(x)} {fmt(y - 0.7)} 0) (effects (font (size 1.5 1.5)) (justify left bottom)))\n'
                        f'  (property "Sheetfile" "{fname}" (at {fmt(x)} {fmt(y + 10.86)} 0) (effects (font (size 1.27 1.27)) (justify left top)))\n'
                        f'  (instances (project "{self.name}" (path "/{root_uuid}" (page "{i + 2}"))))\n)')
            y += 17.78
        ty = 25.4
        for n, note in enumerate(self.notes):
            root.append(f'(text "{q(note)}" (at 88.9 {fmt(ty)} 0) (effects (font (size 1.5 1.5)) (justify left top)) '
                        f'(uuid {uid(self.name, "note", n)}))')
            ty += (note.count("\n") + 1) * 2.6 + 2.0
        if ty > ph - 38:
            raise ValueError(f"{self.name}: notes too long for the root sheet ({ty:.0f} mm)")
        root.append('(sheet_instances (path "/" (page "1")))')
        root.append(")")
        (outdir / f"{self.name}.kicad_sch").write_text("\n".join(root) + "\n")
        pro = {"meta": {"filename": f"{self.name}.kicad_pro", "version": 1},
               "sheets": [[root_uuid, "Root"]] + [[su, t] for su, t, _ in sheets],
               "erc": {"rule_severities": {"pin_not_driven": "ignore", "power_pin_not_driven": "ignore",
                                           "lib_symbol_issues": "ignore", "lib_symbol_mismatch": "ignore",
                                           "footprint_link_issues": "ignore"}}}
        (outdir / f"{self.name}.kicad_pro").write_text(json.dumps(pro, indent=2) + "\n")
        self.write_bom(outdir / f"{self.name}_BOM.csv")

    def write_bom(self, path: Path):
        groups: dict[tuple, list[str]] = {}
        for p in self.parts:
            groups.setdefault((p.sym.descr or p.sym.name, p.value, p.spec), []).append(p.ref)

        def natkey(r):
            m = re.match(r"([A-Z]+)(\d+)", r)
            return (m.group(1), int(m.group(2))) if m else (r, 0)

        rows = sorted(groups.items(), key=lambda kv: natkey(min(kv[1], key=natkey)))
        with path.open("w", newline="") as f:
            w = csv.writer(f, lineterminator="\n")
            w.writerow(["Qty", "References", "Part", "Value", "Rating / package"])
            for (part, value, spec), refs in rows:
                refs = sorted(refs, key=natkey)
                w.writerow([len(refs), " ".join(refs), part, value, spec])


# ---- check the drawing against the description -------------------------------------
def check(board: Board, outdir: Path, kicad_cli: str = "kicad-cli") -> list[str]:
    errs = []
    net = outdir / f"{board.name}.net.xml"
    r = subprocess.run([kicad_cli, "sch", "export", "netlist", "--format", "kicadxml", "-o", str(net),
                        str(outdir / f"{board.name}.kicad_sch")], capture_output=True, text=True)
    if r.returncode != 0 or not net.exists():
        return [f"{board.name}: netlist export failed: {r.stderr.strip()}"]
    root = ET.parse(net).getroot()
    got: dict[tuple, str] = {}
    for n in root.find("nets"):
        name = n.get("name").lstrip("/")
        for nd in n.findall("node"):
            got[(nd.get("ref"), nd.get("pin"))] = name
    for p in board.parts:
        for num, want in p.nets.items():
            have = got.get((p.ref, num))
            if have is None:
                errs.append(f"{board.name} {p.ref}.{num}: not in the exported netlist")
            elif have != want:
                errs.append(f"{board.name} {p.ref}.{num}: drawn on {have}, described on {want}")
    net.unlink()
    erc = outdir / f"{board.name}.erc.json"
    subprocess.run([kicad_cli, "sch", "erc", "--format", "json", "--severity-all", "-o", str(erc),
                    str(outdir / f"{board.name}.kicad_sch")], capture_output=True, text=True)
    if not erc.exists():
        return errs + [f"{board.name}: ERC did not run"]
    data = json.loads(erc.read_text())
    for sh in data.get("sheets", []):
        for v in sh.get("violations", []):
            if v.get("type") in ("lib_symbol_issues", "lib_symbol_mismatch", "footprint_link_issues"):
                continue
            items = [i.get("description") for i in v.get("items", [])][:2]
            errs.append(f"{board.name} ERC {v.get('severity')}: {v.get('type')}: {v.get('description')} {items}")
    erc.unlink()
    return errs
