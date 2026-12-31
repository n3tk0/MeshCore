// SPDX-License-Identifier: GPL-3.0-only
// New firmware for a repeater, from this device: what it runs, where the new one comes from, how it goes; Wi-Fi networks;
// the repeater's settings are read before that and can be put back.
#include "App.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

// read with "get", put back with "set"; the radio last, it counts after a restart. A repeater leaves out what it does not know.
static const char* const KEYS[] = {"name", "tx", "af", "lat", "lon", "repeat", "advert.interval", "flood.advert.interval", "guest.password", "ro.password", "owner.info", "flood.max", "flood.max.unscoped",
  "flood.max.advert", "loop.detect", "allow.read.only", "int.thresh", "cad", "radio.rxgain", "rxdelay", "txdelay", "direct.txdelay", "agc.reset.interval", "path.hash.mode", "multi.acks", "tz.offset", "tz.dst", "radio"};
static constexpr int KEY_N = sizeof(KEYS) / sizeof(KEYS[0]);
static constexpr uint32_t CFG_FRESH_S = 3600;           // settings read so recently are not read again

// "repeaters-v1.19.0-r11", "v1.19.0-r11-eed5246 24 Dec 2026|..." -> "v1.19.0-r11"
static std::string version(const char* s) {
  if (!strncmp(s, "repeaters-", 10)) s += 10;
  std::string v(s, strcspn(s, " |"));
  size_t d = v.rfind('-');
  if (d != std::string::npos && v.size() - d - 1 >= 7 && v.find_first_not_of("0123456789abcdef", d + 1) == std::string::npos) v.resize(d);
  return v.substr(0, 19);
}
static std::string brief(const std::string& v) { size_t d = v.rfind('-'); return d != std::string::npos && d + 1 < v.size() ? v.substr(d + 1) : v; }   // "r11"
static std::string kb(uint32_t b) { return std::to_string((b + 1023) / 1024) + " KB"; }
static bool same6(const uint8_t* a, const uint8_t* b) { return !memcmp(a, b, 6); }
static bool forAny(const UpPackage& p) { static const uint8_t Z[6] = {0}; return same6(p.key, Z); }

std::string App::channelName(int i) const { static const char* const N[UP_CHANNELS] = {"GFSK 100", "GFSK 50", "SF5, 250 kHz", "SF6, 250 kHz", "SF7, 250 kHz", "SF7, 125 kHz", "SF9, 125 kHz"}; return N[i < 0 || i >= UP_CHANNELS ? UP_CHANNELS - 1 : i]; }
std::string App::minutes(uint32_t s) const {
  char b[32];
  if (s < 55) return L("под минута");
  if (s < 5400) snprintf(b, sizeof(b), L("%d мин"), (int)((s + 30) / 60)); else snprintf(b, sizeof(b), L("%d ч %d мин"), (int)(s / 3600), (int)(s % 3600 / 60));
  return b;
}
std::string App::upLink() const {
  char b[48]; int m = _udbm - (int)upSensitivity(upChannel(UP_CHANNELS - 1, 869618));
  snprintf(b, sizeof(b), "%s, %d dBm", m > 45 ? L("силна") : m > 22 ? L("добра") : L("слаба"), _udbm);
  return b;
}
void App::bar(int y, int k) {
  int w = _c->w() - 32, f = w * (k < 0 ? 0 : k > 1000 ? 1000 : k) / 1000;
  _c->round(16, y, w, 14, 7, T.ln); if (f > 0) _c->round(16, y, f < 14 ? 14 : f, 14, 7, T.ac);
}

// ---------------------------------------------------------------- what it runs

bool App::upBusy() { if (!_h.upRun().onSide()) return false; toast(L("Първо да свърши обновяването")); return true; }
void App::upOpen() {
  RepUpdate& u = _h.upRun();
  if (u.runs() || (u.phase() == RepUpdate::FAILED && u.resumable() && same6(_rk.id, u.package().key))) { go(S_UP_RUN); return; }
  if (_uget) { go(S_UP_GET); return; }
  if (_cfg_on) { go(S_UP_CFG); return; }
  go(S_UP);
  _h.upKept(_ukept);
  if (_us == US_OK && _us_of == _rk) return;
  doIt(D_UP_LOOK);
}
void App::upLooked(const UpInfo* i, uint8_t refused, int dbm) {
  if (_us != US_ASKED) return;
  _us = i ? US_OK : refused ? US_CANNOT : US_SILENT; _dirty = true;
  if (i) { _ui = *i; _udbm = _rst_ok && _rst.rssi && _rst.rssi + (_rst.snr4 < 0 ? _rst.snr4 / 4 : 0) < dbm ? _rst.rssi + (_rst.snr4 < 0 ? _rst.snr4 / 4 : 0) : dbm; }   // the weaker way counts
}

