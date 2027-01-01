# SPDX-License-Identifier: GPL-3.0-only
"""satback.py: the Saturn's own way back to the original BlueRetro (aedoor_back), from the full firmware's place, without the Door. satback.py [v1.8.3] [v25.04] [way] [cuts:0 .. cuts:3]; nothing named = all"""
import sys; SATARGS = sys.argv[1:]      # two.py puts its own there
src = open("/t/test/one/two.py").read().split('\nstep("two slots: settings')[0]; exec(src)
VS = [a for a in SATARGS if a[0] == "v"] or ["v1.8.3", "v25.04"]; HOWS = [int(a[5:]) for a in SATARGS if a[:5] == "cuts:"] or ([] if "way" in SATARGS else [0, 1, 2, 3]); WAY = "way" in SATARGS or not any(a[:5] == "cuts:" for a in SATARGS)
NO_CONFIRM, SAT_BACK, NO_CHECK = 1, 8192, 16384; BACKS = SAT_BACK | NO_CONFIRM; FSET = (0x308000, 0x30E000)
def kept(v): g = Chip(v); do(g, KEEP, "DOOR", f"{v} keep"); g.f[FULL:0x308000] = prog + b"\xff" * (0x308000 - FULL - len(prog)); g.f[0x308000:0x30E000] = b"\x5a" * 0x6000; return g
def sat(l): return re.findall(r"##SAT[^\r\n]*", l)
def br(c, name):
    """BlueRetro, and it stays; nothing of its own was touched"""
    for i in range(3): r, l = c.power(); ok(r == "BLUERETRO", f"{name}, power-on {i + 1}: {r}", l)
    c.untouched(name)
def places(c): return bytes(c.f[:0x30E000]) + bytes(c.f[0x30F000:ORDERS])          # all but the count of starts
def changed(c, before): now = places(c); return [hex(i) for i in range(0, len(now), 4096) if now[i:i + 4096] != before[i:i + 4096]]      # the count of starts is left out: what lies behind it is 0x1000 further
def way(v):
    step(f"{v}: from the full firmware straight back to BlueRetro"); good = kept(v); c = good.copy(); c.orders(BACKS); t = time.time(); r, l = c.power(past=("FULL",)); ok(r == "BLUERETRO" and sat(l)[-1:] and "back 0" in sat(l)[-1] and "state 2" in l, f"{v}: {r} {sat(l)}", l)
    print("      ", sat(l), "| the emulator's own clock, from the power until BlueRetro: %.1f s" % (time.time() - t)); ok(len(re.findall(r"rst:0x", l)) == 2, "one restart, straight into BlueRetro", l); ok(set(c.f[FSET[0]:FSET[1]]) == {255}, "the WiFi is gone"); c.orders(); br(c, f"{v} back")
    step(f"{v}: how long from the command until BlueRetro runs")
    for i in range(3):
        c = good.copy(); c.orders(BACKS); L = Live(c); L.until(lambda: "##SAT begin" in L.log, 90, "the command"); a = time.time(); L.until(lambda: "##SAT back" in L.log, 90, "R"); b = time.time(); L.until(lambda: re.search(r"# [A-Z][a-z]+(?: \w+)? system : \d", L.log), 90, "BlueRetro"); e = time.time(); L.off(); print("       AT%%B=1 to BlueRetro %.1f s, AT%%B=R's answer to BlueRetro %.1f s" % (e - a, e - b)); ok(e - a < 40, f"{e - a:.1f} s")
    step(f"{v}: a damaged original, no check, a game: nothing is written")
    c = good.copy(); before = places(c); c.orders(NO_CONFIRM); r, l = c.power(); own = changed(c, before); print("       a start that never asks for the way back changes", own, r)
    for name, todo, spoil in (("one byte of the original is wrong", BACKS, 0x10000 + 0x40000), ("its last hash byte is wrong", BACKS, "hash"), ("no check before", BACKS | NO_CHECK, None), ("a game runs", BACKS | 256, None)):
        c = good.copy()
        if spoil == "hash": a = parts(v)[2]; c.f[0x10000 + len(a) - 1] ^= 1
        elif spoil: c.f[spoil] ^= 1
        before = places(c); c.orders(todo); r, l = c.power(); ok(r == "FULL" and "back 1" in l, f"{name}: {r} {sat(l)}", l); print("      ", name, "->", r, sat(l), "changed:", changed(c, before)); ok(changed(c, before) == own and c.f[:0x308000] == before[:0x308000], f"{name}: written at {changed(c, before)}")
        t = re.search(r"check 0, (\d+) us", l); ok(not t or int(t[1]) < 50000, f"{name}: the call held its caller for {int(t[1]) // 1000 if t else 0} ms")
    step(f"{v}: the power goes while the WiFi is erased"); c = good.copy(); c.orders(BACKS); r, l = c.power(past=("FULL",)); c.orders()
    for k in (0, 1, 3, 5): d = c.copy(); d.f[0x308000 + k * 4096:0x30E000] = b"\x5a" * (0x6000 - k * 4096); br(d, f"WiFi erased up to part {k}")
    step(f"{v}: the power goes inside the erase of one sector of the WiFi")       # a flash chip may leave such a sector in any mix of old and erased
    for k in (0, 3, 5):
        for how in ("first half erased", "second half erased", "every other bit", "every other byte"):
            a = 0x308000 + k * 4096; d = c.copy(); d.f[a:0x30E000] = b"\x5a" * (0x30E000 - a)
            if how[0] == "f": d.f[a:a + 2048] = b"\xff" * 2048
            elif how[0] == "s": d.f[a + 2048:a + 4096] = b"\xff" * 2048
            else: d.f[a:a + 4096] = (b"\xfb\x5f" if how == "every other bit" else b"\xff\x5a") * 2048
            was = bytes(d.f[:ORDERS]); br(d, f"WiFi sector {k}, {how}"); ok(d.f[0x308000:0x30E000] == was[0x308000:0x30E000], f"WiFi sector {k}, {how}: BlueRetro leaves that place alone")
    print("       12 torn sectors, BlueRetro three times each")
