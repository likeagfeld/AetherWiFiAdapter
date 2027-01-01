# SPDX-License-Identifier: GPL-3.0-only
"""starts.py friend|user [before] [short] [loop] [call] [slots] | real | alone | at (friend only: the console's lines for the way back, answered by the real full firmware): when a start of the full firmware counts as good (dg_one.c), with the stand-in fw/testone. friend: the Door beside a
BlueRetro release, after three failed starts the Door comes. user: the rehearsal's places and the chooser, after three starts 0.2.0 comes. All seconds count from the power.
before: the stand-in with the component as it was (test/one/before): green only when exactly the checks fail that have to."""
import re, sys; BEFORE = "before" in sys.argv; WHO, TODO, did = sys.argv[1], [a for a in sys.argv[2:] if a != "before"] or ["short", "loop", "call"] + ["slots"] * (sys.argv[1] == "friend"), []       # drive.py has a PARTS of its own
src = open("/t/test/rehearse/rh.py" if WHO == "user" else "/t/test/one/two.py").read(); sys.argv = ["starts.py", "none"]
if TODO in (["real"], ["alone"], ["at"]): src = re.sub(r"prog = open.*", "", src, count=1)        # two.py's stand-in: the real firmware's job has none, and needs none
exec(src.split('\nif "home" in STEPS')[0] if WHO == "user" else src.split('\nstep("two slots: settings')[0])
NO_CONFIRM, NET, ONLINE, NEVER_HOME, CRASH_15, CALL_TO_18 = 1, 16, 256, 1024, 2048, 4096; OFF = NET | NEVER_HOME
def words(c): return [w for w in struct.unpack("<1024I", c.f[COUNT:COUNT + 4096]) if w != NEVER]
def on(c, secs, todo=None, until=None, more=0):
    """power for so many seconds, whatever happens; until: or up to this line and some seconds more"""
    if todo is not None: c.orders(todo)
    open(c.path, "wb").write(c.f); t0 = time.time()
    p = subprocess.Popen(["qemu-system-xtensa", "-drive", "file=/tmp/efuse.bin,if=none,format=raw,id=efuse", "-global", "driver=nvram.esp32.efuse,property=drive,value=efuse", "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true",
        "-nographic", "-machine", "esp32", "-m", "4M", "-global", "driver=esp32.gpio,property=strap_mode,value=0x12", "-drive", f"file={c.path},if=mtd,format=raw", "-nic", "user,model=open_eth"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = [""]; threading.Thread(target=lambda: [log.__setitem__(0, log[0] + x.decode("latin-1")) for x in iter(lambda: os.read(p.stdout.fileno(), 4096), b"")], daemon=True).start()
    while time.time() - t0 < secs and not (until and re.search(until, log[0])): time.sleep(0.02)
    time.sleep(more); p.kill(); p.wait(); c.f = bytearray(open(c.path, "rb").read()); return log[0]
RUNS = r"##ONE runs|##DOOR UP|##DOOR why|# [A-Z][a-z]+(?: \w+)? system : \d"
def ran(l): return ["FULL" if "ONE" in x else "DOOR" if "DOOR" in x else "BLUERETRO" for x in re.findall(RUNS, l)] or (["HOME"] if re.search(r"Project name: +aether-wifi-adapter[\r\n\x1b]", l) else ["nothing"])
def ready():
    """the stand-in installed and kept, its count empty but for what is written here"""
    if WHO == "friend":
        g = Chip("v1.8.3"); do(g, KEEP, "DOOR", "keep"); g.f[FULL:0x308000] = prog + b"\xff" * (0x308000 - FULL - len(prog)); g.f[0x308000:0x30E000] = b"\xff" * 0x6000; return g
    img = open(R + "two-rh.bin", "rb").read(); g = Ad(); g.ble(); g.orders(OFF); L = Live(g); L.up(); S.update(list=sign(img), image=img, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}", L.log); L.says("##ONE runs"); time.sleep(14); L.off(); print("       kept:", [hex(w) for w in words(g)]); return g
def unsure(c):
    """the chooser's own count: starts in a row that its programs have not called good, ten seconds after their start"""
    n = 0
    for w in struct.unpack("<1024I", c.f[HOMES:HOMES + 4096]):
        if w == NEVER: break
        n = n + 1 if w >> 16 == 0xFFFF else 0
    return n
def close(c, start):
    """the user's adapter, 12 s from the power: too near to the chooser's ten seconds to promise anything. What has to hold: 0.2.0 comes exactly when the chooser has counted three, and nothing is lost"""
    keep = bytes(c.f[DOOR:0x3C8000]); seen = []
    for i in range(20):
        n = unsure(c); r, l = start(c); seen.append(f"{n}:{r}"); ok(r == ("HOME" if n >= 3 else "FULL"), f"12 s, start {i + 1}: {r}, the chooser had counted {n}", l)
        if r != "FULL": break
    print(f"       12 s each, counted by the chooser before each start and what came: {seen}; the component's count {[hex(w) for w in words(c)[-4:]]}", flush=True)
    if r == "HOME": c.first = c.first[:0x9000] + bytes(c.f[0x9000:0xD000]) + c.first[0xD000:]        # 0.2.0's own settings, its to write: the test had filled them with noise
    Ad.same(c, "12 s each"); ok(bytes(c.f[DOOR:0x3C8000]) == keep, "12 s each: the Door and the full firmware as before")        # a copy is a plain Chip
def row(args):
    secs, n = args; c = good.copy(); web = []
    if WHO == "user" and secs == 12 and not BEFORE: return close(c, lambda c: (lambda l: (ran(l)[0], l))(on(c, 12, OFF)))
    for i in range(n):
        l = on(c, secs, OFF); r = ran(l); web += re.findall(r"##WEB \d+ at (\d+) ms", l); ok(r == ["FULL"], f"router off, {secs} s, start {i + 1}: {r}, count {[hex(w) for w in words(c)[-6:]]}", l)
        if r != ["FULL"]: break
    if secs == 25: st = [int(x) for x in re.findall(r"##STACK (\d+)", l)]; ok(st and st[0] > 1000, f"the main task's stack after the note: {st}", l); print("       the main task's stack after the note, bytes never used:", st)
    print(f"       router off, {secs} s each: {i + 1} starts, the last one {r}, page up at {web[:3]} ms, count {[hex(w) for w in words(c)[-4:]]}", flush=True)
def kind(l): return "FULL" if re.search(r"Project name: +aether-wifi-adapter" + ("-one" if WHO == "user" else "") + r"[\r\n\x1b]", l) and "##DOOR" not in l else ran(l)[0]
def beside(q, v="v1.8.3"):
    """the real full firmware in its place, kept; on the user's adapter with a home network that is off"""
    if WHO == "friend": g = Chip(v); do(g, KEEP, "DOOR", "keep"); g.f[FULL:0x308000] = q + b"\xff" * (0x308000 - FULL - len(q)); g.f[0x308000:0x30E000] = b"\xff" * 0x6000; return g
    g = Ad(); g.ble(); g.orders(0); L = Live(g); L.up(); S.update(list=sign(q), image=q, slow=0, cut=0); j = L.fetch(); ok(j.get("full"), f"loaded: {j}", L.log); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}", L.log); L.says(r"joining the saved home network", 90); time.sleep(14); L.off(); return g
def places(l):
    """the first panic in full, with the places in the source behind its addresses"""
    i = l.find("Guru"); x = re.sub(r"\x1b\[[\d;]*m", "", l[max(0, i - 500):i + 2200]); a = list(dict.fromkeys(re.findall(r"0x4[0-9a-f]{7}", x[x.find("Guru"):])))
    print("==== the panic\n" + x + "\n" + subprocess.run(["xtensa-esp32-elf-addr2line", "-pfiaC", "-e", "/o/quiet/" + ("rh" if WHO == "user" else "one") + ".elf"] + a, capture_output=True, text=True).stdout + "====", flush=True)
def real(img, name, secs, n):
    """the real full firmware with the quiet WiFi driver: n starts in a row"""
    c = name[1]; first = ""
    for i in range(n):
        l = on(c, secs, 0); first = first or l; r = kind(l); bad = re.findall(r"Guru[^\r\n]*|abort\(\)[^\r\n]*|assert failed[^\r\n]*", l)
        ok(r == "FULL" and not bad, f"{name[0]}, {secs} s, start {i + 1}: {r} {bad[:1]}", l)
        if "Guru" in l: places(l)
        if r != "FULL" or bad: break
    print(f"       {name[0]}, {secs} s each: {i + 1} starts, the last one {r}"); print("         ", "\n          ".join(re.sub(r"\x1b\[[\d;]*m", "", x) for x in re.findall(r"[^\r\n]*(?:set-up mode|joining the|this version|this start|firmware in|uploads go|NOT NOTED)[^\r\n]*", first)), flush=True); return l
if TODO == ["real"]:
    q = open("/o/quiet/" + ("rh" if WHO == "user" else "one") + ".bin", "rb").read()
    if WHO == "friend":
        step("the real full firmware, two slots, on trial after an update: it notes itself, once"); b = bytearray(open("/o/rh/home-0.2.0.bin", "rb").read()); b[0x10000:0x1F0000] = q + b"\xff" * (0x1E0000 - len(q)); b[0x1F0000:0x1F0000 + 0x1E0000] = b[0x10000:0x1F0000]; b[0xD000:0xF000] = entry(1, 0) + b"\xff" * 0x1FE0
        c = Two.__new__(Two); c.path = "/tmp/realtwo.bin"; c.f = b; l = real(q, ("two slots, set-up mode", c), 32, 1); st = struct.unpack_from("<I", c.f, 0xD018)[0]; ok(l.count("this version is good") == 1 and "NOT NOTED" not in l and st == 2, f"noted once, state {st}", l); real(q, ("two slots, set-up mode, again", c), 15, 5)
        step("the real full firmware beside the Door, no WiFi saved: its own note after 20 s"); g = beside(q)
        c = g.copy(); ex = ThreadPoolExecutor(2); a = ex.submit(real, q, ("beside the Door, set-up mode", c), 32, 20); d = ex.submit(real, q, ("beside the Door, set-up mode, short", g.copy()), 15, 20); l = a.result(); d.result(); ok(l.count("this version is good") == 1 and "NOT NOTED" not in l and words(c)[-1] == 0, f"its own note, count {[hex(w) for w in words(c)[-4:]]}", l)
    else:
        step("the real full firmware through the Door, with a home network that is off"); g = beside(q)
        with ThreadPoolExecutor(3) as ex: list(ex.map(lambda s: close(g.copy(), lambda c: (lambda l: (kind(l), l))(on(c, 12, 0))) if s == 12 else real(q, ("router off", g.copy()), s, 20), (12, 20, 25)))
        c = g.copy(); r = [bool(re.search(r"Project name: +aether-wifi-adapter-one", on(c, 5))) for _ in range(3)] + [ran(on(c, 30))]; print("       three times 5 s, then on:", r); ok(r == [True] * 3 + [["HOME"]], f"three short starts: {r}")
    print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
if TODO == ["at"]:
    q = open("/o/quiet/one.bin", "rb").read(); mine = q[48:80].split(b"\0")[0].decode(); E, OK = "||ERROR||", "||OK||"; BRUNS = r"# [A-Z][a-z]+(?: \w+)? system : \d"
    def at(l): return [(a, int(r), t) for a, r, t in re.findall(r"##AT (AT[^\r\n]*?) -> (\d) ([^\r\n]*) at \d+ ms", l)]
    def heard(l, name, want):
        """the first answers, in this order; then only progress"""
        a = [(x, t) for x, r, t in at(l)]; ok(a[:len(want)] == want, f"{name}: {a[:len(want)]}", l); print("       " + name + ":", *(f"{x} -> {t}" for x, t in a[:len(want)]), sep="\n         ", flush=True); return a[len(want):]
    def first(i, b, one): return [("AT%I?", f"||%I:hw1,{i},{mine},0||" + OK), ("AT%B?", "".join(f"||%B:{x}||" for x in b) + OK), ("AT%BP?", "||%BP:0||" + OK), ("AT%B=R", E), ("AT%B=2", E), ("AT%B=1 (in a call)", E), ("AT%B=1", one)]
    for v in ("v1.8.3", "v25.04"):
        step(f"{v}: the console asks for the way back"); g = beside(q, v); a = parts(v)[2]; orig = a[48:80].split(b"\0")[0].decode().split(" ")[0]; c = g.copy(); l = on(c, 90, 8192, BRUNS)
        rest = heard(l, v, first("B", ("1,0", f"1,{orig},K"), OK)); n = next((i for i, x in enumerate(rest) if "ready" in x[1]), None); ok(n is not None and all(x == ("AT%BP?", "||%BP:0||" + OK) for x in rest[:n]), f"{v}: then ready: {rest[:3]}", l)
        if n is None: continue
        ok(rest[n:n + 5] == [("AT%BP?", "||%BP:ready||" + OK), ("AT%B=R (in a call)", E), ("AT%B=R", OK), ("AT%I?", ""), ("AT%B?", "")] and all(t == "" for _, t in rest[n + 5:]), f"{v}: R and no word after its OK: {rest[n:]}", l)
        ok(re.search(BRUNS, l) and len(re.findall(r"rst:0x", l)) == 2, f"{v}: one restart, straight into BlueRetro", l); ok(set(c.f[0x308000:0x30E000]) == {255}, f"{v}: the WiFi is gone"); t = [int(x) for x in re.findall(r"##AT AT%B=R -> 1 \|\|OK\|\| at (\d+) ms", l)]; e = [int(x) for x in re.findall(r"##AT AT%BP\? -> 1  at (\d+) ms", l)]; print("       R's OK at", t, "ms, the last question without an answer at", e[-1:], "ms,", len(e), "of them")
        c.orders(); c.untouched(v)
        for i in range(3): r, l = c.power(); ok(r == "BLUERETRO", f"{v}: power-on {i + 1} after it: {r}", l)
        c.untouched(f"{v}, later")
        for name, where, b, one, end in (("one byte of the original is wrong", 0x10000 + 0x40000, ("1,0", f"1,{orig},K"), OK, "fail"), ("no readable original", 0x10000 + 32, ("0,0",), E, "0")):
            c = g.copy(); c.f[where] ^= 1; was = bytes(c.f[0xD000:0xF000]) + bytes(c.f[0x10000:0x308000]); l = on(c, 90, 8192, r"##AT END"); rest = heard(l, f"{v}, {name}", first("B", b, one)); ok(len(rest) > 1 and re.fullmatch(r"\|\|%BP:" + (r"fail,\d+" if end == "fail" else "0") + r"\|\|\|\|OK\|\|", rest[-2][1]) and rest[-1] == ("AT%B=R", E), f"{v}, {name}: {rest[-2:]}", l); print("         at the end:", rest[-2:])
            ok(bytes(c.f[0xD000:0xF000]) + bytes(c.f[0x10000:0x308000]) == was, f"{v}, {name}: something was written"); ok(kind(on(c, 12, 0)) == "FULL", f"{v}, {name}: the full firmware stays")
    step("two slots: this way is not there"); b = bytearray(open("/o/rh/home-0.2.0.bin", "rb").read()); b[0x10000:0x1F0000] = q + b"\xff" * (0x1E0000 - len(q)); c = Two.__new__(Two); c.path = "/tmp/attwo.bin"; c.f = b; l = on(c, 90, 8192, r"##AT END"); rest = heard(l, "two slots", first("C", ("0,2",), E)); ok(rest[-1:] == [("AT%B=R", E)] and len(re.findall(r"rst:0x", l)) == 1, f"two slots: {rest[-2:]}", l)
    print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
if TODO == ["alone"]:
    step("the real full firmware, nothing else on this machine: when its page is up, when the start is good, what memory is free (without WiFi buffers)"); q = open("/o/quiet/" + ("rh" if WHO == "user" else "one") + ".bin", "rb").read(); g = beside(q)
    def times(l): return [int((re.findall(r, l) or [-1])[0]) for r in (r"\((\d+)\)[^\r\n]*Aether WiFi Adapter", r"\((\d+)\)[^\r\n]*aw_port: pin set", r"##PAGE up at (\d+) ms", r"\((\d+)\)[^\r\n]*aedoor: this start is good", r"\((\d+)\)[^\r\n]*this version is good")]
    say = "firmware's first line, cable up, page up, start good, its own note (ms, -1: never)"
    for i in range(3):
        c = g.copy(); l = on(c, 35, 0); t = times(l); print(f"       alone {i + 1}: {say}: {t}", flush=True); ok(t[2] > 0 and t[3] - t[2] >= 6900 and words(c)[-1] == 0, f"alone {i + 1}: {t}, count {[hex(w) for w in words(c)[-3:]]}", l)
        h = [int(x) for x in re.findall(r"##HEAP \d+ ms free \d+ lowest (\d+)", l)]; ok(len(h) >= 15, f"free memory was looked at {len(h)} times", l)
    print("\n".join("       " + re.sub(r"\x1b\[[\d;]*m", "", x)[:170] for x in l.splitlines() if re.search(r"^\S*[IWE] \(\d+\)|##PAGE|##HEAP", x)))
    with ThreadPoolExecutor(3) as ex: a = list(ex.map(lambda i: on(g.copy(), 35, 0), range(3)))
    for i, l in enumerate(a): print(f"       three at once, {i + 1}: {say}: {times(l)}"); ok(times(l)[2] > 0, f"three at once, {i + 1}: page", l)
    print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
good = ready()
if "short" in TODO:
    did.append("short")
    step("the router is off: twenty starts in a row stay in the games")
    with ThreadPoolExecutor(3) as ex: list(ex.map(row, ((12, 20), (20 if WHO == "user" and not BEFORE else 15, 20), (25, 20))))
    step("five seconds each: that is the way home"); c = good.copy(); r = [ran(on(c, 5, OFF)) for _ in range(3)] + [ran(on(c, 30, OFF))]; print("      ", r); ok(r == [["FULL"]] * 3 + [["DOOR" if WHO == "friend" else "HOME"]], f"three short starts: {r}")
    step("no page: such a start is not good, however long"); c = good.copy(); r = [ran(on(c, 20, NEVER_HOME)) for _ in range(4)]; print("      ", r); ok(r == [["FULL"]] * 3 + [["DOOR"]], f"no page: {r}")
if "loop" in TODO:
    did.append("loop")
    # where the power goes off in the fifth start decides how many short ones are still to come: before its note it is itself the first of the three
    # user: the chooser counts as well, and calls a start good later than the component does (ten seconds after the program began, the page is up after one)
    for more, last, short in ((2, 0xFFFF0000, 2), (11.5 if WHO == "user" else 9, 0, 3)):
        step(f"a firmware that crashes 15 s after every start; the power goes off {more} s after the fifth page"); c = good.copy(); l = on(c, 90, OFF | CRASH_15, r"(?s)(?:##CRASH.*?){4}##WEB \d+ at", more); r = ran(l); print("       on:", r, "crashes", l.count("##CRASH"), "count", [hex(w) for w in words(c)[-6:]])
        ok(l.count("##CRASH") == 4 and r == ["FULL"] * 5, f"it starts again and again by itself: {r}", l); ok(words(c)[-2:] == [0, last], f"count at the end of the loop: {[hex(w) for w in words(c)[-3:]]}, {hex(last)} expected", l)
        if WHO == "user": print("       counted by the chooser:", unsure(c)); ok(BEFORE or unsure(c) == 3 - short, f"count of the chooser at the end of the loop: {unsure(c)}, {3 - short} expected", l)
        r = [ran(on(c, 5)) for _ in range(short)] + [ran(on(c, 30))]; print(f"       {short} times 5 s, then on:", r); ok(r == [["FULL"]] * short + [["DOOR" if WHO == "friend" else "HOME"]], f"out of the loop: {r}")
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
