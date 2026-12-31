/* The adapter's link layer against (1) the shared vectors of docs/vectors.json, written by the Saturn
 * side from its own console code, and (2) a small console of our own for the cases the vectors do not
 * carry. No timing is modelled beyond the gaps: order and content only. */
#include "t.h"
#include "aw_crc8.h"
#include "aw_link.h"

typedef struct { const char *up, *down; int knock, fault, deaf, adapter_took, console_took; } vframe_t;
typedef struct { const char *name; int mode, adapter_version; const vframe_t *f; int n; } vec_t;
#include "vectors.h"

static aw_link_t L;
static int th, tr;
static uint32_t now;

static void start(void)
{
    th = tr = 1;
    now = 1000;
    aw_link_init(&L, 1, 1, 1);
    L.flags = AW_FLAG_HELPER; /* the reference adapter of the vectors reports its helper as connected */
}

/* quiet time: two polls, as the port loop would do many times over */
static int pause_us(uint32_t us)
{
    int ch = aw_link_poll(&L, now);
    now += us;
    return ch | aw_link_poll(&L, now);
}

/* one step; returns 1 if it was answered (TL toggled) */
static int step(int bit)
{
    uint8_t tl = L.out.tl;
    int ch;
    if (bit) tr ^= 1; else th ^= 1;
    ch = aw_link_on_inputs(&L, th, tr);
    now += 5;
    if (L.out.tl != tl) { CHECK(ch); return 1; }
    return 0;
}

static void knock(void)
{
    for (int i = 31; i >= 0; i--) CHECK_EQ(step((AW_KNOCK_WORD >> i) & 1), 0);
}

static int hexv(char c) { return c <= '9' ? c - '0' : c - 'A' + 10; }

static void run_vectors(void)
{
    int frames = 0, checked_steps = 0;

    CHECK_EQ(VEC_WIRE_VERSION, AW_WIRE_VERSION);
    for (unsigned v = 0; v < sizeof(vecs) / sizeof(vecs[0]); v++) {
        const vec_t *x = &vecs[v];
        start();
        if (x->adapter_version >= 0) L.wire_version = (uint8_t)x->adapter_version;
        else if (!strcmp(x->name, "wrong_version")) L.wire_version = 1; /* vectors without the field */
        if (!x->f[0].knock) { knock(); }                               /* vectors written before the knock */
        for (int k = 0; k < x->n; k++) {
            const vframe_t *f = &x->f[k];
            uint32_t up0 = L.stats.up_bytes, dn0 = L.stats.down_bytes;
            size_t n = strlen(f->up);
            int bad = 0;

            pause_us(3000);
            CHECK_EQ(strlen(f->down), n);
            L.test_deaf = (uint8_t)f->deaf;
            for (size_t i = 0; i < n; i++) {
                int bit = f->up[i] == '1';
                if (f->fault && f->down[i] == '.') {
                    /* the faulty reference adapter was dead for this step: keep our state where its was */
                    if (bit) tr ^= 1; else th ^= 1;
                    L.th = (uint8_t)th; L.tr = (uint8_t)tr;
                    continue;
                }
                {
                    aw_link_out_t before = L.out;
                    int ans = step(bit);
                    if (f->fault) continue;
                    checked_steps++;
                    if (f->down[i] == '.') {
                        if (ans || L.out.d != before.d) bad++;
                    } else if (!ans || L.out.d != hexv(f->down[i])) {
                        bad++;
                    }
                }
            }
            L.test_deaf = 0;
            if (bad) printf("  vector %s frame %d: %d wrong answers\n", x->name, k, bad);
            CHECK_EQ(bad, 0);
            if (!f->fault) {
                CHECK_EQ(L.stats.up_bytes - up0, (uint32_t)f->adapter_took);
                CHECK_EQ(L.stats.down_bytes - dn0, (uint32_t)f->console_took);
            }
            frames++;
        }
    }
    CHECK_EQ(frames, VEC_FRAMES);
    CHECK(frames >= 40);            /* the file must not be empty or cut short */
    CHECK(checked_steps > 2000);
    printf("  vectors: %u, frames: %d, steps checked: %d\n", (unsigned)(sizeof(vecs) / sizeof(vecs[0])), frames, checked_steps);
}

/* ---- our own console: one frame as PROTOCOL-DRAFT section 3 lays it out ---- */
static int unanswered;

