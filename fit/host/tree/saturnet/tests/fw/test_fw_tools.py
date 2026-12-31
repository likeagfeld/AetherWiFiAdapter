#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter, Part 2: tests of tools/fw_sizes.py (the size gate, the map reader, the list of places that
can open a secure connection). FW_T4_MAP=<t4's map> adds a check against the numbers ARCHITECTURE.md gives for t4."""
import os, shutil, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import fw_sizes as F

checks = fails = 0
def check(c, what):
    global checks, fails
    checks += 1
    if not c: fails += 1; print("FAIL test_fw_tools: " + what)

MAP = """Discarded input sections

 .text          0x00000000        0x10 /x/sketch/aefw.c.o

Memory Configuration

Name             Origin             Length             Attributes
iram0_0_seg      0x40080000         0x00020000         xr
dram0_0_seg      0x3ffbdb5c         0x0001e6a4         rw

Linker script and memory map

.dram0.data     0x3ffbdb60       0x40
 .data.a        0x3ffbdb60       0x10 /a/data/lib/libbt.a(bt.c.obj)
 .data.verylongsectionnamethatwraps
                0x3ffbdb70       0x30 /w/build/sketch/aefw_esp.cpp.o
 *fill*         0x3ffbdba0        0x4

.dram0.bss      0x3ffbdba0      0x100
 .bss.x         0x3ffbdba0       0xc0 /w/build/sketch/aether_shim.cpp.o
 .bss.y         0x3ffbdc60       0x40 /w/build/sketch/p2_lobby.c.o

.flash.text     0x400d0020      0x900
 .text.f        0x400d0020      0x500 /w/build/sketch/aefw.c.o
 .text.g        0x400d0520      0x300 /w/build/sketch/ael_link.c.o
 .text.h        0x400d0820      0x100 /a/data/lib/libbtdm_app.a(x.o)

.flash.rodata_with_a_long_name
                0x3f400120      0x200
 .rodata.r      0x3f400120      0x200 /w/build/sketch/aefw.c.o

.flash.rodata   0x3f400020      0x100
 .rodata.s      0x3f400020       0x80 /w/build/sketch/aefw.c.o
 .rodata.t      0x3f4000a0       0x80 /w/build/sketch/ae_auth.c.o

Cross Reference Table

Symbol                                            File
btMemRelease                                      /a/core/core.a(esp32-hal-bt.c.o)
                                                  /a/core/core.a(esp32-hal-misc.c.o)
esp_bt_controller_init                            /a/data/lib/libbt.a(bt.c.obj)
other                                             /x/y.o
"""

s, by, mem = F.parse_map(MAP)
check(s[".dram0.data"] == 0x40 and s[".dram0.bss"] == 0x100 and s[".flash.text"] == 0x900 and s[".flash.rodata"] == 0x100, "section sizes: %r" % s)
check(s.get(".flash.rodata_with_a_long_name") == 0x200, "a section whose name wraps")
check(mem["dram0_0_seg"] == (0x3FFBDB5C, 124580), "dram0_0_seg: %r" % (mem,))
check(F.static_ram(s) == 0x140, "static RAM")
check(by[".dram0.data"]["libbt.a"] == 0x10 and by[".dram0.data"]["aefw_esp.cpp.o"] == 0x30, "objects of .data, one with a wrapped name: %r" % by[".dram0.data"])
check(by[".flash.rodata"]["aefw.c.o"] == 0x80, "the long-named section's input is not counted as .flash.rodata")
check("aefw.c.o" not in by[".dram0.data"] and by[".flash.text"]["aefw.c.o"] == 0x500, "discarded sections are not counted")
o = dict((label, per) for label, per, _ in F.ours(by))
check(o["platform layer (aether/fw)"] == {".dram0.data": 0x30, ".flash.text": 0x500, ".flash.rodata": 0x80}, "platform layer's share: %r" % o)
check(o["p2 library (helper/link, helper/p2)"] == {".dram0.bss": 0x40, ".flash.text": 0x300}, "the library's share: %r" % o)
check(F.cref(MAP, "btMemRelease") == ["/a/core/core.a(esp32-hal-bt.c.o)", "/a/core/core.a(esp32-hal-misc.c.o)"], "cross reference with a user")
check(F.cref(MAP, "esp_bt_controller_init") == ["/a/data/lib/libbt.a(bt.c.obj)"], "cross reference with no user")
check(F.cref(MAP, "nimble_port_init") == [], "a symbol that is not linked")
check(F.cref("no table here", "x") is None, "a map without the table")
check(F.kept(MAP, ".text.f") == 0x500 and F.kept(MAP, ".data.verylongsectionnamethatwraps") == 0x30, "a kept section's bytes, also with a wrapped name")
check(F.kept(MAP, ".text") == 0 and F.kept(MAP, ".text.nothere") == 0, "a discarded section and a missing one count 0")
bt = "\n".join(F.bt_report(MAP, "CONFIG_BT_ENABLED=y\n# CONFIG_BT_NIMBLE_ENABLED is not set\nCONFIG_BTDM_RESERVE_DRAM=0xdb5c\nCONFIG_OTHER=1\n"))
check("56156 B outside the link" in bt and "libbt.a in the linked image: .dram0.data 16" in bt and "sdkconfig: CONFIG_BTDM_RESERVE_DRAM=0xdb5c" in bt
      and "CONFIG_OTHER" not in bt and "btStart: not in the link; its code in the image: 0 B" in bt and "referred to by core.a(esp32-hal-misc.c.o)" in bt, "the Bluetooth report:\n" + bt)

