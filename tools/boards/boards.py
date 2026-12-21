#!/usr/bin/env python3
"""HELIOS 1 board schematics: every part of every custom board.

The system schematic (hardware/wiring) shows each board as one block. This
script describes what is ON each board, part by part, with value, rating and
package, and writes one KiCad project per board under hardware/boards/<board>/
(schematic sheets, PDF-ready, and a parts list <board>_BOM.csv).

    python3 tools/boards/boards.py            # write every board
    python3 tools/boards/boards.py --check    # write to a temp dir, compare with the repo,
                                              # netlist and ERC of every board, block pins
    python3 tools/boards/boards.py --pdf      # also export hardware/boards/<board>/<board>.pdf

Checks (--check, run by CI):
  * every pin of every part is on a net or marked not connected;
  * every net has at least two pins (a lone pin is a drawing error);
  * the drawn netlist (kicad-cli) equals this description, pin by pin;
  * KiCad ERC finds nothing;
  * the board's connector pins carry exactly the pin names of its block in the
    system schematic (hardware/wiring/HELIOS1_wiring.netlist.xml), and on the
    PCU carrier A5 every Teensy pin is on the same net as in the system;
  * the committed files are what this script writes.
"""

from __future__ import annotations

import argparse
import difflib
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from kicad_gen import Board, check  # noqa: E402
from parts import *  # noqa: E402,F401,F403

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "hardware" / "boards"
SYSTEM_NETLIST = ROOT / "hardware" / "wiring" / "HELIOS1_wiring.netlist.xml"
DATE = "2026-12-16"
REV = "A.1"
AFE_DATE = "2026-12-21"  # A.2: input clamps moved to the ADC side of the 1k
AFE_REV = "A.2"

# ---- ratings and packages (BOM "Rating / package" column) ----------------------------
R1 = "1 %, 100 ppm/K, 0.1 W, 0603"
R01 = "0.1 %, 25 ppm/K, 0.125 W, 0805 thin film"
R0 = "0 Ohm jumper, 0603"
C50 = "50 V X7R 10 %, 0603"
C100 = "100 V X7R 10 %, 0805"
C0G = "50 V C0G/NP0 5 %, 0603"
C1U = "25 V X7R 10 %, 0603"
C10U = "25 V X7R 10 %, 0805"
DNP = "DNP"


class B(Board):
    """Board with a few helpers for parts that come in hundreds."""

    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.blocks: dict[str, list[str]] = {}  # system block ref -> refs of the parts carrying its pins
        self.net_match: dict[str, str] = {}      # system block ref -> board part whose pins carry the same nets
        self._n: dict[str, int] = {}

    def next(self, prefix: str) -> str:
        self._n[prefix] = self._n.get(prefix, 0) + 1
        ref = f"{prefix}{self._n[prefix]}"
        while ref in self.refs:
            self._n[prefix] += 1
            ref = f"{prefix}{self._n[prefix]}"
        return ref

    def res(self, value, a, b_, spec=R1, ref=None):
        return self.add(ref or self.next("R"), R, value, spec, {"1": a, "2": b_})

    def cap(self, value, a, b_, spec=C50, ref=None):
        return self.add(ref or self.next("C"), C, value, spec, {"1": a, "2": b_})

    def dec(self, rail, gnd, values=("100nF",), spec=None):
        for v in values:
            sp = spec or (C50 if v.endswith("nF") else C10U if v in ("10uF", "4.7uF") else C1U)
            self.cap(v, rail, gnd, sp)

    def connector(self, ref, value, spec, pins, nets, nc=()):
        """A connector whose pin names are block pin names: pins = [name], nets = {name: net}."""
        sym = conn(f"CONN_{self.name}_{ref}", pins, descr=f"{value}")
        return self.add(ref, sym, value, spec, {n: nets[n] for n in pins if n not in nc}, nc=nc)


# =====================================================================================
# A20 - output board: 16 protected 24 V high-side outputs, current read-back
# =====================================================================================
def a20() -> B:
    b = B("A20", "HELIOS 1 - A20 output board (16 x 24 V high-side)", REV, DATE, paper="A2")
    b.blocks["A20"] = ["J1", "J2", "J3", "J4"]
    group = ["V_VALVE"] * 8 + ["V_IGN"] + ["V_ARM"] * 4 + ["V_AUX"] * 3
    load = ["V10", "V15", "V8", "V13", "V11", "V1", "V4", "V6", "E1", "K1", "K2", "KP1", "KP2", "HL1", "HA1", "spare"]
    b.notes = [
        "A20 OUTPUT BOARD - 16 protected 24 V high-side outputs with current read-back (I2C).\n"
        "System block A20 on sheet IO_OUT. Connector pin names = block pin names (checked by CI).",
        "Signal chain of one output (OUTn):\n"
        "  TCA9555 U1 (3.3 V, I2C 0x20) -> Dn -> 74HCT541 U2/U3 (5 V) -> INBn -> RIN 10k -> BTT6050 IN\n"
        "  BTT6050 IS -> RIS 1.2k 0.1 % -> zener 5.6 V -> 10k -> BAT54S clamp -> 100 nF -> ADS7828 U5/U6 CHx",
        "Safe states (all outputs OFF):\n"
        "  - power-on and TCA9555 reset: U1 pins are inputs with 100k internal pull-ups;\n"
        "    the 10k pull-downs on D0..D15 hold them at 0.3 V (low) -> buffers drive low.\n"
        "  - EN (DO_EN_HW) low, cable cut (100k pull-down) or U4 missing (10k pull-up on OE_N):\n"
        "    OE_N high -> U2/U3 Hi-Z -> 10k pull-downs on INB0..15 -> every BTT6050 IN low.\n"
        "  - BTT6050 loss of ground: RIN 10k keeps the channel off (datasheet table 11).",
        "Why 74HCT541 at 5 V (not 74HC541 at 3.3 V): the BTT6050 ground sits ~0.7 V above\n"
        "board GND (BAS21 + 27R ground network), so its IN needs > 2.7 V for a clean 'on'.",
        "Supply groups (each from its own hard-wired relay, see sheet CTRL_PWR_SAFETY):\n"
        "  V_VALVE: OUT0..7   V_IGN: OUT8   V_ARM: OUT9..12   V_AUX: OUT13..15.\n"
        "Every group: 56 V zener (overvoltage, BTT6050 table 11) + 47 uF + 100 nF.",
        "Current read-back: kILIS 1500 typ, RIS 1.2k -> 1.25 A/V (firmware io.is_amps_per_volt).\n"
        "Fault (6-40 mA from IS) -> zener caps IS at 5.6 V -> BAT54S clamps to 3.3 V -> full scale.\n"
        "Bleeder R1 680R on +3V3 (4.9 mA): the clamps push in at most 16 x 0.23 mA.\n"
        "ADS7828 U5 0x48 = OUT0..7 (CH0..7), U6 0x49 = OUT8..15. Vref 2.5 V internal.",
        "Load returns RTN0..15 are 0V (GND): heavy copper (>= 2 mm per amp), star to J1 GND.\n"
        "Valve coils: DIN 43650-A plugs with suppressor; BTT6050 also clamps inductive turn-off.",
        "Layout: BTT6050 exposed pad = VS: >= 4 cm2 copper per switch.\n"
        "I2C pull-ups are on A5 only (2k2 to +3V3_PCU); none here.",
    ]

    # ---------------- page 1: connectors, logic supply, expander, buffers -----------
    b.page("Connectors, 3.3 V, I2C expander, buffers")
    b.head("Connectors (pin names = system block A20)")
    nets = {"SDA": "SDA", "SCL": "SCL", "EN": "EN", "+5V": "+5V", "GND": "GND"}
    b.connector("J1", "Logic, 5-way", "2.54 mm locking header, 5 A", ["SDA", "SCL", "EN", "+5V", "GND"], nets)
    b.connector("J2", "24 V supplies, 4-way", "pluggable terminal 5.08 mm, 12 A/pin", ["V_VALVE", "V_IGN", "V_ARM", "V_AUX"],
                {g: g for g in ("V_VALVE", "V_IGN", "V_ARM", "V_AUX")})
    pins3 = [p for n in range(8) for p in (f"OUT{n}", f"RTN{n}")]
    pins4 = [p for n in range(8, 16) for p in (f"OUT{n}", f"RTN{n}")]
    on = {f"OUT{n}": f"OUT{n}" for n in range(16)} | {f"RTN{n}": "GND" for n in range(16)}
    b.connector("J3", "Outputs 0-7, 16-way", "pluggable terminal 5.08 mm, 8 A/pin", pins3, on)
    b.connector("J4", "Outputs 8-15, 16-way", "pluggable terminal 5.08 mm, 8 A/pin", pins4, on, nc=("OUT15", "RTN15"))
    b.text("J4 OUT15/RTN15: spare output (fitted, not wired in the system).")

    b.head("3.3 V logic supply")
    b.add("U10", AP2112, "AP2112K-3.3", "600 mA LDO, SOT-23-5", {"VIN": "+5V", "EN": "+5V", "GND": "GND", "VOUT": "+3V3"},
          nc=("NC",))
    b.dec("+5V", "GND", ("10uF", "1uF"))
    b.dec("+3V3", "GND", ("1uF",))
    b.res("680R", "+3V3", "GND", "1 %, 0.1 W, 0603", ref="R1")
    b.text("R1 bleeder: the LDO cannot sink the clamp currents.")

    b.head("Enable: EN (DO_EN_HW) high = buffers drive")
    b.add("U4", LVC1G04, "74LVC1G04", "SOT-23-5", {"VCC": "+3V3", "A": "EN", "GND": "GND", "Y": "OE_N"}, nc=("NC",))
    b.dec("+3V3", "GND")
    b.res("100k", "EN", "GND", ref="R2")
    b.res("10k", "OE_N", "+3V3", ref="R3")

    b.head("I2C expander U1 (0x20)")
    p = {"VCC": "+3V3", "SDA": "SDA", "SCL": "SCL", "A0": "GND", "A1": "GND", "A2": "GND", "GND": "GND"}
    for n in range(8):
        p[f"P0{n}"] = f"D{n}"
        p[f"P1{n}"] = f"D{8 + n}"
    b.add("U1", TCA9555, "TCA9555PWR", "TSSOP-24", p, nc=("~INT",))
    b.dec("+3V3", "GND")
    for n in range(16):
        b.res("10k", f"D{n}", "GND", ref=f"R{10 + n}")
    b.text("R10..R25: pull-downs on D0..D15 (TCA9555 reset = inputs with 100k pull-ups).")

    b.head("Buffers U2 (OUT0-7), U3 (OUT8-15), 5 V")
    for k, ref in enumerate(("U2", "U3")):
        p = {"VCC": "+5V", "~OE1": "OE_N", "~OE2": "OE_N", "GND": "GND"}
        for i in range(8):
            p[f"A{i + 1}"] = f"D{8 * k + i}"
            p[f"Y{i + 1}"] = f"INB{8 * k + i}"
        b.add(ref, HCT541, "SN74HCT541PWR", "TSSOP-20, 5 V", p)
        b.dec("+5V", "GND")
    for n in range(16):
        b.res("10k", f"INB{n}", "GND", ref=f"R{30 + n}")
    b.text("R30..R45: pull-downs on INB0..15 (buffers Hi-Z while EN is low).")

    b.head("24 V supply groups")
    for g in ("V_VALVE", "V_IGN", "V_ARM", "V_AUX"):
        b.add(b.next("D"), Z, "BZG03C56", "56 V zener 3 W, SMA (BTT6050 table 11: 58 V)", {"A": "GND", "K": g})
        b.add(b.next("C"), CP, "47uF", "63 V electrolytic, 105 C, 6.3 x 7.7 mm", {"+": g, "-": "GND"})
        b.cap("100nF", g, "GND", C100)

    # ---------------- pages 2, 3: the 16 switches ---------------------------------
    for half in (0, 1):
        b.page(f"High-side switches OUT{8 * half}-OUT{8 * half + 7}")
        for n in range(8 * half, 8 * half + 8):
            b.head(f"OUT{n}: {load[n]} ({group[n]})")
            base = 100 + 10 * n
            b.add(f"U{11 + n}", BTT6050, "BTT6050-1ERA", "PG-TSDSO-14, exposed pad = VS",
                  {"VS(EP)": group[n], "IN": f"IN{n}", "DEN": f"DEN{n}", "IS": f"IS{n}", "GND": f"DG{n}",
                   "OUT": f"OUT{n}", "OUT_11": f"OUT{n}", "OUT_12": f"OUT{n}"},
                  nc=("NC1", "NC2", "NC7", "NC8", "NC9", "NC13", "NC14"))
            b.res("10k", f"INB{n}", f"IN{n}", ref=f"R{base}")          # RIN
            b.res("10k", "+5V", f"DEN{n}", ref=f"R{base + 1}")         # RDEN: IS always on
            b.add(f"D{base}", BAS21, "BAS21", "250 V 200 mA, SOT-23", {"1": f"DG{n}", "3": f"DGR{n}"})
            b.res("27R", f"DGR{n}", "GND", "1 %, 0.25 W, 1206", ref=f"R{base + 2}")   # RGND
            b.cap("100nF", group[n], "GND", C100, ref=f"C{base}")       # CVS
            b.cap("10nF", f"OUT{n}", "GND", C100, ref=f"C{base + 1}")   # COUT
            b.res("47k", f"OUT{n}", "GND", "1 %, 0.25 W, 1206", ref=f"R{base + 3}")  # RPD

    # ---------------- page 4: current read-back ------------------------------------
    b.page("Current read-back (IS) and ADCs")
    b.head("ADCs (I2C, 2.5 V internal reference)")
    for k, (ref, a0) in enumerate((("U5", "GND"), ("U6", "+3V3"))):
        p = {"VDD": "+3V3", "SDA": "SDA", "SCL": "SCL", "A0": a0, "A1": "GND", "REF": f"VREF{k}", "COM": "GND",
             "GND": "GND"}
        for i in range(8):
            p[f"CH{i}"] = f"ISF{8 * k + i}"
        b.add(ref, ADS7828, "ADS7828EIPWR", "TSSOP-16, " + ("0x48" if k == 0 else "0x49"), p)
        b.dec("+3V3", "GND", ("1uF", "100nF"))
        b.cap("100nF", f"VREF{k}", "GND")
    for n in range(16):
        b.head(f"IS{n}")
        base = 100 + 10 * n
        b.res("1.20k", f"IS{n}", "GND", R01, ref=f"R{base + 4}")                    # RIS
        b.add(f"D{base + 1}", Z, "BZT52C5V6", "5.6 V 500 mW, SOD-123", {"A": "GND", "K": f"IS{n}"})
        b.res("10k", f"IS{n}", f"ISF{n}", ref=f"R{base + 5}")                       # RSENSE
        b.add(f"D{base + 2}", BAT54S, "BAT54S", "30 V Schottky pair, SOT-23",
              {"COM": f"ISF{n}", "K2": "+3V3", "A1": "GND"})
        b.cap("100nF", f"ISF{n}", "GND", ref=f"C{base + 2}")
    return b


