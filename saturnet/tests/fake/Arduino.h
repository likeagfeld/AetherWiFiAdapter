// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter, host tests only: just enough of the Arduino names for SATURNET's modem.h and our aether_net.h
// to compile on a PC. A stand-in written for the test, not the real core: what it proves is the logic, not the chip.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <string>
#include <algorithm>
using std::min;
using std::max;

uint32_t millis();
void vTaskDelay(uint32_t ticks);
#define pdMS_TO_TICKS(x) ((uint32_t)(x))
static inline size_t strlcpy(char* d, const char* s, size_t n) { size_t l = strlen(s); if (n) { size_t k = l < n - 1 ? l : n - 1; memcpy(d, s, k); d[k] = 0; } return l; }

class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c) {}
  String(const std::string& c) : s(c) {}
  unsigned length() const { return (unsigned)s.size(); }
  const char* c_str() const { return s.c_str(); }
  char operator[](int i) const { return s[(size_t)i]; }
  void toUpperCase() { for (auto& c : s) c = (char)toupper((unsigned char)c); }
  int indexOf(const char* t) const { size_t p = s.find(t); return p == std::string::npos ? -1 : (int)p; }
  String substring(int a) const { return String(s.substr((size_t)a)); }
  void remove(unsigned i) { s.erase(i); }
  String& operator+=(char c) { s += c; return *this; }
  String& operator=(const char* c) { s = c; return *this; }
};

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t* b, size_t n) { for (size_t i = 0; i < n; i++) write(b[i]); return n; }
  size_t printf(const char* f, ...) { char b[512]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b, f, a); va_end(a); if (n > (int)sizeof b - 1) n = sizeof b - 1; return write((const uint8_t*)b, (size_t)n); }
  size_t println(const char* t) { write((const uint8_t*)t, strlen(t)); return write((const uint8_t*)"\n", 1); }
};

class IPAddress {
 public:
  uint8_t o[4] = {0, 0, 0, 0};
  bool fromString(const char* t) {
    unsigned a, b, c, d; char x;
    if (sscanf(t, "%u.%u.%u.%u%c", &a, &b, &c, &d, &x) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
    o[0] = (uint8_t)a; o[1] = (uint8_t)b; o[2] = (uint8_t)c; o[3] = (uint8_t)d; return true;
  }
};

// The test's script for the network: see test_route.cpp.
struct FakeNet {
  bool dns_ok = true, connect_ok = true, open = false;
  uint32_t dns_ms = 0, connect_ms = 0;
  int dns_asked = 0, connects = 0, timeout_given = 0, port = 0;
  std::string in, out, host;                           // door -> adapter, adapter -> door
  void (*on_write)() = nullptr;
};
extern FakeNet net;
void fakeAdvance(uint32_t ms);

class WiFiClass {
 public:
  int hostByName(const char* h, IPAddress& ip) { net.dns_asked++; fakeAdvance(net.dns_ms); if (!net.dns_ok) return 0; ip.fromString("10.9.8.7"); (void)h; return 1; }
};
extern WiFiClass WiFi;

class WiFiClient {
 public:
  int connect(IPAddress ip, uint16_t port, int32_t timeout_ms) {
    char t[20]; snprintf(t, sizeof t, "%u.%u.%u.%u", ip.o[0], ip.o[1], ip.o[2], ip.o[3]);
    net.host = t; net.port = port; net.connects++; net.timeout_given = timeout_ms;
    if (!net.connect_ok) { fakeAdvance((uint32_t)timeout_ms); return 0; }
    fakeAdvance(net.connect_ms); net.open = true; return 1;
  }
  void setNoDelay(bool) {}
  size_t write(const uint8_t* b, size_t n) { if (!net.open) return 0; net.out.append((const char*)b, n); if (net.on_write) net.on_write(); return n; }
  int available() { return (int)net.in.size(); }
  int read(uint8_t* b, size_t n) { size_t k = min(n, net.in.size()); memcpy(b, net.in.data(), k); net.in.erase(0, k); return (int)k; }
  int read() { uint8_t c; return read(&c, 1) == 1 ? c : -1; }
  bool connected() { return net.open; }
  void stop() { net.open = false; net.in.clear(); }
};
