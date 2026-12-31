// SPDX-License-Identifier: GPL-3.0-only
// The fourth part of UITask: new firmware for repeaters. The radio for core/RepUpdate, the prepared packages in our flash,
// the phone app that brings them (core/UpSource) and Wi-Fi (Net).
#include <target.h>
#include "UITask.h"
#include <FS.h>
#include <algorithm>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <mbedtls/sha256.h>
#include "../../MyMesh.h"
#include <helpers/esp32/SerialBLEInterface.h>

extern MyMesh the_mesh;
extern SerialBLEInterface bluetooth_interface;   // of main.cpp
using namespace l2;

fs::FS* messageFs();        // UITask.cpp; null = it did not start
bool flashWrite(const char* path, const uint8_t* d, size_t n, bool add);

static constexpr const char* DIR = "/upd";
static constexpr int KEEP_MAX = 12;
static constexpr size_t KEEP_BYTES = 1500000;           // together; the rest of the disk is for the messages
static constexpr uint8_t OTA_REQUEST = 0x40, OTA_INFO = 1;

static uint8_t* outer(size_t n) { return (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void sha(const uint8_t* d, size_t n, uint8_t out[32]) { mbedtls_sha256(d, n, out, 0); }
static std::string pathOf(const UpPackage& p) {
  char b[40];
  snprintf(b, sizeof(b), "%s/%02x%02x%02x%02x%02x%02x.l2u", DIR, p.patch_sha[0], p.patch_sha[1], p.patch_sha[2], p.patch_sha[3], p.key[0], p.key[1]);
  return b;
}
static std::string settingsOf(const ConvKey& k) {
  char b[40];
  snprintf(b, sizeof(b), "%s/%02x%02x%02x%02x%02x%02x.cfg", DIR, k.id[0], k.id[1], k.id[2], k.id[3], k.id[4], k.id[5]);
  return b;
}
// written beside and then renamed: a cut leaves the old one
static bool writeWhole(const std::string& path, const uint8_t* d, size_t n) {
  fs::FS* fs = messageFs();
  if (!fs) return false;
  fs->mkdir(DIR);
  std::string tmp = std::string(DIR) + "/new.tmp";
  bool ok = flashWrite(("/msgs" + tmp).c_str(), d, n, false);
  if (ok) ok = fs->rename(tmp.c_str(), path.c_str());     // LittleFS replaces the old file itself: no moment without one
  if (!ok) fs->remove(tmp.c_str());
  return ok;
}

// ---------------------------------------------------------------- the radio

uint32_t UITask::Link::ask(const uint8_t* req, int len) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(u._up_key.id, 6);
  uint32_t tag = 0, est = 0;
  return c && the_mesh.uiSendZeroHopRequest(*c, req, len, tag, est) != MSG_SEND_FAILED ? tag : 0;
}
bool UITask::Link::side(const UpChannel* c) {
  if (!c) { u.radioFree(1500); the_mesh.uiMeshChannel(); return true; }
  if (u._call_in || u._talk_to.kind || !u.radioFree(1500)) return false;
  return the_mesh.uiSideChannel(c->khz / 1000.f, c->bw / 1000.f, c->sf, c->cr);
}
uint32_t UITask::Link::airWait(uint32_t air_ms) { return u._budget.until(millis(), air_ms); }
void UITask::Link::airUsed(uint32_t air_ms) { u._budget.add(millis(), air_ms); u._air_new = true; }   // in _sent_air it is already: onPacketLogged()

const char* UITask::look() {
  static const uint8_t ASK[2] = {OTA_REQUEST, OTA_INFO};
  ContactInfo* c = the_mesh.lookupContactByPubKey(_look_of.id, 6);
  uint32_t est = 0;
  _look_tag = 0;
  if (!c || the_mesh.uiSendZeroHopRequest(*c, ASK, sizeof(ASK), _look_tag, est) == MSG_SEND_FAILED) { _look_tag = 0; return "Не може да се изпрати"; }
  _look_until = millis() + std::max<uint32_t>(est, 4000) + 2000;
  return nullptr;
}
const char* UITask::upLook(const ConvKey& k) { _look_of = k; _look_try = 1; return look(); }

const char* UITask::upStart(const ConvKey& k, const UpPackage& p, bool in_place, int channel, bool automatic, bool fast, bool sack) {
  if (!the_mesh.isTxAllowed()) return "Предаването е изключено";
  if (_up.runs() || _job >= 0 || _restart_at) return "Не стана";
  if (_call_in || _talk_to.kind || the_mesh.radioOnSideChannel()) return "Радиото е заето";
  if (!the_mesh.lookupContactByPubKey(k.id, 6)) return "Не може да се изпрати";
  fs::FS* fs = messageFs();
  std::string path = pathOf(p);
  UpPackage any = p; memset(any.key, 0, sizeof(any.key));   // made for every one of these boards, not only for this repeater
  if (fs && !fs->exists(path.c_str())) path = pathOf(any);
  File f = fs ? fs->open(path.c_str(), "r") : File();
  if (!f || f.size() != sizeof(UpPackage) + p.patch_size) return "Файлът пристигна повреден";
  if (_patch) heap_caps_free(_patch);
  _patch = outer(p.patch_size);
  if (!_patch) return "Няма достатъчно памет";
  uint8_t h[32];
  bool ok = f.seek(sizeof(UpPackage)) && f.read(_patch, p.patch_size) == p.patch_size;
  f.close();
  if (ok) { sha(_patch, p.patch_size, h); ok = !memcmp(h, p.patch_sha, 32); }
  if (!ok) { heap_caps_free(_patch); _patch = nullptr; return "Файлът пристигна повреден"; }
  _up_key = k;
  _up.start(millis(), p, _patch, in_place, (uint32_t)lroundf(_prefs->freq * 1000), channel, automatic, fast, sack);
  return nullptr;
}

// ---------------------------------------------------------------- packages and settings in our flash

struct Kept { std::string path; size_t size; UpPackage p; };
static std::vector<Kept> packages() {                   // the newest first; what cannot be read goes
  std::vector<Kept> l; std::vector<std::string> bad;
  fs::FS* fs = messageFs();
  File d = fs ? fs->open(DIR) : File();
  if (!d || !d.isDirectory()) return l;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    std::string n = f.path();
    if (n.size() < 5 || n.compare(n.size() - 4, 4, ".l2u")) continue;
    Kept k; k.path = n; k.size = f.size();
    if (f.read((uint8_t*)&k.p, sizeof(k.p)) == sizeof(k.p) && upPackageOk(k.p) && k.size == sizeof(k.p) + k.p.patch_size) l.push_back(k); else bad.push_back(n);
  }
  for (auto& n : bad) fs->remove(n.c_str());
  std::sort(l.begin(), l.end(), [](const Kept& a, const Kept& b) { return a.p.made > b.p.made; });
  return l;
}
bool UITask::keepPackage(const uint8_t* file, size_t n) {
  fs::FS* fs = messageFs();
  UpPackage p; memcpy(&p, file, sizeof(p));
  if (!fs || n > KEEP_BYTES) return false;
  std::vector<Kept> l = packages();
  size_t all = n; int count = 1;
  for (auto& k : l) {                                   // the same step for the same repeater is replaced, the oldest ones make room
    bool same = k.path == pathOf(p) || (!memcmp(k.p.key, p.key, 6) && !memcmp(k.p.old_sha, p.old_sha, 32) && !memcmp(k.p.new_sha, p.new_sha, 32));
    if (same || all + k.size > KEEP_BYTES || count >= KEEP_MAX) { if (!(_up.runs() && !memcmp(k.p.patch_sha, _up.package().patch_sha, 32))) fs->remove(k.path.c_str()); continue; }
    all += k.size; count++;
  }
  return writeWhole(pathOf(p), file, n);
}
void UITask::upKept(std::vector<UpPackage>& out) { out.clear(); for (auto& k : packages()) out.push_back(k.p); }
void UITask::upDrop(const UpPackage& p) { if (fs::FS* fs = messageFs()) fs->remove(pathOf(p).c_str()); }
bool UITask::upKeepSettings(const ConvKey& k, const std::string& s) { return writeWhole(settingsOf(k), (const uint8_t*)s.data(), s.size()); }
bool UITask::upSettings(const ConvKey& k, std::string& s) {
  fs::FS* fs = messageFs();
  std::string p = settingsOf(k);
  if (!fs || !fs->exists(p.c_str())) return false;
  File f = fs->open(p.c_str(), "r");
  if (!f || f.size() < 3 || f.size() > 8000) return false;
  s.resize(f.size());
  return f.read((uint8_t*)&s[0], s.size()) == s.size() && s[0] == '#';
}

