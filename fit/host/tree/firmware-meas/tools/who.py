#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Names the functions that code addresses lie in, from an image's link map (no ELF, no toolchain needed).
  who.py <aether-wifi-adapter.map> 0x400d1234 [0x...]      or: who.py <map> --walk <saved /api/meas/walk text>
With --walk: every "T addr size caller..." row is printed with its callers named, and each "U" row (a block in
use between a region's big free blocks) is marked when a T row has its address."""
import re, sys

def load(path):
    rows, name = [], None
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"^ \.(?:text|iram1|literal)\.([A-Za-z0-9_.$]+)\s*$", line)
        if m:
            name = m.group(1)
            continue
        m = re.match(r"^ \.(?:text|iram1)\.([A-Za-z0-9_.$]+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)", line)
        if m:
            rows.append((int(m.group(2), 16), int(m.group(3), 16), m.group(1), m.group(4)))
            name = None
            continue
        m = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)", line)
        if m and name:
            rows.append((int(m.group(1), 16), int(m.group(2), 16), name, m.group(3)))
        name = None
    return sorted(r for r in rows if r[0] and r[1])

def who(rows, a):
    if a >> 30 in (2, 3):               # a return address that still carries the window's top bits
        a = (a & 0x3fffffff) | 0x40000000
    lo, hi = 0, len(rows)
    while lo < hi:
        mid = (lo + hi) // 2
        if rows[mid][0] <= a:
            lo = mid + 1
        else:
            hi = mid
    if lo and rows[lo - 1][0] <= a < rows[lo - 1][0] + rows[lo - 1][1]:
        r = rows[lo - 1]
        return "%s+%d (%s)" % (r[2], a - r[0], r[3].split("/")[-1])
    return "? (0x%08x)" % a

if __name__ == "__main__":
    rows = load(sys.argv[1])
    if sys.argv[2] == "--walk":
        text = open(sys.argv[3], encoding="utf-8", errors="replace").read().split("\n")
        traced = {l.split()[1]: l.split() for l in text if l.startswith("T ")}
        for l in text:
            f = l.split()
            if f and f[0] == "U":
                print(l, "  <- allocated in the trace" if f[1] in traced else "")
            elif f and f[0] == "T":
                print("T %s %s B: %s" % (f[1], f[2], " < ".join(who(rows, int(x, 16)) for x in f[3:])))
            elif l:
                print(l)
    else:
        for x in sys.argv[2:]:
            print(x, who(rows, int(x, 16)))
