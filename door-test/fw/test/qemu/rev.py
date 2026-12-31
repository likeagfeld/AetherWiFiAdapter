# SPDX-License-Identifier: GPL-3.0-only
"""rev.py VERSION...: the Door's file that names 1.00 as its only revision (one_rev.py), in the slot, on a chip of revision 3.0 and on one that says 1.0, started by each
version's own bootloader. That bootloader and the updater's last check are the same function of ESP-IDF; the updater itself needs Bluetooth and is not shown"""
import subprocess, sys; vs = sys.argv[1:]; sys.argv = ["run.py", "none", "1", *vs]; exec(open("/t/test/qemu/run.py").read().split("\nmode, jobs, vs = ")[0])
subprocess.run([sys.executable, "/t/test/one_rev.py", IMG + "/door-test.bin", "/tmp/only1.bin"], check=True); only = open("/tmp/only1.bin", "rb").read(); t = time.time()
for v in vs:
    for chip, d, who in (("", only, "BLUERETRO"), ("@ED", only, "DOOR"), ("", None, "DOOR")):       # the last one: the file as it is runs there, so it is the header that refuses
        c = Chip(v + chip, door=d); c.orders(); r, l = c.power(); n = f"{v}, chip {'1.0' if chip else '3.0'}, {'1.00 only' if d else 'the usual file'}"
        ok(r == who, f"{n}: {r} instead of {who}", l); print("      ", n, "->", r, re.findall(r"[^\r\n]*(?:chip rev|efuse block)[^\r\n]*", l)[:3], flush=True)
        if who == "BLUERETRO": seq(c, n + ", again", ["BLUERETRO"] * 2); ok(c.f[0x10000:DOOR] == c.first[0x10000:DOOR] and c.f[0x9000:0xD000] == c.first[0x9000:0xD000], n + ": BlueRetro changed")
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - t:.0f} s"); sys.exit(bool(fails))
