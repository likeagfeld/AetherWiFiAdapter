/* SPDX-License-Identifier: GPL-3.0-only
 * aw_wire.c (+ aw_frame.c, aw_modem.c) against SATURNET 0.7.1's own enlace2.h and modem.h, compiled here
 * unchanged: the same looks at the cable go to both; every write to the two answer lines (which line, which
 * level, in which order, with the 4 us wait between them), every counter and the modem's state are compared
 * after every look. The console is a model of a disc's library (start, clock, data, its turns), also with
 * broken, stopped, restarted and disturbed frames, and plain noise on the two lines.
 * Then the two links on one plug (aw_share.c with the firmware's aw_link.c): what each opening does to the
 * other, and the shapes of the exchanges of an emulator run (lengths and times; those logs hold no bytes).
 *   test_wire.exe [report files of the emulator's adapter ...]        PC only. */
#include "ref_shim.hpp"
#include <vector>
#define P_RET 5      /* saturnet_071.ino:27-28, the adapter board */
#define P_ACK 3
static std::vector<int> ops_ref, ops_ours;
static void poner(int p, int v) { ops_ref.push_back((p == P_RET ? 0x100 : 0x200) | (v ? 1 : 0)); }
static void delayMicroseconds(int us) { ops_ref.push_back(0x400 | us); }
#ifndef REF_MODEM_H
#define REF_MODEM_H "../../saturnet/upstream/saturnet_071/modem.h"
#endif
#ifndef REF_WIRE_H
#define REF_WIRE_H "../../saturnet/upstream/saturnet_071/enlace2.h"
#endif
#include REF_MODEM_H
static bool esperoYo() { return !strcmp(mNumero, "0") || !strcmp(mNumero, "00") || !strcmp(mNumero, "000") || (mNumero[0] == '#' && mNumero[1] == '0' && strlen(mNumero) == 5); }
#include REF_WIRE_H
extern "C" {
#include "../aw_share.h"
#include "aw_crc8.h"
}
#include <cstdlib>

static int fails, checks;
#define OK(c) do { checks++; if (!(c)) { fails++; if (fails < 30) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static aw_modem_t M;
static aw_frame_t F;
static aw_wire_t W;
static aw_link_t LK, LK2;   /* LK2: our link given every edge with no sharing rule, to count what it hears */
static aw_share_t SH;
static uint32_t now;
static uint64_t looks, differs, all_good, all_bad;
static int with_ref = 1, through_share = 0;
static int line_ret = 1, line_ack = 1, cur_c = 1, cur_d = 1;
static uint32_t ticks;      /* aw_link's clock, 1 tick = 1 us here */

static void compare(int c, int d)
{
    if (ops_ref != ops_ours || e2Inicios != W.starts || e2CambiosTH != W.th_edges || e2CambiosTR != W.tr_edges ||
        mMalas != F.bad || mTramas != F.frames || (int)e2Abierto != W.open || (int)e2Suelta != W.loose) {
        differs++;
        fails++;
        if (fails < 30) {
            printf("FAIL: look %llu (TH %d TR %d, t %u): writes", (unsigned long long)looks, c, d, (unsigned)now);
            for (int o : ops_ref) printf(" %03X", o);
            printf(" /");
            for (int o : ops_ours) printf(" %03X", o);
            printf("; starts %u/%u, bad %u/%u, frames %u/%u, open %d/%d, loose %d/%d\n", (unsigned)e2Inicios, (unsigned)W.starts,
                   (unsigned)mMalas, (unsigned)F.bad, (unsigned)mTramas, (unsigned)F.frames, (int)e2Abierto, W.open, (int)e2Suelta, W.loose);
        }
    }
}
static void ours_ops(int r)
{
    ops_ours.clear();
    if ((r & 3) == AW_WIRE_REST) { ops_ours.push_back(0x101); ops_ours.push_back(0x201); }
    if ((r & 3) == AW_WIRE_BIT) { ops_ours.push_back(0x100 | W.ret); ops_ours.push_back(0x400 | AW_WIRE_SETTLE_US); ops_ours.push_back(0x200 | W.ack); }
    line_ret = W.ret; line_ack = W.ack;
}
/* one look at the cable by both */
static uint32_t marks2;
static void look(int c, int d)
{
    int r, moved;

    /* a first byte 3C is the new kind of frame, which SATURNET refuses and we take (test_head.c): beside SATURNET random bits never make one */
    if (with_ref && W.open && c != cur_c && W.bits == 7 && !F.n && (uint8_t)(W.in << 1 | (d != 0)) == AW_FRAME_MARK2) { d = !d; marks2++; }
    moved = c != cur_c || d != cur_d;

    looks++;
    ref_now = now;
    if (through_share) {
        r = moved ? aw_share_edge(&SH, now, c, d) : aw_share_idle(&SH, now, ticks, c, d);
    } else {
        r = aw_wire_look(&W, &F, &M, now, c, d);
    }
    if (moved) (void)aw_link_on_inputs(&LK2, c, d);
    cur_c = c; cur_d = d;
    ours_ops(r);
    if (through_share) { checks++; if (LK.awake && aw_wire_busy(&W)) { fails++; if (fails < 30) printf("FAIL: both links had the lines at look %llu\n", (unsigned long long)looks); } }
    if (with_ref) {
        ops_ref.clear();
        bool was = e2Abierto;
        e2Mira(c, d);
        if (was && !e2Abierto) e2Bajadas = 0;   /* the one step where ours is not his: aw_wire.c, close_it (tests/test_ahead.c, given up) */
        checks++;
        compare(c, d);
    }
}
static void pass_ms(uint32_t ms) { for (uint32_t i = 0; i < ms; i++) { now++; ticks += 1000; look(cur_c, cur_d); } }