# =====================================================================================
# A21 - input board: 10 x 24 V inputs (ISO1212), WDT_OK, 6 pulse inputs (TLV3201)
# =====================================================================================
def a21() -> B:
    b = B("A21", "HELIOS 1 - A21 input board (24 V inputs, pulse inputs)", REV, DATE, paper="A2")
    b.blocks["A21"] = ["J1", "J2", "J3", "J4", "J5"]
    b.notes = [
        "A21 INPUT BOARD - ten 24 V inputs and WDT_OK on I2C (TCA9555 0x21, INT -> DIO_INT),\n"
        "six pulse inputs with comparators straight to Teensy pins. System block A21, sheet IO_IN.",
        "24 V inputs: ISO1212 (IEC 61131-2 type 1): RTHR 2.5k (0.25 W MELF, surge), RSENSE 562R 1 %\n"
        "(current limit 2.25 mA), CIN 10 nF SENSE-FGND (ISO1212 datasheet sec. 8.2.1.2, table 8-1).\n"
        "Threshold: on above ~11 V, off below ~9.5 V. Field ground FGND = system 0V (GND): the\n"
        "isolation is not used; the part is chosen for its thresholds and current limit.",
        "Limit switches ZSO/ZSC: fed from +24V (24V_AUX) through a 50 mA PTC per switch\n"
        "(INn_24V), a shorted cable trips only its own PTC.",
        "Input bits (TCA9555): P00..P07 = IN0..IN7, P10 = IN8, P11 = IN9, P12 = IN10 WDT_OK.\n"
        "WDT_OK is 3.3 V logic from U9 on A5 (no ISO1212): R4 10k pull-down, so a cut wire\n"
        "reads 0 = 'watchdog tripped' (the safe side). P13..P17 unused (internal pull-ups).",
        "Pulse channel HSn: jumper JPn selects the sensor supply HSn_+V: 1-2 = +5V (SS495A Hall),\n"
        "2-3 = +24V (LWGY-15 NPN flow meter); PTC 50 mA after the jumper. Solder jumper JPUn\n"
        "closed = 4.7k pull-up to +5V for open-collector (NPN) sensors: close it for FT-21 only.\n"
        "Signal: 10k/10k divider (5 V -> 2.5 V), 1 nF, BAT54S clamp to 3.3 V/0V, TLV3201 with\n"
        "100k hysteresis (~0.3 V at the input), threshold 1.25 V = +5V/4 (2.5 V at the input:\n"
        "ratiometric to the SS495A supply). Output 3.3 V push-pull, 100R series -> Teensy pin.",
        "Bleeder R3 330R on +3V3: a miswired 24 V on a pulse input pushes <= 2 mA into the clamp.",
    ]

    b.page("Connectors, 3.3 V, expander, 24 V inputs")
    b.head("Connectors (pin names = system block A21)")
    b.connector("J1", "Logic link from A5 J4, 6-way", "2.54 mm locking header",
                ["SDA", "SCL", "INT", "IN10_WDT_OK_(3V3)", "+5V", "GND"],
                {"SDA": "SDA", "SCL": "SCL", "INT": "INT", "IN10_WDT_OK_(3V3)": "WDT_OK", "+5V": "+5V", "GND": "GND"})
    b.connector("J5", "24 V supply (24V_AUX), 2-way", "pluggable terminal 3.81 mm", ["+24V", "GND"],
                {"+24V": "+24V", "GND": "GND"})
    pins2 = ["IN0_24V", "IN0", "IN1_24V", "IN1", "IN2_24V", "IN2", "IN3_24V", "IN3", "IN4", "IN5", "IN6", "IN7",
             "IN8", "IN9"]
    n2 = {f"IN{k}_24V": f"S24_{k}" for k in range(4)} | {f"IN{k}": f"IN{k}" for k in range(10)}
    b.connector("J2", "24 V inputs, 14-way", "pluggable terminal 3.81 mm", pins2, n2)
    pins3 = [f"HS{n}_{s}" for n in range(6) for s in ("+V", "IN", "0V")]
    n3 = {}
    for n in range(6):
        n3 |= {f"HS{n}_+V": f"HSV{n}", f"HS{n}_IN": f"HSI{n}", f"HS{n}_0V": "GND"}
    b.connector("J3", "Pulse sensors, 18-way", "pluggable terminal 3.81 mm", pins3, n3)
    b.connector("J4", "Pulse outputs to A5 J5, 7-way", "2.54 mm locking header",
                [f"HS{n}_OUT" for n in range(6)] + ["GND"], {f"HS{n}_OUT": f"HS{n}_OUT" for n in range(6)} | {"GND": "GND"})
    b.text("J1, J4: 1:1 cables to A5 J4, J5. WDT_OK is 3.3 V logic:\nit rides in the logic cable, never on the 24 V terminal J2.")

    b.head("3.3 V logic supply")
    b.add("U10", AP2112, "AP2112K-3.3", "600 mA LDO, SOT-23-5", {"VIN": "+5V", "EN": "+5V", "GND": "GND", "VOUT": "+3V3"},
          nc=("NC",))
    b.dec("+5V", "GND", ("10uF", "1uF"))
    b.dec("+3V3", "GND", ("1uF",))
    b.res("330R", "+3V3", "GND", "1 %, 0.1 W, 0603", ref="R3")
    b.dec("+24V", "GND", ("100nF",), C100)
    b.add(b.next("C"), CP, "47uF", "63 V electrolytic, 105 C, 6.3 x 7.7 mm", {"+": "+24V", "-": "GND"})

    b.head("I2C expander U1 (0x21)")
    p = {"VCC": "+3V3", "SDA": "SDA", "SCL": "SCL", "~INT": "INT", "A0": "+3V3", "A1": "GND", "A2": "GND", "GND": "GND"}
    for k in range(8):
        p[f"P0{k}"] = f"DI{k}"
    p |= {"P10": "DI8", "P11": "DI9", "P12": "WDT_OK"}
    b.add("U1", TCA9555, "TCA9555PWR", "TSSOP-24", p, nc=("P13", "P14", "P15", "P16", "P17"))
    b.dec("+3V3", "GND")
    b.res("10k", "WDT_OK", "GND", ref="R4")
    b.text("INT: open drain, 10k pull-up on A5 (DIO_INT).")

    b.head("Limit switch feeds (PTC per switch)")
    for k in range(4):
        b.add(f"F{1 + k}", PTC, "PTC 50 mA", "hold 50 mA, trip <= 150 mA, >= 30 V, 1206", {"1": "+24V", "2": f"S24_{k}"})

    for u in range(5):
        b.head(f"U{2 + u}: IN{2 * u}, IN{2 * u + 1}")
        b.add(f"U{2 + u}", ISO1212, "ISO1212DBQR", "SSOP-16",
              {"VCC1": "+3V3", "EN": "+3V3", "GND1": "GND", "GND1_8": "GND", "OUT1": f"DI{2 * u}", "OUT2": f"DI{2 * u + 1}",
               "IN1": f"II{2 * u}", "SENSE1": f"SE{2 * u}", "FGND1": "GND", "IN2": f"II{2 * u + 1}",
               "SENSE2": f"SE{2 * u + 1}", "FGND2": "GND"},
              nc=("NC6", "NC7", "SUB1", "SUB2"))
        b.dec("+3V3", "GND")
        for k in (2 * u, 2 * u + 1):
            b.res("2.49k", f"IN{k}", f"SE{k}", "1 %, 0.25 W, MELF 0204", ref=f"R{10 + 3 * k}")   # RTHR
            b.res("562R", f"SE{k}", f"II{k}", "1 %, 0.1 W, 0603", ref=f"R{11 + 3 * k}")         # RSENSE
            b.cap("10nF", f"SE{k}", "GND", C100, ref=f"C{200 + k}")                             # CIN
    b.text("SUB1/SUB2: each to its own 2 x 2 mm floating copper island (thermal), no net.")

    b.page("Pulse inputs HS0-HS5")
    b.head("Threshold 1.25 V (= +5V / 4)")
    b.res("30.0k", "+5V", "VTH", "0.1 %, 25 ppm/K, 0805", ref="R40")
    b.res("10.0k", "VTH", "GND", "0.1 %, 25 ppm/K, 0805", ref="R41")
    b.cap("100nF", "VTH", "GND", ref="C40")
    tags = ["ST-12-1", "ST-19-1", "FT-21-1", "ST-12-2", "ST-19-2", "FT-21-2"]
    for n in range(6):
        b.head(f"HS{n}: {tags[n]}")
        b.add(f"JP{1 + n}", JP3, "Header 3p + shunt", "2.54 mm; 1-2 = +5V (Hall), 2-3 = +24V (flow meter)",
              {"1": "+5V", "2": f"VSEL{n}", "3": "+24V"})
        b.add(f"F{10 + n}", PTC, "PTC 50 mA", "hold 50 mA, trip <= 150 mA, >= 30 V, 1206", {"1": f"VSEL{n}", "2": f"HSV{n}"})
        b.add(f"JP{11 + n}", JP2, "Solder jumper", "open; close for NPN open-collector sensors", {"1": f"HSI{n}", "2": f"PU{n}"})
        b.res("4.7k", f"PU{n}", "+5V", ref=f"R{50 + 10 * n}")
        b.res("10.0k", f"HSI{n}", f"CMP{n}", ref=f"R{51 + 10 * n}")
        b.res("10.0k", f"CMP{n}", "GND", ref=f"R{52 + 10 * n}")
        b.cap("1nF", f"CMP{n}", "GND", C0G, ref=f"C{50 + 10 * n}")
        b.add(f"D{50 + 10 * n}", BAT54S, "BAT54S", "30 V Schottky pair, SOT-23", {"COM": f"CMP{n}", "K2": "+3V3", "A1": "GND"})
        b.add(f"U{20 + n}", TLV3201, "TLV3201AIDBVR", "SOT-23-5",
              {"VCC": "+3V3", "IN+": f"CMP{n}", "IN-": "VTH", "GND": "GND", "OUT": f"CO{n}"})
        b.cap("100nF", "+3V3", "GND", ref=f"C{51 + 10 * n}")
        b.res("100k", f"CO{n}", f"CMP{n}", ref=f"R{53 + 10 * n}")
        b.res("100R", f"CO{n}", f"HS{n}_OUT", ref=f"R{54 + 10 * n}")
    return b