void App::dUp() {
  int top = header(L("Нова версия"), nullptr); std::vector<Row> l; _scroll_max = 0;
  if (_us == US_ASKED || _us == US_NONE) { _anim = true; _c->textC(F16B, _c->w() / 2, top + 34, L("Питам го какво работи"), T.mu); return; }
  if (_us != US_OK) {
    int y = top + 18, sk;
    for (const char* s = L(_us == US_SILENT ? "Не отговори" : "Не може по радиото"); *s;) { int n = wrapLine(F19B, s, _c->w() - 32, &sk); _c->text(F19B, 16, y, std::string(s, n).c_str(), T.ink); s += n + sk; y += 26; }
    for (const char* s = L("Работи само с нашия firmware в рипитъра и когато го чуваме направо, без друг помежду. Иди по-близо до него."); *s;) { int n = wrapLine(F15, s, _c->w() - 32, &sk); _c->text(F15, 16, y, std::string(s, n).c_str(), T.mu); s += n + sk; y += 20; }
    button(16, _c->h() - 56, _c->w() - 32, 46, L("Питай пак"), A_ROW, D_UP_LOOK, true, F17B);
    return;
  }
  bool t = tall();
  l.push_back({IC_INFO, L("Работи"), version(_ui.ident), A_NONE, 0, false});
  if (!_ui.enabled()) l.push_back({IC_WARN, L("Изключено е"), L("включи"), A_ROW, D_UP_ON, true});
  for (int i = 0; i < (int)_ukept.size(); i++) if (!memcmp(_ukept[i].old_sha, _ui.sha, 32) && (forAny(_ukept[i]) || same6(_ukept[i].key, _rk.id)))
    l.push_back({IC_CHECK, L("Подготвена"), brief(_ukept[i].to) + ", " + kb(_ukept[i].patch_size), A_UP_PACK, i, false});
  std::string net; for (auto& n : _nets) if (n.known && n.rssi && net.empty()) net = n.name;
  l.push_back({IC_PHONE, L("През телефона"), _h.upPhone() ? L("свързан") : t ? L("няма") : L("няма връзка"), _h.upPhone() ? A_ROW : A_NONE, D_UP_PHONE, false});
  l.push_back({IC_WIFI, L("През Wi-Fi"), net, A_ROW, D_UP_WIFI, false});
  l.push_back({IC_ROT, L("Друга версия"), "", A_ROW, D_UP_VERS, false});
  if (!_ukept.empty()) l.push_back({IC_LIST, L("Подготвени"), std::to_string(_ukept.size()), A_ROW, D_UP_KEPT, false});
  l.push_back({IC_GEAR, t ? L("Мрежи") : L("Мрежи за Wi-Fi"), "", A_ROW, D_UP_NETS, false});
  l.push_back({IC_ROT, L("Питай пак"), "", A_ROW, D_UP_LOOK, false});
  rows(top, l);
}

// ---------------------------------------------------------------- bringing it

void App::upFetch(UpFrom f, const char* tag, bool list) {
  _uw = UpWant(); _uw.key = _rk; _uw.info = _ui; _uw.list = list; snprintf(_uw.tag, sizeof(_uw.tag), "%s", tag);
  for (auto& p : _ppl) if (p.key == _rk) snprintf(_uw.name, sizeof(_uw.name), "%s", p.name);
  _ufrom = f;
  if (f == UF_WIFI && set.wifi_off) { go(S_WIFI); return; }
  if (f == UF_WIFI) { bool any = false; for (auto& n : _nets) any |= n.known; if (!any) { go(S_WIFI); return; } }
  const char* why = _h.upFetch(f, _uw);
  if (why) { toast(L(why)); return; }
  _uget = true; _uget_now = 0; _uget_note = ""; go(S_UP_GET);
}
void App::dUpGet() {
  int w = _c->w(), H = _c->h(), y = header(L(_uw.list ? "Кои версии има" : "Свалям"), _uw.tag[0] ? version(_uw.tag).c_str() : nullptr) + 18, sk; _scroll_max = 0;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 32, &sk); _c->text(f, 16, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  if (_uget) {
    _anim = true;
    say(_uget_note[0] ? L(_uget_note) : L("Свързвам се"), F18, T.ink, 23); y += 14;
    bar(y, _uget_now); y += 28;
    if (!_uw.list) say(L("Пази се тук. После интернет не трябва."), F14, T.mu, 19);
    button(16, H - 58, w - 32, 46, L("Спри"), A_UP_STOP, 0, false, F17B);
    return;
  }
  bool good = _uget_now == 1002;
  _c->icon(good ? IC_CHECK : IC_WARN, 16, y, 22, good ? T.ok : T.er);
  for (const char* s = L(good ? "Вече работи с най-новата" : _uget_note); *s;) { int n = wrapLine(F18, s, w - 62, &sk); _c->text(F18, 46, y, std::string(s, n).c_str(), good ? T.ink : T.er); s += n + sk; y += 23; }
  button(16, H - 58, w - 32, 46, good ? L("Добре") : L("Опитай пак"), good ? A_BACK : A_UP_END, 1, true, F17B);
}

