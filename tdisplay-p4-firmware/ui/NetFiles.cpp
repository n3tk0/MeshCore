// SPDX-License-Identifier: GPL-3.0-only
// Files over Wi-Fi: the page for a browser and the ready maps from our releases on GitHub. Both write to the card, or a new
// version straight to the other half of the flash. A file that is not whole yet has another name and goes on later.
#include "Net.h"
#include "Card.h"
#include <atomic>
#include <WiFi.h>
#include <algorithm>
#include <dirent.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <fcntl.h>
#include <mbedtls/sha256.h>
#include <memory>
#include <new>
#include <miniz.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace l2;
extern "C" esp_err_t esp_crt_bundle_attach(void* conf);

bool imageFits(const uint8_t* d, size_t n);   // UIDevice.cpp: our image, for this P4 and its chip revision
static constexpr const char* MAPS_URL = "https://github.com/n3tk0/MeshCore/releases/download/l2pro-maps/";
static constexpr const char ROOT[] = "/sdcard/";
static constexpr uint32_t IDLE_MS = 600000, HEAD_MS = 4000, BODY_MS = 10000, BLOCK = 8192, PIECE_MAX = 1 << 20;
static const char* const NOT_WRITTEN = "Файлът не се записа";
static const char* const BROKE_OFF = "Мрежата прекъсна";

static uint32_t sizeOf(const std::string& path) { struct stat st; return stat(path.c_str(), &st) ? 0 : st.st_size; }
static std::string onCard(const std::string& name) { return ROOT + name; }
// other files that never came whole
static void sweep(const char* end, const std::string& but) {
  std::vector<std::string> old;
  if (DIR* d = opendir("/sdcard")) {
    while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n.size() == 21 && !n.compare(16, 5, end) && n != but) old.push_back(n); }
    closedir(d);
  }
  for (auto& n : old) unlink(onCard(n).c_str());
}
static std::string shortened(const std::string& s, size_t n) { if (s.size() <= n) return s; while (n && ((uint8_t)s[n] & 0xC0) == 0x80) n--; return s.substr(0, n); }      // at the end of a letter
struct Block { uint8_t* p = (uint8_t*)heap_caps_malloc(BLOCK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL); ~Block() { heap_caps_free(p); } };   // the card writes straight from it
std::atomic<int> card_writing{0};   // Card::sectors() does not wait 10 s for the FatFs lock while this writes
static bool writeAll(int f, const uint8_t* p, int n) { card_writing++; while (n > 0) { int k = write(f, p, n); if (k <= 0) break; p += k; n -= k; } card_writing--; return n <= 0; }

// ---------------------------------------------------------------- from loop()

const char* Net::busyWith() const {
  if ((_runs && _job == J_FETCH && !_stop) || _next == J_FETCH) return "Първо да свърши обновяването";
  if ((_runs && _job == J_MAP && !_stop) || _next == J_MAP) return "Първо да свърши свалянето";
  return nullptr;
}
const char* Net::webStart(bool english) {
  if ((_runs && _job == J_SERVE && !_stop) || _next == J_SERVE) return nullptr;
  if (const char* why = busyWith()) return why;
  _en = english;
  { std::lock_guard<std::mutex> l(_mx); _ws = WebState(); _ws.st = 1; }
  begin(J_SERVE);
  return nullptr;
}
void Net::webStop() {
  if (_next == J_SERVE) _next = J_NONE;
  if (_runs && _job == J_SERVE) _stop = true;
  std::lock_guard<std::mutex> l(_mx); _ws = WebState();
}
void Net::web(WebState& s) { std::lock_guard<std::mutex> l(_mx); s = _ws; }
const char* Net::mapsLook() {
  if (const char* why = busyWith()) return why;
  _mst = 1; begin(J_MAPS);
  return nullptr;
}
bool Net::mapsReady(std::vector<ReadyMap>& out) {
  if (_next == J_MAPS || _runs || _job != J_MAPS || _now != 1001) return false;
  out = _ready; _mst = 0;
  return true;
}
const char* Net::mapGet(const ReadyMap& m) {
  if (const char* why = busyWith()) return why;
  if (!_card->in()) return "Сложи microSD";
  _want_map = m; _mst = 1; begin(J_MAP);
  return nullptr;
}
int Net::mapGetting(const char*& note) {
  note = "";
  if (!_mst || _next == J_MAP || _next == J_MAPS || (_job != J_MAP && _job != J_MAPS)) return _mst;
  int v = _now; note = _note;
  return _runs ? std::max(1, std::min(v, 999)) : v;
}
void Net::mapStop() { if (_next == J_MAP || _next == J_MAPS) _next = J_NONE; if (_runs && (_job == J_MAP || _job == J_MAPS)) _stop = true; _mst = 0; }
// a whole file is waiting for its place: the maps are open here, not in the task
bool Net::handed(std::string& part, std::string& name, WebKind& kind) {
  int full = 1; if (!_hand.compare_exchange_strong(full, 4)) return false;      // from here handOver() waits however long it takes
  part = _hand_part; name = _hand_name; kind = _hand_kind;
  return true;
}
bool Net::handOver(const std::string& part, const std::string& name, WebKind kind) {
  _hand_part = part; _hand_name = name; _hand_kind = kind; _hand = 1;
  for (int i = 0; i < 1500 && _hand == 1; i++) delay(20);
  int none = 1; if (_hand.compare_exchange_strong(none, 0)) return false;       // nobody came for it
  while (_hand == 4) delay(20);                                      // laying out a big map takes seconds
  return _hand == 2;
}

