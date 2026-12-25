// SPDX-License-Identifier: GPL-3.0-only
// Aether WiFi Adapter: the Aether disc's call (7926) through SATURNET's REAL modem.h (upstream, code unchanged) and our
// aether_net.h, on a PC. The cable, the radio and the helper are played by this file (tests/fake/Arduino.h); crc16
// and esperoYo are copies of his lines in the sketch and red.h. Time is a counter the test moves.
#include "Arduino.h"
#include "aether_shim.h"
extern "C" {
#include "ae_dial.h"
}
#include "at.h"

static uint32_t now_ms = 1000;
static void (*idle)() = nullptr;
uint32_t millis() { return now_ms; }
void fakeAdvance(uint32_t ms) { now_ms += ms; }
static int stage; static uint32_t stage_t, call_t0; static const char* what = "";
static void stuck();
void vTaskDelay(uint32_t t) { now_ms += t ? t : 1; if (now_ms - call_t0 > 600000) stuck(); if (idle) idle(); }   // no call in this file lasts ten minutes
FakeNet net;
WiFiClass WiFi;
static std::string logged;
#ifdef AETHER_HIS_LOG                                  // 0.7.1: a stand-in for registro.h's Log, rFin, R_TAM and rLee
class Registro : public Print { public: size_t write(uint8_t c) override { logged += (char)c; return 1; } };
static Registro Log;
const uint32_t R_TAM = 24576; static volatile uint32_t rFin = 0;
static uint32_t rLee(uint32_t, char*, uint32_t n) { return n; }
#else
AetherTee aetherSerial;
size_t AetherTee::write(uint8_t c) { logged += (char)c; return 1; }
size_t AetherTee::write(const uint8_t* b, size_t n) { logged.append((const char*)b, n); return n; }
void AetherTee::begin(unsigned long) {}
void AetherTee::setTxBufferSize(size_t) {}
#endif

static const char* set_host = "192.168.1.20"; static unsigned set_port = 20031;
bool aetherHelper(char* host, size_t cap, unsigned* port) { if (!set_host) return false; strlcpy(host, set_host, cap); *port = set_port; return true; }
const char* aetherFirmware() { return "saturnet-0.7-t2+aether"; }
const char* aetherId() { return "a1b2c3"; }

static uint16_t crc16(const uint8_t* p, int n) {      // as in his sketch
  uint16_t c = 0xFFFF;
  while (n--) { c ^= (uint16_t)(*p++ << 8); for (int k = 0; k < 8; k++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1); }
  return c;
}
static const char* volatile fase = "sin llamada";
#include "modem.h"
static bool esperoYo() { return !strcmp(mNumero, "0") || !strcmp(mNumero, "00") || !strcmp(mNumero, "000") || (mNumero[0] == '#' && mNumero[1] == '0' && strlen(mNumero) == 5); }
static const char* aetherCall();
#ifdef AETHER_LIST                                     // the dial list's answer is the test's to give
static int list_kind = AE_R_NONE; static AetherRoute list_route; static std::string list_asked;
int aetherListRoute(const char* dialled, AetherRoute* out) { list_asked = dialled; if (!strcmp(dialled, "7926")) return AE_R_HELPER; *out = list_route; return list_kind; }
#endif
static volatile uint32_t e2Inicios = 0;               // enlace2.h's counter (the cable itself is not in this test)
#include "aether_net.h"

// ---- the Saturn's side of one visit, as his enlace2.h/modem.h expect it. flags: 2 "just started", 4 "continue".
static std::string seen;                               // every byte the Saturn got
static uint8_t up_seq = 0x80;
static bool carrier;
static void visit(const char* data = "", int n = 0, int flags = 0, int dtr = 1) {
  mPrepara();
  int k = n, L = max((int)mBaja[2], k);
  if (mBaja[2] && !flags) seen.append((const char*)mBaja + 4, mBaja[2]);
  carrier = mBaja[1] & 1;
  if (k) up_seq ^= 0x80;
  mSube[0] = 0xC3; mSube[1] = (uint8_t)(up_seq | (mBaja[1] & 0x80) >> 1 | flags | dtr);
  mSube[2] = (uint8_t)k; mSube[3] = (uint8_t)~(mSube[1] ^ mSube[2]);
  memcpy(mSube + 4, data, (size_t)k);
  memset(mSube + 4 + k, 0, (size_t)(L - k));
  uint16_t c = crc16(mSube, 4 + k);
  mSube[L + 4] = (uint8_t)(c >> 8); mSube[L + 5] = (uint8_t)c;
  mCierra(L + 6);
}
static void type(const char* t) { for (size_t n = strlen(t), i = 0; i < n; i += 16) { visit(t + i, (int)min((size_t)16, n - i)); now_ms += 2; } }
static void visits(int n) { while (n--) { visit(); now_ms += 2; } }
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

