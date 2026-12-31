/* SPDX-License-Identifier: GPL-3.0-only */
/* Aether WiFi Adapter, Part 2: the lobby's matchmaker client (p2_mm.h says what). Each function names the helper's
 * lines it follows (sbhelper.py at d1e8b425a, h:N). */
#include <string.h>
#include "p2_mm.h"

#define SEC 1000000u
enum { HEAL = 1, ALONE = 2 };

static const uint32_t HEAL_US[2]   = { 6 * SEC, 12 * SEC };      /* HEAL_S */
static const uint32_t ALONE_US[2]  = { 4 * SEC, 10 * SEC };      /* ALONE_S */
static const uint32_t MERGE_US[2]  = { 30 * SEC, 45 * SEC };     /* MERGE_S */
static const uint32_t REWAIT_US[2] = { 300 * SEC, 420 * SEC };   /* REWAIT_S */

/* random.uniform(lo, hi) * 2 ** step, in microseconds (rounded down once, after the doubling) */
static uint64_t uniform(p2_mm_t *m, const uint32_t r[2], unsigned step)
{
    return ((uint64_t)r[0] << step) + ((((uint64_t)(r[1] - r[0]) << step) * m->cb.rand32(m->cb.ctx)) >> 32);
}
static int addr_eq(const p2_mm_addr_t *a, const p2_mm_addr_t *b) { return !memcmp(a->ip, b->ip, 4) && a->port == b->port; }
static void plan1(p2_mm_t *m, int op) { m->n_plan = 1; m->plan[0] = (uint8_t)op; }

void p2_mm_init(p2_mm_t *m, const p2_mm_cb_t *cb, const char *room)
{
    memset(m, 0, sizeof *m);
    m->cb = *cb;
    strncpy(m->room, room, sizeof m->room - 1);
}

static void start_look(p2_mm_t *m, uint64_t now, int kind, int status)   /* _start_look, h:3487 */
{
    m->phase = P2_MM_PH_LOOK; m->look_kind = (uint8_t)kind; m->has_look_cand = 0;
    m->look_tries = m->look_nobody = 0;
    m->look_out = m->look_own = 0;
    m->look_next = now;
    if (m->entry && status) plan1(m, P2_MM_STATUS);
}

static void end_look(p2_mm_t *m, uint64_t now, int nobody, int linked)   /* _end_look, h:3710 */
{
    if (m->phase != P2_MM_PH_LOOK) return;
    m->need_heal = (nobody && m->look_kind == P2_MM_LOOK_JOIN) ? HEAL : 0;
    if (nobody && m->look_kind == P2_MM_LOOK_HEAL && m->look_own && m->alone_n < P2_MM_ALONE_TRIES && !linked) {
        m->alone_n++;
        m->need_heal = ALONE;
    } else if (m->look_kind == P2_MM_LOOK_HEAL) {
        if (m->look_out) m->merge_step = 0;                    /* it reached another clique: the ladder starts over */
        if (m->merge_step < P2_MM_MERGE_STEPS) {
            m->merge_at = now + uniform(m, MERGE_US, m->merge_step);
            m->has_merge_at = 1;
            m->merge_step++;
        }
    }
    m->phase = P2_MM_PH_LISTEN; m->look_kind = P2_MM_LOOK_NONE; m->has_look_cand = 0;
}

void p2_mm_join(p2_mm_t *m, uint64_t now)                           /* join_lobby, h:3479 */
{
    m->has_heal_at = 0; m->need_heal = 0;
    m->has_merge_at = 0; m->merge_step = 0; m->alone_n = 0;
    start_look(m, now, P2_MM_LOOK_JOIN, 1);
}

void p2_mm_leave(p2_mm_t *m)                                        /* leave_lobby, h:3498 */
{
    m->phase = P2_MM_PH_NONE; m->has_look_cand = 0; m->has_heal_at = 0;
    m->has_merge_at = 0; m->merge_step = 0;
}