def cuts(v, how):
    step(f"{v}: the power goes at every write, way {how}"); n = 0; good = kept(v)
    # how many writes there are to cut, seen in the flash and not in the counter: the full firmware runs only with one living start entry (dg_start), and one word ends that
    c = good.copy(); c.orders(BACKS); r, l = c.power(past=("FULL",)); was, now = good.f[0xD000:0xF000], c.f[0xD000:0xF000]; w = [i for i in range(0, 0x2000, 4) if was[i:i + 4] != now[i:i + 4]]
    print("       an undisturbed way back changes in the start entries:", [(hex(0xD000 + i), was[i:i + 4].hex(), now[i:i + 4].hex()) for i in w]); ok(r == "BLUERETRO" and len(w) == 1 and w[0] % 4096 == 24, f"one word, a start entry's state: {w}", l)
    for k in range(0x100, 0x120):
        c = good.copy(); c.orders(BACKS, cut=k, how=how); r, l = c.power(past=("FULL",))
        if r != "CUT": ok(r == "BLUERETRO", f"cut {k:x}: {r}", l); break
        n += 1; c.orders(); r, l = c.power(); ok(r in ("BLUERETRO", "FULL"), f"cut {k:x}/{how}: {r}", l); c.untouched(f"cut {k:x}/{how}"); first = r
        if r == "FULL": c.orders(BACKS); r, l = c.power(past=("FULL",)); ok(r == "BLUERETRO", f"cut {k:x}/{how}, once more: {r}", l); c.orders()
        br(c, f"cut {k:x}/{how}"); print(f"       write {k - 0x100}, way {how}: then {first}")
    else: ok(False, "more writes than were tried")
    ok(n == len(w), f"{n} cuts, {len(w)} words"); print(f"       {n} cuts")
MAN = None
if os.path.exists("/o/manifest.json"): sys.path.insert(0, "/t/test"); import preflight, json; MAN = json.load(open("/o/manifest.json")); preflight.same(MAN, "/o")      # not on the runner: there everything comes from the same run
for v in VS:        # first of all: does the full firmware start at all? Without it nothing below means anything
    g = kept(v); g.orders(NO_CONFIRM); r, l = g.power(); print("      ", v, "starts:", r); no = MAN and preflight.seen(l, MAN)
    if no: print("STOP:", no, flush=True); os._exit(2)
    if r != "FULL": ok(False, f"{v}: the full firmware does not start: {r}", l); os._exit(2)
for v in VS:
    if WAY: way(v)
    for h in HOWS: cuts(v, h)
if WAY: step("the usual two slots: this way is not there"); c = Two(); l = run(c, BACKS, "two slots"); ok("check 1" in l and "state 0" in l and "back 1" in l, f"two slots: {sat(l)}", l); c.only("two slots", NVS)
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
