"""mkkeys.py OUT.h: two signing keys made for this run and thrown away; only their public halves are written."""
import sys
from cryptography.hazmat.primitives import serialization as s
from cryptography.hazmat.primitives.asymmetric import ec
rows = []
for _ in range(2):
    d = ec.generate_private_key(ec.SECP256R1()).public_key().public_bytes(s.Encoding.DER, s.PublicFormat.SubjectPublicKeyInfo)
    assert len(d) == 91
    rows.append("    {" + ", ".join("0x%02x" % b for b in d) + "},\n")
open(sys.argv[1], "w", newline="\n").write("/* made by firmware/tools/make_channel.py: the public halves of the update's two signing keys (DER, P-256) */\n"
    "#define AW_SELF_KEYS 2\nstatic const unsigned char AW_SELF_KEY[AW_SELF_KEYS][91] = {\n" + "".join(rows) + "};\n")
