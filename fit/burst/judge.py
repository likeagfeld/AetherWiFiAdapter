"""judge.py OUT: every burst of every run. Queue 16 (0.1.0) must be refused memory, queue 8 (0.1.1) never; both names must answer after each."""
import re, sys
n = bad = 0; refused = {16: [], 8: []}
def chk(what, c):
    global n, bad
    n += 1; bad += not c; print("ok  " if c else "FAIL", what)
for q in (16, 8):
    for r in (1, 2):
        s = open("%s/q%d-%d.ser" % (sys.argv[1], q, r), errors="replace").read(); d = open("%s/q%d-%d.txt" % (sys.argv[1], q, r)).read()
        chk("queue %d run %d: the block is held and the run ended" % (q, r), "QUEUE %d BLOCK held" % q in s and "\nDONE" in s and "abort" not in s and "Guru" not in s)
        b = re.findall(r"BURST (\d) frames (\d+) refused (\d+) least (\d+) free after (\d+) other refusals (\d+)", s)
        chk("queue %d run %d: two bursts" % (q, r), len(b) == 2)
        for k, f, no, least, after, other in b:
            chk("queue %d run %d burst %s: %s packets came" % (q, r, k, f), int(f) >= 40)
            refused[q].append(int(no)); print("     refused %s, least free %s B, free after %s B, other refusals %s" % (no, least, after, other))
            if q == 8: chk("queue 8 run %d burst %s: nothing refused" % (r, k), no == "0" and other == "0")
        a = re.findall(r"burst \d: answered.*", d); chk("queue %d run %d: both names answer after each burst" % (q, r), len(a) == 2 and not any("NOT" in x for x in a))
chk("queue 16 was refused memory in both runs (the fault is there to be cured)", len(refused[16]) == 4 and sum(refused[16][:2]) > 0 and sum(refused[16][2:]) > 0)
print("BURST: %d checks, %d failed; refused with 16: %s, with 8: %s" % (n, bad, refused[16], refused[8])); sys.exit(bad != 0 or n < 20)
