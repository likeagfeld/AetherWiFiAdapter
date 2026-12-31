/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the envelope of every datagram between helpers (p2_dgram.h). The protocol is
 * Rudger's (the Aether Online helper, sbhelper.py); this file is written from the wire SPEC, links part, sections
 * 1.1 to 1.3 and 3.2 to 3.3, and is checked against that helper. Portable C99: no allocation, no static data. */
#include <string.h>
#include "p2_dgram.h"

static const uint8_t MAGIC[4] = {'S', 'B', 'L', '2'};

#define CTR_AT P2_DGRAM_HEAD                 /* 13 */
#define BODY_AT (P2_DGRAM_HEAD + 4)          /* 17 */
#define HELLO_FIXED 22                       /* ver, flags, target, ext, n, echo */

static void tag_of(const uint8_t sess[P2_KEY_LEN], const uint8_t *d, size_t n, uint8_t mac[32])
{
    const uint8_t *parts[1] = {d};
    const size_t lens[1] = {n};
    p2_mac(sess, P2_KEY_LEN, parts, lens, 1, mac);
}

void p2_session_begin(p2_session_t *s, const uint8_t sess[P2_KEY_LEN])
{
    memcpy(s->sess, sess, P2_KEY_LEN);
    s->tx_ctr = 0;
    s->rx_max = 0;
    s->rx_mask = 0;
}

int p2_dgram_seal(p2_session_t *s, uint8_t type, const uint8_t my_hid[P2_HID_LEN], const uint8_t *body, size_t n,
                  uint8_t *out, size_t cap)
{
    uint8_t mac[32];
    uint32_t ctr;
    if (n > P2_DGRAM_MAX - P2_DGRAM_OVERHEAD || n + P2_DGRAM_OVERHEAD > cap) return -1;
    if (s->tx_ctr == 0xFFFFFFFFu) return -1;
    ctr = ++s->tx_ctr;
    memcpy(out, MAGIC, 4);
    out[4] = type;
    memcpy(out + 5, my_hid, P2_HID_LEN);
    out[CTR_AT] = (uint8_t)(ctr >> 24); out[CTR_AT + 1] = (uint8_t)(ctr >> 16);
    out[CTR_AT + 2] = (uint8_t)(ctr >> 8); out[CTR_AT + 3] = (uint8_t)ctr;
    if (n) memcpy(out + BODY_AT, body, n);
    tag_of(s->sess, out, BODY_AT + n, mac);
    memcpy(out + BODY_AT + n, mac, P2_TAG_LEN);
    return (int)(BODY_AT + n + P2_TAG_LEN);
}

p2_dg_result_t p2_dgram_head(const uint8_t *d, size_t n, uint8_t *type, const uint8_t **hid)
{
    if (n < 4 || memcmp(d, MAGIC, 4)) return P2_DG_NOT_OURS;
    if (n < P2_DGRAM_HEAD) return P2_DG_SHORT;
    *type = d[4];
    *hid = d + 5;
    return P2_DG_OK;
}

int p2_replay_fresh(p2_session_t *s, uint32_t ctr)
{
    uint32_t back;
    if (ctr > s->rx_max) {
        uint32_t shift = ctr - s->rx_max;
        s->rx_mask = shift < P2_REPLAY_WINDOW ? (s->rx_mask << shift) | 1u : 1u;
        s->rx_max = ctr;
        return 1;
    }
    back = s->rx_max - ctr;
    if (back >= P2_REPLAY_WINDOW || ((s->rx_mask >> back) & 1u)) return 0;
    s->rx_mask |= (uint64_t)1 << back;
    return 1;
}

p2_dg_result_t p2_dgram_open(p2_session_t *s, const uint8_t *d, size_t n, const uint8_t **body, size_t *body_len,
                             uint32_t *ctr)
{
    uint8_t mac[32];
    uint32_t c;
    if (n < 4 || memcmp(d, MAGIC, 4)) return P2_DG_NOT_OURS;
    if (n < P2_DGRAM_OVERHEAD) return P2_DG_SHORT;
    tag_of(s->sess, d, n - P2_TAG_LEN, mac);
    if (!p2_equal(mac, d + n - P2_TAG_LEN, P2_TAG_LEN)) return P2_DG_BAD_TAG;
    c = (uint32_t)d[CTR_AT] << 24 | (uint32_t)d[CTR_AT + 1] << 16 | (uint32_t)d[CTR_AT + 2] << 8 | d[CTR_AT + 3];
    if (!p2_replay_fresh(s, c)) return P2_DG_REPLAY;
    *body = d + BODY_AT;
    *body_len = n - P2_DGRAM_OVERHEAD;
    *ctr = c;
    return P2_DG_OK;
}

