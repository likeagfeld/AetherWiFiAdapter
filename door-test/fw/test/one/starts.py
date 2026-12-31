# SPDX-License-Identifier: GPL-3.0-only
"""starts.py friend|user [before] [short] [loop] [call] [slots] [real]: when a start of the full firmware counts as good (dg_one.c), with the stand-in fw/testone. friend: the Door beside a
BlueRetro release, after three failed starts the Door comes. user: the rehearsal's places and the chooser, after three starts 0.2.0 comes. All seconds count from the power.
before: the stand-in with the component as it was (test/one/before): green only when exactly the checks fail that have to."""
import sys; BEFORE = "before" in sys.argv; WHO, TODO, did = sys.argv[1], [a for a in sys.argv[2:] if a != "before"] or ["short", "loop", "call"] + ["slots"] * (sys.argv[1] == "friend"), []       # drive.py has a PARTS of its own
src = open("/t/test/rehearse/rh.py" if WHO == "user" else "/t/test/one/two.py").read(); sys.argv = ["starts.py", "none"]
exec(src.split('\nif "home" in STEPS')[0] if WHO == "user" else src.split('\nstep("two slots: settings')[0])
NO_CONFIRM, NET, ONLINE, NEVER_HOME, CRASH_15, CALL_TO_18 = 1, 16, 256, 1024, 2048, 4096; OFF = NET | NEVER_HOME
def words(c): return [w for w in struct.unpack("<1024I", c.f[COUNT:COUNT + 4096]) if w != NEVER]
def on(c, secs, todo=None, until=None):
    """power for so many seconds, whatever happens; until: or up to this line"""
    if todo is not None: c.orders(todo)
    open(c.path, "wb").write(c.f); t0 = time.time()
    p = subprocess.Popen(["qemu-system-xtensa", "-drive", "file=/tmp/efuse.bin,if=none,format=raw,id=efuse", "-global", "driver=nvram.esp32.efuse,property=drive,value=efuse", "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true",
        "-nographic", "-machine", "esp32", "-m", "4M", "-global", "driver=esp32.gpio,property=strap_mode,value=0x12", "-drive", f"file={c.path},if=mtd,format=raw", "-nic", "user,model=open_eth"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = [""]; threading.Thread(target=lambda: [log.__setitem__(0, log[0] + x.decode("latin-1")) for x in iter(lambda: os.read(p.stdout.fileno(), 4096), b"")], daemon=True).start()
    while time.time() - t0 < secs and not (until and re.search(until, log[0])): time.sleep(0.02)
    p.kill(); p.wait(); c.f = bytearray(open(c.path, "rb").read()); return log[0]
RUNS = r"##ONE runs|##DOOR UP|##DOOR why|# [A-Z][a-z]+(?: \w+)? system : \d"
def ran(l): return ["FULL" if "ONE" in x else "DOOR" if "DOOR" in x else "BLUERETRO" for x in re.findall(RUNS, l)] or (["HOME"] if re.search(r"Project name: +aether-wifi-adapter[\r\n\x1b]", l) else ["nothing"])
def ready():
    """the stand-in installed and kept, its count empty but for what is written here"""
    if WHO == "friend":
        g = Chip("v1.8.3"); do(g, KEEP, "DOOR", "keep"); g.f[FULL:0x308000] = prog + b"\xff" * (0x308000 - FULL - len(prog)); g.f[0x308000:0x30E000] = b"\xff" * 0x6000; return g
    img = open(R + "two-rh.bin", "rb").read(); g = Ad(); g.ble(); g.orders(OFF); L = Live(g); L.up(); S.update(list=sign(img), image=img, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}", L.log); L.says("##ONE runs"); time.sleep(14); L.off(); print("       kept:", [hex(w) for w in words(g)]); return g
def row(args):
    secs, n = args; c = good.copy(); web = []
    for i in range(n):
        l = on(c, secs, OFF); r = ran(l); web += re.findall(r"##WEB \d+ at (\d+) ms", l); ok(r == ["FULL"], f"router off, {secs} s, start {i + 1}: {r}, count {[hex(w) for w in words(c)[-6:]]}", l)
        if r != ["FULL"]: break
    if secs == 25: st = [int(x) for x in re.findall(r"##STACK (\d+)", l)]; ok(st and st[0] > 1000, f"the main task's stack after the note: {st}", l); print("       the main task's stack after the note, bytes never used:", st)
    print(f"       router off, {secs} s each: {i + 1} starts, the last one {r}, page up at {web[:3]} ms, count {[hex(w) for w in words(c)[-4:]]}", flush=True)
def real(img, name, secs, n):
    """the real full firmware with the quiet WiFi driver: n starts in a row"""
    c = name[1]; first = ""
    for i in range(n):
        l = on(c, secs, 0); first = first or l; r = "FULL" if re.search(r"Project name: +aether-wifi-adapter" + ("-one" if WHO == "user" else "") + r"[\r\n\x1b]", l) and "##DOOR" not in l else ran(l)[0]; bad = re.findall(r"Guru[^\r\n]*|abort\(\)[^\r\n]*|assert failed[^\r\n]*", l)
        ok(r == "FULL" and not bad, f"{name[0]}, {secs} s, start {i + 1}: {r} {bad[:1]}", l)
        if r != "FULL" or bad: break
    print(f"       {name[0]}, {secs} s each: {i + 1} starts, the last one {r}"); print("         ", "\n          ".join(re.sub(r"\x1b\[[\d;]*m", "", x) for x in re.findall(r"[^\r\n]*(?:set-up mode|joining the|this version|this start|firmware in|uploads go|NOT NOTED)[^\r\n]*", first)), flush=True); return l
if TODO == ["real"]:
    q = open("/o/quiet/" + ("rh" if WHO == "user" else "one") + ".bin", "rb").read()
    if WHO == "friend":
        step("the real full firmware, two slots, on trial after an update: it notes itself, once"); b = bytearray(open("/o/rh/home-0.2.0.bin", "rb").read()); b[0x10000:0x1F0000] = q + b"\xff" * (0x1E0000 - len(q)); b[0x1F0000:0x1F0000 + 0x1E0000] = b[0x10000:0x1F0000]; b[0xD000:0xF000] = entry(1, 0) + b"\xff" * 0x1FE0
        c = Two.__new__(Two); c.path = "/tmp/realtwo.bin"; c.f = b; l = real(q, ("two slots, set-up mode", c), 32, 1); st = struct.unpack_from("<I", c.f, 0xD018)[0]; ok(l.count("this version is good") == 1 and "NOT NOTED" not in l and st == 2, f"noted once, state {st}", l); real(q, ("two slots, set-up mode, again", c), 15, 5)
        step("the real full firmware beside the Door, no WiFi saved: its own note after 20 s"); g = Chip("v1.8.3"); do(g, KEEP, "DOOR", "keep"); g.f[FULL:0x308000] = q + b"\xff" * (0x308000 - FULL - len(q)); g.f[0x308000:0x30E000] = b"\xff" * 0x6000
        c = g.copy(); ex = ThreadPoolExecutor(2); a = ex.submit(real, q, ("beside the Door, set-up mode", c), 32, 20); d = ex.submit(real, q, ("beside the Door, set-up mode, short", g.copy()), 15, 20); l = a.result(); d.result(); ok(l.count("this version is good") == 1 and "NOT NOTED" not in l and words(c)[-1] == 0, f"its own note, count {[hex(w) for w in words(c)[-4:]]}", l)
    else:
        step("the real full firmware through the Door, with a home network that is off"); g = Ad(); g.ble(); g.orders(0); L = Live(g); L.up(); S.update(list=sign(q), image=q, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}", L.log); L.says(r"joining the saved home network", 90); time.sleep(14); L.off()
        with ThreadPoolExecutor(3) as ex: list(ex.map(lambda s: real(q, ("router off", g.copy()), s, 20), (12, 15, 25)))
        c = g.copy(); r = [bool(re.search(r"Project name: +aether-wifi-adapter-one", on(c, 5))) for _ in range(3)] + [ran(on(c, 30))]; print("       three times 5 s, then on:", r); ok(r == [True] * 3 + [["HOME"]], f"three short starts: {r}")
    print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
good = ready()
if "short" in TODO:
    did.append("short")
    step("the router is off: twenty starts in a row stay in the games")
    with ThreadPoolExecutor(3) as ex: list(ex.map(row, ((12, 20), (15, 20), (25, 20))))
    step("five seconds each: that is the way home"); c = good.copy(); r = [ran(on(c, 5, OFF)) for _ in range(3)] + [ran(on(c, 30, OFF))]; print("      ", r); ok(r == [["FULL"]] * 3 + [["DOOR" if WHO == "friend" else "HOME"]], f"three short starts: {r}")
    step("no page: such a start is not good, however long"); c = good.copy(); r = [ran(on(c, 20, NEVER_HOME)) for _ in range(4)]; print("      ", r); ok(r == [["FULL"]] * 3 + [["DOOR"]], f"no page: {r}")
if "loop" in TODO:
    did.append("loop")
    step("a firmware that crashes 15 s after every start"); c = good.copy(); l = on(c, 75, OFF | CRASH_15); r = ran(l); print("       75 s on:", r, "crashes", l.count("##CRASH"), "count", [hex(w) for w in words(c)[-6:]]); ok(l.count("##CRASH") >= 4 and set(r) == {"FULL"}, f"it starts again and again by itself: {r}", l)
    r = [ran(on(c, 5)) for _ in range(3)] + [ran(on(c, 30))]; print("       three times 5 s, then on:", r); ok(r == [["FULL"]] * 3 + [["DOOR" if WHO == "friend" else "HOME"]], f"out of the loop: {r}")
if "call" in TODO:
    did.append("call")
    step("a call is on when the time comes: nothing is written before it ends"); c = good.copy(); n = len(words(c)); l = on(c, 16, OFF | CALL_TO_18); w = words(c); print("       off at 16 s, in the call:", [hex(x) for x in w[n:]]); ok(w[n:] == [0xFFFF0000], f"written during the call, or not counted: {[hex(x) for x in w[n:]]}", l)
    l = on(c, 23, OFF | CALL_TO_18); w = words(c); print("       off at 23 s, after the call:", [hex(x) for x in w[n:]]); ok(w[n + 1:] == [0], f"noted after the call: {[hex(x) for x in w[n:]]}", l)
    step("the firmware itself notes it first, then a call: no second write"); c = good.copy(); n = len(words(c)); l = on(c, 23, NET | ONLINE); ok("##NOTED 0 try 1, now on trial 0" in l and words(c)[n:] == [0], f"count {[hex(x) for x in words(c)[n:]]}", l)
if "slots" in TODO:
    did.append("slots")
    step("two slots: there only the firmware itself says so"); c = Two(); size = len(prog); c.orders(2 | OFF, how=size); l = on(c, 25); st = re.findall(r"##ONE runs (\S+) here 0 \(0\) state (\d+)", l); st2 = re.findall(r"##ONE runs (\S+) here 0 \(0\) state (\d+)", on(c, 20, OFF)); print("      ", st, st2); ok(st[-1:] == [("ota_1", "1")] and "##TRIAL 1" in l and st2[-1:] == [("ota_0", "2")], f"on trial for 20 s with its page up, then the slot before: {st} {st2}", l)
ok(did == TODO and checks[0] > 5, f"every part asked for has run: {did} of {TODO}, {checks[0]} checks")
if BEFORE:
    # a start is never noted: three, and the Door comes. The user's adapter has one start on its count from "keep" already, so there the short ones and those without a page end one earlier
    must = ["router off, 12 s", "router off, 15 s", "router off, 25 s", "the main task's stack", "it starts again and again", "out of the loop", "noted after the call", "count "] + ["three short starts", "no page"] * (WHO == "user")
    odd = [f for f in fails if not any(f.startswith(m) for m in must)]; miss = [m for m in must if not any(f.startswith(m) for f in fails)]; print("       as it was:", len(fails), "checks failed; expected but good:", miss, "; not expected:", odd); fails[:] = odd + miss
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
