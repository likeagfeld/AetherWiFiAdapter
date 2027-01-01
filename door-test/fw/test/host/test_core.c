/* SPDX-License-Identifier: GPL-3.0-only
 * The guard on a simulated 4 MB NOR chip, started by a model of BlueRetro's bootloader, with the power cut at every
 * write and erase. test_core TABLE_V13 TABLE_V12 (the two real partition tables). */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dg_core.h"

static uint8_t F[0x400000], S0[0x400000], S1[0x400000], T13[0xC00], T12[0xC00];
static int fails, checks, ops_n, cut_at = -1, cut_how, outside, dead;
static jmp_buf power;
#define OK(c, ...) do { checks++; if (!(c)) { fails++; if (fails < 60) { printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)

static uint32_t od_at = 0xD000, log_[64]; static int reads_n, reads_first;     /* od_at: where this table keeps the start entries */
static int allowed(uint32_t a) { return (a >= od_at && a < od_at + 0x2000) || (a >= DG_COUNT && a < DG_COUNT + DG_SECTOR); }
static int rd(uint32_t a, void *p, uint32_t n) { if (reads_n < 64) log_[reads_n] = a; reads_n++; if (a + n > sizeof F) { outside++; return 1; } memcpy(p, F + a, n); return 0; }
/* how a cut leaves the chip: 0 nothing done, 1 half done, 2 odd bits done, 3 all done but the program never heard of it */
static int wr(uint32_t a, const void *p, uint32_t n)
{
    const uint8_t *s = p; int cut = ops_n++ == cut_at; if (reads_first < 0) reads_first = reads_n;
    if (!allowed(a) || !allowed(a + n - 1)) { outside++; return 1; }
    if (dead) return 0;
    for (uint32_t i = 0; i < n; i++) {
        if (cut && (cut_how == 0 || (cut_how == 1 && i >= n / 2))) break;
        F[a + i] &= (cut && cut_how == 2) ? (s[i] | 0x55) : s[i];
    }
    if (cut) longjmp(power, 1);
    return 0;
}
static int er(uint32_t a)
{
    int cut = ops_n++ == cut_at;
    if (!allowed(a) || a % DG_SECTOR) { outside++; return 1; }
    if (dead) return 0;
    for (uint32_t i = 0; i < DG_SECTOR; i++) {
        if (cut && (cut_how == 0 || (cut_how == 1 && i >= DG_SECTOR / 2))) break;
        F[a + i] |= (cut && cut_how == 2) ? 0x55 : 0xFF;
    }
    if (cut) longjmp(power, 1);
    return 0;
}
static const dg_ops O = { rd, wr, er };

static uint32_t crc(uint32_t v)
{
    uint32_t c = 0;                              /* crc32_le(UINT32_MAX, &v, 4) of the ROM */
    for (int i = 0; i < 4; i++) { c ^= (v >> (8 * i)) & 0xFF; for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xEDB88320u : c >> 1; }
    return ~c;
}
static uint32_t g32(uint32_t a) { uint32_t v; memcpy(&v, F + a, 4); return v; }
static void p32(uint32_t a, uint32_t v) { memcpy(F + a, &v, 4); }
static int valid(int i) { uint32_t a = 0xD000 + i * 0x1000, st = g32(a + 24); return g32(a) != 0xFFFFFFFF && st != 3 && st != 4 && g32(a + 28) == crc(g32(a)); }
static int act(void) { int v0 = valid(0), v1 = valid(1); return v0 && v1 ? (g32(0xE000) > g32(0xD000)) : v0 ? 0 : v1 ? 1 : -1; }
static int good_factory = 1, good_ota0 = 1, good_ota1, br_at = -1;   /* br_at: a slot that holds a BlueRetro */
/* -1 factory, 0, 1: what the bootloader starts */
static int boot(void)
{
    int a = act(), want = a < 0 ? -1 : (int)((g32(0xD000 + a * 0x1000) - 1) % 2);
    for (int i = want; i >= -1; i--) if (i < 0 ? good_factory : i ? good_ota1 : good_ota0) return i;
    for (int i = want + 1; i < 2; i++) if (i ? good_ota1 : good_ota0) return i;
    return -9;
}
/* BlueRetro's updater (esp_ota_set_boot_partition): the old label and state stay in RAM and are written back */
static void updater(int slot)
{
    int a = act(), t = a < 0 ? 0 : !a; uint8_t e[32]; uint32_t q = slot + 1, base = 0xD000 + t * 0x1000;
    if (a >= 0) { uint32_t s = g32(0xD000 + a * 0x1000); while (q <= s) q += 2; }
    memcpy(e, F + base, 32); memset(F + base, 0xFF, 0x1000); memcpy(F + base, e, 32);
    p32(base, q); p32(base + 24, 0xFFFFFFFF); p32(base + 28, crc(q));
}
/* one power-on: 0 BlueRetro, 1 Door, 2 full, -1 no end of restarts */
static dg_info in;
static int once_(void)
{
    for (int i = 0; i < 4; i++) {
        int b = boot(); if (b == -1 || b == br_at) return 0;
        dg_go g = dg_start(&O, b ? 0x210000 : DG_DOOR, &in);
        if (g == DG_GO_DOOR) return 1;
        if (g == DG_GO_FULL) return 2;
    }
    return -1;
}
static int on(void) { cut_at = -1; return once_(); }
static uint32_t put_image(uint32_t at, const char *name, int big)
{
    uint8_t *p = F + at, x = 0xEF; uint32_t o = 24;
    struct { uint32_t to, n; } s[5] = { { 0x3F400020, 0x8000 - 0x20 }, { 0x3FFB0000, 0x100 }, { 0x40080000, 0 }, { 0x400D0020, 0x9000 }, { 0x50000000, 32 } };
    s[2].n = 0x10000 - (0x20 + s[0].n + 8 + s[1].n + 8) + 0x20 - 8;       /* puts the next segment's data at 0x..20 */
    if (big) s[3].n = big;
    memset(p, 0, 24); p[0] = 0xE9; p[1] = 5; p[2] = 2; p[3] = 0x20; p32(at + 4, 0x40080010); p[23] = 1;
    for (int i = 0; i < 5; i++) {
        p32(at + o, s[i].to); p32(at + o + 4, s[i].n); o += 8;
        for (uint32_t k = 0; k < s[i].n; k++) p[o + k] = (uint8_t)(k * 7 + i);
        if (i == 0) { p32(at + o, 0xABCD5432); memset(p + o + 48, 0, 32); strcpy((char *)p + o + 48, name); memcpy(p + o + 256, DG_MARK, 8); }
        for (uint32_t k = 0; k < s[i].n; k++) x ^= p[o + k];
        o += s[i].n;
    }
    while (o % 16 != 15) p[o++] = 0;
    p[o++] = x; memset(p + o, 0x5A, 32); return o + 32;                   /* the digest is the Door's business */
}
static void fresh(const uint8_t *table)
{
    memset(F, 0xFF, sizeof F); memcpy(F + DG_TABLE, table, 0xC00); put_image(DG_FACTORY, "BlueRetro", 0);
    for (uint32_t i = 0x210000; i < 0x310000; i++) F[i] = (uint8_t)(i * 13 >> 3);       /* leftovers of an old update */
    good_factory = good_ota0 = 1; good_ota1 = 0; br_at = -1; dead = 0; cut_at = -1;
}
static void installed(void) { fresh(T13); updater(0); on(); put_image(DG_FULL, DG_NAME_ONE, 0); }
static void kept(void) { installed(); OK(dg_keep(&O) == 0, "keep"); }

