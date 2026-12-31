/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the links' keying (p2_crypto.h). The protocol is Rudger's (the Aether Online helper,
 * sbhelper.py); this file is written from the wire SPEC, links part, sections 3.1 and 3.2, and is checked against
 * that helper. Portable C99: no allocation, no static data but constants, nothing of the chip.
 *
 * The power: Montgomery multiplication on 64 limbs of 32 bits, left to right over the 256 exponent bits. One
 * multiplication's scratch (66 limbs) is on the stack and wiped. The limb arithmetic has no data-dependent branch;
 * the number of multiplications does depend on how many exponent bits are set (the total time of a power says
 * about how many, not which). */
#include <string.h>
#include "p2_crypto.h"
#include "aw_sha256.h"

#define LIMBS 64

/* RFC 3526 group 14, least significant limb first. Its lowest limb is FFFFFFFFH, so the Montgomery constant
 * -1/p mod 2^32 is 1 (checked by the tests through every power). */
static const uint32_t P2_P[LIMBS] = {
    0xFFFFFFFFu, 0xFFFFFFFFu, 0x8AACAA68u, 0x15728E5Au, 0x98FA0510u, 0x15D22618u,
    0xEA956AE5u, 0x3995497Cu, 0x95581718u, 0xDE2BCBF6u, 0x6F4C52C9u, 0xB5C55DF0u,
    0xEC07A28Fu, 0x9B2783A2u, 0x180E8603u, 0xE39E772Cu, 0x2E36CE3Bu, 0x32905E46u,
    0xCA18217Cu, 0xF1746C08u, 0x4ABC9804u, 0x670C354Eu, 0x7096966Du, 0x9ED52907u,
    0x208552BBu, 0x1C62F356u, 0xDCA3AD96u, 0x83655D23u, 0xFD24CF5Fu, 0x69163FA8u,
    0x1C55D39Au, 0x98DA4836u, 0xA163BF05u, 0xC2007CB8u, 0xECE45B3Du, 0x49286651u,
    0x7C4B1FE6u, 0xAE9F2411u, 0x5A899FA5u, 0xEE386BFBu, 0xF406B7EDu, 0x0BFF5CB6u,
    0xA637ED6Bu, 0xF44C42E9u, 0x625E7EC6u, 0xE485B576u, 0x6D51C245u, 0x4FE1356Du,
    0xF25F1437u, 0x302B0A6Du, 0xCD3A431Bu, 0xEF9519B3u, 0x8E3404DDu, 0x514A0879u,
    0x3B139B22u, 0x020BBEA6u, 0x8A67CC74u, 0x29024E08u, 0x80DC1CD1u, 0xC4C6628Bu,
    0x2168C234u, 0xC90FDAA2u, 0xFFFFFFFFu, 0xFFFFFFFFu,
};

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

/* r = t - p when (top, t) >= p, else t; t is below 2p. r may be t. */
static void reduce_once(uint32_t r[LIMBS], const uint32_t t[LIMBS], uint32_t top)
{
    uint32_t d[LIMBS], borrow = 0, take;
    for (int i = 0; i < LIMBS; i++) {
        uint64_t v = (uint64_t)t[i] - P2_P[i] - borrow;
        d[i] = (uint32_t)v;
        borrow = (uint32_t)(v >> 63);
    }
    take = (uint32_t)0 - (uint32_t)((top != 0) | (borrow == 0));     /* all ones: use t - p */
    for (int i = 0; i < LIMBS; i++) r[i] = (d[i] & take) | (t[i] & ~take);
    wipe(d, sizeof d);
}

