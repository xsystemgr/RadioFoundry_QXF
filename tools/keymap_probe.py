#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Read a radio's keypad map off the radio, one printed key at a time.

A board whose keypad matrix is not measured yet carries another radio's map, so its keys decode as the wrong ones
and the diagnostics page cannot be reached from the keypad. This asks over the debug link instead: it watches the
board's raw key line, prompts for each printed key in turn, and prints the map to paste into the board's keypad.h.

The board's diagnostics lines must carry a line of the form

    keys 0:- 1:4 2:- 3:- 4:- 5:- 6:- 7:-  idle2 0  direct 0

one `row:sense` pair per matrix row (`-` for a row with nothing closed, otherwise the sense bitmask), the idle
reading of the sense line a direct key grounds, and the direct keys as a bitmask.

    tools/keymap_probe.py [--port DEV] [--keys 1,2,3,...]
"""

import argparse
import os
import re
import sys
import time

# rfoundry_debug.py sits next to this file in the tree; a copy saved elsewhere can say where with $RFOUNDRY_TOOLS
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
if os.environ.get("RFOUNDRY_TOOLS"):
    sys.path.insert(0, os.environ["RFOUNDRY_TOOLS"])
try:
    import rfoundry_debug as rd  # noqa: E402
except ImportError:
    sys.exit("rfoundry_debug.py not found: run this from the tree's tools/ directory, put a copy of\n"
             "rfoundry_debug.py beside this file, or set RFOUNDRY_TOOLS to the directory that holds it.")

# The printed keys to ask for, in the order they are easiest to work down the front of a radio
DEFAULT_KEYS = ["MENU", "UP", "DOWN", "EXIT", "P1", "P2",
                "1", "2", "3", "STAR", "4", "5", "6", "0", "7", "8", "9", "HASH",
                "PF1", "PF2", "PF3", "PTT"]

LINE = re.compile(r"^keys\s+(.*?)\s+idle2\s+(\d+)\s+direct\s+(\d+)\s*$")
PAIR = re.compile(r"(\d+):(-|\d+)")


def read_state(link):
    """The raw key line as (pressed, idle2, direct); pressed is a set of (row, sense) pairs. None if absent."""
    _ms, lines = link.diag()
    for ln in lines:
        m = LINE.match(ln.strip())
        if not m:
            continue
        pressed = set()
        for row, mask in PAIR.findall(m.group(1)):
            if mask != "-":
                for s in range(3):
                    if int(mask) >> s & 1:
                        pressed.add((int(row), s))
        return pressed, int(m.group(2)), int(m.group(3))
    return None


def settle(link, want_empty, tries=60):
    """Wait until nothing is held (want_empty) or something is, and return that state."""
    for _ in range(tries):
        st = read_state(link)
        if st is None:
            raise SystemExit("the radio's diagnostics lines carry no 'keys' line: is this build the right one?")
        pressed, idle2, direct = st
        held = bool(pressed) or idle2 or direct
        if held != want_empty:
            return st
        time.sleep(0.1)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="the radio's port, as rfoundry_debug.py takes it")
    ap.add_argument("--keys", help="comma-separated printed key names, in the order to ask for them")
    a = ap.parse_args()

    keys = [k.strip() for k in a.keys.split(",")] if a.keys else DEFAULT_KEYS
    link = rd.DebugLink(port=a.port)

    print("Hold one key at a time when asked, then let go. Ctrl-C stops and prints what is done so far.\n")
    found = {}
    try:
        for name in keys:
            if settle(link, True) is None:
                print(f"  something is still held; skipping {name}")
                continue
            input(f"hold {name:5s} and press Enter... ")
            st = settle(link, False)
            if st is None:
                print(f"  nothing read for {name}")
                continue
            pressed, idle2, direct = st
            if direct:
                which = [n for b, n in ((1, "PTT"), (2, "PF1"), (4, "PF2")) if direct & b]
                print(f"  {name}: direct {'+'.join(which)}")
                found[name] = ("direct", direct)
            elif idle2:
                print(f"  {name}: the grounded sense line (PF3's wiring)")
                found[name] = ("idle2", None)
            elif len(pressed) == 1:
                row, sense = pressed.pop()
                print(f"  {name}: row {row}, sense {sense}")
                found[name] = ("matrix", (row, sense))
            else:
                print(f"  {name}: several pairs closed {sorted(pressed)} -- press one key only, try again")
    except KeyboardInterrupt:
        print()

    print("\nkeypad_map rows (paste into the board's keypad.h, KEYPAD_NONE for an empty cell):")
    grid = {}
    for name, (kind, v) in found.items():
        if kind == "matrix":
            grid[v] = name
    rows = (max(r for r, _ in grid) + 1) if grid else 0
    for r in range(rows):
        cells = ", ".join(f"KEY_{grid.get((r, s), 'NONE')}" for s in range(3))
        print(f"\t{{ {cells} }},")
    for name, (kind, v) in found.items():
        if kind != "matrix":
            print(f"// {name}: {kind} {v}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