# =====================================================================================
# AFE boards - ADS131M08, 8 channels. One PCB, five uses (population per board)
# =====================================================================================
# Channel modes of the 3-terminal AFE (V, IN, 0V):
#   LOOP  4-20 mA 2-wire: V = +24V (JP 1-2), 56.0R shunt, no divider
#   RATIO 0.5-4.5 V / pot / ACS724 on +5V_REF (JP 2-3), 4:1 divider 30.0k/10.0k
#   NTC   10k NTC to 0V, 10.0k 0.1 % pull-up to +5V_REF, 4:1 divider
#   DIODE LP-06 level diode, 43.2k from +5V_REF (~100 uA), 4:1 divider
#   REF   +5V_REF read-back, 5:1 divider 40.0k/10.0k (AFE-S3 CH6)
AFE_USE = {
    "A11": ("AFE-S1", ["LOOP PT-01", "LOOP PT-04", "LOOP PT-11", "LOOP PT-13", "LOOP PT-15", "LOOP PT-28",
                       "RATIO PT-03-1", "RATIO PT-07-1"]),
    "A12": ("AFE-S2", ["RATIO PT-03-2", "RATIO PT-07-2", "RATIO PT-18-1", "RATIO PT-20-1", "RATIO PT-29-1",
                       "RATIO PT-22", "RATIO PT-25", "RATIO PT-27"]),
    "A13": ("AFE-S3", ["RATIO PT-18-2", "RATIO PT-20-2", "RATIO PT-29-2", "RATIO IT-35-1", "NTC TT-38-2",
                       "NTC TT-39-2", "REF +5V_REF", "RATIO ZT-40-1"]),
    "A17": ("AFE-S5", ["NTC TT-38-1", "NTC TT-39-1", "RATIO IT-35-2", "DIODE LP-06-25", "DIODE LP-06-50",
                       "DIODE LP-06-75", "DIODE LP-06-100", "RATIO ZT-40-2"]),
}


def afe_common(b: B, diff: bool):
    """Connectors J1 (digital), J2 (power), ADC, its two LDOs."""
    b.head("Connectors (pin names = system block)")
    dig = ["SCLK", "DIN", "DOUT", "CS", "DRDY", "SYNC/RST", "CLKIN"]
    b.connector("J1", "SPI and clock, 7-way", "2.54 mm locking header", dig, {n: n for n in dig})
    pw = ["+24V", "+5V_REF", "+5V", "0V"]
    nc = ("+24V", "+5V_REF") if diff else ()
    b.connector("J2", "Supplies, 4-way", "2.54 mm locking header", pw, {n: n for n in pw}, nc=nc)
    if diff:
        b.text("J2 +24V and +5V_REF: not used on AFE-S4 (pins kept: same harness as S1..S5).")

    b.head("ADC supplies: AVDD and DVDD 3.3 V from +5V")
    for ref, rail in (("U2", "AVDD"), ("U3", "DVDD")):
        b.add(ref, LP2985_33, "LP2985-33DBVR", "150 mA LDO, SOT-23-5", {"VIN": "+5V", "ON": "+5V", "GND": "0V",
                                                                       "VOUT": rail, "BP": f"BP_{rail}"})
        b.cap("10nF", f"BP_{rail}", "0V", C0G)
        b.dec("+5V", "0V", ("1uF",))
        b.cap("2.2uF", rail, "0V", C1U)
    b.res("330R", "AVDD", "0V", "1 %, 0.1 W, 0603", ref="R1")
    b.text("R1 bleeder on AVDD (10 mA): a miswired or shorted input\npushes clamp current into AVDD; the LDO cannot sink it.")
    if not diff:
        b.dec("+24V", "0V", ("100nF",), C100)
        b.add(b.next("C"), CP, "22uF", "50 V electrolytic, 105 C, 5 x 7 mm", {"+": "+24V", "-": "0V"})
        b.dec("+5V_REF", "0V", ("100nF",))

    b.head("ADC U1 (ADS131M08)")
    p = {"AVDD": "AVDD", "DVDD": "DVDD", "CAP": "CAP", "REFIN": "REFIN", "CLKIN": "CLKIN", "~SYNC/~RESET": "SYNC/RST",
         "~CS": "CS", "SCLK": "SCLK", "DIN": "DIN", "DOUT": "DOUT_U1", "~DRDY": "DRDY", "AGND": "0V", "AGND_2": "0V",
         "NC": "0V", "DGND": "0V"}
    for n in range(8):
        p[f"AIN{n}P"] = f"AIN{n}P"
        p[f"AIN{n}N"] = f"AIN{n}N"
    b.add("U1", ADS131M08, "ADS131M08IPBSR", "TQFP-32 (PBS)", p, nc=("XTAL2",))
    b.dec("AVDD", "0V", ("1uF", "100nF"))
    b.dec("DVDD", "0V", ("1uF", "100nF"))
    b.cap("220nF", "CAP", "0V", C50)
    b.cap("100nF", "REFIN", "0V", C50)
    b.res("33R", "DOUT_U1", "DOUT", ref="R2")
    b.res("10k", "CS", "DVDD", ref="R3")
    b.res("10k", "SYNC/RST", "DVDD", ref="R4")
    b.text("REFIN: 100 nF only (internal 1.2 V reference, as in the\ndatasheet test conditions). XTAL2 open: clock on CLKIN (Y1).")


def afe_channel_rc(b: B, n: int, pos: str, neg: str):
    """1k / 1k / 10 nF C0G to the ADC inputs (ADS131M08 fig. 9-1), BAV99 clamps.

    The clamps sit on the ADC side of the 1k: the 1k is what limits the current
    into AVDD. In front of it a shorted 4-20 mA transmitter (8 V on the shunt,
    RA 0R) pushed tens of mA into AVDD, more than R1 sinks: AVDD above the
    3.9 V absolute maximum of the ADC.
    """
    b.res("1.00k", pos, f"AIN{n}P", ref=f"R{100 + 10 * n + 5}")
    b.res("1.00k", neg, f"AIN{n}N", ref=f"R{100 + 10 * n + 6}")
    b.cap("10nF", f"AIN{n}P", f"AIN{n}N", C0G, ref=f"C{100 + 10 * n}")
    b.add(f"D{100 + 10 * n}", BAV99, "BAV99", "100 V 215 mA, SOT-23", {"COM": f"AIN{n}P", "K2": "AVDD", "A1": "0V"})
    if neg != "0V":
        b.add(f"D{101 + 10 * n}", BAV99, "BAV99", "100 V 215 mA, SOT-23", {"COM": f"AIN{n}N", "K2": "AVDD", "A1": "0V"})


def afe3w(blk: str) -> B:
    label, chans = AFE_USE[blk]
    b = B(blk, f"HELIOS 1 - {blk} {label} analog front end (ADS131M08, 3-terminal channels)", AFE_REV, AFE_DATE, paper="A2")
    b.blocks[blk] = ["J1", "J2", "J3", "J4"]
    table = "\n".join(f"  CH{n}  {c.split(' ', 1)[0]:6} {c.split(' ', 1)[1]}" for n, c in enumerate(chans))
    b.notes = [
        f"{blk} = {label}: ADS131M08 front end, 8 channels, 4 kSPS, synchronous with the other AFE boards\n"
        "(CLKIN from Y1, SYNC/RST common). One PCB for AFE-S1, S2, S3, S5: the parts fitted differ\n"
        "per board (value 'DNP' = position left empty). This sheet set is the population for " + blk + ".",
        "Channel use on this board:\n" + table,
        "Channel positions (n = channel): JPn supply select, Fn PTC, R1n0 series 100R (loop),\n"
        "R1n1 RA top, R1n2 RB bottom, R1n3 RS shunt, R1n4 RP pull-up from +5V_REF,\n"
        "R1n5/R1n6 1k + C1n0 10 nF C0G input filter (datasheet fig. 9-1), D1n0 BAV99 clamp\n"
        "on the ADC side of the 1k (never in front of it: the 1k limits the clamp current).",
        "Modes: LOOP 4-20 mA: V = +24V (JP 1-2), RA 0R, RS 56.0R 0.1 % (20 mA = 1.12 V).\n"
        "RATIO 0.5-4.5 V: V = +5V_REF (JP 2-3), RA 30.0k / RB 10.0k 0.1 % (4.5 V -> 1.125 V).\n"
        "NTC: RP 10.0k 0.1 % to +5V_REF + 4:1 divider (firmware ntc.load_ohms = 40k).\n"
        "DIODE (LP-06): RP 43.2k from +5V_REF (~100 uA) + 4:1 divider. REF: 40.0k/10.0k (5:1).",
        "Shorted 4-20 mA transmitter (IN to +24V): 100R + 56R + PTC (~8R) limit it to ~0.15 A until\n"
        "the PTC trips (100 mA trip, a few seconds). Meanwhile: shunt 1.3 W (pulse-proof 2512),\n"
        "100R 2.3 W (2 W pulse-proof), 8 V behind the 1k: BAV99 clamp ~4.3 mA into AVDD, taken by\n"
        "R1 330R (10 mA): the ADC input stays below its 10 mA limit. Two shorted loops at once are\n"
        "still inside R1. Loop compliance: 24 V - 20 mA x 164R = 20.7 V for the transmitter (needs >= 10 V).\n"
        "Bench: short each loop for 5 s; shunt value afterwards within 0.1 %, AVDD < 3.6 V.\n"
        "Non-loop channels: Fn and R1n0 not fitted (DNP).",
        "ADC input impedance 330 kOhm (gain 1, 8.192 MHz): with the 4:1 divider (7.5k) + 2k filter\n"
        "the reading is ~2.8 % low. Ratiometric channels cancel it (the +5V_REF read-back on S3 CH6\n"
        "has the same source impedance); 4-20 mA ~0.6 %, NTC/diode: calibrate end to end.",
        "Layout: one 0V plane, ADC AGND/DGND to it at the ADC. Analog inputs away from SCLK/CLKIN.\n"
        "C0G capacitors on the analog inputs, X7R for supplies (datasheet sec. 11).",
    ]
    b.page("Connectors, supplies, ADC")
    afe_common(b, diff=False)
    b.page("Channels CH0-CH7")
    for n, c in enumerate(chans):
        mode, tag = c.split(" ", 1)
        base = 100 + 10 * n
        b.head(f"CH{n}: {mode} {tag}")
        jp = {"LOOP": "set 1-2 (+24V loop)", "RATIO": "set 2-3 (+5V_REF)"}.get(mode, "open (V not used)")
        b.add(f"JP{1 + n}", JP3, f"Header 3p, {jp}", "2.54 mm, shunt as stated",
              {"1": f"V24_{n}", "2": f"CH{n}_V", "3": "+5V_REF"})
        loop = mode == "LOOP"
        b.add(f"F{1 + n}", PTC, "PTC 50 mA" if loop else "DNP",
              "hold 50 mA, trip 100 mA, 60 V, radial (e.g. Bourns MF-R005)" if loop else DNP,
              {"1": "+24V", "2": f"V24R_{n}"})
        b.res("100R" if loop else "DNP", f"V24R_{n}", f"V24_{n}",
              "1 %, 2 W pulse-proof, 2512 or MELF 0207" if loop else DNP, ref=f"R{base}")
        ra = {"LOOP": ("0R", R0), "REF": ("40.0k", R01)}.get(mode, ("30.0k", R01))
        rb = ("DNP", DNP) if mode == "LOOP" else ("10.0k", R01)
        rs = ("56.0R", "0.1 %, 25 ppm/K, >= 1 W pulse-proof, 2512") if mode == "LOOP" else ("DNP", DNP)
        rp = {"NTC": ("10.0k", R01), "DIODE": ("43.2k", "0.1 %, 25 ppm/K, 0805")}.get(mode, ("DNP", DNP))
        b.res(ra[0], f"CH{n}_IN", f"DIV{n}", ra[1], ref=f"R{base + 1}")
        b.res(rb[0], f"DIV{n}", "0V", rb[1], ref=f"R{base + 2}")
        b.res(rs[0], f"CH{n}_IN", "0V", rs[1], ref=f"R{base + 3}")
        b.res(rp[0], "+5V_REF", f"CH{n}_IN", rp[1], ref=f"R{base + 4}")
        afe_channel_rc(b, n, f"DIV{n}", "0V")
    b.page("Channel connectors")
    b.head("Channel connectors (pin names = system block)")
    for j, rng in (("J3", range(0, 4)), ("J4", range(4, 8))):
        pins = [f"CH{n}_{s}" for n in rng for s in ("V", "IN", "0V")]
        nets = {}
        for n in rng:
            nets |= {f"CH{n}_V": f"CH{n}_V", f"CH{n}_IN": f"CH{n}_IN", f"CH{n}_0V": "0V"}
        b.connector(j, f"CH{rng[0]}-CH{rng[-1]}, 12-way", "pluggable terminal 3.81 mm", pins, nets)
    b.single_ok |= {f"CH{n}_V" for n in range(8)}
    return b


