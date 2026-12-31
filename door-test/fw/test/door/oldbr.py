# SPDX-License-Identifier: GPL-3.0-only
"""oldbr.py FACTORY,NOW...: an adapter whose BlueRetro was updated over Bluetooth, then reset with the long button hold. What the reset does is taken from
BlueRetro's source (manager.c: both sectors of the start entries and its settings are erased), not from pressing a button."""
import sys; ARGS = sys.argv[1:]; sys.argv = ["drive.py", "v1.8.3"]; exec(open("/t/test/door/drive.py").read().split("\nBR = r")[0]); BR = r"# [A-Z][a-z]+(?: \w+)? system : \d"
said = lambda l: (re.findall(r"App version: +(\S+)", l) or ["-"])[0]
for old, new in [a.split(",") for a in ARGS]:
    for slot in (DOOR, 0x210000)[:2 if (old, new) == ("v1.8.3", "v25.04") else 1]:
        name = f"{old}, updated to {new}, in {'the first' if slot == DOOR else 'the second'} slot"; step(name)
        c = Chip(old, full=False); a = parts(new)[2]; c.f[DOOR:0x310000] = b"\xff" * 0x200000; c.f[slot:slot + len(a)] = a
        c.f[0xD000:0xF000] = b"\xff" * 0x2000
        if slot == DOOR: c.f[0xD000:0xD020] = entry(1)
        else: c.f[0xD000:0xD020] = entry(1); c.f[0xE000:0xE020] = entry(2)
        c.f[0x310000:0x311000] = b"\x5a" * 0x1000; c.orders(); r, l = c.power(); ok(r == "BLUERETRO", f"{name}: before: {r}", l); before = said(l)
        half = c.copy(); half.f[0xD000:0xE000] = b"\xff" * 0x1000; r, l = half.power(); ok(r == "BLUERETRO", f"{name}: power cut between the two sectors: {r}", l)
        c.f[0xD000:0xF000] = b"\xff" * 0x2000; c.f[0x310000:0x3FF000] = b"\xff" * 0xEF000; r, l = c.power(); ok(r == "BLUERETRO", f"{name}: after the reset: {r}", l); print("       ran", before, "- after the reset", said(l), flush=True)
        # one normal update brings the adapter back to where it was
        d = c.copy(); d.f[DOOR:0x210000] = a + b"\xff" * (0x100000 - len(a)); d.f[0xD000:0xE000] = entry(1) + b"\xff" * 0xFE0
        for i in range(2): r, l = d.power(); ok(r == "BLUERETRO" and said(l) == before, f"{name}: reset, then a normal update: {r} {said(l)}", l)
        c.first = bytes(c.f); c.update(); c.first = c.first[:0xD000] + bytes(c.f[0xD000:FULL]) + c.first[FULL:]; c.install(); c.orders()
        L = Live(c); j = L.up(); ok(j.get("ok") and j.get("blueretro") == old, f"{name}: the Door: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"{name}: keep: {r}"); L.says("##DONE FULL"); L.off(); c.untouched(name + ": kept")
        do(c, CONFIRM, "FULL", name + ": well"); seq(c, name + ": stays", ["FULL"]); do(c, CONFIRM, "FULL", name + ": well again"); do(c, ASK, "FULL", name + ": ask"); L = Live(c); L.up(); r = L.ask("/api/back", b""); ok(r and r["ok"], f"{name}: back: {r}"); L.says(BR); L.off(); c.untouched(name + ": back"); seq(c, name + ": back stays", ["BLUERETRO"] * 2)
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
