# SPDX-License-Identifier: GPL-3.0-only
"""which.py user|friend DOOR FULL [SIGNED TEXT]: do these files belong to one set, and to this one?  The Door names the only project it takes, ended by a zero byte"""
import hashlib, re, struct, subprocess, sys, tempfile
who, door, full, *txt = sys.argv[1:]; door, full = (open(p, "rb").read() for p in (door, full)); bad = []
P = {"user": b"aether-wifi-adapter-one", "friend": b"aether-wifi-adapter"}; mine, other = P[who], P["friend" if who == "user" else "user"]
def ok(c, t): print("  ", "yes" if c else "NO ", t); c or bad.append(t)
for n, b in (("Door", door), ("full firmware", full)): ok(b[0] == 0xE9 and hashlib.sha256(b[:-32]).digest() == b[-32:], f"{n} is whole: {len(b)} bytes, {hashlib.sha256(b).hexdigest()}")
ok(door[80:112].split(b"\0")[0] == b"aether-wifi-adapter-door", "the Door is a Door"); ok(door.count(mine + b"\0") >= 1 and door.count(other + b"\0") == 0, f"the Door takes {mine.decode()} only ({door.count(mine + bytes(1))} and {door.count(other + bytes(1))} times)")
ok(full[80:112].split(b"\0")[0] == mine, f"the full firmware's project: {full[80:112].split(bytes(1))[0].decode()}"); v = full[48:80].split(b"\0")[0].decode(); ok(v == "0.1.2", f"its version: {v}"); ok(full[288:296] == b"AEDOOR 1", "it has the component")
print("    chip revisions in the Door's header:", struct.unpack_from("<HH", door, 15))
if txt:
    t = open(txt[0], "rb").read(); f = dict(re.findall(rb"^(\w+) = (\S+)$", t, re.M)); ok(len(t) <= 1536 and b"\r" not in t, "the signed text's form")
    for k, w in ((b"project", mine), (b"version", v.encode()), (b"board", b"hw1-4mb"), (b"size", str(len(full)).encode()), (b"sha256", hashlib.sha256(full).hexdigest().encode())): ok(f.get(k) == w, f"signed {k.decode()}: {f.get(k, b'?').decode()}")
    # with the public keys that lie in this very Door
    at, sig = re.fullmatch(rb"(.*\n)sig = ([0-9a-f]+)\n?", t, re.S).groups(); pre = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d03010703420004"); keys = {door[i.start():i.start() + 91] for i in re.finditer(re.escape(pre), door)}; good = 0
    with tempfile.TemporaryDirectory() as d:
        open(d + "/t", "wb").write(at); open(d + "/s", "wb").write(bytes.fromhex(sig.decode()))
        for k in keys: open(d + "/k", "wb").write(k); good += subprocess.run(["openssl", "dgst", "-sha256", "-keyform", "DER", "-verify", d + "/k", "-signature", d + "/s", d + "/t"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
    ok(good == 1, f"the signature fits one of the {len(keys)} keys in the Door")
sys.exit(bool(bad))
