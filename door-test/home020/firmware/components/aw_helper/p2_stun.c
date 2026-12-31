/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the two STUN messages (p2_stun.h), as Rudger's helper (sbhelper.py: stun_request,
 * stun_parse) sends and reads them; written from the wire SPEC, lobby part, sections 9.1 and 9.2, and checked
 * against that helper decision for decision. Portable C99. */
#include <string.h>
#include "p2_stun.h"

static const uint8_t COOKIE[4] = {0x21, 0x12, 0xA4, 0x42};

int p2_stun_request(const uint8_t txid[P2_STUN_TXID_LEN], uint8_t *out, size_t cap)
{
    if (cap < P2_STUN_REQ_LEN) return -1;
    out[0] = 0x00; out[1] = 0x01;                    /* Binding request */
    out[2] = 0x00; out[3] = 0x00;                    /* no attributes */
    memcpy(out + 4, COOKIE, 4);
    memcpy(out + 8, txid, P2_STUN_TXID_LEN);
    return P2_STUN_REQ_LEN;
}

int p2_stun_parse(const uint8_t *d, size_t n, p2_stun_answer_t *a)
{
    size_t end, off = 20;
    const uint8_t *mapped = NULL;
    if (n < 20 || d[0] != 0x01 || d[1] != 0x01 || memcmp(d + 4, COOKIE, 4)) return 0;
    end = 20 + ((size_t)d[2] << 8 | d[3]);           /* the declared end of the attributes */
    if (end > n) return 0;
    /* An attribute's 4-byte head must lie inside the declared length; its value is taken as far as the datagram
     * goes (the helper does the same: a value may pass the declared end, and one cut short by the datagram's end
     * counts with what is there). */
    while (off + 4 <= end) {
        unsigned type = (unsigned)d[off] << 8 | d[off + 1];
        size_t len = (size_t)d[off + 2] << 8 | d[off + 3];
        const uint8_t *v = d + off + 4;
        size_t have = n - (off + 4) < len ? n - (off + 4) : len;
        if (have >= 8 && v[1] == 1) {                /* family: IPv4 */
            if (type == 0x0020) {                    /* XOR-MAPPED-ADDRESS: the answer, at once */
                memcpy(a->txid, d + 8, P2_STUN_TXID_LEN);
                a->port = (uint16_t)((v[2] << 8 | v[3]) ^ 0x2112);
                for (int i = 0; i < 4; i++) a->ip[i] = v[4 + i] ^ COOKIE[i];
                return 1;
            }
            if (type == 0x0001) mapped = v;          /* MAPPED-ADDRESS: kept (the last one) in case no XOR one follows */
        }
        off += 4 + ((len + 3) & ~(size_t)3);
    }
    if (!mapped) return 0;
    memcpy(a->txid, d + 8, P2_STUN_TXID_LEN);
    a->port = (uint16_t)(mapped[2] << 8 | mapped[3]);
    memcpy(a->ip, mapped + 4, 4);
    return 1;
}
