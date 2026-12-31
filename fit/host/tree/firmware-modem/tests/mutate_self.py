#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Is every rule of aw_self.c noticed by test_self when it is taken out?   mutate_self.py <scratch dir>   (needs gcc)"""
import os, subprocess, sys
R = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
A, C, T = R + "/saturnet/aether", R + "/firmware/components/aw_core", sys.argv[1]
M = [
    ("strncmp(w->line + 8, \" 200\", 4)", "0"),
    ("r == AW_SELF_ANSWER && w->missing ? AW_SELF_NONE : r", "r"),
    (" && (!w->line[12] || w->line[12] == ' ')", ""),
    ("r == AW_SELF_THERE || r == AW_SELF_NONE", "r == AW_SELF_THERE"),
    ("    if (value(w->line, \"transfer-encoding\") || (", "    if (("),
    ("(v = value(w->line, \"content-encoding\")) != NULL && strcmp(v, \"identity\")", "0"),
    ("        if (w->has_length || w->line_long || !*v) {", "        if (w->line_long || !*v) {"),
    ("        if (!w->has_length) {", "        if (0) {",        # the length's own check catches it too: both out
     "(want ? w->length != want : w->length == 0 || w->length > most)", "0"),
    ("        if (++w->head > AW_SELF_HEAD_MAX) {", "        if (0) {"),
    ("(want ? w->length != want : w->length == 0 || w->length > most)", "(!want && w->length > most)"),
    ("            if (k > w->length - w->got) {", "            if (0) {"),
    ("    if (!p->room(p->c)) {", "    if (0) {"),
    ("n == -2 ? AW_SELF_NO_TRUST : AW_SELF_NO_NET", "AW_SELF_NO_NET"),
    ("        if (p->now(p->c) - t >= AW_SELF_CONNECT_MS) {", "        if (p->now(p->c) - t >= 100u * AW_SELF_CONNECT_MS) {"),
    ("now - w->heard >= AW_SELF_SILENT_MS || ", ""),
    (" || now - w->t0 >= AW_SELF_WHOLE_MS", ""),
    ("        if (p->stop(p->c)) {            /* before the bytes go anywhere */", "        if (0) {"),
    ("    p->close(p->c);\n    return r;", "    if (!r) p->close(p->c);\n    return r;"),
    ("memcmp(is, w->ch.sha256, 32) || ", ""),
    (" || strcmp(w->up.version, w->ch.version)", ""),
    ("    } else if (p->stop(p->c)) {\n        w->why = AW_SELF_DROPPED;\n    }", "    }"),
    ("    if (p->stop(p->c)) {                /* the last moment", "    if (0) {                /* the last moment"),
    ("    if (p->save(p->c, w->st)) {\n", "    if (p->save(p->c, w->st) && 0) {\n"),
    ("    ae_upd_note_trial(w->st, w->ch.version); ", "    "),
    ("        (void)aw_update_finish(&w->up);     /* short", "        ;     /* short"),
    ("    n.in_call = p->stop(p->c);", "    n.in_call = 0;",     # so does the look before the connection: both out
     "    if (p->stop(p->c)) {\n        return AW_SELF_DROPPED;\n    }\n    if (!p->room", "    if (!p->room"),
    ("aw_layout(n.project) != AW_LAY_TWO", "0"),
    ("&ops, n.project,", "&ops, \"aether-wifi-adapter-one\","),
    ("(in->on && (int32_t)", "((int32_t)"),
    ("!in->joined || !in->confirmed || ", "!in->joined || "),
    ("!in->joined || !in->confirmed", "!in->confirmed"),
    ("(!in->known || aw_self_quiet(w, now, in))", "1"),
    ("(!in->known || aw_self_quiet(w, now, in))", "aw_self_quiet(w, now, in)"),
    ("w->running || w->installed ||", "w->running ||"),
    ("in->asked || w->want", "w->want"),
    ("result == AW_SELF_READY ? now : ", ""),
    ("return !in->busy && now - w->busy_ms >= AW_SELF_QUIET_MS && ", "return !in->busy && "),
    (" && (!in->any || now - in->heard >= AW_SELF_QUIET_MS)", ""),
    ("ae_upd_next_s(aw_self_worked(result))", "ae_upd_next_s(1)"),
    ("    w->want = 0;\n", ""),
]
O, D, U = "firmware-modem/aw_offer.c", "firmware-modem/aw_modem.c", "saturnet/aether/ae_upd.c"
M2 = [
    (U, "        if (!crashed) {", "        if (0) {"),
    (O, "return o->asked || quiet;", "return 1;"),
    (O, "return o->asked || quiet;", "return quiet;"),
    (O, "    if (call) { ", "    if (0) { "),
    (O, "    if (asked && r == AW_SELF_DROPPED) {", "    if (0) {"),
    (O, " && r != AW_SELF_READY) {", ") {"),
    (O, "n < sizeof(o->ver) && ", "n < 32 && "),
    (O, "strspn(version, \"0123456789.\") == n", "1"),
    (O, "p > 99 ? 99 : p", "p"),
    (O, "!on && !o->asked ?", "0 ?"),
    (O, "    return ask == 2 && o->installed && !call;", "    return ask == 2 && 0;"),
    (O, "    t->tried = 1;\n", ""),
    (O, " || !home || ", " || "),
    (O, " || !page || ", " || "),
    (O, " || frames == 0", ""),
    (O, " >= AW_TRIAL_GOOD_S && !call;", " >= AW_TRIAL_GOOD_S;"),
    (O, "    if (!t->on || !up) {", "    if (!t->on) {"),
    (O, "    if (!t->on || !up) {", "    if (!up) {"),
    (D, "m->upd_later ? AW_MODEM_U_NONE : ", ""),
    (D, "m->upd_ask == 1 ? AW_MODEM_U_RUNS : ", ""),
    (D, "l[5] == '1' && !call && ", "l[5] == '1' && "),
    (D, "l[5] == 'R' && !call && m->upd == AW_MODEM_U_DONE", "l[5] == 'R'"),
    (D, "    if (offer(m, l, n)) {", "    if (0) {"),
]
os.makedirs(T, exist_ok=True)
src = open(R + "/firmware-modem/aw_self.c", encoding="utf-8", newline="").read()