void App::upList() { _uvers.clear(); _h.upVersions(_uvers); go(S_UP_VERS); }
void App::dUpVers() {
  int top = header(L("Друга версия"), nullptr); std::vector<Row> l; std::vector<std::string>& n = _ulab; n.clear(); std::string now = version(_ui.ident);
  for (auto& v : _uvers) n.push_back(version(v.c_str()));
  for (int i = 0; i < (int)n.size(); i++) { bool cur = n[i] == now; l.push_back({cur ? IC_CHECK : IC_PLUS, n[i].c_str(), cur ? L("работи") : i ? "" : L("най-нова"), cur ? A_NONE : A_UP_VERS, i, false, true}); }
  rows(top, l);
  if (l.empty()) _c->textC(F15, _c->w() / 2, top + 34, L("Няма версии"), T.mu);
}
void App::dUpKept() {
  int top = header(L("Подготвени"), nullptr); std::vector<Row> l;
  for (int i = 0; i < (int)_ukept.size(); i++) { auto& p = _ukept[i]; l.push_back({IC_TOWER, p.name[0] ? p.name : p.env, L("от ") + brief(p.from) + L(" към ") + brief(p.to), A_UP_PACK, i, false}); }
  if (!l.empty()) l.push_back({IC_CLOSE, L("Изтрий всички"), "", A_ROW, D_UP_OLD, true});
  rows(top, l);
  if (l.empty()) { _c->textC(F16B, _c->w() / 2, top + 30, L("Няма подготвени"), T.ink); _c->textC(F14, _c->w() / 2, top + 54, L("Прати ги от приложението"), T.mu); }
}

// ---------------------------------------------------------------- before it starts

