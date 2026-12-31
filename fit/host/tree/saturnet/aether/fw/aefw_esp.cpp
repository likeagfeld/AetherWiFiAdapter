// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter, Part 2: the platform layer's port on the adapter (see aefw.h): the helper task with its fixed
// stack, the UDP socket (aefw_sock.c on lwIP), the secure request, stored values in the settings area "aefw", and the
// measurements on the port-8080 server: GET /aether/fw (numbers) and POST /aether/fw/do (ask for one).
// Only in builds with -DAETHER_FW. The helper task is off until asked for: without a POST this build runs as t4 does.
// Static data: three pointers and a flag; everything else is taken from the heap.
#ifdef AETHER_FW
#ifndef AEFW_NO_MPI
#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS      // before the first header that pulls in mbedtls's big numbers: their functions are declared only with this
#endif
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "aether_shim.h"
#include "aether_priv.h"
#include "aefw.h"
extern "C" {
#include "ael_link.h"
#include "ae_list.h"
}
#ifndef AEFW_NO_MPI
#if __has_include(<mbedtls/bignum.h>)
#include <mbedtls/bignum.h>
#define AEFW_MPI 1
#elif __has_include(<mbedtls/private/bignum.h>)
#include <mbedtls/private/bignum.h>
#define AEFW_MPI 1
#endif
#endif
#if __has_include("esp_bt.h") && defined(CONFIG_BT_ENABLED)    // the header is there even in a build without Bluetooth
#include "esp_bt.h"
#define AEFW_BT 1
#endif

#define AEFW_JOB_STACK 12288   // as SATURNET's network task, which already carries a secure request
#define J_TLS 1u
#define J_POW 2u
#define J_NV 4u

struct AefwChip {
  int sock;
  volatile bool helperWanted, helperRuns;
  volatile uint32_t job;                    // what the job task is doing now (J_ bits), 0: none
  uint32_t jobStackLeft, nvMs, linkCheck;
  int nvResult;
  aefw_heap_t atStart, atNet;               // before WiFi; when the port-8080 server came up
  char url[200];
  int httpCode, tlsErr;                     // the last secure request: the HTTP client's code, the TLS library's last error
};
static aefw_t* fw = nullptr;
static AefwChip* chip = nullptr;
static TaskHandle_t helper = nullptr;

// RFC 3526 group 14, the links' prime (checked against the SPEC's dh_prime by tests/fw/test_fw_tools.py).
static const char PRIME_HEX[] =
  "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74"
  "020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F1437"
  "4FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
  "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF05"
  "98DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB"
  "9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
  "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF695581718"
  "3995497CEA956AE515D2261898FA051015728E5A8AACAA68FFFFFFFFFFFFFFFF";

// ---------------------------------------------------------------- the port
static void heapNow(aefw_heap_t* h) {
  h->total = (uint32_t)heap_caps_get_total_size(MALLOC_CAP_8BIT);
  h->free_now = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_8BIT);
  h->lowest = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
  h->largest = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
}
static int portSend(void*, uint32_t ip, uint16_t port, const uint8_t* d, size_t n) { return chip->sock < 0 ? -1 : aefw_sock_send(chip->sock, ip, port, d, n); }
static int portRecv(void*, uint8_t* b, size_t cap, uint32_t* ip, uint16_t* port) { return chip->sock < 0 ? 0 : aefw_sock_recv(chip->sock, b, cap, ip, port); }
static uint64_t portNow(void*) { return (uint64_t)esp_timer_get_time(); }
static void portRandom(void*, uint8_t* out, size_t n) { esp_fill_random(out, n); }
static void portHeap(void*, aefw_heap_t* h) { heapNow(h); }
static uint32_t portStack(void*) { return (uint32_t)uxTaskGetStackHighWaterMark(nullptr); }
static void portLog(void*, const char* line) { Serial.println(line); }

static int portNvGet(void*, const char* key, void* out, size_t cap) {
  nvs_handle_t h;
  size_t n = cap;
  if (nvs_open("aefw", NVS_READONLY, &h) != ESP_OK) return -1;
  esp_err_t e = nvs_get_blob(h, key, out, &n);
  nvs_close(h);
  return e == ESP_OK ? (int)n : -1;
}
static int portNvSet(void*, const char* key, const void* d, size_t n) {
  nvs_handle_t h;
  if (nvs_open("aefw", NVS_READWRITE, &h) != ESP_OK) return -1;
  esp_err_t e = nvs_set_blob(h, key, d, n);
  if (e == ESP_OK) e = nvs_commit(h);
  nvs_close(h);
  return e == ESP_OK ? 0 : -1;
}

