// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: the call an Aether disc makes (ATS91=15S92=15DT7926) goes to the helper's door instead of a
// server: TCP to the address in the adapter's settings, "AWA 1 <firmware> <id>\n" out, "AWH 1 <version> OK\n" back,
// then the bytes as they are (docs/HELPER-SIDE.md). Compiled inside SATURNET's sketch, after his modem.h, red.h and
// enlace2.h, whose queues, call state and counters it uses as his own conServidor() does. His files are not changed
// beyond the marked lines that call aetherCall().
#pragma once
#include "aether_shim.h"
extern "C" {
#include "ae_dial.h"
#include "ae_door.h"
#include "ae_auth.h"
}
#ifdef AETHER_HIS_LOG
#define AE_LOG Log                                     // SATURNET 0.7.1 prints with Log (registro.h) ...
uint32_t aetherLogEnd() { return rFin; }
uint32_t aetherLogSize() { return R_TAM; }
void aetherLogRead(uint32_t from, char* out, uint32_t n) { rLee(from, out, n); }
#else
#define AE_LOG Serial                                  // ... and 0.7 with Serial
#endif

// The lobby reads a wait of 10 s or more as "a helper is there but busy": a call that cannot be made says so sooner.
const uint32_t AE_DOOR_CONNECT_MS = 4000, AE_DOOR_TOTAL_MS = 8000;

// The call itself: bytes both ways until the Saturn hangs up or the other side closes. As his conServidor() does it,
// without the hex dump. fix: netlink.py's "ppp_fix_delimiters", both ways (netlink.py:2000, :2025).
static const char* aePipe(WiFiClient& c, bool fix, const char* tag, const char* closed) {
  uint32_t down = 0, up = 0, tLog = millis();
  uint8_t b[256], f[2 * 256 + 1];
  int flagDown = 0, flagUp = 0;
  while (!mCuelga && (c.connected() || c.available())) {
    int room = fix ? (aSaturn.cabe() - 1) / 2 : aSaturn.cabe();
    int n = min(min((int)c.available(), room), (int)sizeof b);
    if (n > 0 && (n = c.read(b, (size_t)n)) > 0) {
      if (fix) { int m = (int)ae_ppp_fix(b, (size_t)n, f, &flagDown); for (int i = 0; i < m; i++) aSaturn.mete(f[i]); }
      else for (int i = 0; i < n; i++) aSaturn.mete(b[i]);
      down += (uint32_t)n;
    }
    int k = 0;
    while (k < (int)sizeof b && aServidor.hay()) b[k++] = aServidor.saca();
    if (k) {
      const uint8_t* out = b; int m = k;
      if (fix) { m = (int)ae_ppp_fix(b, (size_t)k, f, &flagUp); out = f; }
      if (m && (int)c.write(out, (size_t)m) != m) break;
      up += (uint32_t)k;
    }
    if (millis() - tLog > 5000) { tLog = millis(); AE_LOG.printf("[%s] received %lu, sent %lu\n", tag, (unsigned long)down, (unsigned long)up); }
    if (n <= 0 && !k) vTaskDelay(1);
  }
  bool mine = mCuelga;
  c.stop();
  mEnlace = CORTADO;
  AE_LOG.printf("[%s] end: received %lu, sent %lu\n", tag, (unsigned long)down, (unsigned long)up);
  return mine ? "la Saturn ha colgado" : closed;
}