/* ---- the console's library, as a disc has it: its turn, the adapter's last turn taken, what waits to go */
struct Con {
    uint8_t tseq = 0, rseq = 0, out[16];
    int nout = 0, listo = 0, clk = 1;
    std::string rx;
    int good = 0, failed = 0;
};
static Con K;
static int cut_at;           /* where a frame stops half-way; 0 = by chance, which may lie behind its end */
static uint32_t slow_ms;    /* a pause before every byte of a frame */
static int octet(Con &k, int s, int stop_at_bit)
{
    int r = 0;
    for (int b = 0; b < 8; b++, s <<= 1) {
        int d = (s & 0x80) ? 1 : 0;
        if (b == stop_at_bit) return -2;
        look(k.clk, d);
        k.clk ^= 1;
        look(k.clk, d);
        if (line_ack != k.clk) return -1;            /* a real library waits here, then gives up */
        r = r << 1 | line_ret;
    }
    return r;
}
/* how: 0 good, 1 broken check word, 2 broken header, 3 wrong mark, 4 stops half-way (bit `cut`),
 * 5 two extra moves of TR with TH high inside the frame; falls: how many times TR falls at the start */
static int visit(Con &k, int how, int falls, int flags_or)
{
    uint8_t in[22];
    int L = 0, n = k.nout, ctl = k.tseq | k.rseq >> 1 | (k.listo ? 1 : 3) | flags_or;
    int total, cut = how == 4 ? cut_at ? cut_at : rand() % 300 : how == 6 ? 2 + rand() % 44 : -1, bitno = 0;
    uint16_t cs;
    uint8_t up[22];

    k.clk = 1;
    look(1, 1);
    for (int i = 2 * falls; i; i--) look(1, i & 1);
    if (line_ack != 1) { k.failed++; return 0; }
    memset(up, 0, sizeof up);
    up[0] = how == 3 ? 0x3D : 0xC3; up[1] = (uint8_t)ctl; up[2] = (uint8_t)n; up[3] = (uint8_t)~(ctl ^ n);
    if (how == 2) up[3] ^= 0x10;
    memcpy(up + 4, k.out, (size_t)n);
    cs = crc16(up, 4 + n);
    if (how == 1) cs ^= 0x0100;
    total = 6;
    for (int i = 0; i < total; i++) {
        int s, r;
        if (i >= 4) { s = i >= L + 4 ? (i == L + 4 ? cs >> 8 : cs & 255) : up[i]; } else s = up[i];
        if (how == 5 && i == 2 && k.clk == 1) { look(1, !cur_d); look(1, !cur_d); }
        if (slow_ms) pass_ms(slow_ms);
        r = octet(k, s & 255, cut >= 0 && cut / 8 == i ? cut % 8 : -1);
        bitno += 8;
        if (r < 0) { look(1, 1); k.failed++; return 0; }
        in[i] = (uint8_t)r;
        if (i == 3) {
            if (in[0] != 0x5A || (uint8_t)~(in[1] ^ in[2]) != in[3] || in[2] > 16) { look(1, 1); k.failed++; return 0; }
            L = in[2] > n ? in[2] : n;
            total = L + 6;
        }
    }
    look(1, 1);
    if (crc16(in, 4 + in[2]) != (uint16_t)(in[L + 4] << 8 | in[L + 5])) { k.failed++; return 0; }
    k.good++;
    if (!k.listo) { k.listo = in[1] & 2; return 1; }
    if (n && ((in[1] << 1) & 0x80) == k.tseq) { k.nout = 0; k.tseq ^= 0x80; }
    if (in[2] && (in[1] & 0x80) != k.rseq) { k.rx.append((const char *)in + 4, in[2]); k.rseq ^= 0x80; }
    return 1;
}
static void say(Con &k, const char *s, int falls)
{
    size_t n = strlen(s), i = 0;
    int tries = 0;
    while (i < n && tries < 50) {
        if (!k.nout) { k.nout = (int)(n - i < 16 ? n - i : 16); memcpy(k.out, s + i, (size_t)k.nout); i += (size_t)k.nout; }
        now += 2; ticks += 2000;
        visit(k, 0, falls, 0);
        tries++;
    }
    for (tries = 0; k.nout && tries < 10; tries++) { now += 2; ticks += 2000; visit(k, 0, falls, 0); }
}
static void idle(Con &k, int n, int falls) { for (int i = 0; i < n; i++) { now += 5; ticks += 5000; visit(k, 0, falls, 0); } }