// The secure request: one connection, opened and closed here; nothing of it lives on after the return.
static int portHttps(void*, const aefw_req_t* q, aefw_resp_t* a) {
  if (strncmp(q->url, "https://", 8)) return AEFW_E_ARG;
  uint32_t limit = q->timeout_ms ? q->timeout_ms : 10000, t0 = millis();
  WiFiClientSecure c;
  c.setHandshakeTimeout(8);                              // seconds
  if (q->ca_pem) c.setCACert(q->ca_pem); else c.setInsecure();
  HTTPClient h;
  h.setConnectTimeout(6000); h.setTimeout(8000); h.setReuse(false);
  h.setUserAgent(q->agent ? q->agent : "aether-adapter");
  if (!h.begin(c, q->url)) return AEFW_E_IO;
  int code = !strcmp(q->method, "POST") ? h.POST((uint8_t*)q->body, q->body_len) : h.GET();
  char why[8];
  chip->httpCode = code; chip->tlsErr = c.lastError(why, sizeof why);
  if (code < 0) { h.end(); return AEFW_E_IO; }
  a->status = code;
  int len = h.getSize();                                 // -1: the server did not say
  WiFiClient* s = h.getStreamPtr();
  size_t seen = 0;
  while (s && (len < 0 || seen < (size_t)len) && millis() - t0 < limit && (s->connected() || s->available())) {
    uint8_t over[32];
    bool full = a->len >= a->cap;
    int k = s->available() ? s->read(full ? over : a->buf + a->len, full ? sizeof over : a->cap - a->len) : 0;
    if (k > 0) { seen += (size_t)k; if (full) { a->truncated = 1; break; } a->len += (size_t)k; }
    else vTaskDelay(pdMS_TO_TICKS(5));
  }
  h.end();
  return AEFW_OK;
}

#ifdef AEFW_MPI
static int portPow(void*, const uint8_t* base, const uint8_t exp[32], uint8_t out[256]) {
  mbedtls_mpi B, E, P, R;
  uint8_t prime[256];
  for (int i = 0; i < 256; i++) {
    char hi = PRIME_HEX[2 * i], lo = PRIME_HEX[2 * i + 1];
    prime[i] = (uint8_t)(((hi <= '9' ? hi - '0' : hi - 'A' + 10) << 4) | (lo <= '9' ? lo - '0' : lo - 'A' + 10));
  }
  mbedtls_mpi_init(&B); mbedtls_mpi_init(&E); mbedtls_mpi_init(&P); mbedtls_mpi_init(&R);
  int r = mbedtls_mpi_read_binary(&P, prime, sizeof prime);
  if (!r) r = base ? mbedtls_mpi_read_binary(&B, base, 256) : mbedtls_mpi_lset(&B, 2);
  if (!r) r = mbedtls_mpi_read_binary(&E, exp, 32);
  if (!r) r = mbedtls_mpi_exp_mod(&R, &B, &E, &P, nullptr);
  if (!r) r = mbedtls_mpi_write_binary(&R, out, 256);
  mbedtls_mpi_free(&B); mbedtls_mpi_free(&E); mbedtls_mpi_free(&P); mbedtls_mpi_free(&R);
  return r ? -1 : 0;
}
#define AEFW_POW portPow
#define AEFW_HAS_POW 1
#else
#define AEFW_POW nullptr
#define AEFW_HAS_POW 0
#endif