def a16() -> B:
    b = B("A16", "HELIOS 1 - A16 AFE-S4 battery front end (ADS131M08, differential)", AFE_REV, AFE_DATE, paper="A2")
    b.blocks["A16"] = ["J1", "J2", "J3", "J4"]
    tags = ["IT-36-1A", "ET-36-1A", "IT-36-2A", "ET-36-2A", "IT-36-1B", "ET-36-1B", "IT-36-2B", "ET-36-2B"]
    b.notes = [
        "A16 = AFE-S4: battery current and voltage, differential channels (V, IN+, IN-, 0V).\n"
        "Same ADC section as the 3-terminal AFE boards; the channel part differs.",
        "Even channels: LEM HASS 400-S current sensors (IT-36). OUT -> IN+, REF -> IN-.\n"
        "2:1 divider 10.0k/10.0k 0.1 % on BOTH legs (firmware hass400Divider = 0.5):\n"
        "2.5 V +- 0.625 V -> 1.25 V +- 0.31 V, inside the ADC common-mode range.",
        "Odd channels: ET-36 isolated voltage boards (AMC1311B outputs OUTP/OUTN, common mode\n"
        "1.44 V, 0..1.008 V differential): straight in (RA 0R, RB not fitted).",
        "Channel V: +5V for the sensor (HASS ~25 mA; ET-36 board's DC-DC ~80 mA), PTC 200 mA.\n"
        "Channel 0V: sensor return = board 0V.",
        "Gain error from the ADC 330 kOhm input: HASS channels (5k + 1k per leg) ~3.6 %: calibrate\n"
        "the current gain and zero with a known current (bench log).",
    ]
    b.page("Connectors, supplies, ADC")
    afe_common(b, diff=True)
    b.page("Channels CH0-CH7")
    for n in range(8):
        base = 100 + 10 * n
        hass = n % 2 == 0
        b.head(f"CH{n}: {tags[n]} ({'HASS 400-S' if hass else 'ET-36 / AMC1311B'})")
        b.add(f"F{1 + n}", PTC, "PTC 200 mA", "hold 200 mA, trip <= 500 mA, >= 16 V, 1206", {"1": "+5V", "2": f"CH{n}_V"})
        b.cap("100nF", f"CH{n}_V", "0V", ref=f"C{base + 1}")
        ra = ("10.0k", R01) if hass else ("0R", R0)
        rb = ("10.0k", R01) if hass else ("DNP", DNP)
        b.res(ra[0], f"CH{n}_IN+", f"DP{n}", ra[1], ref=f"R{base + 1}")
        b.res(rb[0], f"DP{n}", "0V", rb[1], ref=f"R{base + 2}")
        b.res(ra[0], f"CH{n}_IN-", f"DN{n}", ra[1], ref=f"R{base + 3}")
        b.res(rb[0], f"DN{n}", "0V", rb[1], ref=f"R{base + 4}")
        afe_channel_rc(b, n, f"DP{n}", f"DN{n}")
    b.page("Channel connectors")
    b.head("Channel connectors (pin names = system block)")
    for j, rng in (("J3", range(0, 4)), ("J4", range(4, 8))):
        pins = [f"CH{n}_{s}" for n in rng for s in ("V", "IN+", "IN-", "0V")]
        nets = {}
        for n in rng:
            nets |= {f"CH{n}_V": f"CH{n}_V", f"CH{n}_IN+": f"CH{n}_IN+", f"CH{n}_IN-": f"CH{n}_IN-", f"CH{n}_0V": "0V"}
        b.connector(j, f"CH{rng[0]}-CH{rng[-1]}, 16-way", "pluggable terminal 3.81 mm", pins, nets)
    return b


# =====================================================================================
# ET-36 - isolated battery voltage: 49.0k/1.00k divider + AMC1311B (x4)
# =====================================================================================
def et36() -> B:
    b = B("ET-36", "HELIOS 1 - ET-36 isolated battery voltage board (x4)", REV, DATE, paper="A3")
    b.blocks = {k: ["J1", "J2"] for k in ("ET-36-1A", "ET-36-1B", "ET-36-2A", "ET-36-2B")}
    b.notes = [
        "ET-36 board, four fitted the same: ET-36-1A, -1B (pack 1), -2A, -2B (pack 2).\n"
        "Reads the 12S pack (0-50.4 V) across the isolation barrier for AFE-S4.",
        "HV side (battery, motor domain): HV+ -> F1 0.5 A -> 49.0k / 1.00k 0.1 % (x0.02: 50.4 V -> 1.008 V)\n"
        "-> 10R / 10 nF C0G -> AMC1311B IN (0..2 V range). SHTDN tied to GND1 (always on).\n"
        "VDD1 3.3 V: B0509S-1WR3 isolated DC-DC (from the low side +5V) + LP2985-33 on the HV side.",
        "Low side (AFE-S4 channel): VDD2 = +5V, OUTP/OUTN -> AFE-S4 IN+/IN- (differential).\n"
        "No HV-side supply -> AMC1311B fail-safe output (-2.5 V differential): firmware reports a\n"
        "broken wire (sheet SENS_MIXED note 9).",
        "Isolation: keep >= 4 mm creepage between the HV side (HV+, HV-, PS1 input... GND1) and the\n"
        "low side (+5V, 0V, OUT+/OUT-), slot under AMC1311B and B0509S. Battery negative HV- is\n"
        "the HV-side ground (GND1): never connect it to 0V.",
        "HV+ lead: fuse it at the battery end too (wire protection; F1 protects this board only).",
    ]
    b.page("ET-36 schematic")
    b.head("Connectors (pin names = system block ET-36)")
    b.connector("J1", "Battery side, 2-way", "pluggable terminal 5.08 mm, 300 V", ["HV+", "HV-"], {"HV+": "HV+", "HV-": "HV-"})
    b.connector("J2", "AFE-S4 side, 4-way", "2.54 mm locking header", ["+5V", "OUT+", "OUT-", "0V"],
                {"+5V": "+5V", "OUT+": "OUT+", "OUT-": "OUT-", "0V": "0V"})
    b.head("HV-side divider and filter")
    b.add("F1", FUSE, "0.5 A", "fast, 63 V, 1206 SMD fuse", {"1": "HV+", "2": "HVF"})
    b.res("49.0k", "HVF", "DIVH", "0.1 %, 25 ppm/K, 0.25 W, 1206, 200 V", ref="R1")
    b.res("1.00k", "DIVH", "HV-", R01, ref="R2")
    b.res("10R", "DIVH", "AMC_IN", "1 %, 0.1 W, 0603", ref="R3")
    b.cap("10nF", "AMC_IN", "HV-", C0G, ref="C1")
    b.head("HV-side supply VDD1 3.3 V")
    b.add("PS1", B0509S, "B0509S-1WR3", "Mornsun, 5 V -> 9 V 1 W, 1.5 kV, SIP-4",
          {"Vin": "+5V", "GND": "0V", "+Vo": "V9", "0V": "HV-"})
    b.cap("4.7uF", "+5V", "0V", C10U, ref="C2")
    b.cap("4.7uF", "V9", "HV-", "25 V X7R 10 %, 0805", ref="C3")
    b.add("U2", LP2985_33, "LP2985-33DBVR", "150 mA LDO, SOT-23-5", {"VIN": "V9", "ON": "V9", "GND": "HV-",
                                                                   "VOUT": "VDD1", "BP": "BP1"})
    b.cap("10nF", "BP1", "HV-", C0G, ref="C4")
    b.cap("2.2uF", "VDD1", "HV-", C1U, ref="C5")
    b.head("Isolated amplifier")
    b.add("U1", AMC1311, "AMC1311BDWVR", "SOIC-8 wide (DWV), 7 kV peak isolation",
          {"VDD1": "VDD1", "IN": "AMC_IN", "SHTDN": "HV-", "GND1": "HV-", "VDD2": "+5V", "OUTP": "OUT+", "OUTN": "OUT-",
           "GND2": "0V"})
    b.cap("100nF", "VDD1", "HV-", ref="C6")
    b.cap("1uF", "VDD1", "HV-", C1U, ref="C7")
    b.cap("100nF", "+5V", "0V", ref="C8")
    b.cap("1uF", "+5V", "0V", C1U, ref="C9")
    return b


# =====================================================================================
# A18 - fast sensor conditioner: 2 x IEPE 4 mA, 4 x ADXL1001 5 V; R70/R71 bias dividers
# =====================================================================================
def a18() -> B:
    b = B("A18", "HELIOS 1 - A18 fast sensor conditioner, R70/R71", REV, DATE, paper="A3")
    b.blocks = {"A18": ["J1", "J2", "J3"], "R70": ["J5"], "R71": ["J6"]}
    b.notes = [
        "A18: IEPE supply for PT-28D (CH1) and VT-33 (CH2): 4 mA constant current from +24V\n"
        "(LM334, 16.9R: 67.7 mV / 16.9R = 4.0 mA at 25 C, +0.34 %/K), AC-coupled out to AD7606\n"
        "(10 uF + 100k: 0.16 Hz with the AD7606 1 MOhm). Compliance ~22 V (sensor bias 8-12 V).",
        "ADXL1001 eval boards (CH3..CH6): +5V through 10R / 10 uF per channel, signal\n"
        "100R + 1 nF to the AD7606 input (+-5 V range; ADXL out 2.5 +- 2 V).",
        "R70 / R71 (system blocks on sheet SENS_FAST) are fitted on this board: 470k / 100k 1 %\n"
        "+ 100 nF from the IEPE terminal (CH1_SIG / CH2_SIG) -> AD7606 V7 / V8 (bias read-back).\n"
        "J5/J6 'IN (bias)' pins are test points on the same net as CH1_SIG / CH2_SIG.",
        "LM334M is rated 0-70 C: keep A18 inside the PCU box. For -25..+100 C use LM234Z-3\n"
        "(TO-92) with the same resistor.",
        "CH1_V, CH2_V: not used (2-wire IEPE: supply and signal on one coax).",
    ]
    b.page("A18 schematic")
    b.head("Connectors (pin names = system block A18)")
    b.connector("J1", "Supplies, 3-way", "2.54 mm locking header", ["+24V", "+5V", "0V"], {"+24V": "+24V", "+5V": "+5V", "0V": "0V"})
    pins2 = [f"CH{n}_{s}" for n in range(1, 7) for s in ("V", "SIG", "0V")]
    n2 = {}
    for n in range(1, 7):
        n2 |= {f"CH{n}_V": f"VA{n}", f"CH{n}_SIG": f"SIG{n}", f"CH{n}_0V": "0V"}
    b.connector("J2", "Sensors, 18-way", "pluggable terminal 3.81 mm (IEPE: BNC to terminal)", pins2, n2,
                nc=("CH1_V", "CH2_V"))
    pins3 = [p for n in range(1, 7) for p in (f"OUT{n}", f"OUT{n}_0V")]
    b.connector("J3", "To AD7606, 12-way", "2.54 mm locking header", pins3,
                {f"OUT{n}": f"OUT{n}" for n in range(1, 7)} | {f"OUT{n}_0V": "0V" for n in range(1, 7)})
    b.head("IEPE supply filter")
    b.res("100R", "+24V", "+24V_IEPE", "1 %, 0.25 W, 1206", ref="R1")
    b.add("C1", CP, "47uF", "50 V electrolytic, 105 C, 6.3 x 7.7 mm", {"+": "+24V_IEPE", "-": "0V"})
    b.cap("100nF", "+24V_IEPE", "0V", C100, ref="C2")
    b.dec("+24V", "0V", ("100nF",), C100)
    b.dec("+5V", "0V", ("10uF", "100nF"))
    for n in (1, 2):
        b.head(f"CH{n}: IEPE {'PT-28D' if n == 1 else 'VT-33'}")
        b.add(f"U{n}", LM334, "LM334M", "SOIC-8, 4.0 mA set",
              {"V+": "+24V_IEPE", "R": f"RSET{n}", "V-": f"SIG{n}", "V-_3": f"SIG{n}", "V-_6": f"SIG{n}",
               "V-_7": f"SIG{n}"}, nc=("NC5", "NC8"))
        b.res("16.9R", f"RSET{n}", f"SIG{n}", "1 %, 50 ppm/K, 0.1 W, 0603", ref=f"R{10 * n}")
        b.cap("10uF", f"SIG{n}", f"OUT{n}", "50 V X7R 10 %, 1210", ref=f"C{10 * n}")
        b.res("100k", f"OUT{n}", "0V", ref=f"R{10 * n + 1}")
    for n in range(3, 7):
        b.head(f"CH{n}: ADXL1001 {['VT-12-1', 'VT-12-2', 'VT-19-1', 'VT-19-2'][n - 3]}")
        b.res("10R", "+5V", f"VA{n}", "1 %, 0.25 W, 1206", ref=f"R{10 * n}")
        b.cap("10uF", f"VA{n}", "0V", C10U, ref=f"C{10 * n}")
        b.cap("100nF", f"VA{n}", "0V", C50, ref=f"C{10 * n + 1}")
        b.res("100R", f"SIG{n}", f"OUT{n}", ref=f"R{10 * n + 1}")
        b.cap("1nF", f"OUT{n}", "0V", C0G, ref=f"C{10 * n + 2}")
    for n, (blk, j) in enumerate((("R70", "J5"), ("R71", "J6")), start=1):
        b.head(f"{blk}: IEPE bias read-back CH{n} -> AD7606 V{6 + n}")
        b.connector(j, f"{blk} to AD7606, 3-way", "2.54 mm header (IN = test point)", ["IN_(bias)", "OUT", "0V"],
                    {"IN_(bias)": f"SIG{n}", "OUT": f"BIAS{n}", "0V": "0V"})
        b.res("470k", f"SIG{n}", f"BIAS{n}", "1 %, 100 ppm/K, 0.1 W, 0603", ref=f"R{70 + n}")
        b.res("100k", f"BIAS{n}", "0V", ref=f"R{72 + n}")
        b.cap("100nF", f"BIAS{n}", "0V", ref=f"C{70 + n}")
    return b


