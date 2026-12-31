// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: eaudunord's dial list on the adapter. Asks for his netlink_config.ini (the address netlink.py
// itself uses) soon after the network is up and every few hours, never with a call up or a game talking to the
// modem; keeps the last good copy in the flash area "store"; the player's own lines ("My additions") beside it.
// The rules themselves (what is accepted, who wins, when to ask) are in ae_list.c / ae_dial.c / ae_store.c, which
// are tested on a PC. This file is the chip's side: the download, the flash, the pages.
// NOT YET COMPILED OR RUN (written 2026-12-24 under a build hold). Only in builds with -DAETHER_LIST.
#ifdef AETHER_LIST
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "aether_shim.h"
#include "aether_priv.h"
extern "C" {
#include "ae_dial.h"
#include "ae_list.h"
#include "ae_store.h"
}

// raw.githubusercontent.com's chain ends at this root (read from the live chain on 2026-12-24; SHA-256 of the
// certificate 96bcec06264976f37460779acf28c5a7cfe8a3c0aae11a8ffcee05c0bddf08c6, valid to 2035-06-04).
// If GitHub moves to another root the download fails and the stored copy stays in use (decided 2026-12-24).
static const char ROOT_CA[] =
  "-----BEGIN CERTIFICATE-----\n"
  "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\n"
  "-----END CERTIFICATE-----\n";

#define AE_FETCH_MS 12000u                             // reading the file. Before it: connecting (6 s at most) and the secure hello (8 s at most)

static const esp_partition_t* part = nullptr;
static SemaphoreHandle_t lock = nullptr;               // the dial table, the list's state and the store: one user at a time
static ae_dial_t* dial = nullptr;                      // on the heap (about 8 KB), made once
static ae_list_t list;
static bool ready = false;
static volatile uint8_t lookAsked = 0;                  // from the page: 1 = look now, 2 = look now at a name that does not exist (to see a failed look)

// ---------------------------------------------------------------- the flash area "store" (192 KB, unused until now)
static bool inside(uint32_t off, uint32_t n) { return part && off <= AE_ST_USED && n <= AE_ST_USED - off && AE_ST_USED <= part->size; }
static int fRead(void*, uint32_t off, void* b, uint32_t n) { return inside(off, n) && esp_partition_read(part, off, b, n) == ESP_OK ? 0 : -1; }
static int fWrite(void*, uint32_t off, const void* b, uint32_t n) { return inside(off, n) && esp_partition_write(part, off, b, n) == ESP_OK ? 0 : -1; }
static int fErase(void*, uint32_t off, uint32_t n) { return inside(off, n) && esp_partition_erase_range(part, off, n) == ESP_OK ? 0 : -1; }
static const ae_flash_t flash = {nullptr, fRead, fWrite, fErase};

// A stored text in room taken for it (the caller frees it); nullptr when there is none. *n: its length.
static char* stored(int kind, size_t* n, ae_st_info_t* info) {
  ae_st_info_t i;
  *n = 0;
  if (ae_store_info(&flash, kind, &i)) return nullptr;
  char* b = (char*)malloc(i.len + 1);
  if (!b) return nullptr;
  if (ae_store_load(&flash, kind, b, i.len, &i) != (int)i.len) { free(b); return nullptr; }
  b[i.len] = 0; *n = i.len;
  if (info) *info = i;
  return b;
}

// Builds the dial table from what is stored. With the lock held.
static void rebuild() {
  size_t nf = 0, nm = 0;
  char *file = stored(AE_ST_LIST, &nf, nullptr), *mine = stored(AE_ST_MINE, &nm, nullptr);
  size_t cap = AE_DIAL_SCRATCH(nf > nm ? nf : nm);
  char* scratch = (char*)malloc(cap);
  if (scratch) ae_dial_build(dial, file, nf, mine, nm, scratch, cap);   // copies what it keeps
  free(scratch); free(file); free(mine);
}

void aetherListInit() { if (!lock) lock = xSemaphoreCreateMutex(); }

