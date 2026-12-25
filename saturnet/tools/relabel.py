#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter: write another project name and version into an ESP32 application image.

The adapter's web update only takes images whose description says "aether-wifi-adapter". An Arduino
build's description comes from the core's ready-made library ("arduino-lib-builder"), so the name is
set afterwards, here: two text fields, then the checksum byte and the SHA-256 at the end are redone.
Nothing else in the image changes. usage: relabel.py in.bin out.bin <project> <version>
"""
import hashlib
import struct
import sys

DESC_MAGIC = 0xABCD5432


def walk(img):
    """Returns (offset of the checksum byte, xor of all segment data)."""
    if img[0] != 0xE9:
        raise ValueError("not an ESP application image")
    if img[23] != 1:
        raise ValueError("no SHA-256 at the end of the image")
    p, x = 24, 0xEF
    for _ in range(img[1]):
        if p + 8 > len(img):
            raise ValueError("segment table runs past the end")
        _, n = struct.unpack_from("<II", img, p)
        p += 8
        if p + n > len(img):
            raise ValueError("segment runs past the end")
        for b in img[p:p + n]:
            x ^= b
        p += n
    at = (p + 16) // 16 * 16 - 1  # zero padding, then the checksum ends a 16-byte block
    if at + 33 != len(img):
        raise ValueError("image length does not match its segments")
    return at, x


def check(img):
    at, x = walk(img)
    if img[at] != x:
        raise ValueError("checksum byte wrong")
    if hashlib.sha256(img[:at + 1]).digest() != bytes(img[at + 1:]):
        raise ValueError("SHA-256 wrong")
    if struct.unpack_from("<I", img, 32)[0] != DESC_MAGIC:
        raise ValueError("no application description")


def field(img, off, n):
    return bytes(img[off:off + n]).split(b"\0")[0].decode("ascii", "replace")


def relabel(img, project, version):
    img = bytearray(img)
    check(img)  # refuse to touch anything that is not whole
    for off, text in ((32 + 16, version), (32 + 48, project)):
        raw = text.encode("ascii")
        if not 0 < len(raw) < 32:
            raise ValueError("text must be 1 to 31 ASCII characters: %r" % text)
        img[off:off + 32] = raw.ljust(32, b"\0")
    at, x = walk(img)
    img[at] = x
    img[at + 1:] = hashlib.sha256(img[:at + 1]).digest()
    check(img)
    return bytes(img)


def main(a):
    if len(a) != 5:
        print(__doc__)
        return 2
    src = open(a[1], "rb").read()
    out = relabel(src, a[3], a[4])
    open(a[2], "wb").write(out)
    diff = [i for i in range(len(src)) if src[i] != out[i]]
    print("was: project %r version %r" % (field(src, 80, 32), field(src, 48, 32)))
    print("now: project %r version %r" % (field(out, 80, 32), field(out, 48, 32)))
    print("bytes changed: %d, all inside 48..111 or the last 33: %s" % (
        len(diff), all(48 <= i < 112 or i >= len(src) - 33 for i in diff)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
