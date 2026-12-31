#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""tools/make_channel.py: what it signs, what it refuses to. Its keys are made for the run and thrown away."""
import hashlib, os, struct, subprocess, sys, tempfile
TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools", "make_channel.py")
fails = n = 0


def image(path, project, size=50000, version="0.2.0", spoil=False):
    h = bytearray(size - 32)
    h[0], h[1], h[23] = 0xE9, 2, 1
    h[32:36] = struct.pack("<I", 0xABCD5432)
    h[48:48 + len(version)] = version.encode()
    h[80:80 + len(project)] = project.encode()
    open(path, "wb").write(bytes(h) + (b"\0" * 32 if spoil else hashlib.sha256(h).digest()))


def tool(*a):
    return subprocess.run([sys.executable, TOOL] + list(a), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)


def ok(c, what):
    global fails, n
    n += 1
    if not c:
        fails += 1
        print("FAIL", what)


with tempfile.TemporaryDirectory() as t:
    j = lambda x: os.path.join(t, x)
    r = tool("keys", j("k"))
    ok(r.returncode == 0 and "PRIVATE" not in r.stdout, "keys made, none shown")
    ok(tool("keys", j("k")).returncode != 0, "keys are never made over others")
    ok(tool("header", j("k"), j("k.h")).returncode == 0 and "PRIVATE" not in open(j("k.h")).read(), "the header has the public halves")
    url = "https://example.org/a.bin"
    image(j("good"), "aether-wifi-adapter")
    for key in ("first", "spare"):
        ok(tool("sign", j("k/%s.pem" % key), j("good"), url, j("c")).returncode == 0 and tool("check", j("c"), j("good"), j("k.h")).returncode == 0, "signed with the %s key and checked" % key)
    text = open(j("c")).read()
    ok("\nproject = aether-wifi-adapter\n" in text and "\nboard = hw1-4mb\n" in text, "board and layout are in it")
    open(j("c2"), "w").write(text.replace("0.2.0", "0.2.1"))
    ok(tool("check", j("c2"), j("good"), j("k.h")).returncode != 0, "a changed file is not right")
    image(j("big"), "aether-wifi-adapter", 0x1E0000); ok(tool("sign", j("k/first.pem"), j("big"), url, j("x")).returncode == 0, "as large as the slot")
    os.remove(j("x"))
    for what, a in (("one byte larger than the slot", dict(project="aether-wifi-adapter", size=0x1E0001)), ("the loader", dict(project="aether-wifi-adapter-door")),
                    ("the one-copy layout before its slot is fixed", dict(project="aether-wifi-adapter-one")), ("another project", dict(project="blueretro")), ("a damaged image", dict(project="aether-wifi-adapter", spoil=True))):
        image(j("i"), **a)
        ok(tool("sign", j("k/first.pem"), j("i"), url, j("x")).returncode != 0 and not os.path.exists(j("x")), "not signed: " + what)
    ok(tool("sign", j("k/first.pem"), j("good"), "http://example.org/a.bin", j("x")).returncode != 0, "not signed: a plain http address")
print("test_channel: %d checks, %d failed" % (n, fails))
sys.exit(1 if fails else 0)
