#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Planted faults in the join (aw_help.c): each must make test_help fail, without the option or with it.
  mutate_help.py <T>     T: the folder a run of run-pc.sh left its objects in (it is only read, and T/mut written)
A fault that no test notices is printed as LIVES. Exit 0: none lives and every fault's place was found once."""
import os, subprocess, sys

T = sys.argv[1]
M = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
AEL = os.environ["AEL"]
INC = ["-I" + AEL + "/../p2", "-I" + AEL, "-I" + M + "/../firmware/components/aw_core/include", "-I" + M + "/../saturnet/aether/fw"]
FAULTS = [
    # which disc our console said it is
    ("    disc_said(h);\n", "", ""),
    ("    if (v->disc_game == h->disc[0] && v->disc.files == h->disc[1] && v->disc.whole == h->disc[2]) {", "    if (0) {", ""),
    ("    if (v->disc_game == h->disc[0] && v->disc.files == h->disc[1] && v->disc.whole == h->disc[2]) {", "    if (v->disc_game == h->disc[0]) {", ""),
    ("{ memcpy(h->disc_fig, h->disc, sizeof(h->disc_fig)); }", "{ (void)h; }", ""),
    # the block, taken only for a game
    ("    if (aw_help_tls_active(h)) {        /* its memory comes back", "    if (0) {        /* its memory comes back", "k"),
    ("        ls_rule(h, 1);                  /* and no new one starts meanwhile */\n", "", "k"),
    ("        *got = 1;\n        return NULL;", "        *got = 0;\n        return NULL;", "k"),
    ("    ls_rule(h, 1);                      /* first: from here", "    /* first: from here", ""),
    ("    if (!h->game) {\n        h->game = 1;\n        (void)aefw_game(h->fw, 1);\n    }\n    m = h->ls", "    m = h->ls", ""),
    ("    m = h->ls ? NULL : h->port.take(h->port.ctx, need);", "    m = h->port.take(h->port.ctx, need);", ""),
    ("    if (!m) {\n        ls_rule(h, 0);\n        h->ls_none++;", "    if (!m) {\n        h->ls_none++;", ""),
    ("    h->ls_lent = need;\n", "", ""),
    ("    *got = need;\n", "    *got = 0;\n", ""),
    ("    if (mem && mem == h->ls) {", "    if (mem) {", ""),
    ("    if (!h->cfg.ls_bytes || h->ls || (h->ls_room_us", "    if (!h->cfg.ls_bytes || (h->ls_room_us", ""),
    ("h->now_us - h->ls_room_us < LS_ROOM_US)) {", "0)) {", ""),
    ("    if (h->ls_room_us && aw_help_tls_active(h)) {", "    if (0) {", "k"),
    ("#define LS_ROOM_US 500000u", "#define LS_ROOM_US 5000000u", ""),
    ("    if (cap != h->ls_cap) {\n        h->ls_cap = cap;\n        p2_core_ls_shell(", "    if (cap != h->ls_cap) {\n        h->ls_cap = cap;\n        if (0) p2_core_ls_shell(", ""),
    ("    if (h->ls_rule && !h->ls && h->now_us - h->ls_ask_us > LS_ASK_US) {", "    if (0) {", "k"),
    ("    if (h->ls_rule && !h->ls && h->now_us - h->ls_ask_us > LS_ASK_US) {", "    if (h->ls_rule && h->now_us - h->ls_ask_us > LS_ASK_US) {", ""),
    ("#define LS_ASK_US 1000000u", "#define LS_ASK_US 100000u", "k"),
    ("    game = h->plays || h->ls_rule;", "    game = h->plays;", ""),
    ("    b &= ~(size_t)7;\n    return b && b >= least ? b : 0;", "    return b && b >= least ? b : 0;", ""),
    ("    return b && b >= least ? b : 0;", "    return b;", ""),
    ("    size_t b = room < most ? room : most;", "    size_t b = room;", ""),
    # the save buffer and the tables
    ("    h->save = (uint8_t *)h->port.take(h->port.ctx, P2_LS_SAVE_MAX);", "    h->save = NULL;", ""),
    ("    if (!h->save && !h->place_none) {\n        h->save_none++;", "    if (!h->save && !h->place_none) {", ""),
    ("    if (!m) {\n        h->save_none++;", "    if (!m) {", ""),
    ("unsigned t = h->cfg.titles && h->cfg.titles < P2_GL_GAMES ? h->cfg.titles : P2_GL_GAMES;", "unsigned t = P2_GL_GAMES;", ""),
    ("2u * t + 1u > P2_PICKS_ROWS ? P2_PICKS_ROWS : 2u * t + 1u);", "2u * t + 1u);", ""),
    ("    p2_core_games_lend(h->core, h->games, h->rows_games);", "    p2_core_games_lend(h->core, h->games, P2_GAMES_MAX);", ""),
    ("    p2_core_picks_lend(h->core, h->picks, h->rows_picks);", "    p2_core_picks_lend(h->core, h->picks, P2_PICKS_ROWS);", ""),
    ("    h->ls_lent = 0;\n    h->ls_cap = 0;\n", "    h->ls_lent = 0;\n", ""),
    # the page's "who is playing"
    ("    if (h->cfg.live_port == 0 || core_unsent(h) != 0) {", "    if (h->cfg.live_port == 0) {", ""),
    ("        aw_live_answer(&h->live, d, n);         /* the page's server: none of the core's */\n        return;\n", "        aw_live_answer(&h->live, d, n);\n", ""),
    ("port == h->cfg.live_port && memcmp(a, h->cfg.live_ip, 4) == 0) {", "port == h->cfg.live_port) {", ""),
    ("        live_out(h, t, aw_live_end(&h->live, t, sizeof(t)));\n", "", ""),
    # how long the driver's word stays away
    ("        if (h->pads_out == h->pads_left) {\n            h->word_ms =", "        if (0) {\n            h->word_ms =", ""),
    ("                    word_waited(h, (uint32_t)aefw_now_ms(h->fw));\n", "", ""),
]
LIVE = [        # and in aw_live.c
    ("        memcpy(out + 4, l->token, 16);\n", ""),
    ("        if (l->wait == AW_LIVE_ASKED) {", "        if (1) {"),
    ("        if (l->wait == AW_LIVE_ASKED) {", "        if (0) {"),
    ("again ? AW_LIVE_LAST : AW_LIVE_ASKED;", "AW_LIVE_ASKED;"),
    ("    if (n == 5 && memcmp", "    if (n >= 5 && memcmp"),
    ("    } else if (n == 22 && memcmp", "    } else if (n >= 22 && memcmp"),
    ("(d[i] >= 'a' && d[i] <= 'f')", "(d[i] >= 'A' && d[i] <= 'f')"),
    ("    } else if (l->told || (again && l->gone)) {", "    } else if (0) {"),
    ("    l->told = 0;\n    l->gone = 1;\n", "    l->gone = 1;\n"),
    ("    if (name_ok(c->lobby.name, c->lobby.name_len)) {", "    if (1) {"),
]
src = open(M + "/aw_help.c", encoding="utf-8").read()
live_src = open(M + "/aw_live.c", encoding="utf-8").read()
os.makedirs(T + "/mut", exist_ok=True)
objs = ["aw_shell.o", "aw_side.o", "aw_door.o", "aw_call.o", "aw_modem.o", "aw_fig.o"]
lib = sorted(f for f in os.listdir(T + "/p2lib") if f.endswith(".o"))