void App::upPick(const UpPackage& p) {
  if (_us != US_OK || !(_us_of == _rk)) { toast(L("Отвори рипитъра и „Нова версия“")); return; }
  if (memcmp(p.old_sha, _ui.sha, 32)) { toast(L("Не е за версията, с която работи")); return; }
  _up = p; memcpy(_up.key, _rk.id, 6);
  _uauto = true; _uch = l2::upPick((uint32_t)lroundf(_h.radio().freq * 1000), (float)_udbm, _ui.fsk());
  _upb = _scr == S_UP_KEPT ? S_UP_KEPT : S_UP; go(S_UP_ASK);
}
void App::dUpAsk() {
  int w = _c->w(), H = _c->h(), top = header((L("от ") + brief(version(_ui.ident)) + L(" към ") + brief(_up.to)).c_str(), nullptr); _scroll_max = 0;
  bool fits = _up.new_size <= _ui.max_new, place = !fits && _up.new_size <= _ui.max_place, weak = _rst_ok && _rst.mv && _rst.mv < 3600;
  UpChannel c = upChannel(_uch, (uint32_t)lroundf(_h.radio().freq * 1000));
  const char* warn = !_ui.enabled() ? "Обновяването е изключено там" : !fits && !place ? "Файлът е твърде голям за него" : weak ? "Батерията му е слаба, може да не завърши" : place ? "Ако токът му спре накрая, остава без firmware" : nullptr;
  int y = top + 8, sk;
  auto line = [&](const char* a, const std::string& b, uint16_t col) { Canvas::Size z(Canvas::both(F15, a, F16B, b.c_str(), w - 42)); _c->text(F15, 16, y, a, T.mu); int r = w - 32 - Canvas::textW(F15, a) - 10, tw = Canvas::textW(F16B, b.c_str()); _c->text(F16B, w - 16 - (tw < r ? tw : r), y - 1, b.c_str(), col, r); y += 24; };
  uint32_t took = upSeconds(c, _up.patch_size, _ui.sack());
  line(L("За пращане"), kb(_up.patch_size) + ", " + (tall() && took < 55 ? "<" + minutes(60) : minutes(took)), T.ink);   // "under a minute" has no room upright
  line(L("Връзка"), upLink(), T.ink);
  if (_rst_ok && _rst.mv && (tall() || !warn || weak)) line(L("Батерията му"), num("%.2f V", _rst.mv / 1000.), weak ? T.er : T.ink);
  int cy = y + 2; bool p = pressed(A_GO, S_UP_CHANNEL);
  _c->fill(0, cy, w, 40, p ? T.me : T.sf); { const std::string v = ((_uauto ? std::string(L(tall() ? "сам, " : "избира сам, ")) : "") + channelName(_uch)); Canvas::Size z(Canvas::both(F16B, L("Канал"), F15, v.c_str(), w - 40)); _c->text(F16B, 16, cy + 11, L("Канал"), T.ink); _c->textR(F15, w - 16, cy + 12, v.c_str(), T.ac); }
  hit(0, cy, w, 40, A_GO, S_UP_CHANNEL, L("Канал")); y = cy + 46;
  if (warn) for (const char* s = L(warn); *s && y < H - 60;) { int n = wrapLine(F14, s, w - 32, &sk); _c->text(F14, 16, y, std::string(s, n).c_str(), T.er); s += n + sk; y += 17; }
  bool ok = _ui.enabled() && (fits || place);
  int bw = (w - 40) / 2;
  button(16, H - 54, bw, 46, L("После"), A_BACK, 0, false, F17B); if (ok) button(24 + bw, H - 54, bw, 46, L("Обнови го"), A_UP_GO, 0, true, F17B);
}
void App::dUpChannel() {
  int top = header(L("Канал"), nullptr); std::vector<Row> l; std::vector<std::string>& n = _ulab; n.clear(); uint32_t khz = (uint32_t)lroundf(_h.radio().freq * 1000); n.reserve(UP_CHANNELS);
  int best = l2::upPick(khz, (float)_udbm, _ui.fsk());
  l.push_back({_uauto ? IC_CHECK : IC_AUTO, L("Избира сам"), tall() ? "" : L("по-бавен при нужда"), A_UP_CH, -1, false, true});
  bool idle = !_h.upRun().runs() || _h.upRun().phase() == RepUpdate::PAUSED;
  for (int i = 0; i < UP_CHANNELS; i++) {
    bool can = _ui.fsk() || !upFast(i); float m = _udbm - upSensitivity(upChannel(i, khz));
    n.push_back(channelName(i));
    std::string v = !can ? L("той не може") : m < 4 ? L("не стига") : minutes(upSeconds(upChannel(i, khz), _up.patch_size, _ui.sack())) + (i == best && !tall() ? L(", най-добър") : "");
    l.push_back({!_uauto && _uch == i ? IC_CHECK : IC_RANGE, n[i].c_str(), v, can && idle ? A_UP_CH : A_NONE, i, can && m < 4, true});
  }
  rows(top, l);
}
void App::upGo() {
  RepUpdate& u = _h.upRun();
  if (u.runs()) { go(S_UP_RUN); return; }
  if (set.sos) { toast(L("Първо спри SOS")); return; }
  if (!_h.txOn()) { toast(L("Предаването е изключено")); return; }
  int b = _h.battery(); if (b >= 0 && b < 15) { toast(L("Зареди го над 15%")); return; }   // ours
  std::string s; uint32_t t = _h.now(), was = 0;
  if (_h.upSettings(_rk, s)) was = strtoul(s.c_str() + 1, nullptr, 10);
  if (was && t && t - was < CFG_FRESH_S) { upBegin(); return; }
  cfgStart(false);
}
void App::upBegin() {
  bool place = _up.new_size > _ui.max_new;
  const char* why = _h.upStart(_rk, _up, place, _uch, _uauto, _ui.fsk(), _ui.sack());
  if (why) { toast(L(why)); go(S_UP_ASK); return; }
  _us = US_NONE; _uphase = _h.upRun().phase(); go(S_UP_RUN);
}

// ---------------------------------------------------------------- while it runs

