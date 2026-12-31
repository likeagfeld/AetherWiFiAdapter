"""Candidate 1's finished file, sent by hand as the page sends it, to the slot code on an emulated chip; then its start."""
import json, shutil, signal, subprocess, sys, time, urllib.request
name = sys.argv[1]; V = sys.argv[2] if len(sys.argv) > 2 else "0.1.9"; C = open("/i/aether-wifi-adapter-%s.bin" % V, "rb").read(); F = "/tmp/f.bin"; shutil.copy("/tmp/flash.bin", F); T0 = time.time(); fails = []
def say(*a): print("%5.0f" % (time.time() - T0), *a, flush=True)
def OK(c, w): say("ok  " if c else "FAIL", w); c or fails.append(w)
q = None
def start():
    global q
    q = subprocess.Popen("exec qemu-system-xtensa -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse -global driver=nvram.esp32.efuse,property=drive,value=efuse -global driver=timer.esp32.timg,property=wdt_disable,value=true -nographic -machine esp32 -m 4M -global driver=esp32.gpio,property=strap_mode,value=0x12 -drive file=%s,if=mtd,format=raw -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:8080-:80 >> /t/%s.ser 2>&1 < /dev/null" % (F, name), shell=True)
def off(): q.send_signal(signal.SIGKILL); q.wait()
def ser(): return open("/t/%s.ser" % name, errors="replace").read()
def ask(p, body=None, t=60):
    try: return json.loads(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8080" + p, data=body), timeout=t).read())
    except (OSError, ValueError): return None
def up(secs=60):
    e = time.time() + secs
    while time.time() < e:
        j = ask("/do?low", t=3)
        if j: return j
        time.sleep(0.5)
def piece(b, at, n=65536): return ask("/api/update?off=%d&total=%d" % (at, len(b)), b[at:at + n])
def send(b, stop=None):
    at = 0; tries = 0; j = None
    while tries < 20 and (stop is None or at < stop):
        j = piece(b, at)
        if j is None or (not j["ok"] and not j["again"]) or j["done"]: return j
        tries = 0 if j["ok"] else tries + 1; at = j["have"] if j["total"] == len(b) else 0
    return j
open("/t/%s.ser" % name, "w").close(); start(); j = up(); OK(j and j["version"] == "0.1.0" and j["slot"] == "ota_0", "the old firmware runs: %s" % j)
j = send(open("/tmp/old.bin", "rb").read()[:4000] + b"\0" * 9000); OK(j and not j["ok"] and not j["done"], "a file that is no firmware: %s" % (j and j["msg"]))
x = C[:700000] + bytes([C[700000] ^ 1]) + C[700001:]; j = send(x); OK(j and not j["ok"] and not j["done"], "one byte wrong: %s" % (j and j["msg"]))
j = send(C, 200000); h = j["have"]; OK(h >= 200000, "part-way in: %d" % h)
j = piece(C, h + 65536); OK(j and j["again"] and j["have"] == h, "a piece from too far on is not taken")
ask("/do?busy1"); j = piece(C, h); OK(j and j["again"] and j["have"] == h, "in a call: %s" % (j and j["msg"])); ask("/do?busy0")
j = piece(C, h - 65536); OK(j and j["ok"] and j["have"] == h, "a piece sent twice changes nothing"); off(); say("power off part-way")
start(); j = up(); OK(j and j["version"] == "0.1.0", "the old firmware is still there")
t = time.time(); j = send(C); OK(j and j["done"], "the whole file, in pieces, %.0f s: %s" % (time.time() - t, j and j["msg"]))
e = time.time() + 90
while time.time() < e and "Aether WiFi Adapter " + V not in ser(): time.sleep(1)
OK("Loaded app from partition at offset 0x1f0000" in ser(), "the bootloader takes the other slot"); OK("Aether WiFi Adapter " + V in ser(), "the candidate runs from it"); OK("set-up mode: join the WiFi network" in ser() or time.sleep(6) or "set-up mode: join the WiFi network" in ser(), "and comes as far as its radio, which this chip does not have")
j = up(90); OK(j and j["version"] == "0.1.0" and j["slot"] == "ota_0", "it could not go on: the old firmware is back by itself: %s" % j)
say("starts of the candidate: %d" % ser().count("Aether WiFi Adapter " + V)); time.sleep(8); off(); start(); j = up(); OK(j and j["version"] == "0.1.0", "and stays after a power cycle")
j = send(C); OK(j and j["done"], "the same file is taken again"); off()
say("DONE, %d failed" % len(fails)); [say("  ", f) for f in fails]; sys.exit(1 if fails else 0)
