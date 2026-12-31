"""checks.py DIR VERSION KEYS.h: what must be in the finished files and what must not. Exit 0 only if all of it holds."""
import hashlib, os, re, struct, sys
D, V, H = sys.argv[1:4]
rd = lambda n: open(os.path.join(D, n), "rb").read()
app, full = rd("aether-wifi-adapter-%s.bin" % V), rd("first-install-%s-4MB.bin" % V)
n = bad = 0
def chk(what, c):
    global n, bad
    n += 1; bad += not c; print("ok  " if c else "FAIL", what)
def app_ok(b):                      # segments, checksum byte, SHA-256
    p, x = 24, 0xEF
    for _ in range(b[1]):
        ln = struct.unpack_from("<I", b, p + 4)[0]
        for c in b[p + 8:p + 8 + ln]: x ^= c
        p += 8 + ln
    e = (p // 16) * 16 + 15
    return b[0] == 0xE9 and b[e] == x and b[23] == 1 and hashlib.sha256(b[:e + 1]).digest() == b[e + 1:e + 33] and len(b) == e + 33
chk("the image's own checksum and SHA-256", app_ok(app))
cut = bytearray(app); cut[5000] ^= 1; chk("(that check sees one changed bit)", not app_ok(bytes(cut)))
chk("version and project", app[48:80].split(b"\0")[0].decode() == V and app[80:112].split(b"\0")[0] == b"aether-wifi-adapter")
chk("for an esp32, revision 1 up", struct.unpack_from("<H", app, 12)[0] == 0 and struct.unpack_from("<H", app, 15)[0] in (1, 100))
chk("fits its slot of 1966080 bytes", len(app) <= 0x1E0000)
chk("the first install is 4 MB", len(full) == 4194304)
m = bytearray(full)
for off, f in ((0x1000, "bootloader.bin"), (0x8000, "partition-table.bin"), (0xD000, "ota_data_initial.bin"), (0x10000, "aether-wifi-adapter-%s.bin" % V)):
    b = rd(f); chk("%s at 0x%x" % (f, off), full[off:off + len(b)] == b); m[off:off + len(b)] = b"\xff" * len(b)
chk("everything else in it is empty: no settings, no WiFi", m == b"\xff" * len(m))
chk("the first slot starts", full[0xD000:0xF000] == b"\xff" * 0x2000)
pt, rows = rd("partition-table.bin"), []
for i in range(0, len(pt), 32):
    if pt[i:i + 2] == b"\xaaP": rows.append((pt[i + 12:i + 28].split(b"\0")[0].decode(), *struct.unpack_from("<II", pt, i + 4)))
chk("two slots", ("ota_0", 0x10000, 0x1E0000) in rows and ("ota_1", 0x1F0000, 0x1E0000) in rows)
for w in (b"/api/modem/name", b"/api/update", b"/api/wifi", b"Aether-Adapter-", b"Player name", b"up_to_low", b"low_blind", b"/api/self", b"No update found."):
    chk("in: %s" % w.decode(), w in app)
for w in (b"/api/meas", b"/api/modem/stand", b"/api/modem/pad", b"measuring image"): chk("not in: %s" % w.decode(), w not in full)
chk("the update file's address, once", full.count(b"https://raw.githubusercontent.com/likeagfeld/AetherWiFiAdapter/main/update.txt") == 1)
K = [bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", r)) for r in re.findall(r"\{([^{}]*0x[^{}]*)\}", open(H).read())]
chk("this run's two public keys, once each", len(K) == 2 and all(full.count(k) == 1 for k in K))
def private(d): return bool(re.search(rb"PRIVATE KEY-----[\r\n]", d) or re.search(rb"\x30.\x02\x01\x01\x04\x20", d, re.S) or re.search(rb"\x30\x81.\x02\x01\x00\x30\x13\x06\x07\x2a\x86\x48\xce\x3d\x02\x01", d, re.S))
chk("no private key", not private(full))
chk("(that check finds a made-up key)", private(b"\x30\x77\x02\x01\x01\x04\x20" + bytes(32)) and private(b"-----BEGIN EC PRIVATE KEY-----\nAAAA"))
cfg = rd("sdkconfig").decode().splitlines()
for l in ("CONFIG_MDNS_ACTION_QUEUE_LEN=8", "CONFIG_AW_LIVE_PORT=8792", "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y", "CONFIG_LWIP_UDP_RECVMBOX_SIZE=24"): chk("setting " + l, l in cfg)
print("IMAGE CHECKS: %d, %d failed" % (n, bad)); sys.exit(bad != 0 or n < 30)
