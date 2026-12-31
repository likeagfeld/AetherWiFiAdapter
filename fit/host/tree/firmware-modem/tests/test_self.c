/* SPDX-License-Identifier: GPL-3.0-only
 * The adapter's own update (aw_self.c), played on a PC: a server, two flash slots, the store and the boot loader's
 * rule for a new version, with everything that can go wrong on the way, a power cut at every step included. What is
 * held at every end: the slot that runs is never written, the boot slot never changes to anything but the whole
 * signed image, and after a power cut the adapter runs one of the two versions, whole. */
#include <setjmp.h>
#include "at.h"
#include "aw_offer.h"

#define LIST "https://example.org/a/channel.txt"
#define IMAGE "https://example.org/a/new.bin"
#define CAP 16384
enum { OK_ = 0, NEW_, PENDING_, ABORTED_ };         /* the boot loader's word on a slot */

/* ---- the world */
static uint8_t slot[2][CAP], good[2][CAP];          /* flash; what each version's image is */
static size_t glen[2];
static int mark[2], bootslot, runs;                 /* marks, what starts next, what runs (a slot) */
static int holds[2];                                /* which version (0 old, 1 new) a slot was last given, whole; -1 none */
static ae_upd_state_t kept;                         /* the store */
static uint32_t ms;
static int steps, cut_at;                           /* a power cut at that step (0: none) */
static jmp_buf power;
/* the server and its faults */
static char list[2048];
static uint8_t served[CAP + 64];
static size_t slen;
static char headers[8192];
static const char *head_fmt;                        /* NULL: the usual answer */
static int connected, conns, closes, pos, cut_body, silent_at, trust, nonet, slow, extra, chunk, on_image;
static char asked[1024];
static size_t hlen, blen;
static const uint8_t *body;
static int release;                 /* the versions are named as a release's */
static int stop_at, stops, stopped, room_no, save_no, begin_no, write_no, end_no, boot_no;
static size_t wrote, declared;
static int begun, aborts, boots, bad_boot, wrote_running;
static int image_404, stop_step, read_since, late, drag;       /* the Saturn speaks at that step, whoever looks; a read after it; what was done too late; ms more per read */

static int total, cut_total;        /* the same over several looks and what lies between them */
static void step(void) { total++; if (cut_total && total == cut_total) longjmp(power, 1); if (++steps == cut_at) longjmp(power, 1); if (steps == stop_step) stopped = 1; }
static int s_stop(void *c) { (void)c; if (++stops == stop_at) stopped = 1; return stopped; }
static uint32_t s_now(void *c) { (void)c; return ms; }
static int s_room(void *c) { (void)c; return !room_no || !on_image ? room_no != 1 : room_no != 2; }
static int s_connect(void *c, const char *host)
{
    CHECK(!stopped || stop_step);       /* no connection is begun, or gone on with, once it was told to stop */
    (void)c;
    step();
    CHECK_STR(host, "example.org");
    if (nonet) { ms += 250; return nonet == 1 ? 0 : -1; }
    if (trust) return -2;
    if (slow && slow-- > 0) { ms += 250; return 0; }
    CHECK(!connected);
    connected = 1; conns++;
    return 1;
}
static int s_send(void *c, const char *d, size_t n)
{
    const char *f = head_fmt ? head_fmt : "HTTP/1.1 200 OK\r\nServer: x\r\nContent-Length: %u\r\nContent-Type: text/plain\r\n\r\n";
    (void)c;
    step();
    memcpy(asked, d, n); asked[n] = 0;
    on_image = strstr(asked, "GET /a/new.bin HTTP/1.1\r\n") != NULL;
    CHECK(on_image || strstr(asked, "GET /a/channel.txt HTTP/1.1\r\n") == asked);
    CHECK(strstr(asked, "\r\nHost: example.org\r\n") != NULL);
    CHECK(!strcmp(asked + n - 4, "\r\n\r\n"));
    body = on_image ? served : (const uint8_t *)list;
    blen = on_image ? slen : strlen(list);
    if (on_image && image_404) f = "HTTP/1.1 404 Not Found\r\nContent-Length: %u\r\n\r\n";
    hlen = (size_t)snprintf(headers, sizeof headers, f, (unsigned)blen);
    pos = 0;
    return 1;
}
static int s_read(void *c, uint8_t *d, size_t cap)
{
    size_t all = hlen + blen + (size_t)extra, n = chunk ? (size_t)chunk : cap;
    (void)c;
    step();
    CHECK(connected);
    ms += 20 + (uint32_t)drag;
    if (stopped) read_since = 1;
    if (on_image && silent_at && (size_t)pos >= hlen + (size_t)silent_at) { ms += 230; return 0; }
    if (on_image && cut_body && (size_t)pos >= hlen + (size_t)cut_body) return -1;
    if (n > cap) n = cap;
    if (n > all - (size_t)pos) n = all - (size_t)pos;
    if (on_image && cut_body && (size_t)pos + n > hlen + (size_t)cut_body) n = hlen + (size_t)cut_body - (size_t)pos;
    if (on_image && silent_at && (size_t)pos + n > hlen + (size_t)silent_at) n = hlen + (size_t)silent_at - (size_t)pos;
    if (!n) return -1;
    for (size_t i = 0; i < n; i++) { size_t at = (size_t)pos + i; d[i] = at < hlen ? (uint8_t)headers[at] : at - hlen < blen ? body[at - hlen] : 'x'; }
    pos += (int)n;
    return (int)n;
}
static void s_close(void *c) { (void)c; step(); connected = 0; closes++; }

