"""The emulated adapter and its update server, taken through every case. In the container only."""
import http.server, json, os, shutil, signal, socket, ssl, subprocess, sys, threading, time, urllib.request
sys.path.insert(0, "/t"); import make_channel as mc
name = sys.argv[1]; part = sys.argv[2]; T0 = time.time(); IMG = "/t/img/"; F = "/tmp/f.bin"; shutil.copy(IMG + "flash.bin", F)
S = dict(hs=0, channel=b"", files={}, slow=0, sent=0, cert="root", cut=0); log = open("/t/%s.log" % name, "w")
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
        try: r.settimeout(60); time.sleep(S['hs']); r = ctx[S["cert"]].wrap_socket(r, server_side=True)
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
def start(wdt="true"):
    global q, n; n += 1
    q = subprocess.Popen("exec qemu-system-xtensa -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse -global driver=nvram.esp32.efuse,property=drive,value=efuse -global driver=timer.esp32.timg,property=wdt_disable,value=%s -nographic -machine esp32 -m 4M -global driver=esp32.gpio,property=strap_mode,value=0x12 -drive file=%s,if=mtd,format=raw -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:8080-:80 >> /t/%s.ser 2>&1 < /dev/null" % (wdt, F, name), shell=True)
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

def at(l): return ((ask("/do?at:AT%U" + l) or {}).get("at") or "").strip()
def up(v): return until(lambda: (lambda j: j if j and j["v"] == v else None)(ask("/do?x")), 90, "up as " + v)
def poll(want, secs, what):
    """the Saturn asks once a second, as its menu does, until the answer begins with want"""
    t = time.time(); seen = []
    while time.time() - t < secs:
        a = at("?"); seen.append(a)
        if a.startswith(want): return time.time() - t, seen
        time.sleep(1)
    OK(False, "%s: no %s in %d s; last %s" % (what, want, secs, seen[-3:])); return None, seen
def ser(): return open("/t/%s.ser" % name, errors="replace").read()
def fresh(v="0.1.2", key="first"):
    if q and q.poll() is None: power_off()
    shutil.copy(IMG + "flash.bin", F); S.update(slow=0, cut=0, hs=0, cert="root"); channel(v, key); start(); return up("0.1.1")
def dial(what, most=1000):
    ask("/do?dial"); j = until(lambda: (lambda j: j if j and j["placed"] else None)(ask("/do?x")), 20, "the dial is placed")
    OK(j and j["placed"] <= most, "%s: the dial is placed after %s ms" % (what, j and j["placed"])); return j
def offered(what): s, _ = poll("%U:1,0.1.2 OK", 60, what); return s
def ready(what=""):
    """asked for, installed"""
    OK(at("=1") == "OK", "Update now is taken " + what); s, a = poll("%U:3,0.1.2 OK", 200, "installed " + what); return s, a
def ask_restart():
    OK(at("=R") == "OK", "the restart is taken"); return up("0.1.2")
