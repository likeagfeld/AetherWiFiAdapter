# SPDX-License-Identifier: GPL-3.0-only
"""two.py: one firmware file (fw/testone, the component aedoor inside) in the usual two slots and beside the Door"""
import sys; sys.argv = ["drive.py", "v1.8.3"]; exec(open("/t/test/door/drive.py").read().split("\nBR = r")[0])
NO_CONFIRM, UPDATE, SCAN, ERASE, NET, BUTTON, BAD_TABLE, BLIND, ONLINE, PASSWORD = (1 << i for i in range(10))
A, B = 0x10000, 0x1F0000; prog = open("/o/two/one.bin", "rb").read(); boot = open("/o/two/bootloader.bin", "rb").read(); table = open("/o/two/partition-table.bin", "rb").read()
class Two(Chip):
    """the usual adapter: our own bootloader and table, this firmware in the first slot, something in every other place"""
    def __init__(self):
        with lock: Chip.n += 1; self.path = f"/tmp/two{Chip.n}.bin"
        self.rev1 = ""; import random; f = bytearray(random.Random(3).randbytes(0x400000)); f[0x1000:0x9000] = b"\xff" * 0x8000; f[0x9000:0xF000] = b"\xff" * 0x6000
        for at, d in ((0x1000, boot), (0x8000, table), (A, prog)): f[at:at + len(d)] = d
        f[0xD000:0xD020] = entry(1, 2); self.f = f; self.first = bytes(f)
    def only(self, name, *places):
        """nothing changed but in these places"""
        g, h = bytearray(self.f), bytearray(self.first)
        for a, b in ((ORDERS, 0x400000), *places): g[a:b] = h[a:b] = b"\0" * (b - a)
        bad = [hex(i) for i in range(0, 0x400000, 4096) if g[i:i + 4096] != h[i:i + 4096]]; ok(not bad, f"{name}: also changed: {bad[:8]} ({len(bad)})")
say = lambda l, r: (re.findall(r, l) or [None])[-1]
def run(c, todo, name, who="FULL", how=0, past=()): c.orders(todo, how=how); r, l = c.power(past=past); ok(r == who, f"{name}: {r} instead of {who}", l); print("      ", name, "->", r, re.findall(r"##(?:ONE|NVS|COUNT|UPDATE|OWN|OPEN|ERASE|BUTTON|DOOR|WEB|NOT)[^\r\n]*", l), flush=True); return l
NVS, OD = (0x9000, 0xD000), (0xD000, 0xF000)
def bare(L):
    """POST /api/door without our header: by this answer the Card Manager knows that the firmware has this address at all (AdapterNet.HasDoor)"""
    try: r = urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8080/api/door", data=b""), timeout=30); return r.status, r.read()
    except urllib.error.HTTPError as e: return e.code, e.read()
BARE = (403, b'{"ok":false,"msg":"Not from here."}')

step("two slots: settings, start confirmed"); c = Two(); l = run(c, 0, "first start"); ok("here 0 (0)" in l and "##NVS 0" in l and "##COUNT 1 0" in l and "##NOT ON TRIAL" in l, "first start", l); c.only("first start", NVS)
l = run(c, 0, "second start"); ok("##COUNT 2 0" in l, "the settings are kept", l); c.only("second start", NVS)
l = run(c, ERASE, "settings erased"); ok("##ERASE 0" in l and "##NVS again 0" in l and "##COUNT 1 0" in l, "erase", l); c.only("erase", NVS)
step("two slots: update into the second one and back into the first"); size = len(prog); c = Two()
for to, label, places in ((B, "ota_1", ((B, 0x3D0000),)), (A, "ota_0", ((B, 0x3D0000), (A, B)))):
    l = run(c, UPDATE, f"update into {label}", how=size); ok(f"##UPDATE into {label}: 0" in l and re.search(rf"##ONE runs {label} here 0 \(0\) state 1", l) and "##OWN CONFIRM 0" in l and "##NOTED 0 try 1, now on trial 0" in l, f"update into {label}: the note's answer arrives", l)
    ok(c.f[to:to + size] == prog, f"{label}: byte for byte"); c.only(label, NVS, OD, *places)
    for i in range(2): l = run(c, 0, f"{label} stays"); ok(f"##ONE runs {label} here 0 (0) state 2" in l and "##NOT ON TRIAL" in l, f"{label} stays", l)
ok("##COUNT 8 0" in l, "the settings went along with both updates", l)
l = run(c, UPDATE | NO_CONFIRM, "update that never confirms", how=size); ok("##ONE runs ota_1 here 0 (0) state 1" in l and "##OWN CONFIRM" not in l.split("state 1")[1], "on trial", l)
l = run(c, 0, "back in the slot before"); ok("##ONE runs ota_0 here 0 (0) state 2" in l, "rollback", l)
step("two slots: what may be written is ESP-IDF's own answer"); c = Two(); l = run(c, SCAN, "scan")
o = re.findall(r"##OPEN (\w+)-(\w+)", l); in_ = lambda a: any(int(x, 16) <= a < int(y, 16) for x, y in o)
ok(in_(0x9000) and in_(0xD000) and in_(B) and in_(0x3CF000) and in_(0x3E0000), f"our own places are open: {o}"); ok(not in_(0x1000) and not in_(0x8000) and not in_(A), f"bootloader, table and the running program are closed: {o}")
step("two slots: the Door's page and the button"); c = Two(); c.orders(NET); L = Live(c); L.until(lambda: L.ask("/api/state", t=3), 60, "the web server"); r = L.ask("/api/door", b""); ok(r and not r["ok"] and "no BlueRetro" in r["msg"], f"door: {r}"); r = bare(L); ok(r == BARE, f"two slots, without our header: {r}"); print("      ", r, re.findall(r"##WEB[^\r\n]*", L.log)); time.sleep(8); L.off(); ok(len(re.findall(r"rst:0x", L.log)) == 1, "no restart", L.log); c.only("door", NVS)
c = Two(); l = run(c, BUTTON, "button"); ok("##BUTTON 0 0 1 1 0 0 0 0" in l and "##BUTTON still here" in l, "button", l); c.only("button", NVS)
step("two slots: how it was before (it took the Door for granted): this has to do harm, or the checks above see nothing"); c = Two(); c.orders(BLIND); r, l = c.power(); g = [i for i in range(B, 0x3D0000, 4096) if c.f[i:i + 4096] != c.first[i:i + 4096]]; ok(g, "no harm seen", l); print("       it wrote into the other slot at", [hex(x) for x in g][:4])

