// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: additions to SATURNET 0.7 (Copyright (C) 2026 shurBAYO) for a test on a
// store-bought BlueRetro adapter that stays inside the console, with no serial lead:
//   - everything SATURNET prints also goes into a memory ring, read over WiFi (port 8080, /log);
//   - the way back to the Aether firmware in the other flash slot (port 8080, /aether/back);
//   - the home network already stored by the Aether firmware is used when SATURNET has none.
//   - an Aether disc's call (7926) goes to the Aether helper's door (aether_net.h; one marked line in red.h calls it).
// SATURNET's cable and modem code is not touched. The code is in aether_shim.cpp and aether_net.h.
#pragma once
#include <Arduino.h>

#ifndef AETHER_HIS_LOG   // SATURNET 0.7 has no log over WiFi: ours
class AetherTee : public Print {
 public:
  void setTxBufferSize(size_t n);
  void begin(unsigned long baud);
  size_t write(uint8_t c) override;
  size_t write(const uint8_t* b, size_t n) override;
  using Print::write;
};
extern AetherTee aetherSerial;
#else                    // SATURNET 0.7.1 keeps a log itself (registro.h); port 8080 reads it through these, defined in aether_net.h
uint32_t aetherLogEnd();     // bytes written since start
uint32_t aetherLogSize();    // how many of the last ones are kept
void aetherLogRead(uint32_t from, char* out, uint32_t n);
#endif

// Fills red/clave from the Aether firmware's settings when SATURNET has no network of its own. Nothing is stored or printed.
void aetherRed(String& red, String& clave);

// The Aether disc's call (aether_net.h, compiled inside SATURNET's sketch). From the Aether firmware's settings:
// the helper's address; false when none is set or it is not an address. Nothing is stored or printed.
bool aetherHelper(char* host, size_t cap, unsigned* port);
const char* aetherFirmware();   // this firmware's version text
const char* aetherId();         // six hex digits of the adapter's address, as the Aether firmware sends them
// SATURNET's own counters, for the state page: good frames, bad frames, frame starts. Defined in aether_net.h.
void aetherCable(uint32_t v[3]);

// The dial list (aether_list.cpp; only in builds with -DAETHER_LIST).
struct AetherRoute {
  char name[48], host[128];
  uint8_t secret[255], magic[64];
  uint16_t port, secret_len, magic_len;
  uint32_t wait_ms;
  bool transparent, fix_ppp;
};
#ifdef AETHER_LIST
int aetherListRoute(const char* dialled, AetherRoute* out);   // ae_kind_t of ae_dial.h; *out filled for a server
void aetherListTick(bool busy);                               // from SATURNET's network task, between calls
void aetherSay(const char* line);                             // into SATURNET's log; defined in aether_net.h
#else
static inline void aetherListTick(bool) {}
#endif

#ifndef AETHER_HIS_LOG
#undef Serial                 // the core's own "#define Serial Serial0"
#define Serial aetherSerial   // from here on SATURNET's Serial.printf/println go through the tee (and still out of the UART)
#endif