/* a stand-in for the signature: the file's SHA-256 with a secret in front (the chip's is ECDSA; the rule is the same) */
static void seal(const uint8_t *t, size_t n, uint8_t out[32])
{
    aw_sha256_t h;
    aw_sha256_init(&h); aw_sha256_update(&h, (const uint8_t *)"secret", 6); aw_sha256_update(&h, t, n); aw_sha256_final(&h, out);
}
static int s_sig(void *c, const uint8_t *t, size_t n, const uint8_t *s, size_t ns) { uint8_t w[32]; (void)c; seal(t, n, w); return ns == 32 && !memcmp(w, s, 32); }
static int s_save(void *c, const ae_upd_state_t *s) { (void)c; if (stopped && s->trying[0]) late = 1; step(); if (save_no) return -1; kept = *s; step(); return 0; }

static int other(void) { return 1 - runs; }
static int f_begin(void *c, uint32_t n) { (void)c; step(); if (begin_no) return -1; CHECK(!begun); begun = 1; declared = n; wrote = 0; memset(slot[other()], 0xFF, CAP); holds[other()] = -1; mark[other()] = ABORTED_; step(); return 0; }
static int f_write(void *c, const uint8_t *d, size_t n)
{
    (void)c;
    step();
    CHECK(begun);
    if (stopped && (!stop_step || read_since)) late = 1;    /* nothing is written once the Saturn wants the adapter; the piece in hand may end */
    if (write_no && wrote + n > (size_t)write_no) return -1;
    memcpy(slot[other()] + wrote, d, n / 2);
    step();                                         /* a cut in the middle of a piece */
    memcpy(slot[other()] + wrote, d, n);
    wrote += n;
    step();
    return 0;
}
static int f_end(void *c) { (void)c; if (stopped) late = 1; step(); CHECK(begun); begun = 0; CHECK_EQ(wrote, declared); return end_no ? -1 : 0; }
static int f_boot(void *c)
{
    int o = other();
    (void)c;
    step();
    if (boot_no) return -1;
    if (memcmp(slot[o], good[1], glen[1]) || wrote != glen[1] || (stopped && !stop_step)) bad_boot = 1;
    CHECK_STR(kept.trying, release ? "0.1.9" : "1.0+aether.9");         /* the store knows of it before it can start */
    boots++; bootslot = o; mark[o] = NEW_; holds[o] = 1;
    step();
    return 0;
}
static void f_abort(void *c) { (void)c; step(); CHECK(begun); begun = 0; aborts++; }

static aw_offer_t O;
static aw_modem_t M;
static int with_offer, quiet_now;
static int s_found(void *c, const char *v) { (void)c; return with_offer ? aw_offer_found(&O, v, quiet_now) : 1; }
static void s_part(void *c, uint32_t got, uint32_t size) { (void)c; if (with_offer) aw_offer_part(&O, got, size); }
static const aw_self_port_t port = {NULL, s_connect, s_send, s_read, s_close, s_stop, s_room, s_now, s_sig, s_save, {f_begin, f_write, f_end, f_boot, f_abort, NULL}, s_found, s_part};

/* ---- the files */
static uint32_t rnd = 7;
static uint8_t r8(void) { rnd = rnd * 1103515245u + 12345u; return (uint8_t)(rnd >> 16); }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void sha(const uint8_t *d, size_t n, uint8_t out[32]) { aw_sha256_t h; aw_sha256_init(&h); aw_sha256_update(&h, d, n); aw_sha256_final(&h, out); }
static size_t image(uint8_t *m, const char *ver, const char *project, size_t seg2)
{
    size_t n = 24, seg1 = 0x200, end;
    uint8_t x = 0xEF;
    memset(m, 0, CAP);
    m[0] = 0xE9; m[1] = 2; m[2] = 2; m[3] = 0x20; m[14] = 1; m[23] = 1;
    put32(m + n, 0x3F400020); put32(m + n + 4, (uint32_t)seg1); n += 8;
    put32(m + n, 0xABCD5432); strcpy((char *)m + n + 16, ver); strcpy((char *)m + n + 48, project);
    for (size_t i = 112; i < seg1; i++) m[n + i] = r8();
    n += seg1;
    put32(m + n, 0x40080000); put32(m + n + 4, (uint32_t)seg2); n += 8;
    for (size_t i = 0; i < seg2; i++) m[n + i] = r8();
    end = n + seg2;
    for (size_t i = 32; i < 32 + seg1; i++) x ^= m[i];
    for (size_t i = 32 + seg1 + 8; i < end; i++) x ^= m[i];
    n = end | 15;
    m[n++] = x;
    sha(m, n, m + n);
    return n + 32;
}
static void sign(void)              /* list[] up to here is signed */
{
    uint8_t s[32];
    size_t n = strlen(list);
    seal((const uint8_t *)list, n, s);
    strcat(list, "sig = ");
    for (int i = 0; i < 32; i++) sprintf(list + strlen(list), "%02x", s[i]);
    strcat(list, "\n");
}
static const char *layout = "aether-wifi-adapter";
static void make_list(const char *ver, const char *board, const uint8_t *m, size_t n, const char *url)
{
    uint8_t s[32];
    sha(m, n, s);
    snprintf(list, sizeof list, "aether-adapter-channel 1\nversion = %s\nboard = %s\nproject = %s\nsize = %u\nsha256 = ", ver, board, layout, (unsigned)n);
    for (int i = 0; i < 32; i++) sprintf(list + strlen(list), "%02x", s[i]);
    sprintf(list + strlen(list), "\nurl = %s\n", url);
    sign();
}

