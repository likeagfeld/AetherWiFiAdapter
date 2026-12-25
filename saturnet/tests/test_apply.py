#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter: the build copies of his two files differ from upstream by the marked lines only, the hook
sits where every call passes, and a changed upstream file is refused. usage: python -I saturnet/tests/test_apply.py"""
import hashlib, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import apply_lines as A

fails = 0


def ok(c, what):
    global fails
    if not c: fails += 1; print("FAIL " + what)


def refused(fn):
    try: fn()
    except SystemExit: return True
    return False


def sums_of(f): return dict(l.split(" *")[::-1] for l in open(os.path.join(HERE, "..", f)).read().split("\n") if l)


for kind, folder, name, sums in (("ino", "saturnet_07", "saturnet_07.ino", sums_of("UPSTREAM.md5")), ("red", "saturnet_07", "red.h", sums_of("UPSTREAM.md5")),
                                 ("ino071", "saturnet_071", "saturnet_071.ino", sums_of("UPSTREAM-071.md5")), ("red071", "saturnet_071", "red.h", sums_of("UPSTREAM-071.md5"))):
    raw = open(os.path.join(HERE, "..", "upstream", folder, name), "rb").read()
    name = folder + "/" + name
    ok(hashlib.md5(raw).hexdigest() == sums[name], name + " is the file the md5 list names")
    ok(b"\r" not in raw, name + " has his line ends")
    src = raw.decode("utf-8")
    out, added = A.apply(kind, src)
    ok(A.check(kind, src, out) == added, name + ": only marked lines added")
    ok(not refused(lambda: A.check(kind, src, out)), name + ": accepted")
    ok(refused(lambda: A.check(kind, src, out.replace("CADA = 3000", "CADA = 300") if kind.startswith("red") else out.replace("115200", "9600"))), name + ": a change elsewhere is refused")
    ok(refused(lambda: A.apply(kind, src.replace("llamada() {", "llamada2() {") if kind.startswith("red") else src.replace('#include "enlace2.h"', '#include "enlace3.h"'))), name + ": a moved anchor is refused")
    ok(refused(lambda: A.apply(kind, out)), name + ": applying twice is refused")
    if kind.startswith("red"):
        body = out[out.index("static const char* llamada() {\n"):]
        first = body.split("\n")[1]
        ok(first.startswith("  if (const char* a = aetherCall()) return a;"), "the hook is the first line of llamada(), before his server table and his matchmaking")
        ok(out.index("static const char* aetherCall();") < out.index("static const char* llamada() {"), "declared before use")
        ok(out.count("llamada()") == src.count("llamada()"), "one way into a call, as upstream")
        task = out[out.index("static void tareaRed(void*) {"):]
        ok(task.index("vTaskDelay(pdMS_TO_TICKS(20));") < task.index("aetherListTick(") < task.index("if (mLlamada != hecha) {"), "the list is looked for in his network task, between calls")
        ok("aetherListTick(mLlamada != hecha || (mTramas && millis() - mVista < 30000));" in task, "never with a call waiting or a game seen in the last 30 s")
    else:
        ok(out.index('#include "enlace2.h"') < out.index('#include "aether_net.h"') and out.index('#include "red.h"') < out.index('#include "aether_net.h"'), "aether_net.h comes after his modem, network and cable files")
        ok(out.index('#include "aether_shim.h"') < out.index('#include "modem.h"'), "aether_shim.h (in 0.7: the log tee) is in place before his files print")
        ok(out.index("  aetherRed(red, clave);") < out.index("  WiFi.mode(WIFI_STA);") and out.index("p.getString(\"clave\", \"\"); p.end();") < out.index("  aetherRed(red, clave);"), "the stored network is taken after his own is read and before the radio starts")
print("test_apply: %s" % ("%d failed" % fails if fails else "all passed"))
sys.exit(1 if fails else 0)