# =====================================================================================
# U7 - +5V_REF: REF5050 + OPA197 + BCP56 follower, 100 mA, current limit
# =====================================================================================
def u7() -> B:
    b = B("U7", "HELIOS 1 - U7 +5V_REF ratiometric reference, 100 mA", REV, DATE, paper="A3")
    b.blocks["U7"] = ["J1"]
    b.notes = [
        "+5V_REF feeds the 13 ratiometric 0.5-4.5 V sensors, NTC pull-ups, LP-06 bias, ZT-40 pots\n"
        "and the read-back on AFE-S3 CH6 (~80 mA in all). REF5050 (5.000 V 0.05 %) drives OPA197,\n"
        "which drives the BCP56 emitter follower; the loop closes at the output (after R5).",
        "Current limit: Q2 conducts when the drop on R5 (4.7R) reaches ~0.65 V: ~140 mA. A shorted\n"
        "sensor cable then costs ~0.9 W in R4 (47R, 2 W) and ~1.1 W in Q1: Q1 needs >= 4 cm2 copper.\n"
        "Normal 80 mA: R4 0.3 W, Q1 ~0.5 W.",
        "Stability: R3 1k isolates the op-amp from Q1; C7 1 nF from OUT to -IN closes the fast loop\n"
        "around the op-amp, R6 10k the slow loop from the output (dual-loop). Bench check: 10 uF + the\n"
        "harness on +5V_REF, 10 mA -> 80 mA load step: no ringing, settles < 100 us.",
        "+5V_REF goes to the AFE boards in its own wire pair (no other load on the pair).",
    ]
    b.page("U7 schematic")
    b.head("Connector (pin names = system block U7)")
    b.connector("J1", "3-way", "2.54 mm locking header", ["VIN", "0V", "+5V_REF"], {"VIN": "+15V", "0V": "0V", "+5V_REF": "+5V_REF"})
    b.head("Reference")
    b.dec("+15V", "0V", ("10uF", "100nF"))
    b.add("U1", REF5050, "REF5050AIDR", "SOIC-8, 0.05 %, 3 ppm/K", {"VIN": "+15V", "TRIM/NR": "NR", "GND": "0V", "VOUT": "VREF"},
          nc=("TEMP", "DNC1", "DNC7", "DNC8"))
    b.cap("1uF", "NR", "0V", C1U, ref="C3")
    b.cap("1uF", "VREF", "0V", C1U, ref="C4")
    b.head("Buffer")
    b.add("U2", OPA197, "OPA197IDR", "SOIC-8", {"V+": "+15V", "+IN": "VREF", "-IN": "FB", "V-": "0V", "OUT": "OPOUT"},
          nc=("NC1", "NC5", "NC8"))
    b.cap("100nF", "+15V", "0V", ref="C5")
    b.res("1.00k", "OPOUT", "BASE", ref="R3")
    b.add("Q1", BCP56, "BCP56-16", "NPN 80 V 1 A, SOT-223", {"B": "BASE", "C": "COLL", "C_TAB": "COLL", "E": "EMIT"})
    b.res("47R", "+15V", "COLL", "5 %, 2 W, 2512 (or 2 x 100R 1 W)", ref="R4")
    b.res("4.7R", "EMIT", "+5V_REF", "1 %, 0.5 W, 1206", ref="R5")
    b.add("Q2", BC847, "BC847B", "NPN 45 V, SOT-23", {"B": "EMIT", "C": "BASE", "E": "+5V_REF"})
    b.res("10.0k", "+5V_REF", "FB", ref="R6")
    b.cap("1nF", "OPOUT", "FB", C0G, ref="C7")
    b.cap("10uF", "+5V_REF", "0V", C10U, ref="C8")
    b.cap("100nF", "+5V_REF", "0V", ref="C9")
    b.add("TP1", TP, "Test point", "+5V_REF", {"TP": "+5V_REF"})
    return b


# =====================================================================================
# Y1 - 8.192 MHz ADC master clock
# =====================================================================================
def y1() -> B:
    b = B("Y1", "HELIOS 1 - Y1 ADC master clock 8.192 MHz", REV, DATE, paper="A4")
    b.blocks["Y1"] = ["J1"]
    b.notes = [
        "Y1 clocks the five ADS131M08 (CLKIN). 8.192 MHz -> fMOD 4.096 MHz, 4 kSPS (OSR 1024).\n"
        "33R source termination at the oscillator. Daisy-chain CLKIN to S1..S5 on one short\n"
        "twisted pair (<= 30 cm); look at CLKIN of the last board on the bench (no double edges).",
    ]
    b.page("Y1 schematic")
    b.connector("J1", "3-way", "2.54 mm locking header", ["+3V3", "0V", "OUT"], {"+3V3": "+3V3", "0V": "0V", "OUT": "OUT"})
    b.add("FB1", FB, "600R @ 100 MHz", "0603, 500 mA", {"1": "+3V3", "2": "VOSC"})
    b.dec("VOSC", "0V", ("10uF", "100nF"))
    b.add("Y1", OSC, "8.192 MHz", "CMOS 3.3 V, +-50 ppm, 3.2 x 2.5 mm (e.g. Abracon ASE-8.192MHZ)",
          {"VDD": "VOSC", "OE": "VOSC", "GND": "0V", "OUT": "CK"})
    b.res("33R", "CK", "OUT", ref="R1")
    return b


