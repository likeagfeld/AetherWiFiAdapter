import os, re        # the emulated chip as revision 3, as idf.py qemu starts it
t = open(os.environ["IDF_PATH"] + "/tools/idf_py_actions/qemu_ext.py").read()
t = t[t.index("'esp32': QemuTarget"):]
t = t[t.index("unhexlify("):]
open("/tmp/efuse.bin", "wb").write(bytes.fromhex("".join(re.findall(r"'([0-9a-f]+)'", t[:t.index("),")]))))