static ae_upd_now_t now = {LIST, "1.0+aether.8", CAP, 0, 1, "aether-wifi-adapter"};
static aw_self_t look;
static void fresh(void)             /* the old version runs from slot 0; the server has the new one; no fault */
{
    for (int v = 0; v < 2; v++) if (!glen[v]) glen[v] = image(good[v], v ? "1.0+aether.9" : "1.0+aether.8", "aether-wifi-adapter", 9000);
    memcpy(slot[0], good[0], CAP); memset(slot[1], 0xAA, CAP);
    mark[0] = OK_; mark[1] = OK_; bootslot = runs = 0; holds[0] = 0; holds[1] = -1;
    ae_upd_state_init(&kept);
    memcpy(served, good[1], CAP); slen = glen[1];
    make_list("1.0+aether.9", "hw1-4mb", good[1], glen[1], IMAGE);
    ms = 5000; steps = cut_at = 0; head_fmt = NULL;
    connected = conns = closes = cut_body = silent_at = trust = nonet = slow = extra = chunk = on_image = 0;
    stop_at = stops = stopped = room_no = save_no = begin_no = write_no = end_no = boot_no = 0;
    begun = aborts = boots = bad_boot = wrote_running = 0;
    image_404 = stop_step = read_since = late = drag = 0;
    now.running = "1.0+aether.8"; now.slot_size = CAP; now.confirmed = 1; now.channel_url = LIST;
}
static int go(void)
{
    static ae_upd_state_t st;
    int r;
    uint8_t was[CAP];
    memcpy(was, slot[runs], CAP);
    st = kept;
    r = aw_self_run(&look, &port, &now, &st);
    CHECK(!connected);                              /* no connection stays */
    CHECK(!begun);                                  /* no half-written slot stays open */
    CHECK(!bad_boot);
    CHECK(!late);
    CHECK(!memcmp(was, slot[runs], CAP));           /* what runs is never touched */
    CHECK_EQ(boots, r == AW_SELF_INSTALLED);
    CHECK_EQ(kept.trying[0] != 0, r == AW_SELF_INSTALLED);
    CHECK(!memcmp(&st, &kept, sizeof st) || save_no);   /* what it holds is what the store holds */
    return r;
}
#define REFUSED(want) do { CHECK_EQ(go(), want); CHECK_EQ(boots, 0); CHECK_EQ(bootslot, 0); } while (0)

/* the boot loader and the start of the firmware; comes_up: the new version confirms itself */
static int crashed;                 /* how the start before ended: by itself, or by its power */
static void start(int comes_up)
{
    begun = connected = 0;
    if (mark[bootslot] == PENDING_) { mark[bootslot] = ABORTED_; bootslot = 1 - bootslot; }     /* it was tried and never confirmed */
    if (mark[bootslot] == NEW_) mark[bootslot] = PENDING_;
    runs = bootslot;
    CHECK(holds[runs] >= 0 && !memcmp(slot[runs], good[holds[runs]], glen[holds[runs]]));
    now.running = release ? holds[runs] ? "0.1.9" : "0.1.8" : holds[runs] ? "1.0+aether.9" : "1.0+aether.8";
    (void)ae_upd_on_boot(&kept, now.running, crashed);
    crashed = 0;
    if (holds[runs] == 1 && !comes_up) { crashed = 1; start(comes_up); return; }
    if (comes_up == 2) return;      /* up, and not yet noted as good */
    mark[runs] = OK_;
    (void)ae_upd_confirm(&kept, now.running);
}

