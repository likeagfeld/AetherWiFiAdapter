#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Aether WiFi Adapter: do the Part 1 host tests notice a fault? Each line below breaks one rule in a copy of the
source; the tests must then fail. Needs out/host/oracle.h (run_host.sh makes it). One compile at a time.
usage: python -I saturnet/tests/mutate_host.py [cc]"""
import os, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CC = sys.argv[1] if len(sys.argv) > 1 else "gcc"
M = [  # file, text that occurs exactly once, what it becomes, the test that must fail
    ("ae_ini.c", "text[b] == '#' || text[b] == ';'", "text[b] == '#'", "ini"),
    ("ae_ini.c", "text[d] != '=' && text[d] != ':'", "text[d] != '='", "ini"),
    ("ae_ini.c", "(ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch", "ch", "ini"),
    ("ae_ini.c", 'return fail(ini, line, "a key twice in one section");', ";", "ini"),
    ("ae_ini.c", "if (cur >= 0 && have_key && first - a > indent) {", "if (0) {", "ini"),
    ("ae_ini.c", "if (v[1] != '%') return -1;", "", "ini"),
    ("ae_ini.c", "if (text[p] != ' ')", "if (1)", "ini"),
    ("ae_dial.c", 'if (find(d, r.code) >= 0) { add_note(d, r.code, src, AE_WHY_SAME_CODE); continue; }', "", "dial"),
    ("ae_dial.c", 'if (!strcmp(num, AE_HELPER_CODE)) return AE_R_HELPER;', "", "dial"),
    ("ae_dial.c", '!strcmp(num, "0") || !strcmp(num, "00") || !strcmp(num, "9")', '!strcmp(num, "0")', "dial"),
    ("ae_dial.c", "if (comma == 1) { comma = 2; n = 0; }", "", "dial"),
    ("ae_dial.c", "if (loopback(r->host)) WHY(AE_WHY_LOOPBACK);", "", "dial"),
    ("ae_dial.c", 'handler && !strcmp(handler, "transparent")', 'handler && same_nocase(handler, "transparent")', "auth"),
    ("ae_dial.c", "if (v > 65535) return 0;", "", "dial"),
    ("ae_dial.c", "if (!strcmp(r.code, AE_HELPER_CODE)) { add_note(d, r.code, src, AE_WHY_HELPER_CODE); continue; }", "", "dial"),
    ("ae_dial.c", "if (n > AE_INI_MAX_BYTES) return \"too long\";", "", "dial"),
    ("ae_dial.c", "if (!ae_ini_version(text, n)) return \"no version line\";", "", "dial"),
    ("ae_dial.c", "if (d->n == AE_DIAL_MAX) { add_note(d, r.code, src, AE_WHY_FULL); continue; }", "if (d->n == AE_DIAL_MAX) continue;", "dial"),
    ("ae_auth.c", "out[nmagic] = (uint8_t)nsecret;", "out[nmagic] = (uint8_t)(nsecret + nmagic);", "auth"),
    ("ae_auth.c", "nsecret > 255 || ", "", "auth"),
    ("ae_auth.c", "return n >= 1 && answer[0] == 0x01;", "return n >= 1 && answer[0] != 0x00;", "auth"),
    ("ae_auth.c", "if (i && in[i - 1] == 0x7e) continue;", "", "auth"),
    ("ae_auth.c", "if (*flag && in[0] != 0x7e) out[o++] = 0x7e;", "", "auth"),
    ("ae_store.c", "if (memcmp(sum, h + 32, 32)) return 0;", "", "store"),
    ("ae_store.c", "slot = slot == 0 ? 1 : 0; ", "slot = slot < 0 ? 0 : slot; ", "store"),
    ("ae_store.c", "(int32_t)(a.seq - b.seq) > 0", "(int32_t)(a.seq - b.seq) < 0", "store"),
    ("ae_store.c", "aw_sha256_update(&c, h, 32);\n    for", "for", "store"),
    ("ae_door.c", "if (need > HELLO_MAX || need + 1 > cap) return -1;", "if (need + 1 > cap) return -1;", "door"),
    ("ae_door.c", '!memcmp(st, "OK", 2) && ste == end', '!memcmp(st, "OK", 2)', "door"),
    ("ae_upd.c", 'if (seen & 16) return "text after the signature";', "", "upd"),
    ("ae_upd.c", "if (!verify || verify(ctx, (const uint8_t *)c->signed_text, c->signed_len, c->sig, c->sig_len) != 1) return AE_UPD_BAD_SIG;", "", "upd"),
    ("ae_upd.c", "if (ae_version_cmp(c->version, now->running) <= 0) return AE_UPD_NOT_NEWER;", "if (ae_version_cmp(c->version, now->running) < 0) return AE_UPD_NOT_NEWER;", "upd"),
    ("ae_upd.c", "if (now->in_call) return AE_UPD_BUSY;", "", "upd"),
    ("ae_upd.c", "if (c->size > now->slot_size) return AE_UPD_TOO_BIG;", "", "upd"),
    ("ae_upd.c", 'if (!nl) return "cut short";', "if (!nl) nl = text + n;", "upd"),
    ("ae_upd.c", "if (oa != ob) return oa < ob ? -1 : 1;", "", "upd"),
    ("ae_upd.c", "            c->signed_len = a;", "            c->signed_len = n;", "upd"),
    ("ae_store.c", "    return newest(f, kind, info) < 0 ? -1 : 0;", "    return newest(f, kind, info) < 0 ? 0 : 0;", "store"),
    ("ae_list.c", "if (l->version && l->version >= v) return", "if (l->version && l->version > v) return", "list"),
    ("ae_list.c", "return !in_call && (int32_t)(up_s - l->next_s) >= 0;", "return (int32_t)(up_s - l->next_s) >= 0;", "list"),
    ("ae_list.c", "if (!network) return 0;", "", "list"),
    ("ae_list.c", "if (why) return done(l, AE_LIST_BAD, up_s, AE_LIST_RETRY_S, why);", "", "list"),
    ("ae_list.c", "    l->version = v;\n", "", "list"),
    ("ae_list.c", 'return done(l, AE_LIST_NOT_SAVED, up_s, AE_LIST_RETRY_S, "the adapter\'s flash refused the new list");', 'return done(l, AE_LIST_NEW, up_s, AE_LIST_EVERY_S, "");', "list"),
    ("ae_list.c", "done(l, AE_LIST_NO_ANSWER, up_s, AE_LIST_RETRY_S, why);", "done(l, AE_LIST_NO_ANSWER, up_s, AE_LIST_EVERY_S, why);", "list"),
]


def run(src_dir, test):
    core = os.path.join(ROOT, "firmware", "components", "aw_core")
    out = os.path.join(ROOT, "out", "host")
    exe = os.path.join(out, "mut_%s.exe" % test)
    srcs = [os.path.join(src_dir, f) for f in ("ae_ini.c", "ae_dial.c", "ae_auth.c", "ae_store.c", "ae_door.c", "ae_upd.c", "ae_list.c")]
    cmd = [CC, "-std=c11", "-O1", "-w", "-I", src_dir, "-I", os.path.join(ROOT, "saturnet", "tests"), "-I", out, "-I", os.path.join(core, "include"),
           os.path.join(ROOT, "saturnet", "tests", "test_%s.c" % test)] + srcs + [os.path.join(core, "aw_sha256.c"), "-o", exe]
    c = subprocess.run(cmd, capture_output=True, text=True)
    if c.returncode: return "does not compile: " + c.stderr[-300:]
    try: r = subprocess.run([exe], capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired: return "fail"
    return "pass" if r.returncode == 0 else "fail"


def main():
    tmp = tempfile.mkdtemp(prefix="ae-mut-")
    bad = 0
    try:
        src = os.path.join(ROOT, "saturnet", "aether")
        for t in sorted({m[3] for m in M}):
            assert run(src, t) == "pass", "the unchanged source must pass test_%s first" % t
        for i, (f, old, new, test) in enumerate(M):
            d = os.path.join(tmp, "m%d" % i); os.makedirs(d)
            for name in os.listdir(src):
                if name.startswith("ae_") and name.endswith((".c", ".h")): shutil.copy(os.path.join(src, name), d)
            text = open(os.path.join(d, f), newline="").read()
            if text.count(old) != 1: print("STALE %2d %s: %r occurs %d times" % (i, f, old[:50], text.count(old))); bad += 1; continue
            open(os.path.join(d, f), "w", newline="").write(text.replace(old, new))
            got = run(d, test)
            if got != "fail": print("NOT NOTICED %2d %s: %r -> %s" % (i, f, old[:60], got)); bad += 1
        print("mutations: %d, noticed %d, not noticed or stale %d" % (len(M), len(M) - bad, bad))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