/* the promise: whatever state the chip is in, at most `most` quick power-ons bring BlueRetro back, and it stays */
static void promise(const char *what, int most)
{
    int r = -2, i; memcpy(S1, F, sizeof F); cut_at = -1;
    for (i = 1; i <= most && (r = once_()) > 0; i++) ;
    OK(r == 0 && i <= most, "%s: op %d cut %d: after %d power-ons still %d", what, cut_at, cut_how, most, r);
    OK(on() == 0 && on() == 0, "%s: BlueRetro does not stay", what);
    memcpy(F, S1, sizeof F);
}
enum { START, KEEP, BACK, CONFIRM, ASK };
static void act_on(int what) { switch (what) { case START: once_(); break; case KEEP: dg_keep(&O); break; case BACK: dg_back(&O); break;
    case CONFIRM: dg_confirm(&O); break; default: dg_ask_door(&O); } }
/* the step at hand with the power cut at each of its writes, in each way, from the state now on the chip */
static int cuts(const char *name, int what, int most)
{
    int n, before; memcpy(S0, F, sizeof F); ops_n = 0; cut_at = -1; act_on(what); n = ops_n;
    for (int k = 0; k < n; k++) for (cut_how = 0; cut_how < 4; cut_how++) {
        memcpy(F, S0, sizeof F); ops_n = 0; cut_at = k; before = 1;
        if (!setjmp(power)) { act_on(what); before = 0; }
        OK(before, "%s: op %d never came", name, k);
        promise(name, most);
        int r = on(); OK(r >= 0, "%s: op %d cut %d: no end of restarts", name, k, cut_how);
    }
    memcpy(F, S0, sizeof F); return n;
}

