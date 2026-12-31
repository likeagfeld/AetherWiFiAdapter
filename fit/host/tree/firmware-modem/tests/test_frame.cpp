/* SPDX-License-Identifier: GPL-3.0-only
 * aw_frame.c + aw_modem.c against SATURNET's modem.h driven by its own byte loop (enlace2.h:23-27, repeated
 * below as ref_byte): the same frames go up to both, byte by byte; every byte that comes down, the verdict of
 * every frame and the modem's state are compared. Frames are made as a console's library makes them, and also
 * broken, repeated, unconfirmed, "just started", "carried on" and the disc's own reports. PC only. */
#include "ref_shim.hpp"
#ifndef REF_MODEM_H
#define REF_MODEM_H "../../saturnet/upstream/saturnet_071/modem.h"
#endif
#include REF_MODEM_H
static bool esperoYo() { return !strcmp(mNumero, "0") || !strcmp(mNumero, "00") || !strcmp(mNumero, "000") || (mNumero[0] == '#' && mNumero[1] == '0' && strlen(mNumero) == 5); } /* red.h:156 */
extern "C" {
#include "../aw_frame.h"
}
#include <cstdlib>

static int fails, checks;
#define OK(c) do { checks++; if (!(c)) { fails++; if (fails < 30) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static aw_modem_t M;
static aw_frame_t F;
static uint32_t now;

/* enlace2.h:23-27, with its e2N; 1 good, 2 bad, 0 more */
static int e2N;
static int ref_byte(uint8_t up, uint8_t *next)
{
    mSube[e2N++] = up;
    if (e2N == 1 && up != 0xC3) { mMalas++; e2N = 0; return 2; }
    if (e2N == 4 && (mSube[2] > M_MAX || (uint8_t)~(mSube[1] ^ mSube[2]) != mSube[3])) { mMalas++; e2N = 0; return 2; }
    if (e2N >= 4 && e2N == max((int)mBaja[2], (int)mSube[2]) + 6) { int n = e2N; uint32_t b = mMalas; e2N = 0; mCierra(n); return mMalas != b ? 2 : 1; }
    *next = mSale(e2N);
    return 0;
}

/* a console: its turn, what it has confirmed, what came down */
static uint8_t c_turn, c_ack;
static std::string got_ours, got_ref;   /* data bytes each sent down, taken once per new turn, as a library would */
static uint8_t c_last_seq_ours = 0xFF, c_last_seq_ref = 0xFF;

