/* SPDX-License-Identifier: GPL-3.0-only
 * What SATURNET 0.7.1's modem.h needs from Arduino, for the PC only, so that the test can run the upstream
 * file itself, unchanged, beside aw_modem.c and compare the two byte for byte. Nothing here ships. */
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
using std::max;

static uint32_t ref_now;
static inline uint32_t millis() { return ref_now; }

class String {
    std::string s;
public:
    String() {}
    String(const char *c) : s(c) {}
    String(const std::string &c) : s(c) {}
    int length() const { return (int)s.size(); }
    const char *c_str() const { return s.c_str(); }
    char operator[](int i) const { return i >= 0 && i < (int)s.size() ? s[(size_t)i] : 0; }
    int indexOf(const char *w) const { size_t p = s.find(w); return p == std::string::npos ? -1 : (int)p; }
    String substring(int a) const { return String(s.substr((size_t)a)); }
    void toUpperCase() { for (auto &c : s) c = (char)toupper((unsigned char)c); }
    void remove(int i) { s.erase((size_t)i); }
    explicit String(int v) : s(std::to_string(v)) {}
    String substring(int a, int b) const { if (a < 0) a = 0; if (b > (int)s.size()) b = (int)s.size(); return a < b ? String(s.substr((size_t)a, (size_t)(b - a))) : String(); }
    friend String operator+(const String &a, const String &b) { return String(a.s + b.s); }
    friend String operator+(const String &a, const char *b) { return String(a.s + b); }
    String &operator+=(char c) { s += c; return *this; }
    String &operator=(const char *c) { s = c; return *this; }
};
static void (*ref_log_hook)(const char *, va_list);
static struct RefLog {
    void printf(const char *f, ...) { if (ref_log_hook) { va_list ap; va_start(ap, f); ref_log_hook(f, ap); va_end(ap); } }
    void println(const char *) {}
} Log;
#define Serial Log /* 0.7 prints there; 0.7.1 to Log: the two modem.h files differ in nothing else */
static inline size_t ref_strlcpy(char *d, const char *s, size_t cap)
{
    size_t n = strlen(s);
    if (cap) { size_t c = n < cap - 1 ? n : cap - 1; memcpy(d, s, c); d[c] = 0; }
    return n;
}
#define strlcpy ref_strlcpy
/* saturnet_071.ino:61-65 */
static uint16_t crc16(const uint8_t *p, int n)
{
    uint16_t c = 0xFFFF;
    while (n--) { c ^= (uint16_t)(*p++ << 8); for (int k = 0; k < 8; k++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1); }
    return c;
}
