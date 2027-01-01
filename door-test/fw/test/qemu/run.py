#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The guard, the loader and the write gate on the emulated chip, started by BlueRetro's own release bootloaders.
run.py MODE JOBS VERSION...   MODE: look (one start, print all), alone (BlueRetro by itself), probe (how long reading takes), short, full.   Paths come from the environment:
ZIPS (release zips), IMG (door-test.bin, one-test.bin)."""
import glob, hashlib, os, queue, re, struct, subprocess, sys, threading, time, zipfile, zlib
from concurrent.futures import ThreadPoolExecutor
ZIPS, IMG = os.environ["ZIPS"], os.environ["IMG"]
DOOR, FULL, COUNT, ORDERS = 0x110000, 0x1D0000, 0x30E000, 0x3FF000
NOTHING, KEEP, BACK, CONFIRM, ASK, GATE, CRASH, HANG, PROBE = range(9)
# a version with @ED: a chip that says it is revision 1.0; @1 also has that revision's ROM code. The substitute for that ROM (tools/romflat.py)
# stops BlueRetro itself at an assert in its start-up, so there "BlueRetro runs" means: the bootloader has started its program
NEVER = 0xFFFFFFFF
fails, checks, lock, seen_reset = [], [0], threading.Lock(), []

def ok(c, what, log=""):
    with lock:
        checks[0] += 1
        if not c: fails.append(what); print("FAIL", what, "| our lines:", re.findall(r"##[^\r\n]*|rst:0x\w+[^\r\n]*|Loaded app[^\r\n]*|Guru[^\r\n]*|abort[^\r\n]*", log)[-14:], "| the end:", re.sub(r"\s+", " ", log)[-900:], flush=True)

def parts(v):
    v = v.split("@")[0]
    z = zipfile.ZipFile(glob.glob(f"{ZIPS}/{v}/*.zip")[0]); n = z.namelist()
    app = next(x for w in ("BlueRetro_hw1_saturn.bin", "BlueRetro_saturn.bin", "BlueRetro_saturn_external.bin", "BlueRetro_saturn_spiffs.bin") for x in n if x.split("/")[-1] == w)
    return [z.read(next(x for x in n if x.endswith(e))) for e in ("bootloader.bin", "partition-table.bin")] + [z.read(app)]

def entry(seq, state=0xFFFFFFFF, label=b"\xff" * 20):
    return struct.pack("<I20sII", seq, label, state, zlib.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF)

class Chip:
    n = 0
    def __init__(self, v, full=True, door=None):
        with lock: Chip.n += 1; self.path = f"/tmp/chip{Chip.n}.bin"
        self.rev1 = {"1": "EDR"}.get(v.partition("@")[2], v.partition("@")[2]); b, t, a = parts(v); f = bytearray(b"\xff" * 0x400000)
        for at, d in ((0x1000, b), (0x8000, t), (0x10000, a)): f[at:at + len(d)] = d
        for i in range(0x210000, 0x310000, 4): f[i:i + 4] = struct.pack("<I", (i * 2654435761) & 0xFFFFFFFF)     # an old BlueRetro update
        d = door or open(IMG + "/door-test.bin", "rb").read(); f[DOOR:DOOR + 0x100000] = d + b"\xff" * (0x100000 - len(d)); self.f = f
        if full: self.install()
        self.f[0xD000:0xE000] = entry(1) + b"\xff" * 0xFE0; self.first = bytes(f)
    def install(self):
        d = open(IMG + "/one-test.bin", "rb").read(); self.f[FULL:FULL + len(d)] = d
    def update(self):
        """what BlueRetro's updater leaves: it asks for an unknown size, so ESP-IDF erases the whole slot, the start of the full firmware too"""
        d = open(IMG + "/door-test.bin", "rb").read(); self.f[DOOR:DOOR + 0x100000] = d + b"\xff" * (0x100000 - len(d)); self.f[0xD000:0xE000] = entry(1) + b"\xff" * 0xFE0
    def orders(self, todo=0, cut=NEVER, how=0, stage=0, kind=0):
        self.f[ORDERS:ORDERS + 24] = struct.pack("<6I", 0x54534554, cut, how, stage, kind, todo)
    def copy(self):
        c = Chip.__new__(Chip); c.f = bytearray(self.f); c.first = self.first; c.rev1 = self.rev1
        with lock: Chip.n += 1; c.path = f"/tmp/chip{Chip.n}.bin"
        return c
    def power(self, wait=40, past=(), raw=False, more=0):
        """one power-on until the chip has said what runs, and some seconds more; then the power goes. Returns (what, log)"""
        open(self.path, "wb").write(self.f)
        p = subprocess.Popen(["qemu-system-xtensa", "-drive", f"file=/tmp/efuse{'1' if 'E' in self.rev1 else ''}.bin,if=none,format=raw,id=efuse", "-global", "driver=nvram.esp32.efuse,property=drive,value=efuse",
            "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true", "-nographic", "-machine", "esp32", "-m", "4M", "-global", "driver=esp32.gpio,property=strap_mode,value=0x12",
            "-drive", f"file={self.path},if=mtd,format=raw", "-nic", "none"] + ("R" in self.rev1) * ["-L", "/tmp/rom0"] + ("D" in self.rev1) * ["-device", "loader,addr=0x3ff6607c,data=0x16042000,data-len=4"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        q = queue.Queue(); threading.Thread(target=lambda: ([q.put(x) for x in iter(lambda: os.read(p.stdout.fileno(), 4096), b"")], q.put(None)), daemon=True).start()
        log, end, what = "", time.time() + wait, "silent"
        while time.time() < end:
            try: x = q.get(timeout=max(0.01, end - time.time()))
            except queue.Empty: break
            if x is None: what = "qemu ended"; break
            log += x.decode("latin-1")
            if raw: continue
            m = [(t.start(), k) for k, r in (("DOOR", r"##DONE DOOR -?\d+\r?\n"), ("FULL", r"##DONE FULL -?\d+\r?\n"), ("BLUERETRO", r"Project name: +BlueRetro" if "R" in self.rev1 else r"# [A-Z][a-z]+(?: \w+)? system : \d"), ("CUT", "##CUT"),
                 ("STAGE", r"##STAGE \d \w+"), ("PANIC", r"Guru Meditation|abort\(\)|Fatal exception|assert failed")) if k not in past for t in [re.search(r, log)] if t]
            if m and what == "silent":
                what = min(m)[1]; end = time.time() + more
                if not more: break
        p.kill(); p.wait(); self.f = bytearray(open(self.path, "rb").read()); os.unlink(self.path)
        return what, log
    def untouched(self, name, door_too=True):
        """BlueRetro's own places and the Door are byte for byte as they were"""
        for a, b, w in ((0, 0xD000, "bootloader, table, settings"), (0xF000, DOOR, "BlueRetro"), (DOOR, FULL, "Door"), (0x310000, ORDERS, "BlueRetro's settings")):
            ok(self.f[a:b] == self.first[a:b], f"{name}: {w} changed")

def seq(c, name, want):
    logs = ""
    for i, w in enumerate(want):
        r, l = c.power(); logs = l
        ok(r == w, f"{name}: power-on {i + 1}: {r} instead of {w}", l)
        if r != w: return False
    return True

def do(c, todo, who, name):
    c.orders(todo); r, l = c.power(); ok(r == who and f"##DONE {who} 0" in l, f"{name}: order {todo}: {r}", l); c.orders(); return l

made, making = {}, threading.Lock()
def kept(v):
    with making:
        if v not in made: c = Chip(v); do(c, KEEP, "DOOR", f"{v} keep"); made[v] = c
        return made[v].copy()

def rollback(v):
    """does this bootloader touch an entry marked new or on trial? One with rollback would"""
    for state in (0, 1):
        c = Chip(v); c.f[0xD000:0xE000] = entry(1, state) + b"\xff" * 0xFE0; c.orders(stage=1, kind=2); before = bytes(c.f[0xD000:0xF000]); r, l = c.power()
        ok(r == "STAGE" and bytes(c.f[0xD000:0xF000]) == before, f"{v} state {state}: {r}, entry {'as it was' if bytes(c.f[0xD000:0xF000]) == before else 'CHANGED'}", l)

def seller(v, md5=True):
    """a seller's own table: the start entries are somewhere else. ESP-IDF's tool ends every table with its MD5; without one BlueRetro itself finds no partitions and stops at an assert"""
    c = Chip(v); f = c.f; rows = ((1, 0, 0x9000, 0x2000), (1, 2, 0xB000, 0x4000), (1, 1, 0xF000, 0x1000), (0, 0, 0x10000, 0x100000), (0, 16, DOOR, 0x100000), (0, 17, 0x210000, 0x100000), (1, 0x82, 0x310000, 0xF0000))
    f[0x8000:0xF000] = b"\xff" * 0x7000; t = b"".join(struct.pack("<HBBII16sI", 0x50AA, *r, b"p%d" % i, 0) for i, r in enumerate(rows)); t += md5 * (b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(t).digest())
    f[0x8000:0x8000 + len(t)] = t; f[0x9000:0x9020] = entry(1); return c
NOTABLE = r"No MD5 found|load_partitions returned|esp_ota_get_running_partition"
def lives(c):
    """BlueRetro, and on past its first line, to the place where the emulated chip has no radio for it: did it find its partitions? A quick look at the first line alone does not see that"""
    r, l = c.power(wait=60, more=6); return ("BLUERETRO" if re.search(r"# [A-Z][a-z]+(?: \w+)? system : ", l) and not re.search(NOTABLE, l) else "NO TABLE" if re.search(NOTABLE, l) else r), l
def runs_on(v):
    """the usual table: BlueRetro after "back" comes as far as one that has never seen anything of ours, and stops at nothing else"""
    stops = lambda l: re.findall(r"assert failed: \w+|Guru Meditation Error: Core *\d+ panic'ed \(\w+\)|abort\(\)", l)[:1]
    c = Chip(v); c.f[0xD000:0xF000] = b"\xff" * 0x2000; c.f[DOOR:0x310000] = b"\xff" * (0x310000 - DOOR); r0, l0 = lives(c)
    c = kept(v); c.orders(BACK); c.power(); c.orders(); r, l = lives(c); ok(r == r0 == "BLUERETRO" and stops(l) == stops(l0), f"{v} BlueRetro after back: {r} {stops(l)}, by itself: {r0} {stops(l0)}", l)
def foreign(v):
    """One power-on, and BlueRetro is back for good"""
    c = seller(v); before = bytes(c.f)
    for cut in (None, 0, 1, 2, 3):
        c.f[:] = before; c.orders(cut=NEVER if cut is None else 0, how=cut or 0); r, l = c.power()
        if cut is not None: ok(r == "CUT", f"{v} foreign table, cut how {cut}: {r}", l); c.orders()
        seq(c, f"{v} foreign table, cut {cut}", ["BLUERETRO"] * 2); r, l = lives(c); ok(r == "BLUERETRO", f"{v} foreign table, cut {cut}: BlueRetro runs on: {r}", l)
        ok(c.f[0x9020:0xB000] == before[0x9020:0xB000] and c.f[0x10000:0x310000] == before[0x10000:0x310000] and c.f[:0x9000] == before[:0x9000], f"{v} foreign table: something else changed")

def updated(v):
    """an adapter whose BlueRetro came by Bluetooth: once (the Door lands in the second slot) and twice (it lands in the first, BlueRetro runs from the
    second). Without a factory reset the Door cannot stay: the BlueRetro that was running must be back in the same power-on, and stay"""
    br = parts(v)[2]; door = open(IMG + "/door-test.bin", "rb").read()
    for name, d, b, e in (("once", 0x210000, DOOR, (1, 2)), ("twice", DOOR, 0x210000, (3, 2))):
        c = Chip(v, full=False)
        for at, x in ((d, door), (b, br)): c.f[at:at + 0x100000] = x + b"\xff" * (0x100000 - len(x))
        for i in (0, 1): c.f[0xD000 + 4096 * i:0xE000 + 4096 * i] = entry(e[i]) + b"\xff" * 0xFE0
        start = bytes(c.f)
        for cut in (None, 0, 1, 2, 3):
            c.f[:] = start; c.orders(cut=NEVER if cut is None else 0, how=cut or 0); before = bytes(c.f)
            if cut is not None: r, l = c.power(); ok(r == "CUT", f"{v} updated {name}, cut how {cut}: {r}", l); c.orders()
            for i in range(2):
                r, l = c.power(); ok(r == "BLUERETRO", f"{v} updated {name}, cut {cut}, power-on {i + 1}: {r}", l)
            live = max((s for i in (0, 1) for s, st in [(struct.unpack_from("<I", c.f, 0xD000 + 4096 * i)[0], struct.unpack_from("<I", c.f, 0xD018 + 4096 * i)[0])] if s != NEVER and st not in (3, 4)), default=0)
            ok(live and (DOOR, 0x210000)[(live - 1) % 2] == b, f"{v} updated {name}, cut {cut}: the older BlueRetro is not the one that runs ({live})")
            ok(c.f[b:b + 0x100000] == start[b:b + 0x100000] and c.f[0x10000:DOOR] == start[0x10000:DOOR] and c.f[:0xD000] == start[:0xD000] and c.f[0x310000:ORDERS] == start[0x310000:ORDERS], f"{v} updated {name}: BlueRetro changed")

def first(v):
    c = Chip(v); c.orders(); r, l = c.power(); ok(r == "DOOR" and "##DOOR why 0 once 1" in l and "##CPU 1 big a constant" in l, f"{v} first start: {r}", l)
    print(v, re.findall(r"##ENTRY[^\r\n]*", l)[:1], flush=True)
    seq(c, f"{v} never kept", ["BLUERETRO"] * 2); c.untouched(f"{v} first")

def life(v):
    c = kept(v); r, l = c.power(); ok(r == "FULL" and "##CPU 1 big a constant" in l and "##FULL runs aether-wifi-adapter " in l, f"{v} full: {r}", l)
    do(c, CONFIRM, "FULL", f"{v} confirm")
    seq(c, f"{v} six quick ones", ["FULL", "FULL", "FULL", "DOOR", "DOOR", "BLUERETRO", "BLUERETRO"]); c.untouched(f"{v} six")
    c.update(); c.orders(KEEP); r, l = c.power(); ok("##DONE DOOR 1" in l, f"{v} second install, keep before the full firmware is there again: {r}", l); c.orders(); seq(c, f"{v} and so not kept", ["BLUERETRO"])
    c.update(); c.install(); c.orders(); ok(c.power()[0] == "DOOR", f"{v} second install"); seq(c, f"{v} second install not kept", ["BLUERETRO"])
    c.update(); c.install(); do(c, KEEP, "DOOR", f"{v} third install"); do(c, ASK, "FULL", f"{v} ask")
    l = do(c, CONFIRM, "DOOR", f"{v} asked, and the Door well"); ok("why 6" in l, f"{v} asked", l)          # a request counts for one start
    do(c, BACK, "FULL", f"{v} back from the full firmware"); seq(c, f"{v} back", ["BLUERETRO"] * 2); c.untouched(f"{v} life")

def ends_well(c, name, most):
    last = []
    for i in range(most):
        r, l = c.power(); last.append(r)
        if r == "BLUERETRO": break
        if r not in ("DOOR", "FULL"): break
    ok(r == "BLUERETRO", f"{name}: {last}", l); ok(c.power()[0] == "BLUERETRO", f"{name}: does not stay"); c.untouched(name)

def cuts(base, todo, name, most, want):
    """every write and erase, first those of the guard (0, 1, ...), then those of the running firmware (0x100, ...); want: how many of each there must be"""
    n = [layer(base, todo, name, most, start) for start in (0, 0x100)]; print(f"{name}: writes of the guard {n[0]}, of the firmware {n[1]}, each cut in 4 ways", flush=True)
    ok(n == want, f"{name}: {n} writes instead of {want}")

def layer(base, todo, name, most, start):
    out, k = [], start
    while k < start + 12:
        end = False
        for how in range(4):
            c = base.copy(); c.orders(todo, cut=k, how=how); r, l = c.power()
            if r != "CUT": end = True; ok(r in ("DOOR", "FULL", "BLUERETRO"), f"{name}: cut {k}: {r}", l); break
            c.orders(); out.append(k); ends_well(c, f"{name} cut {k} how {how}", most)
        if end: break
        k += 1
    return k - start

def broken(v, kind, stage, is_kept):
    n = f"{v} {'kept' if is_kept else 'first'} {'crash' if kind == 1 else 'hang'} at {stage}"
    c = kept(v) if is_kept else Chip(v)
    if stage < 9: c.orders(stage=stage, kind=kind); r, l = c.power(); ok(r == "STAGE", f"{n}: {r}", l)
    else:
        c.orders(CRASH if kind == 1 else HANG); r, l = c.power(wait=12); ok(r == ("PANIC" if kind == 1 else "silent"), f"{n}: {r}", l)
    # the fault stays: power on and off until BlueRetro comes
    last = []
    for i in range(7):
        r, l = c.power(wait=12); last.append(r)
        if r == "BLUERETRO": break
    want = stage != 1 or not is_kept
    if stage == 1: print(n, last, flush=True)       # before the guard has written anything: what comes is measured, see the report
    else: ok(r == "BLUERETRO", f"{n}: {last}", l)
    c.untouched(n)

def itself(v):
    """a crash or hang that is left alone: does the chip restart by itself, without the power?"""
    for kind, stage in ((1, 2), (2, 2), (1, 9), (2, 9)):
        c = Chip(v)
        if stage == 2: c.orders(stage=2, kind=kind)
        else: c.orders(CRASH if kind == 1 else HANG)
        t = time.time(); r, l = c.power(wait=45, past=("STAGE", "PANIC")); print(f"left alone: kind {kind} stage {stage}: {r} after {time.time() - t:.0f} s", re.findall(r"rst:[^\r\n]*", l), flush=True)

def damaged(v):
    c = kept(v); c.f[DOOR + 0x20000] ^= 1; c.first = bytes(c.f); r, l = c.power(); ok(r == "BLUERETRO", f"{v} damaged Door: {r}", l)
    c = kept(v); c.f[FULL + 0x20000] ^= 1; r, l = c.power(); ok(r == "DOOR" and "why 7" in l, f"{v} damaged full: {r}", l); ends_well(c, f"{v} damaged full", 7)
    c = kept(v); c.f[FULL + 0x8000:FULL + 0x138000] = b"\xff" * 0x130000; r, l = c.power(); ok(r == "DOOR", f"{v} cut-off full: {r}", l)
    c = Chip(v, full=False); c.orders(KEEP); r, l = c.power(); ok("##DONE DOOR 1" in l, f"{v} keep without a full one", l); c.orders(); seq(c, f"{v} keep without", ["BLUERETRO"])

def gate(v):
    for who, c in (("DOOR", Chip(v)), ("FULL", kept(v))):
        c.orders(GATE); r, l = c.power(wait=170); low = FULL if who == "DOOR" else 0x308000
        # ESP-IDF's own updater aims at the slot after the Door: the Door's working place, but forbidden for the full firmware
        n = 2 + (0x310000 - low) // 4096
        ok(r == who and f"##OPENED {n} chip 0" in l and f"##OTA {int(who == 'DOOR')}" in l, f"{v} gate {who}: {r}", l); c.untouched(f"{v} gate {who}")
        ok(who == "DOOR" or c.f[FULL:0x308000] == c.first[FULL:0x308000], f"{v} gate {who}: the full firmware's own place changed")

# Adapters nobody has seen: start entries or table somewhere else. (what, start entries, table, factory or 0, the places for updates, BlueRetro runs from (-1 factory), rubbish in the other start entry, cuts too)
LAYOUTS = (("the usual one", 0xD000, 0x8000, 0x10000, (DOOR, 0x210000), -1, 0, 1), ("usual, updated once", 0xD000, 0x8000, 0x10000, (DOOR, 0x210000), 0, 0, 0),
    ("start entries at 0x9000", 0x9000, 0x8000, 0x10000, (DOOR, 0x210000), -1, 0, 1), ("start entries at 0x9000, rubbish in the other", 0x9000, 0x8000, 0x10000, (DOOR, 0x210000), -1, 1, 0),
    ("start entries behind the programs", 0x310000, 0x8000, 0x10000, (DOOR, 0x210000), -1, 0, 0), ("start entries in BlueRetro's settings", 0x3F0000, 0x8000, 0x10000, (DOOR, 0x210000), -1, 0, 1),
    ("two places, runs from the first", 0xD000, 0x8000, 0, (0x10000, 0x1F0000), 0, 0, 0), ("two places, runs from the second", 0xD000, 0x8000, 0, (0x10000, 0x1F0000), 1, 0, 0),
    ("three places", 0xD000, 0x8000, 0x10000, (DOOR, 0x1B0000, 0x250000), 1, 0, 0), ("programs 64 KB further on", 0xE000, 0x8000, 0x20000, (0x120000, 0x220000), -1, 0, 0),
    ("table at 0xA000", 0xD000, 0xA000, 0x10000, (DOOR, 0x210000), -1, 0, 0), ("table at 0xA000, entries elsewhere", 0xF000, 0xA000, 0x20000, (0x120000, 0x220000), -1, 0, 0),
    ("table at 0xA000, updated once", 0xB000, 0xA000, 0x10000, (DOOR, 0x210000), 0, 0, 0), ("table at 0xA000, entries behind the programs", 0x310000, 0xA000, 0x10000, (DOOR, 0x210000), -1, 0, 1))
def moved(b):
    """BlueRetro's bootloader, looking for its table at 0xA000"""
    b = bytearray(b); at = [i for i in range(4, len(b) - 32, 4) if b[i - 4:i + 4] == struct.pack("<II", 0xC00, 0x8000)]; assert len(at) == 1, at
    b[at[0]:at[0] + 4] = struct.pack("<I", 0xA000); o, x = 24, 0xEF
    for _ in range(b[1]):
        n = struct.unpack_from("<I", b, o + 4)[0]
        for y in b[o + 8:o + 8 + n]: x ^= y
        o += 8 + n
    b[o | 15] = x; b[(o | 15) + 1:] = hashlib.sha256(b[:(o | 15) + 1]).digest(); return bytes(b)
def odd(v, l, kit=None):
    """the chip with that layout, and our program where BlueRetro's updater puts it; also where the entry is"""
    what, od, table, factory, places, runs, dirt, _ = l; c = Chip(v, full=False); f = c.f; b, real, a = kit or parts(v); door = open(IMG + "/door-test.bin", "rb").read(); big = 0x100000 if len(places) == 2 and factory != 0x20000 else 0xF0000 if len(places) == 2 else 0xA0000
    f[:] = b"\xff" * 0x400000; b = moved(b) if table != 0x8000 else b; f[0x1000:0x1000 + len(b)] = b
    for i in range(0x310000, ORDERS, 4): f[i:i + 4] = struct.pack("<I", (i * 2654435761) & 0xFFFFFFFF)
    rows = [(1, 0, od, 0x2000)] + [(0, 0, factory, big)] * bool(factory) + [(0, 16 + i, p, big) for i, p in enumerate(places)]; t = b"".join(struct.pack("<HBBII16sI", 0x50AA, *r, b"p%d" % i, 0) for i, r in enumerate(rows)); t += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(t).digest()
    if l[1:5] == LAYOUTS[0][1:5]: t = real          # the release's own
    f[table:table + 0x1000] = t.ljust(0x1000, b"\xff"); f[od:od + 0x2000] = b"\xff" * 0x2000; lands = (runs + 1) % len(places)
    for p in ([factory] if factory else []) + [p for i, p in enumerate(places) if i <= runs]: f[p:p + len(a)] = a
    assert len(a) <= big and len(door) <= big; d = places[lands]; f[d:d + len(door)] = door; n, e = 0, 0
    for s in list(range(runs + 1)) + [lands]:
        q = s + 1
        while q <= e: q += len(places)
        e = q; at = od + 0x1000 * (n & 1); f[at:at + 0x1000] = entry(e).ljust(0x1000, b"\xff"); n += 1
    if dirt: f[od + 0x1000:od + 0x2000] = bytes(i * 31 >> 2 & 255 for i in range(0x1000))
    return c, at, d
def layout(v, l, kit=None):
    """BlueRetro is back: in the first power-on (our program may have that one only where BlueRetro has a factory place and the usual table), and it stays. Nothing else in the whole chip has changed"""
    c, at, d = odd(v, l, kit); start = bytes(c.f); od = l[1]; usual = l[1:5] == LAYOUTS[0][1:5] and l[5] == -1
    def same(name, was): bad = [hex(k) for k in range(0, 0x400000, 4096) if not od <= k < od + 0x2000 and k != ORDERS and c.f[k:k + 4096] != was[k:k + 4096]]; ok(not bad, f"{v} {name}: changed {bad[:9]}")
    seen = []
    for i in range(3):
        before = bytes(c.f); r, log = c.power(wait=60); seen.append(r); want = ("DOOR",) if usual and i == 0 else ("BLUERETRO",); ok(r in want, f"{v} {l[0]}, power-on {i + 1}: {r} instead of {want}", log); same(f"{l[0]}, power-on {i + 1}", before)
    with lock: print("      ", v, f"{l[0]}:", *seen, flush=True)
    if not l[7]: return
    for state in (NEVER, 2):                            # new: the 4 bytes; confirmed: only an erase makes it void
        for cut in range(4):
            c.f[:] = start; c.f[at + 24:at + 28] = struct.pack("<I", state); c.orders(cut=0, how=cut); was = bytes(c.f); name = f"{l[0]}, {'erase' if state == 2 else 'the 4 bytes'}, cut {cut}"
            r, log = c.power(wait=60); ok(r == "CUT", f"{v} {name}: {r}", log); c.orders(); seq(c, f"{v} {name}", (["DOOR"] if usual and entry_stands(c, at) else []) + ["BLUERETRO"] * 2); same(name, was)
def entry_stands(c, at): q, st, crc = struct.unpack_from("<I", c.f, at)[0], *struct.unpack_from("<II", c.f, at + 24); return q != NEVER and st not in (3, 4) and crc == struct.unpack("<I", entry(q)[28:])[0]

mode, jobs, vs = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
if mode == "look":
    for v in vs:
        c = Chip(v); c.orders(); r, l = c.power(wait=15, raw=True); print(v, l[-6000:]); c.f[0xD000:0xF000] = b"\xff" * 0x2000; print(v, "BLUERETRO ALONE", c.power(wait=8, raw=True)[1][-3000:])
    sys.exit()
if mode == "probe":
    for v in vs:
        c = Chip(v); c.orders(PROBE); t = time.time(); r, l = c.power(wait=200); print(v, r, f"{time.time() - t:.0f} s of real time"); print("\n".join(x for x in l.splitlines() if x.startswith("##")))
    sys.exit()
if mode == "alone":                         # BlueRetro by itself, on each part of what makes a chip of revision 1.0: E efuse, D date register, R ROM
    def alone(v):
        c = Chip(v); c.f[0xD000:0xF000] = b"\xff" * 0x2000; r, l = c.power(wait=20, raw=True); open(f"/o/alone-{v}.log", "w").write(l)
        with lock: print(v, r, re.findall(r"Chip rev:[^\x1b\r\n]*|Guru[^\r\n]*|abort[^\r\n]*|assert failed[^\r\n]*|# [^\r\n]* system : \d|Backtrace[^\r\n]*|cpu_start: [^\x1b\r\n]* mode", l)[:8], flush=True)
    with ThreadPoolExecutor(jobs) as p: list(p.map(alone, vs))
    sys.exit()
if mode == "table":                         # table 6 v1.6.3 with|without (an MD5 at the end of the table): why BlueRetro stopped in "foreign table, cut 2, power-on 2"
    v = vs[0]; both = {"without": (False,), "with": (True,)}[vs[1]]; spin = lambda: subprocess.Popen(["sh", "-c", "while :; do :; done"])
    for md5 in both:               # BlueRetro all by itself: no Door, no start entry, no power cut, nothing of ours has run
        def by(i):
            c = seller(v, md5); c.f[0x9000:0xB000] = b"\xff" * 0x2000; c.f[DOOR:0x310000] = b"\xff" * (0x310000 - DOOR); return lives(c)
        with ThreadPoolExecutor(2) as p: a = list(p.map(by, range(6)))
        print("BlueRetro all by itself, table", "with MD5:" if md5 else "without MD5:", [x for x, _ in a], [re.findall(r"assert failed[^\r\n]*|Guru[^\r\n]*", l)[:1] for _, l in a][:2], flush=True); ok([x for x, _ in a] == ["BLUERETRO" if md5 else "NO TABLE"] * 6, f"by itself, MD5 {md5}: {[x for x, _ in a]}")
    for md5 in both:
        def one(i):
            c = seller(v, md5); before = bytes(c.f); c.orders(cut=0, how=2); r, l = c.power(); cut = bytes(c.f); c.orders(); r1, l1 = c.power(); r2, l2 = c.power(); back = bytes(c.f); r3, l3 = lives(c)
            same = {n: back[a:b] == before[a:b] for n, a, b in (("bootloader", 0, 0x8000), ("table", 0x8000, 0x9000), ("BlueRetro", 0x10000, DOOR), ("the rest", 0xB000, 0x10000), ("Door and slot 2", DOOR, 0x310000))}
            return r, r1, r2, r3, all(same.values()), same, cut[0x9000:0x9020].hex() + " / " + cut[0xA000:0xA020].hex(), back[0x9000:0x9020].hex() + " / " + back[0xA000:0xA020].hex(), l2
        for load in (False, True):
            ps = [spin() for _ in range(2 * (os.cpu_count() or 2))] if load else []
            with ThreadPoolExecutor(jobs if load else 1) as p: a = list(p.map(one, range(20)))
            for x in ps: x.kill()
            print("cut 2, table", "with MD5," if md5 else "without MD5,", f"20 times {'under load' if load else 'alone'}:"); [print("      ", n, "times", k) for k, n in {k: [x[:5] for x in a].count(k) for k in [x[:5] for x in a]}.items()]
            print("       start entries after the cut:", {x[6] for x in a}, "\n       and two power-ons later:", {x[7] for x in a}, flush=True)
            for x in a:
                if x[2] == "PANIC": print("       second power-on:", re.sub(r"\s+", " ", x[8])[-330:], flush=True)
            ok(all(x[4] for x in a), f"MD5 {md5}, load {load}: something else changed: {[x[5] for x in a if not x[4]][:1]}"); ok(all(x[0] == "CUT" and x[3] == ("BLUERETRO" if md5 else "NO TABLE") for x in a), f"MD5 {md5}, load {load}"); md5 and ok(all(x[1] == x[2] == "BLUERETRO" for x in a), f"with MD5, load {load}")
    print(f"{checks[0]} checks, {len(fails)} failed"); sys.exit(bool(fails))
work = []
if mode in ("layouts", "odd"):              # odd: only the unusual ones and without cuts, also for the real first program; the table at 0xA000 only with the one bootloader that moved() knows
    work = [(lambda v, l=l: layout(v, l[:7] + (l[7] and mode != "odd",)), v) for v in vs for l in LAYOUTS if (l[2] == 0x8000 or v == "v25.04") and (mode != "odd" or l[1:6] != LAYOUTS[0][1:6])]
    if mode != "odd" and os.path.exists("/hw2.zip"): z = zipfile.ZipFile("/hw2.zip"); h = [z.read(next(n for n in z.namelist() if n.endswith(e))) for e in ("bootloader.bin", "partition-table.bin", "hw2_saturn.bin")]; work.append((lambda v: layout(v, ("BlueRetro for the other board",) + LAYOUTS[0][1:], h), "v25.04"))
    vs = []
for i, v in enumerate(vs):
    work += [(first, v), (life, v), (damaged, v), (rollback, v), (updated, v)]
    if mode == "full":
        work += [(foreign, v), (runs_on, v), (gate, v), (lambda v: cuts(Chip(v), NOTHING, f"{v} first start", 2, [1, 0]), v), (lambda v: cuts(Chip(v), KEEP, f"{v} first start and keep", 7, [1, 3]), v)]
        work += [(lambda v, t=t, n=n: cuts(kept(v), t, f"{v} {n}", 7, [1, int(t != NOTHING)]), v) for t, n in ((NOTHING, "a kept start"), (CONFIRM, "confirm"), (ASK, "ask"), (BACK, "back"))]
        work += [(lambda v, k=k, s=s, b=b: broken(v, k, s, b), v) for k in (1, 2) for s in (1, 2, 3, 9) for b in (False, True) if b or s != 3]
t = time.time()
def safe(w):
    try: w[0](w[1])
    except Exception as e: ok(False, f"{w}: {type(e).__name__} {e}")
with ThreadPoolExecutor(jobs) as p: list(p.map(safe, work))
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - t:.0f} s"); sys.exit(bool(fails))
