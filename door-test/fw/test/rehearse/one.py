# how long BlueRetro 25.04 lives on the emulated chip: the released file by itself, and ours behind the chooser
import sys; sys.argv = ["rh.py", "none"]; s = open("/t/test/rehearse/rh.py").read(); exec(s[:s.index('\nif "home" in STEPS:')])
def tail(l): i = l.find("Hardcoded system"); return re.sub(r"\s+", " ", l[i:])[:1500]
c = Ad(); b, t, a = parts("v25.04"); f = bytearray(b"\xff" * 0x400000)
for at, d in ((0x1000, b), (0x8000, t), (0x10000, a)): f[at:at + len(d)] = d
c.f = f; c.first = bytes(f); c.same = lambda n: None; r, l = c.power(more=75); i = l.find("BTDM_INIT"); print("RELEASED", r, "BTDM at", i, re.sub(r"\s+", " ", l[i:] if i > 0 else l[-600:])[:900]); os._exit(0)
