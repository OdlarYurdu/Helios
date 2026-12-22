#!/usr/bin/env python3
"""time_lint: the firmware and core code against the two kinds of bug the
full-checks kept finding, so a new one fails CI instead of waiting for review.

  python3 tools/ci/time_lint.py              # check firmware/ and common/
  python3 tools/ci/time_lint.py --list       # also list every time expression seen
  python3 tools/ci/time_lint.py --selftest   # plant known bugs, all must be found

millis() wraps after 49.7 days, micros() after 71.6 minutes. A time stamp is
only safe in a difference: `now - last >= period` is right across a wrap,
`now >= last + period` and `now > deadline` are wrong for one period at the
wrap. Rules (a time stamp is a name like now*, last*, *Since*, deadline* with a
unit Ms/Us, `since`, `now`, millis() or micros()):

  T1  a time stamp compared with <, >, <=, >= outside a difference
  T2  a difference of a ms stamp and a µs stamp
  T3  a time difference turned into a signed integer (cast or declaration):
      right only where a negative age is meant; say so with time-ok:
  T4  a time stamp in an 8- or 16-bit variable (wraps after 65 s / 65 ms)
  T5  a time stamp compared == / != with 0 (0 is a real time after a wrap:
      keep a flag for "never")
  I1  a variable written on an interrupt path that loop() can read at the
      same time: a global must be std::atomic / volatile or only read with
      interrupts off; a member of a class whose methods the interrupt calls
      must be std::atomic or say why not with isr-ok: on its declaration
  I2  noInterrupts() with no interrupts() after it in the same function

Interrupt paths: functions given to attachInterrupt() and DMA callbacks
(a parameter of type EventResponderRef) in firmware/src, followed into the
driver methods they call (and the methods those call, same class).

A finding that is right on purpose carries `time-ok: why` (same line or the
line above) or, for I1, `isr-ok: why` on the member's declaration. Every
such note is counted in the summary.

Limits (a check, not a proof): writes through a reference or pointer
(`Frame& f = ring_[i]; f.x = 1`) and calls through function pointers are not
followed; the time-shift tests (tests/plant/time_shift.h) cover behaviour.
"""
from __future__ import annotations

import argparse
import re
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCAN = ["firmware/drivers", "firmware/src", "common/src", "common/include/helios"]

TS_WORD = re.compile(r"(?:^|[a-z0-9_])(?:now|last|since|deadline|until|stamp)|(?:Last|Since|Deadline|Until|Stamp|Now)")
TS_UNIT = re.compile(r"(?:Ms|Us|_ms|_us)_?$")
# A float of an unsigned difference is never negative: right across a wrap.
SIGNED = {"int8_t", "int16_t", "int32_t", "int64_t", "int", "long", "short", "intptr_t", "ptrdiff_t"}
NARROW = {"uint8_t", "int8_t", "uint16_t", "int16_t", "short", "char"}
TEMPLATEY = {"static_cast", "reinterpret_cast", "const_cast", "dynamic_cast", "atomic", "array", "numeric_limits",
             "vector", "function", "unique_ptr", "template", "initializer_list", "pair", "optional", "span",
             "enable_if", "is_same", "TeensyCan", "IntervalTimer", "onPulse"}
CASTS = {"static_cast", "reinterpret_cast", "const_cast"}
BOUNDARY = {"&&", "||", "?", ":", ",", ";", "{", "}", "=", "+=", "-=", "*=", "/=", "|=", "&=", "^=", "<<=", ">>=",
            "return", "if", "while", "for", "switch", "case", "<<", ">>"}
REL = {"<", ">", "<=", ">="}
OPS = sorted(["<<=", ">>=", "->", "::", "<=", ">=", "==", "!=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "|=",
              "&=", "^=", "<<", ">>"], key=len, reverse=True)
TOKEN = re.compile(r"[A-Za-z_]\w*|0[xX][0-9A-Fa-f]+[uUlL]*|\d+\.?\d*(?:[eE][-+]?\d+)?[uUlLfF]*|" +
                   "|".join(re.escape(o) for o in OPS) + r"|\S")
