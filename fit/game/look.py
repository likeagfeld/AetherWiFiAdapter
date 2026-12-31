"""look.py IMAGE VERSION: what must be in the finished measuring image and what must not"""
import hashlib, re, sys
b = open(sys.argv[1], "rb").read(); V = sys.argv[2]; n = bad = 0
def chk(what, c):
    global n, bad
    n += 1; bad += not c; print("ok  " if c else "FAIL", what)
chk("the image's own SHA-256", b[0] == 0xE9 and hashlib.sha256(b[:-32]).digest() == b[-32:])
chk("version and project", b[48:80].split(b"\0")[0].decode() == V and V.endswith("-measuring") and b[80:112].split(b"\0")[0] == b"aether-wifi-adapter")
chk("fits its slot of 1966080 bytes", len(b) <= 0x1E0000)
for w in (b"MEASURING BUILD, not for players", b"/api/way", b"game1 to game40", b"nomark", b"armed_s", b"cut_after4", b"edge_ns", b"cut_last", b"nobody asks any more", b"the WiFi stays away", b"a start nobody asked for"): chk("in: %s" % w.decode(), w in b)
chk("counts the bytes the console had not got, and says which disc was played", b"bytes not got %lu of %lu" in b and b"not_got" in b and b"the Saturn signed on: match" in b)
for w in (b"update.txt", b"/api/meas"): chk("not in: %s" % w.decode(), w not in b)
chk("no self-update: only the page's two asks, no handler for them", b.count(b"/api/self") == 2 and b"\0/api/self\0" not in b)
# the TLS library's own marks stand in every such image, begin and end back to back; a key would have its text after the mark
chk("no private key", not re.search(rb"BEGIN [A-Z ]*PRIVATE KEY-----[\r\n]*[A-Za-z0-9+/=]{16}", b))
c = bytearray(open(sys.argv[1], "rb").read())      # what two builds of one source share: without time, date, the linked program's checksum and the closing ones
for a, e in ((112, 144), (176, 208), (len(c) - 33, len(c))): c[a:e] = bytes(e - a)
print("SAME-PART", len(c), hashlib.sha256(c).hexdigest())
print("LOOK: %d, %d failed" % (n, bad)); sys.exit(bad != 0 or n < 19)
