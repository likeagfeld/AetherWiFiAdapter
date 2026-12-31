#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The signed file the adapters look at for a new version (saturnet/aether/ae_upd.h says what is in it).

    make_channel.py keys FOLDER                         two new signing keys: the one in use and its spare
    make_channel.py header FOLDER OUT.h                 their public halves, for the firmware
    make_channel.py sign FOLDER/first.pem IMAGE URL OUT the file for that image, signed and checked again
    make_channel.py check FILE IMAGE KEYS.h             is this file right for this image, signed by a key of that header?

The keys' folder stays outside every repository; a private half is never printed. openssl does the mathematics."""
import hashlib, os, re, shutil, struct, subprocess, sys, tempfile

BOARD, NAMES = "hw1-4mb", ("first", "spare")
# one name per flash layout (ae_upd.h); each layout has its own signed file, at its own address
# and the most an image of it may have: its slot. None: that layout's slot is not fixed yet, nothing is signed for it
PROJECTS = {"aether-wifi-adapter": 0x1E0000, "aether-wifi-adapter-one": None}
DOOR = "aether-wifi-adapter-door"


def openssl(*args, data=None):
    exe = shutil.which("openssl") or sys.exit("openssl is not on the path")
    r = subprocess.run([exe] + list(args), input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode:
        sys.exit("openssl %s failed: %s" % (args[0], r.stderr.decode(errors="replace").strip()[:300]))
    return r.stdout


def keys(folder):
    top = os.path.abspath(folder)
    while True:
        if os.path.exists(os.path.join(top, ".git")):
            sys.exit("not made: %s is inside a repository (%s)" % (folder, top))
        if os.path.dirname(top) == top:
            break
        top = os.path.dirname(top)
    os.makedirs(folder, exist_ok=True)
    out = [os.path.join(folder, n + ".pem") for n in NAMES]
    for p in out:
        if os.path.exists(p):
            sys.exit("not made: %s is there already" % p)
    for p in out:
        openssl("genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", p)
        print("made", p)


def public(pem):
    der = openssl("pkey", "-in", pem, "-pubout", "-outform", "DER")
    assert len(der) == 91, "not a P-256 key"
    return der


def header(folder, out):
    rows = []
    for n in NAMES:
        d = public(os.path.join(folder, n + ".pem"))
        rows.append("    {" + ", ".join("0x%02x" % b for b in d) + "},   /* %s */" % n)
    with open(out, "w", newline="\n") as f:
        f.write("/* made by firmware/tools/make_channel.py: the public halves of the update's two signing keys (DER, P-256) */\n"
                "#define AW_SELF_KEYS %d\nstatic const unsigned char AW_SELF_KEY[AW_SELF_KEYS][91] = {\n%s\n};\n" % (len(rows), "\n".join(rows)))


def about(image):
    """(version, size, sha256, project) of a whole image for this board."""
    d = open(image, "rb").read()
    if len(d) < 4096 or d[0] != 0xE9 or struct.unpack("<H", d[12:14])[0] != 0 or struct.unpack("<I", d[32:36])[0] != 0xABCD5432:
        sys.exit("%s is not a firmware image for this chip" % image)
    project = d[80:112].split(b"\0")[0].decode()
    if project == DOOR:
        sys.exit("%s is the loader: it is never given out as an update" % image)
    if project not in PROJECTS:
        sys.exit("%s is another project's firmware" % image)
    if PROJECTS[project] is None or len(d) > PROJECTS[project]:
        sys.exit("%s: %d bytes, and %s takes %s" % (image, len(d), project, PROJECTS[project] or "nothing yet: its slot is not fixed"))
    if hashlib.sha256(d[:-32]).digest() != d[-32:]:
        sys.exit("%s is damaged: its own check does not fit" % image)
    return d[48:80].split(b"\0")[0].decode(), len(d), hashlib.sha256(d).hexdigest(), project


def verify(der, text, sig):
    with tempfile.TemporaryDirectory() as t:
        for n, b in (("k", der), ("s", sig)):
            open(os.path.join(t, n), "wb").write(b)
        r = subprocess.run([shutil.which("openssl"), "dgst", "-sha256", "-verify", os.path.join(t, "k"), "-keyform", "DER", "-signature", os.path.join(t, "s")],
                           input=text, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return r.returncode == 0


def sign(pem, image, url, out):
    version, size, sha, project = about(image)
    if not re.fullmatch(r"https://[a-z0-9.-]+/[!-~]+", url) or len(url) > 199:
        sys.exit("not signed: the address must be https and plain")
    if not re.fullmatch(r"[!-~]{1,31}", version):
        sys.exit("not signed: the image's version text is %r" % version)
    text = ("aether-adapter-channel 1\nversion = %s\nboard = %s\nproject = %s\nsize = %d\nsha256 = %s\nurl = %s\n" % (version, BOARD, project, size, sha, url)).encode()
    sig = openssl("dgst", "-sha256", "-sign", pem, data=text)
    if not verify(public(pem), text, sig):
        sys.exit("not written: the signature does not check")
    with open(out, "wb") as f:
        f.write(text + b"sig = " + sig.hex().encode() + b"\n")
    print("%s: version %s, %d bytes, signed" % (out, version, size))


def check(path, image, head):
    d = open(path, "rb").read()
    text, _, tail = d.partition(b"sig = ")
    want = dict(l.split(" = ", 1) for l in text.decode().split("\n")[1:-1])
    version, size, sha, project = about(image)
    rows = re.findall(r"\{([^{}]*0x[^{}]*)\}", open(head).read())
    good = [i for i, r in enumerate(rows) if verify(bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", r)), text, bytes.fromhex(tail.decode().strip()))]
    bad = [k for k, v in (("version", version), ("board", BOARD), ("project", project), ("size", str(size)), ("sha256", sha)) if want.get(k) != v]
    if bad or not good:
        sys.exit("WRONG: " + (", ".join(bad) + " differ" if bad else "not signed by a key of %s" % head))
    print("right: version %s, signed by key %d of %s" % (version, good[0] + 1, head))


if __name__ == "__main__":
    a = sys.argv[1:]
    f = {("keys", 2): keys, ("header", 3): header, ("sign", 5): sign, ("check", 4): check}.get((a[0] if a else "", len(a)))
    f(*a[1:]) if f else sys.exit(__doc__)
