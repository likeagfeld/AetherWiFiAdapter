# SPDX-License-Identifier: GPL-3.0-only
"""keep.py N LOAD LATE: "Keep" N times, how long its answer takes and whether it comes, with LOAD busy processes beside it; LATE 1: the answer is held back 2.5 s"""
import sys; n, load, late = (int(x) for x in sys.argv[1:4]); sys.argv = ["drive.py", "v1.8.3"]; exec(open("/t/test/door/drive.py").read().split("\nBR = r")[0])
busy = [subprocess.Popen(["sh", "-c", "while :; do :; done"]) for _ in range(load)]; got = []
for i in range(n):
    c = Chip("v1.8.3"); c.orders(21 if late else 0); L = Live(c); L.up(); t = time.time(); why = ""
    try: r = json.loads(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8080/api/keep", data=b"", headers={"X-Aether": "1"}), timeout=30).read())
    except Exception as e: r, why = None, repr(e)
    s = time.time() - t; up = L.says("##DONE FULL"); L.off(); got.append((round(s, 2), bool(r and r["ok"]), bool(up), why)); print(got[-1], flush=True)
[b.kill() for b in busy]; print("load", load, ":", sum(1 for g in got if g[1]), "answers of", n, "slowest", max(g[0] for g in got)); bad = sum(1 for g in got if not (g[1] and g[2])); print(f"{n} checks, {bad} failed, {time.time() - T0:.0f} s"); os._exit(bool(bad))