open("/t/%s.ser" % name, "w").close()
if part == "a":
    fresh(); ask("/do?low"); s = offered("the first look"); j = ask("/do?low")
    OK(s is not None and j["up"] < 25000, "offered %.1f s after the page is up, %.1f s after power-on, with the Saturn asking every second; free at its lowest %d, now %d" % (s or -1, j["up"] / 1000, j["low_free"], j["free"]))
    for _ in range(12): at("?"); time.sleep(1)
    OK(at("?") == "%U:1,0.1.2 OK", "not asked for: nothing is installed while the Saturn talks")
    OK(at("=R") == "ERROR", "nothing to restart into")
    ask("/do?low"); s, a = ready(); j = ask("/do?low"); say("     installed %.0f s after Update now, the Saturn asking every second; free at its lowest %d; answers %s" % (s or -1, j["low_free"], sorted(set(a))[:4] + sorted(set(a))[-3:]))
    p = [int(x[5:].split()[0]) for x in a if x.startswith("%U:2,")]; OK(p == sorted(p) and len(set(p)) > 3, "the percent only rises: %s" % p)
    time.sleep(8); OK(ask("/do?x")["v"] == "0.1.1", "no restart by itself")
    ask_restart(); dial("Update now, restart, straight online", 1500); OK("good: the Saturn dials" in ser(), "noted as good at the dial: " + ser().split("this version is ")[-1].split("\n")[0][:60])
    time.sleep(3); power_off(); start(); OK(up("0.1.2") is not None, "power off from the room, power on: the new version")
    # ---- the power goes, and the old one back by itself
    fresh(); offered("again"); k = 0
    size = len(S["files"]["/fw-0.1.2.bin"])
    for at_ in (size // 8, size * 5 // 8, size * 3 // 4):
        S["slow"] = 0.03; S["sent"] = 0; at("=1"); until(lambda: S["sent"] > at_, 90, "in the middle"); power_off(); k = S["sent"]; S["slow"] = 0; start(); OK(up("0.1.1") is not None, "power off with %d bytes sent: the old version runs" % k); OK(offered("after it") is not None, "and the offer is back")
    ready("after three cuts"); power_off(); start(); OK(up("0.1.2") is not None, "power off instead of the restart: the new version")
    for k in range(3):
        power_off(); start(); OK(up("0.1.1") is not None, "switched off before it is noted as good, time %d: the old one is back" % (k + 1)); OK(offered("after it") is not None, "and it is offered again, not called a failure")
        ready(); power_off(); start(); up("0.1.2")
    for _ in range(40):
        if "good: up for a while" in ser(): break
        time.sleep(1)
    OK("good: up for a while" in ser(), "left alone it is noted as good"); power_off(); start(); OK(up("0.1.2") is not None, "and stays")
    # ---- straight online from the first second, a long call, off from the room
    fresh(); offered("again"); ready(); power_off(); start(); up("0.1.2"); dial("straight online at power-on", 1500); time.sleep(45); power_off(); start(); OK(up("0.1.2") is not None, "a long call, power off from the room: the new version stays")
elif part == "b":
    fresh(); S["hs"] = 6; ask("/api/self", b"check=1"); until(lambda: ask("/api/self")["looking"], 40, "a look begins"); time.sleep(1.5); dial("in the middle of the short look"); S["hs"] = 0; ask("/do?hang"); time.sleep(3); OK(at("?") == "%U:0 OK", "a look that a dial broke off found nothing: the next one is due in half an hour"); ask("/api/self", b"check=1"); OK(offered("after the call") is not None, "looked again when it is asked to")
    for w in (0, 0.4, 0.9, 1.6, 2.5, 4):
        time.sleep(3); at("=1"); until(lambda: at("?").startswith("%U:2"), 10, "it runs"); time.sleep(w); dial("%.1f s into an install that was asked for" % w); OK(at("=1") == "ERROR", "in a call: no"); time.sleep(1.5); j = ask("/api/self"); OK(not j["looking"] and not j["installed"], "in the call nothing is fetched or installed"); ask("/do?hang"); OK(offered("after it") is not None, "offered again")
    S["slow"] = 0.03; S["sent"] = 0; at("=1"); until(lambda: S["sent"] > 300000, 90, "in the middle"); dial("in the middle of the download"); time.sleep(1.5); j = ask("/api/self"); OK(not j["looking"] and not j["installed"], "in the call the download has ended, nothing is installed"); ask("/do?hang"); S["slow"] = 0; OK(offered("after it") is not None, "offered again after the download")
    S["cut"] = 300000; at("=1"); s, a = poll("%U:4,70 OK", 90, "the network breaks off"); OK(s is not None, "told"); S["cut"] = 0; ready("after that")
    fresh(); offered("again"); channel("0.1.2", "unknown"); at("=1"); OK(poll("%U:4,6 OK", 60, "signed by another")[0] is not None, "a wrong signature is told"); channel("0.1.2", spoil=400000); at("=1"); s, a = poll("%U:4", 200, "damaged"); say("     damaged:", a[-1])
    channel("0.1.2"); ask("/do?pig=50000"); at("=1"); OK(poll("%U:4,66 OK", 60, "too little memory")[0] is not None, "too little memory is told"); ask("/do?pig=0"); ready("with the memory back")
    fresh(); offered("again"); ask("/do?stay2"); time.sleep(2.5); OK(at("?") == "%U:0 OK" and at("=1") == "ERROR", "a player comes back from a game: nothing is offered"); OK(ask("/do?x")["stay"] == 2, "and its helper stays")
    ask("/do?stay1"); offered("the player said goodbye"); OK(ask("/do?x")["stay"] == 1, "the offer alone ends nothing"); ready("ends the wait"); OK(ask("/do?x")["stay"] == 0, "the helper went")
    fresh(); offered("again"); OK(at("=L") == "OK" and at("?") == "%U:0 OK", "Later"); time.sleep(3); OK(at("?") == "%U:0 OK", "and stays so")
    until(lambda: (ask("/api/self") or {}).get("installed"), 150, "behind it, once the Saturn is quiet, it is installed"); OK(at("?") == "%U:0 OK", "still not offered"); time.sleep(10); OK(ask("/do?x")["v"] == "0.1.1", "no restart by itself"); power_off(); start(); OK(up("0.1.2") is not None, "the next power-on starts it")
elif part == "c":
    fresh("0.1.3-crashtest")
    for k in (1, 2):
        b0 = ser().count("BOOT 0.1.3"); until(lambda: (ask("/api/self") or {}).get("installed"), 150, "installed unasked"); OK(at("?") == "%U:0 OK", "a version with letters is not offered"); power_off(); start(); until(lambda: ser().count("BOOT 0.1.3") > b0, 60, "it starts"); OK(up("0.1.1") is not None, "it crashes, time %d: the old one is back" % k)
    until(lambda: "twice" in (ask("/api/self") or {}).get("text", ""), 60, "after two crashes it is left alone"); say("     ", ask("/api/self"))
    fresh("0.1.4-hangtest"); until(lambda: (ask("/api/self") or {}).get("installed"), 150, "installed"); power_off(); start("false"); t = time.time(); until(lambda: "BOOT 0.1.4" in ser(), 60, "it starts")
    j = until(lambda: ask("/do?x"), 200, "a hang ends in the old version"); OK(j and j["v"] == "0.1.1", "it hangs: the old one is back after %.0f s" % (time.time() - t)); say("     " + " | ".join(l for l in ser().split("\n") if "wdt" in l.lower())[-300:])
    fresh(); power_off(); start("false"); up("0.1.1"); offered("with the watchdog"); ready("with the watchdog"); ask_restart(); time.sleep(130); OK(ask("/do?x")["v"] == "0.1.2" and "task_wdt" not in ser().split("BOOT 0.1.2")[-1], "a healthy version is not disturbed by the watchdog")
else: OK(False, "no such part: " + part)
if q and q.poll() is None: power_off()
say("DONE %s, %d failed" % (part, len(fails))); [say("  ", f) for f in fails]; os._exit(1 if fails else 0)
