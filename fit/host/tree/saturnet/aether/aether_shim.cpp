// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: additions to SATURNET 0.7 for a test without a serial lead. See aether_shim.h.
// Own task, own web server on port 8080: SATURNET's server on port 80 and its tasks are left alone.
#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_image_format.h"
#include "esp_app_desc.h"
#include "esp_system.h"
#include "nvs.h"
#include "esp_mac.h"
#include "aether_shim.h"
#include "aether_priv.h"
extern "C" {
#include "ae_ring.h"
#include "ae_door.h"
#include "aw_portal.h"
}

#ifndef AETHER_HIS_LOG
#define AE_LOG_BYTES 32768
#endif
#define AE_PORT 8080
#define AE_BUTTON_MS 12000    // BOOT held this long: back to Aether (SATURNET itself opens its own network at 4 s)

#ifndef AETHER_HIS_LOG
static uint8_t logBuf[AE_LOG_BYTES];
static ae_ring_t ring;
static portMUX_TYPE ringLock = portMUX_INITIALIZER_UNLOCKED;
static volatile bool ringReady = false;
#endif
static httpd_handle_t server = nullptr;
static volatile bool confirmed = false, restartAsked = false;
static volatile int confirmErr = 0;
static char backNote[80] = "";
static volatile uint32_t setupMs = 0;                  // millis() when SATURNET's setup() reached our line; his cable loop starts right after setup()
static volatile uint32_t firstFrameMs = 0;             // millis() when the task first saw a good frame from a game (looked at every 100 ms)

#ifdef AETHER_HIS_LOG
// ---------------------------------------------------------------- SATURNET 0.7.1 keeps the log itself (registro.h): port 8080 reads his
static uint32_t logFirst(uint32_t end) { uint32_t size = aetherLogSize(); return end > size ? end - size : 0; }
#else
AetherTee aetherSerial;

// ---------------------------------------------------------------- the tee
static void keep(const uint8_t* b, size_t n) {
  if (!ringReady || !n) return;
  portENTER_CRITICAL(&ringLock);
  ae_ring_put(&ring, b, (uint32_t)n);
  portEXIT_CRITICAL(&ringLock);
}
#undef Serial                                          // below: the real UART. The core itself names it Serial0 ("#define Serial Serial0")
void AetherTee::setTxBufferSize(size_t n) { Serial0.setTxBufferSize(n); }
void AetherTee::begin(unsigned long baud) { Serial0.begin(baud); }
size_t AetherTee::write(uint8_t c) { keep(&c, 1); return Serial0.write(c); }
size_t AetherTee::write(const uint8_t* b, size_t n) { keep(b, n); return Serial0.write(b, n); }
#endif

// ---------------------------------------------------------------- the Aether firmware's settings (namespace "aw", read only)
static size_t awBlob(const char* key, void* out, size_t cap) {
  nvs_handle_t h;
  size_t n = cap;
  if (nvs_open("aw", NVS_READONLY, &h) != ESP_OK) return 0;
  if (nvs_get_blob(h, key, out, &n) != ESP_OK) n = 0;
  nvs_close(h);
  return n;
}

void aetherRed(String& red, String& clave) {
  setupMs = millis();
  if (red.length()) return;                            // SATURNET has its own: leave it
  char s[34] = "", p[66] = "";
  size_t n = awBlob(AW_K_SSID, s, sizeof s - 1), m = awBlob(AW_K_PASS, p, sizeof p - 1);
  s[n] = 0; p[m] = 0;
  if (s[0]) { red = s; clave = p; }
  memset(p, 0, sizeof p);
}

// The helper's address for an Aether disc's call: what the Aether firmware's set-up page stored.
bool aetherHelper(char* host, size_t cap, unsigned* port) {
  char h[72] = "", p[8] = "";
  size_t n = awBlob(AW_K_HELPER, h, sizeof h - 1), m = awBlob(AW_K_HPORT, p, sizeof p - 1);
  h[n] = 0; p[m] = 0;
  return n && ae_door_address(h, p, host, cap, port, (unsigned)atoi(AW_HELPER_PORT_DEFAULT)) == 0;
}
const char* aetherFirmware() { return esp_app_get_description()->version; }
const char* aetherId() {
  static char id[8] = "";
  if (!id[0]) { uint8_t mac[6] = {0}; esp_read_mac(mac, ESP_MAC_WIFI_STA); snprintf(id, sizeof id, "%02x%02x%02x", mac[3], mac[4], mac[5]); }
  return id;
}