/* one frame up to both; how: 0 good, 1 broken check word, 2 broken header, 3 wrong mark, 4 stops half-way */
static void frame(uint8_t flags, const uint8_t *d, int k, int how, bool ack, bool new_turn)
{
    uint8_t up[22], dn_o[22], dn_r[22], o, r;
    int L, n, vo = 0, vr = 0, sent = 0;

    ref_now = now;
    if (e2N) mMalas++;                           /* enlace2.h:40: the one before stopped half-way */
    mPrepara(); e2N = 0; r = mBaja[0];           /* enlace2.h:42-43 */
    o = aw_frame_open(&F, &M, now);
    OK(o == r);
    if (new_turn && k) c_turn ^= 0x80;
    up[0] = how == 3 ? 0x3D : 0xC3;
    up[1] = (uint8_t)(c_turn | (ack ? (mSeq >> 1) : ((mSeq ^ 0x80) >> 1)) | flags);
    up[2] = (uint8_t)k;
    up[3] = (uint8_t)~(up[1] ^ up[2]);
    if (how == 2) up[3] ^= 0x10;
    L = max((int)mBaja[2], k);
    memset(up + 4, 0, 18);
    if (k) memcpy(up + 4, d, (size_t)k);
    { uint16_t c = crc16(up, 4 + k); if (how == 1) c ^= 0x0100; up[L + 4] = (uint8_t)(c >> 8); up[L + 5] = (uint8_t)c; }
    n = L + 6;
    if (how == 4) n = 2 + rand() % (n - 2);
    dn_o[0] = o; dn_r[0] = r;
    for (int i = 0; i < n; i++) {
        uint8_t no = 0, nr = 0;
        vo = aw_frame_byte(&F, &M, now, up[i], &no);
        vr = ref_byte(up[i], &nr);
        sent = i + 1;
        checks++;
        if (vo != vr || (vo == 0 && no != nr)) { fails++; if (fails < 30) printf("FAIL: frame byte %d of %d: verdict %d/%d, down %02X/%02X (flags %02X, k %d, how %d)\n", i, n, vo, vr, no, nr, flags, k, how); }
        if (vo || vr) break;
        dn_o[i + 1] = no; dn_r[i + 1] = nr;
    }
    if (how == 4 && !vo) aw_frame_abandon(&F);   /* the driver's 300 ms close; upstream counts it at the next open */
    if (vo == 1 && sent == n) {                  /* the console takes the down data when the turn is new to it */
        if (dn_o[2] && (dn_o[1] & 0x80) != c_last_seq_ours) { c_last_seq_ours = dn_o[1] & 0x80; got_ours.append((const char *)dn_o + 4, dn_o[2]); }
        if (dn_r[2] && (dn_r[1] & 0x80) != c_last_seq_ref) { c_last_seq_ref = dn_r[1] & 0x80; got_ref.append((const char *)dn_r + 4, dn_r[2]); }
        if (flags & 2) { c_turn = 0x80; c_last_seq_ours = c_last_seq_ref = 0xFF; }
        if (flags & 4) { c_turn = 0x80; c_last_seq_ours = c_last_seq_ref = 0xFF; }
    }
}
static void same(int line)
{
    checks++;
    if (got_ours != got_ref || (int)mPortadora != aw_modem_carrier(&M) || (bool)M.dialled != (bool)mMarcado || M.calls != mLlamada ||
        (bool)M.hang != (bool)mCuelga || strcmp(M.number, mNumero) || F.frames != mTramas || F.bad + 0 != mMalas || F.pend_n != mPendN) {
        fails++;
        if (fails < 30) printf("FAIL line %d: differs: down data %zu/%zu, carrier %d/%d, dialled %d/%d, calls %u/%u, hang %d/%d, frames %u/%u, bad %u/%u, pending %d/%d\n", line,
                               got_ours.size(), got_ref.size(), aw_modem_carrier(&M), (int)mPortadora, M.dialled, (int)mMarcado, (unsigned)M.calls,
                               (unsigned)mLlamada, M.hang, (int)mCuelga, (unsigned)F.frames, (unsigned)mTramas, (unsigned)F.bad, (unsigned)mMalas, F.pend_n, mPendN);
    }
}
#define SAME() same(__LINE__)
static void start()
{
    now += 100000;
    aw_modem_init(&M); M.mode = AW_MODEM_AS_SATURNET; M.quirks = 0; aw_frame_init(&F);
    mPendN = 0; mSeq = 0x80; mVisto = 0x80; mSigue = false; mNuevo = true; mPortadora = false; mEco = true;
    mE = mL = 0; mLinea = ""; mUltimo = 0; mMarcado = false; mCorta = false; mCuando = 0; mLlamada = 0; mTramas = 0; mMalas = 0; mVista = 0;
    memset(mNumero, 0, sizeof mNumero); mEnlace = COLGADO; mCuelga = false; mSuena = false; mDatos = false; mMas = 0;
    aSaturn.e = aSaturn.l = 0; aServidor.e = aServidor.l = 0; e2N = 0;
    c_turn = 0x80; c_last_seq_ours = c_last_seq_ref = 0xFF; got_ours.clear(); got_ref.clear();
    frame(3, NULL, 0, 0, true, false);
}
static void say(const char *s)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i += 16) { now += 2; frame(1, (const uint8_t *)s + i, (int)(n - i < 16 ? n - i : 16), 0, true, true); }
}
static void idle(int frames) { for (int i = 0; i < frames; i++) { now += 5; frame(1, NULL, 0, 0, true, false); } }
static void net_up() { aw_modem_net_up(&M); aSaturn.l = aSaturn.e; aServidor.l = aServidor.e; mCuelga = false; mEnlace = CONECTADO; }
static void net_cut() { aw_modem_net_cut(&M); mEnlace = CORTADO; }
static void net_put(const char *s) { aw_modem_net_put(&M, (const uint8_t *)s, (unsigned)strlen(s)); for (const char *p = s; *p; p++) aSaturn.mete((uint8_t)*p); }
static std::string net_take() { std::string a, b; uint8_t o[16]; unsigned n; while ((n = aw_modem_net_get(&M, o, 16)) > 0) a.append((const char *)o, n); while (aServidor.hay()) b += (char)aServidor.saca(); checks++; if (a != b) { fails++; printf("FAIL: to the network %zu/%zu\n", a.size(), b.size()); } return a; }