// ---------------------------------------------------------------- where the satellites are

const char* Net::satLook(uint32_t utc) {
  if (const char* why = busyWith()) return why;
  if ((_runs && _job == J_SERVE && !_stop) || _next == J_SERVE) return "Първо да свърши свалянето";
  if (!_known[0].name[0]) return "Първо избери мрежа";
  if (!_runs && _next == J_NONE) _orb_utc = utc;        // a task that still ends does not read this: it is not of this kind, or it was asked already
  if ((_runs && _job == J_SATS && !_stop) || _next == J_SATS) return nullptr;
  _orb_utc = utc; _ost = 1; begin(J_SATS);
  return nullptr;
}
int Net::satState(const char*& note) {
  note = "";
  if (!_ost || _next == J_SATS || _runs) return _ost;
  int v = _job == J_SATS ? _now.load() : 0;             // 0: something else took its place
  note = _note; _ost = 0;
  return v == 1001 ? v : v < 0 ? -1 : 0;
}
esp_err_t Net::heard(esp_http_client_event_t* e) {
  if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "Date")) if (uint32_t t = httpDate(e->header_value)) ((Net*)e->user_data)->_date = t;
  return ESP_OK;
}
// NOAA puts there every hour what the satellites of the GPS say of themselves, a file for each day. Nothing of us is sent.
void Net::satellites() {
  static constexpr const char* URL = "https://noaa-cors-pds.s3.amazonaws.com/";
  static constexpr uint32_t PACKED = 200000, TEXT = 700000;
  _now = 20; _date = 0;
  if (!join()) return;
  if (!_orb) _orb = (Orbits*)heap_caps_malloc(sizeof(Orbits), MALLOC_CAP_SPIRAM);
  char* text = (char*)heap_caps_malloc(TEXT, MALLOC_CAP_SPIRAM);
  auto* z = (tinfl_decompressor*)heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM);
  uint32_t utc = _orb_utc;
  if (_orb) new (_orb) Orbits();
  auto day = [&](uint32_t t) {                          // the file of that day; what is useful in it stays in _orb
    char path[48]; orbitsPath(t, path);
    uint8_t* p = nullptr; uint32_t n = 0;
    if (!get((std::string(URL) + path).c_str(), p, n, PACKED, 0, 0)) return;
    int at = gzStart(p, n);
    if (at) {
      size_t in = n - at - 8, out = TEXT; tinfl_init(z);
      tinfl_status s = tinfl_decompress(z, p + at, &in, (uint8_t*)text, (uint8_t*)text, &out, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
      if (s == TINFL_STATUS_DONE) _orb->add(text, out, utc);
    }
    heap_caps_free(p);
  };
  if (!_orb || !text || !z) end(-1, "Няма достатъчно памет");
  else {
    if (!utc) { uint8_t* p = nullptr; uint32_t n = 0; get((std::string(URL) + "rinex/none").c_str(), p, n, 1000, 0, 0); heap_caps_free(p); utc = _date; }     // it only tells the time
    if (utc && !_stop) {
      day(utc);
      if (_date && !_stop && (_date > utc ? _date - utc : utc - _date) > 1800) { utc = _date; new (_orb) Orbits(); day(utc); }     // our clock is wrong
      if (_orb->count(utc) < 24 && !_stop) day(utc - 86400);      // the day has just begun: the file of the last one ends at midnight
    }
    if (!_stop) {
      int n = utc ? _orb->count(utc) : 0; _orb->got = _date ? _date : utc;
      Serial.printf("satellites: %d\n", n);
      if (n >= 4) end(1001, ""); else if (_now >= 0) end(-1, _date ? "Още няма нови данни" : NO_INTERNET);
    }
  }
  heap_caps_free(text); heap_caps_free(z);
}

