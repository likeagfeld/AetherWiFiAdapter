"""In the container: the switches, the fall back to "all off", the measure and the way back to 0.2.0, on the emulated chip."""
import json, os, re, signal, socket, subprocess, time, urllib.request
import sys; PART = sys.argv[1]; PO = 8080 + int(PART); UD = 20099 + int(PART); SER = "/tmp/ser%s.txt" % PART; F = "/tmp/f%s.bin" % PART; T0 = time.time(); fails = []; q = None
def say(*a): print("%5.0f" % (time.time() - T0), *a, flush=True)
def OK(c, what): say("ok  " if c else "FAIL", what); c or fails.append(what)
def ask(p, t=4):
    try: return json.loads(urllib.request.urlopen("http://127.0.0.1:%d" % PO + p, timeout=t).read())
    except (OSError, ValueError): return None
# This emulator (before its commit 36f94b5df of 2026-11-06) can leave a CPU interrupt line high when its source is routed away. A chip that crashes
# with its timer's interrupt pending then dies in every next start, at the timer's set-up, by a jump to 0. On silicon the line falls with its source.
# Exactly that, three times in a row at the end of the log: the part ends with 77 and in.sh begins it anew. Any other crash stays a fault.
STUCK = r"flash io: dio\s+Guru Meditation Error: Core  0 panic'ed \(InstrFetchProhibited\)[^\n]*\n\s*Core  0 register dump:\s+PC      : 0x00000000"
def stuck(t): b = t.split("rst:0x")[1:]; return len(b) > 3 and all(re.search(STUCK, x) for x in b[-4:-1])
def emulator():
    if stuck(ser()): say("STUCK in the emulator's own fault, not counted: this part begins anew"); off(); os._exit(77)
def until(f, secs, what):
    e = time.time() + secs
    while time.time() < e:
        r = f()
        if r: return r
        time.sleep(0.5)
    emulator()
    OK(False, "no end in %d s: %s" % (secs, what)); return None
def start():
    global q
    q = subprocess.Popen("exec qemu-system-xtensa -drive file=/tmp/efuse%s.bin,if=none,format=raw,id=efuse -global driver=nvram.esp32.efuse,property=drive,value=efuse -global driver=timer.esp32.timg,property=wdt_disable,value=true -nographic -machine esp32 -m 4M -global driver=esp32.gpio,property=strap_mode,value=0x12 -drive file=%s,if=mtd,format=raw -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:%d-:80,hostfwd=udp:127.0.0.1:%d-:20099 >> %s 2>&1 < /dev/null" % (PART, F, PO, UD, SER), shell=True)
def off(): q.send_signal(signal.SIGKILL); q.wait()
def ser(): return open(SER, errors="replace").read()
def boots(): return ser().count("BOOT ")
def runs(v, n, secs=60): return until(lambda: (lambda j: j if j and j["v"] == v and boots() > n else None)(ask("/do?x")), secs, "up as " + v)
def way(w):
    n = boots(); ask("/do?way=" + w); return runs(M, n), ask("/way")
M = "0.2.0-measuring"; start(); j = runs("0.2.0", 0); OK(j and j["slot"] == "ota_0", "0.2.0 in the first place")
n = boots(); ask("/do?go"); j = runs(M, n); w = ask("/way"); OK(j and j["slot"] == "ota_1" and w["way"] == "off" and w["other"] == "0.2.0", "the measuring image in the second, all off: %s" % w)
OK(j["tx"] == 1 and j["rx"] == 1 and ask("/do?tos")["tos"] == [0] * 6, "all off: both bundlings on, no packet marked")
until(lambda: (ask("/do?x") or {}).get("state") == 2, 40, "confirmed")
if PART == "1":
    for name, tx, rx, tos in (("voice", 1, 1, [192, 0, 192, 192, 0, 192]), ("send1", 0, 1, [0] * 6), ("take1", 1, 0, [0] * 6), ("low", 1, 1, [0] * 6), ("portoff", 1, 1, [0] * 6), ("bg", 1, 1, [0] * 6), ("20mhz", 1, 1, [0] * 6)):
        j, w = way(name); t = ask("/do?tos")["tos"]; OK(w["way"] == name and (j["tx"], j["rx"], t) == (tx, rx, tos), "%s alone: send %d, receive %d, marks %s" % (w["way"], j["tx"], j["rx"], t))
        OK(ask("/way")["port_loop"] == (name != "portoff"), name + ": the Saturn's port is served in every setting but its own")
        OK(("802.11b/g was refused" in ser().split("BOOT ")[-1]) == (name == "bg"), "the b/g call is made in its own setting only")
        OK(("20 MHz was refused" in ser().split("BOOT ")[-1]) == (name == "20mhz"), "the 20 MHz call is made in its own setting only")
    OK(ask("/way")["pings"] == {"in": 0, "answered": 0, "given_up": 0}, "pings are counted"); OK(len(ask("/way")["sender"]["table"]) == 24, "the sender's state is told: %s" % ask("/way")["sender"])
    OK("NAME32 kept" in ser() and "NAME32 LOST" not in ser(), "a WiFi name of 32 characters comes back")
    OK(ask("/do?way=fast")["bad"] not in ("", "-") and ask("/way")["way"] == "20mhz", "an unknown word changes nothing")
    ask("/do?echo=10"); until(lambda: ask("/way")["to_go"] == 0, 30, "measured"); time.sleep(3); w = ask("/way"); u, v = w["usual"], w["voice"]
    OK(u["sent"] == v["sent"] == 50 and u["left"][0] == v["left"][0] == 0 and u["back"][0] + v["back"][0] <= 2 and u["back"][1] > 0, "the measure: usual %s voice %s" % (u, v))
    OK(w["frames"]["confirmed"] > 50 and w["frames"]["given_up"] == 0, "frames counted: %s" % w["frames"]); OK(ask("/do?air=20")["bad"] == "Not joined." and not ask("/way")["air"]["listening"], "no radio: it does not listen")
    OK(ask("/do?dir=2")["bad"] != "-", "the driver's own table is asked for: %s" % ask("/do?dir=2")["bad"]); ask("/do?dir=1"); so = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); so.settimeout(2); a = []
    for i in range(20):
        if i in (5, 6, 7): continue                 # three that never came to the adapter
        so.sendto(b"AWD1" + i.to_bytes(4, "big") + bytes(24), ("127.0.0.1", UD)); r = so.recv(64); a.append((int.from_bytes(r[4:8], "big"), int.from_bytes(r[8:12], "big")))
    OK(a[-1] == (19, 17) and a[0] == (0, 1), "counted both ways: 20 meant, the adapter says %d" % a[-1][1])
