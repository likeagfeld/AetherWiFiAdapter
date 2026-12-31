# SPDX-License-Identifier: GPL-3.0-only
"""rh.py [STEP...]: the rehearsal file on the emulated chip, beside the real 0.2.0 with its own bootloader and table, exactly as they are on the
user's adapter (slot 1 confirmed, an older firmware in slot 2). Every power-on compares bootloader, table, settings and slot 1 byte for byte."""
import os, struct, sys, zlib, random
STEPS = sys.argv[1:] or ["home", "times", "crash", "states", "session", "install", "life", "ota", "real", "cuts"]
sys.argv = ["drive.py", "v1.8.3"]; src = open("/t/test/door/drive.py").read().split("\ndef whole(")[0]
src = src.replace('open("/t/test/qemu/run.py").read()', 'open("/t/test/qemu/run.py").read().replace("DOOR, FULL, COUNT, ORDERS = 0x110000, 0x1D0000, 0x30E000, 0x3FF000", "DOOR, FULL, COUNT, ORDERS = 0x130000, 0x2A0000, 0x3CE000, 0x3D7000")')
exec(src); os.environ["IMG"] = IMG; NAME = "aether-wifi-adapter-one"
R = "/o/rh/"; FLOOR, SLOT2, OD, HOMES, STORE = 0x130000, 0x1F0000, 0x3D0000, 0x3D6000, 0x3D8000
base = open(R + "home-0.2.0.bin", "rb").read(); chooser = open(R + "chooser-test.bin", "rb").read(); thedoor = open(R + "door-test.bin", "rb").read()
HOMESAY = r"Project name: +aether-wifi-adapter[\r\n\x1b]"
def pad(b, n): return b + b"\xff" * (n - len(b))
def wifi(ssid, pw): w = b"AETHWIFI" + bytes([len(ssid), len(pw)]) + ssid.ljust(32, b"\0") + pw.ljust(64, b"\0"); return pad(w + struct.pack("<I", zlib.crc32(w)), 4096)
def sent(): n = (len(thedoor) + 4095) // 4096 * 4096; return pad(thedoor, n) + wifi(b"home net", b"correct horse")
class Ad(Chip):
    """the adapter after the web upload of the chooser"""
    d1, d2 = 0xD000, 0xE000                     # the start entries: slot 1's, slot 2's
    def __init__(self, firm=base, img=chooser):
        with lock: Chip.n += 1; self.path = f"/tmp/ad{os.getpid()}-{Chip.n}.bin"
        self.rev1 = ""; f = bytearray(firm); rnd = random.Random(5); f[0x3D0000:0x400000] = b"\xff" * 0x30000
        for a, b in ((0x9000, 0xD000), (0x1F0000, 0x3D0000)): f[a:b] = rnd.randbytes(b - a)         # settings we must not touch; an older firmware
        f[0xD000:0xE000] = pad(entry(3, 2), 4096); f[0xE000:0xF000] = pad(entry(2, 2), 4096); self.f = f; self.first = bytes(f); self.upload(img)
    def copy(self): c = Chip.copy(self); c.d1, c.d2 = self.d1, self.d2; return c        # still a plain Chip, but one that same() can look at
    def upload(self, img=chooser):
        self.f[SLOT2:SLOT2 + len(img)] = img; e = (SLOT2 + len(img) + 4095) // 4096 * 4096; self.f[SLOT2 + len(img):e] = b"\xff" * (e - SLOT2 - len(img))
        live = struct.unpack_from("<I", self.f, self.d1)[0]; self.f[self.d2:self.d2 + 4096] = pad(entry(live + 1, 0), 4096)
    def ble(self, img=None): i = img or sent(); self.f[FLOOR:SLOT2] = pad(i, SLOT2 - FLOOR); self.f[OD:OD + 4096] = pad(entry(1), 4096)
    def full(self, img=None): i = img or fullimg; self.f[FULL:0x3C8000] = pad(i, 0x3C8000 - FULL)
    def same(self, name):
        for a, b, w in ((0, 0x9000, "bootloader, table"), (0x9000, 0xD000, "our settings"), (self.d1, self.d1 + 4096, "slot 1's start entry"), (0xF000, FLOOR, "radio data and slot 1")):
            ok(self.f[a:b] == self.first[a:b], f"{name}: {w} CHANGED")
    def power(self, wait=45, past=(), more=0, real=False, short=False, off=None):
        """until something says who it is; more: seconds it stays on after that. Returns (who, log)"""
        before = bytes(self.f[self.d2:self.d2 + 4096]); open(self.path, "wb").write(self.f); t0 = time.time(); self.took = {}
        p = subprocess.Popen(["qemu-system-xtensa", "-drive", "file=/tmp/efuse.bin,if=none,format=raw,id=efuse", "-global", "driver=nvram.esp32.efuse,property=drive,value=efuse", "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true",
            "-nographic", "-machine", "esp32", "-m", "4M", "-global", "driver=esp32.gpio,property=strap_mode,value=0x12", "-drive", f"file={self.path},if=mtd,format=raw", "-nic", "user,model=open_eth"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = [""]; threading.Thread(target=lambda: [log.__setitem__(0, log[0] + x.decode("latin-1")) for x in iter(lambda: os.read(p.stdout.fileno(), 4096), b"")], daemon=True).start()
        end, what = time.time() + wait, "silent"
        while not off and time.time() < end and what == "silent":
            time.sleep(0.05); m = [(t.start(), k) for k, r in (("HOME", HOMESAY), ("BLUERETRO", BR), ("DOOR", "##DOOR UP"), ("FULL", r"##DONE FULL -?\d+"), ("CUT", "##CUT"), ("STAGE", r"##STAGE \d \w+")) + ((("REAL DOOR", r"Aether Door [^\r\n]*[\r\n]"), ("REAL FULL", r"Project name: +aether-wifi-adapter-one")) if real else ()) + ((("STARTED", r"##CHOOSER go [12][^\r\n]*[\r\n]"),) if short else ()) if k not in past for t in [re.search(r, log[0])] if t]
            if m: what = min(m)[1]
        if off:                                                     # (what counts from, seconds): the power goes so long after that
            while time.time() < end:
                for k, r in (("counted", "##CHOOSER go"), ("program", r"##CHOOSER go[^\r\n]*[\s\S]*?(?:cpu_start: |app_init: |##DOOR UP)")):
                    if k not in self.took and re.search(r, log[0]): self.took[k] = round(time.time() - t0, 1)
                if (0 if off[0] == "power" else self.took.get(off[0], 1e9)) + off[1] <= time.time() - t0: break
                time.sleep(0.02)
        time.sleep(more); p.kill(); p.wait(); self.f = bytearray(open(self.path, "rb").read()); os.unlink(self.path)
        if re.search(HOMESAY, log[0]): self.first = self.first[:0x9000] + bytes(self.f[0x9000:0xD000]) + self.first[0xD000:]        # these are 0.2.0's own to write
        now = bytes(self.f[self.d2:self.d2 + 4096]); ok(now[:24] == before[:24] and now[28:] == before[28:], "power-on: more than the 4 state bytes of slot 2's start entry CHANGED")
        self.same("power-on"); return what, log[0]
BR = r"# [A-Z][a-z]+(?: \w+)? system : \d"; fullimg = open(R + "one-test.bin", "rb").read()
def want(c, who, name, **k): r, l = c.power(**k); ok(r in (who if isinstance(who, tuple) else (who,)), f"{name}: {r} instead of {who}", l); print("      ", name, "->", r, re.findall(r"##CHOOSER[^\r\n]*|at \d+ ms", l), [hex(x) for x in homes(c) if x != NEVER], "" if r in (who if isinstance(who, tuple) else (who,)) else state(c), flush=True); return l
def state(c): return "START ENTRIES seq/state: ours " + ", ".join("%x/%x" % (struct.unpack_from("<I", c.f, a)[0], struct.unpack_from("<I", c.f, a + 24)[0]) for a in (0xD000, 0xE000)) + "; BlueRetro's " + ", ".join("%x/%x" % (struct.unpack_from("<I", c.f, a)[0], struct.unpack_from("<I", c.f, a + 24)[0]) for a in (OD, OD + 4096)) + "; the Door's counter " + " ".join("%x" % x for x in struct.unpack_from("<12I", c.f, COUNT))
def homes(c): return struct.unpack("<8I", c.f[HOMES:HOMES + 32])
def well(c, name): h = [w for w in homes(c) if w != NEVER]; ok(h and h[-1] == 0, f"{name}: did not say it went well: {[hex(x) for x in h]}")        # this start's own word: the ones before may be starts that were cut short on purpose
def hook(c, name, who=None, shorts=3):
    """the way home by hand: three short power-ons, whatever runs, then on. Short: off 2 s after the chooser started something (a person needs less
    than the 10 s after which that program says it is well; the emulated chip can need longer than that until it shows who it is)"""
    n = 0                                               # starts the chooser counted: a Door that gives up after six starts restarts the chip once by itself, so home can come one switch earlier, never later
    for i in range(shorts): n += want(c, ("STARTED", "HOME") if n >= 3 else "STARTED", f"{name}, short start {i + 1}", short=True, more=2).count("##CHOOSER go")
    want(c, "HOME", f"{name}, the next one"); want(c, "HOME", f"{name}, and it stays"); ok(c.f[c.d1:c.d1 + 4096] == c.first[c.d1:c.d1 + 4096], f"{name}: entry")

if "home" in STEPS:
    step("0.2.0 alone, then with the chooser in slot 2"); c = Ad(); c.f[0xE000:0xF000] = pad(entry(2, 2), 4096); want(c, "HOME", "before anything")
    c = Ad(); want(c, "BLUERETRO", "first start", more=13); well(c, "BlueRetro"); ok(set(c.f[STORE:]) != {255}, "BlueRetro made its own settings")
    for i in range(3): want(c, "BLUERETRO", f"long start {i + 2}", more=13)
    step("the way home, twice"); hook(c, "first visit", "BLUERETRO"); c.upload(); want(c, "BLUERETRO", "second visit", more=13); hook(c, "second visit", "BLUERETRO")
if "times" in STEPS:
    step("how long is short")
    for who, make in (("BlueRetro", lambda: Ad()), ("the Door", lambda: (lambda c: (c.ble(), c)[1])(Ad()))):
        for ref in ("power", "counted"):
            for secs in (1, 2, 5, 9):
                c = make()
                for i in range(3): r, l = c.power(off=(ref, secs)); print("      ", who, "off", secs, "s after", ref, i + 1, "-> real seconds from the power to", c.took, [hex(x) for x in homes(c) if x != NEVER], flush=True)
                r, l = c.power(); ok(r == "HOME", f"{who}, three times off {secs} s after {ref}: {r}", l); r, l = c.power(); ok(r == "HOME", f"{who}, {secs} s after {ref}: it stays: {r}", l)
        c = make()                                      # 11 s after the program's own start: a normal start, it does not count
        for i in range(4): r, l = c.power(off=("program", 11)); h = [hex(x) for x in homes(c) if x != NEVER]; print("      ", who, "off after 11 s", i + 1, c.took, h, flush=True); well(c, f"{who}, 11 s, {i + 1}")
        r, l = c.power(); ok(r != "HOME", f"{who}, four times 11 s: {r}", l)
if "crash" in STEPS:
    step("a chooser that crashes or hangs before or after its work")
    for st in (1, 2):
        for kind in (1, 2):
            c = Ad(); c.orders(stage=st, kind=kind); r, l = c.power(); ok(r == "STAGE", f"stage {st}: {r}", l)
            for i in range(5):
                r, l = c.power(past=("STAGE",) if kind == 1 else ()); print("       stage", st, "crash" if kind == 1 else "hang", "power-on", i + 2, "->", r)
                if r == "HOME": break
            ok(r == "HOME", f"stage {st} kind {kind}: not home after {i + 2} power-ons: {r}", l); want(c, "HOME", "stays")
if "states" in STEPS:
    step("start entries as a power cut inside our bootloader leaves them, damaged files, a firmware that is too long")
    for name, f in (("entry erased", lambda c: c.f.__setitem__(slice(0xE000, 0xF000), b"\xff" * 4096)), ("entry half erased", lambda c: c.f.__setitem__(slice(0xE000, 0xE010), b"\xff" * 16)),
                    ("on trial already", lambda c: c.f.__setitem__(slice(0xE000, 0xF000), pad(entry(4, 1), 4096))), ("given up", lambda c: c.f.__setitem__(slice(0xE000, 0xF000), pad(entry(4, 4), 4096))),
                    ("chooser damaged", lambda c: c.f.__setitem__(SLOT2 + 0x30000, c.f[SLOT2 + 0x30000] ^ 1)), ("upload cut", lambda c: c.f.__setitem__(slice(SLOT2 + 0x50000, SLOT2 + 0xA0000), b"\xff" * 0x50000))):
        c = Ad(); f(c); want(c, "HOME", name); want(c, "HOME", name + ", stays")
    n = 0x130000 - 0x10000 + 4096; b = bytearray(base); c = Ad()                      # slot 1 reaches the Door's place: one more part in its image, with the right sums
    img = bytearray(c.f[0x10000:0x10000 + 1176416]); end = len(img) - 32; o = 24
    for _ in range(img[1]): o += 8 + struct.unpack_from("<I", img, o + 4)[0]
    x = img[end - 1]; more = b"\0" * ((n - o - 8) & ~3); img = img[:o] + struct.pack("<II", 0, len(more)) + more; img[1] += 1; img += b"\0" * (15 - len(img) % 16) + bytes([x]); img[0:0] = b""; img += hashlib.sha256(img).digest()
    long = bytearray(base); long[0x10000:0x10000 + len(img)] = img; c = Ad(firm=long); l = want(c, "HOME", "0.2.0 made longer than its place", past=()); ok("why 6" in l, "the chooser says why", l)
if "session" in STEPS:
    # another valid firmware of ours was in slot 2, ran, and 0.2.0 came back: the entries as ESP-IDF leaves them, and that firmware is still there
    step("after other firmware in slot 2 and the way back to 0.2.0"); g = bytearray(base[0x10000:0x10000 + 0x1E0000]); o = 24
    for _ in range(g[1]): o += 8 + struct.unpack_from("<I", g, o + 4)[0]
    end = o + 16 - o % 16; g = g[:end]; g[48:80] = b"0.1.1".ljust(32, b"\0"); x = 0xEF; o = 24
    for _ in range(g[1]):
        n = struct.unpack_from("<I", g, o + 4)[0]
        for y in g[o + 8:o + 8 + n]: x ^= y
        o += 8 + n
    g[end - 1] = x; other = bytes(g) + hashlib.sha256(g).digest(); ok(SLOT2 + len(other) > FULL + 0x10000, "the other firmware reaches into the full firmware's place")
    AT = lambda l: re.findall(r"Loaded app from partition at offset (0x[0-9a-f]+)", l)[-1:]
    def after(name, one, two, swap=False, old=False):
        c = Ad(); c.d1, c.d2 = (0xE000, 0xD000) if swap else (0xD000, 0xE000); c.f[SLOT2:0x3D0000] = pad(other, 0x1E0000)
        c.f[c.d1:c.d1 + 4096] = pad(entry(*one), 4096); c.f[c.d2:c.d2 + 4096] = pad(entry(*two), 4096)
        if old: c.f[0x3D0000:0x400000] = random.Random(9).randbytes(0x30000)              # what an older BlueRetro kept there: our firmware never writes to it
        c.first = bytes(c.f); return c
    def visit(a):
        name, k = a; c = after(name, **k); l = want(c, "HOME", f"{name}: before", more=2); ok(AT(l) == ["0x10000"], f"{name}: 0.2.0 from slot 1: {AT(l)}", l); c.upload()
        want(c, "BLUERETRO", f"{name}: BlueRetro", more=13); well(c, name); hook(c, name); c.upload(); want(c, "BLUERETRO", f"{name}: second visit", more=13); well(c, name); return c
    c = after("it runs", (3, 2), (4, 2)); c.d1, c.d2 = c.d2, c.d1; l = want(c, "HOME", "the other firmware runs", more=2); ok(AT(l) == ["0x1f0000"] and "0.1.1" in l, f"from slot 2: {AT(l)}", l)
    # 0.2.0 is NOT the one that runs: then the upload goes over it, into slot 1. The adapter has to stay with the other firmware
    c.f[0x10000:0x10000 + len(chooser)] = chooser; c.f[0xD000:0xE000] = pad(entry(5, 0), 4096); c.first = bytes(c.f)
    for i in range(3): r, l = c.power(wait=60, more=2); ok(r == "HOME" and AT(l) == ["0x1f0000"], f"sent from the wrong firmware, start {i + 1}: {r} {AT(l)}", l)
    CASES = [("switched back", dict(one=(5, 2), two=(4, 2))), ("never confirmed", dict(one=(3, 2), two=(4, 4))), ("called bad", dict(one=(3, 2), two=(4, 3))), ("many changes, old data behind the slots", dict(one=(41, 2), two=(40, 2), old=True)),
             ("entries the other way round", dict(one=(9, 2), two=(8, 2), swap=True))]
    with ThreadPoolExecutor(int(os.environ.get("JOBS", 3))) as ex: cs = list(ex.map(visit, CASES))
    c = cs[3]; c.ble(); L = Live(c); j = L.up(); ok(j.get("ok") and j.get("blueretro") == "v25.04" and j.get("ssid") == "home net" and not j.get("full"), f"the Door, with the other firmware's rest in the full firmware's place: {j}", L.log)
    S.update(list=sign(fullimg), image=fullimg, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}"); L.says("##DONE FULL"); time.sleep(11); L.off(); c.same("kept"); want(c, "FULL", "next power-on", more=12); hook(c, "home after all of it")
if "install" in STEPS:
    step("the Door with the WiFi behind it, as BlueRetro's updater leaves it"); c = Ad(); want(c, "BLUERETRO", "BlueRetro", more=13); c.ble(); L = Live(c); j = L.up(); print("      ", j)
    ok(j.get("ok") and j.get("blueretro") == "v25.04" and j.get("ssid") == "home net" and not j.get("kept"), f"the Door: {j}", L.log); r = who(); ok(r and r.startswith(b"AETHER!1 "), f"network question: {r}"); time.sleep(11); L.off(); c.same("Door"); well(c, "Door")
    want(c, "BLUERETRO", "not kept: BlueRetro"); c.ble(); hook(c, "home from the Door's first starts", None) if 0 else None
    step("load the full firmware, keep, back by the page"); c.f[OD:OD + 8192] = b"\xff" * 8192; c.ble(); L = Live(c); L.up(); S.update(list=sign(fullimg), image=fullimg, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log)
    r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}"); L.says("##DONE FULL"); time.sleep(11); L.off(); c.same("kept"); well(c, "full")
    want(c, "FULL", "next power-on", more=12); do2 = c.orders(ASK); want(c, "FULL", "asked for the Door", more=12); c.orders(); L = Live(c); L.up(); r = L.ask("/api/back", b""); ok(r and r["ok"], f"back: {r}"); L.says(BR); time.sleep(11); L.off(); c.same("back"); want(c, "BLUERETRO", "back stays", more=12); hook(c, "home after all of it", "BLUERETRO")
if "life" in STEPS:
    step("home from the Door and from the full firmware"); c = Ad(); c.ble(); c.full(); L = Live(c); L.up(); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}"); L.says("##DONE FULL"); L.off(); want(c, "FULL", "kept", more=12)
    d = Ad(); d.f[:] = c.f; d.first = c.first; d.orders(CONFIRM); want(d, "FULL", "the full firmware says it is well", more=12); d.orders(); hook(d, "home from a full firmware that is well", "FULL")
    want(c, "FULL", "third start without its word"); l = want(c, "DOOR", "so the Door comes", more=12); ok(re.search(r"##DOOR UP .* start 5", l), "and says why: failed starts", l); hook(c, "home from there", "DOOR")
    c.upload(); want(c, "BLUERETRO", "the next visit begins with BlueRetro")