static void boot() {
  ae_st_info_t info;
  part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "store");
  dial = (ae_dial_t*)calloc(1, sizeof(ae_dial_t));
  if (!lock || !dial) return;                          // no room: only the built-in 7926 route works (aetherListRoute)
  xSemaphoreTake(lock, portMAX_DELAY);
  ae_list_init(&list, part && ae_store_info(&flash, AE_ST_LIST, &info) == 0 ? &info : nullptr);
  rebuild();
  ready = true;
  xSemaphoreGive(lock);
}

int aetherListRoute(const char* dialled, AetherRoute* out) {
  const ae_route_t* r = nullptr;
  if (!ready) return ae_dial_route(nullptr, dialled, &r);
  xSemaphoreTake(lock, portMAX_DELAY);
  int kind = ae_dial_route(dial, dialled, &r);
  if (kind == AE_R_SERVER) {
    if (strlen(r->host) >= sizeof out->host || r->magic_len > sizeof out->magic || r->secret_len > sizeof out->secret) kind = AE_R_REFUSED;
    else {
      strlcpy(out->name, r->name[0] ? r->name : r->host, sizeof out->name);
      strlcpy(out->host, r->host, sizeof out->host);
      memcpy(out->magic, r->magic, r->magic_len); out->magic_len = r->magic_len;
      if (r->secret_len) memcpy(out->secret, r->secret, r->secret_len);
      out->secret_len = r->secret_len;
      out->port = r->port; out->wait_ms = r->wait_ms; out->transparent = r->transparent; out->fix_ppp = r->fix_ppp;
    }
  }
  xSemaphoreGive(lock);
  return kind;
}

// ---------------------------------------------------------------- the download
// The file into room taken for it (the caller frees it), or nullptr and why.
static char* download(const char* url, size_t* n, const char** why) {
  static char reason[48];
  uint32_t t0 = millis();
  char* b = nullptr; size_t cap = 0, got = 0;
  *n = 0; *why = "no answer";
  WiFiClientSecure c;
  c.setHandshakeTimeout(8);                            // seconds
  c.setCACert(ROOT_CA);                                // the certificate is checked: nobody on the way can hand us another list
  HTTPClient h;
  h.setConnectTimeout(6000); h.setTimeout(6000); h.setReuse(false); h.setUserAgent("aether-adapter");
  if (!h.begin(c, url)) return nullptr;
  int code = h.GET();
  if (code != 200) {
    if (code < 0) *why = "no secure connection (network, clock or certificate)";
    else { snprintf(reason, sizeof reason, "the web server answered %d", code); *why = reason; }
    h.end(); return nullptr;
  }
  int len = h.getSize();
  WiFiClient* s = h.getStreamPtr();
  if (len <= 0 || len > AE_INI_MAX_BYTES || !s) { *why = len > AE_INI_MAX_BYTES ? "the file is too long" : "the answer has no length"; h.end(); return nullptr; }
  cap = (size_t)len + 1;
  b = (char*)malloc(cap);
  if (!b) { *why = "no room in memory"; h.end(); return nullptr; }
  while (got < (size_t)len && millis() - t0 < AE_FETCH_MS && (s->connected() || s->available())) {
    int k = s->available() ? s->read((uint8_t*)b + got, (size_t)len - got) : 0;
    if (k > 0) got += (size_t)k; else vTaskDelay(pdMS_TO_TICKS(5));
  }
  h.end();
  if (got != (size_t)len) { free(b); *why = "the download stopped half way"; return nullptr; }
  b[got] = 0; *n = got;
  return b;
}

