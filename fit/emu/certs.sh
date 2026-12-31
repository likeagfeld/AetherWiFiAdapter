#!/bin/bash
# certs.sh DIR: two roots, a server's certificate from each, two signing keys; all for this run only
set -euo pipefail; cd "$1"; mkdir -p certs keys
for c in root other; do
  openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/O=Test only/CN=$c" -addext "basicConstraints=critical,CA:TRUE" -keyout certs/$c.key -out certs/$c.crt 2> /dev/null
  openssl req -newkey rsa:2048 -nodes -subj "/CN=10.0.2.2" -keyout certs/leaf.key -out certs/leaf.csr 2> /dev/null
  printf 'subjectAltName=IP:10.0.2.2\n' > certs/ext; openssl x509 -req -in certs/leaf.csr -CA certs/$c.crt -CAkey certs/$c.key -CAcreateserial -days 30 -extfile certs/ext -out certs/leaf.crt 2> /dev/null
  cat certs/leaf.crt certs/leaf.key > certs/$c.pem
done
for k in first spare unknown; do openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out keys/$k.pem 2> /dev/null; done
python3 - <<'PY'
import subprocess
der = lambda k: subprocess.run(["openssl", "pkey", "-in", "keys/%s.pem" % k, "-pubout", "-outform", "DER"], stdout=subprocess.PIPE, check=True).stdout
open("main/aw_self_keys.h", "w").write("#define AW_SELF_KEYS 2\nstatic const unsigned char AW_SELF_KEY[AW_SELF_KEYS][91] = {\n" + "".join("    {" + ", ".join("0x%02x" % b for b in der(k)) + "},\n" for k in ("first", "spare")) + "};\n")
t = open("certs/root.crt").read().strip().split("\n")
open("main/aw_self_ca.h", "w").write("static const char AW_SELF_CA[] =\n" + "\n".join('    "%s\\n"' % l for l in t) + ";\n")
PY
