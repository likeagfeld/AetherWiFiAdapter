#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""closure.py ELF: everything dg_entry can reach before it hands over runs with the flash cache off, so it may use only
RAM and the chip's ROM. Also: the last step of the loader uses nothing outside itself, and raw flash writes come only from the guard."""
import re, subprocess, sys
elf = sys.argv[1]; T = "xtensa-esp32-elf-"
run = lambda *a: subprocess.run(a, stdout=subprocess.PIPE, check=True, text=True).stdout
syms = sorted((int(a, 16), n) for a, k, n in re.findall(r"^([0-9a-f]{8}) (\w) (\S+)$", run(T + "nm", elf), re.M))
addr = {n: a for a, n in syms}        # for names that are there once; two files may have a static function of the same name, so the walk goes by address
body, code, name = {}, {}, None
for l in run(T + "objdump", "-d", elf).splitlines():
    m = re.match(r"^([0-9a-f]{8}) <(.+)>:$", l)
    if m: name = m[2]; code[int(m[1], 16)] = body[name] = []
    elif name: body[name].append(l)
words = {}
for l in run(T + "objdump", "-s", elf).splitlines():
    m = re.match(r"^ ([0-9a-f]{8}) ((?:[0-9a-f]{2,8} ){1,4})", l)
    if m:
        b = bytes.fromhex(m[2].replace(" ", ""))
        for i in range(0, len(b) - 3, 4): words[int(m[1], 16) + i] = int.from_bytes(b[i:i + 4], "little")
at = {}
for a, n in syms:
    if a in code: at.setdefault(a, n)
flash = lambda a: 0x3F400000 <= a < 0x3F800000 or 0x400D0000 <= a < 0x40400000
STOP = {"call_start_cpu0"}; bad, seen, todo = [], set(), [addr[n] for n in ("dg_entry", "rom_rd", "rom_wr", "rom_er")]     # the last three are called through a table
while todo:
    here = todo.pop(); f = at.get(here, hex(here))
    if here in seen or f in STOP: continue
    seen.add(here)
    if flash(here): bad.append(f"{f} itself lies in flash"); continue
    for l in code[here]:
        for h in re.findall(r"\b(?:call\d+|j|l32r)\s.*?\b([0-9a-f]{8})\b", l):
            a = int(h, 16); v = words.get(a) if "l32r" in l else a
            if v is None: bad.append(f"{f}: constant at {h} not found"); continue
            if v in at and at[v] in STOP: continue
            if v == 0x3F680000 - 0x1D0000: continue     # WINDOW_AT - DG_FULL: a difference, not an address
            if v == 0x400D0000 and f == "dg_image_check": continue     # a limit it compares with, see its source: nothing is read or called there
            if flash(v): bad.append(f"{f} uses {v:08x}: {l.strip()}")
            elif v in at and v != here: todo.append(v)
print("reached with the cache off:", " ".join(sorted(at[a] for a in seen)))
for l in body["stub"]:
    if re.search(r"\b(call\d+|l32r)\b", l) and "callx" not in l: bad.append("the last step needs something outside itself: " + l.strip())
if not 0 < addr["stub_end"] - addr["stub"] < 1024: bad.append("the last step has no end")
raw = {a for n, a in addr.items() if re.match("esp_rom_spiflash_(write|erase|program|lock|unlock|set_bp|clear_bp)", n)}
users = {f for f, b in body.items() for l in b for h in re.findall(r"\b([0-9a-f]{8})\b", l.split("\t")[-1]) for a in [int(h, 16)] if a in raw or ("l32r" in l and words.get(a) in raw)}
users = {f for f in users if not f.startswith("esp_rom_spiflash_")}
print("raw flash writes and erases, past the gate, used by:", sorted(users))
if users != {"rom_wr", "rom_er"}: bad.append(f"raw flash writes outside the guard: {sorted(users)}")
print("\n".join("BAD " + b for b in bad) or "closure ok"); sys.exit(bool(bad))
