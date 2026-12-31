#!/usr/bin/env python3
"""Mutation check: each small change to aw_core must make run.sh fail.
A mutant that survives means a test that cannot fail. Exits non-zero if any survives or is invalid."""
import os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
CORE = os.path.join(HERE, "..", "components", "aw_core")
WORK = os.environ.get("OUT", "/tmp/aw-tests") + "/mut"

MUTANTS = [
    ("aw_crc8.c", "(crc << 1) ^ 0x07)", "(crc << 1) ^ 0x06)"),
    ("aw_link.c", "if (l->knock_sr == AW_KNOCK_WORD) {", "if ((l->knock_sr & 0xFFFF) == (AW_KNOCK_WORD & 0xFFFF)) {"),
    ("aw_link.c", "    l->knock_sr = (l->knock_sr << 1) | dtr;", "    l->knock_sr = (l->knock_sr << 1) | dth;"),
    ("aw_link.c", "        if (!l->gap) {\n            return 0;", "        if (0) {\n            return 0;"),
    ("aw_link.c", "        if (l->knock_sr && quiet > AW_KNOCK_GAP_US * l->ticks_per_us) {", "        if (0) {"),
    ("aw_link.c", "            l->stats.quiet_edges += 2;\n            l->knock_sr = 0;", "            l->stats.quiet_edges += 2;"),
    ("aw_link.c", "        if (quiet > AW_SLEEP_US * l->ticks_per_us) {", "        if (0) {"),
    ("aw_link.c", "        if (quiet > AW_FRAME_GAP_US * l->ticks_per_us) {", "        if (0) {"),
    ("aw_link.c", "    frame_step(l, dtr);", "    frame_step(l, dth);"),
    ("aw_link.c", "nib = (i & 1u) ? AW_NAK : AW_ACK;", "nib = (i & 1u) ? AW_ACK : AW_NAK;"),
    ("aw_link.c", "            if (seq == l->rx_last) {", "            if (0) {"),
    ("aw_link.c", "(uint8_t)(l->ub[2 + k % n] ^ ((k / n) * 0x55u))", "(uint8_t)(l->ub[2 + k % n] ^ ((k / n) * 0x54u))"),
    ("aw_link.c", "            l->tx_seq = (uint8_t)((l->tx_seq + 1u) & 3u);", "            l->tx_seq = l->tx_seq;"),
    ("aw_link.c", "            commit(l, l->t0bit == 1 && bit == 0);", "            commit(l, 1);"),
    ("aw_link.c", "    if (l->fifo_head - l->fifo_tail >= AW_FIFO) {", "    if (0) {"),
    ("aw_link.c", "    l->out.tl ^= 1u;\n    l->stats.steps++;", "    l->stats.steps++;"),
    ("aw_link.c", "            nib = l->up_okf ? AW_NAK : AW_ACK;", "            nib = l->up_okf ? AW_ACK : AW_NAK;"),
    ("aw_link.c", "AW_PIPE - (l->pu_head - l->pu_tail) < (uint32_t)l->lup - 3u) {", "0) {"),
    ("aw_link.c", "            l->pd_tail = l->pd_head; /* a new session", "            /* a new session"),
    ("aw_link.c", "        if (!l->cur_n && l->mode == AW_MODE_PIPE) {", "        if (0) {"),
    ("aw_link.c", "    if (n > room) {\n        n = room;\n    }", ""),
    ("aw_update.c", "if (memcmp(digest, u->digest_rx, 32) != 0) {", "if (0) {"),
    ("aw_update.c", "if (*p != u->xor_sum) {", "if (0) {"),
    ("aw_update.c", "if (u->state != AW_UPD_BODY || u->received != u->declared) {", "if (u->state != AW_UPD_BODY) {"),
    ("aw_update.c", "if (strnlen(name, 32) != strlen(u->project) || strncmp(name, u->project, 32) != 0) {", "if (0) {"),
    ("aw_update.c", "if (declared_size < AW_UPD_MIN_SIZE || declared_size > slot_size) {", "if (declared_size < AW_UPD_MIN_SIZE) {"),
    ("aw_update.c", "if (u->tail_at + 33u != u->declared) {", "if (0) {"),
    # not mutated: "if (len > u->declared - u->received)" in aw_update_feed. The image walk refuses the same
    # extra byte (its own OVERRUN), so removing the early check changes nothing a test can see.
    ("aw_update.c", "    if (u->ops.set_boot(u->ops.ctx) != 0) {", "    if (0) {"),
    ("aw_update.c", "if (*tries >= AW_BOOT_TRIES) {", "if (0) {"),
    ("aw_update.c", "    if (!running_is_new) {", "    if (0) {"),
    ("aw_portal.c", "if (m == -2 || (m != 0 && (m < 8 || m > 63)) || !printable(pass)) return AW_P_PASS;", "if (m == -2) return AW_P_PASS;"),
    ("aw_pieces.c", "        if (off > p->u.received) {", "        if (0) {"),
    ("aw_pieces.c", "        p->skip = p->u.received - off;", "        p->skip = 0;"),
    ("aw_pieces.c", "(uint32_t)(now_ms - p->last_ms) > AW_PCS_WAIT_MS", "(uint32_t)(now_ms - p->last_ms) >= AW_PCS_WAIT_MS"),
    ("aw_pieces.c", "        drop(p);\n        p->stats.dropped++;", "        p->stats.dropped++;"),
    ("aw_pieces.c", "    if (p->open && !p->reading && (uint32_t)", "    if (p->open && (uint32_t)"),
    ("aw_pieces.c", "    if (hold) {", "    if (0) {"),
    ("aw_pieces.c", "    if (len == 0 || off > total || len > total - off) {", "    if (len == 0 || off > total) {"),
    ("aw_pieces.c", "    if (len == 0 || off > total || len > total - off) {", "    if (off > total || len > total - off) {"),
    ("aw_pieces.c", "    if (len == 0 || off > total || len > total - off) {", "    if (len == 0 || len > total - off) {"),
    ("aw_pieces.c", "    if (!keep && (off != 0 || len != total)) {", "    if (0) {"),
    ("aw_pieces.c", "    if (keep && p->open && total == p->total) {", "    if (keep && p->open) {"),
    ("aw_pieces.c", "    if (keep && p->open && total == p->total) {", "    if (p->open && total == p->total) {"),
    ("aw_pieces.c", "        if (off != 0) {\n            p->stats.at++;\n            return AW_PCS_AT;\n        }\n        drop(p);", "        drop(p);"),
    ("aw_pieces.c", "        drop(p);\n        e = aw_update_begin", "        e = aw_update_begin"),
    ("aw_pieces.c", "    p->reading = 0;                     /* a body that never reached its end */", ""),
    ("aw_pieces.c", "    if (n > p->left) {", "    if (0) {"),
    ("aw_pieces.c", "    s = n < p->skip ? n : p->skip;", "    s = 0;"),
    ("aw_pieces.c", "    if (p->u.received == p->total) {", "    if (1) {"),
    ("aw_pieces.c", "    if (!p->keep) {", "    if (0) {"),
    ("aw_pieces.c", "    if (!p->open) {\n        return AW_PCS_FAILED;", "    if (0) {\n        return AW_PCS_FAILED;"),
    ("aw_pieces.c", "    p->reading = 0;\n    p->last_ms = now_ms;", "    p->reading = 0;"),
    ("aw_pieces.c", "return content_len > AW_BODY_LONG_BYTES ?", "return content_len >= AW_BODY_LONG_BYTES ?"),
    ("aw_pieces.c", "? AW_BODY_WAIT_LONG_S : AW_BODY_WAIT_SHORT_S;", "? AW_BODY_WAIT_SHORT_S : AW_BODY_WAIT_SHORT_S;"),
    ("aw_portal.c", "return diff == 0;", "return 1;"),
    ("aw_portal.c", "if ((ip[i] & mask[i]) != (peer[i] & mask[i])) return 0;", "if (0) return 0;"),
    ("aw_portal.c", "if (c == '\"' || c == '\\\\') {", "if (0) {"),
    ("aw_portal.c", "if (v < 1 || v > 65535) return AW_P_PORT;", "if (0) return AW_P_PORT;"),
    ("aw_portal.c", "if (n < 8 || n > 63 || !printable(pw)) return AW_P_ADMIN;", "if (0) return AW_P_ADMIN;"),
]

