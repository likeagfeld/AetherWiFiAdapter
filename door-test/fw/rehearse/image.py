# SPDX-License-Identifier: GPL-3.0-only
"""image.py ELF BLUERETRO LIKE OUT: the chooser's file for the web upload of our firmware: one ESP32 image that begins with our project's name and
holds, at 64 KB, the rehearsal BlueRetro and its partition table. LIKE: an image of ours whose header (memory, chip) is taken over."""
import hashlib, struct, sys
elf, br, like, out = (open(a, "rb").read() if i < 3 else a for i, a in enumerate(sys.argv[1:5]))
BASE, FACTORY, TABLE = 0x1F0000, 0x200000, 0x296000
rows = ((1, 2, 0x3D2000, 0x4000, b"nvs"), (1, 0, 0x3D0000, 0x2000, b"otadata"), (1, 1, 0xF000, 0x1000, b"phy_init"), (0, 0, FACTORY, 0xA0000, b"factory"),
        (0, 0x10, 0x130000, 0xC0000, b"ota_0"), (0, 0x11, 0x2A0000, 0x10000, b"ota_1"), (1, 0x82, 0x3D8000, 0x28000, b"storage"))
table = b"".join(struct.pack("<HBBII16sI", 0x50AA, *r, 0) for r in rows); table += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(table).digest(); table += b"\xff" * (0x1000 - len(table))
assert len(br) <= TABLE - FACTORY and br[80:112].split(b"\0")[0] == b"BlueRetro_hw1_saturn", (len(br), br[80:112])
desc = struct.pack("<I3I32s32s16s16s32s32s20I", 0xABCD5432, 0, 0, 0, b"rehearsal-1", b"aether-wifi-adapter", b"00:00:00", b"Dec 31 2026", b"v5.5.7", hashlib.sha256(elf).digest(), *[0] * 20)
assert len(desc) == 256
# constants: from 0x20 of the file to the end of the table
drom = desc + b"\xff" * (0x10000 - 0x20 - 256) + br; drom += b"\xff" * (TABLE - BASE - 0x20 - len(drom)) + table
segs = [(0x3F400020, drom)]
phoff, phnum = struct.unpack_from("<I", elf, 28)[0], struct.unpack_from("<H", elf, 44)[0]; entry = struct.unpack_from("<I", elf, 24)[0]
for i in range(phnum):
    t, off, va, _, fs, ms = struct.unpack_from("<6I", elf, phoff + 32 * i)
    if t == 1 and ms: assert fs == ms, "the zeroes must be in the file"; segs.append((va, elf[off:off + fs] + b"\0" * (-fs % 4)))
b = bytearray(like[:24]); at = 24
def add(va, d):
    global b
    b += struct.pack("<II", va, len(d)) + d
for va, d in segs: add(va, d)
add(0x400D0000 + ((len(b) + 8) & 0xFFFF), b"\xff" * 256)           # code in flash: none, but the bootloader wants to map some
b[1] = len(segs) + 1; b[4:8] = struct.pack("<I", entry); b[23] = 1
x = 0xEF; o = 24
for _ in range(b[1]):
    n = struct.unpack_from("<I", b, o + 4)[0]
    for w in memoryview(bytes(b[o + 8:o + 8 + n])).cast("I"): x ^= w & 0xFF ^ w >> 8 & 0xFF ^ w >> 16 & 0xFF ^ w >> 24
    o += 8 + n
b += b"\0" * (15 - len(b) % 16) + bytes([x]); b += hashlib.sha256(b).digest()
assert BASE + len(b) <= 0x2A0000, hex(BASE + len(b)); assert b[FACTORY - BASE:FACTORY - BASE + len(br)] == br
open(out, "wb").write(b); print("chooser", len(b), "bytes, ends at", hex(BASE + len(b)), "entry", hex(entry), "segments", [(hex(v), len(d)) for v, d in segs])