void App::dUpRun() {
  RepUpdate& u = _h.upRun(); const UpPackage& p = u.package(); int w = _c->w(), H = _c->h(), sk; char b[200]; _scroll_max = 0;
  std::string ver = brief(p.to);
  int y = header(p.name[0] ? p.name : p.env, ver.c_str()) + 12;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 32, &sk); _c->text(f, 16, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  auto two = [&](const char* a, Act aa, const char* c, Act ca) { int bw = (w - 40) / 2; button(16, H - 58, bw, 46, a, aa, 0, false, F17B); if (c) button(24 + bw, H - 58, bw, 46, c, ca, 0, true, F17B); };
  RepUpdate::Phase ph = u.phase();
  if (ph == RepUpdate::DONE) {
    _c->icon(IC_CHECK, 16, y + 4, 26, T.ok); snprintf(b, sizeof(b), L("Работи с %s"), ver.c_str()); _c->text(F22, 50, y + 2, b, T.ok, w - 60); y += 44;
    say(L("Рестартира се и отговори. Настройките му са същите, а копие от тях има и тук."), F15, T.ink, 21);
    button(16, H - 58, w - 32, 46, L("Готово"), A_UP_END, 0, true, F17B);
    return;
  }
  int k = u.total() ? (int)((uint64_t)u.sent() * 1000 / u.total()) : 0;
  if (ph == RepUpdate::FAILED && !u.resumable()) {
    _c->icon(IC_WARN, 16, y, 26, T.er); y += 2;
    for (const char* s = L(upErrorText(u.error(), u.status())); *s;) { int n = wrapLine(F19B, s, w - 66, &sk); _c->text(F19B, 50, y, std::string(s, n).c_str(), T.er); s += n + sk; y += 25; }
    y += 8; say(L(u.error() == UE_AFTER ? "Може още да се рестартира. Питай го пак след минута." : u.error() == UE_OLD_RUNS ? "Новата не тръгна и той върна старата." : "Рипитърът работи, както преди."), F15, T.ink, 21);
    button(16, H - 58, w - 32, 46, L("Добре"), A_UP_END, 0, true, F17B);
    return;
  }
  _anim = true;
  if (ph == RepUpdate::PAUSED || ph == RepUpdate::FAILED) {
    say(ph == RepUpdate::PAUSED ? L("На пауза") : L(upErrorText(u.error(), u.status())), F19B, ph == RepUpdate::PAUSED ? T.ink : T.er, 25);
    snprintf(b, sizeof(b), L("Стигна %d%% и ги пази 30 минути."), k / 10); say(b, F14, T.mu, 18); y += 6;
    bar(y, k); y += 22;
    if (!u.onSide()) {
      _c->fill(0, y, w, 38, pressed(A_GO, S_UP_CHANNEL) ? T.me : T.sf); { const std::string v = ((u.automatic() ? std::string(L(tall() ? "сам, " : "избира сам, ")) : "") + channelName(u.channel())); Canvas::Size z(Canvas::both(F16B, L("Канал"), F15, v.c_str(), w - 40)); _c->text(F16B, 16, y + 10, L("Канал"), T.ink); _c->textR(F15, w - 16, y + 11, v.c_str(), T.ac); }
      hit(0, y, w, 38, A_GO, S_UP_CHANNEL, L("Канал"));
    }
    two(L("Откажи"), A_UP_STOP, L("Продължи"), A_UP_PAUSE);
    return;
  }
  snprintf(b, sizeof(b), "%d%%", k / 10); int e = _c->text(F30B, 16, y, b, T.ink);
  std::string left = u.secondsLeft(_ms) < 55 ? std::string(L("под минута")) : std::string(L("още ")) + minutes(u.secondsLeft(_ms)); _c->textR(F15, w - 16, y + 12, left.c_str(), T.mu, e + 8); y += 44;
  bar(y, k); y += 24;
  static const char* const P[] = {"", "Питам рипитъра", "Минаваме на другия канал", "Пращам", "Чакам ефир, такъв е законът", "", "Минавам на по-бавен канал", "Проверява новата версия", "Рестартира се", "Спирам го", "", ""};
  if (ph == RepUpdate::SEND) snprintf(b, sizeof(b), L("%s от %s, %s"), num("%.1f", u.sent() / 1024.).c_str(), kb(u.total()).c_str(), channelName(u.channel()).c_str());
  else snprintf(b, sizeof(b), "%s", L(P[ph]));
  say(b, F16B, T.ink, 21);
  if (ph == RepUpdate::WAIT_AIR && u.waitLeft(_ms) > 45) say(L("Дотогава мрежата работи."), F14, T.mu, 18);
  else if (u.onSide()) say(L("Дотогава съобщенията чакат."), F14, T.mu, 18);
  else say(L("Стой близо до него."), F14, T.mu, 18);
  if (u.canPause()) two(L("Спри"), A_UP_STOP, L("Пауза"), A_UP_PAUSE); else if (u.canStop()) two(L("Спри"), A_UP_STOP, nullptr, A_NONE);
}