# ONLY=<file>: that file's faults only. RUN=<command>: in place of run.sh (it gets CORE in its environment).
if os.environ.get("ONLY"):
    MUTANTS = [m for m in MUTANTS if m[0] == os.environ["ONLY"]]
RUN = os.environ["RUN"].split() if os.environ.get("RUN") else ["sh", os.path.join(HERE, "run.sh")]

bad = 0
for i, (name, old, new) in enumerate(MUTANTS, 1):
    shutil.rmtree(WORK, ignore_errors=True)
    shutil.copytree(CORE, WORK)
    path = os.path.join(WORK, name)
    src = open(path).read()
    if src.count(old) != 1:
        print(f"MUTANT {i} INVALID ({src.count(old)} matches): {name}: {old!r}")
        bad += 1
        continue
    open(path, "w").write(src.replace(old, new))
    r = subprocess.run(RUN, env=dict(os.environ, CORE=WORK),
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if r.returncode == 0:
        print(f"MUTANT {i} SURVIVED: {name}: {old!r} -> {new!r}")
        bad += 1
    else:
        print(f"mutant {i} killed: {name}: {old.splitlines()[0][:70]}")
print(f"mutants: {len(MUTANTS)} tried, {bad} survived or invalid")
print("MUTATION CHECK: PASS" if MUTANTS and not bad else "MUTATION CHECK: FAIL")
sys.exit(0 if MUTANTS and not bad else 1)