def run(keep, text, live=live_src):
    c = T + "/mut/aw_help.c"
    open(c, "w", encoding="utf-8", newline="\n").write(text)
    d = ["-DAEFW_KEEP"] if keep else []
    if subprocess.run(["gcc", "-std=c11", "-O1", "-c", "-w"] + d + INC + ["-I" + M, c, "-o", T + "/mut/aw_help.o"]).returncode:
        return "does not compile"
    open(T + "/mut/aw_live.c", "w", encoding="utf-8", newline="\n").write(live)
    if subprocess.run(["gcc", "-std=c11", "-O1", "-c", "-w"] + INC + ["-I" + M, T + "/mut/aw_live.c", "-o", T + "/mut/aw_live.o"]).returncode:
        return "does not compile"
    link = [T + "/mut/aw_help.o", T + "/mut/aw_live.o"] + [T + "/" + o for o in objs]
    link += [T + "/keep/aefw.o"] + [T + "/p2lib/" + f for f in lib if f != "aefw.o"] if keep else [T + "/p2lib/" + f for f in lib]
    if subprocess.run(["gcc", "-std=gnu11", "-O1", "-w"] + d + INC + [M + "/tests/test_help.c"] + link + ["-o", T + "/mut/t.exe", "-lm"]).returncode:
        return "does not link"
    try:
        r = subprocess.run([T + "/mut/t.exe"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
    except subprocess.TimeoutExpired:
        return "caught (the test did not end)"
    return "LIVES" if r.returncode == 0 else "caught"


bad = 0
for keep in (0, 1):
    base = run(keep, src)
    print("%s: the code as it is: %s" % ("with the option" if keep else "without the option", "passes" if base == "LIVES" else base))
    if base != "LIVES":
        bad += 1
        continue
    n = live = 0
    for old, new, only in FAULTS:
        if src.count(old) != 1:
            print("  PLACE NOT FOUND ONCE (%d): %r" % (src.count(old), old[:60]))
            bad += 1
            continue
        if only == "k" and not keep:
            continue                    # needs an open secure request, which the PC has only with the option
        n += 1
        r = run(keep, src.replace(old, new))
        if r != "caught" and not r.startswith("caught"):
            live += 1
            bad += 1
            print("  %s: %r -> %r" % (r, old[:70], new[:50]))
    for old, new in LIVE if not keep else ():
        if live_src.count(old) != 1:
            print("  PLACE NOT FOUND ONCE (%d): %r" % (live_src.count(old), old[:60]))
            bad += 1
            continue
        n += 1
        r = run(keep, src, live_src.replace(old, new))
        if not r.startswith("caught"):
            live += 1
            bad += 1
            print("  aw_live.c: %s: %r -> %r" % (r, old[:70], new[:50]))
    print("  %d faults planted, %d not caught" % (n, live))
print("MUTATE HELP: %s" % ("PASS" if not bad else "FAIL"))
sys.exit(1 if bad else 0)