static void net_up() { aw_modem_net_up(&M); aSaturn.l = aSaturn.e; aServidor.l = aServidor.e; mCuelga = false; mEnlace = CONECTADO; }
static void net_cut() { aw_modem_net_cut(&M); mEnlace = CORTADO; }
static void net_put(const char *s) { aw_modem_net_put(&M, (const uint8_t *)s, (unsigned)strlen(s)); for (const char *p = s; *p; p++) aSaturn.mete((uint8_t)*p); }
static std::string net_take() { std::string a, b; uint8_t o[16]; unsigned n; while ((n = aw_modem_net_get(&M, o, 16)) > 0) a.append((const char *)o, n); while (aServidor.hay()) b += (char)aServidor.saca(); checks++; if (a != b) { fails++; if (fails < 30) printf("FAIL: bytes for the network differ (%zu/%zu)\n", a.size(), b.size()); } return a; }
static void same(int line)
{
    checks++;
    if ((int)mPortadora != aw_modem_carrier(&M) || (bool)M.dialled != (bool)mMarcado || M.calls != mLlamada ||
        (bool)M.hang != (bool)mCuelga || strcmp(M.number, mNumero) || F.frames != mTramas || F.bad + 0 != mMalas || F.pend_n != mPendN) {
        fails++;
        if (fails < 30) printf("FAIL line %d: the modems differ: carrier %d/%d, dialled %d/%d, calls %u/%u, hang %d/%d, frames %u/%u, bad %u/%u\n", line,
                               aw_modem_carrier(&M), (int)mPortadora, M.dialled, (int)mMarcado, (unsigned)M.calls, (unsigned)mLlamada, M.hang, (int)mCuelga,
                               (unsigned)F.frames, (unsigned)mTramas, (unsigned)F.bad, (unsigned)mMalas);
    }
}
#define SAME() same(__LINE__)
static void start()
{
    all_good += F.frames; all_bad += F.bad;
    now += 100000; ticks += 100000000u;
    aw_modem_init(&M); M.mode = AW_MODEM_AS_SATURNET; M.quirks = 0; aw_frame_init(&F); aw_wire_init(&W);
    aw_link_init(&LK, 1, 1, 1); { aw_link_stats_t keep = LK2.stats; aw_link_init(&LK2, 1, 1, 1); LK2.stats = keep; } aw_share_init(&SH, &LK, &W, &F, &M);
    mPendN = 0; mSeq = 0x80; mVisto = 0x80; mSigue = false; mNuevo = true; mPortadora = false; mEco = true;
    mE = mL = 0; mLinea = ""; mUltimo = 0; mMarcado = false; mCorta = false; mCuando = 0; mLlamada = 0; mTramas = 0; mMalas = 0; mVista = 0;
    memset(mNumero, 0, sizeof mNumero); mEnlace = COLGADO; mCuelga = false; mSuena = false; mDatos = false; mMas = 0;
    aSaturn.e = aSaturn.l = 0; aServidor.e = aServidor.l = 0;
    e2Abierto = false; e2Suelta = false; e2Reloj = 1; e2Dato = 1; e2Bajadas = 0; e2Bits = 0; e2N = 0; e2Dentro = e2Fuera = 0; e2T = 0;
    e2Inicios = 0; e2CambiosTH = 0; e2CambiosTR = 0;
    mPrepara();                                  /* saturnet_071.ino:469 */
    K = Con(); cur_c = cur_d = 1; line_ret = line_ack = 1;
}

