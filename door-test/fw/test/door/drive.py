# SPDX-License-Identifier: GPL-3.0-only
"""drive.py VERSION: the Door itself on the emulated chip, beside a real BlueRetro release, with an update server of the test's own"""
import hashlib, http.server, json, os, socket, ssl, zlib, struct, subprocess, sys, threading, time, urllib.request
V = sys.argv[1]; PARTS = sys.argv[2:] or ["wifi", "load", "button"]; sys.argv = ["run.py", "none", "1", V]
exec(open("/t/test/qemu/run.py").read().split("\nmode, jobs, vs = ")[0])        # Chip, ok, entry and the numbers
K, T0 = os.environ["KEYS"], time.time(); BUTTON = 9
one = open(IMG + "/one-test.bin", "rb").read()

NAME = "aether-wifi-adapter"
def sign(image, key="first", project=None, board="hw1-4mb"):
    project = project or NAME; v = image[48:80].split(b"\0")[0].decode()
    t = f"aether-adapter-channel 1\nversion = {v}\nboard = {board}\nproject = {project}\nsize = {len(image)}\nsha256 = {hashlib.sha256(image).hexdigest()}\nurl = https://10.0.2.2/one.bin\n".encode()
    return t + b"sig = " + subprocess.run(["openssl", "dgst", "-sha256", "-sign", f"{K}/{key}.pem"], input=t, stdout=subprocess.PIPE, check=True).stdout.hex().encode() + b"\n"

S = dict(list=b"", image=one, cut=0, slow=0, sent=0)
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def do_GET(self):
        b = S["list"] if self.path == "/update-one.txt" else S["image"]
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.send_header("Connection", "close"); self.end_headers(); S["sent"] = 0
        try:
            for i in range(0, len(b), 4096):
                if S["cut"] and i >= S["cut"]: self.connection.close(); return
                self.wfile.write(b[i:i + 4096]); S["sent"] = i + 4096; time.sleep(S["slow"])
        except OSError: pass
    def log_message(self, *a): pass
cx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); cx.load_cert_chain(K + "/srv.pem")
class Srv(http.server.ThreadingHTTPServer):
    daemon_threads = True
    def finish_request(self, r, a):
        try: r.settimeout(60); r = cx.wrap_socket(r, server_side=True)
        except OSError as e: print("handshake", e); return
        super().finish_request(r, a)
    def handle_error(self, r, a): pass
threading.Thread(target=Srv(("127.0.0.1", 443), H).serve_forever, daemon=True).start()