/* ---- the Saturn's side: its lines through the real modem, the adapter's turn once a second, the boot loader's rule */
static char ans[600];
static const char *say(const char *line)
{
    uint8_t b[16]; unsigned n; size_t k = 0;
    char l[40];
    snprintf(l, sizeof l, "%s\r", line);
    for (const char *p = l; *p; p++) aw_modem_rx(&M, ms, (uint8_t)*p);
    while ((n = aw_modem_take(&M, b, sizeof b)) > 0) { memcpy(ans + k, b, n); k += n; }
    ans[k] = 0;
    return ans;
}
#define SAYS(line, want) CHECK_STR(say(line), want)
#define OFFER(is) "\r\n%U:" is "\r\n\r\nOK\r\n"
static int call_up;
static int turn(void) { return aw_offer_turn(&O, &M, 1, call_up); }
static void power_on(void)          /* the adapter's memory is new; what start() left in the store and the slots stays */
{
    memset(&O, 0, sizeof O); aw_modem_init(&M); M.echo = 0; with_offer = 1; quiet_now = 0; call_up = 0;
    conns = closes = boots = stops = steps = 0; stopped = stop_at = stop_step = late = read_since = on_image = connected = 0; stopped = 0;
}
static aw_trial_t T;
static void note(void)              /* aw_upd.c's order: the boot loader's word first, then the store */
{
    step(); mark[runs] = OK_; step();
    { ae_upd_state_t s = kept; if (ae_upd_confirm(&s, now.running)) { step(); kept = s; step(); } }
}
static int looks(void) { int r = go(); aw_offer_done(&O, r); (void)turn(); return r; }
/* The look, "Update now", the restart, the dial at once. Every part of it can lose its power. */
static void update_now(void)
{
    CHECK_EQ(looks(), AW_SELF_READY);
    SAYS("AT%U?", OFFER("1,0.1.9")); SAYS("AT%U=1", "\r\nOK\r\n"); SAYS("AT%U?", OFFER("2,0"));
    (void)turn(); boots = 0; stops = 0; on_image = 0;
    CHECK_EQ(O.asked, 1); CHECK_EQ(looks(), AW_SELF_INSTALLED);
    SAYS("AT%U?", OFFER("3,0.1.9")); SAYS("AT%U=R", "\r\nOK\r\n"); CHECK_EQ(turn(), 1);
    crashed = 1;                                                            /* a restart is no power-on to the chip */
    start(2); CHECK_EQ(runs, 1);
    memset(&T, 0, sizeof T); T.on = kept.trying[0] != 0; CHECK_EQ(T.on, 1);
    CHECK_EQ(aw_trial_second(&T, 1, 0), 0);                                 /* long before its 20 s */
    if (aw_trial_dial(&T, 1, 1, 3)) note();
    CHECK_EQ(aw_trial_dial(&T, 1, 1, 9), 0);                                /* the first dial pays, no other */
}
static void world(void)             /* the versions of a release: digits and dots */
{
    glen[1] = image(good[1], "0.1.9", "aether-wifi-adapter", 9000); fresh(); power_on();
    now.running = "0.1.8"; make_list("0.1.9", "hw1-4mb", good[1], glen[1], IMAGE); memset(served, 0, sizeof served); memcpy(served, good[1], CAP); slen = glen[1];
}
static void the_offer(void)
{
    int n, lost_new = 0;

    release = 1;
    /* ---- power lost at every step of an install the Saturn asked for, the restart and the note at the dial included */
    world(); update_now(); n = 0;
    start(1); CHECK_EQ(runs, 1); CHECK_STR(now.running, "0.1.9");           /* straight online, off from the room: it stays */
    CHECK_STR(kept.trying, ""); CHECK_STR(kept.once, "");
    for (int k = 1; ; k++) {
        int over;
        world(); cut_at = 0; steps = 0;
        total = 0; cut_total = k;
        over = 0;
        if (!setjmp(power)) { update_now(); over = 1; }
        cut_total = 0; n = k;
        crashed = 0; start(2);                                              /* the power comes back: one of the two, whole (start checks it) */
        CHECK_STR(kept.failed[0], ""); CHECK_STR(kept.once, "");
        if (over) { CHECK_EQ(runs, 1); break; }
        if (runs == 1) { lost_new++; memset(&T, 0, sizeof T); T.on = kept.trying[0] != 0 || mark[runs] != OK_; if (T.on && aw_trial_dial(&T, 1, 1, 1)) note(); start(2); CHECK_EQ(runs, 1); continue; }
        power_on(); boots = 0; update_now(); start(2); CHECK_EQ(runs, 1);   /* the old one: the offer is back, and it works */
    }
    CHECK(n > 30); CHECK(lost_new > 0);
    printf("test_self: an update the Saturn asked for, power lost at each of %d steps\n", n);

    /* ---- the WiFi goes in the middle of it: told, the old one stays, asked again it works */
    for (int at = 1; at < (int)glen[1]; at += 997) {
        world(); CHECK_EQ(looks(), AW_SELF_READY); SAYS("AT%U=1", "\r\nOK\r\n"); (void)turn();
        silent_at = at; stops = 0; on_image = 0; CHECK_EQ(looks(), AW_SELF_CUT); SAYS("AT%U?", OFFER("4,70"));
        CHECK_EQ(bootslot, 0); SAYS("AT%U=R", "\r\nERROR\r\n");
        silent_at = 0; SAYS("AT%U=1", "\r\nOK\r\n"); SAYS("AT%U?", OFFER("2,0")); (void)turn(); stops = 0; on_image = 0; CHECK_EQ(looks(), AW_SELF_INSTALLED);
    }
    world(); CHECK_EQ(looks(), AW_SELF_READY); SAYS("AT%U=1", "\r\nOK\r\n"); (void)turn(); { char *p = strstr(list, "sig = ") + 6; *p = *p == '0' ? '1' : '0'; } on_image = 0;
    CHECK_EQ(looks(), AE_UPD_BAD_SIG); SAYS("AT%U?", OFFER("4,6"));         /* the signature is asked for again, and wrong */
    world(); CHECK_EQ(looks(), AW_SELF_READY); SAYS("AT%U=1", "\r\nOK\r\n"); (void)turn(); room_no = 1; CHECK_EQ(looks(), AW_SELF_NO_ROOM); SAYS("AT%U?", OFFER("4,66"));

    /* ---- a version that crashes counts, twice; one that is switched off before its note does not, ever */
    world(); quiet_now = 1; CHECK_EQ(looks(), AW_SELF_INSTALLED); start(0); CHECK_EQ(runs, 0); CHECK_STR(kept.once, "0.1.9");
    power_on(); quiet_now = 1; boots = 0; CHECK_EQ(looks(), AW_SELF_INSTALLED); start(0); CHECK_STR(kept.failed[0], "0.1.9");
    power_on(); boots = 0; CHECK_EQ(looks(), AE_UPD_FAILED_BEFORE); SAYS("AT%U?", OFFER("0"));
    world();
    for (int k = 0; k < 4; k++) {
        power_on(); quiet_now = 1; boots = 0; CHECK_EQ(looks(), AW_SELF_INSTALLED);
        crashed = 0; start(2); CHECK_EQ(runs, 1); crashed = 0; start(2); CHECK_EQ(runs, 0);     /* off, on: it runs; off, on without a note: the old one */
        CHECK_STR(kept.once, ""); CHECK_STR(kept.failed[0], "");
    }

    /* ---- the table's other lines */
    world(); SAYS("AT%U?", OFFER("0")); SAYS("AT%U=1", "\r\nERROR\r\n"); SAYS("AT%U=R", "\r\nERROR\r\n");       /* not looked yet */
    CHECK_EQ(looks(), AW_SELF_READY);
    call_up = 1; M.carrier = 1; SAYS("AT%U=1", "\r\nERROR\r\n"); M.carrier = 0; M.link = AW_MODEM_UP; SAYS("AT%U=1", "\r\nERROR\r\n"); M.link = AW_MODEM_DOWN; call_up = 0;
    (void)aw_offer_turn(&O, &M, 0, 0); SAYS("AT%U?", OFFER("0")); (void)turn();                                 /* the owner's switch */
    SAYS("AT%U=1", "\r\nOK\r\n"); SAYS("AT%U=1", "\r\nOK\r\n"); (void)turn(); aw_offer_part(&O, 7, 100); (void)turn(); SAYS("AT%U?", OFFER("2,7"));
    aw_offer_part(&O, 99999, 100000); (void)turn(); SAYS("AT%U?", OFFER("2,99")); aw_offer_part(&O, 5, 5); (void)turn(); SAYS("AT%U?", OFFER("2,99"));
    call_up = 1; (void)turn(); CHECK_EQ(O.asked, 0); aw_offer_done(&O, AW_SELF_DROPPED); call_up = 0; (void)turn(); SAYS("AT%U?", OFFER("1,0.1.9"));   /* a dial ends it: offered again */
    SAYS("AT%U=1", "\r\nOK\r\n"); (void)turn(); aw_offer_done(&O, AW_SELF_DROPPED); CHECK_EQ(O.asked, 1);       /* what ran unasked made way: the wish stands */
    SAYS("AT%U=L", "\r\nOK\r\n"); SAYS("AT%U?", OFFER("0")); aw_modem_fresh(&M); M.echo = 0; SAYS("AT%U?", OFFER("0"));       /* Later: for every program after it */
    boots = 0; stops = 0; on_image = 0; CHECK_EQ(looks(), AW_SELF_INSTALLED); SAYS("AT%U?", OFFER("0"));       /* the install behind it goes on */
    power_on(); (void)looks; quiet_now = 0; CHECK_EQ(aw_offer_found(&O, "0.1.9", 0), 0); (void)turn(); SAYS("AT%U?", OFFER("1,0.1.9"));                    /* after a power-on it is back */
    for (int i = 0; i < 3; i++) { static const char *const odd[] = {"0.1.9-rc", "1234567890.12345", "0.1 9"}; power_on(); (void)aw_offer_found(&O, odd[i], 0); (void)turn(); SAYS("AT%U?", OFFER("0")); SAYS("AT%U=1", "\r\nERROR\r\n"); }
    { static const char *const no[] = {"AT%U", "AT%U=", "AT%U=2", "AT%U=1D4", "AT%U?1"}; power_on(); (void)aw_offer_found(&O, "0.1.9", 0); (void)turn();
      for (int i = 0; i < COUNT(no); i++) { if (i != 3) SAYS(no[i], "\r\nOK\r\n"); CHECK_EQ(M.upd_ask, 0); } }  /* any other line is what it was */

    /* ---- the trial's own clock: 20 s of page and WiFi, not in a call, and at the first quiet moment after one */
    memset(&T, 0, sizeof T); CHECK_EQ(aw_trial_second(&T, 1, 0), 0); CHECK_EQ(aw_trial_dial(&T, 1, 1, 1), 0);   /* not on trial: nothing is written */
    T.on = 1; CHECK_EQ(aw_trial_dial(&T, 0, 1, 1), 0); CHECK_EQ(aw_trial_dial(&T, 1, 0, 1), 0); CHECK_EQ(aw_trial_dial(&T, 1, 1, 0), 0);
    for (int i = 0; i < 50; i++) CHECK_EQ(aw_trial_second(&T, 0, 0), 0);
    for (int i = 1; i < 20; i++) CHECK_EQ(aw_trial_second(&T, 1, 0), 0);
    for (int i = 0; i < 4000; i++) CHECK_EQ(aw_trial_second(&T, 1, 1), 0);
    CHECK_EQ(aw_trial_second(&T, 1, 0), 1);
    with_offer = 0; release = 0;
}

