// SPDX-License-Identifier: GPL-3.0-only
#include "Net.h"
#include <WiFi.h>
#include <WiFiUdp.h>
#include <algorithm>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <mbedtls/platform.h>
#include <mbedtls/sha256.h>
#include "../../MyMesh.h"
#include "../core/Delta.h"

extern MyMesh the_mesh;
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);   // of ESP-IDF, with all the usual authorities; WiFiClientSecure has another header of that name
using namespace l2;

static constexpr const char* NETS_FILE = "/l2wifi";
static constexpr const char* TAGS_URL = "https://api.github.com/repos/n3tk0/MeshCore/git/matching-refs/tags/repeaters-v?per_page=100";
static constexpr const char* FILES_URL = "https://github.com/n3tk0/MeshCore/releases/download/";
static constexpr size_t INNER = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, OUTER = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
static constexpr uint32_t STACK = 9000, NEED_INNER = 62000, NEED_AFTER = 12000, IMAGE_MAX = 3000000;

static const char* const NO_NET = "Няма връзка с мрежата";
static const char* const CUT = "Свалянето прекъсна";
static const char* const NO_MEMORY = "Няма достатъчно памет";

// TLS takes two buffers of 17 KB: in this build of the framework from the inner memory, which Bluetooth leaves too little of
static void* tlsTake(size_t n, size_t size) {
  void* p = n * size >= 1024 ? heap_caps_calloc(n, size, OUTER) : nullptr;
  if (!p) p = heap_caps_calloc(n, size, INNER);
  return p ? p : heap_caps_calloc(n, size, OUTER);
}
static void* outer(size_t n) { return heap_caps_malloc(n, OUTER); }
static void giveBack(void* p) { heap_caps_free(p); }

struct Bytes {                                          // from the PSRAM, given back at the end
  uint8_t* p = nullptr; uint32_t n = 0;
  Bytes() {}
  Bytes(const Bytes&) = delete;
  ~Bytes() { drop(); }
  void drop() { if (p) heap_caps_free(p); p = nullptr; n = 0; }
  const char* text() const { return (const char*)p; }
};

void Net::load(Card* card) {
  _card = card;
  std::vector<uint8_t> b(sizeof(_known) + sizeof(_veil));       // until 0.18b without the second part
  int n = the_mesh.loadUIFile(NETS_FILE, b.data(), b.size());
  if (n < (int)sizeof(_known)) memset(_known, 0, sizeof(_known)); else memcpy(_known, b.data(), sizeof(_known));
  if (n == (int)b.size()) memcpy(_veil, b.data() + sizeof(_known), sizeof(_veil));
  for (auto& k : _known) { k.name[sizeof(k.name) - 1] = 0; k.pw[sizeof(k.pw) - 1] = 0; }
}
void Net::save() {
  std::vector<uint8_t> b((uint8_t*)_known, (uint8_t*)_known + sizeof(_known)); b.insert(b.end(), _veil, _veil + sizeof(_veil));
  the_mesh.saveUIFile(NETS_FILE, b.data(), b.size());
}
void Net::add(const char* name, const char* pw, bool hidden) {       // the first one is the newest
  Known k; memset(&k, 0, sizeof(k));
  snprintf(k.name, sizeof(k.name), "%s", name); snprintf(k.pw, sizeof(k.pw), "%s", pw);
  int at = KNOWN_MAX - 1;
  for (int i = 0; i < KNOWN_MAX; i++) if (!_known[i].name[0] || !strcmp(_known[i].name, name)) { at = i; break; }
  memmove(_known + 1, _known, at * sizeof(Known));
  memmove(_veil + 1, _veil, at);
  _known[0] = k; _veil[0] = hidden;
  save();
}
void Net::forget(const char* name) {
  for (int i = 0; i < KNOWN_MAX; i++) if (!strcmp(_known[i].name, name)) {
    memmove(_known + i, _known + i + 1, (KNOWN_MAX - 1 - i) * sizeof(Known));
    memset(&_known[KNOWN_MAX - 1], 0, sizeof(Known));
    memmove(_veil + i, _veil + i + 1, KNOWN_MAX - 1 - i); _veil[KNOWN_MAX - 1] = 0;
    save();
    return;
  }
}
bool Net::nets(std::vector<WifiNet>& out) const {
  out.clear();
  bool ready = (!_runs || (_job == J_TAK && _tst == 2)) && _next != J_SCAN;      // while the group is sent the list stays
  auto put = [&](const char* name, int8_t rssi, bool known, bool open) { WifiNet n; snprintf(n.name, sizeof(n.name), "%s", name); n.rssi = rssi; n.known = known; n.open = open; n.hidden = false; out.push_back(n); };
  for (auto& k : _known) if (k.name[0]) {
    int8_t r = 0;
    if (ready) for (auto& h : _heard) if (!strcmp(h.name, k.name)) r = h.rssi;
    put(k.name, r, true, !k.pw[0]); out.back().hidden = _veil[&k - _known];
  }
  if (ready) for (auto& h : _heard) if (std::none_of(out.begin(), out.end(), [&](const WifiNet& o) { return !strcmp(o.name, h.name); })) put(h.name, h.rssi, false, h.open);
  return ready && _looked;
}