// ---------------------------------------------------------------- the page

void Net::tell(int st, const char* note) { std::lock_guard<std::mutex> l(_mx); if (_stop) return; _ws.st = st; _ws.note = note; }

void Net::serve() {
  bool known = false, ours = false;
  for (auto& h : _heard) for (auto& k : _tk) known |= k.name[0] && !strcmp(k.name, h.name);
  for (int i = 0; i < KNOWN_MAX; i++) known |= _veiled && _tk[i].name[0] && _tv[i];
  if (!known || !join()) {                              // no network of ours around: one of its own, no internet needed
    if (_stop) return;
    char pw[12]; snprintf(pw, sizeof(pw), "%08u", (unsigned)(esp_random() % 100000000));
    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP("T-Display P4", pw)) { tell(-1, "Не стана"); return; }
    ours = true; delay(100);
    std::lock_guard<std::mutex> l(_mx); snprintf(_ws.pw, sizeof(_ws.pw), "%s", pw);
  }
  auto address = [&] {
    std::lock_guard<std::mutex> l(_mx);
    _ws.own = ours; snprintf(_ws.net, sizeof(_ws.net), "%s", ours ? "T-Display P4" : WiFi.SSID().c_str()); snprintf(_ws.addr, sizeof(_ws.addr), "%s", (ours ? WiFi.softAPIP() : WiFi.localIP()).toString().c_str());
    snprintf(_ws.code, sizeof(_ws.code), "%s", _gate.code());
  };
  _gate.begin(esp_random()); address();
  _done_part.clear(); for (auto& t : _tickets) t = Ticket();
  WiFiServer srv(80); srv.begin(); srv.setNoDelay(true);
  tell(2);
  uint32_t last = millis(), piece = 0;
  while (!_stop) {
    if (_gate.shut()) { delay(300); tell(-1, "Много грешни кодове"); break; }
    if (millis() - last > IDLE_MS) { tell(-1, "Никой не прати нищо 10 минути"); break; }
    if (_ws.st == 3 && millis() - piece > 6000) tell(_ws.version[0] ? 4 : 2);
    WiFiClient c = srv.available();
    if (!c) {
      if (!ours && WiFi.status() != WL_CONNECTED) { if (!join()) { tell(-1, BROKE_OFF); break; } address(); }
      delay(15);
      continue;
    }
    if (answer(c)) last = piece = millis();
    c.stop();
  }
  srv.end();
  if (_ota_on) { esp_ota_abort(_ota); _ota_on = false; }
  _ota_part.clear();
  if (ours) WiFi.softAPdisconnect(true);
}