/* ---- our own link's console, as firmware/tests/test_link.c steps it: 5 us a step */
static int our_th = 1, our_tr = 1;
static void our_step(int bit)
{
    if (bit) our_tr ^= 1; else our_th ^= 1;
    ticks += 100; if ((ticks / 1000) != ((ticks - 100) / 1000)) now++;
    look(our_th, our_tr);
}
/* one frame of our link as firmware/tests/test_link.c sends it; spoil: a wrong check byte. Returns the
 * adapter's verdict on the up frame: 1 taken, 0 refused, -1 neither. */
static int our_frame(uint8_t header, const uint8_t *pl, unsigned n, int spoil)
{
    uint8_t ub[3 + AW_UP_MAX], db[3 + AW_DOWN_MAX + 2], v0, v1;
    unsigned lup = 3 + n, ldown = 3, i;

    ub[0] = header; ub[1] = (uint8_t)n;
    if (n) memcpy(ub + 2, pl, n);
    ub[lup - 1] = (uint8_t)(aw_crc8(0, ub, lup - 1) ^ (spoil ? 0x40 : 0));
    memset(db, 0, sizeof db);
    for (i = 0; i < 8 * lup || i < 8 + 2 * ldown; i++) {
        uint8_t nb;
        our_step(i < 8 * lup ? (ub[i >> 3] >> (7 - (i & 7))) & 1 : 0);
        nb = LK.out.d;
        if (i < 8) continue;
        if (((i - 8) >> 1) < sizeof db) db[(i - 8) >> 1] |= (uint8_t)((i & 1) ? nb : nb << 4);
        if (i == 11) ldown = 3 + (db[1] <= AW_DOWN_MAX ? db[1] : 0);
    }
    our_step(1); v0 = LK.out.d;
    our_step(0); v1 = LK.out.d;
    return (v0 == 0xA && v1 == 0x5) ? 1 : (v0 == 0x5 && v1 == 0xA) ? 0 : -1;
}
static void our_knock() { for (int i = 31; i >= 0; i--) our_step((int)((AW_KNOCK_WORD >> i) & 1)); }
static void quiet_us(uint32_t us) { for (uint32_t t = 0; t < us; t += 100) { ticks += 100; if ((ticks / 1000) != ((ticks - 100) / 1000)) now++; look(cur_c, cur_d); } }