// ---------------------------------------------------------------- from loop()

void Net::begin(Job j) { if (_runs) _stop = true; _next = j; }
void Net::look() { if (_runs && !_stop && _job != J_TAK) return; _looked = false; begin(J_SCAN); }
const char* Net::start(const UpWant& w) {
  if (_runs && _job > J_SCAN && _job != J_TAK && !_stop) return "Не стана";
  if (!_known[0].name[0]) return "Няма такава мрежа наоколо";
  _next_want = w; _st = 1;
  begin(J_FETCH);
  return nullptr;
}
void Net::stop() { if (_next == J_FETCH) _next = J_NONE; if (_runs && _job == J_FETCH) _stop = true; _st = 0; size_t n; if (!_runs) if (uint8_t* p = take(n)) heap_caps_free(p); }
int Net::state(const char*& note) const {
  note = "";
  if (!_st || _next == J_FETCH || _job != J_FETCH) return _st;
  int v = _now;
  note = _note;
  return _runs ? std::max(1, std::min(v, 999)) : v;     // the end counts when Wi-Fi is off again
}
uint8_t* Net::take(size_t& size) { uint8_t* p = _file; size = _file_size; _file = nullptr; _file_size = 0; return p; }

void Net::loop() {
  if (busy()) _free_at = millis();
  if (_runs || _next == J_NONE) return;
  size_t n; if (uint8_t* p = take(n)) heap_caps_free(p);          // of one that was given up
  _job = _next; _next = J_NONE; _stop = false;
  if (_job == J_FETCH) _want = _next_want;
  if (_job == J_TAK) _tst = 1; else if (_job > J_SCAN) { _now = 1; _note = ""; }
  memcpy(_tk, _known, sizeof(_tk)); memcpy(_tv, _veil, sizeof(_tv));
  if (heap_caps_get_free_size(INNER) < NEED_INNER || heap_caps_get_largest_free_block(INNER) < STACK + 1000) {
    Serial.printf("wi-fi: only %u bytes of inner memory\n", (unsigned)heap_caps_get_free_size(INNER));
    _heard.clear(); _looked = true;
    end(-1, "Няма достатъчно памет, изключи Bluetooth");
    if (_job == J_SERVE) tell(-1, _note);
    if (_job == J_TAK) { _tst = -1; _tnote = _note.load(); _tak_again = millis() + 60000; }
    return;
  }
  mbedtls_platform_set_calloc_free(tlsTake, heap_caps_free);
  _runs = true;
  if (xTaskCreatePinnedToCore(task, "net", STACK, this, 1, nullptr, 0) != pdPASS) { _runs = false; _looked = true; end(-1, NO_MEMORY); if (_job == J_SERVE) tell(-1, NO_MEMORY); if (_job == J_TAK) { _tst = -1; _tnote = NO_MEMORY; _tak_again = millis() + 60000; } }
}

// ---------------------------------------------------------------- the task

void Net::task(void* self) {
  Net& n = *(Net*)self;
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);                                  // its sleep stays on: Bluetooth shares the radio
  n.scan();
  if (!n._stop) switch (n._job) { case J_FETCH: n.fetch(); break; case J_SERVE: n.serve(); break; case J_MAPS: n.listMaps(); break; case J_MAP: n.bring(); break; case J_SATS: n.satellites(); break; case J_TAK: n.tak(); break; default: break; }
  WiFi.disconnect(true, true);
  WiFi.mode(WIFI_OFF);
  Serial.printf("wi-fi: off, stack left %u, inner memory %u\n", (unsigned)uxTaskGetStackHighWaterMark(nullptr), (unsigned)heap_caps_get_free_size(INNER));
  n._runs = false;
  vTaskDelete(nullptr);
}