# =====================================================================================
# A5 - PCU carrier: Teensy 4.1 + CAN (U2, PS4) + watchdog (U3, U9) + decoders (U5, U6) + U8
# =====================================================================================
def a5() -> B:
    b = B("A5", "HELIOS 1 - A5 PCU carrier (Teensy 4.1, CAN, watchdog, SPI1 decoders)", REV, DATE, paper="A2")
    io = {n: n.split("_", 1)[1] for n in TEENSY_IO}
    io |= {"2_HS0": "HS0", "3_HS1": "HS1", "4_HS2": "HS2", "33_HS5": "HS5", "36_HS3": "HS3", "37_HS4": "HS4",
           "9_DRDY_F_(BUSY)": "DRDY_F", "12_MISO": "SPI0_MISO", "13_SCK": "SCK0_T", "18_SDA": "I2C_SDA",
           "19_SCL": "I2C_SCL", "20_A6_24V_MON": "MON_24V", "21_A7_5V_MON": "MON_5V", "26_MOSI1": "MOSI1_T",
           "27_SCK1": "SCK1_T", "39_MISO1": "SPI1_MISO"}
    io |= {f"{14 + k}_A{k}_NTC{k + 1}": f"NTC{k + 1}" for k in range(4)}
    io_nc = ["0_CAN2_RX_(rsvd)", "1_CAN2_TX_(rsvd)", "11_MOSI"]
    for n in io_nc:
        del io[n]
    b.net_match = {
        "A5": {n: ("U1", n) for n in TEENSY_IO} | {
            "VIN_5V": ("F1", "2"), "GND": ("U1", "GND"), "AGND": ("J11", "NTC1_RTN"), "3V3_OUT": ("U1", "3V3"),
            "24V_MON_IN": ("J2", "+24V_PCU"),
            # the monitor dividers are on this board: unconnected in the system, connected here
            "20_A6_24V_MON": ("U1", "20_A6_24V_MON", "internal"), "21_A7_5V_MON": ("U1", "21_A7_5V_MON", "internal"),
            # Ethernet leaves through the RJ45 jack of the kit module, not through this PCB
            "ETH_TX+": ("U20", "ETH_TX+", "jack"), "ETH_TX-": ("U20", "ETH_TX-", "jack"),
            "ETH_RX+": ("U20", "ETH_RX+", "jack"), "ETH_RX-": ("U20", "ETH_RX-", "jack"),
            # clock / data outputs: the block pin is the far side of the 33R source resistor
            "13_SCK": ("J6", "SCLK"), "26_MOSI1": ("J7", "DIN"), "27_SCK1": ("J7", "SCLK")},
        "U2": "U2", "U5": "U5", "U6": "U6", "U8": "U8", "J1": "J1",
        "U3": {"WDI": ("U3", "WDI"), "SET1": ("U3", "SET1"), "VCC_3V3": ("U3", "VDD"), "GND": ("U3", "GND"),
               "WDO_(OD)": ("U3", "~WDO")},
        "U9": {"/CLR": ("U9A", "~CLR"), "/PRE": ("U9A", "~PRE"), "EN_IN": ("U9B", "A"), "VCC_3V3": ("U9A", "VCC"),
               "GND": ("U9A", "GND"), "EN_OUT": ("U9B", "Y"), "Q": ("U9A", "Q")},
        "PS4": {"IN+": ("PS4", "Vin"), "IN-": ("PS4", "GND"), "OUT+": ("U21", "VOUT"), "OUT-": ("PS4", "0V")},
        "S2": {"1": ("J10", "WDT_RST_N"), "2": ("J10", "0V")},
    }
    b.notes = [
        "A5 PCU CARRIER - carries the Teensy 4.1 (U1, in sockets) and the PCU parts of sheet PCU:\n"
        "U2 isolated CAN + PS4 supply, U3 watchdog + U9 latch, U5/U6 SPI1 chip-select decoders,\n"
        "U8 servo buffer, J1 servo connector, J10 for the WDT RESET button S2. Every pin of these\n"
        "system blocks is on the same net as in the system schematic (checked by CI), and every\n"
        "net that leaves the PCU reaches a connector here.",
        "Power: +5V from PS1 (J2) -> F1 1.1 A PTC -> D1 TVS -> +5V rail (also to A20, A21 via J3/J4,\n"
        "U8, PS4). Teensy VIN through Schottky D2: USB and +5V can be on together (no back-feed).\n"
        "+3V3_PCU = Teensy 3.3 V output (250 mA max; carrier load < 40 mA).",
        "Power-on states (note 8 of sheet PCU), all fitted here:\n"
        "  10k up: CS_EN_T, CS_EN_S, CS_F (nothing selected), DIO_INT, CAN1_TX (bus recessive), WDO_N.\n"
        "  10k down: DO_EN, DO_EN_HW, FAST_CONVST, FAST_RST, SERVO1_PWM, SERVO2_PWM.\n"
        "  100k down: HS0..HS5 (A21 cable unplugged: no false pulses), DRDY_F (BUSY), SPI0/1 MISO.\n"
        "  100k up: DRDY_S, DRDY_S2 (AFE off: no false data-ready edges).",
        "Watchdog (note 12): U3 TPS3431, CWD 100 pF C0G (57-69 ms), SET1 = DO_EN (off while DO_EN is\n"
        "low). WDO_N -> U9A /CLR latches Q = WDT_OK low. U9B: DO_EN_HW = DO_EN AND WDT_OK.\n"
        "/PRE: 100k + 1 uF power-on preset, S2 (J10) presets by hand.",
        "CAN1: U2 ISO1050, bus side from PS4 = B0509S (5 V -> 9 V isolated) + U21 LP2985-50:\n"
        "ISO1050 VCC2 needs 4.75-5.25 V; an unregulated B0505S gives up to 6 V at light load.\n"
        "R bleeder 2.2k = B0509S minimum load. Split termination 2 x 60.4R + 4.7 nF at this bus end\n"
        "(JP1 closed; open it only if the PCU is not at a bus end). ESD diodes at J12.",
        "Monitors (pins 20, 21; firmware does not read them yet): MON_24V = 24V x 10k/110k\n"
        "(full scale 36 V), MON_5V = 5V x 1/2. NTC1..4: 10.0k 0.1 % to +3V3_PCU (ratiometric with the\n"
        "Teensy ADC, firmware ntc.pullup_ohms = 10000), 100 nF at the pin, returns on NTC_AGND,\n"
        "joined to 0V at one point (R13 0R, next to the Teensy GND pin).",
        "Ethernet: PJRC Ethernet kit (U20) on the 6-pin header, RJ45 to the media converter A30.\n"
        "Logic levels: every signal here is 3.3 V except U8 outputs (5 V servo PWM) and +5V.",
    ]

    b.page("Teensy 4.1, power, monitors, NTC, Ethernet")
    b.head("Power input")
    b.connector("J2", "Power in, 3-way", "pluggable terminal 3.81 mm", ["+5V", "0V", "+24V_PCU"],
                {"+5V": "+5V_IN", "0V": "0V", "+24V_PCU": "+24V_PCU"})
    b.add("F1", PTC, "PTC 1.1 A", "hold 1.1 A, trip 2.2 A, 16 V, 1812", {"1": "+5V_IN", "2": "+5V"})
    b.add("D1", TVS, "SMBJ6.0A", "600 W TVS, 6.0 V standoff, SMB", {"A": "0V", "K": "+5V"})
    b.add(b.next("C"), CP, "47uF", "16 V electrolytic, 105 C, 5 x 5.4 mm", {"+": "+5V", "-": "0V"})
    b.dec("+5V", "0V")
    b.add("D2", D, "SS14", "1 A 40 V Schottky, SMA", {"A": "+5V", "K": "VIN_T"})
    b.dec("VIN_T", "0V", ("10uF", "100nF"))
    b.text("D2: USB and +5V can feed the Teensy together.")

    b.head("Teensy 4.1 (U1)")
    b.add("U1", TEENSY41, "Teensy 4.1", "PJRC TEENSY41 (with PSRAM), 2 x 24 female headers 2.54 mm",
          io | {"GND": "0V", "3V3": "+3V3_PCU", "VIN": "VIN_T", "ETH_T+": "ETHP_T+", "ETH_T-": "ETHP_T-",
                "ETH_R+": "ETHP_R+", "ETH_R-": "ETHP_R-", "ETH_LED": "ETHP_LED", "ETH_GND": "0V"},
          nc=io_nc + ["VBAT", "PROGRAM", "ON/OFF"])
    b.dec("+3V3_PCU", "0V", ("10uF", "100nF"))
    for net in ("+3V3_PCU", "+5V", "0V"):
        b.add(b.next("TP"), TP, "Test point", net, {"TP": net})

    b.head("Supply monitors (pins 20, 21)")
    b.res("100k", "+24V_PCU", "MON_24V")
    b.res("10.0k", "MON_24V", "0V")
    b.cap("100nF", "MON_24V", "0V")
    b.res("10.0k", "+5V", "MON_5V")
    b.res("10.0k", "MON_5V", "0V")
    b.cap("100nF", "MON_5V", "0V")

    b.head("Pack NTC inputs (pins 14-17)")
    for k in range(1, 5):
        b.res("10.0k", "+3V3_PCU", f"NTC{k}", R01)
        b.cap("100nF", f"NTC{k}", "NTC_AGND")
    b.res("0R", "NTC_AGND", "0V", "0 Ohm net tie, 0603, at the Teensy GND pin", ref="R13")
    b.connector("J11", "Pack NTCs TT-37-1..4, 8-way", "pluggable terminal 3.81 mm",
                [x for k in range(1, 5) for x in (f"NTC{k}", f"NTC{k}_RTN")],
                {x: (f"NTC{x[3]}" if not x.endswith("RTN") else "NTC_AGND")
                 for k in range(1, 5) for x in (f"NTC{k}", f"NTC{k}_RTN")})

    b.head("Ethernet (U20, to A30)")
    b.add("U20", ETHKIT, "PJRC Ethernet kit", "PJRC Ethernet kit for Teensy 4.1 (RJ45 MagJack + 6-pin cable)",
          {"T+": "ETHP_T+", "T-": "ETHP_T-", "R+": "ETHP_R+", "R-": "ETHP_R-", "LED": "ETHP_LED", "GND": "0V",
           "SHIELD": "ETH_SHLD"}, nc=("ETH_TX+", "ETH_TX-", "ETH_RX+", "ETH_RX-"))
    b.text("U20 RJ45 contacts: patch cable to A30, not on this PCB.")
    b.cap("1nF", "ETH_SHLD", "0V", "2 kV X7R 10 %, 1206")
    b.res("1M", "ETH_SHLD", "0V", "1 %, 0.25 W, 1206")

    b.page("Watchdog, CAN, servo buffer")
    b.head("Watchdog U3 + latch U9 (note 12)")
    b.add("U3", TPS3431, "TPS3431SDRBR", "SON-8 (DRB)",
          {"VDD": "+3V3_PCU", "WDI": "WDT_KICK", "SET1": "DO_EN", "EN": "+3V3_PCU", "CWD": "CWD", "GND": "0V",
           "~WDO": "WDO_N"}, nc=("ENOUT",))
    b.dec("+3V3_PCU", "0V")
    b.cap("100pF", "CWD", "0V", "50 V C0G 1 %, 0603")
    b.res("10k", "WDO_N", "+3V3_PCU")
    b.res("10k", "DO_EN", "0V")
    b.add("U9A", LVC1G74, "74LVC1G74DCUR", "VSSOP-8",
          {"VCC": "+3V3_PCU", "CLK": "0V", "D": "0V", "~PRE": "WDT_RST_N", "~CLR": "WDO_N", "GND": "0V",
           "Q": "WDT_OK"}, nc=("~Q",))
    b.dec("+3V3_PCU", "0V")
    b.res("100k", "WDT_RST_N", "+3V3_PCU")
    b.cap("1uF", "WDT_RST_N", "0V", C1U)
    b.add("U9B", LVC1G08, "74LVC1G08DBVR", "SOT-23-5",
          {"VCC": "+3V3_PCU", "A": "DO_EN", "B": "WDT_OK", "GND": "0V", "Y": "DO_EN_HW"})
    b.dec("+3V3_PCU", "0V")
    b.res("10k", "DO_EN_HW", "0V")
    b.connector("J10", "WDT RESET button S2, 2-way", "2.54 mm locking header (to S2 on the PCU box)",
                ["WDT_RST_N", "0V"], {"WDT_RST_N": "WDT_RST_N", "0V": "0V"})
    for net in ("DO_EN_HW", "WDT_OK"):
        b.add(b.next("TP"), TP, "Test point", net, {"TP": net})

    b.head("CAN1: isolated supply PS4 + U21, transceiver U2")
    b.add("PS4", B0509S, "B0509S-1WR3", "Mornsun, 5 V -> 9 V 1 W, 1.5 kV, SIP-4",
          {"Vin": "+5V", "GND": "0V", "+Vo": "CAN_9V", "0V": "CAN_GND"})
    b.cap("4.7uF", "+5V", "0V", C10U)
    b.cap("4.7uF", "CAN_9V", "CAN_GND", "25 V X7R 10 %, 0805")
    b.res("2.2k", "CAN_9V", "CAN_GND", "1 %, 0.1 W, 0603")
    b.add("U21", LP2985_50, "LP2985-50DBVR", "150 mA LDO, SOT-23-5",
          {"VIN": "CAN_9V", "ON": "CAN_9V", "GND": "CAN_GND", "VOUT": "CAN_BUS_5V", "BP": "CAN_BP"})
    b.cap("10nF", "CAN_BP", "CAN_GND", C0G)
    b.cap("2.2uF", "CAN_BUS_5V", "CAN_GND", C1U)
    b.add("U2", ISO1050, "ISO1050DUBR", "SOP-8 (DUB), 2.5 kV isolation",
          {"VCC1": "+3V3_PCU", "TXD": "CAN1_TX", "RXD": "CAN1_RX", "GND1": "0V", "VCC2": "CAN_BUS_5V",
           "CANH": "CAN_H", "CANL": "CAN_L", "GND2": "CAN_GND"})
    b.cap("100nF", "+3V3_PCU", "0V")
    b.cap("100nF", "CAN_BUS_5V", "CAN_GND")
    b.res("10k", "CAN1_TX", "+3V3_PCU")
    b.res("60.4R", "CAN_H", "CAN_TM", "1 %, 0.25 W, 1206")
    b.res("60.4R", "CAN_TM", "CAN_TL", "1 %, 0.25 W, 1206")
    b.add("JP1", JP2, "Solder jumper, CLOSED", "closed = termination on (PCU at a bus end)", {"1": "CAN_TL", "2": "CAN_L"})
    b.cap("4.7nF", "CAN_TM", "CAN_GND", C100)
    b.add("D3", TVS, "PESD24VL1BA", "24 V bidirectional ESD, SOD-323", {"A": "CAN_GND", "K": "CAN_H"})
    b.add("D4", TVS, "PESD24VL1BA", "24 V bidirectional ESD, SOD-323", {"A": "CAN_GND", "K": "CAN_L"})
    b.connector("J12", "CAN1 to ESC 1/2, 3-way", "pluggable terminal 3.81 mm (twisted pair + CAN_GND)",
                ["CAN_H", "CAN_L", "CAN_GND"], {"CAN_H": "CAN_H", "CAN_L": "CAN_L", "CAN_GND": "CAN_GND"})

    b.head("Servo buffer U8, TVC connector J1")
    b.add("U8", AHCT125, "SN74AHCT125DR", "SOIC-14",
          {"VCC": "+5V", "1~OE": "0V", "1A": "SERVO1_PWM", "2~OE": "0V", "2A": "SERVO2_PWM", "3~OE": "+5V",
           "3A": "0V", "4~OE": "+5V", "4A": "0V", "GND": "0V", "1Y": "SERVO1_5V", "2Y": "SERVO2_5V"},
          nc=("3Y", "4Y"))
    b.dec("+5V", "0V")
    b.res("10k", "SERVO1_PWM", "0V")
    b.res("10k", "SERVO2_PWM", "0V")
    b.connector("J1", "TVC servo, 3-way", "2.54 mm locking header", ["SERVO1", "SERVO2", "0V"],
                {"SERVO1": "SERVO1_5V", "SERVO2": "SERVO2_5V", "0V": "0V"})

    b.page("SPI chip selects, I2C, cables")
    b.head("CS decoder U5 (RTD, TC)")
    p5 = {"VCC": "+3V3_PCU", "A0": "CS_A0", "A1": "CS_A1", "A2": "CS_A2", "A3": "CS_A3", "~E1": "CS_EN_T",
          "~E2": "0V", "GND": "0V"}
    p5 |= {f"Y{k}": f"CS_RTD{k}" for k in range(7)} | {f"Y{7 + k}": f"CS_TC{k}" for k in range(8)}
    b.add("U5", HC154, "CD74HC154M96", "SOIC-24", p5, nc=("Y15",))
    b.dec("+3V3_PCU", "0V")
    b.head("CS decoder U6 (AFE, ADS1220)")
    p6 = {"VCC": "+3V3_PCU", "A0": "CS_A0", "A1": "CS_A1", "A2": "CS_A2", "A3": "CS_A3", "~E1": "CS_EN_S",
          "~E2": "0V", "GND": "0V"}
    p6 |= {f"Y{k}": f"CS_S{k + 1}" for k in range(5)} | {f"Y{5 + k}": f"CS_LC{k + 1}" for k in range(3)}
    b.add("U6", HC154, "CD74HC154M96", "SOIC-24", p6, nc=tuple(f"Y{k}" for k in range(8, 16)))
    b.dec("+3V3_PCU", "0V")
    b.head("SPI source termination (at the Teensy pins)")
    b.res("33R", "SCK0_T", "SPI0_SCK")
    b.res("33R", "SCK1_T", "SPI1_SCK")
    b.res("33R", "MOSI1_T", "SPI1_MOSI")
    b.head("Power-on pull-ups / pull-downs (note 8)")
    for net in ("CS_EN_T", "CS_EN_S", "CS_F", "DIO_INT"):
        b.res("10k", net, "+3V3_PCU")
    for net in ("FAST_CONVST", "FAST_RST"):
        b.res("10k", net, "0V")
    for net in ("DRDY_S", "DRDY_S2"):
        b.res("100k", net, "+3V3_PCU")
    for net in ("DRDY_F", "SPI0_MISO", "SPI1_MISO") + tuple(f"HS{k}" for k in range(6)):
        b.res("100k", net, "0V")
    b.res("2.2k", "I2C_SDA", "+3V3_PCU")
    b.res("2.2k", "I2C_SCL", "+3V3_PCU")

    b.head("Cables (pin names = the mating board)")
    b.connector("J3", "To A20 J1, 5-way", "2.54 mm locking header, 1:1 cable", ["SDA", "SCL", "EN", "+5V", "GND"],
                {"SDA": "I2C_SDA", "SCL": "I2C_SCL", "EN": "DO_EN_HW", "+5V": "+5V", "GND": "0V"})
    b.connector("J4", "To A21 J1, 6-way", "2.54 mm locking header, 1:1 cable",
                ["SDA", "SCL", "INT", "IN10_WDT_OK_(3V3)", "+5V", "GND"],
                {"SDA": "I2C_SDA", "SCL": "I2C_SCL", "INT": "DIO_INT", "IN10_WDT_OK_(3V3)": "WDT_OK", "+5V": "+5V",
                 "GND": "0V"})
    b.connector("J5", "From A21 J4, 7-way", "2.54 mm locking header, 1:1 cable",
                [f"HS{k}_OUT" for k in range(6)] + ["GND"], {f"HS{k}_OUT": f"HS{k}" for k in range(6)} | {"GND": "0V"})
    b.connector("J6", "To A10 AD7606, 7-way", "2.54 mm locking header",
                ["SCLK", "DOUTA", "CS", "BUSY", "CONVST", "RESET", "0V"],
                {"SCLK": "SPI0_SCK", "DOUTA": "SPI0_MISO", "CS": "CS_F", "BUSY": "DRDY_F", "CONVST": "FAST_CONVST",
                 "RESET": "FAST_RST", "0V": "0V"})
    b.connector("J7", "SPI1 bus to AFE / A14 / A15 / A19, 7-way", "2.54 mm locking header",
                ["SCLK", "DIN", "DOUT", "SYNC/RST", "DRDY_S", "DRDY_S2", "0V"],
                {"SCLK": "SPI1_SCK", "DIN": "SPI1_MOSI", "DOUT": "SPI1_MISO", "SYNC/RST": "ADC_SYNC",
                 "DRDY_S": "DRDY_S", "DRDY_S2": "DRDY_S2", "0V": "0V"})
    b.connector("J8", "Chip selects AFE + ADS1220, 9-way", "2.54 mm locking header",
                [f"CS_S{k}" for k in range(1, 6)] + [f"CS_LC{k}" for k in range(1, 4)] + ["0V"],
                {f"CS_S{k}": f"CS_S{k}" for k in range(1, 6)} | {f"CS_LC{k}": f"CS_LC{k}" for k in range(1, 4)}
                | {"0V": "0V"})
    b.connector("J9", "Chip selects RTD + TC, 16-way", "2.54 mm locking header",
                [f"CS_RTD{k}" for k in range(7)] + [f"CS_TC{k}" for k in range(8)] + ["0V"],
                {f"CS_RTD{k}": f"CS_RTD{k}" for k in range(7)} | {f"CS_TC{k}": f"CS_TC{k}" for k in range(8)}
                | {"0V": "0V"})
    b.text("SPI1 runs at 20 MHz for the AFE ADCs (4 MHz for the others), SPI0 at\n"
           "15 MHz: 33R source resistors at the Teensy, cables <= 0.5 m with a 0V\n"
           "wire beside every clock and select. Bench: look at SCLK at the farthest\n"
           "board (no step on the edges, no ringing past 0.8 V / 2.0 V).")
    return b