/* r = a * b / 2^2048 mod p, for a and b below p. r may be a or b. */
static void mont_mul(uint32_t r[LIMBS], const uint32_t a[LIMBS], const uint32_t b[LIMBS])
{
    uint32_t t[LIMBS + 2];
    memset(t, 0, sizeof t);
    for (int i = 0; i < LIMBS; i++) {
        uint64_t c = 0;
        uint32_t m;
        for (int j = 0; j < LIMBS; j++) {
            c += (uint64_t)a[j] * b[i] + t[j];
            t[j] = (uint32_t)c;
            c >>= 32;
        }
        c += t[LIMBS];
        t[LIMBS] = (uint32_t)c;
        t[LIMBS + 1] = (uint32_t)(c >> 32);
        m = t[0];                                    /* times -1/p mod 2^32, which is 1 */
        c = ((uint64_t)m * P2_P[0] + t[0]) >> 32;
        for (int j = 1; j < LIMBS; j++) {
            c += (uint64_t)m * P2_P[j] + t[j];
            t[j - 1] = (uint32_t)c;
            c >>= 32;
        }
        c += t[LIMBS];
        t[LIMBS - 1] = (uint32_t)c;
        t[LIMBS] = t[LIMBS + 1] + (uint32_t)(c >> 32);
    }
    reduce_once(r, t, t[LIMBS]);
    wipe(t, sizeof t);
}

/* x = 2x mod p, for x below p. */
static void double_mod(uint32_t x[LIMBS])
{
    uint32_t carry = 0;
    for (int i = 0; i < LIMBS; i++) {
        uint32_t v = x[i];
        x[i] = (v << 1) | carry;
        carry = v >> 31;
    }
    reduce_once(x, x, carry);
}

void p2_pow_begin(p2_pow_t *w, const uint8_t base[P2_DH_LEN], const uint8_t exp[P2_DH_EXP_LEN])
{
    memset(w, 0, sizeof *w);
    if (base) {
        for (int i = 0; i < LIMBS; i++) {
            const uint8_t *b = base + P2_DH_LEN - 4 - 4 * i;
            w->x[i] = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
        }
        reduce_once(w->x, w->x, 0);                  /* a value of 256 bytes is below 2p */
    } else {
        w->x[0] = 2;
    }
    for (int i = 0; i < 32 * LIMBS; i++) double_mod(w->x);           /* into Montgomery form: x * 2^2048 mod p */
    for (int i = 0; i < LIMBS; i++) w->acc[i] = ~P2_P[i];            /* 1 in that form: 2^2048 - p */
    w->acc[0] += 1;                                  /* no carry: p's lowest limb is FFFFFFFFH */
    memcpy(w->exp, exp, P2_DH_EXP_LEN);
}

int p2_pow_step(p2_pow_t *w, int max_bits)
{
    if (w->done) return 1;
    while (max_bits-- > 0 && w->bit < 8 * P2_DH_EXP_LEN) {
        mont_mul(w->acc, w->acc, w->acc);
        if ((w->exp[w->bit >> 3] >> (7 - (w->bit & 7))) & 1) mont_mul(w->acc, w->acc, w->x);
        w->bit++;
    }
    if (w->bit < 8 * P2_DH_EXP_LEN) return 0;
    memset(w->x, 0, sizeof w->x);
    w->x[0] = 1;
    mont_mul(w->acc, w->acc, w->x);                  /* out of Montgomery form */
    wipe(w->x, sizeof w->x);
    wipe(w->exp, sizeof w->exp);
    w->done = 1;
    return 1;
}

void p2_pow_result(const p2_pow_t *w, uint8_t out[P2_DH_LEN])
{
    for (int i = 0; i < LIMBS; i++) {
        uint8_t *b = out + P2_DH_LEN - 4 - 4 * i;
        uint32_t v = w->acc[i];
        b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v;
    }
}

int p2_dh_pub_ok(const uint8_t pub[P2_DH_LEN])
{
    int cmp = 0, above_one = 0;                      /* cmp: pub against p - 1, most significant byte first */
    for (int i = 0; i < P2_DH_LEN; i++) {
        uint8_t pb = (uint8_t)(P2_P[(P2_DH_LEN - 1 - i) / 4] >> (8 * ((P2_DH_LEN - 1 - i) % 4)));
        if (i == P2_DH_LEN - 1) pb = (uint8_t)(pb - 1);              /* p is odd: p - 1 differs in the last byte */
        if (cmp == 0 && pub[i] != pb) cmp = pub[i] < pb ? -1 : 1;
        if (i < P2_DH_LEN - 1 ? pub[i] != 0 : pub[i] > 1) above_one = 1;
    }
    return above_one && cmp < 0;
}