void p2_mm_relook(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in)   /* relook, h:3517 */
{
    if (!in->in_lobby || m->phase == P2_MM_PH_LOOK || m->n_plan) return;
    start_look(m, now, P2_MM_LOOK_REFRESH, 1);
}

static void issue(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in, int op)   /* _mm_issue, h:3593 */
{
    p2_mm_req_t q;
    memset(&q, 0, sizeof q);
    q.op = (uint8_t)op;
    if (op == P2_MM_MATCH || op == P2_MM_WAIT) {
        if (!in->has_ext) return;
        q.a = in->ext;
    } else if (op == P2_MM_STATUS || op == P2_MM_TIMEOUT) {
        if (op == P2_MM_TIMEOUT && m->has_entry_ip) memcpy(q.a.ip, m->entry_ip, 4);
        else if (in->has_ext) memcpy(q.a.ip, in->ext.ip, 4);
        else return;
    }
    if (op == P2_MM_WAIT) { memcpy(m->entry_ip, in->ext.ip, 4); m->has_entry_ip = 1; }
    if (op == P2_MM_STATUS) { m->next_status = now + P2_MM_POLL_US; m->has_next_status = 1; }
    m->issued = now; m->has_issued = 1;
    m->busy++;
    m->n_issued++;
    m->req = q; m->has_req = 1;
}

int p2_mm_ask_stun(p2_mm_t *m, uint64_t now)                        /* h:3394 */
{
    p2_mm_in_t none;
    if (m->busy) return 0;
    memset(&none, 0, sizeof none);
    issue(m, now, &none, P2_MM_STUN);
    return 1;
}

int p2_mm_take(p2_mm_t *m, p2_mm_req_t *out)
{
    if (!m->has_req) return 0;
    *out = m->req;
    m->has_req = 0;
    return 1;
}

void p2_mm_tick(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in)     /* _lobby_tick from h:3776 */
{
    int want;
    if (m->busy) return;
    if (m->entry && !(in->in_lobby && in->present && !in->house_blocked)) {
        m->n_plan = 0;
        issue(m, now, in, P2_MM_TIMEOUT);       /* never stay waiting while away: a stock wait may follow */
        return;
    }
    if (m->has_retry_at) {
        if (now < m->retry_at) return;
        m->has_retry_at = 0;
    }
    if (m->has_issued && now - m->issued < P2_MM_GAP_US && !(m->n_plan == 1 && m->plan[0] == P2_MM_TIMEOUT)) return;
    if (m->n_plan) {
        if (m->plan[0] != P2_MM_STATUS || !m->has_next_status || now >= m->next_status) {
            int op = m->plan[0];
            m->n_plan--;
            memmove(m->plan, m->plan + 1, m->n_plan);
            issue(m, now, in, op);
        }
        return;
    }
    want = in->in_lobby && m->phase == P2_MM_PH_LISTEN && in->present && !in->full && in->has_ext && in->house_ok &&
           in->door;                                            /* _want_entry, h:3589 */
    if (m->entry && !want && m->phase != P2_MM_PH_LOOK) {
        if (!in->house_ok) m->entry = 0;        /* a household member holds it now; its wait replaced ours */
        else if (in->door) issue(m, now, in, P2_MM_TIMEOUT);
        else { m->n_plan = 2; m->plan[0] = P2_MM_STATUS; m->plan[1] = P2_MM_TIMEOUT; }
        return;
    }
    if (!in->in_lobby) return;
    if (in->stun_host && (!in->has_ext || (m->has_stun_next && now >= m->stun_next && !m->entry))) {
        issue(m, now, in, P2_MM_STUN);
        return;
    }
    if (!in->has_ext) return;
    if (m->phase == P2_MM_PH_LOOK) {
        int tries = P2_MM_LOOK_TRIES;
        if (m->has_look_cand || now < m->look_next) return;
        if (m->look_kind == P2_MM_LOOK_HEAL) {  /* past every member of our own clique popped first */
            if (in->linked + 1 > tries) tries = in->linked + 1;
            if (tries > P2_MAX_PEERS + 1) tries = P2_MAX_PEERS + 1;
        }
        if (m->look_tries >= tries || in->full) {
            end_look(m, now, 0, in->linked);
        } else {
            m->look_tries++;
            issue(m, now, in, P2_MM_MATCH);
            return;
        }
    }
    if (want && !m->entry) {
        issue(m, now, in, P2_MM_WAIT);
        return;
    }
    if (!m->entry) {
        /* not the door: a member that found nobody still heals (match only), as the door would */
        if (in->door || m->phase != P2_MM_PH_LISTEN || !in->present || in->full) return;
        if (m->need_heal) {
            m->heal_at = now + uniform(m, m->need_heal == ALONE ? ALONE_US : HEAL_US, 0);
            m->has_heal_at = 1; m->need_heal = 0;
        }
    }
    if (m->has_heal_at && now >= m->heal_at) {
        m->has_heal_at = 0;
        start_look(m, now, P2_MM_LOOK_HEAL, !m->alone_n);
    } else if (m->has_merge_at && now >= m->merge_at) {
        m->has_merge_at = 0;
        start_look(m, now, P2_MM_LOOK_HEAL, 1);
    } else if (!m->entry) {
        return;
    } else if (!m->has_next_rewait || now >= m->next_rewait) {
        if (in->stun_host) { m->stun_next = now; m->has_stun_next = 1; }
        start_look(m, now, P2_MM_LOOK_REFRESH, 1);
    } else if (!m->has_next_status || now >= m->next_status) {
        issue(m, now, in, P2_MM_STATUS);
    }
}