int main(int argc, char **argv)
{
    static const char *const words[] = {"AT\r", "ATE0\r", "ATD#101#\r", "ATDT#014#\r", "ATA\r", "ATH\r", "+++", "x", "0123456789abcdef", "ATZ\r", "data!"};

    /* 1. a command and its answer over the cable, with 3, 4 and 5 falls at the start (SATURNET's rule is 3;
     * a library that makes 4 or 5 must not open a second frame with the later ones) */
    for (int falls = 3; falls <= 5; falls++) {
        start();
        idle(K, 2, falls);
        OK(K.listo && K.good == 2);
        say(K, "AT\r", falls); idle(K, 3, falls);
        OK(K.rx == "AT\r\r\nOK\r\n");
        OK(W.starts == (uint32_t)K.good && K.failed == 0 && F.bad == 0 && W.empty == 0 && W.marks == 0);
        pass_ms(8);
        OK(W.ret == 1 && W.ack == 1 && !aw_wire_busy(&W));
        SAME();
    }
    /* 2 falls open nothing; the lines stay at rest */
    start();
    for (int i = 0; i < 50; i++) { look(1, 0); look(1, 1); look(1, 0); look(1, 1); look(0, 1); look(1, 1); }
    OK(W.starts == 0 && W.ret == 1 && W.ack == 1);
    /* falls with TH low open nothing */
    look(0, 1); for (int i = 0; i < 20; i++) look(0, i & 1);
    OK(W.starts == 0);
    look(1, 1);

    /* 2. the two answer lines during a frame and after it: the last levels stay for more than 5 ms, then rest */
    start();
    idle(K, 2, 4);
    visit(K, 0, 4, 0);
    { int r = W.ret, a = W.ack; pass_ms(5); OK(W.ret == r && W.ack == a && W.loose); pass_ms(1); OK(W.ret == 1 && W.ack == 1 && !W.loose); }
    /* a frame that stops: closed after more than 300 ms, counted bad once, the next one is good */
    { uint32_t bad = F.bad; int good = K.good;
      cut_at = 41; visit(K, 4, 4, 0); cut_at = 0; pass_ms(300); OK(W.open); pass_ms(2); OK(!W.open && F.bad == bad + 1);
      idle(K, 2, 4); OK(K.good == good + 2 && F.bad == bad + 1); }
    /* a slow frame: 250 ms before every byte, so 1.5 s and more in all; the 300 ms count from the last byte */
    { int good = K.good; uint32_t bad = F.bad; slow_ms = 250; visit(K, 0, 4, 0); slow_ms = 0; OK(K.good == good + 1 && F.bad == bad); }
    /* an opening with nothing after it: closed, counted as empty and not as a bad frame */
    { uint32_t bad = F.bad; look(1, 0); look(1, 1); look(1, 0); look(1, 1); look(1, 0); look(1, 1); OK(W.open); pass_ms(302); OK(!W.open && W.empty == 1 && F.bad == bad); }
    SAME();

    /* 3. random sessions: commands, data both ways, broken and disturbed frames, pauses */
    srand(20261226);
    for (int s = 0; s < 200 && fails < 25; s++) {
        int falls = 3 + s % 3;
        start();
        for (int i = 0; i < 200; i++) {
            int r = rand() % 100;
            now += (uint32_t)(rand() % 12); ticks += 12000;
            if (r < 36) say(K, words[rand() % 11], falls);
            else if (r < 50) { const char *w = words[rand() % 11]; if (!K.nout) { K.nout = (int)strlen(w); memcpy(K.out, w, (size_t)K.nout); } visit(K, 1 + rand() % 5, falls, 0); }
            else if (r < 56) net_up();
            else if (r < 60) net_cut();
            else if (r < 70) { if (aw_modem_net_room(&M) >= 13 && aSaturn.cabe() >= 13) net_put("from the peer"); }
            else if (r < 73) { K.listo = 0; K.tseq = K.rseq = 0; K.nout = 0; }           /* the console loaded its program again */
            else if (r < 76) visit(K, 0, falls, 4);                                      /* another program carries on */
            else if (r < 90) idle(K, 1 + rand() % 6, falls);
            else if (r < 96) pass_ms((uint32_t)(rand() % 12));
            else { pass_ms(290 + (uint32_t)(rand() % 30)); }
            net_take();
        }
        idle(K, 30, falls);
        SAME();
    }
    OK(LK2.stats.knocks == 0 && LK2.awake == 0);
    printf("test_wire sessions: %llu looks compared, %llu differ; frames so far %llu good, %llu bad; our link, given every one of those edges with no sharing rule: %u edges, %u knocks\n", (unsigned long long)looks, (unsigned long long)differs, (unsigned long long)(all_good + F.frames), (unsigned long long)(all_bad + F.bad), (unsigned)LK2.stats.quiet_edges, (unsigned)LK2.stats.knocks);

    /* 4. plain noise on the two lines, with and without time going by */
    { uint64_t l0 = looks; uint32_t st = 0;
      start();
      for (int i = 0; i < 3000000 && fails < 25; i++) {
          int r = rand();
          if ((r & 0xFF) == 0) now += (uint32_t)(rand() % 400);
          else if ((r & 0x1F) == 0) now++;
          int c = (r >> 8) % 5 ? cur_c : !cur_c, d = (r >> 12) % 3 ? cur_d : !cur_d;
          look(c, d);
      }
      st = W.starts;
      OK(marks2 > 0);
      SAME();
      printf("test_wire noise: %llu looks compared, %u frames opened by it, %u closed empty, %u with a wrong mark, %u times our second mark turned away\n", (unsigned long long)(looks - l0), (unsigned)st, (unsigned)W.empty, (unsigned)W.marks, (unsigned)marks2); }

    /* 5. two links on one plug */
    /* 5a. our knock, from every pair of starting levels, after TH-only edges (a console reading the port):
     * SATURNET's code and ours open nothing. Then our link awake and stepping without the sharing rule: how
     * many frames SATURNET's code would open (why the rule exists). */
    { uint32_t opened = 0;
      for (int lv = 0; lv < 4; lv++) {
          start();
          our_th = lv & 1; our_tr = lv >> 1; look(our_th, our_tr);
          for (int i = 0; i < 40; i++) our_step(0);
          { uint32_t s0 = e2Inicios;
            for (int rep = 0; rep < 3; rep++) { our_knock(); quiet_us(6000); }
            OK(e2Inicios == s0 && W.starts == s0 && !W.open); }
          for (int i = 0; i < 20000; i++) { our_step(rand() & 1); if ((i & 63) == 0) quiet_us(3000); }
          opened += e2Inicios;
      }
      printf("test_wire: our link's steps given to SATURNET's code with no sharing rule: %u frames opened in 80000 steps\n", (unsigned)opened);
    }
    /* 5b. SATURNET's frames, through the sharing rule: our link never wakes; the looks still equal upstream's */
    through_share = 1;
    { uint64_t d0 = differs;
      for (int s = 0; s < 60 && fails < 25; s++) {
          int falls = 3 + s % 3;
          start();
          for (int i = 0; i < 120; i++) {
              int r = rand() % 100;
              if (r < 50) say(K, words[rand() % 11], falls);
              else if (r < 60) visit(K, 1 + rand() % 5, falls, 0);
              else if (r < 65) net_up();
              else if (r < 75) { if (aw_modem_net_room(&M) >= 13 && aSaturn.cabe() >= 13) net_put("from the peer"); }
              else if (r < 95) { for (int j = 0; j < 20; j++) { visit(K, 0, falls, 0); ticks += 300; } }   /* back to back */
              else pass_ms((uint32_t)(rand() % 320));
              net_take();
              OK(LK.awake == 0 && LK.stats.knocks == 0);
          }
          OK(LK.stats.quiet_edges > 0 || SH.edges_wire > 0);
          SAME();
      }
      OK(differs == d0);
    }
    /* 5c. both, one after the other, on the same plug: SATURNET's frames, our knock and steps, 500 ms of
     * silence, SATURNET's frames again. While ours is awake SATURNET's side opens nothing and writes nothing. */
    with_ref = 0;
    for (int s = 0; s < 40 && fails < 25; s++) {
        uint32_t st, steps;
        start();
        idle(K, 2, 4); say(K, "AT\r", 4); idle(K, 3, 4);
        OK(K.rx == "AT\r\r\nOK\r\n" && !LK.awake);
        pass_ms(8);
        st = W.starts;
        our_th = cur_c; our_tr = cur_d;
        our_knock();
        OK(LK.awake && LK.stats.knocks == 1 && W.starts == st);
        quiet_us(3000);
        steps = LK.stats.steps;
        for (int i = 0; i < 4000; i++) {
            our_step(rand() & 1);
            checks++; if (!ops_ours.empty()) { fails++; if (fails < 30) printf("FAIL: SATURNET's side wrote while our link was awake\n"); }
            if ((i & 127) == 0) quiet_us(3000);
        }
        OK(LK.stats.steps > steps + 3000 && W.starts == st && !aw_wire_busy(&W));
        OK(W.clk == cur_c && W.dat == cur_d && W.falls == 0);        /* SATURNET's side kept the levels in step */
        quiet_us(520000);
        OK(!LK.awake && LK.stats.sleeps == 1 && LK.out.tl == 1 && LK.out.d == AW_IDLE_NIBBLE);
        K.rx.clear();
        say(K, "AT\r", 4); idle(K, 3, 4);
        OK(K.rx == "AT\r\r\nOK\r\n" && !LK.awake && W.starts > st && K.failed == 0);
    }
    /* 5d. the rule's failure cases */
    for (int s = 0; s < 20 && fails < 25; s++) {
        uint32_t st;
        /* a knock whose first TR step is a third fall: SATURNET's side opens, the knock is lost, the garbage
         * frame ends by itself, and the next knock wakes our link */
        start();
        look(1, 0); look(1, 1); look(1, 0); look(1, 1);
        our_th = 1; our_tr = 1; st = W.starts;
        our_knock();
        OK(W.starts == st + 1 && !LK.awake);
        quiet_us(7000);
        OK(!aw_wire_busy(&W) && W.ret == 1 && W.ack == 1);
        our_knock();
        OK(LK.awake && W.starts == st + 1);
        /* a disc of ours that has nothing to say: a hello, then empty frames 100 ms apart for 6 s: the link
         * is kept. Then the same frames with a wrong check byte: let go after AW_SHARE_DEAF_MS. */
        { static const uint8_t hello[2] = {AW_WIRE_VERSION, AW_MODE_PIPE};
          int took = 0, ref = 0;
          quiet_us(3000);
          OK(our_frame(AW_UP_HELLO, hello, 2, 0) == 1 && LK.linked);
          for (int i = 0; i < 60; i++) { quiet_us(100000); took += our_frame(AW_UP_DATA, 0, 0, 0) == 1; }
          OK(took == 60 && LK.awake && LK.linked && SH.let_go == 0);
          /* the network side takes nothing: the pipe fills, every further frame is refused though its check
           * byte is good, and the disc sends it again and again for 4 s: still a disc, the link is kept */
#ifdef AW_PIPE     /* not the installed firmware's link: it has no pipe and never refuses a good frame */
          { uint8_t pl[AW_UP_MAX]; uint32_t full0 = LK.stats.pipe_full; int seq = 0;
            memset(pl, 0x5A, sizeof pl);
            for (int i = 0; i < 80; i++) { quiet_us(50000); if (our_frame((uint8_t)(AW_UP_DATA | (seq << 2)), pl, AW_UP_MAX, 0) == 1) seq = (seq + 1) & 3; }
            OK(LK.stats.pipe_full - full0 >= 45 && LK.awake && LK.linked && SH.let_go == 0);
            LK.pu_tail = LK.pu_head; }
#endif
          for (int i = 0; i < 30 && LK.awake; i++) { quiet_us(100000); ref += our_frame(AW_UP_DATA, 0, 0, 1) == 0; }
          OK(!LK.awake && !LK.linked && SH.let_go == 1 && ref >= 18 && ref <= 21 && LK.out.tl == 1 && LK.out.d == AW_IDLE_NIBBLE);
          our_th = cur_c; our_tr = cur_d; quiet_us(7000);
          our_knock();
          OK(LK.awake); }
        /* a link that never lets go: our link awake, then only TH moves, every 8 ms, as a console reading the
         * port: asleep after AW_SHARE_DEAF_MS, the lines at rest, and SATURNET's frames are served */
        for (int i = 0; i < 100; i++) { quiet_us(8000); our_step(0); }
        OK(LK.awake && SH.let_go == 1);
        { int tl0 = 0, tl1 = 0;           /* let go with TL low as well as high: 7 ms and 8 ms steps differ */
          for (int i = 0; i < 200; i++) { quiet_us(s & 1 ? 7000 : 8000); if (LK.awake) { if (LK.out.tl) tl1++; else tl0++; } our_step(0); }
          OK(tl0 > 50 && tl1 > 50); }
        OK(!LK.awake && SH.let_go == 2 && LK.out.tl == 1 && LK.out.d == AW_IDLE_NIBBLE);
        look(1, 1);
        K = Con(); K.rx.clear();
        idle(K, 2, 4); say(K, "AT\r", 4); idle(K, 3, 4);
        OK(K.rx == "AT\r\r\nOK\r\n" && K.failed == 0);
        /* the console is reset in the middle of SATURNET's frame and then only reads the port: the frame ends
         * (counted bad), the lines rest, a knock wakes our link, and after it SATURNET's frames work again */
        { uint32_t bad = F.bad;
          visit(K, 6, 4, 0);
          our_th = cur_c; our_tr = cur_d;
          for (int i = 0; i < 100; i++) { quiet_us(8000); our_step(0); }
          OK(!aw_wire_busy(&W) && F.bad > bad && W.ret == 1 && W.ack == 1 && !LK.awake);
          our_knock();
          OK(LK.awake);
          quiet_us(520000);
          OK(!LK.awake);
          look(1, 1); K = Con();
          idle(K, 3, 4);
          OK(K.good == 3 && K.failed == 0); }
    }
    /* any edges at all through the rule: never both at once */
    start();
    for (int i = 0; i < 3000000 && fails < 25; i++) {
        int r = rand();
        if ((r & 0xFF) == 0) { now += (uint32_t)(rand() % 400); ticks += 400000; }
        else if ((r & 0x1F) == 0) { now++; ticks += 1000; }
        if (i % 50000 == 49999) { our_th = cur_c; our_tr = cur_d; our_knock(); }
        look((r >> 8) % 5 ? cur_c : !cur_c, (r >> 12) % 3 ? cur_d : !cur_d);
    }
    printf("test_wire: 3000000 looks of noise and knocks through the sharing rule: our link woke %u times, SATURNET's side opened %u frames, never both\n", (unsigned)LK.stats.knocks, (unsigned)W.starts);
    through_share = 0; with_ref = 1;

    /* 6. the shapes of an emulator run's exchanges: for every `exchange:` line of the given reports a frame
     * with as many bytes up, at the report's time. The reports hold lengths and times, not the bytes. */
    for (int a = 1; a < argc; a++) {
        FILE *fp = fopen(argv[a], "r");
        char line[512];
        unsigned n = 0, good0;
        double t0 = -1;
        uint64_t d0 = differs;
        if (!fp) { printf("test_wire shapes: %s not read\n", argv[a]); continue; }
        uint32_t k0 = LK2.stats.knocks;      /* the knocks sections 5a and 5c made on purpose */
        start();
        good0 = (unsigned)K.good;
        while (fgets(line, sizeof line, fp)) {
            double at; int up = 0, fl = 0; char *p;
            if (strncmp(line, "exchange:", 9)) continue;
            if (sscanf(line, "exchange: at_us %lf", &at) != 1) continue;
            if ((p = strstr(line, " up ")) != NULL) up = atoi(p + 4);
            if ((p = strstr(line, " flags ")) != NULL) fl = atoi(p + 7);
            if (t0 >= 0 && at > t0) { uint32_t ms = (uint32_t)((at - t0) / 1000.0); if (ms > 400) ms = 400; if (ms) pass_ms(ms); }
            t0 = at;
            if (up > 16) up = 16;
            if (up && !K.nout) { K.nout = up; for (int i = 0; i < up; i++) K.out[i] = (uint8_t)(n * 7 + i); }
            if (fl & 2) { K.listo = 0; K.tseq = K.rseq = 0; }
            visit(K, 0, 4, fl & 4);
            net_take();
            n++;
        }
        fclose(fp);
        OK(n > 0 && (unsigned)K.good - good0 == n && K.failed == 0 && differs == d0);
        SAME();
        OK(LK2.stats.knocks == k0 && !LK2.awake);
        printf("test_wire shapes: %u exchanges of %s: %u good, %d failed, %llu looks differ from upstream\n", n, argv[a], (unsigned)K.good - good0, K.failed, (unsigned long long)(differs - d0));
    }
    printf("test_wire: %d checks, %d failed; %llu looks, %llu differ; sizeof(aw_wire_t) %u\n", checks, fails, (unsigned long long)looks, (unsigned long long)differs, (unsigned)sizeof(aw_wire_t));
    return fails ? 1 : 0;
}