SUPPRESS = re.compile(r"(time-ok|isr-ok):\s*\S")


@dataclass
class Finding:
    path: str
    line: int
    rule: str
    text: str

    def __str__(self) -> str:
        return f"{self.path}:{self.line}: {self.rule} {self.text}"


# ------------------------------------------------------------------ lexing --

def strip(src: str) -> str:
    """Comments and string/char literals to spaces; line breaks kept."""
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(ch if ch == "\n" else " " for ch in src[i:j]))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and src[j] != c:
                j += 2 if src[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(c + " " * (j - i - 2) + c if j - i >= 2 else " " * (j - i))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


@dataclass
class Tok:
    s: str
    line: int


def tokens(code: str) -> list[Tok]:
    out, line = [], 1
    for m in re.finditer(TOKEN.pattern + r"|\n", code):
        t = m.group(0)
        if t == "\n":
            line += 1
        elif not t.isspace():
            out.append(Tok(t, line))
    return out


def drop_templates(toks: list[Tok]) -> tuple[list[Tok], dict[int, str]]:
    """Removes template argument lists (so their < > are not comparisons).
    Returns the remaining tokens and, for a cast, the cast type keyed by the
    index (in the result) of the token after it."""
    out: list[Tok] = []
    casts: dict[int, str] = {}
    i = 0
    while i < len(toks):
        t = toks[i]
        prev = toks[i - 1].s if i else ""
        if t.s == "<" and (prev in TEMPLATEY or (i >= 2 and toks[i - 2].s == "::" and prev[:1].isupper())):
            depth, j = 0, i
            while j < len(toks):
                if toks[j].s == "<":
                    depth += 1
                elif toks[j].s == ">":
                    depth -= 1
                    if depth == 0:
                        break
                elif toks[j].s == ">>":
                    depth -= 2
                    if depth <= 0:
                        break
                elif toks[j].s in (";", "{"):
                    break
                j += 1
            if prev in CASTS:
                casts[len(out)] = " ".join(x.s for x in toks[i + 1:j] if x.s != "std" and x.s != "::")
            i = j + 1
            continue
        out.append(t)
        i += 1
    return out, casts


# -------------------------------------------------------------- time stamps --

def ts_name(name: str) -> str | None:
    """'ms', 'us', '?' for a time-stamp name, None otherwise."""
    if name in ("millis",):
        return "ms"
    if name in ("micros",):
        return "us"
    if name in ("now", "since"):
        return "?"
    if TS_WORD.search(name) and TS_UNIT.search(name):
        return "us" if re.search(r"(Us|_us)_?$", name) else "ms"
    return None


@dataclass
class Occ:
    start: int  # first token of the operand (chain start)
    end: int    # one past the last token
    unit: str
    name: str


def match_close(toks: list[Tok], i: int) -> int:
    """Index of the bracket closing toks[i] ((, [)."""
    pair = {"(": ")", "[": "]"}[toks[i].s]
    depth = 0
    for j in range(i, len(toks)):
        if toks[j].s == toks[i].s:
            depth += 1
        elif toks[j].s == pair:
            depth -= 1
            if depth == 0:
                return j
    return len(toks) - 1


def occurrences(toks: list[Tok], lo: int, hi: int) -> list[Occ]:
    """Time-stamp operands in toks[lo:hi]."""
    out, i = [], lo
    while i < hi:
        t = toks[i]
        if not re.match(r"[A-Za-z_]", t.s):
            i += 1
            continue
        # The whole chain a.b->c[..].load()
        start, j, last = i, i, t.s
        while True:
            if j + 1 < hi and toks[j + 1].s in (".", "->") and j + 2 < hi and re.match(r"[A-Za-z_]", toks[j + 2].s):
                if toks[j + 2].s == "load" and j + 3 < hi and toks[j + 3].s == "(":
                    j = match_close(toks, j + 3)
                    continue
                j += 2
                last = toks[j].s
                continue
            if j + 1 < hi and toks[j + 1].s == "[":
                j = match_close(toks, j + 1)
                continue
            break
        end = j + 1
        unit = ts_name(last)
        if last in ("millis", "micros"):
            if end < hi and toks[end].s == "(":
                end = match_close(toks, end) + 1
            else:
                unit = None
        elif end < hi and toks[end].s == "(":
            unit = None  # a call: its result is not known to be a stamp
        if unit:
            out.append(Occ(start, end, unit, last))
        i = max(end, i + 1)
    return out


def in_difference(toks: list[Tok], o: Occ, occs: list[Occ]) -> bool:
    """o is the minuend or the subtrahend of `stamp - stamp` (or `stamp - x`)."""
    if o.end < len(toks) and toks[o.end].s == "-":
        return True
    if o.start > 0 and toks[o.start - 1].s == "-":
        return any(p.end == o.start - 1 for p in occs)
    return False


# -------------------------------------------------------------- time rules --

def side(toks: list[Tok], op: int, step: int) -> tuple[int, int]:
    """Token range [lo, hi) of one operand of the comparison at op."""
    depth, j = 0, op + step
    while 0 <= j < len(toks):
        s = toks[j].s
        if s in ("(", "["):
            if step < 0 and depth == 0:
                break
            depth += 1 if step > 0 else -1
        elif s in (")", "]"):
            if step > 0 and depth == 0:
                break
            depth += -1 if step > 0 else 1
        elif depth == 0 and (s in BOUNDARY or s in REL or s in ("==", "!=")):
            break
        j += step
    return (j + 1, op) if step < 0 else (op + 1, j)


def time_rules(path: str, toks: list[Tok], casts: dict[int, str]) -> tuple[list[Finding], list[str]]:
    found: list[Finding] = []
    seen: list[str] = []
    occs = occurrences(toks, 0, len(toks))
    by_start = {o.start: o for o in occs}

    # T1 / T5: comparisons
    for i, t in enumerate(toks):
        if t.s in REL or t.s in ("==", "!="):
            l_lo, l_hi = side(toks, i, -1)
            r_lo, r_hi = side(toks, i, +1)
            sides = [(l_lo, l_hi), (r_lo, r_hi)]
            stamps = [o for lo, hi in sides for o in occs if lo <= o.start and o.end <= hi]
            if not stamps:
                continue
            expr = " ".join(x.s for x in toks[l_lo:r_hi])
            seen.append(f"{path}:{t.line}: {expr}")
            if t.s in REL:
                for o in stamps:
                    if not in_difference(toks, o, occs):
                        found.append(Finding(path, t.line, "T1", f"`{o.name}` compared outside a difference: {expr}"))
                        break
            else:
                other = [toks[k].s for lo, hi in sides for k in range(lo, hi)]
                bare = [o for o in stamps if not in_difference(toks, o, occs)]
                if bare and any(x in ("0", "0u", "0U", "0ul", "0UL") for x in other) and len(other) <= 6:
                    found.append(Finding(path, t.line, "T5", f"`{bare[0].name}` compared with 0 (0 is a real time "
                                                              f"after a wrap: keep a flag): {expr}"))

    # T2: unit mix
    for o in occs:
        if o.end < len(toks) and toks[o.end].s == "-" and o.end + 1 in by_start:
            p = by_start[o.end + 1]
            if {o.unit, p.unit} == {"ms", "us"}:
                found.append(Finding(path, toks[o.start].line, "T2", f"`{o.name} - {p.name}` mixes ms and µs"))

    # T3: signed or floating difference
    def has_diff(lo: int, hi: int) -> bool:
        return any(lo <= o.start and o.end <= hi and in_difference(toks, o, occs) for o in occs)

    for k, ty in casts.items():
        if k < len(toks) and toks[k].s == "(" and ty.split()[-1] in SIGNED:
            close = match_close(toks, k)
            if has_diff(k + 1, close):
                found.append(Finding(path, toks[k].line, "T3", f"time difference cast to {ty}"))
    for i in range(len(toks) - 3):
        if toks[i].s in SIGNED and re.match(r"[A-Za-z_]", toks[i + 1].s) and toks[i + 2].s in ("=", "{"):
            if i > 0 and toks[i - 1].s in ("unsigned",):
                continue
            j = i + 3
            while j < len(toks) and toks[j].s not in (";", ","):
                j = match_close(toks, j) + 1 if toks[j].s in ("(", "[") else j + 1
            if has_diff(i + 3, j):
                found.append(Finding(path, toks[i].line, "T3", f"time difference stored in {toks[i].s} {toks[i + 1].s}"))

    # T4: narrow stamps
    for i in range(len(toks) - 1):
        if toks[i].s in NARROW and re.match(r"[A-Za-z_]", toks[i + 1].s):
            unit = ts_name(toks[i + 1].s)
            if unit and toks[i + 1].s not in ("now", "since"):
                found.append(Finding(path, toks[i].line, "T4", f"time stamp `{toks[i + 1].s}` in a {toks[i].s}"))
            elif i + 2 < len(toks) and toks[i + 2].s == "=":
                j = i + 3
                while j < len(toks) and toks[j].s not in (";", ","):
                    j += 1
                # Only a stamp at the top of the initializer: one passed to a
                # call (`uint16_t in = read(nowMs)`) is not stored.
                depth, top = 0, set()
                for k in range(i + 3, j):
                    depth += toks[k].s in ("(", "[")
                    depth -= toks[k].s in (")", "]")
                    if depth == 0:
                        top.add(k)
                stamp = [o for o in occs if i + 3 <= o.start and o.end <= j and o.start in top]
                if stamp and not has_diff(i + 3, j):
                    found.append(Finding(path, toks[i].line, "T4", f"time stamp `{stamp[0].name}` stored in a {toks[i].s}"))
    return found, seen


# ----------------------------------------------------------------- I1 rule --

def body(code: str, open_brace: int) -> tuple[int, int]:
    depth = 0
    for j in range(open_brace, len(code)):
        if code[j] == "{":
            depth += 1
        elif code[j] == "}":
            depth -= 1
            if depth == 0:
                return open_brace, j + 1
    return open_brace, len(code)


def functions(code: str, name: str) -> list[tuple[int, int]]:
    """Body spans of the definitions of free function `name` (or Class::name)."""
    out = []
    for m in re.finditer(rf"\b{re.escape(name)}\s*\(([^;{{}}]*)\)\s*(?:const\s*)?(?:override\s*)?\{{", code):
        before = code[max(0, m.start() - 2):m.start()]
        if before.endswith(".") or before.endswith("->"):
            continue
        out.append(body(code, m.end() - 1))
    return out


def line_of(code: str, pos: int) -> int:
    return code.count("\n", 0, pos) + 1


WRITE_AFTER = {"=", "+=", "-=", "*=", "/=", "|=", "&=", "^=", "<<=", ">>=", "++", "--"}


ATOMIC_WRITES = {"store", "exchange", "fetch_add", "fetch_sub", "fetch_or", "fetch_and", "compare_exchange_strong",
                 "compare_exchange_weak"}


def written_members(body_code: str, members: set[str]) -> set[str]:
    """Members of the class written in a method body (by name; locals of the
    same name are counted too, which errs on the safe side)."""
    toks = [t.s for t in tokens(body_code)]
    out = set()
    for i, s in enumerate(toks):
        if s not in members:
            continue
        if i > 0 and toks[i - 1] in (".", "->") and not (i >= 2 and toks[i - 2] == "this"):
            continue
        j = i + 1
        while j < len(toks) and toks[j] == "[":
            depth = 0
            while j < len(toks):
                depth += toks[j] == "["
                depth -= toks[j] == "]"
                j += 1
                if depth == 0:
                    break
        nxt = toks[j] if j < len(toks) else ""
        prev = toks[i - 1] if i else ""
        if nxt in WRITE_AFTER or prev in ("++", "--"):
            out.add(s)
        if prev == "(" and i >= 2 and toks[i - 2] in ("memcpy", "memset", "memmove"):
            out.add(s)
        if nxt == "." and j + 1 < len(toks) and toks[j + 1] in ATOMIC_WRITES:
            out.add(s)
    for m in re.finditer(r"\b(?:std::)?mem(?:cpy|set|move)\s*\(\s*([A-Za-z_]\w*)\b", body_code):
        if m.group(1) in members:
            out.add(m.group(1))
    return out


def class_members(header_code: str, raw_header: str, cls: str) -> dict[str, tuple[str, int, str]]:
    """member -> (declaration text, line, raw line) for class cls."""
    m = re.search(rf"\b(?:class|struct)\s+{cls}\b[^;{{]*\{{", header_code)
    if not m:
        return {}
    lo, hi = body(header_code, m.end() - 1)
    out = {}
    raw_lines = raw_header.splitlines()
    # Only declarations at the class's own level (not in nested types or
    # inline method bodies).
    flat, depth = [], 0
    for ch in header_code[lo + 1:hi - 1]:
        if ch == "{":
            depth += 1
        flat.append(ch if depth == 0 or ch == "\n" else " ")
        if ch == "}":
            depth -= 1
    flat_s = "".join(flat)
    for d in re.finditer(r"^[ \t]*((?:[A-Za-z_][\w:<>, ]*?\s+)+)([A-Za-z_]\w*)\s*(?:\[[^\]]*\])?\s*(?:=[^;]*)?\s*;",
                         flat_s, re.M):
        decl = d.group(1)
        if re.search(r"\b(?:using|typedef|friend|return|enum|class|struct)\b", decl):
            continue
        ln = line_of(header_code, lo + 1 + d.start(2))
        out[d.group(2)] = (decl + d.group(2), ln, raw_lines[ln - 1] if ln - 1 < len(raw_lines) else "")
    return out


def isr_rules(files: dict[str, tuple[str, str]]) -> tuple[list[Finding], list[str]]:
    """files: rel path -> (raw, stripped)."""
    found: list[Finding] = []
    notes: list[str] = []
    src = {p: v for p, v in files.items() if p.startswith("firmware/src/")}
    drivers = {p: v for p, v in files.items() if p.startswith("firmware/drivers/")}

    def method_bodies(cls: str, meth: str) -> list[tuple[str, str]]:
        out = []
        for p, (_, code) in drivers.items():
            if p.endswith(".cpp") or p.endswith(".h"):
                for lo, hi in functions(code, f"{cls}::{meth}"):
                    out.append((p, code[lo:hi]))
                if p.endswith(".h"):  # inline in the class body
                    m = re.search(rf"\b(?:class|struct)\s+{cls}\b[^;{{]*\{{", code)
                    if m:
                        clo, chi = body(code, m.end() - 1)
                        for lo, hi in functions(code[clo:chi], meth):
                            out.append((p, code[clo:chi][lo:hi]))
        return out

    def class_header(cls: str) -> tuple[str, str, str] | None:
        for p, (raw, code) in drivers.items():
            if p.endswith(".h") and re.search(rf"\b(?:class|struct)\s+{cls}\b[^;{{]*\{{", code):
                return p, raw, code
        return None

    for p, (raw, code) in src.items():
        entries = set(re.findall(r"attachInterrupt\s*\([^;]*?,\s*([A-Za-z_]\w*)\s*(?:<[^>]*>)?\s*,", code))
        entries |= set(re.findall(r"\bvoid\s+([A-Za-z_]\w*)\s*\(\s*EventResponderRef\b", code))
        spans = [(n, s) for n in sorted(entries) for s in functions(code, n)]
        isr_ranges = [s for _, s in spans]
        crit = []  # noInterrupts() ... interrupts()
        for m in re.finditer(r"\bnoInterrupts\s*\(\s*\)", code):
            e = re.compile(r"(?<!no)\binterrupts\s*\(\s*\)").search(code, m.end())
            end = code.find("\n}", m.end())  # the function's closing brace (column 0)
            if not e or (0 <= end < e.start()):  # one in a later function does not count
                found.append(Finding(p, line_of(code, m.start()), "I2",
                                     "noInterrupts() with no interrupts() after it in the function"))
                continue
            crit.append((m.start(), e.end()))
        for name, (lo, hi) in spans:
            b = code[lo:hi]
            notes.append(f"{p}:{line_of(code, lo)}: interrupt entry {name}()")
            for g in sorted(set(re.findall(r"\b(g_\w+)\b", b))):
                decl = re.search(rf"^[^\n;(){{}}]*\b{g}\b\s*(?:\[[^\]]*\])?\s*(?:[={{(;])", code, re.M)
                dtext = decl.group(0) if decl else ""
                if "atomic" in dtext or "volatile" in dtext:
                    continue
                uses = [m.start() for m in re.finditer(rf"\b{g}\b", code)
                        if not any(a <= m.start() < z for a, z in isr_ranges) and (not decl or m.start() != decl.start() + dtext.find(g))]
                if uses and all(any(a <= u < z for a, z in crit) for u in uses):
                    continue  # loop() copies it with interrupts off
                calls = set(re.findall(rf"\b{g}\b(?:\[[^\]]*\])?\s*(?:\.|->)\s*([A-Za-z_]\w*)\s*\(", b))
                tm = re.match(r"\s*(?:static\s+)?([A-Za-z_][\w:]*)(?:<[^>]*>)?\s+" + g, dtext)
                cls = tm.group(1).split("::")[-1] if tm else None
                if not calls or not cls:
                    found.append(Finding(p, line_of(code, lo), "I1",
                                         f"{g} is used in interrupt {name}() and in loop() with interrupts on, "
                                         f"and is neither std::atomic nor volatile"))
                    continue
                hdr = class_header(cls)
                if not hdr:
                    continue  # a library class (Teensy core): not ours to check
                hpath, hraw, hcode = hdr
                members = class_members(hcode, hraw, cls)
                todo, done = list(calls), set()
                while todo:
                    meth = todo.pop()
                    if meth in done:
                        continue
                    done.add(meth)
                    for mp, mb in method_bodies(cls, meth):
                        for callee in re.findall(r"(?<![.>\w])([A-Za-z_]\w*)\s*\(", mb):
                            if method_bodies(cls, callee) and callee not in done:
                                todo.append(callee)
                        for w in sorted(written_members(mb, set(members))):
                            if w not in members:
                                continue
                            dtext2, ln, rawline = members[w]
                            if "atomic" in dtext2 or "volatile" in dtext2:
                                continue
                            if SUPPRESS.search(rawline) and "isr-ok" in rawline:
                                notes.append(f"{hpath}:{ln}: isr-ok {w}")
                                continue
                            found.append(Finding(hpath, ln, "I1",
                                                 f"{cls}::{w} is written by {cls}::{meth}() on the interrupt path "
                                                 f"({name}() in {p}) and is not std::atomic: make it atomic or say "
                                                 f"why it is safe with isr-ok:"))
    # one finding per member
    uniq, keys = [], set()
    for f in found:
        k = (f.path, f.line, f.rule)
        if k not in keys:
            keys.add(k)
            uniq.append(f)
    return uniq, notes


# ------------------------------------------------------------------ driver --

def load(root: Path) -> dict[str, tuple[str, str]]:
    files = {}
    for d in SCAN:
        for f in sorted((root / d).glob("*")):
            if f.suffix in (".h", ".cpp"):
                raw = f.read_text(encoding="utf-8", errors="replace")
                files[str(f.relative_to(root))] = (raw, strip(raw))
    return files


def suppressed(raw: str, line: int, rule: str) -> bool:
    """A note on the line itself, or on a comment-only line just above."""
    lines = raw.splitlines()
    tag = "isr-ok" if rule.startswith("I") else "time-ok"
    for ln in (line, line - 1):
        if not 1 <= ln <= len(lines):
            continue
        text = lines[ln - 1]
        if ln == line - 1 and not text.lstrip().startswith("//"):
            continue
        if tag in text and SUPPRESS.search(text):
            return True
    return False


def check(files: dict[str, tuple[str, str]]) -> tuple[list[Finding], list[str], list[str]]:
    found, seen, notes = [], [], []
    for p, (raw, code) in files.items():
        toks, casts = drop_templates(tokens(code))
        f, s = time_rules(p, toks, casts)
        seen += s
        for x in f:
            if suppressed(raw, x.line, x.rule):
                notes.append(f"{x.path}:{x.line}: time-ok {x.rule}")
            else:
                found.append(x)
    f, n = isr_rules(files)
    found += f
    notes += n
    uniq, keys = [], set()
    for x in found:
        if (x.path, x.line, x.rule) not in keys:
            keys.add((x.path, x.line, x.rule))
            uniq.append(x)
    return uniq, seen, list(dict.fromkeys(notes))


# ---------------------------------------------------------------- selftest --

PLANTED = {
    "firmware/drivers/bad.h": """
#pragma once
#include <atomic>
#include <cstdint>
class Burst {
public:
    void onEdge(uint32_t nowUs);
    void service(uint32_t nowUs);
private:
    void start();
    uint8_t current_ = 0;          // I1: written on the interrupt path
    uint8_t owned_ = 0;            // isr-ok: only while the burst owns the bus
    std::atomic<uint32_t> last_{0};
    uint16_t lastEdgeMs_ = 0;      // T4
};
""",
    "firmware/drivers/bad.cpp": """
#include "bad.h"
void Burst::onEdge(uint32_t nowUs) { last_.store(nowUs); start(); }
void Burst::start() { current_ = 1; owned_ = 2; }
void Burst::service(uint32_t nowUs) {
    uint32_t nowMs = nowUs / 1000, lastPollMs = 0, deadlineMs = 0, lastSeenUs = 0, period = 5;
    if (nowMs >= lastPollMs + period) {}              // T1
    if (nowMs > deadlineMs) {}                        // T1
    if (nowMs - lastPollMs >= period) {}              // fine
    if (nowMs - lastSeenUs > period) {}               // T2
    const int32_t ageMs = static_cast<int32_t>(nowMs - lastPollMs);   // T3
    float dt = static_cast<float>(nowMs - lastPollMs);  // fine: never negative
    const uint16_t in = readInputs(nowMs);            // fine: an argument, not stored
    const int32_t okMs = static_cast<int32_t>(nowMs - lastPollMs);  // time-ok: a negative age is fresh
    if (lastPollMs != 0) {}                           // T5
    if (millis() > lastPollMs) {}                     // T1
    (void)ageMs; (void)dt; (void)okMs; (void)in;
}
""",
    "firmware/src/glue.cpp": """
#include "bad.h"
Burst g_burst;
uint32_t g_count;
uint32_t g_copied[4];
volatile uint32_t g_flag;
void onEdgeIsr() { g_burst.onEdge(micros()); ++g_count; g_copied[0] = 1; g_flag = 1; }
void setup() { attachInterrupt(digitalPinToInterrupt(3), onEdgeIsr, RISING); }
void loop() {
    uint32_t c = g_count;                             // I1: g_count read with interrupts on
    noInterrupts();
    uint32_t k = g_copied[0];
    interrupts();
    g_burst.service(micros());
    (void)c; (void)k;
}
""",
}
EXPECT = {  # (file, rule) -> count
    ("firmware/drivers/bad.h", "I1"): 1,
    ("firmware/drivers/bad.h", "T4"): 1,
    ("firmware/drivers/bad.cpp", "T1"): 3,
    ("firmware/drivers/bad.cpp", "T2"): 1,
    ("firmware/drivers/bad.cpp", "T3"): 1,
    ("firmware/drivers/bad.cpp", "T5"): 1,
    ("firmware/src/glue.cpp", "I1"): 1,
}
# The bugs the full-checks and the time-shift tests found, planted back into
# the real code: each must be reported.
MUTATIONS = [
    ("common/src/pcu_runtime.cpp", "nowMs - lastHeartbeatMs_ <= seq_.config().heartbeatTimeoutMs",
     "nowMs <= lastHeartbeatMs_ + seq_.config().heartbeatTimeoutMs", "T1"),
    ("firmware/drivers/vesc_can.cpp", "nowMs - st_.lastStatusMs > cfg_.statusTimeoutMs",
     "nowMs > st_.lastStatusMs + cfg_.statusTimeoutMs", "T1"),
    ("common/src/sequencer.cpp", "now - p.since >= cfg_.prechargeMaxMs", "now >= p.since + cfg_.prechargeMaxMs", "T1"),
    ("firmware/drivers/io_stage.cpp", "nowMs - lastVerifyMs_ >= (soon ? cfg_.sensePeriodMs : cfg_.verifyMs)",
     "nowMs >= lastVerifyMs_ + (soon ? cfg_.sensePeriodMs : cfg_.verifyMs)", "T1"),
    ("firmware/drivers/adc_scheduler.cpp", "nowUs - lastPollUs_.load() < kPeriodUs",
     "nowUs < lastPollUs_.load() + kPeriodUs", "T1"),
    ("firmware/drivers/local_io.cpp", "nowMs - lastEdgeMs > kRestartUs / 1000u", "nowMs > lastEdgeMs + kRestartUs / 1000u",
     "T1"),
    ("firmware/drivers/watchdog.cpp", "const uint32_t gap = nowMs - lastMs_;",
     "const uint32_t gap = nowMs > lastMs_ ? nowMs - lastMs_ : 0u;", "T1"),
    ("firmware/drivers/adc_scheduler.h", "std::atomic<uint32_t> lastEdgeUs_{0};", "uint32_t lastEdgeUs_ = 0;", "I1"),
    ("firmware/drivers/ad7606.h", "std::atomic<bool> busy_{false};", "bool busy_ = false;", "I1"),
    ("firmware/src/actuators_teensy.cpp", "    noInterrupts();\n", "    // noInterrupts();\n", "I1"),
    ("firmware/src/actuators_teensy.cpp", "    interrupts();\n", "    // interrupts();\n", "I2"),
]


def selftest() -> int:
    errors = []
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for d in SCAN:
            (root / d).mkdir(parents=True, exist_ok=True)
        for rel, text in PLANTED.items():
            (root / rel).write_text(text)
        found, _, notes = check(load(root))
        got: dict[tuple[str, str], int] = {}
        for f in found:
            got[(f.path, f.rule)] = got.get((f.path, f.rule), 0) + 1
        for k, n in EXPECT.items():
            if got.get(k, 0) != n:
                errors.append(f"planted {k}: expected {n}, found {got.get(k, 0)}")
        for k, n in got.items():
            if k not in EXPECT:
                errors.append(f"planted {k}: {n} unexpected finding(s): " +
                              "; ".join(str(f) for f in found if (f.path, f.rule) == k))
        if not any("time-ok" in n for n in notes) or not any("isr-ok owned_" in n for n in notes):
            errors.append("planted: the time-ok / isr-ok notes were not honoured")
        if any("current_" in str(f) for f in found) is False:
            errors.append("planted: Burst::current_ not reported")

    real = load(ROOT)
    base_found, _, _ = check(real)
    base = {str(f) for f in base_found}
    for rel, old, new, rule in MUTATIONS:
        raw, _ = real[rel]
        if raw.count(old) != 1:
            errors.append(f"mutation in {rel}: the original text is not there once (update the selftest)")
            continue
        mutated = dict(real)
        text = raw.replace(old, new)
        mutated[rel] = (text, strip(text))
        found, _, _ = check(mutated)
        fresh = [f for f in found if str(f) not in base]
        if not any(f.rule == rule for f in fresh):
            errors.append(f"mutation in {rel} ({new.strip()}): no new {rule} finding")
    for e in errors:
        print("SELFTEST:", e)
    print("time_lint selftest:", "OK" if not errors else f"{len(errors)} failure(s)")
    return 1 if errors else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--selftest", action="store_true", help="plant known bugs; all must be found")
    ap.add_argument("--list", action="store_true", help="list every time comparison seen")
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    files = load(ROOT)
    found, seen, notes = check(files)
    # Nothing to look at is not "no bugs": a moved folder must not pass.
    if not files or not seen:
        found = [f"{len(files)} files and {len(seen)} time comparisons found under {ROOT}: the check looked at nothing"] + found
    if a.list:
        for s in seen:
            print("seen:", s)
        for n in notes:
            print("note:", n)
    for f in found:
        print("ERROR:", f)
    print(f"time_lint: {len(files)} files, {len(seen)} time comparisons, {len(notes)} notes "
          f"(time-ok / isr-ok / interrupt entries), {len(found)} finding(s)")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