int main()
{
    /* the check word: the standard value for "123456789" with 1021H from FFFFH */
    OK(aw_frame_check((const uint8_t *)"123456789", 9) == 0x29B1);

    /* 1. a command and its answer through frames; the first frame after a fresh start says so (02H) */
    start();
    { uint8_t n0; n0 = aw_frame_open(&F, &M, now); OK(n0 == 0x5A && (F.down[1] & 2)); aw_frame_abandon(&F); mPrepara(); }
    say("AT\r"); idle(3);
    OK(got_ours == "AT\r\r\nOK\r\n");
    SAME();

    /* 2. a chunk the console does not confirm is sent again, the same bytes, and taken once */
    start();
    say("ATE0\r"); idle(2); got_ours.clear(); got_ref.clear();
    say("AT\r");
    for (int i = 0; i < 5; i++) { now += 5; frame(1, NULL, 0, 0, false, false); }
    idle(2);
    OK(got_ours == "\r\nOK\r\n");
    SAME();

    /* 3. a turn seen before is not taken twice; broken frames take nothing and are counted */
    start();
    say("ATE0\r"); idle(2); got_ours.clear(); got_ref.clear();
    frame(1, (const uint8_t *)"AT\r", 3, 0, true, true);
    frame(1, (const uint8_t *)"AT\r", 3, 0, true, false);    /* the console repeats its visit */
    idle(3);
    OK(got_ours == "\r\nOK\r\n");
    for (int how = 1; how <= 4; how++) { now += 5; frame(1, (const uint8_t *)"AT\r", 3, how, true, true); c_turn ^= 0x80; }
    idle(3);
    OK(got_ours == "\r\nOK\r\n" && F.bad == 4);
    SAME();

    /* 4. a call; then the console's carrier bit down ends it; a 16-byte report starting 'P' with the bit down
     * does not, and is not command bytes; 'B' and 'X' reports are not command bytes either */
    start();
    say("ATE0D#101#\r"); idle(2); net_up(); idle(3);
    OK(aw_modem_carrier(&M));
    say("game bytes"); net_put("from the peer"); idle(3);
    OK(net_take() == "game bytes" && got_ours.find("from the peer") != std::string::npos);
    now += 5; frame(0, (const uint8_t *)"P\x07" "0123456789ABCD", 16, 0, true, true);
    OK(aw_modem_carrier(&M) && F.reports == 1 && net_take() == "");
    now += 5; frame(0, (const uint8_t *)"X\x07" "0123456789ABCD", 16, 0, true, true);
    OK(!aw_modem_carrier(&M) && M.hang && F.reports == 2);
    SAME();

    /* 5. "another program carries the call on" (04H, the loader's knock is 05H): no hang-up, the turns start
     * again, a chunk that was waiting is sent again */
    start();
    say("ATE0D#101#\r"); idle(2); net_up(); idle(3);
    net_put("waiting bytes");
    now += 5; frame(1, NULL, 0, 0, false, false);           /* handed out, not confirmed */
    now += 5; frame(5, NULL, 0, 0, false, false);           /* the knock */
    OK(aw_modem_carrier(&M) && !M.hang && F.pend_n == 13);
    idle(3);
    /* sent again after the knock, as upstream does: this test's console had the chunk already (it only did not
     * confirm it) and forgets its turns at the knock, so it takes the chunk twice. A real program that got the
     * chunk and then handed the call on would see it twice as well: upstream's rule, kept; harm not shown. */
    OK(got_ours.find("waiting bytes") != std::string::npos && got_ours == got_ref);
    say("more"); OK(net_take() == "more");
    SAME();

    /* 6. random sessions */
    srand(20261226);
    for (int s = 0; s < 300; s++) {
        static const char *const words[] = {"AT\r", "ATE0\r", "ATD#101#\r", "ATDT#014#\r", "ATA\r", "ATH\r", "+++", "x", "0123456789abcdef", "ATZ\r", "data!"};
        start();
        for (int i = 0; i < 250; i++) {
            int r = rand() % 100;
            now += (uint32_t)(1 + rand() % 40);
            if (r < 40) say(words[rand() % (sizeof words / sizeof words[0])]);
            else if (r < 50) frame(1, NULL, 0, 0, rand() % 4 != 0, false);
            else if (r < 58) { const char *w = words[rand() % 11]; frame(1, (const uint8_t *)w, (int)strlen(w), 1 + rand() % 4, true, true); c_turn ^= 0x80; }
            else if (r < 64) net_up();
            else if (r < 68) net_cut();
            else if (r < 76) { if (aw_modem_net_room(&M) >= 13 && aSaturn.cabe() >= 13) net_put("from the peer"); }
            else if (r < 78) frame(3, NULL, 0, 0, true, false);
            else if (r < 81) frame(5, NULL, 0, 0, rand() % 2, false);
            else if (r < 84) { uint8_t rep[16] = {(uint8_t)"BXP"[rand() % 3], 1}; frame(0, rep, 16, 0, true, true); }
            else if (r < 86) frame(0, (const uint8_t *)"hi", 2, 0, true, true);
            else if (r < 97) idle(1 + rand() % 6);
            else { now += 41000 + (uint32_t)(rand() % 40000); idle(2); }
            net_take();
        }
        idle(40);
        SAME();
        if (fails > 25) break;
    }
    printf("test_frame: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
