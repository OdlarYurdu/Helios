#!/usr/bin/env python3
"""Figure 1 of HEL1-ELEC-002 Rev C (C.1, C.2): the watchdog path (sheet PCU).

Writes docs/electronics/fig_watchdog_EN.svg and fig_watchdog_AZ.svg.
Red = the path that turns the outputs off without software.
"""
import pathlib
import sys

OUT = pathlib.Path(__file__).resolve().parents[2] / "docs" / "electronics"

TEXT = {
    "EN": {
        "loop": "1 kHz loop",
        "a20": ["A20", "74HCT541 enable", "16 outputs OFF"],
        "a21": ["A21 IN10", "WDT_OK", "firmware reads it"],
        "s2": ["S2 WDT RESET", "push-button (PCU box)"],
        "rc": "RC 100 kΩ / 1 µF",
        "legend": "Red: turns every output off without software",
    },
    "AZ": {
        "loop": "1 kHz dövrü",
        "a20": ["A20", "74HCT541 enable", "16 çıxış SÖNÜR"],
        "a21": ["A21 IN10", "WDT_OK", "firmware oxuyur"],
        "s2": ["S2 WDT RESET", "düymə (PCU qutusu)"],
        "rc": "RC 100 kΩ / 1 µF",
        "legend": "Qırmızı: proqram olmadan bütün çıxışları söndürən yol",
    },
}

RED = "#c62828"
INK = "#1f2933"
BOX = "#eef2f7"


def box(x, y, w, h, lines, bold_first=True, fill=BOX, stroke=INK):
    out = [f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="6" fill="{fill}" stroke="{stroke}" stroke-width="1.6"/>']
    n = len(lines)
    for i, t in enumerate(lines):
        ty = y + h / 2 + (i - (n - 1) / 2) * 17 + 5
        weight = "700" if (i == 0 and bold_first) else "400"
        out.append(f'<text x="{x + w / 2}" y="{ty}" text-anchor="middle" font-weight="{weight}">{t}</text>')
    return "\n".join(out)


def line(points, color=INK, width=1.6, arrow=True, dash=False):
    d = " ".join(f"{x},{y}" for x, y in points)
    marker = f' marker-end="url(#{"ar" if color == RED else "ak"})"' if arrow else ""
    dash_attr = ' stroke-dasharray="5 4"' if dash else ""
    return f'<polyline points="{d}" fill="none" stroke="{color}" stroke-width="{width}"{marker}{dash_attr}/>'


def label(x, y, t, color=INK, anchor="start", size=13):
    return f'<text x="{x}" y="{y}" fill="{color}" text-anchor="{anchor}" font-size="{size}">{t}</text>'


def figure(lang):
    T = TEXT[lang]
    s = []
    s.append('<svg xmlns="http://www.w3.org/2000/svg" width="1000" height="440" viewBox="0 0 1000 440" '
             'font-family="Calibri, Carlito, Arial, sans-serif" font-size="14" fill="#1f2933">')
    s.append('<defs>'
             f'<marker id="ak" markerWidth="10" markerHeight="8" refX="9" refY="4" orient="auto"><path d="M0,0 L10,4 L0,8 z" fill="{INK}"/></marker>'
             f'<marker id="ar" markerWidth="10" markerHeight="8" refX="9" refY="4" orient="auto"><path d="M0,0 L10,4 L0,8 z" fill="{RED}"/></marker>'
             '</defs>')
    s.append('<rect width="1000" height="440" fill="white"/>')
    s.append(box(20, 130, 150, 150, ["Teensy 4.1", "pin 5 WDT_KICK", "pin 6 DO_EN", T["loop"]]))
    s.append(box(250, 110, 170, 110, ["U3 TPS3431", "CWD 100 pF C0G", "57–69 ms", "SET1 = DO_EN"]))
    s.append(box(510, 110, 180, 110, ["U9 74LVC1G74", "latch, D/CLK = 0 V", "/CLR = WDO", "/PRE = RC + S2"]))
    s.append(box(510, 300, 180, 80, ["74LVC1G08", "DO_EN AND Q"]))
    s.append(box(800, 295, 180, 90, T["a20"], fill="#fdecea", stroke=RED))
    s.append(box(800, 115, 180, 100, T["a21"]))
    s.append(box(250, 10, 170, 60, T["s2"]))
    # WDT_KICK
    s.append(line([(170, 165), (250, 165)]))
    s.append(label(176, 158, "WDT_KICK", size=12))
    # DO_EN -> U3 SET1 and -> AND
    s.append(line([(170, 245), (215, 245), (215, 200), (250, 200)]))
    s.append(line([(215, 245), (215, 325), (510, 325)]))
    s.append(label(222, 318, "DO_EN", size=12))
    # WDO (red)
    s.append(line([(420, 165), (510, 165)], color=RED, width=2.6))
    s.append(label(436, 158, "WDO", color=RED, size=12))
    # Q -> AND (red)
    s.append(line([(600, 220), (600, 300)], color=RED, width=2.6))
    s.append(label(608, 265, "Q", color=RED, size=13))
    # Q -> A21
    s.append(line([(690, 165), (800, 165)]))
    s.append(label(700, 158, "Q = WDT_OK", size=12))
    # AND -> A20 (red)
    s.append(line([(690, 340), (800, 340)], color=RED, width=2.6))
    s.append(label(700, 332, "DO_EN_HW", color=RED, size=12))
    # S2 -> /PRE (top of U9)
    s.append(line([(420, 40), (560, 40), (560, 110)]))
    s.append(label(566, 95, "/PRE", size=12))
    s.append(label(430, 32, T["rc"], size=11))
    # legend
    s.append(f'<line x1="20" y1="425" x2="60" y2="425" stroke="{RED}" stroke-width="2.6"/>')
    s.append(label(68, 430, T["legend"], size=12))
    s.append("</svg>")
    return "\n".join(s)


if __name__ == "__main__":
    for lang in (sys.argv[1:] or ["EN", "AZ"]):
        (OUT / f"fig_watchdog_{lang}.svg").write_text(figure(lang), encoding="utf-8")
        print("wrote", OUT / f"fig_watchdog_{lang}.svg")