void p2_mac(const uint8_t *key, size_t key_len, const uint8_t *const parts[], const size_t lens[], int nparts,
            uint8_t out[32])
{
    aw_sha256_t c;
    uint8_t k[64], pad[64], inner[32];
    memset(k, 0, sizeof k);
    if (key_len > sizeof k) {
        aw_sha256_init(&c); aw_sha256_update(&c, key, key_len); aw_sha256_final(&c, k);
    } else if (key_len) {
        memcpy(k, key, key_len);
    }
    for (size_t i = 0; i < sizeof k; i++) pad[i] = k[i] ^ 0x36;
    aw_sha256_init(&c);
    aw_sha256_update(&c, pad, sizeof pad);
    for (int i = 0; i < nparts; i++) if (lens[i]) aw_sha256_update(&c, parts[i], lens[i]);
    aw_sha256_final(&c, inner);
    for (size_t i = 0; i < sizeof k; i++) pad[i] = k[i] ^ 0x5C;
    aw_sha256_init(&c);
    aw_sha256_update(&c, pad, sizeof pad);
    aw_sha256_update(&c, inner, sizeof inner);
    aw_sha256_final(&c, out);
    wipe(&c, sizeof c); wipe(k, sizeof k); wipe(pad, sizeof pad); wipe(inner, sizeof inner);
}

int p2_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

uint32_t p2_crc32(const uint8_t *p, size_t n, uint32_t crc)
{
    static const uint32_t nib[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
    };
    crc = ~crc;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        crc = (crc >> 4) ^ nib[crc & 15];
        crc = (crc >> 4) ^ nib[crc & 15];
    }
    return ~crc;
}

void p2_pair_key(const uint8_t shared[P2_DH_LEN], const uint8_t hid_a[P2_HID_LEN], const uint8_t hid_b[P2_HID_LEN],
                 uint8_t out[P2_KEY_LEN])
{
    aw_sha256_t c;
    int a_low = memcmp(hid_a, hid_b, P2_HID_LEN) <= 0;               /* ids are ordered as byte strings */
    aw_sha256_init(&c);
    aw_sha256_update(&c, (const uint8_t *)"sbl2 pair", 9);
    aw_sha256_update(&c, shared, P2_DH_LEN);
    aw_sha256_update(&c, a_low ? hid_a : hid_b, P2_HID_LEN);
    aw_sha256_update(&c, a_low ? hid_b : hid_a, P2_HID_LEN);
    aw_sha256_final(&c, out);
    wipe(&c, sizeof c);
}

void p2_session_key(const uint8_t token[P2_KEY_LEN], const uint8_t hid_mine[P2_HID_LEN], const uint8_t n_mine[P2_NONCE_LEN],
                    const uint8_t hid_theirs[P2_HID_LEN], const uint8_t n_theirs[P2_NONCE_LEN], uint8_t out[P2_KEY_LEN])
{
    int mine_low = memcmp(hid_mine, hid_theirs, P2_HID_LEN) < 0;
    const uint8_t *parts[3] = {(const uint8_t *)"session", mine_low ? n_mine : n_theirs, mine_low ? n_theirs : n_mine};
    const size_t lens[3] = {7, P2_NONCE_LEN, P2_NONCE_LEN};
    p2_mac(token, P2_KEY_LEN, parts, lens, 3, out);
}

void p2_intro_mask(const uint8_t sess[P2_KEY_LEN], const uint8_t salt[8], const uint8_t token[P2_KEY_LEN],
                   uint8_t out[P2_KEY_LEN])
{
    uint8_t pad[32];
    const uint8_t *parts[2] = {(const uint8_t *)"intro", salt};
    const size_t lens[2] = {5, 8};
    p2_mac(sess, P2_KEY_LEN, parts, lens, 2, pad);
    for (int i = 0; i < P2_KEY_LEN; i++) out[i] = token[i] ^ pad[i];
    wipe(pad, sizeof pad);
}
