#!/usr/bin/env python3
"""The adapter's names on the home network: aether.local, and aether-adapter.local as a second one whose address follows every
new address; its name at the router is "aether". Read from aw_wifi.c, which needs the chip to run, or from a finished build.
    test_names.py [aw_wifi.c]        test_names.py IMAGE.bin LINKER.map"""
import os
import re
import struct
import sys

bad = []


def need(what, ok):
    if not ok:
        bad.append(what)


def source(p):
    s = re.sub(r"/\*.*?\*/|//[^\n]*", "", open(p, encoding="utf-8").read(), flags=re.S)
    got = s[s.find("id == IP_EVENT_STA_GOT_IP)"):]
    got = got[:got.find('"on the home network"')]
    first, _, again = got.partition("else if (mdns_started)")
    need("main name aether", re.findall(r'mdns_hostname_set\(\s*"([^"]*)"', s) == ["aether"] and 'mdns_hostname_set("aether")' in first)
    need("second name aether-adapter", 'mdns_delegate_hostname_add("aether-adapter", &addr)' in first)
    need("the second name's address renewed", 'mdns_delegate_hostname_set_address("aether-adapter", &addr)' in again)
    need("the address is the new one", "addr.addr.u_addr.ip4.addr = got->ip_info.ip.addr;" in first and "*got = data;" in first)
    need("name at the router aether", re.findall(r'esp_netif_set_hostname\(\s*sta_if,\s*"([^"]*)"', s) == ["aether"])


def built(image, linker):
    b, m = open(image, "rb").read(), open(linker, errors="replace").read()
    m = m[m.index("Linker script and memory map"):]     # before it: what was thrown away
    seg, p = [], 24
    for _ in range(b[1]):
        at, n = struct.unpack_from("<II", b, p)
        seg.append((at, n, p + 8))
        p += 8 + n

    def place(a):
        return next((o + a - at for at, n, o in seg if at <= a < at + n), None)

    def texts(fn):      # what the function's own loads point to: the linker lets functions share equal constants, so the list under its name is not all
        r = re.search(r"\.text\.%s\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+\S*aw_wifi\.c\.obj" % fn, m)
        out = []
        for a in range(int(r[1], 16), int(r[1], 16) + int(r[2], 16) - 2) if r else ():
            o = place(a)
            if b[o] & 15 == 1:                          # l32r: a word up to 256 K before it
                w = place((a + 3 & ~3) + (struct.unpack_from("<H", b, o + 1)[0] - 65536) * 4)
                q = w and place(struct.unpack_from("<I", b, w)[0])
                if q:
                    out.append(b[q:b.index(b"\0", q)])
        return out

    ev, start = texts("on_event"), texts("aw_wifi_start")
    need("(the map fits the image)", b"Aether WiFi Adapter" in ev and b"aw_retry" in b"".join(start) + b)
    need("main name aether", b"aether" in ev)
    need("second name aether-adapter", b"aether-adapter" in ev and re.search(r"\.text\.mdns_delegate_hostname_add\s+0x", m))
    need("the second name's address renewed", re.search(r"\.text\.mdns_delegate_hostname_set_address\s+0x", m))
    need("name at the router aether", b"aether" in start and b"aether-adapter" not in start)


a = sys.argv[1:] or [os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "main", "net", "aw_wifi.c")]
(built if len(a) == 2 else source)(*a)
print("names: " + ("FAIL: " + ", ".join(bad) if bad else "ok"))
sys.exit(bool(bad))