// From SATURNET's network task every 20 ms. busy: a call is waiting or a game spoke to the modem in the last 30 s.
void aetherListTick(bool busy) {
  static bool booted = false;
  char line[160];
  if (!booted) { booted = true; boot(); }
  if (!ready) return;
  uint32_t up = millis() / 1000;
  xSemaphoreTake(lock, portMAX_DELAY);
  bool due = ae_list_due(&list, up, WiFi.status() == WL_CONNECTED, busy);
  xSemaphoreGive(lock);
  uint8_t asked = lookAsked;                           // asked for on the page: at once, whatever the console is doing
  if (asked && WiFi.status() == WL_CONNECTED) lookAsked = 0; else asked = 0;
  if (!due && !asked) return;
  size_t n = 0; const char* why = "";
  uint32_t t0 = millis(), heap0 = ESP.getFreeHeap();
  time_t clock0 = time(nullptr);
  char* text = download(asked == 2 ? "https://no-such-host.invalid/netlink_config.ini" : AE_LIST_URL, &n, &why);   // without the lock: the pages and a dial go on meanwhile
  uint32_t took = millis() - t0;
  up = millis() / 1000;
  xSemaphoreTake(lock, portMAX_DELAY);
  int res = AE_LIST_NO_ANSWER;
  if (!text) ae_list_failed(&list, up, why);
  else {
    size_t cap = AE_DIAL_SCRATCH(n);
    char* scratch = (char*)malloc(cap);
    time_t now = time(nullptr);
    if (!scratch) ae_list_failed(&list, up, "no room in memory");
    else {
      res = ae_list_take(&list, &flash, text, n, now > 1700000000 ? (uint32_t)now : 0, up, scratch, cap);
      free(scratch);
      if (res == AE_LIST_NEW) rebuild();
    }
  }
  snprintf(line, sizeof line, "[list] %s%s%s (stored version %llu)", ae_list_text(res != AE_LIST_NO_ANSWER ? res : list.last), list.note[0] ? ": " : "", list.note, (unsigned long long)list.version);
  xSemaphoreGive(lock);
  free(text);
  aetherSay(line);
  snprintf(line, sizeof line, "[list] look took %lu ms%s; clock %s (%ld); heap before %lu, lowest ever %lu; stack never used %u",
           (unsigned long)took, asked ? " (asked for on the page)" : "", clock0 > 1700000000 ? "set" : "NOT set", (long)clock0,
           (unsigned long)heap0, (unsigned long)ESP.getMinFreeHeap(), (unsigned)uxTaskGetStackHighWaterMark(nullptr));
  aetherSay(line);
}

// ---------------------------------------------------------------- the pages (port 8080)
// Text from his file or the player's goes into JSON only through this: quotes, backslashes, control bytes and < > &.
static void jsonText(String& o, const char* t) {
  o += '"';
  for (; *t; t++) {
    unsigned char ch = (unsigned char)*t;
    if (ch < 0x20 || ch == '"' || ch == '\\' || ch == '<' || ch == '>' || ch == '&' || ch == 0x7f) { char e[8]; snprintf(e, sizeof e, "\\u%04x", ch); o += e; }
    else o += (char)ch;
  }
  o += '"';
}

// GET /aether/list: his file's version, when it was stored and last looked for, and where every code comes from.
// Secrets are never sent.
static esp_err_t hList(httpd_req_t* r) {
  String o;
  char num[96];
  httpd_resp_set_type(r, "application/json");
  if (!ready) return httpd_resp_sendstr(r, "{\"ready\":false}\n");
  xSemaphoreTake(lock, portMAX_DELAY);
  uint32_t up = millis() / 1000;
  snprintf(num, sizeof num, "{\"ready\":true,\"version\":%llu,\"stored_when\":%lu,\"looked_ago_s\":%ld,\"next_look_in_s\":%ld,",
           (unsigned long long)dial->version, (unsigned long)list.stored_when, list.looked_s ? (long)(up - list.looked_s) : -1L, list.next_s ? (long)(int32_t)(list.next_s - up) : -1L);
  o += num;
  o += "\"last_look\":"; jsonText(o, ae_list_text(list.last));
  o += ",\"note\":"; jsonText(o, list.note);
  o += ",\"mine_error\":"; jsonText(o, dial->mine_err ? dial->mine_err : "");
  snprintf(num, sizeof num, ",\"mine_error_line\":%d,\"entries\":[", dial->mine_err_line); o += num;
  for (int i = 0; i < dial->n; i++) {
    const ae_route_t& e = dial->r[i];
    o += i ? ",{\"code\":" : "{\"code\":"; jsonText(o, e.code);
    o += ",\"name\":"; jsonText(o, e.name);
    o += ",\"host\":"; jsonText(o, e.host);
    snprintf(num, sizeof num, ",\"port\":%u,\"sign_in\":%s,\"from\":", (unsigned)e.port, e.secret_len && !e.transparent ? "true" : "false"); o += num;
    jsonText(o, ae_dial_src_text(e.src));
    o += ",\"state\":"; jsonText(o, ae_dial_why_text(e.why));
    o += e.why == AE_WHY_OK ? ",\"usable\":true}" : ",\"usable\":false}";
  }
  o += "],\"ignored\":[";
  for (int i = 0; i < dial->nnote; i++) {
    o += i ? ",{\"code\":" : "{\"code\":"; jsonText(o, dial->note[i].code);
    o += ",\"from\":"; jsonText(o, ae_dial_src_text(dial->note[i].src));
    o += ",\"why\":"; jsonText(o, ae_dial_why_text(dial->note[i].why));
    o += "}";
  }
  o += "],\"helper_code\":\"" AE_HELPER_CODE "\"}\n";
  xSemaphoreGive(lock);
  return httpd_resp_send(r, o.c_str(), (ssize_t)o.length());
}

