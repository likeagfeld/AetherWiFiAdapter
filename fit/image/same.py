"""same.py IMAGE.bin KEYS.h: what two builds of one source must share. The two public keys, build time and date, the linked
program's checksum and the closing checksum and hash are blanked; the SHA-256 of the rest is printed, whole and per segment."""
import hashlib, re, struct, sys
b = bytearray(open(sys.argv[1], "rb").read())
keys = [bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", r)) for r in re.findall(r"\{([^{}]*0x[^{}]*)\}", open(sys.argv[2]).read())]
assert len(keys) == 2 and all(len(k) == 91 for k in keys)
for k in keys:
    assert b.count(k) == 1; i = b.index(k); b[i:i + 91] = bytes(91); print("public key at 0x%x blanked" % i)
for s, e in ((112, 144), (176, 208), (len(b) - 33, len(b))): b[s:e] = bytes(e - s)
p = 24
for n in range(b[1]):
    at, ln = struct.unpack_from("<II", b, p); print("segment %d at %08x, %7d bytes, %s" % (n, at, ln, hashlib.sha256(b[p + 8:p + 8 + ln]).hexdigest())); p += 8 + ln
print("SAME-PART", len(b), hashlib.sha256(b).hexdigest())
