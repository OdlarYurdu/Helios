#!/usr/bin/env python3
"""HELIOS 1: Teensy 4.1 memory use from the PlatformIO build output (CI).

    python3 tools/ci/teensy_memory.py teensy41.txt bench.txt

Reads the teensy_size lines of each build log, prints a table (and appends it
to $GITHUB_STEP_SUMMARY when set) and fails when the stack room is too small.

RAM1 "free for local variables" is what is left for the stack. The firmware
has no heap and its loop runs at 1 kHz, so the stack never grows with time,
but a deeper call chain or a big local buffer eats into it: below
MIN_STACK_BYTES the build fails, so a change that leaves too little room is
seen in CI and not as a crash on the stand. Standard library only.
"""
import os
import re
import sys

MIN_STACK_BYTES = 32 * 1024

PATTERNS = {
    "flash_code": r"FLASH: code:(\d+)",
    "flash_data": r"FLASH: code:\d+, data:(\d+)",
    "ram1_vars": r"RAM1: variables:(\d+)",
    "ram1_code": r"RAM1: variables:\d+, code:(\d+)",
    "stack_free": r"free for local variables:(\d+)",
    "ram2_vars": r"RAM2: variables:(\d+)",
    "ram2_free": r"free for malloc/new:(\d+)",
}


def kb(n):
    return f"{n / 1024:.1f} KB"


def main(paths):
    rows, errors = [], []
    for path in paths:
        name = os.path.splitext(os.path.basename(path))[0]
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
        v = {}
        for key, pat in PATTERNS.items():
            m = re.findall(pat, text)
            if not m:
                errors.append(f"{name}: no '{key}' in the build output (teensy_size line missing)")
                break
            v[key] = int(m[-1])
        else:
            ok = v["stack_free"] >= MIN_STACK_BYTES
            if not ok:
                errors.append(f"{name}: only {kb(v['stack_free'])} left for the stack "
                              f"(minimum {kb(MIN_STACK_BYTES)})")
            rows.append(f"| `{name}` | {kb(v['flash_code'] + v['flash_data'])} | {kb(v['ram1_vars'])} | "
                        f"{kb(v['ram1_code'])} | **{kb(v['stack_free'])}** {'✅' if ok else '❌'} | "
                        f"{kb(v['ram2_vars'])} | {kb(v['ram2_free'])} |")

    table = "\n".join([
        "### Teensy 4.1 memory",
        "",
        "| Firmware | Flash (code + data) | RAM1 variables | RAM1 code | RAM1 free for the stack "
        f"(min {kb(MIN_STACK_BYTES)}) | RAM2 variables | RAM2 free |",
        "|---|---|---|---|---|---|---|",
        *rows,
        "",
    ])
    print(table)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as f:
            f.write(table + "\n")
    for e in errors:
        print("ERROR:", e)
    return 1 if errors else 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1:]))