/* K3: the first 16 bytes of HMAC(key, "hello" || sender id || head). */
static void hello_mac(const uint8_t key[P2_KEY_LEN], const uint8_t hid[P2_HID_LEN], const uint8_t *head, size_t head_len,
                      uint8_t mac[32])
{
    const uint8_t *parts[3] = {(const uint8_t *)"hello", hid, head};
    const size_t lens[3] = {5, P2_HID_LEN, head_len};
    p2_mac(key, P2_KEY_LEN, parts, lens, 3, mac);
}

int p2_hello_build(const uint8_t my_hid[P2_HID_LEN], uint8_t ver, uint8_t flags, uint16_t target, uint16_t ext,
                   const uint8_t n[P2_NONCE_LEN], const uint8_t echo[P2_NONCE_LEN], const uint8_t *pub,
                   const uint8_t *key, uint8_t *out, size_t cap)
{
    int first = (flags & P2_HELLO_FIRST) != 0;
    size_t head_len = HELLO_FIXED + (first ? P2_DH_LEN : 0);
    uint8_t *head = out + P2_DGRAM_HEAD;
    if (first != (pub != NULL) || cap < P2_DGRAM_HEAD + head_len + P2_HELLO_MAC) return -1;
    memcpy(out, MAGIC, 4);
    out[4] = P2_D_HELLO;
    memcpy(out + 5, my_hid, P2_HID_LEN);
    head[0] = ver;
    head[1] = flags;
    head[2] = (uint8_t)(target >> 8); head[3] = (uint8_t)target;
    head[4] = (uint8_t)(ext >> 8); head[5] = (uint8_t)ext;
    memcpy(head + 6, n, P2_NONCE_LEN);
    memcpy(head + 14, echo, P2_NONCE_LEN);
    if (first) memcpy(head + HELLO_FIXED, pub, P2_DH_LEN);
    if (key) {
        uint8_t mac[32];
        hello_mac(key, my_hid, head, head_len, mac);
        memcpy(head + head_len, mac, P2_HELLO_MAC);
    } else {
        memset(head + head_len, 0, P2_HELLO_MAC);
    }
    return (int)(P2_DGRAM_HEAD + head_len + P2_HELLO_MAC);
}

int p2_hello_parse(const uint8_t *d, size_t n, p2_hello_t *h)
{
    const uint8_t *head = d + P2_DGRAM_HEAD;
    size_t head_len;
    uint8_t any = 0;
    if (n < P2_DGRAM_HEAD + HELLO_FIXED || memcmp(d, MAGIC, 4) || d[4] != P2_D_HELLO) return 0;
    head_len = HELLO_FIXED + ((head[1] & P2_HELLO_FIRST) ? P2_DH_LEN : 0);
    if (n != P2_DGRAM_HEAD + head_len + P2_HELLO_MAC) return 0;
    for (int i = 0; i < P2_NONCE_LEN; i++) any |= head[6 + i];
    if (!any) return 0;
    memcpy(h->hid, d + 5, P2_HID_LEN);
    h->ver = head[0];
    h->flags = head[1];
    h->target = (uint16_t)(head[2] << 8 | head[3]);
    h->ext = (uint16_t)(head[4] << 8 | head[5]);
    memcpy(h->n, head + 6, P2_NONCE_LEN);
    memcpy(h->echo, head + 14, P2_NONCE_LEN);
    h->pub = (head[1] & P2_HELLO_FIRST) ? head + HELLO_FIXED : NULL;
    h->head = head;
    h->head_len = head_len;
    h->mac = head + head_len;
    return 1;
}

int p2_hello_verify(const p2_hello_t *h, const uint8_t key[P2_KEY_LEN])
{
    uint8_t mac[32];
    hello_mac(key, h->hid, h->head, h->head_len, mac);
    return p2_equal(mac, h->mac, P2_HELLO_MAC);
}