int main(void)
{
    int all_steps, all_stops, r;

    /* ---- as it should go */
    fresh();
    CHECK_EQ(go(), AW_SELF_INSTALLED);
    CHECK_EQ(conns, 2); CHECK_EQ(closes, 2); CHECK_EQ(aborts, 0); CHECK_EQ(bootslot, 1);
    CHECK(!memcmp(slot[1], good[1], glen[1]));
    all_steps = steps; all_stops = stops;
    start(1);
    CHECK_EQ(runs, 1); CHECK_STR(kept.trying, ""); CHECK_STR(kept.failed[0], "");
    stops = 0; boots = 0;
    CHECK_EQ(go(), AE_UPD_NOT_NEWER);                                       /* and then there is nothing newer */
    for (int k = 1; k <= 7; k++) { fresh(); chunk = k; CHECK_EQ(go(), AW_SELF_INSTALLED); }     /* the bytes come in any pieces */
    fresh(); chunk = 1024; slow = 12; CHECK_EQ(go(), AW_SELF_INSTALLED);

    /* ---- the signed file */
    fresh(); { char *p = strstr(list, "aether.9"); p[7] = '7'; } REFUSED(AE_UPD_BAD_SIG);
    fresh(); { char *p = strstr(list, "sig = ") + 6; *p = *p == '0' ? '1' : '0'; } REFUSED(AE_UPD_BAD_SIG); CHECK_EQ(conns, 1);
    for (size_t i = 0; i < strlen(list); i++) {                             /* one letter changed, anywhere */
        fresh(); list[i] ^= 1;
        if (list[i] == 0) continue;
        r = go();
        CHECK(r == AE_UPD_BAD_SIG || r == AW_SELF_BAD_FILE); CHECK_EQ(boots, 0); CHECK_EQ(begun, 0);
    }
    fresh(); make_list("1.0+aether.8", "hw1-4mb", good[1], glen[1], IMAGE); REFUSED(AE_UPD_NOT_NEWER);     /* equal */
    fresh(); make_list("1.0+aether.7", "hw1-4mb", good[1], glen[1], IMAGE); REFUSED(AE_UPD_NOT_NEWER);     /* lower */
    fresh(); make_list("1.0+aether.9", "hw2-4mb", good[1], glen[1], IMAGE); REFUSED(AE_UPD_OTHER_BOARD); CHECK_EQ(conns, 1);
    layout = "aether-wifi-adapter-one"; fresh(); REFUSED(AE_UPD_OTHER_LAYOUT); CHECK_EQ(conns, 1);        /* another flash layout: not even asked for */
    for (int k = 0; k < 3; k++) {                                           /* one copy beside the loader, the loader itself, a name nobody knows: looked and said, nothing fetched or written */
        layout = k == 0 ? "aether-wifi-adapter-one" : k == 1 ? "aether-wifi-adapter-door" : "aether-wifi-adapter-two"; now.project = layout;
        fresh(); now.slot_size = 0; REFUSED(AW_SELF_THERE); CHECK_EQ(conns, 1); CHECK_EQ(aborts, 0); CHECK_EQ(slot[1][0], 0xAA); CHECK_STR(kept.trying, "");
        fresh(); REFUSED(AW_SELF_THERE); CHECK_EQ(conns, 1); CHECK_EQ(slot[1][0], 0xAA);                 /* also if it were told of a slot */
        fresh(); make_list("1.0+aether.8", "hw1-4mb", good[1], glen[1], IMAGE); REFUSED(AE_UPD_NOT_NEWER);
        layout = "aether-wifi-adapter"; fresh(); REFUSED(AE_UPD_OTHER_LAYOUT);
    }
    now.project = "aether-wifi-adapter"; CHECK_EQ(aw_self_worked(AW_SELF_THERE), 1); CHECK_STR(aw_self_text(AW_SELF_THERE), "A newer version is out.");
    layout = "aether-wifi-adapter"; fresh(); { static uint8_t m[CAP]; size_t n = image(m, "1.0+aether.9", "aether-wifi-adapter-one", 9000);  /* the list says ours, the image is not */
        memcpy(served, m, CAP); slen = n; make_list("1.0+aether.9", "hw1-4mb", m, n, IMAGE); } REFUSED(AW_SELF_BAD_IMAGE);
    fresh(); now.slot_size = (uint32_t)glen[1] - 1; REFUSED(AE_UPD_TOO_BIG);
    fresh(); make_list("1.0+aether.9", "hw1-4mb", good[1], glen[1], "http://example.org/a/new.bin"); REFUSED(AE_UPD_BAD_URL);
    fresh(); make_list("1.0+aether.9", "hw1-4mb", good[1], glen[1], "https://me@example.org/a/new.bin"); REFUSED(AE_UPD_BAD_URL);
    fresh(); make_list("1.0+aether.9", "hw1-4mb", good[1], glen[1], "https://example.org:8443/a/new.bin"); REFUSED(AE_UPD_BAD_URL);
    fresh(); make_list("1.0+aether.9", "hw1-4mb", good[1], glen[1], "https://example.org"); REFUSED(AE_UPD_BAD_URL);
    fresh(); strcpy(list, "<html>not here</html>\n"); REFUSED(AW_SELF_BAD_FILE);
    fresh(); memset(list, 'a', AW_SELF_FILE_MAX + 1); list[AW_SELF_FILE_MAX + 1] = 0; REFUSED(AW_SELF_ANSWER);
    fresh(); list[0] = 0; REFUSED(AW_SELF_ANSWER);
    fresh(); now.channel_url = ""; REFUSED(AE_UPD_OFF); CHECK_EQ(conns, 0);
    fresh(); now.confirmed = 0; REFUSED(AE_UPD_ON_TRIAL); CHECK_EQ(conns, 0);

    /* ---- the server's answer */
    {
        static const char *const bad[] = {
            "HTTP/1.1 4040 No\r\nContent-Length: %u\r\n\r\n", "HTTP/1.1 403 Forbidden\r\nContent-Length: %u\r\n\r\n", "HTTP/1.1 302 Found\r\nLocation: https://x/\r\nContent-Length: %u\r\n\r\n",
            "HTTP/1.1 2000 OK\r\nContent-Length: %u\r\n\r\n", "HTTP/1.1 200\r\n\r\n%.0u", "ICY 200 OK\r\nContent-Length: %u\r\n\r\n",
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: %u\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: %u\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: %u\r\nContent-Length: 5\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: %u\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: %ux\r\n\r\n",
            "HTTP/1.1 200 OK\r\nContent-Length: -%u\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length: 1%u0000000000\r\n\r\n", "HTTP/1.1 200 OK\r\nContent-Length:\r\n\r\n%.0u"};
        for (int i = 0; i < COUNT(bad); i++) { fresh(); head_fmt = bad[i]; REFUSED(AW_SELF_ANSWER); }
        fresh(); head_fmt = "HTTP/1.0 200\r\ncontent-length:%u\r\nX: a-line-that-is-longer-than-what-we-keep-of-one-which-is-sixty-four-letters-or-so\r\n\r\n"; CHECK_EQ(go(), AW_SELF_INSTALLED);
        fresh(); head_fmt = "HTTP/1.1 200 OK\nContent-Length: %u\nContent-Encoding: identity\n\n"; CHECK_EQ(go(), AW_SELF_INSTALLED);
    }
    fresh(); head_fmt = "HTTP/1.1 404 Not Found\r\nContent-Length: %u\r\n\r\n"; REFUSED(AW_SELF_NONE); CHECK_EQ(conns, 1);     /* nothing published yet: no fault */
    CHECK_EQ(aw_self_worked(AW_SELF_NONE), 1); CHECK_STR(aw_self_text(AW_SELF_NONE), "No update found.");
    fresh(); image_404 = 1; REFUSED(AW_SELF_ANSWER); CHECK_EQ(conns, 2); CHECK_EQ(slot[1][0], 0xAA);              /* the list is there, its image is not: a fault */
    {   /* header lines without an end */
        static char big[6000];
        strcpy(big, "HTTP/1.1 200 OK\r\nContent-Length: %u\r\n");
        while (strlen(big) < 5000) strcat(big, "X-Filler: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n");
        strcat(big, "\r\n");
        fresh(); head_fmt = big; REFUSED(AW_SELF_ANSWER);
    }

    /* ---- the image */
    for (int k = 0; k < 40; k++) {                                          /* one bit wrong, anywhere */
        fresh(); served[(size_t)k * (glen[1] - 1) / 39] ^= 0x10; REFUSED(AW_SELF_BAD_IMAGE);
    }
    fresh(); { size_t n = image(served, "1.0+aether.9", "aether-wifi-adapter", 9000); CHECK_EQ(n, glen[1]); } REFUSED(AW_SELF_BAD_IMAGE);  /* another whole image of that length */
    fresh(); memset(slot[1], 0xAA, CAP); { static uint8_t m[CAP]; size_t n = image(m, "1.0+aether.7", "aether-wifi-adapter", 9000);   /* signed, but the image itself says an older version */
        memcpy(served, m, CAP); slen = n; make_list("1.0+aether.9", "hw1-4mb", m, n, IMAGE); } REFUSED(AW_SELF_BAD_IMAGE); CHECK_EQ(aborts, 1);
    fresh(); { static uint8_t m[CAP]; size_t n = image(m, "1.0+aether.9", "somebody-else", 9000);
        memcpy(served, m, CAP); slen = n; make_list("1.0+aether.9", "hw1-4mb", m, n, IMAGE); } REFUSED(AW_SELF_BAD_IMAGE);
    fresh(); slen -= 16; REFUSED(AW_SELF_ANSWER);                           /* the server's file is shorter, or longer, than signed */
    fresh(); slen += 16; REFUSED(AW_SELF_ANSWER);
    fresh(); extra = 9; r = go(); CHECK(r == AW_SELF_ANSWER || r == AW_SELF_INSTALLED);
    for (int at = 1; at < (int)glen[1]; at += 397) {                        /* cut off, or silent, in the middle */
        fresh(); cut_body = at; REFUSED(AW_SELF_CUT);
        fresh(); silent_at = at; { uint32_t t = ms; REFUSED(AW_SELF_CUT); CHECK(ms - t < 20000); }   /* not waited for much longer than its 15 s */
    }
    fresh(); chunk = 8; drag = 1000; { uint32_t t = ms; REFUSED(AW_SELF_CUT); CHECK(ms - t < 620000); }   /* never silent, never done: ten minutes at most */

    /* ---- the network, the memory, the flash, the store */
    fresh(); nonet = 1; { uint32_t t = ms; REFUSED(AW_SELF_NO_NET); CHECK(ms - t < 20000); }
    fresh(); nonet = 2; REFUSED(AW_SELF_NO_NET);
    fresh(); trust = 1; REFUSED(AW_SELF_NO_TRUST);
    fresh(); room_no = 1; REFUSED(AW_SELF_NO_ROOM); CHECK_EQ(conns, 0);
    fresh(); begin_no = 1; REFUSED(AW_SELF_FLASH);
    fresh(); write_no = 3000; REFUSED(AW_SELF_FLASH); CHECK_EQ(aborts, 1);
    fresh(); end_no = 1; REFUSED(AW_SELF_FLASH);
    fresh(); boot_no = 1; REFUSED(AW_SELF_FLASH);
    fresh(); save_no = 1; REFUSED(AW_SELF_FLASH);

    /* ---- the Saturn wants the adapter: at every moment it can say so */
    fresh(); stopped = 1; REFUSED(AW_SELF_DROPPED); CHECK_EQ(conns, 0);     /* before the look even began: nothing is asked of the network */
    for (int k = 1; k <= all_stops; k++) {
        int was;
        fresh(); stop_at = k; was = steps;
        REFUSED(AW_SELF_DROPPED);
        CHECK(steps - was < all_steps);
        stopped = stop_at = 0; stops = 0; on_image = 0;
        CHECK_EQ(go(), AW_SELF_INSTALLED);                                  /* and later it works */
    }

    /* ---- the same, but it speaks at any step, not when it is asked: dropped, or already past the last moment */
    for (int k = 1; k <= all_steps; k++) {
        fresh(); stop_step = k;
        r = go();
        CHECK(r == AW_SELF_DROPPED || r == AW_SELF_INSTALLED); CHECK(r == AW_SELF_DROPPED || k > all_steps - 6);
        CHECK_EQ(bootslot, r == AW_SELF_INSTALLED);
    }

    /* ---- the power goes, at every step */
    for (int k = 1; k <= all_steps; k++) {
        int looks = 0;
        fresh(); cut_at = k;
        if (!setjmp(power)) { (void)go(); CHECK(0); }
        cut_at = 0;
        start(1);
        while (now.running[11] != '9' && looks++ < 3) {                     /* the old one runs: it looks again */
            boots = 0; stops = 0; on_image = 0;
            CHECK_EQ(go(), AW_SELF_INSTALLED);
            start(1);
        }
        CHECK_STR(now.running, "1.0+aether.9"); CHECK(looks <= 1);
        CHECK_STR(kept.failed[0], ""); CHECK_STR(kept.trying, ""); CHECK_STR(kept.once, "");
    }
    printf("test_self: a power cut at each of %d steps, a stop at each of %d looks\n", all_steps, all_stops);

    /* ---- a version that does not come up: tried twice, then left alone until a newer one */
    fresh();
    CHECK_EQ(go(), AW_SELF_INSTALLED); start(0); CHECK_EQ(runs, 0); CHECK_STR(kept.failed[0], "");
    boots = 0; CHECK_EQ(go(), AW_SELF_INSTALLED); start(0); CHECK_EQ(runs, 0); CHECK_STR(kept.failed[0], "1.0+aether.9");
    boots = 0; conns = 0; CHECK_EQ(go(), AE_UPD_FAILED_BEFORE); CHECK_EQ(conns, 1);      /* the image is not fetched */

    /* ---- when it looks */
    {
        aw_self_when_t w = {0};
        aw_self_in_t in = {.on = 1, .confirmed = 1};
        uint32_t t = 0xFFFF0000u;                                           /* the clock turns over on the way */
        int n = 0;
        for (int i = 0; i < 300; i++, t += 1000) CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT);       /* not on the WiFi */
        in.joined = 1;
        while (aw_self_tick(&w, t, &in) == AW_SELF_WAIT && n < 1000) { n++; t += 1000; }
        CHECK_EQ(n, 15);                                                    /* 15 s after joining */
        CHECK_EQ(aw_self_tick(&w, t + 1000, &in), AW_SELF_WAIT);            /* one at a time */
        aw_self_done(&w, t, AE_UPD_NOT_NEWER);
        for (n = 0; aw_self_tick(&w, t, &in) == AW_SELF_WAIT && n < 100000; n++) t += 1000;
        CHECK_EQ(n, 6 * 3600);
        aw_self_done(&w, t, AW_SELF_CUT);
        for (n = 0; aw_self_tick(&w, t, &in) == AW_SELF_WAIT && n < 100000; n++) t += 1000;
        CHECK_EQ(n, 30 * 60);
        aw_self_done(&w, t, AW_SELF_CUT);
        t += 40 * 60 * 1000;
        in.busy = 1; for (int i = 0; i < 100; i++, t += 1000) CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT);     /* a call */
        in.busy = 0; for (n = 0; aw_self_tick(&w, t, &in) == AW_SELF_WAIT && n < 1000; n++) t += 1000;
        CHECK_EQ(n, 0);                                                     /* the short look follows it at once */
        aw_self_done(&w, t, AW_SELF_READY); in.known = 1;
        for (n = 0; aw_self_tick(&w, t, &in) == AW_SELF_WAIT && n < 1000; n++) t += 1000;
        CHECK(n >= 58 && n <= 60);                                          /* the image, a minute after the last of it */
        aw_self_done(&w, t, AW_SELF_DROPPED);
        t += 40 * 60 * 1000;
        in.any = 1; for (int i = 0; i < 100; i++, t += 1000) { in.heard = t - 900; CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT); }  /* the Saturn talks: no image unasked */
        in.asked = 1; CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_LOOK);     /* it asks: at once */
        aw_self_done(&w, t, AW_SELF_CUT); in.asked = 0;
        aw_self_want(&w); CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_LOOK); /* "Check now": the short look, at once */
        aw_self_done(&w, t, AW_SELF_READY);
        for (n = 0; aw_self_tick(&w, t, &in) == AW_SELF_WAIT && n < 1000; n++) t += 1000;
        CHECK(n >= 58 && n <= 60);
        aw_self_done(&w, t, AE_UPD_NOT_NEWER); in.known = 0;
        t += 7u * 3600 * 1000; in.heard = t; CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_LOOK);      /* the short look goes on beside a Saturn that talks */
        aw_self_done(&w, t, AE_UPD_NOT_NEWER);
        aw_self_want(&w); in.busy = 1; CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT); in.asked = 1; CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT);    /* never in a call */
        in.busy = 0; in.asked = 0; CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_LOOK);
        aw_self_done(&w, t, AE_UPD_NOT_NEWER);
        in.on = 0; for (n = 0; n < 50000; n++, t += 1000) CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT);         /* switched off */
        aw_self_want(&w); CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_LOOK); /* asked for by hand it still looks */
        aw_self_done(&w, t, AW_SELF_INSTALLED); in.on = 1;
        for (n = 0; n < 50000; n++, t += 1000) CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT);                    /* no restart by itself, no further look */
        memset(&w, 0, sizeof w); in.on = 1; in.confirmed = 0; in.any = 0;
        for (int i = 0; i < 300; i++, t += 1000) CHECK_EQ(aw_self_tick(&w, t, &in), AW_SELF_WAIT);       /* still on its own trial */
    }
    the_offer();
    for (int i = 0; i < 80; i++) CHECK(strlen(aw_self_text(i)) > 10 && strlen(aw_self_text(i)) < 80);
    CHECK(sizeof(aw_self_t) < 5000);
    printf("test_self: a look takes %u bytes beside its connection\n", (unsigned)sizeof(aw_self_t));
    T_DONE("test_self");
}