# =====================================================================================
# A14 - TC-8: 8 x MAX31856 type K thermocouple
# =====================================================================================
TC_TAGS = ["TT-23", "TT-24", "TT-26-1", "TT-26-2", "TT-30", "TT-31-1", "TT-31-2", "TT-32"]
RTD_TAGS = ["TT-02", "TT-05", "TT-08", "TT-10-1", "TT-10-2", "TT-16", "TT-17"]
RTD_3W = {0, 2, 6}  # = firmware rtdThreeWire 0x45 (sensor_frontend.h)


def spi_header(b: B, ref: str, cs: list[str], sdi="SDI", sdo="SDO", sclk="SCLK", supply="+3V3"):
    pins = [sclk, sdi, sdo] + cs + [supply, "0V"]
    nets = {sclk: "SCLK", sdi: "MOSI", sdo: "MISO", supply: supply, "0V": "0V"} | {c: c for c in cs}
    b.connector(ref, f"SPI1 + supply, {len(pins)}-way", "2.54 mm locking header (from A5 J7 / J9)", pins, nets)


def a14() -> B:
    b = B("A14", "HELIOS 1 - A14 TC-8 thermocouple board (8 x MAX31856)", REV, DATE, paper="A2")
    b.blocks["A14"] = ["J1", "J2", "J3"]
    b.notes = [
        "A14 TC-8: eight type K thermocouples, one MAX31856 each, on SPI1 (4 MHz, mode 1),\n"
        "chip selects CS0..CS7 = CS_TC0..7 from decoder U5 on A5. Supply +3V3 = +3V3_A (PS3).",
        "Input per channel (as the Adafruit MAX31856 breakout): 100R in each lead, 10 nF from each\n"
        "input to 0V, 100 nF across; BIAS on the T- lead (sets the thermocouple common mode).\n"
        "Thermocouples must be insulated from the stand (grounded-junction probes: not allowed,\n"
        "the common mode is set here).",
        "COLD JUNCTION: each MAX31856 measures its own temperature as the cold junction. Put each\n"
        "terminal pair right next to its chip, no copper pour heat path from regulators, and keep\n"
        "the board out of air drafts: a terminal 2 C warmer than the chip is a 2 C error.\n"
        "Use type K (or copper) terminals; the firmware sets type K, averaging per limits file.",
        "CS pull-ups 10k: an unplugged cable leaves every chip deselected. DRDY, FAULT not used\n"
        "(the firmware polls the fault register).",
    ]
    b.page("Connectors, supply")
    b.head("Connectors (pin names = system block A14)")
    spi_header(b, "J1", [f"CS{k}" for k in range(8)])
    for j, rng in (("J2", range(0, 4)), ("J3", range(4, 8))):
        pins = [f"CH{n}_{s}" for n in rng for s in ("T+", "T-")]
        b.connector(j, f"Thermocouples CH{rng[0]}-CH{rng[-1]}, 8-way", "pluggable terminal 3.81 mm, type K or copper",
                    pins, {p: p for p in pins})
    b.head("Supply")
    b.add(b.next("C"), CP, "22uF", "16 V electrolytic or 10 V X7R 1206", {"+": "+3V3", "-": "0V"})
    b.dec("+3V3", "0V", ("10uF", "100nF"))
    b.page("Channels CH0-CH7")
    for n in range(8):
        b.head(f"CH{n}: {TC_TAGS[n]}")
        u = f"U{1 + n}"
        b.add(u, MAX31856, "MAX31856MUD+", "TSSOP-14",
              {"AVDD": "+3V3", "DVDD": "+3V3", "T+": f"TP{n}", "T-": f"TM{n}", "BIAS": f"CH{n}_T-", "AGND": "0V",
               "DGND": "0V", "~CS": f"CS{n}", "SCK": "SCLK", "SDI": "MOSI", "SDO": "MISO"},
              nc=("~DRDY", "~FAULT", "DNC"))
        b.cap("100nF", "+3V3", "0V", ref=f"C{100 + 10 * n}")
        b.cap("100nF", "+3V3", "0V", ref=f"C{101 + 10 * n}")
        b.res("100R", f"CH{n}_T+", f"TP{n}", ref=f"R{100 + 10 * n}")
        b.res("100R", f"CH{n}_T-", f"TM{n}", ref=f"R{101 + 10 * n}")
        b.cap("10nF", f"TP{n}", "0V", C0G, ref=f"C{102 + 10 * n}")
        b.cap("10nF", f"TM{n}", "0V", C0G, ref=f"C{103 + 10 * n}")
        b.cap("100nF", f"TP{n}", f"TM{n}", ref=f"C{104 + 10 * n}")
        b.res("10k", f"CS{n}", "+3V3", ref=f"R{102 + 10 * n}")
    return b


# =====================================================================================
# A15 - RTD-7: 7 x MAX31865 PT100
# =====================================================================================
def a15() -> B:
    b = B("A15", "HELIOS 1 - A15 RTD-7 board (7 x MAX31865, PT100)", REV, DATE, paper="A2")
    b.blocks["A15"] = ["J1", "J2", "J3"]
    b.notes = [
        "A15 RTD-7: seven PT100 RTDs, one MAX31865 each, on SPI1 (4 MHz, mode 1), CS0..CS6 =\n"
        "CS_RTD0..6 from decoder U5 on A5. Supply +3V3 = +3V3_A (PS3).",
        "Per channel (as the Adafruit MAX31865 breakout): RREF 430R 0.1 % between BIAS/REFIN+ and\n"
        "ISENSOR/REFIN- (firmware rtd.rRef = 430), 100 nF across RTDIN+/RTDIN-, VDD through a\n"
        "ferrite bead with 100 nF.",
        "Terminals per channel: F+ = FORCE+, S+ = RTDIN+, S- = RTDIN-, F- = FORCE-.\n"
        "4-wire (CH1, CH3, CH4, CH5): JP-W open, JP-F 1-2 (FORCE2 to 0V).\n"
        "3-wire (CH0, CH2, CH6 = TT-02, TT-08, TT-17): JP-W closed (RTDIN+ = FORCE+), JP-F 2-3\n"
        "(FORCE2 = FORCE+); the single RTD lead on F+, the two others on S- and F-; S+ stays empty.\n"
        "The firmware must agree: rtdThreeWire = 0x45 (bits 0, 2, 6). Change both or neither.",
        "CS pull-ups 10k: an unplugged cable leaves every chip deselected. DRDY not used (polled).",
    ]
    b.page("Connectors, supply")
    b.head("Connectors (pin names = system block A15)")
    spi_header(b, "J1", [f"CS{k}" for k in range(7)])
    for j, rng in (("J2", range(0, 4)), ("J3", range(4, 7))):
        pins = [f"CH{n}_{s}" for n in rng for s in ("F+", "S+", "S-", "F-")]
        b.connector(j, f"RTDs CH{rng[0]}-CH{rng[-1]}, {len(pins)}-way", "pluggable terminal 3.81 mm",
                    pins, {p: p for p in pins})
    b.head("Supply")
    b.add(b.next("C"), CP, "22uF", "16 V electrolytic or 10 V X7R 1206", {"+": "+3V3", "-": "0V"})
    b.dec("+3V3", "0V", ("10uF", "100nF"))
    b.page("Channels CH0-CH6")
    for n in range(7):
        three = n in RTD_3W
        b.head(f"CH{n}: {RTD_TAGS[n]} ({'3-wire' if three else '4-wire'})")
        u = f"U{1 + n}"
        b.add(u, MAX31865, "MAX31865AAP+", "SSOP-20",
              {"VDD": f"AV{n}", "DVDD": "+3V3", "BIAS": f"RB{n}", "REFIN+": f"RB{n}", "REFIN-": f"RS{n}",
               "ISENSOR": f"RS{n}", "FORCE+": f"CH{n}_F+", "FORCE2": f"F2_{n}", "RTDIN+": f"CH{n}_S+",
               "RTDIN-": f"CH{n}_S-", "FORCE-": f"CH{n}_F-", "~CS": f"CS{n}", "SCLK": "SCLK", "SDI": "MOSI",
               "SDO": "MISO", "GND": "0V", "GND_19": "0V", "DGND": "0V"},
              nc=("~DRDY", "NC"))
        b.add(f"FB{1 + n}", FB, "600R @ 100 MHz", "0603, 200 mA", {"1": "+3V3", "2": f"AV{n}"})
        b.cap("100nF", f"AV{n}", "0V", ref=f"C{100 + 10 * n}")
        b.cap("100nF", "+3V3", "0V", ref=f"C{101 + 10 * n}")
        b.res("430R", f"RB{n}", f"RS{n}", "0.1 %, 10 ppm/K, 0.125 W, 0805 thin film (RREF)", ref=f"R{100 + 10 * n}")
        b.cap("100nF", f"CH{n}_S+", f"CH{n}_S-", ref=f"C{102 + 10 * n}")
        b.add(f"JP{10 + n}", JP2, "Solder jumper, " + ("CLOSED" if three else "OPEN"),
              "JP-W: RTDIN+ to FORCE+ (closed = 3-wire)", {"1": f"CH{n}_S+", "2": f"CH{n}_F+"})
        b.add(f"JP{20 + n}", JP3, "Solder jumper 3-pad, " + ("2-3" if three else "1-2"),
              "JP-F: FORCE2 to 0V (1-2, 2/4-wire) or to FORCE+ (2-3, 3-wire)",
              {"1": "0V", "2": f"F2_{n}", "3": f"CH{n}_F+"})
        b.res("10k", f"CS{n}", "+3V3", ref=f"R{101 + 10 * n}")
    return b


