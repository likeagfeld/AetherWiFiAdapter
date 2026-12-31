"""both names give the address the adapter has now, before and after the change, and a name that nobody has gives none"""
import re, sys
s = open(sys.argv[1]).read(); parts = re.split(r"^address ", s, flags=re.M)[1:]; n = bad = 0
def chk(c, w):
    global n, bad
    n += 1; bad += not c; print("ok  " if c else "FAIL", w)
chk(len(parts) == 2, "two addresses were given")
for p in parts:
    ip = re.search(r"given: ([\d.]+) taken", p); chk(ip is not None, "the address is taken: " + p.split("\n")[0]); ip = ip and ip.group(1)
    for h in ("aether.local", "aether-adapter.local"):
        l = [x for x in p.split("\n") if x.split() and x.split()[0] == h]; chk(len(l) == 1 and "('%s', 'here')" % ip in l[0], "%s gives %s: %s" % (h, ip, l and l[0].strip()))
    chk(re.search(r"^\s+nobody\.local\s+no answer", p, re.M) is not None, "nobody.local gives none")
print("NAMES: %d checks, %d failed" % (n, bad)); sys.exit(bad != 0 or n < 9)