// ---------------------------------------------------------------- the other slot
static const esp_partition_t* other() { return esp_ota_get_next_update_partition(nullptr); }

// Is the Aether firmware there and whole? Reads and checks the entire image (checksum and SHA-256), changes nothing.
static int otherWhy() {
  const esp_partition_t* o = other();
  esp_app_desc_t d;
  bool have = o && esp_ota_get_partition_description(o, &d) == ESP_OK;
  int why = ae_back_check(o != nullptr, have ? d.project_name : nullptr, 1);
  if (why == AE_BACK_OK) {
    esp_image_metadata_t m;
    esp_partition_pos_t pos = {o->address, o->size};
    if (esp_image_verify(ESP_IMAGE_VERIFY, &pos, &m) != ESP_OK) why = AE_BACK_BAD_IMAGE;
  }
  return why;
}

static int goBack() {
  int why = otherWhy();
  if (why == AE_BACK_OK && esp_ota_set_boot_partition(other()) != ESP_OK) why = AE_BACK_BAD_IMAGE;
  return why;
}

// ---------------------------------------------------------------- the pages
static bool allowed(httpd_req_t* r) {
  uint8_t blob[AW_ADMIN_BLOB];
  char h[160] = "";
  if (httpd_req_get_hdr_value_len(r, "X-Aether") == 0) {   // a plain web page cannot send this header
    httpd_resp_set_status(r, "403 Forbidden");
    httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"send the header X-Aether: 1\"}\n");
    return false;
  }
  if (awBlob(AW_K_ADMIN, blob, sizeof blob) != AW_ADMIN_BLOB) return true;   // no adapter password was ever set
  httpd_req_get_hdr_value_str(r, "Authorization", h, sizeof h);
  if (aw_portal_auth_ok(h, blob)) return true;
  httpd_resp_set_status(r, "401 Unauthorized");
  httpd_resp_set_hdr(r, "WWW-Authenticate", "Basic realm=\"adapter\"");
  httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"the adapter password is needed\"}\n");
  return false;
}

bool aetherAllowed(httpd_req_t* r) { return allowed(r); }

static esp_err_t hLog(httpd_req_t* r) {
  static char piece[1024];                             // one request at a time (one server task)
  char q[48] = "", v[16] = "", n1[12], n2[12];
  uint32_t from = 0, end;
  if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "from", v, sizeof v) == ESP_OK) from = strtoul(v, nullptr, 10);
#ifdef AETHER_HIS_LOG
  end = aetherLogEnd();
  uint32_t first = logFirst(end);
#else
  portENTER_CRITICAL(&ringLock);
  end = ring.total;
  uint32_t first = ae_ring_first(&ring);
  portEXIT_CRITICAL(&ringLock);
#endif
  if (from < first) from = first;
  if (from > end) from = end;
  snprintf(n1, sizeof n1, "%lu", (unsigned long)from);
  snprintf(n2, sizeof n2, "%lu", (unsigned long)end);
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  httpd_resp_set_hdr(r, "X-Log-From", n1);             // number of the first byte in this answer
  httpd_resp_set_hdr(r, "X-Log-Next", n2);             // ask for ?from=<this> next time
  while (from < end) {
    uint32_t f = from, n;
#ifdef AETHER_HIS_LOG
    n = min((uint32_t)sizeof piece, end - from);
    aetherLogRead(f, piece, n);
    uint32_t still = logFirst(aetherLogEnd());         // his ring went on meanwhile: were these bytes still there?
    if (still > f) { if (still >= end) break; from = still; continue; }
#else
    portENTER_CRITICAL(&ringLock);
    n = ae_ring_get(&ring, &f, piece, min((uint32_t)sizeof piece, end - from));
    portEXIT_CRITICAL(&ringLock);
#endif
    if (!n) break;
    if (httpd_resp_send_chunk(r, piece, n) != ESP_OK) return ESP_FAIL;
    from = f + n;                                      // f moved up if the ring overtook us
  }
  return httpd_resp_send_chunk(r, nullptr, 0);
}

static const char* stateText(const esp_partition_t* p) {
  esp_ota_img_states_t s;
  if (!p || esp_ota_get_state_partition(p, &s) != ESP_OK) return "none";
  switch (s) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
  }
}