void p2_mm_done(p2_mm_t *m, uint64_t now, const p2_mm_in_t *in, int op, const p2_mm_res_t *r)   /* _on_mm, h:3639 */
{
    if (m->busy) m->busy--;
    if (!r->ok || (op == P2_MM_STUN && !r->has_addr)) {
        m->error = 1;
        m->retry_at = now + P2_MM_RETRY_US; m->has_retry_at = 1;
        m->n_plan = 0;
        if (op == P2_MM_WAIT) {                 /* it may have landed: the next look tells */
            m->entry = 1; m->entry_lost = 0;
            m->next_rewait = now; m->has_next_rewait = 1;
        }
        return;
    }
    m->error = 0;
    if (op == P2_MM_STUN) {
        if (in->has_ext && !addr_eq(&r->addr, &in->ext) && m->entry) {  /* the mapping moved */
            m->n_plan = 2; m->plan[0] = P2_MM_TIMEOUT; m->plan[1] = P2_MM_WAIT;
        }
        m->cb.ext(m->cb.ctx, &r->addr);
        m->stun_next = now + REWAIT_US[0]; m->has_stun_next = 1;
    } else if (op == P2_MM_WAIT) {
        m->entry = r->yes != 0; m->entry_lost = 0;
        if (r->yes) {
            m->next_status = now + P2_MM_POLL_US; m->has_next_status = 1;
            m->next_rewait = now + uniform(m, REWAIT_US, 0); m->has_next_rewait = 1;
            if (m->need_heal) {
                m->heal_at = now + uniform(m, m->need_heal == ALONE ? ALONE_US : HEAL_US, 0);
                m->has_heal_at = 1; m->need_heal = 0;
            }
        } else {
            m->retry_at = now + P2_MM_RETRY_US; m->has_retry_at = 1;   /* "refused" when it cannot connect */
        }
    } else if (op == P2_MM_TIMEOUT) {
        m->entry = m->entry_lost = 0;
    } else if (op == P2_MM_STATUS) {
        if (r->has_addr && !(in->has_ext && addr_eq(&r->addr, &in->ext)))   /* not our own entry, taken by our look */
            m->cb.cand(m->cb.ctx, &r->addr);
        if (m->entry_lost) {                    /* _want_entry says who waits again: not the plan, no timeout */
            m->entry = m->entry_lost = 0;
            m->n_plan = 0;
        } else if (r->has_addr) {
            int queued = 0;
            for (int k = 0; k < m->n_plan; k++) queued |= m->plan[k] == P2_MM_WAIT || m->plan[k] == P2_MM_TIMEOUT;
            if (!queued && m->n_plan < (int)sizeof m->plan)     /* popped from the queue: back to its end at once */
                m->plan[m->n_plan++] = P2_MM_WAIT;
        }
    } else if (op == P2_MM_MATCH) {
        if (m->phase != P2_MM_PH_LOOK) return;
        if (r->has_addr && in->has_ext && !memcmp(r->addr.ip, in->ext.ip, 4))
            m->entry = 0;                       /* an address has one entry: this was it, ours or a household member's */
        if (!r->has_addr) {
            m->look_nobody++;
            if (m->look_kind == P2_MM_LOOK_JOIN && m->look_nobody < 2) {
                m->look_next = now + P2_MM_LOOK_RETRY_US;
            } else {
                end_look(m, now, 1, in->linked);
                if (m->entry) { m->entry_lost = 1; plan1(m, P2_MM_STATUS); }   /* match hands out our own entry too */
            }
        } else if (in->has_ext && addr_eq(&r->addr, &in->ext)) {
            m->look_own = 1;                    /* our own entry, popped: past it is the next waiter */
            m->look_next = now;
        } else if (m->cb.cand(m->cb.ctx, &r->addr)) {
            m->look_cand = r->addr; m->has_look_cand = 1;
        } else if (m->look_kind == P2_MM_LOOK_JOIN) {
            end_look(m, now, 0, in->linked);    /* a helper we already have: we are in its lobby */
        } else {
            m->look_next = now;                 /* a member we already have, popped: try the next one */
        }
    }
}

