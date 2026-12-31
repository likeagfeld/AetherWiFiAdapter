import os, re        # the emulated chip as revision 3, as idf.py qemu starts it
t = open(os.environ["IDF_PATH"] + "/tools/idf_py_actions/qemu_ext.py").read()
t = t[t.index("'esp32': QemuTarget"):]
t = t[t.index("unhexlify("):]
open("/tmp/efuse.bin", "wb").write(bytes.fromhex("".join(re.findall(r"'([0-9a-f]+)'", t[:t.index("),")]))))
b = bytearray(open("/tmp/efuse.bin", "rb").read()); b[22] &= ~0x10; open("/tmp/efuse1.bin", "wb").write(b)      # revision 1.0: the second mark (word 5, bit 20) not set
import glob, os
if not os.path.exists("/o/rom0full.bin"): raise SystemExit         # only for the chips with the first ROM
os.makedirs("/tmp/rom0", exist_ok=True); r0 = open("/o/rom0full.bin", "rb").read()
pro, app = (open(glob.glob(f"/opt/esp/tools/qemu-xtensa/**/{n}", recursive=True)[0], "rb").read() for n in ("esp32-v3-rom.bin", "esp32-v3-rom-app.bin"))
print("the two CPUs' ROMs differ in", sum(x != y for x, y in zip(pro, app)) + abs(len(pro) - len(app)), "bytes")
for n in ("esp32-v3-rom.bin", "esp32-v3-rom-app.bin"): open("/tmp/rom0/" + n, "wb").write(r0)