class Live:
    """the chip switched on, with its network"""
    def __init__(self, c):
        self.c = c; open("/tmp/live.bin", "wb").write(c.f); self.log = ""
        self.p = subprocess.Popen(["qemu-system-xtensa", "-drive", "file=/tmp/efuse.bin,if=none,format=raw,id=efuse", "-global", "driver=nvram.esp32.efuse,property=drive,value=efuse", "-global", "driver=timer.esp32.timg,property=wdt_disable,value=true",
            "-nographic", "-machine", "esp32", "-m", "4M", "-global", "driver=esp32.gpio,property=strap_mode,value=0x12", "-drive", "file=/tmp/live.bin,if=mtd,format=raw", "-nic", "user,model=open_eth,hostfwd=tcp:127.0.0.1:8080-:80,hostfwd=udp:127.0.0.1:8793-:8793"],
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        threading.Thread(target=self.read, daemon=True).start()
    def read(self):
        for x in iter(lambda: os.read(self.p.stdout.fileno(), 4096), b""): self.log += x.decode("latin-1")
    def off(self):
        self.p.kill(); self.p.wait(); self.c.f = bytearray(open("/tmp/live.bin", "rb").read()); return self.log
    def ask(self, path, body=None, head=True, t=30):
        try: return json.loads(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8080" + path, data=body, headers={"X-Aether": "1"} if head else {}), timeout=t).read())
        except urllib.error.HTTPError as e: return {"ok": False, "msg": "HTTP %d" % e.code}
        except (OSError, ValueError): return None
    def until(self, f, secs, what):
        end = time.time() + secs
        while time.time() < end:
            r = f()
            if r: return r
            time.sleep(0.3)
        ok(False, f"{what}: not within {secs} s; {self.ask('/api/state', t=3)}", self.log); return None
    def up(self): return self.until(lambda: (lambda j: j if j and j["net"] == "home" else None)(self.ask("/api/state", t=3)), 60, "the Door answers") or {}
    def home(self, secs=60):
        """BlueRetro is asked for: wait for it. Its settings are kept as they were when the chip restarted, before it could write to them itself"""
        n, snap, end = 1, None, time.time() + secs
        while time.time() < end and not re.search(BR, self.log):
            m = len(re.findall(r"rst:0x", self.log))
            if m > n: n = m; snap = open("/tmp/live.bin", "rb").read()
            time.sleep(0.02)
        self.says(BR, 3); time.sleep(1); self.off()
        if snap: print("     BlueRetro itself then wrote to", sum(self.c.f[i:i + 4096] != snap[i:i + 4096] for i in range(0x310000, ORDERS, 4096)), "sectors of its settings"); self.c.f[0x310000:ORDERS] = snap[0x310000:ORDERS]
        else: ok(False, "home: no restart seen", self.log)
    def says(self, text, secs=60): return self.until(lambda: re.search(text, self.log), secs, text)
    def fetch(self, secs=150):
        r = self.ask("/api/fetch", b""); ok(r and r["ok"], f"fetch begins: {r}")
        return self.until(lambda: (lambda j: j if j and not j["busy"] else None)(self.ask("/api/state", t=5)), secs, "the fetch ends") or {}
    def torn(self, path, part):
        """a piece that breaks off in the middle: no answer"""
        s = socket.create_connection(("127.0.0.1", 8080), 10); s.sendall(f"POST {path} HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Aether: 1\r\nContent-Length: {len(part)}\r\n\r\n".encode() + part[:len(part) // 3]); time.sleep(1); s.close()
    def give(self, signed, image, lost=()):
        """the Card Manager's own order of calls and its waits (AdapterNet.Give, then Tell "keep"): None, or what it would show the user"""
        a = self.ask("/api/signed", signed, t=10); t = time.time()
        if not a or not a["ok"]: return a["msg"] if a else "no answer to signed"
        have = stuck = n = 0
        while stuck < 10:
            part = image[have:have + 32768]; path = f"/api/image?off={have}"; n += 1; a = self.torn(path, part) if n in lost else self.ask(path, part, t=60)
            if not a: stuck += 1; time.sleep(0.5); continue
            if not a["ok"]: return a["msg"]
            if a["msg"] == "done": break
            if not 0 <= a["have"] < len(image): return f"have {a['have']}"
            stuck = 0 if a["have"] > have else stuck + 1; have = a["have"]
        else: return "no answer"
        j = self.ask("/api/state", t=5); ok(j and j["full"] == image[48:80].split(b"\0")[0].decode(), f"window: the version is in the state: {j}"); t2 = time.time(); a = self.ask("/api/keep", b"", t=30)
        print(f"     window: {n} pieces in {t2 - t:.1f} s, the answer to keep took {time.time() - t2:.1f} s"); return None if a and a["ok"] else a["msg"] if a else "no answer to keep"
def who(q=b"AETHER?1"):
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.settimeout(3); u.sendto(q, ("127.0.0.1", 8793))
    try: return u.recv(64)
    except OSError: return None
    finally: u.close()
def step(t):
    if len(fails) > 60: print("too many failures, stopped"); os._exit(1)
    print("%4.0f s  %s" % (time.time() - T0, t), flush=True)

BR = r"# [A-Z][a-z]+(?: \w+)? system : \d"
if os.environ.get("DIAG"):
    # one thing at a time. A: BlueRetro alone, cold, with the network card there. B: the same without it. C: the Door goes back (restart), without traffic on the
    # card's other side afterwards. D: the Door without a card, whole crash text
    def blue(name, L, secs=40):
        e = time.time() + secs
        while time.time() < e and not re.search(BR, L.log): time.sleep(0.3)
        print(name, "RUNS" if re.search(BR, L.log) else "STOPS", "| resets", re.findall(r"rst:\S+", L.log), "| last:", re.sub(r"\s+", " ", L.log)[-160:], flush=True)
    c = Chip(V, full=False); c.orders(); L = Live(c); L.up(); L.ask("/api/back", b""); L.until(lambda: "SW_CPU_RESET" in L.log, 30, "restart"); L.log = L.log[L.log.rfind("rst:"):]; blue("C card, back from the Door", L); L.off()
    c = Chip(V, full=False); c.orders(); r, l = c.power(wait=45, past=("PANIC", "DOOR")); print("E no card, the Door crashes and the same kind of restart follows:", r, re.findall(r"rst:\S+", l), re.sub(r"\s+", " ", l)[-160:])
    os._exit(0)
def whole(L, name): r = re.findall(r"rst:(0x\w+)", L.log); ok(r and set(r[1:]) == {"0x3"}, f"{name}: every restart is one of the whole chip: {r}")
if "wifi" in PARTS:
    step("a fresh adapter"); c = Chip(V, full=False); c.orders(); L = Live(c); j = L.up(); print(j)
    ok(j.get("ok") and j.get("blueretro") == V and not j.get("kept") and j.get("full") == "", f"first look: {j}", L.log)
    r = who(); ok(re.fullmatch(rb"AETHER!1 [0-9a-f]{12}", r or b""), f"the network question: {r}"); ok(who(b"AETHER?2") is None, "another question gets no answer"); L.off()
    step("the WiFi behind the Door")
    def wifi(ssid, pw, spoil=0):
        w = b"AETHWIFI" + bytes([len(ssid), len(pw)]) + ssid.ljust(32, b"\0") + pw.ljust(64, b"\0"); w += struct.pack("<I", zlib.crc32(w) ^ spoil); return w.ljust(4096, b"\xff")
    d = len(open(IMG + "/door-test.bin", "rb").read()); at = DOOR + (d + 4095) // 4096 * 4096
    for ssid, pw, spoil, want in ((b"Caf\xc3\xa9 24", b"correct horse", 0, "Caf\u00e9 24"), (b"open one", b"", 0, "open one"), (b"n" * 32, b"p" * 63, 0, "n" * 32), (b"n" * 31, b"p" * 63, 0, "n" * 31), ("\u00e9".encode() * 16, b"p" * 62, 0, "\u00e9" * 16), ("a\U0001f3ae\u3042".encode() * 4, b"p" * 63, 0, "a\U0001f3ae\u3042" * 4), (b"too long", b"p" * 64, 0, ""), (b"spoiled", b"12345678", 1, ""), (b"short", b"1234", 0, "")):
        c = Chip(V, full=False); c.f[at:at + 4096] = wifi(ssid, pw, spoil); c.orders(); L = Live(c); j = L.up(); L.off()
        ok(j.get("ssid") == want, f"WiFi {ssid}: {j.get('ssid')!r}", L.log); ok(set(c.f[at:at + 4096]) == {255}, f"WiFi {ssid}: its part is not erased"); ok(c.f[at + 4096:FULL] == c.first[at + 4096:FULL] and c.f[DOOR:at] == c.first[DOOR:at], "the Door around it changed")
        n = c.f[0x308000:COUNT]; ok(not want or (ssid in n and (not pw or pw in n)), f"WiFi {ssid}: not in our settings")
        r, l = c.power(); ok(r == "BLUERETRO", f"after the WiFi: {r}", l)
if "load" in PARTS:
    c = Chip(V, full=False); c.orders(); L = Live(c); L.up()
    r = L.ask("/api/keep", b""); ok(r and not r["ok"], f"keep with nothing there: {r}"); r = L.ask("/api/start", b""); ok(r and not r["ok"], f"start with nothing there: {r}")
    r = L.ask("/api/fetch", b"", head=False); ok(r and r["msg"] == "HTTP 403", f"without our header: {r}")
    step("files that must be refused")
    old = bytearray(one[:-32]); old[24 + 8 + 256:24 + 8 + 264] = b"\0" * 8; x = 0      # a firmware from before 0.1.2: no mark, everything else right
    for k in range(0, 8): x ^= one[24 + 8 + 256 + k]
    old[-1] ^= x; old = bytes(old) + hashlib.sha256(bytes(old)).digest()
    bad = one[:100000] + bytes([one[100000] ^ 1]) + one[100001:]
    for name, lst, img, cut in (("signed by a stranger", sign(one, key="other"), one, 0), ("the rehearsal's", sign(one, project="aether-wifi-adapter-one"), one, 0), ("another board's", sign(one, board="hw2-4mb"), one, 0), ("list changed", sign(one).replace(b"version = ", b"version = 9"), one, 0),
                                ("image damaged", sign(one), bad, 0), ("broken off", sign(one), one, 120000), ("no list", b"hello", one, 0), ("one that cannot live beside BlueRetro", sign(old), old, 0)):
        S.update(list=lst, image=img, cut=cut); j = L.fetch(); ok(j.get("text") and not j.get("full"), f"{name}: {j}"); print("    ", name, "->", j.get("text"))
    S["cut"] = 0; L.off(); c.untouched("refused files"); r, l = c.power(); ok(r == "BLUERETRO", f"after refused files: {r}", l)
    step("power off in the middle of the first install"); c.update(); L = Live(c); L.up(); S.update(list=sign(one), image=one, slow=0.1, sent=0); L.ask("/api/fetch", b""); L.until(lambda: S["sent"] > 100000, 60, "in the middle"); L.off(); S["slow"] = 0
    r, l = c.power(); ok(r == "BLUERETRO", f"cut first install: {r}", l); c.untouched("cut first install")
    step("install, keep"); c.update(); L = Live(c); L.up(); j = L.fetch(); print("    ", j); ok(j.get("full"), f"installed: {j}")
    r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep: {r}"); L.says("##DONE FULL"); L.off(); ok(c.f[FULL:FULL + len(one)] == one, "the full firmware is byte for byte the file"); c.untouched("installed"); r, l = c.power(); ok(r == "FULL", f"next power-on: {r}", l)
    step("three failed starts of the full firmware: the Door says so"); base = c.copy()
    for i in range(1): c.orders(); r, l = c.power(); ok(r == "FULL", f"quick start {i}: {r}", l)
    L = Live(c); j = L.up(); ok(j.get("start") == 5 and j.get("full") and j.get("kept"), f"failed starts: {j}", L.log); time.sleep(11); r = L.ask("/api/start", b""); ok(r and r["ok"], f"try again: {r}"); L.says("##DONE FULL"); L.off()
    c = base; n = Chip(V, full=False); n.orders(); r, l = n.power(wait=20); print("     a first start without a network card:", r, re.findall(r"Guru[^\r\n]*|abort[^\r\n]*|assert[^\r\n]*|ESP_ERROR[^\r\n]*|expression[^\r\n]*|Backtrace[^\r\n]*", l)[:5])
    step("update: asked for, cut in the middle, again"); do(c, CONFIRM, "FULL", "confirm"); do(c, ASK, "FULL", "ask"); L = Live(c); j = L.up(); ok(j.get("kept") and j.get("start") == 6 and j.get("full"), f"asked: {j}")
    S.update(slow=0.1, sent=0); L.ask("/api/fetch", b""); L.until(lambda: S["sent"] > 100000, 60, "in the middle"); L.off(); S["slow"] = 0
    L = Live(c); j = L.up(); ok(j.get("kept") and j.get("start") == 7 and not j.get("full"), f"after the cut: the Door, and no half firmware: {j}")
    r = L.ask("/api/start", b""); ok(r and not r["ok"], "a half firmware is not started"); j = L.fetch(); ok(j.get("full"), f"second try: {j}"); time.sleep(11)
    r = L.ask("/api/start", b""); ok(r and r["ok"], f"start: {r}"); L.says("##DONE FULL"); L.off(); c.untouched("updated")
    step("by hand, in pieces"); do(c, ASK, "FULL", "ask again"); L = Live(c); L.up()
    r = L.ask("/api/image?off=0", one[:32768]); ok(r and not r["ok"], f"an image nobody announced: {r}"); r = L.ask("/api/signed", sign(one, key="other")); ok(r and not r["ok"], f"a stranger's file: {r}")
    r = L.ask("/api/signed", sign(one)); ok(r and r["ok"], f"announced: {r}")
    r = L.ask("/api/image?off=0", one[:32768]); ok(r and r["have"] == 32768, f"first piece: {r}"); r = L.ask("/api/image?off=65536", one[65536:98304]); ok(r and r["ok"] and r["have"] == 32768, f"a gap: {r}"); r = L.ask("/api/image?off=16384", one[16384:49152]); ok(r and r["have"] == 49152, f"sent again: {r}")
    at = 49152
    while r and r["ok"] and r["msg"] != "done" and at < len(one): r = L.ask(f"/api/image?off={at}", one[at:at + 32768]); at = r["have"] if r and r["have"] else at
    ok(r and r["msg"] == "done", f"whole: {r}"); j = L.ask("/api/state"); ok(j and j["full"], f"by hand: {j}"); time.sleep(11); L.off(); ok(c.f[FULL:FULL + len(one)] == one, "by hand: byte for byte")
    step("back by the page"); L = Live(c); time.sleep(0); L.says("##DONE FULL"); L.off(); do(c, ASK, "FULL", "ask for back"); L = Live(c); L.up(); r = L.ask("/api/back", b""); ok(r and r["ok"], f"back: {r}"); L.home(); whole(L, "back by the page")
    ok(set(c.f[0x308000:COUNT]) == {255}, "our settings are gone"); c.untouched("back"); seq(c, "back stays", ["BLUERETRO"] * 2)
if "window" in PARTS:
    step("the Card Manager's own calls, with the full firmware that is handed out"); real = open("/o/rh/full-one.bin", "rb").read(); c = Chip(V, full=False); c.orders(); L = Live(c); L.up()
    r = L.give(sign(real, project="aether-wifi-adapter-one"), real); ok(r and r.startswith("no answer") is False, f"the other set's firmware is refused with a reason: {r}"); print("     the other set's:", r)
    r = L.give(sign(real), real, lost=(3, 9)); ok(r is None, f"window: {r}", L.log); L.says(r"Project name: +aether-wifi-adapter[\r\n\x1b]", 90); time.sleep(3); L.off(); ok(c.f[FULL:FULL + len(real)] == real, "window: byte for byte the file"); c.untouched("window")
    for i in range(6):                                  # no radio in the emulated chip: it crashes there, and after three such starts the Door is back
        L = Live(c); e = time.time() + 40
        while time.time() < e and "##DOOR UP" not in L.log: time.sleep(0.3)
        up = "##DOOR UP" in L.log; j = L.up() if up else {}; L.off()
        if up: break
    print("     power-on", i + 1, "after it: the Door", j); ok(up and j.get("start") == 5, f"the Door after failed starts: {j}", L.log); c.untouched("window, after failed starts")
    step("the very file for the first tester, on a chip of revision 1.0: the emulated memory's maker is not known to it"); d = open("/o/thedoor-only1.bin", "rb").read(); w = b"AETHWIFI" + bytes([8, 13]) + b"home net".ljust(32, b"\0") + b"correct horse".ljust(64, b"\0")
    c = Chip(V + "@ED", full=False, door=d.ljust((len(d) + 4095) // 4096 * 4096, b"\xff") + w + struct.pack("<I", zlib.crc32(w))); r, l = c.power(wait=25, past=("PANIC",)); say = re.findall(r"Aether Door [^\r\n]*", l); print("    ", say, r)
    ok(say and "maker c8" in say[0], f"it runs, refuses and says why: {say}", l); ok("osi_nvs_open fail" not in l and "Failed to deinit Wi-Fi" not in l, "a Door that refuses still starts its WiFi", l); c.untouched("the first tester's file")
if "button" in PARTS:
    step("back by the button"); c = Chip(V, full=False); c.update(); c.install(); c.orders(); L = Live(c); L.up(); r = L.ask("/api/keep", b""); ok(r and r["ok"], f"keep again: {r}"); L.says("##DONE FULL"); L.off(); do(c, ASK, "FULL", "ask for the button")
    for o, name in ((10, "a button that is stuck"), (11, "a button held since the start")):
        c.orders(o); L = Live(c); L.up(); time.sleep(32); j = L.ask("/api/state"); L.off(); ok(j and j["kept"] and "rst:" not in L.log[L.log.find("rst:") + 4:], f"{name} does nothing: {j}", L.log); do(c, ASK, "FULL", name + ": ask again")
    c.orders(BUTTON); L = Live(c); L.up(); L.home(90); whole(L, "back by the button"); c.orders(); c.untouched("button"); seq(c, "button stays", ["BLUERETRO"] * 2)
    for o, bad, text in ((22, None, "revision 3.1"), (23, None, "maker ef"), (0, 0x1000, "starts it")):
        step(f"refused: {text}"); c = Chip(V, full=False); at = DOOR + (len(open(IMG + "/door-test.bin", "rb").read()) + 4095) // 4096 * 4096; w = b"AETHWIFI" + bytes([8, 13]) + b"home net".ljust(32, b"\0") + b"correct horse".ljust(64, b"\0"); c.f[at:at + 110] = w + struct.pack("<I", zlib.crc32(w)); c.first = bytes(c.f)
        if bad: c.f[bad + len(parts(V)[0]) - 1] ^= 1; c.first = bytes(c.f)          # the last byte of its own checksum: the chip does not look at it, we do
        c.orders(o); L = Live(c); j = L.up(); ok(not j.get("ok") and text in j.get("why", ""), f"{text}: {j}", L.log); ok(text in L.log, f"{text}: not in the log"); ok("##WIFI 1 lent" in L.log, f"{text}: it does not know the WiFi that came with it", L.log); ok(not any(x in L.log + json.dumps(j) for x in ("home net", "correct horse")), f"{text}: the WiFi details are shown: {j}"); print("    ", j.get("why"))
        for path, body in (("/api/fetch", b""), ("/api/signed", sign(one)), ("/api/keep", b""), ("/api/start", b"")): r = L.ask(path, body); ok(r and not r["ok"], f"{text}: {path}: {r}")
        L.off(); c.untouched(text); ok(c.f[DOOR:0x310000] == c.first[DOOR:0x310000], f"{text}: something was written"); c.orders(); seq(c, f"{text}: BlueRetro is back", ["BLUERETRO"] * 2)
    step("an adapter we do not know"); c = Chip(V, full=False); c.f[0x10000 + 48] ^= 1; c.first = bytes(c.f); c.orders(); own = bytes(c.f[0x210000:0x310000]); L = Live(c); j = L.up(); ok(not j.get("ok") and j.get("why"), f"refused: {j}"); print("    ", j.get("why"))
    r = L.ask("/api/fetch", b""); ok(r and not r["ok"], "no fetch there"); r = L.ask("/api/signed", sign(one)); ok(r and not r["ok"], "no upload there"); r = L.ask("/api/keep", b""); ok(r and not r["ok"], "no keep there"); L.off(); ok(c.f[0x210000:0x310000] == own, "nothing written there"); c.untouched("unknown")
print(f"{checks[0]} checks, {len(fails)} failed, {time.time() - T0:.0f} s"); os._exit(bool(fails))