// GET /aether/mine: the player's lines as stored (they may hold secrets: the adapter password is asked for).
static esp_err_t hMineGet(httpd_req_t* r) {
  if (!aetherAllowed(r)) return ESP_OK;
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  if (!ready) return httpd_resp_sendstr(r, "");
  size_t n = 0;
  xSemaphoreTake(lock, portMAX_DELAY);
  char* t = stored(AE_ST_MINE, &n, nullptr);
  xSemaphoreGive(lock);
  esp_err_t e = httpd_resp_send(r, t ? t : "", (ssize_t)n);
  free(t);
  return e;
}

// POST /aether/mine: the new text of "My additions" (the same format as his file). Checked before it is stored.
static esp_err_t hMinePost(httpd_req_t* r) {
  char msg[200];
  httpd_resp_set_type(r, "application/json");
  if (!aetherAllowed(r)) return ESP_OK;
  size_t n = r->content_len, got = 0;
  if (!ready || n > AE_INI_MAX_BYTES / 2) {
    httpd_resp_set_status(r, "400 Bad Request");
    return httpd_resp_sendstr(r, ready ? "{\"ok\":false,\"msg\":\"Too long.\"}\n" : "{\"ok\":false,\"msg\":\"The list is not ready on this adapter.\"}\n");
  }
  size_t cap = AE_DIAL_SCRATCH(n);
  char *t = (char*)malloc(n + 1), *scratch = (char*)malloc(cap);
  while (t && scratch && got < n) { int k = httpd_req_recv(r, t + got, n - got); if (k <= 0) break; got += (size_t)k; }
  if (!t || !scratch || got != n) {
    free(t); free(scratch);
    httpd_resp_set_status(r, "400 Bad Request");
    return httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"Not received whole. Nothing was changed.\"}\n");
  }
  t[n] = 0;
  int line = 0;
  const char* why = ae_dial_check_mine(t, n, scratch, cap, &line);
  free(scratch);
  if (why) {
    String o = "{\"ok\":false,\"line\":"; o += line; o += ",\"msg\":"; jsonText(o, why); o += "}\n";
    free(t);
    httpd_resp_set_status(r, "400 Bad Request");
    return httpd_resp_send(r, o.c_str(), (ssize_t)o.length());
  }
  time_t now = time(nullptr);
  xSemaphoreTake(lock, portMAX_DELAY);
  int bad = ae_store_save(&flash, AE_ST_MINE, t, (uint32_t)n, 0, now > 1700000000 ? (uint32_t)now : 0);
  if (!bad) rebuild();
  int ignored = 0;
  for (int i = 0; !bad && i < dial->nnote; i++) ignored += dial->note[i].src == AE_SRC_MINE;
  xSemaphoreGive(lock);
  free(t);
  if (bad) { httpd_resp_set_status(r, "500 Internal Server Error"); return httpd_resp_sendstr(r, "{\"ok\":false,\"msg\":\"The adapter could not store that. The old lines are still in use.\"}\n"); }
  snprintf(msg, sizeof msg, "{\"ok\":true,\"ignored\":%d,\"msg\":\"Stored.%s\"}\n", ignored, ignored ? " Some lines are not used: see the list." : "");
  return httpd_resp_sendstr(r, msg);
}