# the gate: each limit alone
real = {".dram0.data": 26638, ".dram0.bss": 75472}
seg = {"dram0_0_seg": (0x3FFBDB5C, 124580)}
check(F.gate(1266208, real, seg) == [], "t4's own numbers pass")
check(F.gate(1769472, real, seg) == [], "exactly 90 % of the slot passes")
check(len(F.gate(1769473, real, seg)) == 1 and "over 90 %" in F.gate(1769473, real, seg)[0], "one byte over 90 % fails")
check(F.gate(1266208, {".dram0.data": 26638, ".dram0.bss": 75472 + 1024}, seg) == [], "t4 + 1,024 B of static RAM passes")
w = F.gate(1266208, {".dram0.data": 26638, ".dram0.bss": 75472 + 1025}, seg)
check(len(w) == 1 and "over the budget of 103134" in w[0], "t4 + 1,025 B fails: %r" % w)
check(any("does not fit" in x for x in F.gate(1000, {".dram0.data": 100000, ".dram0.bss": 30000}, seg, static_max=10 ** 9)), "more than the segment fails")
check(any("no .dram0.bss" in x for x in F.gate(1000, {".dram0.data": 5}, seg)), "a map without the sections fails (not a silent pass)")
check(any("no dram0_0_seg" in x for x in F.gate(1000, real, {})), "a map without the segment fails")

# the heap budget: ARCHITECTURE 1.5's rows with the peer table as part2-peer measured it (20,536 B, planned 14,000)
rows = dict((name, (holds, margin)) for name, holds, margin, _ in F.heap_rows(F.HEAP_FREE_ASSUMED))
check(rows["Lobby, 20 peers, idle"] == (50357 + 6536, 85219 - 6536), "the measured peer table is in every row: %r" % (rows["Lobby, 20 peers, idle"],))
check(rows["Lobby, 20 peers, a secure request running"][1] == 25019 - 6536, "the secure request's row")
check(F.heap_gate(F.HEAP_FREE_ASSUMED) == [], "on the assumed free heap every planned row fits")
w = F.heap_gate(F.HEAP_FREE_ASSUMED, reass=True)
check(len(w) == 1 and "a save held" in w[0] and "9841 B short" in w[0], "with reassembly's worst case one row is short, and it is named: %r" % w)
check(len(F.heap_gate(129417)) == 0 and len(F.heap_gate(129416)) == 1, "the tightest planned row decides, to the byte: %r" % F.heap_gate(117092))
check(all("AND a secure request" not in w for w in F.heap_gate(1)), "the row the rule forbids is shown, never gated")
check(dict((n, m) for n, _, m, _ in F.heap_rows(F.HEAP_FREE_ASSUMED, reass=True))["Lobby, 20 peers, idle"] == 85219 - 6536 - 16000, "reassembly's worst case comes off every row")

