// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: between aether_shim.cpp and aether_list.cpp only (SATURNET's sketch does not see this).
#pragma once
#include "esp_http_server.h"
bool aetherAllowed(httpd_req_t* r);        // aether_shim.cpp: the X-Aether header and the adapter password; answers the request itself when not
#ifdef AETHER_LIST
void aetherListInit();                     // once, before anything else of the list
void aetherListServe(httpd_handle_t s);    // the list's pages on the port-8080 server
#endif
