// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: between aether_shim.cpp and aether_list.cpp only (SATURNET's sketch does not see this).
#pragma once
#include "esp_http_server.h"
bool aetherAllowed(httpd_req_t* r);        // aether_shim.cpp: the X-Aether header and the adapter password; answers the request itself when not
#ifdef AETHER_LIST
void aetherListInit();                     // once, before anything else of the list
void aetherListServe(httpd_handle_t s);    // the list's pages on the port-8080 server
#endif
#ifdef AETHER_FW                           // Part 2's platform layer (fw/aefw_esp.cpp); builds without it get two empty calls
void aefwInit();                           // once, before setup(): takes its memory, reads the heap before WiFi
void aefwServe(httpd_handle_t s);          // its pages on the port-8080 server
void aefwTick();                           // from the shim's task, every 100 ms: the record a restart leaves behind
uint32_t aetherLogTail(char* out, uint32_t cap);   // aether_shim.cpp: the newest bytes of the log; how many
#else
static inline void aefwInit() {}
static inline void aefwServe(httpd_handle_t) {}
static inline void aefwTick() {}
#endif