void App::upTick(uint32_t ms) {
  if (_uget) {
    const char* note = ""; int v = _h.upFetching(note);
    if (v != _uget_now || note != _uget_note) { _uget_now = v; _uget_note = note; _dirty = true; }
    if (_scr == S_UP_GET) _input = ms;
    if (v < 0 || v > 1000) {
      _uget = false; _dirty = true;
      UpPackage p;
      if (v == 1001 && _uw.list) { if (_scr == S_UP_GET) upList(); }
      else if (v == 1001 && _h.upReady(p)) { _h.upKept(_ukept); beep(1); if (_scr == S_UP_GET) { _scr = S_UP; upPick(p); } else toast(L("Новата версия е тук")); }
      else if (_scr != S_UP_GET) toast(L(v == 1002 ? "Вече работи с най-новата" : note));
    }
  }
  RepUpdate& u = _h.upRun();
  if (u.phase() != _uphase) {
    RepUpdate::Phase ph = u.phase(); _uphase = ph; _dirty = true;
    if (ph == RepUpdate::DONE || ph == RepUpdate::FAILED) {
      if (u.error() != UE_STOPPED) beep(ph == RepUpdate::DONE ? 1 : 2);
      if (_scr != S_UP_RUN) toast(ph == RepUpdate::DONE ? L("Рипитърът е обновен") : L(upErrorText(u.error(), u.status())));
      if (same6(_rk.id, u.package().key)) { _us = US_NONE; _rst_ok = false; }
      if (ph == RepUpdate::DONE) _h.upKept(_ukept);
    }
  }
  if (set.sos && u.canPause()) u.pause(ms);             // calling for help comes first
  if (_scr == S_QUICK) { int b = _h.wifiBusy(); if (b != _wf_was) { _wf_was = b; _dirty = true; } }
  if (_scr == S_WIFI && !set.wifi_off && ms - _nets_at >= 700) { _nets_at = stamp(); _nets_ok = _h.wifiNets(_nets); _dirty = true; }
  if (_scr == S_WIFI && !_nets_ok && !set.wifi_off) _anim = true;
  if (_cfg_on && _rw == RW_NONE) cfgNext();
  if (_cfg_on && _scr == S_UP_CFG) _input = ms;
}

// ---------------------------------------------------------------- its settings: kept here before, and put back