# the gate as a command: exit status
tmp = tempfile.mkdtemp()
try:
    mp = os.path.join(tmp, "a.map"); open(mp, "w").write(MAP)
    small = os.path.join(tmp, "small.bin"); open(small, "wb").write(b"\0" * 1000)
    big = os.path.join(tmp, "big.bin"); open(big, "wb").write(b"\0" * 1769473)
    out = sys.stdout; sys.stdout = open(os.devnull, "w")
    r = (F.main(["gate", "--bin", small, "--map", mp]), F.main(["gate", "--bin", big, "--map", mp]),
         F.main(["gate", "--bin", small, "--map", mp, "--static-max", "319"]), F.main(["sizes", "--bin", big, "--map", mp]))
    sys.stdout.close(); sys.stdout = out
    check(r == (0, 1, 1, 0), "exit status of gate (pass, app too big, static too big) and of sizes: %r" % (r,))

    # the places that can open a secure connection: this tree, then trees with a second place
    bad, notes = F.tls_problems(ROOT)
    check(bad == [], "this tree has one gate: %r" % bad)
    check(len(notes) == 1 and "aether_list.cpp" in notes[0], "the dial list's own connection is named: %r" % notes)
    sites, calls = F.tls_sites(ROOT)
    check(calls and calls[0][0] == "aether/fw/aefw.c" and len(calls) == 1, "one call of the port's https: %r" % calls)
    check("aether/fw/aefw_esp.cpp" in sites, "the chip's secure client is seen at all: %r" % sorted(sites))
    def tree(edit):
        d = os.path.join(tmp, "t%d" % len(os.listdir(tmp)))
        for sub in ("aether", "helper"): shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub))
        edit(d)
        return F.tls_problems(d)[0]
    def add(rel, text):
        def e(d):
            with open(os.path.join(d, rel), "a") as f: f.write(text)
        return e
    check(tree(lambda d: None) == [], "the copy passes untouched")
    check(len(tree(add("helper/p2/p2_lobby.c", "\nstatic void x(void) { mbedtls_ssl_init(0); }\n"))) == 1, "a secure call in the library is caught")
    check(len(tree(add("aether/fw/aefw.c", "\nint y(aefw_t *fw) { return fw->port.https(fw->port.ctx, 0, 0); }\n"))) == 1, "a second call of the port's https is caught")
    check(len(tree(add("aether/fw/aefw_esp.cpp", "\nstatic void z() { WiFiClientSecure c; }\n"))) == 1, "a secure client outside portHttps is caught")
    check(len(tree(add("aether/ae_door.c", "\n/* esp_tls_conn_new */\n"))) == 1, "a new file with a secure connection is caught")
finally:
    shutil.rmtree(tmp, ignore_errors=True)

# the links' prime in the chip's file: RFC 3526 group 14 (a safe prime of 2048 bits); P2_VECTORS=<folder>: also the SPEC's
import json, re
m = re.search(r"PRIME_HEX\[\] =\n((?:  \"[0-9A-F]{64}\"\n?)+);", open(os.path.join(ROOT, "aether", "fw", "aefw_esp.cpp")).read())
check(m is not None, "the prime is in aefw_esp.cpp")
if m:
    P = int("".join(re.findall(r"[0-9A-F]{64}", m.group(1))), 16)
    check(P.bit_length() == 2048 and P >> 1984 == 2 ** 64 - 1 and P & (2 ** 64 - 1) == 2 ** 64 - 1, "2048 bits, the top and bottom 64 set")
    check(pow(3, P - 1, P) == 1 and pow(3, (P - 1) // 2 - 1, (P - 1) // 2) == 1, "P and (P - 1) / 2 pass a Fermat test")
    v = os.environ.get("P2_VECTORS")
    if v:
        def find(o):
            if isinstance(o, dict):
                if "dh_prime" in o: return o["dh_prime"]
                o = list(o.values())
            if isinstance(o, list):
                for x in o:
                    r = find(x)
                    if r: return r
        check(int(find(json.load(open(os.path.join(v, "links_crypto.json")))), 16) == P, "equal to the SPEC's dh_prime")

t4 = os.environ.get("FW_T4_MAP")
if t4:
    s, by, mem = F.parse_map(open(t4, encoding="utf-8", errors="replace").read())
    check((s[".dram0.data"], s[".dram0.bss"]) == (26638, 75472), "t4's static RAM as ARCHITECTURE 1.3 has it: %r" % ((s.get(".dram0.data"), s.get(".dram0.bss")),))
    check(mem["dram0_0_seg"] == (0x3FFBDB5C, 124580), "t4's dram0_0_seg")
    check(by[".dram0.bss"]["aether_shim.cpp.o"] == 34815 and by[".dram0.data"]["libbt.a"] == 4532, "t4's objects as mapsum.py counted them")
    check(F.gate(1266208, s, mem) == [], "t4 passes the gate")
print("fw_tools: %d checks, %d failed%s" % (checks, fails, "" if t4 else " (FW_T4_MAP not set: t4's map not checked)"))
sys.exit(1 if fails or not checks else 0)