static void reply(WiFiClient& c, int code, const char* type, const char* body, size_t n) {
  char h[200]; int k = snprintf(h, sizeof(h), "HTTP/1.1 %d L2\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %u\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n", code, type, (unsigned)n);
  c.write((const uint8_t*)h, k);
  while (n && c.connected()) { size_t w = c.write((const uint8_t*)body, std::min<size_t>(n, 1400)); if (!w) break; body += w; n -= w; }
  c.flush();
}
// One file of the card to the browser, whole or from where it broke off.
bool Net::give(WiFiClient& c, const WebAsk& q) {
  auto status = [&](int code) { reply(c, code, "text/plain", "", 0); return false; };
  std::string path;
  for (auto& t : _tickets) if (!t.id.empty() && t.id == q.ticket) path = t.path;
  if (path.empty()) return status(404);
  Card::Hold card(_card);
  struct stat st; int f = -1;
  if (!card.ok || stat(onCard(path).c_str(), &st) || S_ISDIR(st.st_mode) || (f = open(onCard(path).c_str(), O_RDONLY)) < 0) return status(404);
  const uint32_t size = st.st_size; uint32_t at = 0, end = size;
  bool part = q.ranged && q.from < 0x7FFFFFFF;          // further than that the card cannot be asked to begin
  if (part && (q.from >= size || q.to < q.from)) { close(f); return status(416); }
  if (part) { at = q.from; if (q.to < size - 1) end = q.to + 1; if (at && lseek(f, at, SEEK_SET) < 0) { close(f); return status(500); } }
  Block buf; if (!buf.p) { close(f); return status(500); }
  const std::string name = path.substr(path.rfind('/') + 1);
  std::string h = std::string("HTTP/1.1 ") + (part ? "206" : "200") + " L2\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string(end - at) + "\r\nAccept-Ranges: bytes\r\n";
  if (part) h += "Content-Range: bytes " + std::to_string(at) + "-" + std::to_string(end - 1) + "/" + std::to_string(size) + "\r\n";
  h += "Content-Disposition: attachment; filename*=UTF-8''" + webPercent(name) + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
  { std::lock_guard<std::mutex> l(_mx); if (!_stop) { _ws.st = 3; _ws.out = true; _ws.note = ""; _ws.part = 0; snprintf(_ws.file, sizeof(_ws.file), "%s", shortened(name, sizeof(_ws.file) - 1).c_str()); } }
  bool ok = c.write((const uint8_t*)h.data(), h.size()) == h.size();
  while (ok && at < end && !_stop) {
    int k = read(f, buf.p, std::min<uint32_t>(end - at, BLOCK));
    if (k <= 0) break;                                  // the card went out: the browser sees that it is not whole
    for (int s = 0; ok && s < k && !_stop; ) { size_t w = c.write(buf.p + s, k - s); if (!w) ok = false; s += w; }
    at += k;
    std::lock_guard<std::mutex> l(_mx); _ws.part = (uint64_t)at * 1000 / size;
  }
  close(f); c.flush();
  std::lock_guard<std::mutex> l(_mx); if (!_stop) { _ws.st = _ws.version[0] ? 4 : 2; _ws.out = false; }
  return true;
}
// true = somebody with the code asked for something
bool Net::answer(WiFiClient& c) {
  std::string head; size_t e; uint32_t t = millis();
  c.setNoDelay(true);
  while ((e = head.find("\r\n\r\n")) == std::string::npos) {
    if (_stop || millis() - t > HEAD_MS || head.size() > 4000 || (!c.connected() && !c.available())) return false;
    char b[256]; int n = c.available() > 0 ? c.read((uint8_t*)b, sizeof(b)) : 0;
    if (n > 0) head.append(b, n); else delay(2);
  }
  WebAsk q;
  auto status = [&](int code) { reply(c, code, "text/plain", "", 0); return false; };
  if (!webAsk(head.data(), e + 4, q)) return status(400);
  if (q.method == "GET" && q.path == "/") { std::string p = webPage(_en); reply(c, 200, "text/html", p.data(), p.size()); return false; }
  if (q.method == "GET" && q.path == "/get") return give(c, q);
  const bool list = q.path == "/list", ticket = q.path == "/ticket";
  if (!(q.method == "GET" && (q.path == "/state" || list || ticket)) && !(q.method == "PUT" && q.path == "/file")) return status(404);
  bool put = q.method == "PUT"; std::unique_ptr<Card::Hold> card;
  std::string rest = head.substr(e + 4); uint32_t left = q.length;
  auto drain = [&] {                                    // a browser that is still sending does not hear the answer
    left -= std::min<uint32_t>(left, rest.size()); rest.clear();
    uint8_t b[512]; uint32_t t = millis();
    while (left && c.connected() && !_stop && millis() - t < BODY_MS) { int n = c.available() > 0 ? c.read(b, std::min<uint32_t>(left, sizeof(b))) : 0; if (n > 0) left -= n; else delay(2); }
  };
  if (!_gate.open(q.code)) { if (put && left <= PIECE_MAX) drain(); return status(_gate.shut() ? 423 : 403); }

  auto no = [&](const char* why) { if (put && left <= PIECE_MAX) drain(); std::string j = "{\"no\":\"" + webText(tr(why, _en)) + "\"}"; reply(c, 200, "application/json", j.data(), j.size()); return true; };
  auto have = [&](uint32_t n) { char j[32]; int k = snprintf(j, sizeof(j), "{\"have\":%u}", (unsigned)n); reply(c, 200, "application/json", j, k); return true; };
  if (!webPath(q.dir) || (ticket && (!webPath(q.name) || q.name.empty()))) return no("Не приемам такъв файл");
  if (list) {
    std::vector<WebFile> l; bool more = false;
    { Card::Hold h(_card); if (!h.ok) return no("Сложи microSD"); if (!_card->list(q.dir, l, more)) return no("Няма такава папка"); }
    std::string j = webList(l, more); reply(c, 200, "application/json", j.data(), j.size());
    return true;
  }
  if (ticket) {
    struct stat st;
    { Card::Hold h(_card); if (!h.ok) return no("Сложи microSD"); if (stat(onCard(q.name).c_str(), &st) || S_ISDIR(st.st_mode)) return no("Няма такъв файл"); }
    char id[24]; snprintf(id, sizeof(id), "%08x%08x", (unsigned)esp_random(), (unsigned)esp_random());
    _tickets[_ticket++ % 8] = {id, q.name};
    std::string j = std::string("{\"t\":\"") + id + "\"}"; reply(c, 200, "application/json", j.data(), j.size());
    return true;
  }
  std::string name; WebKind kind = webPlace(q.dir, q.name, name);
  const std::string part = webPart(q.dir.empty() ? q.name : q.dir + "/" + q.name, q.size, q.stamp);
  if (!q.size) return no("Файлът е празен");
  if (!kind) return no("Не приемам такъв файл");
  if (part == _done_part) { if (put) drain(); return have(q.size); }        // our last answer got lost
  const bool fw = kind == WK_FIRMWARE;
  uint32_t got = 0;
  if (fw) {
    const esp_partition_t* p = esp_ota_get_next_update_partition(nullptr);
    if (onTrial()) return no("Изчакай проверката");
    if (!p || q.size < 100000) return no("Не е версия за T-Display P4");
    if (q.size > p->size) return no("Не се побира тук, качи я по кабел");
    if (part != _ota_part) {
      if (_ota_on) esp_ota_abort(_ota);
      _ota_on = false; _ota_part.clear();
      if (esp_ota_begin(p, OTA_WITH_SEQUENTIAL_WRITES, &_ota) != ESP_OK) return no("Не стана");
      _ota_on = true; _ota_part = part; _ota_have = 0;
      std::lock_guard<std::mutex> l(_mx); _ws.version[0] = 0;
    }
    got = _ota_have;
  } else {
    card.reset(new Card::Hold(_card));
    if (!card->ok) return no("Сложи microSD");
    struct stat st; if (kind == WK_FILE && !q.dir.empty() && (stat(onCard(q.dir).c_str(), &st) || !S_ISDIR(st.st_mode))) return no("Няма такава папка");
    got = sizeOf(onCard(part));
    if (got > q.size) { unlink(onCard(part).c_str()); got = 0; }
    if (!got) sweep(".part", part);
    if (!put && !_card->room(q.size - got)) return no("Няма място на картата");
  }
  { std::lock_guard<std::mutex> l(_mx); if (!_stop) { _ws.st = 3; _ws.out = false; _ws.note = ""; snprintf(_ws.file, sizeof(_ws.file), "%s", shortened(name.substr(name.rfind('/') + 1), sizeof(_ws.file) - 1).c_str()); _ws.part = (uint64_t)got * 1000 / q.size; } }
  if (!put) return have(got);
  if (q.at != got || !q.length || q.length > PIECE_MAX || q.length > q.size - got) { if (left <= PIECE_MAX) drain(); return have(got); }

  Block buf; int f = -1; const char* bad = buf.p ? nullptr : "Не стана";
  if (!bad && !fw && (f = open(onCard(part).c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666)) < 0) bad = NOT_WRITTEN;
  int fill = 0; t = millis();
  while (!bad && left && !_stop) {
    int n = 0;
    if (!rest.empty()) { n = std::min<int>(rest.size(), BLOCK - fill); memcpy(buf.p + fill, rest.data(), n); rest.erase(0, n); }
    else if (c.available() > 0) n = c.read(buf.p + fill, std::min<uint32_t>(left, BLOCK - fill));
    if (n <= 0) { if (!c.connected() || millis() - t > BODY_MS) break; delay(1); continue; }
    n = std::min<uint32_t>(n, left);
    t = millis(); fill += n; left -= n;
    if (fill < (int)BLOCK && left) continue;
    if (fw && !got && !imageFits(buf.p, fill)) bad = "Не е версия за T-Display P4";
    else if (fw ? esp_ota_write(_ota, buf.p, fill) != ESP_OK : !writeAll(f, buf.p, fill)) bad = NOT_WRITTEN;
    else { got += fill; fill = 0; std::lock_guard<std::mutex> l(_mx); _ws.part = (uint64_t)got * 1000 / q.size; }
  }
  if (fw && !got) fill = 0;                             // too little to know what it is: it starts over
  if (fill && !bad && !(fw ? esp_ota_write(_ota, buf.p, fill) != ESP_OK : !writeAll(f, buf.p, fill))) got += fill;   // the piece broke off: what came of it stays
  if (f >= 0 && close(f)) bad = NOT_WRITTEN;
  if (fw) _ota_have = got;
  if (bad) { if (fw && _ota_on) { esp_ota_abort(_ota); _ota_on = false; _ota_part.clear(); } return no(bad); }
  if (left || _stop) return true;                       // nobody is there to hear it
  if (got < q.size) return have(got);

  // the whole of it is here
  if (fw) {
    _ota_on = false; _ota_part.clear();
    char v[24]; const char* why = esp_ota_end(_ota) == ESP_OK ? versionIn(esp_ota_get_next_update_partition(nullptr), v) : "Файлът пристигна повреден";
    if (why) return no(why);
    std::lock_guard<std::mutex> l(_mx); if (!_stop) { _ws.st = 4; memcpy(_ws.version, v, sizeof(v)); }
  } else {
    if (!handOver(part, name, kind)) return no(NOT_WRITTEN);
    std::lock_guard<std::mutex> l(_mx); _ws.files++; if (!_stop) _ws.st = _ws.version[0] ? 4 : 2;      // a version that came before still waits to be put in
  }
  _done_part = part;
  return have(q.size);
}