if "ota" in STEPS:
    step("BlueRetro's own updater calls: into the Door's place, nowhere else"); c = Ad(); i = sent(); c.f[FULL:FULL + len(i)] = i; c.f[ORDERS:ORDERS + 28] = struct.pack("<7I", 0x54534554, NEVER, 0, 0, 0, 20, len(i)); L = Live(c); L.says("##OTA done", 300); print("      ", re.findall(r"##OTA[^\r\n]*", L.log)); j = L.up()
    ok(j.get("ok") and j.get("ssid") == "home net", f"the Door after a real update: {j}", L.log); L.off(); c.same("update"); ok(c.f[FLOOR:FLOOR + len(thedoor)] == thedoor, "the Door is byte for byte the file")
if "real" in STEPS:
    # the files that go on the adapter. The emulated chip has no radio: each of them gets as far as that and crashes there, which is also the crash test
    step("the real files, as far as the radio"); I = lambda n: open(R + n, "rb").read(); kinds = lambda c, n: [c.power(real=True, more=12)[0] for _ in range(n)]
    c = Ad(img=I("chooser-real.bin")); l = want(c, "BLUERETRO", "real chooser and BlueRetro", more=15); ok("BTDM_INIT" in l, "BlueRetro gets to its radio", l); k = kinds(c, 4); print("       and then", k); ok(k[-1] == "HOME", f"BlueRetro crashes: home {k}")
    d = I("door-real.bin"); n = (len(d) + 4095) // 4096 * 4096; d = pad(d, n) + wifi(b"home net", b"correct horse")
    c = Ad(img=I("chooser-real.bin")); c.ble(d); r, l = c.power(real=True, more=3); ok(r == "REAL DOOR", f"real Door: {r}", l); ok("(revision 3.0) has not been tested" in l, "the real Door refuses this chip and says why", l); ok("osi_nvs_open fail" not in l and "Failed to deinit Wi-Fi" not in l, "a Door that refuses still starts its WiFi", l); print("      ", re.sub(r"\s+", " ", l[l.find("Aether Door"):])[:600]); k = kinds(c, 5); print("       and then", k); ok("HOME" in k and k[-1] == "HOME", f"the Door crashes: home {k}")
    step("the real full firmware through the test Door"); real = I("full-rh.bin"); c = Ad(); c.ble(); L = Live(c); L.up(); S.update(list=sign(real), image=real, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}")
    L.says(r"Project name: +aether-wifi-adapter-one", 90); time.sleep(5); L.off(); ok("osi_nvs_open fail" not in L.log, "the full firmware finds its settings when its WiFi starts", L.log); c.same("real full"); ok(c.f[FULL:FULL + len(real)] == real, "the full firmware is byte for byte the file"); print("      ", re.sub(r"\s+", " ", L.log[L.log.find("aether-wifi-adapter-one"):])[:200]); k = kinds(c, 6); print("       and then", k); ok("HOME" in k, f"the full firmware crashes: home {k}")