def run(text, file=None, other=None):
    """aw_self.c as `text`, or one of the other three files as `other`"""
    open(T + "/aw_self.c", "w", newline="\n").write(text)
    src = {f: R + "/" + f for f in (O, D, U)}
    if file:
        src[file] = T + "/" + os.path.basename(file)
        open(src[file], "w", newline="\n").write(other)
    c = subprocess.run(["gcc", "-std=gnu11", "-O1", "-w", "-I" + R + "/firmware-modem", "-I" + A, "-I" + C + "/include", "-I" + R + "/saturnet/tests", R + "/firmware-modem/tests/test_self.c",
                        T + "/aw_self.c", src[O], src[D], src[U], C + "/aw_update.c", C + "/aw_sha256.c", "-o", T + "/m"], capture_output=True, text=True)
    if c.returncode:
        return "does not compile: " + c.stderr[-200:]
    try:
        return "pass" if subprocess.run([T + "/m"], capture_output=True, timeout=60).returncode == 0 else "fail"
    except subprocess.TimeoutExpired:
        return "fail"


first = run(src)
assert first == "pass", "the unchanged source must pass first: " + first
bad = 0
for i, m in enumerate(M):
    text, old = src, m[0]
    stale = [o for o in m[::2] if src.count(o) != 1]
    for o, n in zip(m[::2], m[1::2]):
        text = text.replace(o, n)
    got = "stale: %r" % stale if stale else run(text)
    if got != "fail":
        bad += 1
        print("NOT NOTICED %2d %r: %s" % (i, old[:70], got))
for f, o, n in M2:
    whole = open(R + "/" + f, encoding="utf-8", newline="").read()
    got = "stale" if whole.count(o) != 1 else run(src, f, whole.replace(o, n))
    if got != "fail":
        bad += 1
        print("NOT NOTICED %s %r: %s" % (os.path.basename(f), o[:70], got))
M += M2
print("mutate_self: %d, noticed %d, not noticed or stale %d" % (len(M), len(M) - bad, bad))
sys.exit(1 if bad else 0)
