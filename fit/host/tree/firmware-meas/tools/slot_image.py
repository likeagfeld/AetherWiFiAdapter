#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Cuts the firmware image out of a dump of an update slot (GET /api/meas/slot) and proves it whole.
  slot_image.py <slot dump> <image out>     slot_image.py --check <image.bin>     slot_image.py --selftest <image.bin>
Checks: the image's magic, its segments inside the dump, the one-byte checksum, and the SHA-256 the image
carries of itself. Prints the version, the build date and time, the SDK, the image's length, its md5 and its
SHA-256 (the last 32 bytes of the file). Exit 0 only when every check holds; the output file is written only then."""
import hashlib, struct, sys

def cut(b):
    if len(b) < 24 + 8 + 256 or b[0] != 0xE9:
        raise ValueError("no firmware image starts here (first byte 0x%02x)" % (b[0] if b else 0))
    nseg, hashed = b[1], b[23]
    if not 1 <= nseg <= 16:
        raise ValueError("segment count %d" % nseg)
    at, x = 24, 0xEF
    for _ in range(nseg):
        if at + 8 > len(b):
            raise ValueError("a segment header lies outside the dump")
        size = struct.unpack_from("<I", b, at + 4)[0]
        at += 8
        if at + size > len(b):
            raise ValueError("a segment lies outside the dump")
        for c in b[at:at + size]:
            x ^= c
        at += size
    end = (at + 16) & ~15                       # padded so that the checksum is the last byte of a 16-byte row
    if end > len(b) or b[end - 1] != x:
        raise ValueError("checksum: the image says 0x%02x, its bytes give 0x%02x" % (b[end - 1] if end <= len(b) else -1, x))
    if hashed != 1:
        raise ValueError("the image carries no SHA-256 of itself")
    if end + 32 > len(b) or hashlib.sha256(b[:end]).digest() != b[end:end + 32]:
        raise ValueError("SHA-256: the image's own hash does not match its bytes")
    img = b[:end + 32]
    d = img[32:32 + 256]
    if struct.unpack_from("<I", d, 0)[0] != 0xABCD5432:
        raise ValueError("no app descriptor")
    s = lambda v: v.split(b"\0")[0].decode("ascii", "replace")
    return img, {"version": s(d[16:48]), "project": s(d[48:80]), "built": s(d[96:112]) + " " + s(d[80:96]), "idf": s(d[112:144]),
                 "elf_sha256": d[144:176].hex(), "bytes": len(img), "md5": hashlib.md5(img).hexdigest(), "sha256": img[-32:].hex()}

def show(info):
    for k in ("version", "project", "built", "idf", "bytes", "md5", "sha256", "elf_sha256"):
        print("%-11s %s" % (k, info[k]))

if __name__ == "__main__":
    try:
        if sys.argv[1] == "--check":
            b = open(sys.argv[2], "rb").read()
            img, info = cut(b)
            if len(img) != len(b):
                raise ValueError("%d bytes after the image's end" % (len(b) - len(img)))
            show(info)
        elif sys.argv[1] == "--selftest":
            b = open(sys.argv[2], "rb").read()
            img, info = cut(b + b"\xff" * (1966080 - len(b)))           # as it lies in a slot
            ok = img == b
            for i in (0, 1, 23, 40, len(b) // 2, len(b) - 40, len(b) - 1):   # one bit wrong anywhere is refused
                bad = bytearray(b); bad[i] ^= 4
                try:
                    cut(bytes(bad) + b"\xff" * 64); ok = False; print("NOT REFUSED: byte", i)
                except ValueError:
                    pass
            try:
                cut(b[:len(b) - 5000]); ok = False; print("NOT REFUSED: a short dump")
            except ValueError:
                pass
            print("SLOT IMAGE SELFTEST: %s" % ("PASS" if ok else "FAIL")); sys.exit(0 if ok else 1)
        else:
            img, info = cut(open(sys.argv[1], "rb").read())
            open(sys.argv[2], "wb").write(img)
            show(info)
    except ValueError as e:
        print("REFUSED: %s" % e); sys.exit(1)
