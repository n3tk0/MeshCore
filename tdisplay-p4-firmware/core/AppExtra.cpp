// SPDX-License-Identifier: GPL-3.0-only
// Quotes and reactions, the text being typed, the torch, QR codes, saved radio settings, the air over a day.
#include "App.h"
#include <stdlib.h>
#include <string.h>

namespace l2 {

// ---------------------------------------------------------------- quotes and reactions

Quote quoteOf(const char* t) {
  Quote q; const char* p = t;
  if (t[0] == '@' && t[1] == '[') { p = strstr(t, "] > "); if (!p || p - t > 35) return q; q.who = t + 2; q.who_n = p - t - 2; p += 2; }
  if (p[0] != '>' || p[1] != ' ') return q;
  q.text = p + 2; const char* e = strchr(q.text, '\n');
  if (!e || !e[1] || e == q.text) return q;
  q.text_n = e - q.text; q.rest = e + 1;
  return q;
}
std::string noQuote(const std::string& t) {
  size_t n = t.find(": "); if (n > 32) n = 0; else n += 2;
  Quote q = quoteOf(t.c_str() + n); if (!q.rest && n) { q = quoteOf(t.c_str()); if (q.rest) n = 0; }
  return q.rest ? t.substr(0, n) + q.rest : t;
}
std::string App::quote(const Msg& m) const {
  std::string t = noQuote(m.text), who; size_t n = !m.out && _conv.kind == 'c' ? t.find(": ") : std::string::npos;
  if (n < 33) { who = t.substr(0, n); t = t.substr(n + 2); }
  for (auto& c : t) if (c == '\n') c = ' ';
  const char* s = t.c_str(); int left = 22; while (*s && left--) nextSign(s);
  if (*s) { t.resize(s - t.c_str()); while (!t.empty() && t.back() == ' ') t.pop_back(); t += "…"; }
  return (who.empty() ? "" : "@[" + who + "] ") + "> " + t + "\n";
}
// MeshCore Open sends "r:1a2b:00" (a sum over the message, the number of the sign), MeshCore One the sign and a sum on a new line.
// Which message it was cannot be known from them here.
void plainReaction(std::string& t, bool channel) {
  size_t n = channel ? t.find(": ") : std::string::npos; n = n < 33 ? n + 2 : 0;
  const char* s = t.c_str() + n; size_t len = t.size() - n;
  auto hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
  if (len == 9 && s[0] == 'r' && s[1] == ':' && s[6] == ':' && hex(s[2]) && hex(s[3]) && hex(s[4]) && hex(s[5]) && hex(s[7]) && hex(s[8])) {
    static const char* const QUICK[] = {"👍", "❤️", "😂", "🎉", "👏", "🔥"};
    int i = strtol(s + 7, nullptr, 16);
    t = t.substr(0, n) + (i < 6 ? QUICK[i] : "🙂"); return;
  }
  const char* e = strchr(s, '\n');
  if (!e || e == s || e - s > 60 || len - (e - s) - 1 != 8) return;
  for (const char* p = e + 1; *p; p++) if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z' && *p != 'i' && *p != 'l' && *p != 'o' && *p != 'u'))) return;
  const char* at = strstr(s, "@["); const char* z = at && at < e ? at : e;                   // "👍@[name]"
  if (z == s || z - s > 24) return;
  for (const char* p = s; p < z; p++) if ((uint8_t)*p < 0x80 || ((uint8_t)*p >= 0xC0 && (uint8_t)*p < 0xE2)) return;       // only signs, no letters
  t.resize(z - t.c_str());
}

// ---------------------------------------------------------------- the text being typed

// Draws it and the cursor; returns where it ends (upright). right: how far it may go lying, bottom: how low upright.
int App::keysText(int right, int bottom, bool low) {
  const int c = (int)cur(); const std::string& t = _text; int e = 0;
  _kl.clear();
  if (tall()) {
    const int w = _c->w(); int sk; const char* s = t.c_str();
    while (*s) { int l = wrapLine(F18, s, w - 24, &sk); _kl.push_back({(size_t)(s - t.c_str()), (size_t)l}); s += l + sk; if (!*s && sk) _kl.push_back({t.size(), 0}); }
    if (_kl.empty()) _kl.push_back({0, 0});
    const size_t fit = (bottom - 50) / 22; size_t at = 0;
    while (at + 1 < _kl.size() && (int)_kl[at + 1].first <= c) at++;
    if (_ks + fit > _kl.size() || !_after) _ks = _kl.size() > fit ? _kl.size() - fit : 0;   // here: the first line shown
    if (at < _ks) _ks = at;
    if (at >= _ks + fit) _ks = at - fit + 1;
    int y = 50; _ky0 = y;
    for (size_t k = _ks; k < _kl.size() && k < _ks + fit; k++, y += 22) {
      std::string line = t.substr(_kl[k].first, _kl[k].second);
      _c->text(F18, 12, y, line.c_str(), T.ink);
      if (k == at) { size_t n = c - _kl[k].first; e = 12 + Canvas::textW(F18, line.substr(0, n).c_str()); if (n > line.size() || (n && n == line.size() && n < t.size() && t[c - 1] == ' ')) e += 5; if (e > w - 4) e = w - 4; _c->fill(e + 1, y + 1, 2, 20, T.ac); }
    }
    hit(0, 47, w, bottom - 47, A_CURSOR, 0, L("Текст"));
    return y;
  }
  const int x = 44, room = right - x - 8; const char* s = t.c_str();
  if (_ks > t.size() || !_after) _ks = 0;                  // lying: the first byte shown
  if ((int)_ks >= c && _ks && _ms - _ks_at > 150) { _ks_at = _ms; for (int k = 0; k < 6 && _ks; k++) _ks = lastSign(t.substr(0, _ks).c_str()); }   // more of the beginning
  if ((int)_ks > c) _ks = c;
  while ((int)_ks < c && Canvas::textW(F19B, t.substr(_ks, c - _ks).c_str()) > room) { const char* p = s + _ks; nextSign(p); _ks = p - s; }
  size_t z = _ks; while (z < t.size()) { const char* p = s + z; nextSign(p); if (Canvas::textW(F18, t.substr(_ks, p - s - _ks).c_str()) > room) break; z = p - s; }
  _c->text(F18, x, 12, t.substr(_ks, z - _ks).c_str(), T.ink);
  e = x + Canvas::textW(F18, t.substr(_ks, c - _ks).c_str());
  _c->fill(e + (_after ? -1 : 1), 12, 2, 22, T.ac);
  _kl.push_back({_ks, z - _ks});
  hit(x, 0, right - x, 46, A_CURSOR, 0, L("Текст"));
  (void)low;
  return 46;
}
void App::cursorAt(int x, int y) {
  if (_kl.empty()) return;
  int k = 0, x0 = 44;
  if (tall()) { x0 = 12; k = (int)_ks + (y - _ky0 < 0 ? 0 : (y - _ky0) / 22); if (k >= (int)_kl.size()) k = _kl.size() - 1; }
  const std::string line = _text.substr(_kl[k].first, _kl[k].second); const char *s = line.c_str(), *best = s; int d = 10000;
  for (const char* p = s; ; ) { int q = abs(x0 + Canvas::textW(F18, line.substr(0, p - s).c_str()) - x); if (q <= d) { d = q; best = p; } if (!*p) break; nextSign(p); }
  size_t after = _text.size() - _kl[k].first - (best - s);
  if (after != _after) { _after = after; suggest(); }
  _dirty = true;
}

// ---------------------------------------------------------------- the torch, a QR code

void App::dTorch() {
  int w = _c->w(), H = _c->h(); _scroll_max = 0;
  _c->clear(0xFFFF); _c->textC(F15, w / 2, H - 34, L("Докосни, за да угасне"), 0x4A49);
  hit(0, 0, w, H, A_TORCH, 0, L("Угаси"));
}
void App::openQr(const ConvKey& k, Screen back) {
  char key[65]; std::string t; int type = 1;
  if (k.kind == 'c') {
    int i = _st.find(k); if (i < 0 || !_h.channelKeyText(k, key)) return;
    _qr_t = _st.at(i).name; t = "meshcore://channel/add?name=" + urlText(_qr_t.c_str()) + "&secret=" + key;
  } else {
    _qr_t = _h.nodeName(); for (auto& p : _ppl) if (k.kind && p.key == k) { _qr_t = p.name; type = p.type; }
    if (!_h.publicKey(k, key)) return;
    t = "meshcore://contact/add?name=" + urlText(_qr_t.c_str()) + "&public_key=" + key + "&type=" + std::to_string(type);
  }
  Qr q(t); _qr = q.dark; _qr_n = q.size; _qr_back = back;
  if (_qr_n) go(S_QR);
}
void App::dQr() {
  Canvas::Size z(0);
  int w = _c->w(), H = _c->h(), top = 0, x0 = 0, y; _scroll_max = 0;
  if (tall()) top = header(_qr_t.c_str(), nullptr);
  else {
    _c->icon(IC_BACK, 11, 11, 22, T.ac); hit(0, 0, 80, 60, A_BACK, 0, L("Назад"));
    int sk; y = 50; for (const char* s = _qr_t.c_str(); *s && y < H - 90;) { int l = wrapLine(F14B, s, w - H - 14, &sk); _c->text(F14B, 8, y, std::string(s, l).c_str(), T.ink, w - H - 10); s += l + sk; y += 18; }
    y = H - 74; for (const char* s = L("Сканирай от MeshCore"); *s;) { int l = wrapLine(F13, s, w - H - 14, &sk); _c->text(F13, 8, y, std::string(s, l).c_str(), T.mu, w - H - 10); s += l + sk; y += 16; }
    x0 = w - H;
  }
  int side = tall() ? w : H, k = side / (_qr_n + 4); if (side - k * _qr_n < 6 * k) k = side / (_qr_n + 6);                      // white around it, at least three squares
  int x = x0 + (side - k * _qr_n) / 2; y = top + (side - k * _qr_n) / 2;
  _c->fill(x0, top, side, side, 0xFFFF);
  for (int j = 0; j < _qr_n; j++) for (int i = 0; i < _qr_n;) { if (!_qr[j * _qr_n + i]) { i++; continue; } int a = i; while (i < _qr_n && _qr[j * _qr_n + i]) i++; _c->fill(x + a * k, y + j * k, (i - a) * k, k, 0); }
  if (tall() && H - top - side > 20) _c->textC(F14, w / 2, top + side + (H - top - side - 16) / 2, L("Сканирай от MeshCore"), T.mu);
}

// ---------------------------------------------------------------- radio settings under a name

void App::dSlots() {
  int top = header(tall() ? L("Запазени") : L("Запазени настройки"), nullptr); bool any = false;
  std::vector<Row> l; char b[64];
  for (int i = 0; i < 4; i++) {
    const RadioSlot& q = set.radios[i];
    if (!q.name[0]) { if (!_slot_del) l.push_back({IC_PLUS, L("Запази сегашните"), "", A_SLOT, i, false}); continue; }
    snprintf(b, sizeof(b), "%s, SF%d, %s", num("%.3f", q.r.freq).c_str(), q.r.sf, num("%g kHz", q.r.bw).c_str());
    l.push_back({_slot_del ? IC_BKSP : IC_RANGE, q.name, b, A_SLOT, i, _slot_del}); any = true;
  }
  // one free line is enough
  bool free = false; std::vector<Row> k; for (auto& r : l) { if (r.icon == IC_PLUS) { if (free) continue; free = true; } k.push_back(r); }
  if (any) k.push_back({_slot_del ? IC_BACK : IC_BKSP, _slot_del ? L("Готово") : L("Изтрий запазена"), "", A_ROW, D_SLOT_DEL, false});
  rows(top, k);
}

// ---------------------------------------------------------------- the air over a day

void App::dDay(int top, int bottom) {
  const int w = _c->w(), N = AirDay::N, gx = 38, gw = w - gx - 8, have = _day.count(_ms); char b[96];
  const int gap = 40, h = (bottom - top - 26 - gap - 20) / 2, y1 = top + 26, y2 = y1 + h + gap;
  int most = 0, lo = 0, hi = -200;
  for (int i = N - have; i < N; i++) { most = std::max(most, _day.busy(i, _ms)); int n = _day.noise(i, _ms); if (n) { lo = std::min(lo, n); hi = std::max(hi, n); } }
  snprintf(b, sizeof(b), L("Зает %s%% от последния час"), num("%.1f", _day.hour(_ms) / 10.).c_str()); _c->text(F14B, 12, top + 4, b, T.ink, w - 24);
  auto X = [&](int i) { return gx + i * gw / N; };
  auto frame = [&](int y, const char* up, const char* down) { Canvas::Size z(0); _c->fill(gx, y, gw, 1, T.ln); _c->fill(gx, y + h, gw, 1, T.ln); _c->textR(F13, gx - 4, y - 6, up, T.mu); _c->textR(F13, gx - 4, y + h - 10, down, T.mu); };
  static const int SC[] = {50, 100, 250, 500, 1000}; int sc = 1000; for (int v : SC) if (most <= v) { sc = v; break; }
  snprintf(b, sizeof(b), "%d%%", sc / 10); frame(y1, b, "0%");
  for (int i = N - have; i < N; i++) { int v = _day.busy(i, _ms) * h / sc; if (v || _day.busy(i, _ms)) _c->fill(X(i), y1 + h - std::max(v, 1), X(i + 1) - X(i), std::max(v, 1), heat(std::min(1.f, _day.busy(i, _ms) / 300.f), dark())); }
  if (hi == -200) snprintf(b, sizeof(b), "%s", L("Шум: още няма данни")); else snprintf(b, sizeof(b), L("Шум от %d до %d dBm"), lo, hi);
  _c->text(F14B, 12, y2 - 23, b, T.ink, w - 24);
  if (hi != -200) {
    int mid = (lo + hi) / 2, up = std::max(hi + 2, mid + 6), dn = std::min(lo - 2, mid - 6), was = -1; char d[8];
    snprintf(b, sizeof(b), "%d", up); snprintf(d, sizeof(d), "%d", dn); frame(y2, b, d);
    for (int i = N - have; i < N; i++) {
      int n = _day.noise(i, _ms); if (!n) { was = -1; continue; }
      int y = y2 + h - (n - dn) * h / (up - dn), a = was < 0 ? y : std::min(was, y), z = was < 0 ? y : std::max(was, y);
      _c->fill(X(i), a - 1, X(i + 1) - X(i), z - a + 2, T.ac); was = y;
    }
  }
  _c->text(F13, gx, y2 + h + 3, L("преди 24 ч"), T.mu); _c->textR(F13, gx + gw, y2 + h + 3, L("сега"), T.mu);
}

// ---------------------------------------------------------------- files over Wi-Fi

void App::openWeb() {
  if (_scr != S_WEB) _web_back = _scr;
  if (set.wifi_off) { go(S_WIFI); return; }
  const char* why = _h.webStart();
  if (why) { toast(L(why)); return; }
  _h.web(_web); go(S_WEB);
}
void App::openGetMap() {
  if (_scr != S_GETMAP) _get_back = _scr;
  if (set.wifi_off) { go(S_WIFI); return; }
  if (!_getting) {
    std::vector<WifiNet> n; _h.wifiNets(n); bool known = false; for (auto& x : n) known |= x.known;
    if (!known) { toast(L("Първо избери мрежа")); go(S_WIFI); return; }
    const char* why = _h.mapsLook();
    if (why) { toast(L(why)); return; }
    _ready_ok = false; _ready.clear(); _get_now = 0;
  }
  go(S_GETMAP);
}
void App::webTick(uint32_t ms) {
  if (ms - _web_at < 250) return;
  _web_at = ms;
  if (_scr == S_WEB) { _h.web(_web); _dirty = true; }
  if (int u = _h.usbState()) { if (u != _usb_st) _dirty = true; _usb_st = u; if (_scr != S_USB && _scr != S_SOS && _scr != S_PIN && _scr != S_EMPTY && !locked()) go(S_USB); }     // nothing else until it is back
  if (_getting) {
    _get_now = _h.mapGetting(_get_note);
    if (_get_now < 0 || _get_now > 1000) { _getting = false; if (_scr != S_GETMAP || !_on) { toast(_get_now < 0 ? L(_get_note) : L("Картата е готова")); if (_get_now > 0) _get_now = 0; } }
    if (_scr == S_GETMAP) _dirty = true;
  } else if (_scr == S_GETMAP && !_ready_ok && _get_now >= 0) {
    _ready_ok = _h.mapsReady(_ready); if (!_ready_ok) { int v = _h.mapGetting(_get_note); if (v < 0) _get_now = v; } _dirty = true;
  }
}
void App::dWeb() {
  int w = _c->w(), H = _c->h(), y = header(tall() ? L("Файлове") : L("Файлове през Wi-Fi"), nullptr) + 8, sk; _scroll_max = 0;
  auto say = [&](const char* s, const Font& f, uint16_t c) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += f.height + 1; } y += 5; };
  if (_web.st <= 1) {
    if (!_web.st) say(L("Спряно"), F18, T.ink); else say(_web.st < 0 ? L(_web.note) : L("Включвам Wi-Fi"), F18, _web.st < 0 ? T.er : T.ink);
    if (_web.st == 1) _anim = true; else button(12, H - 56, w - 24, 46, L("Опитай пак"), A_ROW, D_WEB, true, F17B);
    return;
  }
  if (_web.st == 4) {
    say((std::string(L("Пристигна версия ")) + _web.version).c_str(), F18, T.ink); say(L("Ако не тръгне, устройството само връща сегашната."), F14, T.mu);
    button(12, H - 56, w - 24, 46, L("Сложи я и рестартирай"), A_ROW, D_WEB_INSTALL, true, F17B);
    return;
  }
  if (_web.st == 3) {
    _anim = true;
    say(_web.file, F18, T.ink); y += 6;
    _c->round(12, y, w - 24, 12, 6, T.me); _c->round(12, y, std::max(12, (w - 24) * _web.part / 1000), 12, 6, T.ac); y += 22;
    char b[16]; snprintf(b, sizeof(b), "%d%%", _web.part / 10); say(b, F16B, T.ink);
    say(_web.out ? L("Пращам файла") : L("Може да прекъсне, после продължава оттам."), F14, T.mu);
    return;
  }
  std::string net = _web.net;
  if (_web.own) say((L("Свържи се с мрежа ") + net + L(", парола ") + _web.pw).c_str(), F14, T.ink); else say((L("В същата мрежа, ") + net + L(", отвори в браузър")).c_str(), F14, T.ink);
  { const std::string at = std::string("http://") + _web.addr; Canvas::Size z(Canvas::fits(F18, at.c_str(), w - 24)); say(at.c_str(), F18, T.ac); }      // an address in two rows is typed wrong
  _c->text(F14, 12, y + 6, L("Код"), T.mu); std::string c = _web.code; if (c.size() == 6) c.insert(3, " "); _c->text(F22, 24 + Canvas::textW(F14, L("Код")), y, c.c_str(), T.ink); y += 34;
  if (_web.files) { char b[48]; snprintf(b, sizeof(b), _web.files == 1 ? L("Получен е %d файл") : L("Получени са %d файла"), _web.files); say(b, F14B, T.ok); }
  else if (_web.note[0]) say(L(_web.note), F14, T.er);
  if (H - y > 70) say(L("Цялата карта с памет, в двете посоки."), F14, T.mu);
  if (H - y > 50) button(12, H - 48, w - 24, 40, L("Спри"), A_WEB_END, 0, false, F16B);
}
void App::dUsb() {
  int w = _c->w(), H = _c->h(), y = header(L("USB диск"), nullptr) + 14, sk; _scroll_max = 0;
  auto say = [&](const char* s, const Font& f, uint16_t c) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += f.height + 1; } y += 8; };
  bool in = _usb_st == 3;
  _c->icon(IC_USB, 12, y + 2, 22, in ? T.ok : T.ac); _c->text(F18, 42, y, in ? L("Свързан") : _usb_st == 4 ? L("Рестартирам") : L("Включи кабела"), in ? T.ok : T.ink); y += 32;
  if (_usb_st == 4) return;
  say(L("Компютърът вижда цялата карта с памет. Накрая я извади оттам (Eject) и устройството ще се рестартира."), F14, T.ink);
  button(12, H - 56, w - 24, 46, L("Край и рестарт"), A_USB_END, 0, false, F17B);
}
void App::dGetMap() {
  int w = _c->w(), H = _c->h(), sk;
  if (_getting || _get_now < 0 || _get_now > 1000) {
    int y = header(L("Сваляне на карта"), nullptr) + 14; _scroll_max = 0; bool bad = _get_now < 0, done = _get_now > 1000;
    auto say = [&](const char* s, const Font& f, uint16_t c) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += f.height + 1; } y += 6; };
    if (!_get_name.empty()) say(_get_name.c_str(), F18, T.ink);
    say(bad ? L(_get_note) : done ? L("Картата е готова") : _get_note[0] ? L(_get_note) : L("Свързвам се"), F16B, bad ? T.er : done ? T.ok : T.ink);
    if (_getting) {
      _anim = true;
      _c->round(12, y, w - 24, 12, 6, T.me); _c->round(12, y, std::max(12, (w - 24) * _get_now / 1000), 12, 6, T.ac); y += 20;
      char b[16]; snprintf(b, sizeof(b), "%d%%", _get_now / 10); _c->text(F16B, 12, y, b, T.ink); y += 26;
      if (H - y > 100) say(L("Може да излезеш оттук. Ако прекъсне, после продължава."), F14, T.mu);
      button(12, H - 56, w - 24, 46, L("Спри"), A_GETMAP, -1, false, F17B);
    } else button(12, H - 56, w - 24, 46, done ? L("Към картата") : L("Опитай пак"), done ? A_GO : A_ROW, done ? (int)S_MAP : (int)D_GETMAP, true, F17B);
    return;
  }
  int top = header(L("Готови карти"), _ready_ok ? nullptr : L("търся")); std::vector<Row> l; char b[48];
  for (int i = 0; i < (int)_ready.size(); i++) {
    auto& m = _ready[i]; snprintf(b, sizeof(b), "%u MB, %d.%02d.%d", (unsigned)(m.size >> 20), (int)(m.date % 100), (int)(m.date / 100 % 100), (int)(m.date / 10000));
    l.push_back({IC_DOWN, set.lang ? m.en.c_str() : m.bg.c_str(), b, A_GETMAP, i, false});
  }
  rows(top, l);
  if (l.empty()) _c->textC(F15, w / 2, top + 34, _ready_ok ? L("Още няма качени карти") : L("Питам GitHub"), T.mu);
}

}  // namespace l2