static void fresh() {
  visit("", 0, 2);                                     // his reset: the only use of "just started" in this file
  up_seq = 0x80; seen.clear(); logged.clear(); net = FakeNet(); idle = nullptr; set_host = "192.168.1.20"; set_port = 20031;
  mEnlace = COLGADO; mCuelga = false; mCorta = false;
}
// What his tareaRed does around a call.
static const char* call() { call_t0 = now_ms; const char* fin = aetherCall(); if (fin) { mCorta = true; } return fin; }
static void dial() { type("AT &D0&Q6&S1E0V1&C1W2s7=30\\N3X1\r"); visits(4); type("ATS91=15S92=15DT7926\r"); }

static void stuck() { printf("FAIL %s: the call never ended (stage %d, door %s, link %d, hang-up asked %d, data mode %d)\n", what, stage, net.open ? "open" : "closed", (int)mEnlace, (int)mCuelga, (int)mDatos); fflush(stdout); exit(3); }
static void door_ok() { if (has(net.out, "\n") && !stage) { stage = 1; net.out.clear(); net.in += "AWH 1 8 OK\nHELLO"; } }

static void good_call_idle() {
  visit();
  if (stage == 1 && has(seen, "CONNECT") && has(seen, "HELLO")) {
    CHECK(carrier); CHECK(seen.find("CONNECT") < seen.find("HELLO"));
    type("abc"); stage = 2;
  } else if (stage == 2 && net.out == "abc") {         // the console goes away for a minute; the helper keeps sending
    for (int i = 0; i < 600; i++) net.in += (char)('A' + i % 26);
    stage = 3; stage_t = now_ms;
  }
}
static void silent_idle() {                            // no visit at all: a game load or a console reset
  if (stage == 3 && now_ms - stage_t > 60000) {
    CHECK(net.open); CHECK_EQ(mEnlace, CONECTADO);
    seen.clear();
    for (int i = 0; i < 5; i++) visit("", 0, 4);       // the lobby's "continue" frames
    CHECK(carrier); CHECK(net.open);
    up_seq = 0x80;                                     // a program that takes over starts its turns again
    stage = 4;
  }
}