// ---------------------------------------------------------------- ready maps

void Net::listMaps() {
  _ready.clear(); _now = 20;
  if (!join()) return;
  uint8_t* j = nullptr; uint32_t n = 0;
  if (!get((std::string(MAPS_URL) + "maps.json").c_str(), j, n, 60000, 20, 900)) { if (_now >= 0) end(-1, NO_INTERNET); return; }
  readyMaps((const char*)j, n, _ready);
  heap_caps_free(j);
  end(1001, "");
}
// goes on from `got` to the end of the file; false = it broke off
bool Net::pull(const char* url, int f, uint32_t& got, uint32_t size, mbedtls_sha256_context& sha, uint8_t* buf) {
  esp_http_client_config_t c = {};
  c.url = url; c.user_agent = "l2pro"; c.timeout_ms = 12000; c.crt_bundle_attach = esp_crt_bundle_attach; c.buffer_size = 2048; c.buffer_size_tx = 3072; c.disable_auto_redirect = true;
  esp_http_client_handle_t h = esp_http_client_init(&c);
  if (!h) return false;
  char range[32]; snprintf(range, sizeof(range), "bytes=%u-", (unsigned)got);
  if (got) esp_http_client_set_header(h, "Range", range);
  int64_t len = 0; int code = follow(h, len);
  bool ok = code == (got ? 206 : 200) && (len <= 0 || len == (int64_t)(size - got));      // anything else would not fit to what is here
  if (code == 200 && got) _whole = true;                // it cannot begin in the middle
  while (ok && got < size && !_stop) {
    int n = esp_http_client_read(h, (char*)buf, std::min<uint32_t>(size - got, BLOCK));
    if (n <= 0) { ok = false; break; }
    if (!writeAll(f, buf, n)) { end(-1, NOT_WRITTEN); ok = false; break; }
    mbedtls_sha256_update(&sha, buf, n);
    got += n; _now = 60 + (int)((uint64_t)got * 930 / size);
  }
  esp_http_client_close(h); esp_http_client_cleanup(h);
  return ok && got == size;
}
void Net::bring() {
  const ReadyMap m = _want_map;
  _now = 20;
  if (!join()) return;
  Card::Hold card(_card);
  if (!card.ok) { end(-1, "Сложи microSD"); return; }
  std::string part = webPart(m.file, m.size, m.date); part.replace(16, 5, ".down");
  Block buf; uint32_t got = sizeOf(onCard(part));
  if (!buf.p) { end(-1, "Няма достатъчно памет, изключи Bluetooth"); return; }
  if (got > m.size) { unlink(onCard(part).c_str()); got = 0; }
  if (!got) sweep(".down", part);
  if (!_card->room(m.size - got)) { end(-1, "Няма място на картата"); return; }
  int f = open(onCard(part).c_str(), O_RDWR | O_CREAT, 0666);
  if (f < 0) { end(-1, NOT_WRITTEN); return; }
  mbedtls_sha256_context sha; mbedtls_sha256_init(&sha); mbedtls_sha256_starts(&sha, 0);
  auto done = [&](int st, const char* note) { mbedtls_sha256_free(&sha); if (f >= 0) close(f); f = -1; if (st) end(st, note); };
  if (got) {                                            // the sum goes over all of it: read what is here
    _note = "Проверявам свалените";
    for (uint32_t at = 0; at < got && !_stop; ) { int n = read(f, buf.p, std::min<uint32_t>(got - at, BLOCK)); if (n <= 0) { done(-1, NOT_WRITTEN); return; } mbedtls_sha256_update(&sha, buf.p, n); at += n; _now = 60 + (int)((uint64_t)at * 930 / m.size); if (!(at / BLOCK % 32)) vTaskDelay(1); }
  }
  _note = "Свалям картата";
  std::string url = MAPS_URL + m.file;
  for (int tries = 0; got < m.size && !_stop; ) {
    uint32_t was = got; _whole = false;
    if (pull(url.c_str(), f, got, m.size, sha, buf.p)) break;
    if (_stop) break;
    if (_now < 0) { done(0, ""); return; }
    if (_whole) { got = 0; mbedtls_sha256_starts(&sha, 0); if (lseek(f, 0, SEEK_SET) || ftruncate(f, 0)) { done(-1, NOT_WRITTEN); return; } }
    if (got > was + 100000) tries = 0;
    if (++tries > 5) { done(-1, "Свалянето прекъсна"); return; }
    for (int i = 0; i < tries * 20 && !_stop; i++) delay(100);
    if (WiFi.status() != WL_CONNECTED && !_stop) { int v = _now; const char* n = _note; if (!join() && tries >= 5) { done(0, ""); return; } _now = v; _note = n; }
  }
  if (_stop) { done(0, ""); return; }
  uint8_t h[32]; mbedtls_sha256_finish(&sha, h);
  done(0, "");
  if (memcmp(h, m.sha, 32)) { unlink(onCard(part).c_str()); end(-1, "Файлът пристигна повреден"); return; }
  _now = 995;
  std::string safe;
  end(handOver(part, m.file, webKind(m.file, safe)) ? 1001 : -1, NOT_WRITTEN);
}