static void t_first(void)
{
    for (int t = 0; t < 2; t++) {
        fresh(t ? T12 : T13); updater(0);
        OK(cuts("first start", START, 2) >= 1, "the first start writes nothing");
        OK(on() == 1 && in.once && in.why == DG_OK, "first start: Door, once (why %d once %d)", in.why, in.once);
        OK(on() == 0, "second power-on must be BlueRetro");
        OK(on() == 0, "and stay");
    }
}
/* before its first write the guard reads the two entries and nothing else: a fault in there is the one that BlueRetro does not survive */
static void t_short(void)
{
    for (int t = 0; t < 2; t++) {
        fresh(t ? T12 : T13); updater(0); reads_n = 0; reads_first = -1; on();
        OK(reads_first == 2 && log_[0] == 0xD000 && log_[1] == 0xE000, "%d reads before the first write, at %x and %x", reads_first, log_[0], log_[1]);
    }
}
static void row(int i, int type, int sub, uint32_t at, uint32_t n) { uint32_t a = DG_TABLE + i * 32; memset(F + a, 0, 32); p32(a, 0x50AA | type << 16 | sub << 24); p32(a + 4, at); p32(a + 8, n); }
static void lone(uint32_t at, uint32_t q) { memset(F + at, 0xFF, 0x1000); p32(at, q); p32(at + 28, crc(q)); }
static int dead_at(uint32_t at) { return g32(at) == 0xFFFFFFFF || g32(at + 24) == 3 || g32(at + 28) != crc(g32(at)); }
/* a seller's own table: the entry that chose us must go wherever it is, also after a power cut, and nothing else may be written */
static void foreign(const char *name, uint32_t own, uint32_t entry_at, int want_dead)
{
    memcpy(S0, F, sizeof F); ops_n = 0; cut_at = -1; dg_go g = dg_start(&O, own, &in); int n = ops_n;
    if (!want_dead) { OK(g == DG_GO_DOOR && !memcmp(S0, F, sizeof F), "%s: must write nothing (go %d why %d)", name, g, in.why); return; }
    OK(g == DG_GO_BLUERETRO && in.why == DG_TABLE_ODD && dead_at(entry_at), "%s: go %d why %d entry %s", name, g, in.why, dead_at(entry_at) ? "gone" : "STANDS");
    for (int k = 0; k < n; k++) for (cut_how = 0; cut_how < 4; cut_how++) {
        memcpy(F, S0, sizeof F); ops_n = 0; cut_at = k; if (!setjmp(power)) dg_start(&O, own, &in);
        cut_at = -1; if (!dead_at(entry_at)) dg_start(&O, own, &in);
        OK(dead_at(entry_at), "%s: entry stands after a cut at %d how %d", name, k, cut_how);
    }
    memcpy(F, S0, sizeof F);
}
static void t_foreign(void)
{
    fresh(T13); memset(F + DG_TABLE, 0xFF, 0x1000); row(0, 1, 0, 0x9000, 0x2000); row(1, 1, 2, 0xB000, 0x5000); row(2, 0, 0, 0x10000, 0x140000); row(3, 0, 0x10, 0x150000, 0x140000); row(4, 0, 0x11, 0x290000, 0x140000);
    od_at = 0x9000; lone(0x9000, 1); memset(F + 0xD000, 0x5C, 0x2000); foreign("entries at 0x9000", 0x150000, 0x9000, 1);
    lone(0xA000, 3); foreign("the second entry", 0x150000, 0xA000, 1);
    lone(0xA000, 2); foreign("an entry for another slot", 0x150000, 0xA000, 0);
    fresh(T13); memset(F + DG_TABLE, 0xFF, 0x1000); od_at = 0x9000;           /* the table is somewhere else altogether */
    memset(F + 0xD000, 0x5C, 0x2000); F[0xB000] = 1; F[0xC000] = 2; lone(0x9000, 1); foreign("no table", 0x150000, 0x9000, 1);
    od_at = 0xF000; memset(F + 0x9000, 0x5C, 0x6000); lone(0xF000, 5); lone(0xB000, 1); F[0xB000 + 0x800] = 0; foreign("no table, a sector that only looks like it", 0x150000, 0xF000, 1);
    OK(!dead_at(0xB000), "the look-alike was written");
    lone(0xF000, 1); p32(0xF000 + 28, crc(1) ^ 1); foreign("no table, wrong checksum", 0x150000, 0, 0);
    od_at = 0x9000; memset(F + 0x9000, 0x5C, 0x7000); lone(0x9000, 7); lone(0xA000, 6); foreign("no table, two entries: the newer", 0x150000, 0x9000, 1);
    od_at = 0xD000;
}
static void t_keep(void)
{
    installed();
    OK(cuts("keep", KEEP, 7) >= 2, "keep writes nothing");
    OK(dg_keep(&O) == 0, "keep refused");
    int r = on(); OK(r == 2 && !in.once, "kept: full expected, got %d why %d", r, in.why);
    OK(dg_confirm(&O) == 0, "confirm");
    for (int i = 0; i < 50; i++) { r = on(); OK(r == 2, "start %d: %d", i, r); cuts("confirm", CONFIRM, 7); dg_confirm(&O); }
}
static void t_keep_refused(void)
{
    installed(); F[DG_FULL + 0x3000] ^= 1; OK(dg_keep(&O) != 0, "kept a damaged full firmware"); OK(on() == 0, "BlueRetro");
    installed(); F[DG_FACTORY] = 0; OK(dg_keep(&O) != 0, "kept without a BlueRetro to go back to");
    fresh(T13); updater(0); put_image(DG_FULL, DG_NAME_ONE, 0); OK(dg_keep(&O) != 0, "kept while the updater's entry still stands");
    fresh(T13); F[DG_TABLE + 0x20 * 4 + 5] ^= 1; put_image(DG_FULL, DG_NAME_ONE, 0); OK(dg_keep(&O) != 0, "kept on an unknown table");
}
static void t_back(void)
{
    kept(); on(); dg_confirm(&O);
    { int n = cuts("back", BACK, 7); OK(n == 1, "back takes one write, no erase: %d", n); }
    OK(dg_back(&O) == 0, "back"); for (int i = 0; i < 9; i++) OK(on() == 0, "back: BlueRetro expected");
    OK(dg_back(&O) == 0, "back a second time"); OK(on() == 0, "still BlueRetro");
    for (int round = 0; round < 5; round++) {                             /* again and again, over the first */
        updater(0); OK(on() == 1 && in.once, "round %d: first start again, why %d once %d", round, in.why, in.once);
        cuts("keep again", KEEP, 7); OK(dg_keep(&O) == 0, "round %d keep", round);
        OK(on() == 2, "round %d full", round); cuts("back again", BACK, 7); dg_back(&O); OK(on() == 0, "round %d back", round);
    }
    for (int round = 0; round < 3; round++) { updater(0); OK(on() == 1, "try %d", round); OK(on() == 0, "try %d ends in BlueRetro", round); }
}
static void t_old_label(void)
{   /* both entries empty when the owner keeps it: later BlueRetro's updater copies our label into its new entry. That is still a first start */
    for (int junk = 0; junk < 2; junk++) {
        fresh(T13); put_image(DG_FULL, DG_NAME_ONE, 0); if (junk) F[0xE100] = 0;
        OK(dg_keep(&O) == 0, "keep"); OK(on() == 2, "full"); OK(dg_back(&O) == 0, "back"); OK(on() == 0, "BlueRetro");
        updater(0); OK(on() == 1 && in.once, "junk %d: a new install counts as kept already", junk); OK(on() == 0, "junk %d: BlueRetro must return", junk);
    }
}
static void t_starts(void)
{
    static const int want[6] = { 2, 2, 2, 1, 1, 0 };
    for (int confirmed = 0; confirmed < 3; confirmed++) {
        kept(); for (int i = 0; i < confirmed; i++) { on(); dg_confirm(&O); }
        for (int i = 0; i < 6; i++) {
            cuts("a start", START, 7);
            int r = on(); OK(r == want[i], "power-on %d: %d instead of %d (why %d)", i + 1, r, want[i], in.why);
            if (i == 3) OK(in.why == DG_FAILED_STARTS, "why %d", in.why);
        }
        OK(on() == 0, "stays");
    }
    kept(); for (int i = 0; i < 5; i++) on();
    OK(dg_confirm(&O) == 0, "confirm"); OK(on() == 2, "a good start clears the count"); on(); on(); OK(on() == 1, "and it counts anew");
}
static void t_ask(void)
{
    kept(); on(); dg_confirm(&O); cuts("ask", ASK, 7); OK(dg_ask_door(&O) == 0, "ask");
    cuts("asked start", START, 7);
    OK(on() == 1 && in.why == DG_ASKED && !in.once, "asked for the Door, why %d", in.why); dg_confirm(&O); OK(on() == 2, "then the full one again");
    kept(); on(); dg_ask_door(&O); OK(dg_confirm(&O) == 0 && on() == 1 && in.why == DG_ASKED, "the start is noted as good after the Door was asked for: the request stays, why %d", in.why); dg_confirm(&O);
}
static void t_long(void)
{
    kept(); int bad = 0, tested = 0;
    for (int i = 0; i < 5000; i++) {
        if (i % 1024 > 1015 || i % 1024 < 6) { cuts("log turn", START, 7); tested++; }
        bad += on() != 2; bad += dg_confirm(&O) != 0;
    }
    OK(!bad, "%d of 5000 starts went elsewhere", bad); OK(tested > 40, "turns seen %d", tested);
    for (int lead = 1000; lead < 1030; lead++) {                          /* six quick ones across the turn of the log */
        kept(); for (int i = 0; i < lead; i++) { on(); dg_confirm(&O); }
        int n = 0; while (n < 9 && on() != 0) n++;
        OK(n == 5, "after %d starts: BlueRetro at quick power-on %d, not 6", lead, n + 1);
    }
    for (int s = 0; s < 40; s++) {                                        /* garbage where the counter should be */
        kept(); srand(s); for (int i = 0; i < 4096; i++) F[DG_COUNT + i] = s < 20 ? rand() : rand() | rand() | rand();
        OK(on() >= 0, "garbage"); promise("garbage counter", 7);
    }
}
static void t_refuse(void)
{
    fresh(T13); updater(0); updater(1); good_ota1 = 1; br_at = 0;         /* BlueRetro ran from ota_0, we landed in ota_1 */
    OK(cuts("landed in ota_1", START, 2) >= 1, "nothing written"); OK(boot() == 1, "test");
    { dg_go g = dg_start(&O, 0x210000, &in); OK(g == DG_GO_BLUERETRO && in.why == DG_SLOT_ODD, "ota_1: go %d why %d", g, in.why); OK(boot() == 0, "the BlueRetro in ota_0 returns, got %d", boot()); }
    fresh(T13); updater(0); updater(1); good_ota1 = 1; updater(0); br_at = 1;   /* BlueRetro ran from ota_1 */
    cuts("came from ota_1", START, 2);
    { dg_go g = dg_start(&O, DG_DOOR, &in); OK(g == DG_GO_BLUERETRO && in.why == DG_NOT_FACTORY, "from ota_1: go %d why %d", g, in.why); OK(boot() == 1, "the BlueRetro in ota_1 returns, got %d", boot()); }
    fresh(T13); F[DG_TABLE + 0x20 * 6 + 8] ^= 2; updater(0);              /* another table */
    { dg_go g = dg_start(&O, DG_DOOR, &in); OK(g == DG_GO_BLUERETRO && in.why == DG_TABLE_ODD, "table: go %d why %d", g, in.why); OK(boot() == -1, "BlueRetro returns"); }
    fresh(T13); memset(F + DG_TABLE, 0xFF, 0xC00); updater(0); memcpy(S0, F, sizeof F);
    { dg_go g = dg_start(&O, DG_DOOR, &in); OK(g == DG_GO_BLUERETRO && in.why == DG_TABLE_ODD, "no table: go %d why %d", g, in.why); OK(act() < 0, "the entry stands"); }
}
static void t_no_loop(void)
{
    fresh(T13); good_factory = 0; F[DG_FACTORY] = 0; memcpy(S0, F, sizeof F);
    OK(on() == 1 && in.why == DG_NO_ENTRY && in.once, "BlueRetro damaged, no entry: the Door must stay up, why %d", in.why);
    OK(!memcmp(S0, F, sizeof F), "and write nothing");
    kept(); good_factory = 0; F[DG_FACTORY] = 0; for (int i = 0; i < 12; i++) OK(on() > 0, "damaged BlueRetro: start %d must end somewhere", i);
    fresh(T13); updater(0); dead = 1; OK(on() == 1 && in.why == DG_WRITE_ERROR, "a chip that takes no writes: the Door, no endless restarts, why %d", in.why);
    kept(); on(); dead = 1; OK(on() == 1 && in.why == DG_WRITE_ERROR, "same when kept, why %d", in.why); OK(dg_back(&O) != 0, "back must say that it failed"); OK(dg_confirm(&O) != 0, "confirm too"); dead = 0;
    kept(); good_ota0 = 0; OK(on() == 0, "a damaged Door: the bootloader takes BlueRetro");
    kept(); F[DG_FULL + 0x5000] ^= 4; OK(on() == 1 && in.why == DG_NO_FULL, "a damaged full firmware: the Door, why %d", in.why); promise("damaged full", 7);
}
static void t_valid_state(void)
{
    OK(crc(1) == 0x4743989A, "the bootloader's checksum for entry 1 is a known number");   /* an entry somebody marked VALID can only be retired by an erase */
    fresh(T13); updater(0); p32(0xD000 + 24, 2); cuts("valid entry", START, 2); OK(on() == 1 && in.once, "Door once"); OK(on() == 0, "then BlueRetro");
}
static void t_image(void)
{
    dg_image m; const uint32_t lim = DG_NVS; installed(); uint32_t n = put_image(DG_FULL, DG_NAME_ONE, 0); memcpy(S0, F, sizeof F);
    #define CHK dg_image_check(&O, DG_FULL, lim, DG_NAME_ONE, &m)
    OK(CHK == 0, "a good image"); 
    OK(m.nram == 3 && m.entry == 0x40080010 && m.drom.to == 0x3F400020 && m.drom.at == DG_FULL + 0x20 && m.irom.to == 0x400D0020 && (m.irom.at & 0xFFFF) == 0x20 && m.end == DG_FULL + n,
       "fields: nram %d entry %x drom %x irom %x end %x want %x", m.nram, m.entry, m.drom.at, m.irom.at, m.end, DG_FULL + n);
    OK(dg_image_check(&O, DG_FULL, DG_FULL + n, DG_NAME_ONE, &m) == 0, "exactly up to the limit"); OK(dg_image_check(&O, DG_FULL, DG_FULL + n - 1, DG_NAME_ONE, &m) != 0, "one byte over the limit");
    OK(dg_image_check(&O, DG_FULL, lim, "aether-wifi-adaptor", &m) != 0, "another name"); OK(dg_image_check(&O, DG_FULL, lim, "aether-wifi-adapter-one-x", &m) != 0, "a longer name");
    { uint8_t *k = F + DG_FULL + 32 + 256, x = 0; for (int i = 0; i < 8; i++) { x ^= k[i]; k[i] = 0; } F[DG_FULL + n - 33] ^= x; }
    OK(CHK != 0, "our name without the mark: from before 0.1.2"); OK(dg_image_check(&O, DG_FULL, lim, NULL, &m) == 0, "and nothing else is wrong with it"); memcpy(F, S0, sizeof F);
    int miss = 0; for (uint32_t i = 0; i < n - 32; i += i < 64 ? 1 : 97) for (int b = 0; b < 8; b++) {
        if (i >= 2 && i < 4) continue;                                    /* flash mode and size: not ours to judge */
        if (i >= 8 && i < 23 && i != 12 && i != 13) continue;             /* pins, revision: the bootloader ignores them too */
        if (i >= 4 && i < 8) continue;                                    /* another entry inside IRAM looks as good: the digest finds it */
        if (i == 23 || (i >= 24 && i < 28)) continue;                     /* the address has its own checks below */
        F[DG_FULL + i] ^= 1 << b; if (CHK == 0) { miss++; if (miss < 5) printf("  not noticed: byte %x bit %d\n", i, b); } F[DG_FULL + i] ^= 1 << b; }
    OK(!miss, "%d flipped bits not noticed", miss);
    for (uint32_t cut = 0; cut < n - 32; cut += 4096) { memcpy(F, S0, sizeof F); memset(F + DG_FULL + cut, 0xFF, n - cut); OK(CHK != 0, "cut off at %x", cut); }
    static const uint32_t bad[] = { 0, 0x3FFAE270, 0x3FFAFFFC, 0x3FFDFF04, 0x3FFE0440, 0x40070000, 0x40078000, 0x4007FFFC, 0x4009FFF0, 0x400A0000, 0x3FF00000, 0x60000000, 0xFFFFFFF0 };
    uint32_t o = 24 + 8 + 0x8000 - 0x20;                                  /* the second segment's head; the address is not in the checksum */
    for (unsigned i = 1; i < sizeof bad / 4; i++) { memcpy(F, S0, sizeof F); p32(DG_FULL + o, bad[i]); OK(CHK != 0, "a segment to %08x", bad[i]); }
    static const uint32_t good[] = { 0x3FFB0000, 0x3FFDFF00, 0x40090000, 0x4009FF00, 0x50001000, 0x400C0000 };
    for (unsigned i = 0; i < sizeof good / 4; i++) { memcpy(F, S0, sizeof F); p32(DG_FULL + o, good[i]); OK(CHK == 0, "a segment to %08x is fine", good[i]); }
    memcpy(F, S0, sizeof F); p32(DG_FULL + 4, 0x400D0100); OK(CHK != 0, "entry in flash"); p32(DG_FULL + 4, 0x4009FFF0); OK(CHK != 0, "entry in empty RAM");
    memcpy(F, S0, sizeof F); p32(DG_FULL + 24, 0x3F410020); OK(CHK == 0, "a whole page further is fine"); p32(DG_FULL + 24, 0x3F400040); OK(CHK != 0, "pages that do not line up");
    memcpy(F, S0, sizeof F); p32(DG_FULL + 28, 0xFFFFFFF0); OK(CHK != 0, "a length that wraps"); p32(DG_FULL + 28, 0x7FE2); OK(CHK != 0, "an odd length");
    memcpy(F, S0, sizeof F); F[DG_FULL + 1] = 0; OK(CHK != 0, "no segments"); F[DG_FULL + 1] = 17; OK(CHK != 0, "17 segments");
    memcpy(F, S0, sizeof F); OK(put_image(DG_FULL, DG_NAME_ONE, 0x130000) && CHK != 0, "as large as to reach our settings");
}
static void t_gate(void)
{
    static const struct { uint32_t a, b; } door[] = { { 0xD000, 0xF000 }, { DG_FULL, DG_OWN_END } }, one[] = { { 0xD000, 0xF000 }, { DG_NVS, DG_OWN_END } };
    for (int w = 0; w < 2; w++) {
        for (uint32_t s = 0; s < 0x400000; s += 0x1000) { int want = 0; for (int i = 0; i < 2; i++) { uint32_t a = w ? one[i].a : door[i].a, b = w ? one[i].b : door[i].b; want |= s >= a && s < b; }
            OK(dg_gate(w, s, 0x1000) == want, "who %d sector %x", w, s); OK(dg_gate(w, s + 0xFFF, 1) == want, "who %d last byte of %x", w, s); }
        for (int i = 0; i < 2; i++) { uint32_t a = w ? one[i].a : door[i].a, b = w ? one[i].b : door[i].b;
            OK(dg_gate(w, a, b - a), "whole"); OK(!dg_gate(w, a - 1, 2), "from below"); OK(!dg_gate(w, b - 1, 2), "over the end"); OK(!dg_gate(w, a, b - a + 1), "one more"); OK(!dg_gate(w, a, 0xFFFFFFFF), "wraps"); OK(!dg_gate(w, a, 0u - a + 0x100), "wraps to 0x100"); }
        OK(!dg_gate(w, 0, 0x400000), "the whole chip"); OK(!dg_gate(w, 0xD000, 0x300000), "across BlueRetro"); OK(!dg_gate(w, 0xD000, 0), "nothing");
    }
}
/* ---- layouts nobody of us has seen: a BlueRetro put on with somebody else's table. A model of the bootloader that reads any table; our first program where
 * BlueRetro's updater puts it. The chip takes writes only where dg_hw.c allows them. BlueRetro must be back at the second power-on and stay ---- */