void App::cfgStart(bool put) {
  if (repWait()) return;
  _cfg_l.clear(); _cfg_i = _cfg_miss = _cfg_good = 0; _cfg_put = put;
  if (put) {
    std::string s; if (!_h.upSettings(_rk, s)) return;
    for (size_t i = s.find('\n'); i != std::string::npos && i + 1 < s.size();) { size_t e = s.find('\n', i + 1); std::string r = s.substr(i + 1, (e == std::string::npos ? s.size() : e) - i - 1); if (r.find(' ') != std::string::npos) _cfg_l.push_back(r); i = e; }
  } else _cfg = "#" + std::to_string(_h.now()) + "\n";
  _cfg_on = true; go(S_UP_CFG);
}
// each command begins with two letters that come back with the answer: a late one is not taken for the next
static std::string cfgTag(int i) { return std::string(1, (char)('a' + i / 26)) + (char)('a' + i % 26) + "|"; }
void App::cfgNext() {
  int n = _cfg_put ? (int)_cfg_l.size() : KEY_N;
  if (_cfg_i >= n || _cfg_miss >= 3) { cfgEnd(); return; }
  if (!repSend(cfgTag(_cfg_i) + (_cfg_put ? "set " + _cfg_l[_cfg_i] : std::string("get ") + KEYS[_cfg_i]), _cfg_put ? RJ_PUT : RJ_KEEP)) { _cfg_miss = 3; cfgEnd(); }
}
void App::cfgAnswer(const char* text) {
  if (!_cfg_on) return;                                 // skipped meanwhile
  std::string tag = cfgTag(_cfg_i), s = text ? text : "";
  if (!text || s.compare(0, 3, tag)) { if (++_cfg_miss < 3) return; }   // the same one again
  else {
    _cfg_miss = 0; s = s.substr(3);
    if (_cfg_put) { if (!s.compare(0, 2, "OK")) _cfg_good++; }
    else if (!s.compare(0, 2, "> ") && s.size() > 2 && s.find('\n') == std::string::npos) { _cfg += std::string(KEYS[_cfg_i]) + " " + s.substr(2) + "\n"; _cfg_good++; }
    _cfg_i++;
  }
  _dirty = true;
}
void App::cfgEnd() {
  bool lost = _cfg_miss >= 3; _cfg_on = false; _dirty = true;
  if (_cfg_put) {
    char b[64]; snprintf(b, sizeof(b), L("Върнати %d от %d"), _cfg_good, (int)_cfg_l.size()); toast(lost ? L("Няма отговор, провери пак") : b);
    for (int i = 0; i < REP_ITEMS; i++) _rvs[i] = 0;
    if (_scr == S_UP_CFG) go(S_REP);
    return;
  }
  bool kept = !lost && _cfg_good && _h.upKeepSettings(_rk, _cfg);
  _cfg.clear();
  if (_scr != S_UP_CFG) { toast(kept ? L("Настройките му са записани") : L("Настройките му не се записаха")); return; }
  if (kept) { go(S_UP_ASK); upBegin(); }
  else { _scr = S_UP_ASK; ask(L("Не можах да запиша настройките му. Да продължа ли без тях?"), L("Продължи"), D_UP_PLAIN); }
}
std::string App::cfgDate() const { std::string s; if (!_h.upSettings(_rk, s)) return ""; uint32_t t = strtoul(s.c_str() + 1, nullptr, 10); return t ? when(t, false) : "?"; }
void App::dUpCfg() {
  int w = _c->w(), H = _c->h(), n = _cfg_put ? (int)_cfg_l.size() : KEY_N, y = header(L("Настройките му"), nullptr) + 18, sk; char b[32]; _scroll_max = 0; _anim = true;
  for (const char* s = L(_cfg_put ? "Връщам ги в рипитъра" : "Записвам ги тук, за всеки случай"); *s;) { int k = wrapLine(F18, s, w - 32, &sk); _c->text(F18, 16, y, std::string(s, k).c_str(), T.ink); s += k + sk; y += 23; }
  y += 14; bar(y, n ? _cfg_i * 1000 / n : 0); snprintf(b, sizeof(b), L("%d от %d"), _cfg_i, n); _c->text(F15, 16, y + 24, b, T.mu);
  button(16, H - 58, w - 32, 46, _cfg_put ? L("Спри") : L("Пропусни"), A_ROW, D_UP_STOP, false, F17B);
}

// ---------------------------------------------------------------- Wi-Fi networks

void App::dWifi() {
  if (set.wifi_off) {
    int top = header("Wi-Fi", L("изкл.")); _scroll_max = 0;
    _c->textC(F16B, _c->w() / 2, top + 30, L("Wi-Fi е изключен"), T.ink);
    button(12, top + 66, _c->w() - 24, 52, L("Включи Wi-Fi"), A_WIFI_ON, 0, true, F17B);
    return;
  }
  int top = header("Wi-Fi", _nets_ok ? nullptr : L("търся")); std::vector<Row> l;
  for (int i = 0; i < (int)_nets.size(); i++) { auto& n = _nets[i]; l.push_back({n.known ? IC_CHECK : n.open ? IC_WIFI : IC_LOCK, n.name, n.known ? n.rssi ? L("запомнена") : n.hidden ? L("скрита") : L("не се чува") : n.open ? L("без парола") : L("парола"), A_WIFI, i, false}); }
  l.push_back({IC_PLUS, L("Скрита мрежа"), "", A_ROW, D_NET_HIDDEN, false});
  if (_nets_ok) l.push_back({IC_ROT, L("Търси пак"), "", A_ROW, D_WIFI_SCAN, false});
  rows(top, l);
  if (_nets.empty()) _c->textC(F15, _c->w() / 2, _c->h() - 34, L("Може и мрежа от телефона"), T.mu);
}

// ---------------------------------------------------------------- what the buttons do