one = prog; good = Chip("v1.8.3"); do(good, KEEP, "DOOR", "keep"); good.f[FULL:0x308000] = prog + b"\xff" * (0x308000 - FULL - len(prog)); good.f[0x308000:0x30E000] = b"\xff" * 0x6000
step("beside the Door: settings, start confirmed"); c = good.copy()
for i in range(1, 26): l = run(c, 0, f"start {i} in a row"); ok("here 1 (1)" in l and "##NVS 0" in l and f"##COUNT {i} 0" in l and "##OWN CONFIRM" not in l and "##NOTED 0 try 1, now on trial 0" in l, f"start {i}", l); c.untouched(f"start {i}")
l = run(c, ERASE, "settings erased"); ok("##ERASE 0" in l and "##COUNT 1 0" in l, "erase", l); c.untouched("erase"); ok(c.f[FULL:FULL + size] == prog, "the program itself")
l = run(c, UPDATE, "asked for an update there"); ok("##UPDATE no slot" in l, "no slot", l); c.untouched("no slot")
c = good.copy()
for i in range(3): run(c, NO_CONFIRM, f"never confirmed {i + 1}")
r, l = c.power(); ok(r == "DOOR", f"after three of those the Door: {r}", l)
step("beside the Door: what may be written"); c = good.copy(); l = run(c, SCAN, "scan"); o = re.findall(r"##OPEN (\w+)-(\w+)", l); ok(o == [("d000", "f000"), ("308000", "310000")], f"only our own places: {o}", l); ok(c.f[0x9000:0xD000] == c.first[0x9000:0xD000] and c.f[0xF000:0x110000] == c.first[0xF000:0x110000], "BlueRetro after the scan")
step("beside the Door: the table can't be read"); c = good.copy(); before = bytes(c.f)
for i in range(3): l = run(c, BAD_TABLE | ERASE, f"bad table {i + 1}"); ok("here 0 (-2)" in l and "##NVS 0" not in l and "##OWN CONFIRM" not in l and "##NOTED" not in l, "shut", l); ok(c.f[:0x30E000] == before[:0x30E000] and c.f[0x30F000:ORDERS] == before[0x30F000:ORDERS], "something was written")
r, l = c.power(); ok(r == "DOOR", f"after three of those the Door: {r}", l)
c = good.copy(); l = run(c, BAD_TABLE | SCAN, "scan with a bad table"); ok("##OPENED 0 ranges" in l, "nothing is open", l)
step("beside the Door: POST /api/door"); c = good.copy()
for todo, head, want in ((NET | ONLINE, {"X-Aether": "1"}, "online"), (NET, {}, "HTTP 403"), (NET | PASSWORD, {"X-Aether": "1"}, "HTTP 401"), (NET | PASSWORD, {"X-Aether": "1", "Authorization": "Basic wrong"}, "HTTP 401"), (NET | PASSWORD, {"X-Aether": "1", "Authorization": "Basic right"}, None), (NET, {"X-Aether": "1"}, None)):
    c = good.copy(); c.orders(todo); L = Live(c); L.until(lambda: L.ask("/api/state", t=3), 60, "the web server"); r = bare(L); ok(r == BARE, f"without our header{', with a password set' if todo & PASSWORD else ''}: {r}")
    try: r = json.loads(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8080/api/door", data=b"", headers=head), timeout=30).read())
    except urllib.error.HTTPError as e: r = {"ok": False, "msg": "HTTP %d" % e.code}
    except Exception as e: r = {"ok": False, "msg": repr(e)}
    print("      ", want or "goes", "->", r, flush=True)
    if want: ok(not r["ok"] and want in r["msg"], f"{want}: {r}"); time.sleep(3); L.off(); ok(len(re.findall(r"rst:0x", L.log)) == 1, f"{want}: no restart", L.log); c.untouched(want); continue
    ok(r["ok"], f"door: {r}"); L.says(r"##DONE DOOR"); L.off(); ok(re.findall(r"rst:(0x\w+)", L.log)[-1:] == ["0x3"], "a restart of the whole chip", L.log); ok("##DOOR why 6" in L.log, "asked for", L.log); c.untouched("door")
step("beside the Door: the button"); c = good.copy(); c.orders(BUTTON); r, l = c.power(past=("FULL",)); ok(r == "DOOR" and "##BUTTON 0 0 1 1 0 0 0 0" in l and "still here" not in l and "##DOOR why 6" in l, f"button: {r}", l); c.untouched("button")
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
