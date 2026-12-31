"""The emulated adapter with 0.1.0's update code and its update server: the finished next version, a power cut halfway. In the container only."""
import http.server, json, os, shutil, signal, socket, ssl, subprocess, sys, threading, time, urllib.request
sys.path.insert(0, "/t"); import make_channel as mc
name, V = sys.argv[1:3]; T0 = time.time(); IMG = "/i/aether-wifi-adapter-"; F = "/tmp/f.bin"; shutil.copy("/tmp/flash.bin", F)
S = dict(channel=b"", files={}, slow=0, sent=0, cert="root", cut=0); log = open("/t/%s.log" % name, "w")
def say(*a): print("%5.0f" % (time.time() - T0), *a, flush=True); print("%5.0f" % (time.time() - T0), *a, file=log, flush=True)
fails = []
def OK(c, what): say("ok  " if c else "FAIL", what); c or fails.append(what)
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def do_GET(self):
        b = S["channel"] if self.path == "/channel.txt" else S["files"].get(self.path)
        if b is None: self.send_response(404); self.send_header("Content-Length", "0"); self.end_headers(); return
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.send_header("Content-Type", "text/plain"); self.send_header("Connection", "close"); self.end_headers()
        S["sent"] = 0
        try:
            for i in range(0, len(b), 4096):
                if S["cut"] and i > S["cut"]: self.connection.close(); return
                self.wfile.write(b[i:i + 4096]); S["sent"] = i + 4096
                if S["slow"]: time.sleep(S["slow"])
        except OSError: say("     the adapter closed at", S["sent"])
    def log_message(self, *a): pass
ctx = {}
for c in ("root", "other"): ctx[c] = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx[c].load_cert_chain("/t/certs/%s.pem" % c)
class Srv(http.server.ThreadingHTTPServer):
    daemon_threads = True
    def finish_request(self, r, a):
        try: r.settimeout(60); r = ctx[S["cert"]].wrap_socket(r, server_side=True)
        except (OSError, ssl.SSLError) as e: say("     handshake:", str(e)[:90]); return
        super().finish_request(r, a)
    def handle_error(self, r, a): say("     server:", str(sys.exc_info()[1])[:90])
threading.Thread(target=Srv(("127.0.0.1", 443), H).serve_forever, daemon=True).start()
def channel(v, key="first", spoil=None):
    p = IMG + v + ".bin"; mc.sign("/t/keys/%s.pem" % key, p, "https://10.0.2.2/fw-%s.bin" % v, "/tmp/ch.txt")
    b = open(p, "rb").read()
    if spoil: b = b[:spoil] + bytes([b[spoil] ^ 1]) + b[spoil + 1:]
    S["channel"] = open("/tmp/ch.txt", "rb").read(); S["files"] = {"/fw-%s.bin" % v: b}
q = None; n = 0
def start():
    global q, n; n += 1
    q = subprocess.Popen("exec qemu-system-xtensa -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse -global driver=nvram.esp32.efuse,property=drive,value=efuse -global driver=timer.esp32.timg,property=wdt_disable,value=true -nographic -machine esp32 -m 4M -global driver=esp32.gpio,property=strap_mode,value=0x12 -drive file=%s,if=mtd,format=raw -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:8080-:80 >> /t/%s.ser 2>&1 < /dev/null" % (F, name), shell=True)
def power_off(): q.send_signal(signal.SIGKILL); q.wait()
def ask(path, body=None, t=4):
    try: return json.loads(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8080" + path, data=body), timeout=t).read())
    except (OSError, ValueError): return None
def until(f, secs, what):
    e = time.time() + secs
    while time.time() < e:
        r = f()
        if r: return r
        time.sleep(0.4)
    OK(False, "no end in %d s: %s; last %s" % (secs, what, ask("/api/self"))); return None
def up(v=None): return until(lambda: (lambda j: j if j and (v is None or j["version"] == v) else None)(ask("/api/self")), 60, "up as %s" % v)
def look(text, secs=150, press=True):
    """a look asked for, and its answer"""
    if press: ask("/api/self", b"check=1")
    until(lambda: (ask("/api/self") or {}).get("looking"), 30, "a look begins")
    j = until(lambda: (lambda j: j if j and not j["looking"] and j["looked_s"] >= 0 else None)(ask("/api/self")), secs, "a look ends")
    OK(j and text in j["text"], "%s (%s)" % (text, j and j["text"])); return j
open("/t/%s.ser" % name, "w").close()
ser = lambda: open("/t/%s.ser" % name, errors="replace").read(); runs = lambda: ser().count("Aether WiFi Adapter " + V)
channel(V); size = len(S["files"]["/fw-%s.bin" % V]); S["channel"], held = None, S["channel"]
start(); j = up("0.1.0"); OK(j is not None, "0.1.0's update code runs; the file waiting is %d B" % size); time.sleep(8)
S["channel"] = held; S["slow"] = 0.03; S["sent"] = 0; ask("/api/self", b"check=1"); until(lambda: S["sent"] > size // 2, 120, "halfway"); power_off(); k = S["sent"]
OK(size // 2 <= k < size * 3 // 4, "the power goes with %d of %d bytes sent" % (k, size)); S["channel"] = None; S["slow"] = 0; start(); j = up("0.1.0"); OK(j is not None and not runs(), "after it: 0.1.0 by itself, the half file never ran"); time.sleep(8)
S["channel"] = held; ask("/do?low"); ask("/api/self", b"check=1"); until(lambda: (ask("/api/self") or {}).get("installed") or runs(), 150, "installed"); say("memory over the install:", ask("/do?low"))
until(lambda: runs(), 90, "the new version starts"); OK("Loaded app from partition at offset 0x1f0000" in ser(), "the bootloader takes the other slot"); OK(runs() > 0, V + " runs from it, unasked")
until(lambda: "set-up mode: join the WiFi network" in ser(), 30, "its radio"); OK("set-up mode: join the WiFi network" in ser(), "and comes as far as its radio, which this chip does not have")
S["channel"] = None; j = up("0.1.0"); OK(j is not None, "it could not go on without a radio: 0.1.0 is back by itself"); say("starts of the new one:", runs())
power_off(); start(); OK(up("0.1.0") is not None, "and stays after a power cycle")
power_off(); say("DONE, %d failed" % len(fails)); [say("  ", f) for f in fails]; os._exit(1 if fails else 0)