if "window" in STEPS:
    step("the Card Manager's own calls, with the rehearsal's full firmware"); real = open(R + "full-rh.bin", "rb").read(); c = Ad(); c.ble(); L = Live(c); L.up()
    r = L.give(sign(real, project="aether-wifi-adapter"), real); ok(r and not r.startswith("no answer"), f"the other set's firmware is refused with a reason: {r}"); print("     the other set's:", r)
    r = L.give(sign(real), real, lost=(3, 9)); ok(r is None, f"window: {r}", L.log); L.says(r"Project name: +aether-wifi-adapter-one", 90); time.sleep(3); L.off(); c.same("window"); ok(c.f[FULL:FULL + len(real)] == real, "window: byte for byte the file")
GROUPS = [x.split(":") for x in STEPS if x.startswith("cuts")]        # cuts, or cuts:GROUP:FIRST-LAST write, so that no run is too long
if GROUPS:
    step("a power cut at every write of the chooser")
    def state_new(): return Ad()
    def state_door(): c = Ad(); c.ble(); return c
    def state_home(): c = Ad(); c.ble(); c.f[HOMES:HOMES + 12] = struct.pack("<3I", *[0xFFFF0000] * 3); return c
    def state_odd(): c = Ad(); c.f[HOMES:HOMES + 4096] = random.Random(1).randbytes(4096); return c
    def cuts(a):
        (name, make, whos), ops = a; done = []
        for op in ops:
            for how in (0, 1, 2, 3):
                c = make(); c.orders(cut=0x200 + op, how=how); r, l = c.power()
                if r != "CUT": done.append(op); break
                c.orders(); r, l = c.power(); ok(r in whos, f"{name}, cut {op}/{how}: {r}", l)
                for i in range(2): r2, l = c.power(); ok(r2 in ("HOME", "BLUERETRO", "DOOR"), f"{name}, cut {op}/{how}, later: {r2}", l)
                for i in range(6):                      # and home is always in reach
                    r3, l = c.power()
                    if r3 == "HOME": break
                ok(r3 == "HOME", f"{name}, cut {op}/{how}: home not reached", l)
            else: continue
            break
        print("      ", name, ": writes", ops[0], "to", (done[0] if done else ops[-1] + 1) - 1, "cut four ways;", "no write after these" if done else "more may follow", flush=True); (ok(True, "") if done or ops[-1] < 11 else ok(False, f"{name}: more than 12 writes"))
    ALL = (("BlueRetro", state_new, ("BLUERETRO", "HOME")), ("Door", state_door, ("DOOR", "HOME")), ("going home", state_home, ("HOME",)), ("odd counter", state_odd, ("BLUERETRO", "HOME")))
    WORK = [(g, range(12)) for g in ALL] if GROUPS[0][1:] == [] else [(ALL[int(g)], range(int(o.split("-")[0]), int(o.split("-")[1]) + 1)) for _, g, o in GROUPS]
    with ThreadPoolExecutor(int(os.environ.get("JOBS", 4))) as ex: list(ex.map(cuts, WORK))
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); [print(" -", x) for x in fails]; os._exit(bool(fails))