typedef struct { const char *what; uint32_t od, table, factory, slot[3]; int slots, runs, dirt, can; } layout;      /* runs: the slot BlueRetro runs from, -1 factory; can: whether the way back is promised */
static const layout *Y; static int y_blocked, y_erased, y_cut = -1, y_how, y_n;
void dg_md5(const void *p, uint32_t n, uint8_t out[16]);
static int y_valid(int i) { uint32_t a = Y->od + i * 0x1000, st = g32(a + 24); return g32(a) != 0xFFFFFFFF && st != 3 && st != 4 && g32(a + 28) == crc(g32(a)); }
static int y_act(void) { int a = y_valid(0), b = y_valid(1); return a && b ? g32(Y->od + 0x1000) > g32(Y->od) : a ? 0 : b ? 1 : -1; }
static int y_boot(void) { int a = y_act(); return a < 0 ? (Y->factory ? -1 : 0) : (int)((g32(Y->od + a * 0x1000) - 1) % Y->slots); }
static int y_rd(uint32_t a, void *p, uint32_t n) { if (a + n > sizeof F) return 1; memcpy(p, F + a, n); return 0; }
static int y_ok(uint32_t a, uint32_t n) { return (a >= 0x9000 && a + n <= DG_OWN_END) || (dg_far != DG_FAR_NONE && ((a == dg_far + 24 && n == 4) || (a == dg_far && n == DG_SECTOR))); }      /* as dg_hw.c */
static int y_wr(uint32_t a, const void *p, uint32_t n) { const uint8_t *q = p; int cut = y_n++ == y_cut; if (!y_ok(a, n)) { y_blocked++; return 1; } for (uint32_t i = 0; i < n && !(cut && (y_how == 0 || (y_how == 1 && i >= n / 2))); i++) F[a + i] &= cut && y_how == 2 ? q[i] | 0x55 : q[i]; if (cut) longjmp(power, 1); return 0; }
static int y_er(uint32_t a) { int cut = y_n++ == y_cut; if (!y_ok(a, DG_SECTOR)) { y_blocked++; return 1; } y_erased++; for (uint32_t i = 0; i < DG_SECTOR && !(cut && (y_how == 0 || (y_how == 1 && i >= DG_SECTOR / 2))); i++) F[a + i] |= cut && y_how == 2 ? 0x55 : 0xFF; if (cut) longjmp(power, 1); return 0; }
static void y_row(int *i, uint32_t type, uint32_t sub, uint32_t at, uint32_t n) { uint32_t a = Y->table + 32 * (*i)++; p32(a, 0x50AA | type << 16 | sub << 24); p32(a + 4, at); p32(a + 8, n); memset(F + a + 12, 0, 20); }
static void y_choose(int slot)
{
    int a = y_act(), t = a < 0 ? 0 : !a; uint32_t q = slot + 1, base = Y->od + t * 0x1000;
    if (a >= 0) while (q <= g32(Y->od + a * 0x1000)) q += Y->slots;
    memset(F + base, 0xFF, 0x1000); p32(base, q); p32(base + 28, crc(q));
}
static const dg_ops yo = { y_rd, y_wr, y_er };
static const layout all[] = {
        { "the usual one",                                   0xD000,   0x8000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 0, 1 },
        { "usual, rubbish in both start entries",            0xD000,   0x8000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 1, 1 },
        { "usual, updated once",                             0xD000,   0x8000, 0x10000, { 0x110000, 0x210000 }, 2,  0, 0, 1 },
        { "usual, updated twice",                            0xD000,   0x8000, 0x10000, { 0x110000, 0x210000 }, 2,  1, 0, 1 },
        { "start entries at 0x9000",                         0x9000,   0x8000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 0, 1 },
        { "start entries at 0x9000, rubbish in them",        0x9000,   0x8000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 1, 1 },
        { "start entries behind the programs",               0x310000, 0x8000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 0, 1 },
        { "start entries in BlueRetro's settings",           0x3F0000, 0x8000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 0, 1 },
        { "two places, no factory one, runs from the first", 0xD000,   0x8000, 0,       { 0x10000, 0x1F0000 },  2,  0, 0, 1 },
        { "two places, no factory one, runs from the second",0xD000,   0x8000, 0,       { 0x10000, 0x1F0000 },  2,  1, 0, 1 },
        { "three places",                                    0xD000,   0x8000, 0x10000, { 0x110000, 0x1B0000, 0x250000 }, 3, 1, 0, 1 },
        { "programs 64 KB further on",                       0xE000,   0x8000, 0x20000, { 0x120000, 0x220000 }, 2, -1, 0, 1 },
        { "table at 0xA000",                                 0xD000,   0xA000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 0, 1 },
        { "table at 0xA000, entries elsewhere",              0xF000,   0xA000, 0x20000, { 0x120000, 0x220000 }, 2, -1, 0, 1 },
        { "table at 0xA000, updated once",                   0xB000,   0xA000, 0x10000, { 0x110000, 0x210000 }, 2,  0, 0, 1 },
        { "table at 0xA000, entries behind the programs",    0x310000, 0xA000, 0x10000, { 0x110000, 0x210000 }, 2, -1, 0, 1 },
};
static void y_table(uint32_t at, const layout *l)
{
    const layout *was = Y; layout m = *l; int i = 0; m.table = at; Y = &m; memset(F + at, 0xFF, 0x1000);
    y_row(&i, 1, 0, l->od, 0x2000); if (l->factory) y_row(&i, 0, 0, l->factory, l->slots == 3 || l->factory == 0x20000 ? 0xA0000 : 0x100000);
    for (int s = 0; s < l->slots; s++) y_row(&i, 0, 0x10 + s, l->slot[s], l->slots == 3 || l->factory == 0x20000 ? 0xA0000 : 0x100000);
    memset(F + at + 32 * i, 0xFF, 32); F[at + 32 * i] = F[at + 32 * i + 1] = 0xEB; dg_md5(F + at, 32 * i, F + at + 32 * i + 16); Y = was;
}
/* the chip with that layout, BlueRetro in it, its settings full, and our first program where the updater puts it. Returns its place */
static int y_fresh(const layout *l)
{
    Y = l; memset(F, 0xFF, sizeof F); for (uint32_t a = DG_OWN_END; a < sizeof F; a++) F[a] = (uint8_t)(a * 7 >> 3);
    memset(F + l->od, 0xFF, 0x2000); y_table(l->table, l); if (l->od == 0xD000 && l->table == 0x8000 && l->factory && l->slots == 2) memcpy(F + DG_TABLE, T13, 0xC00);
    for (uint32_t a = 0; l->dirt && a < 0x2000; a++) F[l->od + a] = (uint8_t)(a * 31 >> 2);
    for (int s = 0; s <= l->runs; s++) y_choose(s);
    int lands = l->runs < 0 ? 0 : (l->runs + 1) % l->slots; y_choose(lands); y_cut = -1; y_blocked = y_erased = 0; return lands;
}
/* one power-on: 0 BlueRetro, 1 our program */
static int y_on(int lands) { for (int n = 0; n < 4; n++) { int b = y_boot(); if (b != lands) return 0; if (dg_start(&yo, Y->slot[b], &in) != DG_GO_BLUERETRO) return 1; } return 2; }
/* everything but the two start entries */
static int y_else(const uint8_t *was) { for (uint32_t a = 0; a < sizeof F; a++) if (F[a] != was[a] && !(a >= Y->od && a < Y->od + 0x2000)) return 1; return 0; }
static void t_layouts(void)
{
    uint8_t d[16]; for (int i = 0; i < 95; i++) if (T13[32 * i] == 0xEB) { dg_md5(T13, 32 * i, d); OK(!memcmp(d, T13 + 32 * i + 16, 16), "the sum of BlueRetro's own table"); i = 95; } else OK(i < 20, "no sum");
    for (unsigned k = 0; k < sizeof all / sizeof *all; k++) {
        const layout *l = &all[k]; volatile int lands = y_fresh(l); int back = 0; memcpy(S0, F, sizeof F);
        for (int p = 1; p <= 4; p++) { int r = y_on(lands); back += r == 0 || (p == 1 && r == 1); }        /* the first start may be ours */
        printf("  %-52s %s\n", l->what, back == 4 ? "BlueRetro is back" : "STAYS WITH US");
        OK((back == 4) == l->can, "%s: back %d, expected %d", l->what, back, l->can); OK(!y_else(S0), "%s: something else changed", l->what); OK(!y_blocked, "%s: %d writes where none may be", l->what, y_blocked);
        for (volatile int st = -1; st <= 2; st++) {      /* the entry's state as anybody may have left it; VALID (2) takes no mark, only an erase */
            memcpy(F, S0, sizeof F); int a = y_act(); uint32_t at = l->od + a * 0x1000; p32(at + 24, st); memcpy(S1, F, sizeof F); y_n = 0; y_on(lands); int n = y_n;
            for (volatile int c = 0; c < n; c++) for (y_how = 0; y_how < 4; y_how++) {
                memcpy(F, S1, sizeof F); y_n = 0; y_cut = c; if (!setjmp(power)) y_on(lands); y_cut = -1; y_on(lands);
                OK(y_on(lands) == 0 && y_on(lands) == 0, "%s: state %d, cut at %d how %d: BlueRetro isn't back", l->what, st, c, y_how); OK(!y_else(S1), "%s: cut: something else changed", l->what);
            }
        }
    }
    /* outside the usual range: no erase when there is anything else in that sector */
    for (int other = 0; other < 2; other++) { int lands = y_fresh(&all[7]); uint32_t at = Y->od + y_act() * 0x1000; p32(at + 24, 2); if (other) F[at + 0x800] = 0x12; memcpy(S0, F, sizeof F); int r = y_on(lands);
        if (other) OK(r == 1 && in.why == DG_WRITE_ERROR && !y_erased && !memcmp(S0, F, sizeof F), "a sector with something else in it: r %d why %d erased %d", r, in.why, y_erased); else OK(y_on(lands) == 0 && y_erased == 1, "a sector with only the entry may be erased"); }
    /* an entry that is not the one that started us: nothing is written */
    for (int how = 0; how < 3; how++) { int lands = y_fresh(&all[15]); uint32_t at = Y->od + y_act() * 0x1000; if (how == 0) p32(at + 28, 1); if (how == 1) { p32(at, 2); p32(at + 28, crc(2)); } if (how == 2) F[Y->table + 5] ^= 1; (void)lands; memcpy(S0, F, sizeof F);
        dg_go g = dg_start(&yo, Y->slot[0], &in); OK(g == DG_GO_DOOR && !memcmp(S0, F, sizeof F), "not our entry (%d): go %d, %s", how, g, memcmp(S0, F, sizeof F) ? "WRITTEN" : "nothing written"); }
    /* two sound tables: the one whose entry started us; when both fit, nothing and it is said */
    for (int both = 0; both < 2; both++) {
        y_fresh(&all[15]); layout two = all[15]; two.od = 0x3E0000; y_table(0xC000, &two); memset(F + two.od, 0xFF, 0x2000); p32(two.od, both ? 1 : 2); p32(two.od + 28, crc(both ? 1 : 2)); memcpy(S0, F, sizeof F);
        dg_go g = dg_start(&yo, Y->slot[0], &in);
        if (both) OK(g == DG_GO_DOOR && in.why == DG_TABLES_TWO && !memcmp(S0, F, sizeof F), "two that fit: go %d why %d", g, in.why); else OK(g == DG_GO_BLUERETRO && !y_else(S0) && y_act() < 0, "the one that fits: go %d why %d", g, in.why);
    }
}
/* BlueRetro's own programs as released: each must pass as something to go back to, and must not pass when damaged */
static void t_real(int n, char **v)
{
    dg_image m; uint32_t len;
    for (int i = 0; i < n; i++) {
        FILE *f = fopen(v[i], "rb"); fresh(T13); memset(F + DG_FACTORY, 0xFF, DG_DOOR - DG_FACTORY);
        if (!f || !(len = fread(F + DG_FACTORY, 1, DG_DOOR - DG_FACTORY, f))) { OK(0, "cannot read %s", v[i]); continue; }
        fclose(f); OK(dg_image_check(&O, DG_FACTORY, DG_DOOR, NULL, &m) == 0, "%s refused", v[i]); OK(m.end == DG_FACTORY + len, "%s: end %x, file %x", v[i], m.end, len);
        F[DG_FACTORY + len / 2] ^= 8; OK(dg_image_check(&O, DG_FACTORY, DG_DOOR, NULL, &m) != 0, "%s damaged and not noticed", v[i]);
    }
    printf("%d real BlueRetro programs\n", n);
}
int main(int c, char **v)
{
    for (int i = 0; i < 2; i++) { FILE *f = c > 2 ? fopen(v[i + 1], "rb") : 0; if (!f || fread(i ? T12 : T13, 1, 0xC00, f) != 0xC00) { puts("no table"); return 2; } fclose(f); }
    struct { const char *n; void (*f)(void); } t[] = { { "first start", t_first }, { "short path", t_short }, { "foreign", t_foreign }, { "keep", t_keep }, { "keep refused", t_keep_refused }, { "back", t_back }, { "old label", t_old_label }, { "starts", t_starts },
        { "ask", t_ask }, { "long", t_long }, { "refuse", t_refuse }, { "no loop", t_no_loop }, { "valid state", t_valid_state }, { "image", t_image }, { "gate", t_gate }, { "layouts", t_layouts } };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) { int a = fails; t[i].f(); printf("%-14s %s\n", t[i].n, fails == a ? "ok" : "FAILED"); }
    t_real(c - 3, v + 3);
    OK(!outside, "%d accesses outside our own places", outside);
    printf("%d checks, %d failed\n", checks, fails); return fails != 0;
}
