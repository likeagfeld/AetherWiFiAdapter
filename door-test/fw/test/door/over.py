# SPDX-License-Identifier: GPL-3.0-only
"""over.py FACTORY [NOW]: an upload over Bluetooth takes a slot before the Door can look. Refused after that, or the power gone in the middle: BlueRetro has to
start and to take the next upload, on an adapter never updated, updated once, updated twice. The upload is a model of BlueRetro's updater
(att_cfg.c, ESP-IDF's esp_ota_ops.c): into the slot after the one that RUNS, all of it erased, the start entry last"""
import sys; V = sys.argv[1]; NOW = (sys.argv[2:] or ["v25.04"])[0]; sys.argv = ["drive.py", V]; exec(open("/t/test/door/drive.py").read().split("\nBR = r")[0])
S0, S1 = DOOR, 0x210000; door = open(IMG + "/door-test.bin", "rb").read(); newer, newest = parts(NOW)[2], parts("v25.10-beta")[2]
def ran(l, f):
    """where the program lies that said this: BlueRetro's bootloader is silent, so by the checksum it prints of itself"""
    e = (re.findall(r"ELF file SHA256: +([0-9a-f]+)", l) or ["?"])[-1]; at = [a for a in (0x10000, S0, S1) if bytes(f[a + 32 + 144:a + 32 + 176]).hex().startswith(e)]
    ok(len(at) == 1, f"which slot runs is not clear: {e} {[hex(a) for a in at]}"); return at[0] if at else 0
said = lambda l: (re.findall(r"App version: +(\S+)", l) or ["-"])[-1]
nv = newest[48:80].split(b"\0")[0].decode().split()[0]                        # never the same program in both slots
def upload(c, img, runs, stop=None):
    """stop: None all of it, "entry" everything but the start entry, "half entry" the entry's sector erased and not written, a number: so many bytes"""
    to = S1 if runs == S0 else S0; ok(to != runs, "the upload would overwrite the BlueRetro that runs"); n = stop if isinstance(stop, int) else len(img)
    c.f[to:to + 0x100000] = img[:n] + b"\xff" * (0x100000 - min(n, len(img)))
    if stop not in (None, "half entry"): return to
    seqs = [struct.unpack_from("<I", c.f, 0xD000 + 4096 * i)[0] for i in (0, 1)]; good = [i for i in (0, 1) if seqs[i] != NEVER and bytes(c.f[0xD000 + 4096 * i:0xD020 + 4096 * i]) == entry(seqs[i], struct.unpack_from("<I", c.f, 0xD018 + 4096 * i)[0], bytes(c.f[0xD004 + 4096 * i:0xD018 + 4096 * i]))]
    a = max(good, key=lambda i: seqs[i]) if good else 1; seq_ = seqs[a] if good else 0; want = (to == S1) + 1
    while want <= seq_ : want += 2
    at = 0xD000 + 4096 * (1 - a); c.f[at:at + 4096] = (entry(want) if stop is None else b"") + b"\xff" * (4096 - 32 * (stop is None)); return to
def br(c, name, ver=None):
    r, l = c.power(); ok(r == "BLUERETRO", f"{name}: {r}", l); ok(ver is None or said(l) == ver, f"{name}: {said(l)} instead of {ver}"); return ran(l, c.f), said(l)
for name in ("never updated", "updated once", "updated twice"):
    step(name); c = Chip(V, full=False); c.f[S0:0x310000] = b"\xff" * 0x200000; c.f[0xD000:0xF000] = b"\xff" * 0x2000; c.orders(); runs, ver = br(c, name)
    for img in (newer, newest)[:("never updated", "updated once", "updated twice").index(name)]: upload(c, img, runs); runs, ver = br(c, name)
    print("       runs", ver, "at", hex(runs), flush=True); ok(runs == {"never updated": 0x10000, "updated once": S0, "updated twice": S1}[name], f"{name}: runs at {runs:x}"); base = c.copy()
    for stop in (0, 4096, 200000, len(door) - 1, "entry", "half entry"):
        c = base.copy(); to = upload(c, door, runs, stop); n = f"{name}, cut: {stop}"; at, v = br(c, n, ver); ok(at == runs, f"{n}: runs at {at:x}")
        ok(c.f[runs:runs + 0x90000] == base.f[runs:runs + 0x90000], f"{n}: the running BlueRetro changed")
        upload(c, newer if v == nv else newest, at); at, v = br(c, n + ", next upload"); ok(at == to, f"{n}: the next upload runs from {at:x}")
    c = base.copy(); to = upload(c, door, runs); c.orders(22)                                       # a chip the Door refuses
    if name != "never updated":                             # there the Door's own first look says no, before it has a network: BlueRetro starts at once, without anybody switching
        r, l = c.power(); g = re.findall(r"##GUARD go 0 why (\d)", l); ok(r == "BLUERETRO" and g == ["2" if runs == S0 else "3"], f"{name}: {r}, the guard said {g}", l); print("       given back at once, why", g)
    else:
        L = Live(c); j = L.up(); ok(not j.get("ok") and "3.1" in j.get("why", ""), f"refused: {j}", L.log); L.off(); print("       refused:", j.get("why"))
    for i in range(2): at, v = br(c, f"{name}, refused, power-on {i + 1}", ver); ok(at == runs, f"{name}, refused: runs at {at:x}")
    c.orders(); to = upload(c, newer if v == nv else newest, at); at, v = br(c, f"{name}, refused, next upload"); ok(at == to, f"{name}, refused: the next upload runs from {at:x}")
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