void p2_mm_linked(p2_mm_t *m, uint64_t now)                         /* _lobby_linked, h:3739 */
{
    m->alone_n = 0;
    if (m->phase == P2_MM_PH_LOOK && m->has_look_cand) {
        m->look_out = 1;
        end_look(m, now, 0, 1);
    }
}

void p2_mm_introduced(p2_mm_t *m, uint64_t now, const p2_mm_addr_t *addr)   /* h:2814 */
{
    if (m->phase == P2_MM_PH_LOOK && m->has_look_cand && addr_eq(&m->look_cand, addr)) {
        m->has_look_cand = 0;                   /* a member after all: the look goes on past it */
        m->look_next = now;
    }
}

void p2_mm_cand_dead(p2_mm_t *m, const p2_mm_addr_t *addr)          /* h:3257 */
{
    if (m->has_look_cand && addr_eq(&m->look_cand, addr)) m->has_look_cand = 0;   /* a dead helper's entry: look again */
}

void p2_mm_door(p2_mm_t *m, int door, int in_lobby)                 /* _update_door's end, h:3585 */
{
    if (door && in_lobby && !m->entry) m->need_heal = HEAL;     /* a lobby that lost its door may have split */
}

int p2_mm_shutdown(p2_mm_t *m, p2_mm_req_t *out)                    /* Links.close, h:2149 */
{
    if (!m->entry || !m->has_entry_ip) return 0;
    memset(out, 0, sizeof *out);
    out->op = P2_MM_TIMEOUT;
    memcpy(out->a.ip, m->entry_ip, 4);
    m->entry = 0;
    return 1;
}

/* ---- the text of a request and of its answer ---- */

static char *put(char *p, const char *s) { size_t n = strlen(s); memcpy(p, s, n); return p + n; }
static char *put_num(char *p, unsigned v, int width)
{
    char t[8];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n < width) t[n++] = '0';
    while (n) *p++ = t[--n];
    return p;
}