// GET /aether/dial: the page. It shows /aether/list and edits /aether/mine; all text is put in with textContent.
static const char PAGE[] =
  "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Dial list</title>"
  "<style>body{font:15px sans-serif;background:#111;color:#ddd;margin:16px}table{border-collapse:collapse}td,th{border:1px solid #444;padding:4px 8px;text-align:left}"
  "textarea{width:100%;height:14em;background:#000;color:#ddd}.no{color:#f99}</style>"
  "<h2>Dial list</h2><p id=v></p><table id=t></table><h3>Not used</h3><table id=g></table>"
  "<h3>My additions</h3><p>Same format as eaudunord's file. A code that is also in his list is not used: his entry wins.</p>"
  "<textarea id=m spellcheck=false></textarea><p><button id=s>Save</button> <span id=r></span></p>"
  "<script>const H={'X-Aether':'1'},$=i=>document.getElementById(i);"
  "function row(t,c,k){const tr=t.insertRow();c.forEach(x=>{const d=tr.insertCell();d.textContent=x});if(k)tr.className='no'}"
  "async function load(){const j=await(await fetch('/aether/list')).json();if(!j.ready){$('v').textContent='Not ready.';return}"
  "$('v').textContent=\"eaudunord's list: \"+(j.version?'version '+j.version+(j.stored_when?', stored '+new Date(j.stored_when*1000).toLocaleString():''):'none stored yet')+'. '+j.last_look+(j.note?': '+j.note:'')+'.'+(j.mine_error?' My additions cannot be read (line '+j.mine_error_line+'): '+j.mine_error:'');"
  "const t=$('t');t.innerHTML='';row(t,['Code','Name','Server','From','State']);row(t,[j.helper_code,'Aether helper','(the helper address)','built in','in use']);"
  "j.entries.forEach(e=>row(t,[e.code,e.name,e.host+':'+e.port,e.from,e.state],!e.usable));"
  "const g=$('g');g.innerHTML='';row(g,['Code','From','Why']);j.ignored.forEach(e=>row(g,[e.code,e.from,e.why],1))}"
  "async function mine(){const a=await fetch('/aether/mine',{headers:H});if(a.ok)$('m').value=await a.text()}"
  "$('s').onclick=async()=>{const a=await fetch('/aether/mine',{method:'POST',headers:H,body:$('m').value});let j={msg:'No answer.'};try{j=await a.json()}catch(e){}"
  "$('r').textContent=(j.line?'Line '+j.line+': ':'')+j.msg;load()};load();mine()</script>";
static esp_err_t hPage(httpd_req_t* r) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  return httpd_resp_send(r, PAGE, (ssize_t)(sizeof PAGE - 1));
}

// POST /aether/list/look: look for his list now. With ?broken=1 the look goes to a name that does not exist, to see
// that a failed look leaves the stored list in use.
static esp_err_t hLook(httpd_req_t* r) {
  char q[32] = "", v[4] = "";
  httpd_resp_set_type(r, "application/json");
  if (!aetherAllowed(r)) return ESP_OK;
  bool broken = httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "broken", v, sizeof v) == ESP_OK && v[0] == '1';
  lookAsked = broken ? 2 : 1;
  return httpd_resp_sendstr(r, broken ? "{\"ok\":true,\"msg\":\"Looking at a name that does not exist. See the log.\"}\n" : "{\"ok\":true,\"msg\":\"Looking now. See the log.\"}\n");
}

void aetherListServe(httpd_handle_t s) {
  static const httpd_uri_t u[] = {{"/aether/list", HTTP_GET, hList, nullptr}, {"/aether/mine", HTTP_GET, hMineGet, nullptr},
                                  {"/aether/mine", HTTP_POST, hMinePost, nullptr}, {"/aether/dial", HTTP_GET, hPage, nullptr},
                                  {"/aether/list/look", HTTP_POST, hLook, nullptr}};
  for (auto& x : u) httpd_register_uri_handler(s, &x);
}
#endif