// ---------------------------------------------------------------- the phone and Wi-Fi

uint8_t* UITask::Phone::take(size_t n) { return outer(n); }
void UITask::Phone::give(uint8_t* p) { heap_caps_free(p); }
void UITask::Phone::sha256(const uint8_t* d, size_t n, uint8_t out[32]) { sha(d, n, out); }
bool UITask::Phone::keep(const uint8_t* file, size_t n) {
  if (!u.keepPackage(file, n)) return false;
  if (u._bring != B_PHONE) u._say = "Нова подготвена версия от телефона";   // loopDevice() shows it
  return true;
}
int UITask::onAppFrame(const uint8_t* d, size_t n, uint8_t* out) { return _ready && !_restored ? _phone.frame(millis(), d, n, out) : 0; }

const char* UITask::upFetch(UpFrom from, const UpWant& w) {
  upFetchStop();
  _bring_note = "";
  if (from == UF_WIFI) {
    if (_app.set.wifi_off) return "Wi-Fi е изключен";
    const char* why = _net.start(w);
    if (!why) { _bring = B_WIFI; _bring_st = 1; }
    return why;
  }
  if (!upPhone()) return "Телефонът не отговори";
  UpWish q{}; memcpy(q.key, w.key.id, 6); memcpy(q.name, w.name, sizeof(q.name)); q.info = w.info; memcpy(q.tag, w.tag, sizeof(q.tag)); q.list = w.list;
  _phone.want(millis(), q);
  uint8_t b[UP_FRAME_MAX];
  the_mesh.uiPushToApp(b, _phone.wanted(b));            // when it is lost, the app asks by itself (PF_POLL)
  _bring = B_PHONE; _bring_st = 1;
  return nullptr;
}
void UITask::upFetchStop() {
  if (_bring == B_WIFI) _net.stop();
  if (_bring == B_PHONE) { bool asked = _bring_st >= 0 && _bring_st <= 1000; _phone.cancel(); uint8_t none = 0; if (asked) the_mesh.uiPushToApp(&none, 1); }
  _bring = B_NONE; _bring_st = 0;
}
int UITask::upFetching(const char*& note) { note = _bring_note; return _bring_st; }
bool UITask::upReady(UpPackage& p) { p = _brought; return _bring != B_NONE && _bring_st == 1001; }
void UITask::upVersions(std::vector<std::string>& out) { out = _bring == B_PHONE ? _phone.versions() : _net.tags(); }

