/* SPDX-License-Identifier: GPL-3.0-only
 * Runs a file through the adapter's own upload checker (aw_update.c as flashed with 0.1.0) on
 * the PC, in 1 KB pieces as the web server delivers them. usage: upd_check file.bin slot_bytes */
#include "aw_update.h"
#include <stdio.h>
#include <stdlib.h>

static uint32_t written;
static int o_begin(void *c, uint32_t n) { (void)c; (void)n; return 0; }
static int o_write(void *c, const uint8_t *d, size_t n) { (void)c; (void)d; written += (uint32_t)n; return 0; }
static int o_end(void *c) { (void)c; return 0; }
static int o_boot(void *c) { (void)c; return 0; }
static void o_abort(void *c) { (void)c; }

int main(int argc, char **argv)
{
    static aw_update_t u;
    aw_update_ops_t ops = {o_begin, o_write, o_end, o_boot, o_abort, NULL};
    uint8_t buf[1024];
    FILE *f;
    long size;
    size_t n;
    aw_upd_err_t e;

    if (argc != 3 || !(f = fopen(argv[1], "rb"))) return 2;
    fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET);
    e = aw_update_begin(&u, &ops, "aether-wifi-adapter", (uint32_t)size, (uint32_t)strtoul(argv[2], NULL, 0));
    while (e == AW_UPD_OK && (n = fread(buf, 1, sizeof(buf), f)) > 0) e = aw_update_feed(&u, buf, n);
    if (e == AW_UPD_OK) e = aw_update_finish(&u); else aw_update_finish(&u);
    printf("%s: %ld bytes, written %u, version \"%s\": %s\n", argv[1], size, (unsigned)written, u.version, aw_update_err_text(e));
    return e == AW_UPD_OK ? 0 : 1;
}