int main() {
  mPrepara();

  // 1. the lobby's lines get OK, never ERROR, and no call starts
  fresh();
  type("AT\r"); visits(3); type("ATZ\r"); visits(3); type("ATH0\r"); visits(3); type("AT &D0&Q6&S1E0V1&C1W2s7=30\\N3X1\r"); visits(4);
  CHECK(!has(seen, "ERROR")); CHECK_EQ(mLlamada, 0u); CHECK(!carrier);
  { int oks = 0; for (size_t p = 0; (p = seen.find("OK\r\n", p)) != std::string::npos; p++) oks++; CHECK_EQ(oks, 4); }
  type("ATS91=15S92=15DT7926\r");
  CHECK_EQ(mLlamada, 1u); CHECK_STR(mNumero, "7926");
  CHECK(!has(seen, "CONNECT") && !has(seen, "NO CARRIER"));

  // 2. another number is not ours: his code goes on, nothing is opened
  fresh(); type("ATDT0118983344\r");
  CHECK(aetherCall() == nullptr); CHECK_EQ(net.connects, 0);
  fresh(); type("ATDT1994\r");
  CHECK(aetherCall() == nullptr); CHECK_EQ(net.connects, 0);

  // 3. the whole good call
  fresh(); dial();
  stage = 0; net.on_write = door_ok; idle = good_call_idle;
  {
    uint32_t t0 = now_ms; bool swapped = false; const char* fin = nullptr;
    struct S { static void all() {
      if (stage < 3) good_call_idle();
      else if (stage == 3) silent_idle();
      else if (stage == 4) { visit(); if (seen.size() >= 600) { stage = 5; } }
      else if (stage == 5) { CHECK_EQ(seen.size(), (size_t)600); bool ok = true; for (int i = 0; i < 600; i++) ok = ok && seen[(size_t)i] == (char)('A' + i % 26); CHECK(ok);
                             net.out.clear(); type("+++"); stage = 6; stage_t = now_ms; }
      else if (stage == 6) { CHECK(net.open); if (now_ms - stage_t > 1300) { seen.clear(); visits(2); CHECK(has(seen, "OK")); type("ATH0\r"); stage = 7; } }
      else visit();
    } };
    idle = S::all; (void)swapped;
    fin = call();
    CHECK(fin != nullptr); CHECK_EQ(stage, 7);
    CHECK(!net.open); CHECK_EQ(mEnlace, CORTADO);
    CHECK_EQ(net.connects, 1); CHECK_STR(net.host.c_str(), "192.168.1.20"); CHECK_EQ(net.port, 20031); CHECK_EQ(net.dns_asked, 0);
    CHECK_STR(net.out.c_str(), "+++");                 // the escape went through as data; ATH0 did not
    CHECK(now_ms - t0 > 60000);
    visits(3); CHECK(!carrier);
  }
  // the hello, exactly (the door's aether_wifi_helper.py reads it)
  fresh(); dial(); stage = 0;
  { static std::string hello; hello.clear(); net.on_write = [] { if (hello.empty()) hello = net.out; net.in += "AWH 1 8 NO busy\n"; };
    idle = [] { visit(); };
    const char* fin = call();
    CHECK_STR(hello.c_str(), "AWA 1 saturnet-0.7-t2+aether a1b2c3\n");
    // 4. the door says no: no CONNECT ever, NO CARRIER at once
    CHECK(fin != nullptr); CHECK(!net.open); CHECK(mEnlace != CONECTADO);
    visits(3); CHECK(has(seen, "NO CARRIER")); CHECK(!has(seen, "CONNECT")); CHECK(!carrier); CHECK(has(logged, "busy")); }

  // 5. every way it can fail ends inside 10 s (the lobby reads 10 s or more as "busy")
  struct { const char* what; void (*set)(); } bad[] = {
    {"no helper address", [] { set_host = nullptr; }},
    {"a helper address that is no address", [] { set_host = "bad host!"; }},
    {"nobody listens", [] { net.connect_ok = false; }},
    {"connects, then silence", [] {}},
    {"connects slowly, then silence", [] { net.connect_ms = 3900; }},
    {"an answer that never ends", [] { net.on_write = [] { net.in += "AWH 1 8"; }; }},
    {"an answer far too long", [] { net.on_write = [] { net.in += std::string(300, 'x'); }; }},
    {"not the door", [] { net.on_write = [] { net.in += "HTTP/1.1 400 Bad Request\r\n"; }; }},
    {"the name is not found", [] { set_host = "helper.example"; net.dns_ok = false; net.dns_ms = 2000; }},
    {"the door closes at once", [] { net.on_write = [] { net.open = false; }; }},
  };
  for (auto& b : bad) {
    fresh(); dial(); what = b.what; b.set(); idle = [] { visit(); };
    uint32_t t0 = now_ms;
    const char* fin = call();
    if (!fin || now_ms - t0 >= 9000 || net.open || mEnlace == CONECTADO) { printf("FAIL %s: %s after %u ms\n", b.what, fin ? fin : "(not taken)", (unsigned)(now_ms - t0)); CHECK(0); } else CHECK(1);
    visits(3);
    if (!has(seen, "NO CARRIER") || has(seen, "CONNECT") || carrier) { printf("FAIL %s: the Saturn saw %s\n", b.what, seen.c_str()); CHECK(0); } else CHECK(1);
  }
  fresh(); dial(); net.connect_ok = false; call(); CHECK(net.timeout_given <= 4000);
  what = "a name is looked up"; fresh(); dial(); set_host = "helper.example"; stage = 0; net.on_write = door_ok;   // a name is looked up
  idle = [] { if (has(seen, "HELLO")) visit("", 0, 0, 0); else visit(); };   // ends by his "Saturn hung up" rule (see 8)
  call(); CHECK_EQ(net.dns_asked, 1); CHECK_STR(net.host.c_str(), "10.9.8.7");

  // 6. the Saturn gave up while we were connecting: the door is let go, no CONNECT
  what = "6"; fresh(); dial(); stage = 0; net.on_write = [] { type("AT\r"); door_ok(); }; idle = [] { visit(); };
  CHECK(call() != nullptr); CHECK(!net.open); CHECK(mEnlace != CONECTADO); visits(3); CHECK(!has(seen, "CONNECT"));

  // 7. the helper closes in mid-call: what it sent still arrives, then NO CARRIER
  what = "7"; fresh(); dial(); stage = 0; net.on_write = door_ok;
  idle = [] { if (stage == 1 && has(seen, "CONNECT")) { net.in += std::string(100, 'z'); stage = 2; return; } if (stage == 2 && net.in.empty()) { net.open = false; stage = 3; return; } if (stage < 2) visit(); };   // the last bytes are still queued when it closes
  CHECK(call() != nullptr);
  visits(40);
  CHECK(has(seen, std::string(100, 'z').c_str())); CHECK(has(seen, "NO CARRIER")); CHECK(seen.find("zzzz") < seen.find("NO CARRIER")); CHECK(!carrier);

  // 8. his rule the disc must respect: a frame with control bit 0 clear ends the call
  what = "8"; fresh(); dial(); stage = 0; net.on_write = door_ok;
  idle = [] { if (has(seen, "HELLO")) visit("", 0, 0, 0); else visit(); };
  CHECK(call() != nullptr); CHECK(!net.open);

#ifdef AETHER_LIST
  // 9. a server from the list: sign-in as netlink.py sends it, then the bytes
  {
    AetherRoute r = {}; strcpy(r.name, "Coup"); strcpy(r.host, "203.0.113.9"); r.port = 21350; r.wait_ms = 5000;
    memcpy(r.magic, "AUTH", 4); r.magic_len = 4; memcpy(r.secret, "s3cret#x", 8); r.secret_len = 8;
    what = "9 sign-in"; fresh(); type("ATDT199401\r"); list_kind = AE_R_SERVER; list_route = r; stage = 0;
    net.on_write = [] { if (!stage) { stage = 1; CHECK(net.out == std::string("AUTH\x08s3cret#x", 13)); net.out.clear(); net.in += std::string("\x01hi", 3); } };
    idle = [] { if (has(seen, "hi") && stage == 1) { type("yo"); stage = 2; } else if (stage == 2 && net.out == "yo") { visit("", 0, 0, 0); } else visit(); };
    CHECK(call() != nullptr); CHECK_STR(list_asked.c_str(), "199401"); CHECK_EQ(stage, 2);
    CHECK(has(seen, "CONNECT")); CHECK_STR(net.host.c_str(), "203.0.113.9"); CHECK_EQ(net.port, 21350); CHECK_EQ(net.timeout_given, 10000);
    // the server says no (any byte but 01), or says nothing: no CONNECT
    what = "9 refused"; fresh(); type("ATDT199401\r"); stage = 0; net.on_write = [] { net.in += std::string("\x00", 1); }; idle = [] { visit(); };
    CHECK(call() != nullptr); CHECK(!net.open); visits(3); CHECK(!has(seen, "CONNECT")); CHECK(has(seen, "NO CARRIER"));
    what = "9 silent"; fresh(); type("ATDT199401\r"); idle = [] { visit(); };
    { uint32_t t0 = now_ms; CHECK(call() != nullptr); CHECK(now_ms - t0 >= 5000 && now_ms - t0 < 5200); } CHECK(!net.open);
    // "transparent": no sign-in even when the entry has a secret (netlink.py's transparent handler never reads it)
    what = "9 transparent"; r.transparent = true; fresh(); type("ATDT0118983344\r"); list_route = r; stage = 0; net.on_write = nullptr;
    idle = [] { visit(); if (has(seen, "CONNECT") && !stage) { stage = 1; type("abc"); } else if (stage == 1 && !net.out.empty()) { CHECK_STR(net.out.c_str(), "abc"); visit("", 0, 0, 0); } };
    CHECK(call() != nullptr); CHECK_EQ(net.timeout_given, 5000); CHECK_STR(list_asked.c_str(), "0118983344");
    // the frame fix, both ways, as netlink.py does it (two pieces: the note carries over)
    what = "9 fix"; r.fix_ppp = true; fresh(); type("ATDT0118983344\r"); list_route = r; stage = 0;
    idle = [] { visit();
      if (has(seen, "CONNECT") && !stage) { stage = 1; seen.clear(); net.in += std::string("\x7e" "ab\x7e", 4); }
      else if (stage == 1 && seen.size() >= 6) { CHECK(seen == std::string("\x7e\x7e" "ab\x7e\x7e", 6)); stage = 2; type("\x7e" "q\x7e"); }
      else if (stage == 2 && net.out.size() >= 5) { CHECK(net.out == std::string("\x7e\x7e" "q\x7e\x7e", 5)); stage = 3; visit("", 0, 0, 0); } };
    CHECK(call() != nullptr); CHECK_EQ(stage, 3);
    // on the list but not usable: the call ends at once, his matchmaking is not tried
    what = "9 refused entry"; fresh(); type("ATDT199411\r"); list_kind = AE_R_REFUSED;
    { uint32_t t0 = now_ms; CHECK(call() != nullptr); CHECK_EQ(now_ms, t0); CHECK_EQ(net.connects, 0); }
    list_kind = AE_R_NONE;
  }
#endif

  // the counters for the state page
  { uint32_t v[3]; aetherCable(v); CHECK_EQ(v[0], (uint32_t)mTramas); CHECK_EQ(v[1], (uint32_t)mMalas); CHECK_EQ(v[2], 0u); }
  T_DONE("test_route");
}