// ---------------------------------------------------------------- the helper task: fixed stack, one turn a tick, never waits
static void helperTask(void*) {
  while (chip->helperWanted) { aefw_step(fw); vTaskDelay(1); }
  chip->helperRuns = false;
  vTaskDelete(nullptr);
}
static bool helperOn() {
  if (chip->helperRuns) return true;
  if (chip->sock < 0) chip->sock = aefw_sock_open((uint16_t)AEFW_UDP_PORT);
  if (chip->sock < 0) return false;
  chip->helperWanted = true; chip->helperRuns = true;
  if (xTaskCreatePinnedToCore(helperTask, "aefw", AEFW_STACK_BYTES, nullptr, 2, &helper, 0) != pdPASS) {
    chip->helperRuns = chip->helperWanted = false;
    aefw_sock_close(chip->sock); chip->sock = -1;
    return false;
  }
  return true;
}
static void helperOff() {
  chip->helperWanted = false;
  for (int i = 0; i < 50 && chip->helperRuns; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (!chip->helperRuns) { helper = nullptr; aefw_sock_close(chip->sock); chip->sock = -1; aefw_rest(fw); }
}

// ---------------------------------------------------------------- the slow jobs, in a task of their own for as long as one runs
// The library as it stands is linked and run once: a frame through its encoder and back through its decoder.
static uint32_t linkCheck() {
  static const uint8_t body[5] = {0xA5, 0x00, 0x7D, 0x01, 0xFF};
  uint8_t wire[AEL_FRAME_MAX];
  ael_dec_t* d = (ael_dec_t*)calloc(1, sizeof(ael_dec_t));
  ael_frame_t f;
  int got = 0;
  if (!d) return 0;
  size_t n = ael_enc_frame(0x21, 7, body, sizeof body, wire, sizeof wire);
  ael_dec_init(d);
  size_t took = n ? ael_dec_feed(d, wire, n, &f, &got) : 0;
  bool ok = n && took == n && got == 1 && f.type == 0x21 && f.seq == 7 && f.len == sizeof body && !memcmp(f.body, body, sizeof body);
  free(d);
  return ok ? (uint32_t)n : 0;                           // the frame's length on the wire; 0: the check failed
}

static void jobTask(void* arg) {
  uint32_t what = (uint32_t)(uintptr_t)arg, a[3], b[3];
  char line[320];
  aetherCable(a); vTaskDelay(pdMS_TO_TICKS(300)); aetherCable(b);
  if (a[0] != b[0]) Serial.println("[fw] not now: a game is talking to the modem");
  else {
    if (what & J_TLS) {
      uint8_t* buf = (uint8_t*)malloc(2048);
      aefw_req_t q = {"GET", chip->url, nullptr, nullptr, nullptr, 0, 10000};
      aefw_resp_t r = {buf, 2048, 0, 0, 0};
      int res = buf ? aefw_https(fw, &q, &r) : AEFW_E_IO;
      const aefw_meas_t* m = aefw_meas(fw);
      snprintf(line, sizeof line, "[fw] secure request: result %d, status %d, %lu B in %lu ms; heap before %lu (largest %lu), lowest seen %lu (largest %lu, %lu samples), after %lu; lowest ever %lu -> %lu; job stack never used %u; client code %d, library error %d",
               res, (int)m->tls_status, (unsigned long)m->tls_len, (unsigned long)m->tls_ms, (unsigned long)m->tls_before.free_now, (unsigned long)m->tls_before.largest,
               (unsigned long)m->tls_low_free, (unsigned long)m->tls_low_largest, (unsigned long)m->tls_samples, (unsigned long)m->tls_after.free_now,
               (unsigned long)m->tls_before.lowest, (unsigned long)m->tls_after.lowest, (unsigned)uxTaskGetStackHighWaterMark(nullptr), chip->httpCode, chip->tlsErr);
      Serial.println(line);
      free(buf);
    }
    if (what & J_POW) { chip->linkCheck = linkCheck(); aefw_measure_pow(fw); }
    if (what & J_NV) {                                   // a test value under its own key: written, read back, timed
      uint8_t v[8], w[8] = {0};
      uint32_t t0 = millis();
      esp_fill_random(v, sizeof v);
      int s = aefw_nv_save(fw, "t", v, sizeof v);
      chip->nvMs = millis() - t0;
      chip->nvResult = s != AEFW_OK ? s : aefw_nv_load(fw, "t", w, sizeof w) == (int)sizeof w && !memcmp(v, w, sizeof v) ? 1 : AEFW_E_NONE;
      snprintf(line, sizeof line, "[fw] stored value: result %d (1 = written and read back), %lu ms", chip->nvResult, (unsigned long)chip->nvMs);
      Serial.println(line);
    }
  }
  chip->jobStackLeft = (uint32_t)uxTaskGetStackHighWaterMark(nullptr);
  chip->job = 0;
  vTaskDelete(nullptr);
}

// ---------------------------------------------------------------- what a restart leaves behind
// Kept in memory that a restart does not clear while the adapter has power (not a power cycle): every 2 s the heap,
// the stacks and the newest 2 KB of the log; in a crash also the reason, the place and the call chain. At the next
// start of THIS firmware the record is copied, stored in the settings area and shown: GET /aether/fw/last (numbers)
// and /aether/fw/lastlog (the log's end). A firmware that was not kept goes back to the other slot at a crash: keep
// it first (POST /aether/keep) when a crash is to be read. There is no core dump: the flash layout has no area for one.
static const char* const TASKS[] = {"aefw", "red", "menu", "ping", "aether", "loopTask", "httpd", "tiT", "wifi", "sys_evt", "esp_timer", "aefwjob"};
#define N_TASKS (sizeof TASKS / sizeof TASKS[0])
#define LAST_MAGIC 0xAE7C0DE6u
#define LAST_LOG 2048u
#define LAST_BT 24u
struct AefwLast {
  uint32_t magic, marks;                    // marks: how many times the record was brought up to date
  uint32_t uptimeMs, heapFree, heapLargest, heapMin, helper;
  uint32_t stacks[N_TASKS];
  uint32_t crashed, core, pc, btLen, btFlags, bt[LAST_BT];
  char why[48];
  uint32_t resetReason;                     // of the start that found the record (filled in then)
  uint32_t logLen;
  char log[LAST_LOG];
};
#ifdef AEFW_RAW_ONLY                         // the reader image: nothing of ours in the kept memory, no record kept, no hook
static AefwLast lastNow;
#else
static RTC_NOINIT_ATTR AefwLast lastNow;     // this run
#endif
static AefwLast* lastWas = nullptr;          // the run before, or the newest stored one
static bool lastFromStore = false;
static uint32_t lastTickMs = 0;
static char* lastTail = nullptr;             // the log's end is copied here under the log's lock, and from here into the record

static uint32_t stackOf(const char* name);

// In the crash itself: no library call, no lock, nothing that waits.
static void IRAM_ATTR lastCrash(arduino_panic_info_t* info, void*) {
  if (lastNow.magic != LAST_MAGIC) return;
  const char* w = (const char*)info->reason;
  size_t i = 0;
  for (; w && w[i] && i < sizeof lastNow.why - 1; i++) lastNow.why[i] = w[i];
  lastNow.why[i] = 0;
  lastNow.core = (uint32_t)info->core;
  lastNow.pc = (uint32_t)(uintptr_t)info->pc;
  lastNow.btLen = info->backtrace_len < LAST_BT ? (uint32_t)info->backtrace_len : LAST_BT;
  for (uint32_t k = 0; k < lastNow.btLen; k++) lastNow.bt[k] = (uint32_t)info->backtrace[k];
  lastNow.btFlags = (info->backtrace_corrupt ? 1u : 0u) | (info->backtrace_continues ? 2u : 0u) | (info->backtrace_len > LAST_BT ? 4u : 0u);
  lastNow.crashed = 1;
}

#ifdef AEFW_RAW_ONLY
// GET /aether/fw/raw: the kept memory where the image before had its record, as it lies (2,296 B from 0x50000200). Read only.
static esp_err_t hRaw(httpd_req_t* r) {
  httpd_resp_set_type(r, "application/octet-stream");
  return httpd_resp_send(r, (const char*)0x50000200, 0x8f8);
}
#endif

static void lastInit() {
#ifdef AEFW_RAW_ONLY
  return;
#endif
  bool have = lastNow.magic == LAST_MAGIC && lastNow.marks && lastNow.logLen <= LAST_LOG && lastNow.btLen <= LAST_BT;
  lastWas = (AefwLast*)malloc(sizeof(AefwLast));
  if (lastWas && have) {
    memcpy(lastWas, &lastNow, sizeof(AefwLast));
    lastWas->why[sizeof lastWas->why - 1] = 0;
    lastWas->resetReason = (uint32_t)esp_reset_reason();
    portNvSet(nullptr, "last", lastWas, sizeof(AefwLast));
  } else if (lastWas && portNvGet(nullptr, "last", lastWas, sizeof(AefwLast)) == (int)sizeof(AefwLast) && lastWas->magic == LAST_MAGIC &&
             lastWas->logLen <= LAST_LOG && lastWas->btLen <= LAST_BT) {
    lastWas->why[sizeof lastWas->why - 1] = 0;
    lastFromStore = true;
  } else { free(lastWas); lastWas = nullptr; }
  memset(&lastNow, 0, sizeof lastNow);
  lastNow.magic = LAST_MAGIC;
  lastTail = (char*)malloc(LAST_LOG);
  set_arduino_panic_handler(lastCrash, nullptr);
}

void aefwTick() {
#ifdef AEFW_RAW_ONLY
  return;
#endif
  uint32_t t = millis();
  if (!chip || t - lastTickMs < 2000) return;
  lastTickMs = t;
  aefw_heap_t h;
  heapNow(&h);
  lastNow.uptimeMs = t; lastNow.heapFree = h.free_now; lastNow.heapLargest = h.largest; lastNow.heapMin = h.lowest;
  lastNow.helper = chip->helperRuns ? 1 : 0;
  for (size_t i = 0; i < N_TASKS; i++) lastNow.stacks[i] = stackOf(TASKS[i]);
  uint32_t n = lastTail ? aetherLogTail(lastTail, LAST_LOG) : 0;
  if (n > LAST_LOG) n = 0;
  lastNow.logLen = 0;                                   // a crash between the two lines below leaves no half-written end
  if (n) memcpy(lastNow.log, lastTail, n);
  lastNow.logLen = n;
  lastNow.marks++;
}

static esp_err_t hLast(httpd_req_t* r) {
  const size_t cap = 1500;
  char* o = (char*)malloc(cap);
  httpd_resp_set_type(r, "application/json");
  if (!o) return httpd_resp_sendstr(r, "{\"ready\":false}\n");
  int n = snprintf(o, cap, "{\"ready\":true,\"reset_reason\":%d,\"have\":%s", (int)esp_reset_reason(), lastWas ? "true" : "false");
  if (lastWas && n > 0) {
    const AefwLast* l = lastWas;
    n += snprintf(o + n, cap - (size_t)n, ",\"from\":\"%s\",\"found_at_reset_reason\":%lu,\"marks\":%lu,\"uptime_ms\":%lu,\"heap_free\":%lu,\"heap_largest\":%lu,\"heap_min\":%lu,"
                  "\"helper\":%lu,\"crashed\":%lu,\"core\":%lu,\"pc\":\"0x%08lx\",\"backtrace_flags\":%lu,\"why\":\"",
                  lastFromStore ? "store" : "memory", (unsigned long)l->resetReason, (unsigned long)l->marks, (unsigned long)l->uptimeMs, (unsigned long)l->heapFree,
                  (unsigned long)l->heapLargest, (unsigned long)l->heapMin, (unsigned long)l->helper, (unsigned long)l->crashed, (unsigned long)l->core, (unsigned long)l->pc,
                  (unsigned long)l->btFlags);
    for (const char* w = l->why; *w && (size_t)n < cap - 8; w++) o[n++] = (*w >= 0x20 && *w < 0x7f && *w != '"' && *w != '\\') ? *w : '?';
    n += snprintf(o + n, cap - (size_t)n, "\",\"backtrace\":[");
    for (uint32_t i = 0; i < l->btLen && (size_t)n < cap - 40; i++) n += snprintf(o + n, cap - (size_t)n, "%s\"0x%08lx\"", i ? "," : "", (unsigned long)l->bt[i]);
    n += snprintf(o + n, cap - (size_t)n, "],\"log_bytes\":%lu,\"stacks\":{", (unsigned long)l->logLen);
    for (size_t i = 0; i < N_TASKS && (size_t)n < cap - 40; i++) n += snprintf(o + n, cap - (size_t)n, "%s\"%s\":%lu", i ? "," : "", TASKS[i], (unsigned long)l->stacks[i]);
    if ((size_t)n < cap - 2) o[n++] = '}';
  }
  if (n > 0 && (size_t)n < cap - 3) { o[n++] = '}'; o[n++] = '\n'; }
  esp_err_t e = n > 0 ? httpd_resp_send(r, o, n) : httpd_resp_sendstr(r, "{\"ready\":false}\n");
  free(o);
  return e;
}
static esp_err_t hLastLog(httpd_req_t* r) {
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return lastWas && lastWas->logLen ? httpd_resp_send(r, lastWas->log, (ssize_t)lastWas->logLen) : httpd_resp_sendstr(r, "");
}

// ---------------------------------------------------------------- the pages
static uint32_t stackOf(const char* name) {
#if INCLUDE_xTaskGetHandle
  TaskHandle_t t = xTaskGetHandle(name);
  return t ? (uint32_t)uxTaskGetStackHighWaterMark(t) : 0;
#else
  (void)name; return 0;
#endif
}

static int btStatus() {                                  // 0: the controller was never started (esp_bt.h's "idle"); -1: no Bluetooth in this core
#ifdef AEFW_BT
  return (int)esp_bt_controller_get_status();
#else
  return -1;
#endif
}

static esp_err_t hFw(httpd_req_t* r) {
  static const char* const* names = TASKS;
  const size_t cap = 2304, xcap = 1100;
  char *out = (char*)malloc(cap), *x = (char*)malloc(xcap);
  httpd_resp_set_type(r, "application/json");
  if (!out || !x || !fw) { free(out); free(x); return httpd_resp_sendstr(r, "{\"ready\":false}\n"); }
  aefw_ident_t id;
  int n = snprintf(x, xcap,
                   "\"ready\":true,\"helper\":%d,\"udp_port\":%u,\"job\":%lu,\"job_stack_size\":%u,\"job_stack_left\":%lu,"
                   "\"start_total\":%lu,\"start_free\":%lu,\"start_largest\":%lu,\"net_free\":%lu,\"net_min\":%lu,\"net_largest\":%lu,"
                   "\"heap_internal_total\":%lu,\"heap_internal_free\":%lu,\"bt_status\":%d,\"chip_power\":%d,\"link_check\":%lu,"
                   "\"ident\":%d,\"nv_result\":%d,\"nv_ms\":%lu,\"uptime_ms\":%lu,\"tls_http_code\":%d,\"tls_lib_error\":%d,\"reset_reason\":%d,\"stacks\":{",
                   chip->helperRuns ? 1 : 0, chip->sock >= 0 ? (unsigned)AEFW_UDP_PORT : 0u, (unsigned long)chip->job, (unsigned)AEFW_JOB_STACK, (unsigned long)chip->jobStackLeft,
                   (unsigned long)chip->atStart.total, (unsigned long)chip->atStart.free_now, (unsigned long)chip->atStart.largest,
                   (unsigned long)chip->atNet.free_now, (unsigned long)chip->atNet.lowest, (unsigned long)chip->atNet.largest,
                   (unsigned long)heap_caps_get_total_size(MALLOC_CAP_INTERNAL), (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                   btStatus(), AEFW_HAS_POW,
                   (unsigned long)chip->linkCheck, aefw_ident_load(fw, &id) == AEFW_OK ? 1 : 0, chip->nvResult, (unsigned long)chip->nvMs, (unsigned long)millis(), chip->httpCode, chip->tlsErr, (int)esp_reset_reason());
  for (size_t i = 0; i < N_TASKS && n > 0 && (size_t)n < xcap - 32; i++)
    n += snprintf(x + n, xcap - (size_t)n, "%s\"%s\":%lu", i ? "," : "", names[i], (unsigned long)stackOf(names[i]));
  if (n > 0 && (size_t)n < xcap - 2) { x[n++] = '}'; x[n] = 0; }
  int len = aefw_report(fw, x, out, cap);
  esp_err_t e = len > 0 ? httpd_resp_send(r, out, len) : httpd_resp_sendstr(r, "{\"ready\":false,\"msg\":\"the report did not fit\"}\n");
  free(out); free(x);
  return e;
}

// POST /aether/fw/do?helper=0|1 & game=0|1 & call=0|1 & tls=1 [& url=https://...] & pow=1 & nv=1 & crash=1   (the adapter password)
static esp_err_t hDo(httpd_req_t* r) {
  char q[300] = "", v[200] = "", msg[160];
  uint32_t what = 0;
  httpd_resp_set_type(r, "application/json");
  if (!aetherAllowed(r)) return ESP_OK;
  if (!fw) return httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"not ready\"}\n");
  httpd_req_get_url_query_str(r, q, sizeof q);
  bool helperOk = true;
  if (httpd_query_key_value(q, "helper", v, sizeof v) == ESP_OK) { if (v[0] == '1') helperOk = helperOn(); else helperOff(); }
  if (httpd_query_key_value(q, "game", v, sizeof v) == ESP_OK) aefw_game(fw, v[0] == '1');
  if (httpd_query_key_value(q, "call", v, sizeof v) == ESP_OK) aefw_call(fw, v[0] == '1');
  if (httpd_query_key_value(q, "tls", v, sizeof v) == ESP_OK && v[0] == '1') what |= J_TLS;
  if (httpd_query_key_value(q, "pow", v, sizeof v) == ESP_OK && v[0] == '1') what |= J_POW;
  if (httpd_query_key_value(q, "nv", v, sizeof v) == ESP_OK && v[0] == '1') what |= J_NV;
  if (httpd_query_key_value(q, "crash", v, sizeof v) == ESP_OK && v[0] == '1') {   // on purpose: proves the record of a crash (only a kept firmware comes back to show it)
    httpd_resp_sendstr(r, "{\"ok\":true,\"msg\":\"Crashing on purpose in 1 s. Read /aether/fw/last after the restart.\"}\n");
    vTaskDelay(pdMS_TO_TICKS(1000));
    abort();
  }
  if (what && chip->job) {
    httpd_resp_set_status(r, "409 Conflict");
    return httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"a job is still running\"}\n");
  }
  if (what) {
    bool own = httpd_query_key_value(q, "url", v, sizeof v) == ESP_OK && !strncmp(v, "https://", 8);
    strlcpy(chip->url, own ? v : AE_LIST_URL, sizeof chip->url);
    chip->job = what;
    if (xTaskCreatePinnedToCore(jobTask, "aefwjob", AEFW_JOB_STACK, (void*)(uintptr_t)what, 1, nullptr, 0) != pdPASS) {
      chip->job = 0;
      httpd_resp_set_status(r, "500 Internal Server Error");
      return httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"no memory for the job's task\"}\n");
    }
  }
  snprintf(msg, sizeof msg, "{\"ok\":%s,\"helper\":%d,\"job\":%lu,\"msg\":\"%s\"}\n", helperOk ? "true" : "false", chip->helperRuns ? 1 : 0, (unsigned long)what,
           !helperOk ? "the helper task or its socket could not be had" : what ? "Started. See /aether/fw and the log." : "Done.");
  return httpd_resp_sendstr(r, msg);
}

