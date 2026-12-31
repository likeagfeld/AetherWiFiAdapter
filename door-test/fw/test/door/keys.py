"""keys.py FOLDER OUT: the test's own keys and server certificate as the two headers the Door is built with. Never the real ones"""
import subprocess, sys
f, o = sys.argv[1:]
d = [subprocess.run(["openssl", "pkey", "-in", f"{f}/{k}.pem", "-pubout", "-outform", "DER"], stdout=subprocess.PIPE, check=True).stdout for k in ("first", "spare")]
open(o + "/aw_self_keys.h", "w").write("#define AW_SELF_KEYS 2\nstatic const unsigned char AW_SELF_KEY[AW_SELF_KEYS][91] = {\n" + "".join("  {" + ",".join(map(str, x)) + "},\n" for x in d) + "};\n")
open(o + "/aw_self_ca.h", "w").write("static const char AW_SELF_CA[] =\n" + "\n".join('"%s\\n"' % l for l in open(f + "/srv.crt").read().split("\n") if l) + ";\n")