void Net::scan() {
  std::vector<WifiNet> l;
  int n = WiFi.scanNetworks(false, true, false, 200);
  _veiled = false;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) _veiled = true;
    if (!s.length() || s.length() > 32) continue;
    wifi_auth_mode_t a = WiFi.encryptionType(i);
    if (a == WIFI_AUTH_WEP || a == WIFI_AUTH_WPA2_ENTERPRISE) continue;   // they need more than a password, or are not worth it
    WifiNet x; snprintf(x.name, sizeof(x.name), "%s", s.c_str()); x.rssi = WiFi.RSSI(i); if (!x.rssi) x.rssi = -1; x.known = x.hidden = false; x.open = a == WIFI_AUTH_OPEN;
    auto it = std::find_if(l.begin(), l.end(), [&](const WifiNet& o) { return !strcmp(o.name, x.name); });
    if (it == l.end()) l.push_back(x); else if (it->rssi < x.rssi) *it = x;
  }
  WiFi.scanDelete();
  std::sort(l.begin(), l.end(), [](const WifiNet& a, const WifiNet& b) { return a.rssi > b.rssi; });
  if (l.size() > 20) l.resize(20);
  _heard = l; _looked = true;
}

// the strongest one we know first
bool Net::join() {
  bool any = false;
  auto call = [&](const Known& k, bool blind) {
    any = true;
    WiFi.begin(k.name, k.pw[0] ? k.pw : nullptr);
    for (int i = 0; i < 150 && !_stop; i++) {
      wl_status_t s = WiFi.status();
      if (s == WL_CONNECTED) return true;
      if (i > 20 && (s == WL_CONNECT_FAILED || (blind && s == WL_NO_SSID_AVAIL))) break;
      delay(100);
    }
    WiFi.disconnect();
    delay(100);
    return false;
  };
  for (auto& h : _heard) for (auto& k : _tk) {
    if (!k.name[0] || strcmp(k.name, h.name) || _stop) continue;
    if (!k.pw[0] && !h.open) { any = true; continue; }  // it was open when we met it: not the same one
    if (call(k, false)) return true;
  }
  // then the hidden ones, which only answer to their name; it is not called where no hidden one is near
  for (int i = 0; i < KNOWN_MAX && _veiled && !_stop; i++) {
    if (!_tk[i].name[0] || !_tv[i] || std::any_of(_heard.begin(), _heard.end(), [&](const WifiNet& h) { return !strcmp(h.name, _tk[i].name); })) continue;
    if (call(_tk[i], true)) return true;
  }
  end(-1, any ? NO_NET : "Няма такава мрежа наоколо");
  return false;
}

