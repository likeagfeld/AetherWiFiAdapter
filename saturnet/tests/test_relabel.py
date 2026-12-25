# SPDX-License-Identifier: GPL-3.0-only
"""Tests of tools/relabel.py on a made-up image and, when given, on real images. usage: test_relabel.py [image.bin ...]"""
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import relabel as R

checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL:", what)


def raises(f, what):
    try:
        f()
    except ValueError:
        ok(True, what)
    else:
        ok(False, what)


def make(segs, project=b"arduino-lib-builder", version=b"1088015"):
    desc = struct.pack("<I", R.DESC_MAGIC) + bytes(12) + version.ljust(32, b"\0") + project.ljust(32, b"\0") + bytes(176)
    data = [desc + segs[0]] + segs[1:]
    img = bytearray(b"\xE9" + bytes([len(data)]) + bytes(21) + b"\x01")
    x = 0xEF
    for d in data:
        img += struct.pack("<II", 0x3F400020, len(d)) + d
        for b in d:
            x ^= b
    img += bytes((len(img) + 16) // 16 * 16 - 1 - len(img)) + bytes([x])
    return bytes(img + hashlib.sha256(img).digest())


for tail in range(0, 20):  # every padding length
    a = make([bytes(range(tail)), b"second segment" * 3])
    R.check(bytearray(a))
    b = R.relabel(a, "aether-wifi-adapter", "saturnet-0.7-t1+aether")
    ok(len(a) == len(b), "length kept")
    ok(R.field(b, 80, 32) == "aether-wifi-adapter" and R.field(b, 48, 32) == "saturnet-0.7-t1+aether", "fields set")
    d = [i for i in range(len(a)) if a[i] != b[i]]
    ok(all(48 <= i < 112 or i >= len(a) - 33 for i in d), "only the two fields and the tail change")
    R.check(bytearray(b))
    ok(R.relabel(b, "arduino-lib-builder", "1088015") == a, "relabelling back gives the first image, byte for byte")

a = make([b"x" * 40])
bad = bytearray(a); bad[300 % len(a)] ^= 1
raises(lambda: R.relabel(bytes(bad), "p", "v"), "a damaged image is refused")
raises(lambda: R.relabel(a[:-1], "p", "v"), "a cut image is refused")
raises(lambda: R.relabel(a, "p" * 32, "v"), "a 32-character name is refused (no room for the end mark)")
raises(lambda: R.relabel(a, "", "v"), "an empty name is refused")
raises(lambda: R.relabel(b"\x00" + a[1:], "p", "v"), "not an image")
old = bytearray(a); old[23] = 0
raises(lambda: R.relabel(bytes(old), "p", "v"), "an image without the SHA-256 is refused")

for path in sys.argv[1:]:
    img = open(path, "rb").read()
    R.check(bytearray(img))
    b = R.relabel(img, "aether-wifi-adapter", "saturnet-0.7-t1+aether")
    ok(R.relabel(b, R.field(img, 80, 32), R.field(img, 48, 32)) == img, "real image %s: there and back" % os.path.basename(path))

print("relabel: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