static const char* aeDoor() {
  static WiFiClient c;
  static char why[64];
  char host[64], line[100], ver[24];
  unsigned port = 0;
  uint32_t t0 = millis();
  fase = "calling the Aether helper";
  if (!aetherHelper(host, sizeof host, &port)) return "no helper address is set on the adapter";
  IPAddress ip;
  if (!ip.fromString(host) && !WiFi.hostByName(host, ip)) return "the helper's name was not found";
  if (millis() - t0 >= AE_DOOR_TOTAL_MS - AE_DOOR_CONNECT_MS) return "finding the helper took too long";
  AE_LOG.printf("[aether] calling the helper at %s:%u\n", host, port);
  if (!c.connect(ip, (uint16_t)port, (int32_t)AE_DOOR_CONNECT_MS)) return "the helper does not answer";
  c.setNoDelay(true);
  int n = ae_door_hello(line, sizeof line, aetherFirmware(), aetherId(), nullptr), k = 0, a = AE_DOOR_BAD;
  bool ended = false;
  if (n > 0 && (int)c.write((const uint8_t*)line, (size_t)n) == n) {
    while (!ended && k < (int)sizeof line - 1 && millis() - t0 < AE_DOOR_TOTAL_MS && (c.connected() || c.available())) {
      int b = c.available() ? c.read() : -1;           // one byte at a time: what follows the line is the call's
      if (b < 0) { vTaskDelay(1); continue; }
      if (b == '\n') ended = true; else line[k++] = (char)b;
    }
  }
  line[k] = 0;
  if (ended) a = ae_door_answer(line, ver, sizeof ver, why, sizeof why);
  if (a != AE_DOOR_OK) {
    c.stop();
    if (a == AE_DOOR_NO) { AE_LOG.printf("[aether] the helper said no: %s\n", why); return why[0] ? why : "the helper said no"; }
    return ended ? "that address is not an Aether helper's door" : "the helper's door did not answer in time";
  }
  if (!mMarcado) { c.stop(); return "the Saturn stopped waiting"; }
  aSaturn.l = aSaturn.e; aServidor.l = aServidor.e; mCuelga = false;
  __sync_synchronize();
  mEnlace = CONECTADO;
  fase = "Aether helper";
  AE_LOG.printf("[aether] CONNECTED to the helper (version %s) after %lu ms\n", ver, (unsigned long)(millis() - t0));
  return aePipe(c, false, "aether", "the helper closed the call");
}

// nullptr: not an Aether disc's number, SATURNET's own rules go on. Otherwise the call was ours; how it ended.
#ifndef AETHER_LIST
static const char* aetherCall() {
  const ae_route_t* r;
  return ae_dial_route(nullptr, mNumero, &r) == AE_R_HELPER ? aeDoor() : nullptr;
}
#else
// A server from the dial list (eaudunord's file, My additions, the built-in ones), as netlink.py calls it:
// "transparent" = the bytes as they are (netlink.py:1887); otherwise the sign-in first when the entry has a
// secret (:2186-2221): magic, one length byte, the secret; one byte 01 back within auth_timeout.
static const char* aeServer(const AetherRoute& r) {
  static WiFiClient c;
  uint8_t hello[64 + 1 + 255];
  fase = r.name;
  AE_LOG.printf("[list] calling %s (%s:%u)\n", r.name, r.host, (unsigned)r.port);
  IPAddress ip;
  if (!ip.fromString(r.host) && !WiFi.hostByName(r.host, ip)) return "no encuentro el servidor (DNS)";
  if (!c.connect(ip, r.port, r.transparent ? 5000 : 10000)) return "el servidor no contesta";   // netlink.py:1911, :2162
  c.setNoDelay(true);
  int n = r.transparent ? 0 : ae_auth_frame(r.magic, r.magic_len, r.secret, r.secret_len, hello, sizeof hello);
  if (n < 0) { c.stop(); return "the sign-in of that entry cannot be sent"; }
  if (n > 0) {
    uint8_t answer = 0; int got = 0;
    if ((int)c.write(hello, (size_t)n) == n)
      for (uint32_t t = millis(); !got && millis() - t < r.wait_ms && (c.connected() || c.available());) { if (c.available()) got = c.read(&answer, 1); else vTaskDelay(1); }
    if (!ae_auth_answer_ok(&answer, got > 0 ? 1 : 0)) { c.stop(); AE_LOG.printf("[list] %s refused the sign-in\n", r.name); return "the server refused the sign-in"; }
  }
  if (!mMarcado) { c.stop(); return "the Saturn stopped waiting"; }
  aSaturn.l = aSaturn.e; aServidor.l = aServidor.e; mCuelga = false;
  __sync_synchronize();
  mEnlace = CONECTADO;
  AE_LOG.printf("[list] CONNECTED to %s\n", r.name);
  return aePipe(c, r.fix_ppp, "list", "el servidor ha cortado");
}

static const char* aetherCall() {
  static AetherRoute r;
  switch (aetherListRoute(mNumero, &r)) {
    case AE_R_HELPER: return aeDoor();
    case AE_R_SERVER: return aeServer(r);
    case AE_R_REFUSED: return "that number is on the list but cannot be used from the adapter";
    default: return nullptr;                           // not on any list: SATURNET's own rules
  }
}
#endif

#ifdef AETHER_LIST
void aetherSay(const char* line) { AE_LOG.println(line); }
#endif
void aetherCable(uint32_t v[3]) { v[0] = mTramas; v[1] = mMalas; v[2] = e2Inicios; }