void aefwServe(httpd_handle_t s) {
  static const httpd_uri_t u[] = {{"/aether/fw", HTTP_GET, hFw, nullptr}, {"/aether/fw/do", HTTP_POST, hDo, nullptr},
#ifdef AEFW_RAW_ONLY
                                  {"/aether/fw/raw", HTTP_GET, hRaw, nullptr}};
#else
                                  {"/aether/fw/last", HTTP_GET, hLast, nullptr}, {"/aether/fw/lastlog", HTTP_GET, hLastLog, nullptr}};
#endif
  char line[200];
  bool ok = true;
  for (auto& x : u) ok = httpd_register_uri_handler(s, &x) == ESP_OK && ok;
  if (!fw) return;
  heapNow(&chip->atNet);
  snprintf(line, sizeof line, "[fw] heap at start, before WiFi: total %lu, free %lu, largest %lu; now, network up: free %lu, lowest ever %lu, largest %lu%s",
           (unsigned long)chip->atStart.total, (unsigned long)chip->atStart.free_now, (unsigned long)chip->atStart.largest,
           (unsigned long)chip->atNet.free_now, (unsigned long)chip->atNet.lowest, (unsigned long)chip->atNet.largest, ok ? "" : "; PAGES NOT REGISTERED");
  Serial.println(line);
}

void aefwInit() {
  chip = (AefwChip*)calloc(1, sizeof(AefwChip));
  if (!chip) return;
  chip->sock = -1;
  heapNow(&chip->atStart);
  lastInit();
  aefw_port_t p = {nullptr, portSend, portRecv, portNow, portRandom, portHttps, portNvGet, portNvSet, portHeap, portStack, AEFW_POW, portLog};
  fw = aefw_new(&p);
}
#endif