void UITask::loopUpdate(uint32_t ms) {
  if (_look_tag && (int32_t)(ms - _look_until) >= 0 && (_look_try++ >= 2 || look())) { _look_tag = 0; _app.upLooked(nullptr, 0, 0); }

  _up.step(ms, _link);
  if (_air_new && ms - _air_kept > 60000) { _air_new = false; _air_kept = ms; keepAir(); }
  if (_up.phase() != _up_ph) {
    _up_ph = _up.phase();
    if (_up_ph == RepUpdate::DONE) {                    // the package was made for this one: it has no more use
      upDrop(_up.package());
      Serial.println("repeater updated");
    }
    if (!_up.runs() && !_up.resumable() && _patch) { heap_caps_free(_patch); _patch = nullptr; }
    if (!_up.onSide() && _air_new) { _air_new = false; _air_kept = ms; keepAir(); }
  }

  std::string part, name; WebKind kind;
  if (!_app.sliding() && _net.handed(part, name, kind)) {
    bool ok = _card.accept(part.c_str(), name.c_str(), kind);
    if (ok && kind == WK_MAP) { snprintf(_app.set.own_map, sizeof(_app.set.own_map), "%s", name.c_str()); _settings_dirty = true; _settings_at = millis(); }
    _net.taken(ok);
  }
  if (_phone.known() && !hasConnection()) _phone.gone();
  if (_net.waits() && _bt_wake != 1) {                  // Wi-Fi and Bluetooth hardly fit together in the inner memory: when nobody uses it, it makes room
    if (!hasConnection() && !bluetooth_interface.hasPeer()) sleepBluetooth();
    _net.loop();
  } else if (!_net.waits()) _net.loop();
  if (_bring == B_PHONE && _bring_st >= 0 && _bring_st <= 1000) {
    _bring_st = _phone.state(ms, _bring_note);
    if (_bring_st == 1001) _brought = _phone.got();
    if (_bring_st < 0) { uint8_t none = 0; the_mesh.uiPushToApp(&none, 1); }
  }
  if (_bring == B_WIFI && _bring_st >= 0 && _bring_st <= 1000) {
    int s = _net.state(_bring_note);
    size_t n = 0;
    uint8_t* f = s == 1001 ? _net.take(n) : nullptr;    // a list of versions brings no file
    if (f) {
      memcpy(&_brought, f, sizeof(_brought));
      if (!keepPackage(f, n)) { s = -1; _bring_note = "Няма място, изтрий от подготвените"; }
      heap_caps_free(f);
    }
    _bring_st = s;
  }
}
