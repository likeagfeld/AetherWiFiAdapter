#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter, Part 2: each fault below is put into a copy of the tree, one at a time, and the platform
layer's host tests (tests/run_fw.sh) must then fail. usage: mutate_fw.py   (run where run_fw.sh runs: Linux, gcc)"""
import os, shutil, subprocess, sys, tempfile
ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
C = "aether/fw/aefw.c"; K = "aether/fw/aefw_sock.c"; T = "tools/fw_sizes.py"
FAULTS = [
    ("a secure request is let through while a game runs", C, "if (__atomic_load_n(&fw->game, __ATOMIC_SEQ_CST)) {", "if (0) {"),
    ("a second secure request starts while one runs", C, "if (__atomic_exchange_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST)) return AEFW_E_BUSY;\n    if (__atomic_load_n(&fw->game, __ATOMIC_SEQ_CST)) {", "__atomic_store_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST);\n    if (__atomic_load_n(&fw->game, __ATOMIC_SEQ_CST)) {"),
    ("one on the kept connection starts while another runs", C, "if (__atomic_exchange_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST)) return AEFW_E_BUSY;\n    game = __atomic_load_n(&fw->game, __ATOMIC_SEQ_CST);", "__atomic_store_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST);\n    game = __atomic_load_n(&fw->game, __ATOMIC_SEQ_CST);"),
    ("the kept connection is let go under a running request", C, "if (__atomic_exchange_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST)) return AEFW_E_BUSY;\n    if (fw->k.alive) {\n        fw->k.dropped++;", "__atomic_store_n(&fw->tls_active, 1, __ATOMIC_SEQ_CST);\n    if (fw->k.alive) {\n        fw->k.dropped++;"),
    ("a game's start is not told that a request still runs", C, "return running && __atomic_load_n(&fw->tls_active, __ATOMIC_SEQ_CST) ? 1 : 0;", "return 0;"),
    ("the game flag is never set", C, "__atomic_store_n(&fw->game, running ? 1 : 0, __ATOMIC_SEQ_CST);", "(void)running;"),
    ("a stored value is written while a call is up", C, "if (__atomic_load_n(&fw->call, __ATOMIC_SEQ_CST)) { fw->m.nv_refused++; return AEFW_E_BUSY; }", ""),
    ("a stored value's check sum: its first byte is not looked at", C, "if (b[n + 1] != (uint8_t)c ||", "if ("),
    ("a stored value of another version is taken", C, "if (got != (int)(n + 5) || b[0] != AEFW_NV_VERSION) return AEFW_E_NONE;", "if (got != (int)(n + 5)) return AEFW_E_NONE;"),
    ("a datagram one byte over the buffer is handed on cut", C, "if ((size_t)n > AEFW_RX_BYTES) { fw->m.rx_over++; continue; }", "if ((size_t)n > AEFW_RX_BYTES) n = (int)AEFW_RX_BYTES;"),
    ("more than 64 datagrams are read in one turn", C, "for (; n_read < AEFW_READS; n_read++) {", "for (; n_read < 4 * AEFW_READS; n_read++) {"),
    ("the echo answers any address", C, "!memcmp(fw->rx, \"AEFW?\", 5) && home_address(ip)) {", "!memcmp(fw->rx, \"AEFW?\", 5) && (home_address(ip) || ip)) {"),
    ("a late turn is not counted", C, "if (gap >= AEFW_LATE_US) fw->m.late++;", ""),
    ("the heap is not read while a request runs", C, "if (h.free_now < fw->m.tls_low_free) fw->m.tls_low_free = h.free_now;", ""),
    ("the two powers are not compared", C, "(!memcmp(v, v + P2_DH_LEN, P2_DH_LEN) && !memcmp(v + 2 * P2_DH_LEN, v + 3 * P2_DH_LEN, P2_DH_LEN)) : -1;", "1 : -1;"),
    ("the host's bundle leaves with all the rest", K, " || d[4] == 13", ""),
    ("Per player's packets leave with all the rest", K, " || d[4] == 25", ""),
    ("the room's packets leave first too", K, "(d[4] == 12 ||", "(d[4] == 12 || d[4] == 11 ||"),
    ("what is not ours is marked by its fifth byte", K, " && !memcmp(d, \"SBL2\", 4)", ""),
    ("a new socket under an old number is taken for marked", K, "    marked_fd = -1;  ", "    "),
    ("one socket's mark is taken for the other's", K, "fd != marked_fd || tos != marked", "marked_fd < 0 || tos != marked"),
    ("a refused mark is taken for set", K, " == 0 ? fd : -1;", " == 0 ? fd : fd;"),
    ("the mark is set with every packet", K, "fd != marked_fd || tos != marked", "1"),
    ("a classic game's bytes are not marked", K, "out(fd, ip, port, d, n, FIRST); }", "out(fd, ip, port, d, n, 0); }"),
    ("the size gate lets 90 % + 1 pass", T, "if app_bytes > limit:", "if app_bytes > limit + 1:"),
    ("the size gate lets the static budget + 1 pass", T, "if st > static_max:", "if st > static_max + 1:"),
    ("the size gate passes a map without the sections", T, "if s not in sections: why.append(", "if False: why.append("),
    ("the heap gate forgets the measured peer table", T, "more = PEER_MEASURED - PEER_PLANNED + (REASS_WORST if reass else 0)", "more = (REASS_WORST if reass else 0)"),
    ("the heap gate passes a row that is short", T, "if planned and m < 0]", "if planned and m < -1]"),
    ("a secure connection outside the gate is not reported", T, "else: bad.append(\"%s names a secure connection (lines %s): it must go through aefw_https\" % (f, lines))", "else: pass"),
    ("a second call of the port's https is not reported", T, "if len(calls) != 1 or calls[0][0] != \"aether/fw/aefw.c\":", "if not calls:"),
]

def main():
    caught = 0
    tmp = tempfile.mkdtemp()
    try:
        for i, (what, rel, old, new) in enumerate(FAULTS):
            d = os.path.join(tmp, "m%d" % i)
            for sub in ("aether", "helper", "tests", "tools"):
                shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, "saturnet", sub), ignore=shutil.ignore_patterns("__pycache__", "upstream"))
            shutil.copytree(os.path.join(ROOT, "..", "firmware", "components", "aw_core"), os.path.join(d, "firmware", "components", "aw_core"))
            p = os.path.join(d, "saturnet", rel)
            s = open(p, newline="").read()
            if s.count(old) != 1:
                print("INVALID %-58s the text to change occurs %d times" % (what, s.count(old))); continue
            open(p, "w", newline="").write(s.replace(old, new))
            env = dict(os.environ, SAN=os.environ.get("MUT_SAN", ""), OUT=os.path.join(d, "o"))
            r = subprocess.run(["sh", os.path.join(d, "saturnet", "tests", "run_fw.sh")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            built = "DID NOT BUILD" not in r.stdout
            ok = r.returncode != 0 and built and "FAIL" in r.stdout
            caught += ok
            first = next((l for l in r.stdout.split("\n") if l.startswith("FAIL")), "")
            print("%s %-58s %s" % ("caught " if ok else "MISSED " if built else "NOBUILD", what, first[:110]))
            shutil.rmtree(d, ignore_errors=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("FW MUTATIONS: %d of %d caught" % (caught, len(FAULTS)))
    return 0 if caught == len(FAULTS) else 1

if __name__ == "__main__":
    sys.exit(main())