# =====================================================================================
# A19 - ADS1220 load-cell board (x3: LT-06, LT-09, WT-34)
# =====================================================================================
def a19() -> B:
    b = B("A19", "HELIOS 1 - A19 load-cell board (ADS1220), x3", REV, DATE, paper="A3")
    b.blocks = {k: ["J1", "J2"] for k in ("A19-1", "A19-2", "A19-3")}
    b.notes = [
        "A19 board, three fitted the same: A19-1 LT-06 (CS_LC1), A19-2 LT-09 (CS_LC2),\n"
        "A19-3 WT-34 (CS_LC3). One 4-wire strain-gauge bridge each, on SPI1 (4 MHz, mode 1).",
        "Ratiometric (TI ADS1220 sec. 9.2.3): bridge excitation EXC+ = AVDD, EXC- = AVSS = 0V,\n"
        "ADC reference = AVDD - AVSS (firmware reg2 0xD0), so supply drift cancels. Nothing may sit\n"
        "between AVDD and EXC+: the PTC F1 and ferrite FB1 protect the whole board in front of it.",
        "Signal: terminal AIN1 (bridge +) -> 1k -> chip AIN0, terminal AIN2 (bridge -) -> 1k -> chip\n"
        "AIN1: firmware MUX = AIN0-AIN1 (reg0 0x0E, gain 128, 20 SPS, 50/60 Hz rejection).\n"
        "Filter: 100 nF C0G across, 10 nF C0G each to 0V (common mode); RC differential ~800 Hz.\n"
        "Bridge output limit: +-(5 V - 0.4 V)/128 = +-36 mV (a 2 mV/V cell gives 10 mV).",
        "DVDD 3.3 V from U2 (the digital I/O follows DVDD: Teensy is not 5 V tolerant).\n"
        "Unused AIN2, AIN3/REFN1, REFP0, REFN0 left open, CLK to DGND, DRDY open (datasheet 9.1.5).\n"
        "DOUT through 33R onto the shared MISO line (Hi-Z while CS is high).",
    ]
    b.page("A19 schematic")
    b.head("Connectors (pin names = system block A19)")
    b.connector("J1", "SPI1 + supply, 6-way", "2.54 mm locking header", ["SCLK", "DIN", "DOUT/DRDY", "CS", "+5V", "0V"],
                {"SCLK": "SCLK", "DIN": "MOSI", "DOUT/DRDY": "MISO", "CS": "CS", "+5V": "+5V", "0V": "0V"})
    b.connector("J2", "Load cell, 4-way", "pluggable terminal 3.81 mm (shielded cable, shield to 0V here)",
                ["EXC+", "AIN1", "AIN2", "EXC-"], {"EXC+": "AVDD", "AIN1": "SIGP", "AIN2": "SIGN", "EXC-": "0V"})
    b.head("Supplies")
    b.add("F1", PTC, "PTC 100 mA", "hold 100 mA, trip 300 mA, 16 V, 1206", {"1": "+5V", "2": "+5VF"})
    b.add("FB1", FB, "600R @ 100 MHz", "0603, 500 mA, DCR <= 0.3R", {"1": "+5VF", "2": "AVDD"})
    b.dec("AVDD", "0V", ("10uF", "100nF"))
    b.add("U2", LP2985_33, "LP2985-33DBVR", "150 mA LDO, SOT-23-5",
          {"VIN": "+5VF", "ON": "+5VF", "GND": "0V", "VOUT": "DVDD", "BP": "BP"})
    b.cap("1uF", "+5VF", "0V", C1U)
    b.cap("10nF", "BP", "0V", C0G)
    b.cap("2.2uF", "DVDD", "0V", C1U)
    b.head("ADC U1")
    b.add("U1", ADS1220, "ADS1220IPWR", "TSSOP-16",
          {"AVDD": "AVDD", "DVDD": "DVDD", "AIN0/REFP1": "AINP", "AIN1": "AINN", "AVSS": "0V", "DGND": "0V",
           "~CS": "CS", "SCLK": "SCLK", "DIN": "MOSI", "DOUT/~DRDY": "DOUT_U1", "CLK": "0V"},
          nc=("AIN2", "AIN3/REFN1", "REFP0", "REFN0", "~DRDY"))
    b.cap("100nF", "AVDD", "0V")
    b.cap("100nF", "DVDD", "0V")
    b.res("33R", "DOUT_U1", "MISO")
    b.res("10k", "CS", "DVDD")
    b.head("Bridge input filter")
    b.res("1.00k", "SIGP", "AINP", "0.1 %, 25 ppm/K, 0805")
    b.res("1.00k", "SIGN", "AINN", "0.1 %, 25 ppm/K, 0805")
    b.cap("100nF", "AINP", "AINN", "50 V C0G/NP0 5 %, 1206")
    b.cap("10nF", "AINP", "0V", C0G)
    b.cap("10nF", "AINN", "0V", C0G)
    return b


# =====================================================================================
# PS3 - +3V3_A for the MAX31856 / MAX31865 boards and the clock Y1
# =====================================================================================
def ps3() -> B:
    b = B("PS3", "HELIOS 1 - PS3 +3V3_A regulator", REV, DATE, paper="A4")
    b.blocks["PS3"] = ["J1"]
    b.notes = [
        "PS3: +5V_A -> +3V3_A for A14 (8 x MAX31856), A15 (7 x MAX31865, RTD bias ~6 mA each)\n"
        "and Y1. Load ~90 mA: AP2112K-3.3 (600 mA) dissipates 0.15 W. Output to each load in its\n"
        "own wire pair.",
    ]
    b.page("PS3 schematic")
    b.connector("J1", "4-way", "2.54 mm locking header", ["IN+", "IN-", "OUT+", "OUT-"],
                {"IN+": "+5V_A", "IN-": "0V", "OUT+": "+3V3_A", "OUT-": "0V"})
    b.dec("+5V_A", "0V", ("10uF", "100nF"))
    b.add("U1", AP2112, "AP2112K-3.3TRG1", "600 mA LDO, SOT-23-5", {"VIN": "+5V_A", "EN": "+5V_A", "GND": "0V",
                                                                    "VOUT": "+3V3_A"}, nc=("NC",))
    b.dec("+3V3_A", "0V", ("10uF", "100nF"))
    b.add("TP1", TP, "Test point", "+3V3_A", {"TP": "+3V3_A"})
    return b


BOARDS = {"A5": a5, "A20": a20, "A21": a21, "A11": lambda: afe3w("A11"), "A12": lambda: afe3w("A12"),
          "A13": lambda: afe3w("A13"), "A17": lambda: afe3w("A17"), "A16": a16, "ET-36": et36, "A18": a18,
          "A14": a14, "A15": a15, "A19": a19, "U7": u7, "Y1": y1, "PS3": ps3}


# =====================================================================================
# checks against the system schematic
# =====================================================================================
def norm(name: str) -> str:
    return name.replace(" ", "_")


def system_blocks():
    root = ET.parse(SYSTEM_NETLIST).getroot()
    comp = {c.get("ref"): c.find("libsource").get("part") for c in root.find("components")}
    libpins = {}
    for lp in root.find("libparts"):
        pins = lp.find("pins")
        if pins is not None:
            libpins[lp.get("part")] = [p.get("name") for p in pins]
    nets = {}
    for n in root.find("nets"):
        for nd in n.findall("node"):
            fn = nd.get("pinfunction") or nd.get("pin")
            if fn.endswith("_" + nd.get("pin")):
                fn = fn[: -len(nd.get("pin")) - 1]
            nets[(nd.get("ref"), fn)] = n.get("name")
    return comp, libpins, nets


def check_blocks(board: B) -> list[str]:
    errs = []
    comp, libpins, sysnets = system_blocks()
    for blk, refs in board.blocks.items():
        if blk not in comp:
            errs.append(f"{board.name}: block {blk} is not in the system schematic")
            continue
        want = {norm(n) for n in libpins[comp[blk]]}
        have, conns = set(), set()
        for r in refs:
            p = board.part(r)
            names = {norm(x.name) for x in p.sym.pins}
            have |= names
            if p.sym.kind == "conn":
                conns |= names
        for n in sorted(want - have):
            errs.append(f"{board.name}: block {blk} pin {n} is on no board connector")
        for n in sorted(conns - want):
            errs.append(f"{board.name}: connector pin {n} is not a pin of block {blk}")
    jacks: set[str] = set()
    # net_match: system block -> board part with the same pin names, or {block pin: (ref, part pin[, how])};
    # how = "internal": unconnected in the system because the circuit is on this board;
    #       "jack": the pin leaves through a module's own jack (must be NC on this PCB).
    # Every pin of the block must be mapped; a mapped pin must be on the system net, and a pin
    # that is unconnected in the system must be not connected on the board.
    for blk, m in board.net_match.items():
        if blk not in comp:
            errs.append(f"{board.name}: block {blk} is not in the system schematic")
            continue
        bpins = [norm(n) for n in libpins[comp[blk]]]
        if isinstance(m, str):
            m = {n: (m, n) for n in bpins}
        m = {norm(k): v for k, v in m.items()}
        for n in bpins:
            if n not in m:
                errs.append(f"{board.name}: block {blk} pin {n} is not mapped to a board pin")
        jack = set()
        for n, v in m.items():
            ref, pname, how = (*v, "")[:3]
            if n not in bpins:
                errs.append(f"{board.name}: block {blk} has no pin {n}")
                continue
            p = board.part(ref)
            pins = [x for x in p.sym.pins if norm(x.name) == norm(pname)]
            if not pins:
                errs.append(f"{board.name}: {ref} has no pin {pname}")
                continue
            have = {p.nets.get(x.num) for x in pins}
            sysnet = sysnets.get((blk, n))
            if how == "jack":  # leaves through a module's own jack: no net on this PCB
                if have != {None}:
                    errs.append(f"{board.name}: {blk}.{n} = {ref}.{pname} is a jack contact, must be NC here")
                if sysnet:
                    jack.add(sysnet.split("/")[-1])
                continue
            if sysnet is None or sysnet.startswith("unconnected-"):
                if have != {None} and how != "internal":
                    errs.append(f"{board.name}: {blk}.{n} is unconnected in the system, {ref}.{pname} is on {have}")
                continue
            want = sysnet.split("/")[-1]
            if have != {want}:
                errs.append(f"{board.name}: {blk}.{n} = {ref}.{pname} on {sorted(map(str, have))}, system net is {want}")
    # a carrier (several blocks on one board): every system net that joins one of its blocks to a
    # block elsewhere must reach a connector (or a module with its own jack, board.edge)
        jacks |= jack
    if len(board.net_match) > 1:
        here = set(board.net_match)
        bynet: dict[str, set] = {}
        for (ref, _), net in sysnets.items():
            bynet.setdefault(net, set()).add(ref)
        onconn = set(jacks)
        for p in board.parts:
            if p.sym.kind == "conn":
                onconn |= set(p.nets.values())
        for net, refs in sorted(bynet.items()):
            if net.startswith("unconnected-") or not (refs & here) or not (refs - here):
                continue
            if net.split("/")[-1] not in onconn:
                errs.append(f"{board.name}: system net {net} leaves the board ({sorted(refs - here)[:3]}) "
                            "but is on no connector")
    return errs


GENERATED = (".kicad_sch", ".kicad_pro", ".csv")  # what board.write() makes; --check compares these


def write_all(out: Path, names: list[str], pdf: bool = False) -> list[str]:
    errs = []
    for name in names:
        board = BOARDS[name]()
        errs += board.lint()
        errs += check_blocks(board)
        d = out / name
        if d.exists():
            for f in d.iterdir():
                if f.suffix in GENERATED:
                    f.unlink()
        board.write(d)
        if shutil.which("kicad-cli"):
            errs += check(board, d)
        elif not getattr(write_all, "warned", False):
            write_all.warned = True
            print("note: kicad-cli not found: drawn-netlist and ERC checks skipped (run them where KiCad 10 is installed)")
        if pdf:
            subprocess.run(["kicad-cli", "sch", "export", "pdf", "-o", str(d / f"{name}.pdf"), str(d / f"{name}.kicad_sch")],
                           check=True, capture_output=True)
        print(f"{name}: {len(board.parts)} parts, {len(board.nets())} nets, {len(board.pages)} pages")
    return errs


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="check only; compare with the committed files")
    ap.add_argument("--pdf", action="store_true", help="also export a PDF per board")
    ap.add_argument("boards", nargs="*", help="boards to write (default: all)")
    a = ap.parse_args()
    names = a.boards or list(BOARDS)
    if a.check:
        with tempfile.TemporaryDirectory() as tmp:
            errs = write_all(Path(tmp), names)
            for name in names:
                for f in sorted((Path(tmp) / name).iterdir()):
                    if f.suffix not in GENERATED:
                        continue  # KiCad's own by-products (.kicad_prl, reports): not ours to compare
                    committed = OUT / name / f.name
                    if not committed.exists():
                        errs.append(f"{name}: {f.name} is not committed (run tools/boards/boards.py)")
                    elif committed.read_text() != f.read_text():
                        diff = list(difflib.unified_diff(committed.read_text().splitlines(), f.read_text().splitlines(),
                                                         lineterm="", n=0))[:6]
                        errs.append(f"{name}: {f.name} differs from what boards.py writes: {diff}")
    else:
        errs = write_all(OUT, names, a.pdf)
    for e in errs:
        print("ERROR:", e)
    print("boards:", "OK" if not errs else f"{len(errs)} error(s)")
    return 1 if errs else 0


if __name__ == "__main__":
    sys.exit(main())