size_t p2_mm_query(const p2_mm_t *m, const p2_mm_req_t *q, char *out, size_t cap)
{
    static const char *const ACT[] = { NULL, "wait", "status", "match", "timeout" };
    char *p = out;
    if (q->op < P2_MM_WAIT || q->op > P2_MM_TIMEOUT || cap < P2_MM_QUERY_MAX) return 0;
    p = put(p, "action="); p = put(p, ACT[q->op]);
    p = put(p, "&gameID="); p = put(p, m->room);
    p = put(p, "&client_ip=");
    for (int k = 0; k < 4; k++) p = put_num(p, q->a.ip[k], 3);      /* ip12, h:921 */
    if (q->op == P2_MM_WAIT || q->op == P2_MM_MATCH) { p = put(p, "&port="); p = put_num(p, q->a.port, 1); }
    p = put(p, "&key=" P2_MM_KEY);
    *p = 0;
    return (size_t)(p - out);
}

static const char *ws(const char *p, const char *e) { while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++; return p; }

/* the value after "key": NULL when the key is not there */
static const char *value_of(const char *p, const char *e, const char *key)
{
    size_t n = strlen(key);
    for (; p + n + 2 <= e; p++) {
        if (*p == '"' && !memcmp(p + 1, key, n) && p[n + 1] == '"') {
            const char *v = ws(p + n + 2, e);
            if (v < e && *v == ':') return ws(v + 1, e);
        }
    }
    return NULL;
}
static int str_is(const char *v, const char *e, const char *s)
{
    size_t n = strlen(s);
    return v != NULL && v + n + 2 <= e && *v == '"' && !memcmp(v + 1, s, n) && v[n + 1] == '"';
}

int p2_mm_parse(int op, const char *body, size_t n, p2_mm_res_t *r)
{
    const char *e = body + n, *p, *v;
    const char *want = op == P2_MM_STATUS ? "matched" : "found opponent";
    unsigned long port = 0;
    int digits = 0, quoted;
    unsigned oct[4] = { 0, 0, 0, 0 };
    memset(r, 0, sizeof *r);
    r->ok = 1;
    if (n == 0) return 1;                       /* no body reads as {} (h:1012) */
    p = ws(body, e);
    if (p == e || *p != '{') return 0;
    v = value_of(p, e, "status");
    if (op == P2_MM_WAIT) { r->yes = (uint8_t)str_is(v, e, "waiting for a match"); return 1; }
    if (op != P2_MM_STATUS && op != P2_MM_MATCH) return 1;
    if (!str_is(v, e, want)) return 1;
    v = value_of(p, e, "opponent ip_address");  /* ["198051100009", 20012] */
    if (v == NULL || v == e || *v != '[') return 0;
    v = ws(v + 1, e);
    if (v == e || *v != '"') return 0;
    for (v++; v < e && *v >= '0' && *v <= '9'; v++, digits++)      /* ip_from12 (h:926): threes, the last may be short */
        if (digits < 12) oct[digits / 3] = oct[digits / 3] * 10 + (unsigned)(*v - '0');
    if (v == e || *v != '"' || digits < 10 || oct[0] > 255 || oct[1] > 255 || oct[2] > 255 || oct[3] > 255) return 0;
    v = ws(v + 1, e);
    if (v == e || *v != ',') return 0;
    v = ws(v + 1, e);
    quoted = v < e && *v == '"';
    if (quoted) v++;
    for (digits = 0; v < e && *v >= '0' && *v <= '9' && digits < 9; v++, digits++) port = port * 10 + (unsigned long)(*v - '0');
    if (digits == 0 || v == e || (quoted ? *v != '"' : (*v >= '0' && *v <= '9'))) return 1;   /* _mm_opp: no opponent */
    if (port == 0 || port > 65535) return 1;
    for (int k = 0; k < 4; k++) r->addr.ip[k] = (uint8_t)oct[k];
    r->addr.port = (uint16_t)port;
    r->has_addr = 1;
    return 1;
}