static uint8_t nib_step(int bit)
{
    if (!step(bit)) unanswered++;
    return L.out.d;
}

/* Sends header+payload up, returns the down payload length (or -1 when the down frame is not usable). */
static int frame(uint8_t header, const uint8_t *pl, unsigned n, int accept, uint8_t *down_hdr, uint8_t *down, int *verdict)
{
    uint8_t ub[3 + AW_UP_MAX], db[3 + AW_DOWN_MAX + 2];
    unsigned lup = 3 + n, ldown = 3, s, i, good;
    uint8_t v0, v1;

    ub[0] = header; ub[1] = (uint8_t)n;
    if (n) memcpy(ub + 2, pl, n);
    ub[lup - 1] = aw_crc8(0, ub, lup - 1);
    memset(db, 0, sizeof(db));
    pause_us(3000);
    s = 8 * lup;
    for (i = 0; i < s || i < 8 + 2 * ldown; i++) {
        int bit = i < 8 * lup ? (ub[i >> 3] >> (7 - (i & 7))) & 1 : 0;
        uint8_t nb = nib_step(bit);
        if (i < 8) { CHECK_EQ(nb, (i & 1) ? 0x5 : 0xA); continue; }
        if (((i - 8) >> 1) < sizeof(db)) db[(i - 8) >> 1] |= (uint8_t)((i & 1) ? nb : nb << 4);
        if (i == 11) { ldown = 3 + (db[1] <= AW_DOWN_MAX ? db[1] : 0); }
    }
    good = db[1] <= AW_DOWN_MAX && aw_crc8(0, db, ldown) == 0 && db[0] != 0xFF;
    v0 = nib_step(accept && good);
    v1 = nib_step(!(accept && good));
    *verdict = (v0 == 0xA && v1 == 0x5) ? 1 : (v0 == 0x5 && v1 == 0xA) ? 0 : -1;
    if (down_hdr) *down_hdr = db[0];
    if (!good) return -1;
    if (down) memcpy(down, db + 2, db[1]);
    return db[1];
}

