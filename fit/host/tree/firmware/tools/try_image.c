/* SPDX-License-Identifier: GPL-3.0-only
 * Would the adapter's update checker take this file? Feeds an image file through the same code the chip runs
 * (aw_pieces on aw_update) in 65,536-byte pieces, with a flash that only counts. Nothing is written anywhere.
 *   gcc -std=gnu11 -O1 -I../components/aw_core/include try_image.c <every .c of ../components/aw_core> -o try_image
 *   try_image <image.bin>        exit 0: taken, and it says the version the adapter would answer with */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aw_pieces.h"

static unsigned long wrote, begun, ended, booted, aborted;
static int f_begin(void *c, uint32_t n) { (void)c; (void)n; begun++; return 0; }
static int f_write(void *c, const uint8_t *d, size_t n) { (void)c; (void)d; wrote += n; return 0; }
static int f_end(void *c) { (void)c; ended++; return 0; }
static int f_boot(void *c) { (void)c; booted++; return 0; }
static void f_abort(void *c) { (void)c; aborted++; }

int main(int argc, char **argv)
{
    static const aw_update_ops_t ops = { f_begin, f_write, f_end, f_boot, f_abort, NULL };
    static aw_pieces_t p;
    static uint8_t img[1966080 + 1];
    size_t n, at = 0;
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;

    if (!f) {
        printf("no file\n");
        return 2;
    }
    n = fread(img, 1, sizeof(img), f);
    fclose(f);
    aw_pieces_init(&p, &ops, "aether-wifi-adapter", 1966080);
    while (at < n) {
        size_t k = n - at < 65536 ? n - at : 65536;
        aw_pcs_offer_t o = aw_pieces_offer(&p, (uint32_t)n, (uint32_t)at, (uint32_t)k, 1, 0, 1000);
        aw_pcs_end_t e;

        if (o != AW_PCS_GO) {
            printf("REFUSED at %lu: offer %d, %s\n", (unsigned long)at, (int)o, aw_update_err_text(aw_pieces_err(&p)));
            return 1;
        }
        (void)aw_pieces_feed(&p, img + at, k, 1000);
        e = aw_pieces_end(&p, 1000);
        at += k;
        if (e == AW_PCS_FAILED || (e == AW_PCS_DONE) != (at == n)) {
            printf("REFUSED after %lu bytes: %s\n", (unsigned long)at, aw_update_err_text(aw_pieces_err(&p)));
            return 1;
        }
    }
    printf("TAKEN: %lu bytes written in %lu pieces, version \"%s\"; slot begun %lu, closed %lu, boot slot set %lu, dropped %lu\n",
           wrote, (unsigned long)((n + 65535) / 65536), aw_pieces_version(&p), begun, ended, booted, aborted);
    return booted == 1 && wrote == n ? 0 : 1;
}