// Opens the address and those it sends us on to. What it answered in the end, 0 = nothing; the client is open then.
int Net::follow(esp_http_client_handle_t h, int64_t& len) {
  for (int hop = 0; hop < 5 && !_stop; hop++) {
    if (esp_http_client_open(h, 0) != ESP_OK) break;
    len = esp_http_client_fetch_headers(h);
    int code = esp_http_client_get_status_code(h);
    if (code < 301 || code > 308 || code == 304) return code;
    char next[16] = "";
    bool on = esp_http_client_set_redirection(h) == ESP_OK;
    esp_http_client_get_url(h, next, sizeof(next));   // cut short: only its beginning counts
    esp_http_client_close(h);
    if (!on || strncmp(next, "https://", 8)) break;
  }
  return 0;
}
// The whole of an address into the PSRAM. size: what it must be, 0 = whatever comes, at most max.
bool Net::get(const char* url, uint8_t*& to, uint32_t& size, uint32_t max, int from, int until) {
  esp_http_client_config_t c = {};
  c.url = url; c.user_agent = "l2pro"; c.timeout_ms = 12000; c.crt_bundle_attach = esp_crt_bundle_attach;
  c.buffer_size = 2048; c.buffer_size_tx = 3072;        // the address GitHub sends us on to is long
  c.disable_auto_redirect = true; c.event_handler = heard; c.user_data = this;
  esp_http_client_handle_t h = esp_http_client_init(&c);
  if (!h) return false;
  bool ok = false; int64_t len = 0;
  do {
    int code = follow(h, len);
    if (code != 200 || len < 0) { Serial.printf("wi-fi: answer %d\n", code); break; }
    uint32_t room = size ? size : len > 0 ? (uint32_t)std::min<int64_t>(len, (int64_t)max + 1) : max;
    if ((size && len > 0 && len != size) || room > max) break;
    if (!(to = (uint8_t*)heap_caps_malloc(room + 1, OUTER))) { end(-1, NO_MEMORY); break; }
    uint32_t got = 0;
    while (got <= room && !_stop) {
      int n = esp_http_client_read(h, (char*)to + got, std::min<uint32_t>(room + 1 - got, 4096));
      if (n < 0) { got = 0; break; }
      if (!n) break;
      got += n;
      if (until > from) _now = from + (int)((uint64_t)got * (until - from) / (room + 1));
    }
    ok = got && got <= room && !_stop && (size ? got == size : esp_http_client_is_complete_data_received(h));
    if (ok) { size = got; to[got] = 0; } else { heap_caps_free(to); to = nullptr; }
  } while (false);
  esp_http_client_close(h);
  esp_http_client_cleanup(h);
  return ok;
}
bool Net::image(const std::string& tag, const ReleaseFile& f, uint8_t*& to, int from, int until) {
  uint32_t n = f.size;
  if (n > IMAGE_MAX || !get((FILES_URL + tag + "/" + f.file).c_str(), to, n, IMAGE_MAX, from, until)) return false;
  uint8_t h[32];
  mbedtls_sha256_ret(to, n, h, 0);
  if (!memcmp(h, f.sha, 32)) return true;
  heap_caps_free(to); to = nullptr;
  end(-1, "Файлът пристигна повреден");
  return false;
}

