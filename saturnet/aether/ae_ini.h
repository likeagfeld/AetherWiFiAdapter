/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter: reads an ini text the way Python's configparser.ConfigParser() does with its
 * defaults, because that is how eaudunord's netlink.py reads netlink_config.ini (netlink.py:369-375):
 * "key = value" or "key: value" (the first of the two signs splits), keys lower-cased, full-line
 * comments only (# or ; after optional blanks; inside a value they are data), indented lines continue
 * the value above, a key or a section twice is an error, and so is a line that is neither.
 * Plain C, no allocation, tested on the PC against configparser itself (saturnet/tools/gen_oracle.py). */
#ifndef AE_INI_H
#define AE_INI_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define AE_INI_MAX_SECTIONS 64
#define AE_INI_MAX_KEYS 384

typedef struct {
    const char *key, *value; /* in the pool, zero-ended; value as written (see ae_ini_percent) */
    uint16_t sec;
} ae_ini_kv_t;

typedef struct {
    const char *sec[AE_INI_MAX_SECTIONS]; /* names as written between the brackets */
    int nsec;
    ae_ini_kv_t kv[AE_INI_MAX_KEYS];
    int nkv;
    int defaults;  /* index of the DEFAULT section, or -1 */
    int err_line;  /* 1-based line of the first fault, 0 when none */
    const char *err; /* what was wrong, or NULL */
} ae_ini_t;

/* 0 = read. Anything else: the whole text is refused (configparser raises), ini->err says why.
 * pool must hold n + 2 bytes; the strings of *ini live in it. */
int ae_ini_parse(ae_ini_t *ini, const char *text, size_t n, char *pool, size_t cap);

/* The value of key in section s, falling back to the DEFAULT section as configparser does; NULL if absent. */
const char *ae_ini_get(const ae_ini_t *ini, int s, const char *key);

/* configparser's value substitution as far as this firmware goes: "%%" becomes "%", in place.
 * 0 = done; -1 = a lone "%" (Python raises) or a "%(name)s" reference (Python would substitute; refused here). */
int ae_ini_percent(char *value);

/* The version netlink.py:240-251 sees: the first line containing "version" decides; blanks removed, the
 * digits after "version=". 0 = none or not a number (a version of 0 is treated the same). */
uint64_t ae_ini_version(const char *text, size_t n);

#ifdef __cplusplus
}
#endif
#endif