bool App::upAct(Act a, int arg) {
  RepUpdate& u = _h.upRun();
  switch (a) {
    case A_UP_PACK: if (arg < (int)_ukept.size()) { UpPackage p = _ukept[arg]; upPick(p); } return true;
    case A_UP_VERS: if (arg < (int)_uvers.size()) { std::string t = _uvers[arg]; upFetch(_ufrom, t.c_str(), false); } return true;
    case A_UP_CH:
      if (u.runs() || (u.phase() == RepUpdate::FAILED && u.resumable())) { u.setChannel(arg < 0 ? l2::upPick((uint32_t)lroundf(_h.radio().freq * 1000), (float)_udbm, _ui.fsk()) : arg, arg < 0); go(S_UP_RUN); return true; }
      _uauto = arg < 0; _uch = arg < 0 ? l2::upPick((uint32_t)lroundf(_h.radio().freq * 1000), (float)_udbm, _ui.fsk()) : arg; go(S_UP_ASK); return true;
    case A_UP_GO: upGo(); return true;
    case A_UP_PAUSE: if (u.canPause()) u.pause(_ms); else { if (set.sos) { toast(L("Първо спри SOS")); return true; } u.resume(_ms); } return true;
    case A_UP_STOP:
      if (_scr == S_UP_GET) { _h.upFetchStop(); _uget = false; go(S_UP); return true; }
      ask(L("Да спра ли обновяването? Рипитърът остава със старата версия."), L("Спри"), D_UP_STOP); return true;
    case A_UP_END: if (arg == 1) { UpWant w = _uw; upFetch(_ufrom, w.tag, w.list); return true; } go(S_REP); if (_rin && _rw == RW_NONE) doIt(D_REP_STATUS); return true;
    case A_WIFI_ON:
      set.wifi_off ^= 1; _h.saveSettings(set);
      if (set.wifi_off) { if (_uget && _ufrom == UF_WIFI) { _h.upFetchStop(); _uget = false; } _h.wifiStop(); }
      else if (_scr == S_WIFI) { _h.wifiScan(); _nets_ok = false; _nets_at = stamp(); }
      return true;
    case A_WIFI:
      if (arg >= (int)_nets.size()) return true;
      _net = _nets[arg].name; _net_hidden = false;
      if (_nets[arg].known) ask(std::string(L("Да забравя ли мрежата ")) + _net + "?", L("Забрави"), D_WIFI_FORGET);
      else if (_nets[arg].open) { _h.wifiAdd(_net.c_str(), "", false); _nets_ok = _h.wifiNets(_nets); }
      else startEdit(E_WIFI_PW, "", S_WIFI);
      return true;
    default: return false;
  }
}
bool App::upDo(Do d) {
  switch (d) {
    case D_UP: upOpen(); return true;
    case D_UP_LOOK: {
      if (upBusy() || repWait()) return true;
      _h.wifiNets(_nets);
      const char* why = _h.upLook(_rk); _us_of = _rk; _us = why ? US_SILENT : US_ASKED; if (why) toast(L(why)); return true;
    }
    case D_UP_ON:
      if (_scr != S_ASK) { ask(L("Да разреша ли обновяване по радиото? Само ти, с паролата му, можеш да го правиш."), L("Разреши"), d); return true; }
      go(S_UP); repSend("set ota on", RJ_UP_ON); return true;
    case D_UP_WIFI: upFetch(UF_WIFI, "", false); return true;
    case D_UP_PHONE: upFetch(UF_PHONE, "", false); return true;
    case D_UP_VERS: upFetch(_h.upPhone() ? UF_PHONE : UF_WIFI, "", true); return true;
    case D_UP_KEPT: _h.upKept(_ukept); go(S_UP_KEPT); return true;
    case D_UP_OLD:
      if (_scr != S_ASK) { ask(L("Да изтрия ли подготвените файлове?"), L("Изтрий"), d); return true; }
      for (auto& p : _ukept) _h.upDrop(p);
      _h.upKept(_ukept); go(S_UP_KEPT); return true;
    case D_UP_NETS: case D_NETS: go(S_WIFI); return true;
    case D_UP_STOP:
      if (_scr == S_UP_CFG) { bool put = _cfg_put; _cfg_on = false; if (put) go(S_REP); else { go(S_UP_ASK); if (_rw == RW_NONE) upBegin(); else { _rw = RW_NONE; upBegin(); } } return true; }
      _h.upRun().stop(_ms); go(S_UP_RUN); return true;
    case D_UP_PLAIN: go(S_UP_ASK); upBegin(); return true;
    case D_UP_BACK:
      if (upBusy()) return true;
      if (_scr != S_ASK) { ask(std::string(L("Да върна ли настройките му от ")) + cfgDate() + "?", L("Върни"), d); return true; }
      go(S_REP); cfgStart(true); return true;
    case D_NET_HIDDEN: startEdit(E_NET_NAME, "", S_WIFI); return true;
    case D_WIFI_SCAN: _h.wifiScan(); _nets_ok = false; return true;
    case D_WIFI_FORGET: _h.wifiForget(_net.c_str()); go(S_WIFI); _nets_ok = _h.wifiNets(_nets); return true;
    default: return false;
  }
}

}  // namespace l2