void Net::fetch() {
  _tags.clear();
  auto lost = [&](const char* why) { if (_now >= 0) end(-1, why); };   // unless it is known better
  _now = 20;
  if (!join()) return;
  if (heap_caps_get_free_size(INNER) < NEED_AFTER) { end(-1, "Няма достатъчно памет, изключи Bluetooth"); return; }
  _now = 60; _note = "Търся коя версия има";
  {
    Bytes j;
    if (!get(TAGS_URL, j.p, j.n, 200000, 60, 80)) { lost(NO_INTERNET); return; }
    _tags = releaseTags(j.text(), j.n);
  }
  if (_tags.empty()) { end(-1, "Няма такава версия за тази платка"); return; }
  if (_want.list) { end(1001, ""); return; }

  // What it runs: the release its version names, else all of them from the newest. The checksum tells, and the board's
  // whole name comes from there too: what the repeater says of itself may be cut short.
  ReleaseFile old, fresh; std::string old_tag, new_tag;
  std::vector<std::string> order = _tags;
  auto it = std::find(order.begin(), order.end(), releaseTagOf(_want.info.ident));
  if (it != order.end()) std::rotate(order.begin(), it, it + 1);
  std::string in_j;
  auto manifest = [&](const std::string& tag, Bytes& j) { if (j.p && in_j == tag) return true;        // the first look brought it already
    j.drop(); in_j = tag; return get((FILES_URL + tag + "/ota-manifest.json").c_str(), j.p, j.n, 400000, 0, 0); };
  Bytes j; int missed = 0;
  for (size_t i = 0; i < order.size() && old_tag.empty() && !_stop; i++) {
    if (!manifest(order[i], j)) { if (_now < 0) return; if (++missed > 2) { end(-1, CUT); return; } continue; }
    if (releaseFile(j.text(), j.n, _want.info.sha, nullptr, old)) old_tag = order[i];
    _now = 80 + (int)(i + 1) * 60 / (int)order.size();
  }
  if (_stop) return;
  if (old_tag.empty()) { end(-1, missed ? CUT : "Версията му не е от нашите издания"); return; }
  for (auto& t : _tags) {                               // the newest one that has this board, or the chosen one
    if (_stop) return;
    if (_want.tag[0] && t != _want.tag) continue;
    if (!manifest(t, j)) { lost(CUT); return; }
    if (releaseFile(j.text(), j.n, nullptr, old.env.c_str(), fresh)) { new_tag = t; break; }
  }
  j.drop();
  if (new_tag.empty()) { end(-1, "Няма такава версия за тази платка"); return; }
  if (!memcmp(old.sha, fresh.sha, 32)) { end(1002, ""); return; }

  Bytes a, b;
  _now = 150; _note = "Свалям новата версия";
  if (!image(new_tag, fresh, b.p, 150, 420)) { lost(CUT); return; }
  _note = "Свалям старата версия";
  if (!image(old_tag, old, a.p, 420, 690)) { lost(CUT); return; }
  WiFi.disconnect(true);                                // the rest is work of our own
  _now = 700; _note = "Сравнявам двете версии";
  DeltaMem mem{outer, giveBack};
  uint32_t most = std::min<uint32_t>(UP_MAX_PATCH, fresh.size + 4096);
  size_t left = heap_caps_get_free_size(OUTER), work = deltaMemory(old.size) + 200000;
  if (left < work + 300000) { end(-1, NO_MEMORY); return; }
  size_t block = heap_caps_get_largest_free_block(OUTER);
  if (block < 100000) { end(-1, NO_MEMORY); return; }
  most = std::min<size_t>(std::min<size_t>(most, left - work), block - 1000);
  uint8_t* f = (uint8_t*)heap_caps_malloc(sizeof(UpPackage) + most, OUTER);
  if (!f) { end(-1, NO_MEMORY); return; }
  uint32_t t0 = millis();
  uint32_t n = deltaMake(a.p, old.size, b.p, fresh.size, f + sizeof(UpPackage), most, mem,
    [](void* s, int k) { Net& me = *(Net*)s; me._now = 700 + k * 280 / 1000; vTaskDelay(1); return !me._stop.load(); }, this);   // the delay: the watchdog looks at the idle task
  Serial.printf("wi-fi: difference %u bytes in %u ms\n", (unsigned)n, (unsigned)(millis() - t0));
  if (!n || !deltaCheck(a.p, old.size, b.p, fresh.size, f + sizeof(UpPackage), n)) { heap_caps_free(f); if (!_stop) end(-1, NO_MEMORY); return; }
  UpPackage p; memset(&p, 0, sizeof(p));
  memcpy(p.magic, "L2UP", 4); p.version = 1; p.platform = _want.info.platform;
  memcpy(p.key, _want.key.id, 6);
  p.old_size = old.size; p.new_size = fresh.size; p.patch_size = n;
  memcpy(p.old_sha, old.sha, 32); memcpy(p.new_sha, fresh.sha, 32);
  mbedtls_sha256_ret(f + sizeof(p), n, p.patch_sha, 0);
  snprintf(p.env, sizeof(p.env), "%s", old.env.c_str()); snprintf(p.name, sizeof(p.name), "%s", _want.name);
  auto brief = [](char (&to)[20], const std::string& tag) { snprintf(to, sizeof(to), "%s", tag.c_str() + (tag.compare(0, 10, "repeaters-") ? 0 : 10)); };
  brief(p.from, old_tag); brief(p.to, new_tag);
  p.made = the_mesh.getRTCClock()->getCurrentTime();
  memcpy(f, &p, sizeof(p));
  _file = f; _file_size = sizeof(p) + n;
  end(1001, "");
}

// ---------------------------------------------------------------- where the group is, for ATAK, iTAK and WinTAK in the same network

void Net::takSend(const std::vector<std::string>& events) {
  { std::lock_guard<std::mutex> l(_mx); _cots = events; _cots_new = true; }
  if (on() || (int32_t)(millis() - _tak_again) < 0 || millis() - _free_at < 10000) return;      // what the one before brought has to be taken first
  _tnote = ""; begin(J_TAK);
}
void Net::takStop() {
  if (_next == J_TAK) _next = J_NONE;
  if (_runs && _job == J_TAK) _stop = true;
  _tst = 0; _tnote = ""; _tak_again = millis();
}
void Net::tak() {
  auto over = [&](const char* why) { if (_stop) return; _tst = -1; _tnote = why; _tak_again = millis() + 60000; };
  if (!join()) { over(_note); return; }
  WiFiUDP udp;
  while (!_stop) {
    if (WiFi.status() != WL_CONNECTED) { over(NO_NET); return; }
    std::vector<std::string> l;
    { std::lock_guard<std::mutex> g(_mx); if (_cots_new) { l = _cots; _cots_new = false; } }
    for (auto& e : l) {                                  // the usual group of TAK for places
      if (udp.beginPacket(IPAddress(239, 2, 3, 1), 6969)) { udp.write((const uint8_t*)e.data(), e.size()); udp.endPacket(); }
      delay(10);
    }
    _tst = 2;
    delay(200);
  }
}