def again():                                    # the measuring image once more, all off, confirmed
    n = boots(); ask("/do?go"); runs(M, n); w = ask("/way"); OK(w and w["way"] == "off", "again: it starts with all off"); until(lambda: (ask("/do?x") or {}).get("state") == 2, 40, "confirmed")
def home(n, what, secs=60):
    j = runs("0.2.0", n, secs); OK(j and j["slot"] == "ota_0", what); until(lambda: (ask("/do?x") or {}).get("state") == 2, 40, "0.2.0 confirmed")
if PART == "1":
    n = boots(); off(); start(); home(n, "the power was off, in 20 MHz and confirmed: 0.2.0 by itself")
    again(); w = ask("/way"); OK((w["reset"], w["reset_before"]) == (3, 1), "it says how it started, and that the power was off before: %s" % [w["reset"], w["reset_before"]]); n = boots(); ask("/do?crash"); home(n, "it crashed: 0.2.0 by itself")
    again(); w = ask("/way"); OK((w["reset"], w["reset_before"]) == (3, 4), "and that it crashed before: %s" % [w["reset"], w["reset_before"]]);
if PART == "2":
    j, w = way("portoff"); OK(ask("/do?way=game1")["bad"] == "" and 55 <= ask("/way")["armed_s"] <= 60, "a minute armed, then the PC is gone"); n = boots(); time.sleep(165); OK(boots() == n, "165 s: still there")
    home(n, "nobody asks for three minutes and the minute is long over: 0.2.0 by itself", 75)
    again(); ask("/do?nojoin=1"); n = boots(); ask("/do?way=voice"); home(n + 1, "not joined within a minute: 0.2.0 by itself", 110); ask("/do?nojoin=0"); again()
if PART == "3":
    n = boots(); OK([ask("/do?way=game" + x)["bad"] == "" for x in ("41", "0", "", "4")] == [False, False, False, True] and 235 <= ask("/way")["armed_s"] <= 240, "40 minutes at most; armed for 4")
    ask("/do?held=1"); OK("online" in ask("/do?way=send1")["bad"] and "online" in ask("/do?back=1")["bad"] and ask("/do?way=game4")["bad"] == "", "with the Saturn online nothing that restarts is taken")
    t = [ask("/do?tos")["tos"], ask("/do?way=mark"), ask("/do?tos")["tos"], ask("/way")["mark"], ask("/do?way=nomark"), ask("/do?tos")["tos"], ask("/way")["mark"]]
    OK((t[0], t[2], t[3], t[5], t[6]) == ([0] * 6, [192, 0, 192, 192, 0, 192], 1, [0] * 6, 0) and not t[1]["restart"] and not t[4]["restart"] and boots() == n, "the mark goes on and off without a start, with the Saturn online: %s" % t); ask("/do?held=0")
    time.sleep(200); OK(boots() == n and ask("/do?x")["v"] == M, "armed: 200 s without a question, still there")
    ask("/do?way=game9"); ask("/do?drop"); time.sleep(20); ask("/do?join"); time.sleep(55); OK(boots() == n, "the WiFi was away for 20 s: it stays"); ask("/do?drop"); time.sleep(45); OK(boots() == n, "away for 45 s: still there")
    home(n, "armed, and the WiFi away for a minute: 0.2.0 by itself", 40)
    again(); ask("/do?way=game9"); n = boots(); ask("/do?crash"); home(n, "armed and crashed: 0.2.0 by itself")
    again(); ask("/do?way=game9"); n = boots(); off(); start(); home(n, "armed and the power off: 0.2.0 by itself"); again()
n = boots(); r = ask("/do?back=1"); j = runs("0.2.0", n); OK(j and j["slot"] == "ota_0", "one command: 0.2.0 runs again"); until(lambda: (ask("/do?x") or {}).get("state") == 2, 40, "0.2.0 confirmed")
n = boots(); off(); start(); j = runs("0.2.0", n); OK(j and j["slot"] == "ota_0", "and after a power-on")
off(); a, b = open(F, "rb").read(), open("/t/img/flash.bin", "rb").read(); OK(a[0x10000:0x1F0000] == b[0x10000:0x1F0000], "the first place was never written")
say("DONE, %d failed" % len(fails)); [say("  ", f) for f in fails]; os._exit(1 if fails else 0)