static void own_tests(void)
{
    uint8_t pl[AW_UP_MAX], down[AW_DOWN_MAX], hdr;
    static const uint8_t hello3[2] = {AW_WIRE_VERSION, AW_MODE_FILL64};
    static const uint8_t hello1[2] = {AW_WIRE_VERSION, AW_MODE_ECHO};
    int verdict, n;

    /* the knock word matches no periodic TH/TR pattern of period 1..31 */
    for (int per = 1; per < 32; per++) {
        int same = 1;
        for (int i = 0; i + per < 32; i++) {
            if (((AW_KNOCK_WORD >> i) & 1) != ((AW_KNOCK_WORD >> (i + per)) & 1)) same = 0;
        }
        CHECK(!same);
    }

    /* asleep: nothing is ever answered, the lines stay high (console polling, random toggling, gaps) */
    start();
    CHECK(L.out.tl == 1 && L.out.d == AW_IDLE_NIBBLE);
    for (int i = 0; i < 20000; i++) {
        int ans = step(i < 10000 ? (i % 7) < 3 : (int)(t_rand() & 1));
        if (i % 50 == 0) pause_us(16000);
        CHECK(!ans && L.out.tl == 1 && L.out.d == AW_IDLE_NIBBLE);
    }
    CHECK_EQ(L.awake, 0);
    CHECK_EQ(L.stats.steps, 0);
    CHECK_EQ(L.stats.quiet_edges, 20000);

    /* a knock cut by a 5 ms pause, or by a write that moves both lines, does not wake it */
    start();
    for (int i = 31; i >= 16; i--) step((AW_KNOCK_WORD >> i) & 1);
    pause_us(AW_KNOCK_GAP_US + 1);
    for (int i = 15; i >= 0; i--) step((AW_KNOCK_WORD >> i) & 1);
    CHECK_EQ(L.awake, 0);
    start();
    for (int i = 31; i >= 16; i--) step((AW_KNOCK_WORD >> i) & 1);
    th ^= 1; tr ^= 1;
    CHECK_EQ(aw_link_on_inputs(&L, th, tr), 0);
    for (int i = 15; i >= 0; i--) step((AW_KNOCK_WORD >> i) & 1);
    CHECK_EQ(L.awake, 0);
    /* a pause inside the knock shorter than that is fine (the console holds each level 100 us or more) */
    start();
    for (int i = 31; i >= 0; i--) { step((AW_KNOCK_WORD >> i) & 1); pause_us(120); }
    CHECK_EQ(L.awake, 1);
    CHECK_EQ(L.stats.knocks, 1);
    CHECK(L.out.tl == 1 && L.out.d == AW_IDLE_NIBBLE);         /* the knock itself is not answered */

    /* steps right after the knock, before any 2 ms gap, belong to the knock's own frame: no answer */
    for (int i = 0; i < 10; i++) CHECK_EQ(step(i & 1), 0);

    /* hello, mode 3: every accepted payload of n bytes comes back as exactly 64 bytes */
    unanswered = 0;
    n = frame(AW_UP_HELLO, hello3, 2, 1, &hdr, down, &verdict);
    CHECK_EQ(n, 2);
    CHECK_EQ(hdr, AW_DOWN_HELLO | AW_FLAG_HELPER);
    CHECK_EQ(down[0], AW_WIRE_VERSION);
    CHECK_EQ(verdict, 1);
    CHECK_EQ(L.linked, 1);
    CHECK_EQ(L.mode, AW_MODE_FILL64);
    {
        static const unsigned sizes[] = {24, 1, 5, 64, 63, 32};
        for (unsigned k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
            unsigned m = sizes[k];
            for (unsigned i = 0; i < m; i++) pl[i] = (uint8_t)t_rand();
            n = frame((uint8_t)(AW_UP_DATA | ((k & 3) << 2)), pl, m, 1, &hdr, down, &verdict);
            CHECK_EQ(verdict, 1);
            CHECK_EQ(n, 0);                                    /* its answer rides the next frame */
            n = frame((uint8_t)(AW_UP_DATA | (((k + 1) & 3) << 2)), NULL, 0, 1, &hdr, down, &verdict);
            CHECK_EQ(n, 64);
            CHECK_EQ(hdr, AW_DOWN_DATA | ((k & 3) << 2) | AW_FLAG_HELPER);
            for (unsigned i = 0; i < 64; i++) CHECK_EQ(down[i], (uint8_t)(pl[i % m] ^ (((i / m) * 0x55u) & 0xFFu)));
        }
        CHECK_EQ(L.stats.up_ok, 6);
        CHECK_EQ(L.stats.up_bytes, 24 + 1 + 5 + 64 + 63 + 32);
        CHECK_EQ(L.stats.down_ok, 6);
        CHECK_EQ(L.stats.down_bytes, 6 * 64);
    }
    /* the gate's shape: 24 up and 64 down in the SAME frame, frame after frame */
    {
        uint8_t prev[24];
        memset(prev, 0, sizeof(prev));
        CHECK_EQ(frame(AW_UP_HELLO, hello3, 2, 1, &hdr, down, &verdict), 2);
        for (unsigned k = 0; k < 50; k++) {
            for (unsigned i = 0; i < 24; i++) pl[i] = (uint8_t)t_rand();
            n = frame((uint8_t)(AW_UP_DATA | ((k & 3) << 2)), pl, 24, 1, &hdr, down, &verdict);
            CHECK_EQ(verdict, 1);
            CHECK_EQ(n, k ? 64 : 0);
            if (k) for (unsigned i = 0; i < 64; i++) CHECK_EQ(down[i], (uint8_t)(prev[i % 24] ^ (((i / 24) * 0x55u) & 0xFFu)));
            memcpy(prev, pl, 24);
        }
        CHECK_EQ(L.stats.fifo_drop, 0);
    }
    CHECK_EQ(unanswered, 0);                                   /* awake: every step was answered */

    /* no helper connection (this firmware's state until the pipe exists): bit 0 of both headers is clear */
    L.flags = 0;
    CHECK_EQ(frame(AW_UP_HELLO, hello3, 2, 1, &hdr, down, &verdict), 2);
    CHECK_EQ(hdr, AW_DOWN_HELLO);
    CHECK_EQ(verdict, 1);
    pl[0] = 0x5A;
    CHECK_EQ(frame(AW_UP_DATA, pl, 1, 1, &hdr, down, &verdict), 0);
    CHECK_EQ(hdr, AW_DOWN_DATA);
    CHECK_EQ(frame(AW_UP_DATA | (1 << 2), NULL, 0, 1, &hdr, down, &verdict), 64);
    CHECK_EQ(hdr, AW_DOWN_DATA);
    for (unsigned i = 0; i < 64; i++) CHECK_EQ(down[i], (uint8_t)(0x5A ^ ((i * 0x55u) & 0xFFu)));
    L.flags = AW_FLAG_HELPER;

    /* delivery rules: a copy (same number again) is accepted but not delivered twice */
    CHECK_EQ(frame(AW_UP_HELLO, hello1, 2, 1, &hdr, down, &verdict), 2);
    pl[0] = 0x11; pl[1] = 0x22;
    frame(AW_UP_DATA | (0 << 2), pl, 2, 1, &hdr, down, &verdict);
    CHECK_EQ(frame(AW_UP_DATA | (0 << 2), pl, 2, 0, &hdr, down, &verdict), 2);  /* the echo rides this frame; the console refuses it */
    CHECK_EQ(verdict, 1);
    CHECK_EQ(L.stats.up_dup, 1);
    CHECK_EQ(L.stats.up_ok, 58);                               /* 6 + 50 + 1 before, and one of these two */
    /* a payload the console refuses comes again, unchanged, under the same number */
    {
        uint8_t a[AW_DOWN_MAX], h1, h2;
        CHECK_EQ(frame(AW_UP_DATA | (1 << 2), NULL, 0, 0, &h1, a, &verdict), 2);
        CHECK_EQ(frame(AW_UP_DATA | (1 << 2), NULL, 0, 1, &h2, down, &verdict), 2);
        CHECK_EQ(h1, h2);
        CHECK(a[0] == 0x11 && a[1] == 0x22 && down[0] == 0x11 && down[1] == 0x22);
        CHECK_EQ(L.stats.down_resent, 2);
        CHECK_EQ(L.stats.down_ok, 57);                         /* 6 + 49 + 1 before, and this one */
        CHECK_EQ(frame(AW_UP_DATA | (1 << 2), NULL, 0, 1, &h2, down, &verdict), 0);   /* and only once more */
        CHECK(h1 != h2);
    }
    /* a damaged up frame is refused and delivers nothing */
    {
        uint32_t ok = L.stats.up_ok;
        L.test_deaf = 1;
        frame(AW_UP_DATA | (1 << 2), pl, 2, 1, &hdr, down, &verdict);
        CHECK_EQ(verdict, 0);
        CHECK_EQ(L.stats.up_ok, ok);
        CHECK_EQ(L.stats.up_refused, 1);
        /* an unknown header: refused at the place a 3-byte frame ends (the adapter cannot trust its length) */
        frame(0x70, pl, 2, 1, &hdr, down, &verdict);
        CHECK_EQ(L.stats.up_refused, 2);
        CHECK_EQ(L.stats.up_ok, ok);
    }
    /* a console that never accepts: the down queue fills, bytes are dropped and counted, nothing breaks */
    CHECK_EQ(frame(AW_UP_HELLO, hello3, 2, 1, &hdr, down, &verdict), 2);
    for (unsigned k = 0; k < 40; k++) frame((uint8_t)(AW_UP_DATA | ((k & 3) << 2)), pl, 2, 0, &hdr, down, &verdict);
    CHECK(L.stats.fifo_drop > 0);
    CHECK(L.fifo_head - L.fifo_tail <= AW_FIFO);

    /* pipe mode: the console's bytes come out for the network side in order, the network's bytes go down */
    {
        static const uint8_t hello0[2] = {AW_WIRE_VERSION, AW_MODE_PIPE};
        uint8_t got[2048], want[2048], big[1500];
        size_t ng = 0, nw = 0, sent = 0, back = 0;
        unsigned seq = 0;

        start(); knock();
        L.flags = 0;
        CHECK_EQ(aw_link_pipe_give(&L, pl, 10), 10);                 /* stale bytes from before the session */
        CHECK_EQ(frame(AW_UP_HELLO, hello0, 2, 1, &hdr, down, &verdict), 2);
        CHECK_EQ(L.mode, AW_MODE_PIPE);
        CHECK_EQ(aw_link_pipe_room(&L), AW_PIPE);                    /* ... are dropped by the hello */
        for (unsigned i = 0; i < sizeof(big); i++) big[i] = (uint8_t)t_rand();
        for (unsigned k = 0; k < 120; k++) {
            unsigned m = 1 + t_rand() % 24;
            for (unsigned i = 0; i < m; i++) pl[i] = (uint8_t)t_rand();
            if (k % 3 == 0) sent += aw_link_pipe_give(&L, big + sent, 37 < sizeof(big) - sent ? 37 : sizeof(big) - sent);
            n = frame((uint8_t)(AW_UP_DATA | ((seq & 3) << 2)), pl, m, 1, &hdr, down, &verdict);
            CHECK_EQ(verdict, 1);
            seq++;
            memcpy(want + nw, pl, m); nw += m;
            CHECK(n >= 0);
            for (int i = 0; i < n; i++) CHECK_EQ(down[i], big[back + (size_t)i]);
            back += (size_t)n;
            if (k % 4 == 0) ng += aw_link_pipe_take(&L, got + ng, 50);
        }
        ng += aw_link_pipe_take(&L, got + ng, sizeof(got) - ng);
        CHECK_EQ(ng, nw);
        CHECK(memcmp(got, want, nw) == 0);
        CHECK(back > 1000 && back <= sent);
        CHECK_EQ(L.stats.pipe_full, 0);
        /* the network side stops taking: frames are refused when the ring is full, nothing is lost or doubled */
        nw = 0;
        for (unsigned k = 0; k < 60; k++) {
            for (unsigned i = 0; i < 64; i++) pl[i] = (uint8_t)(k + i);
            frame((uint8_t)(AW_UP_DATA | ((seq & 3) << 2)), pl, 64, 1, &hdr, down, &verdict);
            if (verdict == 1) { seq++; nw += 64; } else { CHECK_EQ(verdict, 0); }
        }
        CHECK_EQ(nw, AW_PIPE);                                       /* 16 frames of 64 fitted, 44 were refused */
        CHECK_EQ(L.stats.pipe_full, 44);
        CHECK_EQ(aw_link_pipe_take(&L, got, sizeof(got)), AW_PIPE);
        for (unsigned i = 0; i < AW_PIPE; i++) CHECK_EQ(got[i], (uint8_t)(i / 64 + i % 64));
        frame((uint8_t)(AW_UP_DATA | ((seq & 3) << 2)), pl, 64, 1, &hdr, down, &verdict);
        CHECK_EQ(verdict, 1);                                        /* room again: accepted */
        /* more than fits going down is not taken */
        {
            size_t room = aw_link_pipe_room(&L);
            CHECK(room < sizeof(big));
            CHECK_EQ(aw_link_pipe_give(&L, big, sizeof(big)), room);
            CHECK_EQ(aw_link_pipe_room(&L), 0);
        }
    }

    /* a data frame without a hello first (the adapter woke up, the console thinks it has a link):
     * preamble, then nothing usable, so the console falls back to a hello */
    start(); knock();
    CHECK_EQ(frame(AW_UP_DATA, pl, 2, 1, &hdr, down, &verdict), -1);
    CHECK_EQ(L.stats.up_ok, 0);

    /* 500 ms without a step: asleep again, lines high, and only a new knock wakes it */
    CHECK_EQ(frame(AW_UP_HELLO, hello1, 2, 1, &hdr, down, &verdict), 2);
    CHECK_EQ(pause_us(AW_SLEEP_US - 10000), 0);
    CHECK_EQ(L.awake, 1);
    CHECK_EQ(pause_us(20000), 1);
    CHECK(L.awake == 0 && L.linked == 0 && L.out.tl == 1 && L.out.d == AW_IDLE_NIBBLE);
    pause_us(3000);
    for (int i = 0; i < 64; i++) CHECK_EQ(step(i & 1), 0);
    pause_us(20000); knock();
    CHECK_EQ(frame(AW_UP_HELLO, hello1, 2, 1, &hdr, down, &verdict), 2);
    /* the tick counter wrapping does not put a live link to sleep */
    now = 0xFFFFFF00u;
    CHECK_EQ(frame(AW_UP_HELLO, hello1, 2, 1, &hdr, down, &verdict), 2);
    CHECK_EQ(pause_us(0x200), 0);
    CHECK_EQ(L.awake, 1);
}

int main(void)
{
    run_vectors();
    own_tests();
    T_DONE("test_link");
}