static esp_err_t hState(httpd_req_t* r) {
  static char b[896];
  char hh[64] = ""; unsigned hp = 0; uint32_t cable[3];
  bool helper = aetherHelper(hh, sizeof hh, &hp);
#ifdef AETHER_HIS_LOG
  uint32_t logNext = aetherLogEnd(), logStart = logFirst(logNext);
#else
  uint32_t logNext = ring.total, logStart = ae_ring_first(&ring);
#endif
  aetherCable(cable);
  const esp_partition_t *me = esp_ota_get_running_partition(), *o = other();
  const esp_app_desc_t* d = esp_app_get_description();
  esp_app_desc_t od;
  bool have = o && esp_ota_get_partition_description(o, &od) == ESP_OK;
  bool con = WiFi.status() == WL_CONNECTED;
  snprintf(b, sizeof b,
           "{\"firmware\":\"%.31s\",\"slot\":\"%s\",\"slot_state\":\"%s\",\"kept\":%s,\"keep_error\":%d,"
           "\"other_slot\":\"%s\",\"other_project\":\"%.31s\",\"other_version\":\"%.31s\",\"other_state\":\"%s\",\"can_go_back\":%s,"
           "\"uptime_s\":%lu,\"reset_reason\":%d,\"wifi\":%s,\"rssi\":%d,\"ip\":\"%s\",\"heap_free\":%lu,\"heap_min\":%lu,"
           "\"log_first\":%lu,\"log_next\":%lu,\"helper_set\":%s,\"helper\":\"%s\",\"helper_port\":%u,"
           "\"frames_good\":%lu,\"frames_bad\":%lu,\"frame_starts\":%lu,\"setup_ms\":%lu,\"first_good_frame_ms\":%lu,\"note\":\"%s\"}\n",
           d->version, me ? me->label : "?", stateText(me), confirmed ? "true" : "false", confirmErr,
           o ? o->label : "", have ? od.project_name : "", have ? od.version : "", stateText(o),
           ae_back_check(o != nullptr, have ? od.project_name : nullptr, 1) == AE_BACK_OK ? "true" : "false",
           (unsigned long)(millis() / 1000), (int)esp_reset_reason(), con ? "true" : "false", con ? (int)WiFi.RSSI() : 0,
           con ? WiFi.localIP().toString().c_str() : "", (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(),
           (unsigned long)logStart, (unsigned long)logNext, helper ? "true" : "false", hh, hp,
           (unsigned long)cable[0], (unsigned long)cable[1], (unsigned long)cable[2], (unsigned long)setupMs, (unsigned long)firstFrameMs, backNote);
  httpd_resp_set_type(r, "application/json");
  return httpd_resp_sendstr(r, b);
}

static esp_err_t hBack(httpd_req_t* r) {
  char b[200];
  httpd_resp_set_type(r, "application/json");
  if (!allowed(r)) return ESP_OK;
  int why = goBack();
  if (why != AE_BACK_OK) {
    snprintf(b, sizeof b, "{\"ok\":false,\"msg\":\"Not switched: %s. SATURNET keeps running.\"}\n", ae_back_text(why));
    httpd_resp_set_status(r, "409 Conflict");
    return httpd_resp_sendstr(r, b);
  }
  restartAsked = true;
  return httpd_resp_sendstr(r, "{\"ok\":true,\"msg\":\"Restarting into the Aether firmware in the other slot.\"}\n");
}

// "Keep SATURNET across power cycles". Only after the same password check and the same look at the Aether image that the
// way back needs: if any of that does not work on this adapter, it shows while a power cycle still returns to Aether.
static esp_err_t hKeep(httpd_req_t* r) {
  char b[200];
  httpd_resp_set_type(r, "application/json");
  if (!allowed(r)) return ESP_OK;
  int why = otherWhy();
  if (why != AE_BACK_OK) {
    snprintf(b, sizeof b, "{\"ok\":false,\"msg\":\"Not kept: %s. A power cycle still returns to the other slot.\"}\n", ae_back_text(why));
    httpd_resp_set_status(r, "409 Conflict");
    return httpd_resp_sendstr(r, b);
  }
  esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
  confirmErr = (int)e;
  confirmed = e == ESP_OK;
  snprintf(b, sizeof b, confirmed ? "{\"ok\":true,\"msg\":\"SATURNET now stays across power cycles. Back to Aether: POST /aether/back, or BOOT held 12 s.\"}\n"
                                  : "{\"ok\":false,\"msg\":\"Not kept: the bootloader data could not be written (%d).\"}\n", (int)e);
  return httpd_resp_sendstr(r, b);
}

static esp_err_t hRestart(httpd_req_t* r) {
  httpd_resp_set_type(r, "application/json");
  if (!allowed(r)) return ESP_OK;
  restartAsked = true;
  return httpd_resp_sendstr(r, confirmed ? "{\"ok\":true,\"msg\":\"Restarting SATURNET.\"}\n"
                                         : "{\"ok\":true,\"msg\":\"Restarting. SATURNET was not kept yet, so the Aether firmware comes up.\"}\n");
}

static void serve() {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.server_port = AE_PORT;
  c.ctrl_port = 32769;
  c.core_id = 0;
  c.stack_size = 8192;
  c.max_open_sockets = 3;
  c.lru_purge_enable = true;
  c.max_uri_handlers = 14;
  if (httpd_start(&server, &c) != ESP_OK) { server = nullptr; return; }
  static const httpd_uri_t u[] = {
    {"/log", HTTP_GET, hLog, nullptr}, {"/aether", HTTP_GET, hState, nullptr},
    {"/aether/keep", HTTP_POST, hKeep, nullptr}, {"/aether/back", HTTP_POST, hBack, nullptr}, {"/aether/restart", HTTP_POST, hRestart, nullptr}};
  for (auto& x : u) httpd_register_uri_handler(server, &x);
#ifdef AETHER_LIST
  aetherListServe(server); aefwServe(server);
#endif
}

#ifdef AETHER_FW
// The newest bytes of the log, for the record a restart leaves behind (fw/aefw_esp.cpp).
uint32_t aetherLogTail(char* out, uint32_t cap) {
#ifdef AETHER_HIS_LOG
  (void)out; (void)cap; return 0;
#else
  if (!ringReady) return 0;
  portENTER_CRITICAL(&ringLock);
  uint32_t first = ae_ring_first(&ring), end = ring.total, from = end - first > cap ? end - cap : first;
  uint32_t n = ae_ring_get(&ring, &from, out, cap);
  portEXIT_CRITICAL(&ringLock);
  return n;
#endif
}
#endif

// ---------------------------------------------------------------- the task
static void task(void*) {
  uint32_t held = 0;
  bool named = false; (void)named;
  esp_ota_img_states_t st;
  vTaskDelay(pdMS_TO_TICKS(2000));                     // SATURNET's setup() first: it sets up the button pin and the radio
  confirmed = esp_ota_get_state_partition(esp_ota_get_running_partition(), &st) == ESP_OK && st == ESP_OTA_IMG_VALID;
  while (true) {
    uint32_t t = millis();
    bool con = WiFi.status() == WL_CONNECTED;
    bool net = con || (WiFi.getMode() & WIFI_MODE_AP);
    if (!server && net) serve();
#ifndef AETHER_HIS_LOG                                 // 0.7.1 names the adapter itself (saturnet.local); a second name would fight his
    if (con && !named) { named = true; if (MDNS.begin("aether-adapter")) MDNS.addService("http", "tcp", AE_PORT); }
#endif
    if (!firstFrameMs) { uint32_t v[3]; aetherCable(v); if (v[0]) firstFrameMs = t ? t : 1; }
    if (digitalRead(0)) held = 0;                      // the BOOT button, read only (SATURNET set the pin up)
    else if (!held) held = t ? t : 1;
    else if (t - held > AE_BUTTON_MS) {
      held = t;
      int why = goBack();
      strlcpy(backNote, why == AE_BACK_OK ? "button: going back to Aether" : ae_back_text(why), sizeof backNote);
      if (why == AE_BACK_OK) restartAsked = true;
    }
    aefwTick();
    if (restartAsked) { vTaskDelay(pdMS_TO_TICKS(1500)); ESP.restart(); }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// The Arduino core asks this before setup(): true = do not tell the bootloader yet that this firmware works.
// Until POST /aether/keep does, any restart or power cycle brings the Aether firmware back.
extern "C" bool verifyRollbackLater() { return true; }

// The Arduino core calls this once, before setup().
extern "C" void initVariant() {
#ifndef AETHER_HIS_LOG
  ae_ring_init(&ring, logBuf, sizeof logBuf);
  ringReady = true;
#endif
#ifdef AETHER_LIST
  aetherListInit(); aefwInit();
#endif
  WiFi.persistent(false);                              // like the Aether firmware: the radio library keeps no second copy of the network password in flash
  xTaskCreatePinnedToCore(task, "aether", 8192, nullptr, 1, nullptr, 0);
}
