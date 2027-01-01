// SPDX-License-Identifier: GPL-3.0-only
// Where the mesh can be reached: the coverage written while one walks or drives, and choosing a place for a repeater
// (the ground between two antennas, up to four places side by side).
#include "Menu.h"
#include <algorithm>
#include <math.h>
#include <string.h>
#include <time.h>

namespace l2 {

static constexpr float COV_STEP_M = 100, COV_CELL_M = 25; static constexpr uint32_t COV_GAP_MS = 15000, ASK_MS = 6200;
static constexpr size_t COV_MOST = 3000;
static constexpr uint8_t ANT[] = {1, 2, 3, 5, 8, 10, 12, 15, 20, 25, 30, 40, 50}; static constexpr int ANTS = sizeof(ANT);
static constexpr const char* SITES_FILE = "/l2sites"; static constexpr uint32_t SITES_FORM = 0x4C325331;
static constexpr int SITES = 4;

// ---------------------------------------------------------------- coverage

void App::covStart(bool on) {
  if (on) {
    if (!_h.txOn()) { toast(L("Предаването е изключено")); return; }
    if (!_h.cardSeen()) { toast(L("Сложи microSD карта")); return; }
    _cov_on = true; _cov_any = false; _cov_ask = 0; _cov_rx = -128; _cov_bad = false; toast(L("Записвам, тръгвай"));
  } else { _cov_on = false; covFlush(); toast(L("Покритието е записано")); }
  gpsNeed(); _dirty = true;
}
void App::covFlush() { if (!_cov_text.empty()) { if (_h.covAppend(_cov_text)) _cov_text.clear(); else { _cov_bad = true; if (_cov_text.size() > 16000) _cov_text.clear(); } } }
void App::covLine(const Fix& f, int status, const char* who, int rssi, int snr4) {
  char b[200]; std::string n; for (const char* p = who; *p; p++) n += *p == '"' || *p == ',' || (uint8_t)*p < 32 ? ' ' : *p;
  if (!n.empty() && strchr("=+-@", n[0])) n.insert(0, "'");                  // a table program would take it for a formula
  snprintf(b, sizeof(b), "%.6f,%.6f,%d,%u,%s,", f.lat, f.lon, status, (unsigned)_h.now(), n.c_str()); _cov_text += b;
  if (rssi > -128) { snprintf(b, sizeof(b), "%d", rssi); _cov_text += b; }
  _cov_text += ","; if (snr4 > -128) { snprintf(b, sizeof(b), "%.1f", snr4 / 4.); _cov_text += b; }
  _cov_text += "\n";
}
// quality: 0 nobody answered, 1 weak, 2 good, 3 very good; the weaker way decides
static int quality(int snr4) { int d = snr4 / 4; return d >= 5 ? 3 : d >= -5 ? 2 : 1; }
void App::covTick(uint32_t ms) {
  if (!_cov_on) return;
  Fix f; bool live = _h.fix(f) && f.live;
  if (_cov_ask && ms - _cov_ask >= ASK_MS) {
    _cov_ask = 0; Near n[8]; int c = _h.nearby(n, 8), best = -128, at = -1;
    for (int i = 0; i < c; i++) { int v = std::min(n[i].snr_in4, n[i].snr_out4); if (at < 0 || v > best) { best = v; at = i; } }
    if (c) for (int i = 0; i < c; i++) covLine(_cov_fix, 6, n[i].name, -128, std::min(n[i].snr_in4, n[i].snr_out4)); else covLine(_cov_fix, 0, "", -128, -128);
    if (_cov.size() >= COV_MOST) _cov.erase(_cov.begin(), _cov.begin() + COV_MOST / 10);
    _cov.push_back({toWorld(_cov_fix.lat, _cov_fix.lon), (uint8_t)(at < 0 ? 0 : quality(best))}); _cov_n++; _cov_yes += at >= 0;
    _dirty = true;
  }
  if (ms - _cov_flush >= 60000 || _cov_text.size() > 4000) { _cov_flush = ms; covFlush(); }
  if (!live) return;
  Pt p = toWorld(f.lat, f.lon);
  if (_cov_rx > -128 && _h.now() && (!_cov_heard || metresBetween(_cov_rx_at, p) >= COV_CELL_M)) { covLine(f, 5, "", _cov_rx, _cov_rx_snr); _cov_rx_at = p; _cov_heard = true; _cov_rx = -128; }
  if (_cov_ask || !_h.now() || (_cov_any && (metresBetween(_cov_at, p) < COV_STEP_M || ms - _cov_last < COV_GAP_MS)) || _h.upRun().onSide() || _tk != TK_IDLE || _site_ask || (_search_at && ms - _search_at < ASK_MS)) return;      // the answers of one question at a time
  if (!_h.findNearby()) return;
  _cov_ask = _cov_last = stamp(); _cov_at = p; _cov_fix = f; _cov_any = true;
}
// somebody else asks now: the answers would be for another place
void App::covAgain() { if (_cov_ask) { _cov_ask = 0; _cov_any = false; } }
void App::covPacket(const Packet& p) { if (_cov_on && !p.tx && p.rssi > _cov_rx) { _cov_rx = p.rssi; _cov_rx_snr = p.snr4; } }
static uint16_t covColor(int q) { static const uint32_t C[] = {0xD0342C, 0xE58A1F, 0x7FB52B, 0x1E9E4A}; uint32_t v = C[q & 3]; return (v >> 19 & 31) << 11 | (v >> 10 & 63) << 5 | (v >> 3 & 31); }
void App::covDraw(int w, int h) {                // under the people on the map
  int s = MapView::shift(_mz); float u = 1.f / (1 << s); int r = _mz >= 14 ? 5 : _mz >= 12 ? 4 : 3;
  for (auto& c : _cov) { int x = (int)((c.p.x - _mc.x) * u) + w / 2, y = (int)((c.p.y - _mc.y) * u) + h / 2; if (x < -r || y < -r || x > w + r || y > h + r) continue; _c->round(x - r - 1, y - r - 1, 2 * r + 2, 2 * r + 2, r + 1, T.bg); _c->round(x - r, y - r, 2 * r, 2 * r, r, covColor(c.q)); }
}
void App::dCover() {
  int w = _c->w(), top = header(L("Покритие"), nullptr, _cov.empty() ? nullptr : L("На картата"), A_COVER, 2), y = top + 8, H = _c->h(), sk; char b[96]; _scroll_max = 0;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  if (!_cov_n && !_cov_on) say(L("Докато вървиш или караш, на всеки 100 метра питам кои рипитъри ме чуват и записвам отговора. Картата се оцветява, а файлът остава на microSD, в папка coverage."), F15, T.ink, 20);
  else {
    snprintf(b, sizeof(b), "%d%%", _cov_n ? _cov_yes * 100 / _cov_n : 0); int e = _c->text(F30B, 12, y, b, T.ink); snprintf(b, sizeof(b), L("от %d места"), _cov_n); _c->text(F15, e + 8, y + 13, b, T.mu, w - e - 20); y += 42;
    static const char* const Q[] = {"не ме чуват", "слабо", "добре", "много добре"}; int cnt[4] = {0}; for (auto& c : _cov) cnt[c.q & 3]++;
    int most = std::max(1, *std::max_element(cnt, cnt + 4)), lx = 122;
    for (int q = 3; q >= 0; q--) { _c->text(F14, 12, y, L(Q[q]), T.ink, lx - 16); int bw = (w - lx - 50) * cnt[q] / most; _c->round(lx, y + 3, std::max(bw, cnt[q] ? 4 : 1), 12, 3, covColor(q)); snprintf(b, sizeof(b), "%d", cnt[q]); _c->text(F14B, lx + bw + 8, y, b, T.ink); y += 21; }
    if (_cov_bad) say(L("Картата microSD не приема записа"), F14B, T.er, 18); else if (_cov_on && _h.gps() != 2) say(L("Чакам GPS място"), F14, T.mu, 18);
  }
  if (_cov_on) _anim = true;
  button(12, H - 54, w - 24, 46, _cov_on ? L("Спри записа") : _cov_n ? L("Продължи") : L("Започни"), A_COVER, 0, true, F17B);
  if (_cov_n && !_cov_on && tall()) button(12, H - 104, w - 24, 42, L("Започни отначало"), A_COVER, 1, false, F15);
}

// ---------------------------------------------------------------- a place for a repeater

void App::sitesLoad() {
  if (_sites_read) return;
  _sites_read = true;
  struct { uint32_t form; SiteRec r[SITES + 1]; } d;
  if (_h.loadFile(SITES_FILE, &d, sizeof(d)) != (int)sizeof(d) || d.form != SITES_FORM) return;
  for (auto& r : d.r) { r.name[sizeof(r.name) - 1] = 0; if (r.ant >= ANTS) r.ant = 3; if (!(fabs(r.lat) <= 85) || !(fabs(r.lon) <= 180)) r.name[0] = 0; }
  _goal_site = d.r[SITES]; for (int i = 0; i < SITES; i++) if (d.r[i].name[0]) _sites.push_back(d.r[i]);
}
void App::sitesSave() {
  struct { uint32_t form; SiteRec r[SITES + 1]; } d; memset((void*)&d, 0, sizeof(d)); d.form = SITES_FORM;
  for (size_t i = 0; i < _sites.size() && i < SITES; i++) d.r[i] = _sites[i];
  d.r[SITES] = _goal_site; _h.saveFile(SITES_FILE, &d, sizeof(d));
}
bool App::siteLook(const SiteRec& a, Profile& p) {
  if (!_goal_site.name[0]) return false;
  float mhz = _h.radio().freq; return profile([](void* h, double lat, double lon) { return ((Host*)h)->height(lat, lon); }, &_h, a.lat, a.lon, ANT[a.ant], _goal_site.lat, _goal_site.lon, ANT[_goal_site.ant], mhz > 100 ? mhz : 869, p);
}
std::string App::siteSays(const SiteRec& a, bool brief) {
  std::string s; char b[80];
  if (a.known & 1) { s = L(a.sight == SG_FREE ? "чисто" : a.sight == SG_EDGE ? "на ръба" : "закрито"); if (a.sight == SG_BLOCKED && !brief) s += " " + metres(-a.over); }
  if (a.known & 2) { if (!s.empty()) s += ", "; if (a.heard) { int d = (int)lroundf(a.snr4 / 4.f); if (brief && tall() && a.known & 1) snprintf(b, sizeof(b), L("чуват ме %d"), a.heard); else snprintf(b, sizeof(b), L("чуват ме %d, до %s%d dB"), a.heard, plus(d), d); s += b; } else s += L("никой не ме чува"); }
  return s.empty() ? L("виж") : s;
}
void App::siteSeen(SiteRec& s, const Profile& p) { s.known |= 1; s.sight = sight(p); s.over = (int16_t)std::max(-9999.f, std::min(p.over, 9999.f)); }
void App::sitesJudge() {                       // after the other end or an antenna changed
  for (auto& s : _sites) { Profile p; s.known &= ~1; if (siteLook(s, p)) siteSeen(s, p); }
}
void App::dMount() {
  sitesLoad();
  int top = header(L("Място за монтаж"), nullptr); std::vector<Row> l;
  l.push_back({IC_TOWER, L("Връзка до"), _goal_site.name[0] ? _goal_site.name : L("избери"), A_MOUNT, 100, false});
  int best = -1, score = -9999;
  for (int i = 0; i < (int)_sites.size(); i++) { const SiteRec& s = _sites[i]; if (!s.known) continue; int v = (s.known & 1 ? (s.sight == SG_FREE ? 60 : s.sight == SG_EDGE ? 30 : -std::min<int>(-s.over / 5, 30)) : 0) + (s.known & 2 ? (s.heard ? s.heard * 10 + s.snr4 / 4 : -40) : 0); if (v > score) { score = v; best = i; } }
  for (int i = 0; i < (int)_sites.size(); i++) l.push_back({_sites.size() > 1 && i == best ? IC_STAR : IC_PEAK, _sites[i].name, siteSays(_sites[i], true), A_MOUNT, i, (_sites[i].known & 1) && _sites[i].sight == SG_BLOCKED});
  if (_sites.size() < SITES) l.push_back({IC_PLUS, L("Добави място"), "", A_MOUNT, 101, false});
  if (_sites.size() > 1) l.push_back({IC_BKSP, L("Изтрий местата"), "", A_MOUNT, 102, true});
  rows(top, l);
  if (_sites.empty()) { int y = top + 98, sk; for (const char* s = L("Избери другия край и до четири места. За всяко виждаш терена до него, а като застанеш там, и кои рипитъри ме чуват. Най-доброто получава звезда."); *s;) { int k = wrapLine(F15, s, _c->w() - 24, &sk); _c->text(F15, 12, y, std::string(s, k).c_str(), T.mu); s += k + sk; y += 20; } }
}
// where the ends of the line may be: here, places of ours, people and repeaters that say where they are
void App::dPickSite() {
  int top = header(L(_site_goal ? "Връзка до" : "Добави място"), nullptr); std::vector<Row> l;
  l.push_back({IC_GPS, L("Тук, където съм"), "", A_PICKSITE, 0, false});
  for (size_t i = 0; i < _saved.size(); i++) l.push_back({IC_FLAG, _saved[i].name, "", A_PICKSITE, (int)(1000 + i), false});
  for (int pass = 0; pass < 2; pass++) for (size_t i = 0; i < _ppl.size(); i++) if (_ppl[i].has_pos && (_ppl[i].type == 2) == !pass) l.push_back({pass ? IC_USER : IC_TOWER, _ppl[i].name, distance(_ppl[i].lat, _ppl[i].lon, nullptr), A_PICKSITE, (int)(2000 + i), false, true});
  rows(top, l);
}
void App::siteTake(int arg) {
  SiteRec s; double a = 0, o = 0; std::string n;
  if (arg == 0) { Fix f; if (!_h.fix(f) || (!f.live && f.age_s > 300)) { toast(L("Няма GPS място")); return; } a = f.lat; o = f.lon; n = std::string(L("Място ")) + std::to_string(_sites.size() + 1); s.ant = 3; }
  else if (arg >= 2000 && arg - 2000 < (int)_ppl.size()) { const Person& p = _ppl[arg - 2000]; a = p.lat; o = p.lon; n = p.name; s.ant = p.type == 2 ? 5 : 1; }
  else if (arg >= 1000 && arg - 1000 < (int)_saved.size()) { const Saved& q = _saved[arg - 1000]; toLatLon({q.x, q.y}, a, o); n = q.name; s.ant = 3; }
  else return;
  clipText(n, sizeof(s.name) - 1); snprintf(s.name, sizeof(s.name), "%s", n.c_str());
  s.lat = a; s.lon = o;
  if (_site_goal) _goal_site = s; else if (_sites.size() < SITES) _sites.push_back(s);
  sitesJudge(); sitesSave();
  if (_site_goal || !_goal_site.name[0]) go(S_MOUNT); else { _site = _sites.size() - 1; _prof_ok = false; go(S_PROFILE); }
}
bool App::siteHere() { return _site < (int)_sites.size() && fixNow() && _fix.live && metresBetween(_me, toWorld(_sites[_site].lat, _sites[_site].lon)) < 150; }
void App::siteTick(uint32_t ms) {                // the answers at the place itself
  if (_scr == S_PROFILE && ms - _site_look >= 2000) { _site_look = ms; if (siteHere() != _site_here) _dirty = true; }
  if (!_site_ask || ms - _site_ask < ASK_MS) return;
  _site_ask = 0; if (_site >= (int)_sites.size()) return;
  Near n[8]; int c = _h.nearby(n, 8); SiteRec& s = _sites[_site]; s.known |= 2; s.heard = c; s.snr4 = -128;
  for (int i = 0; i < c; i++) s.snr4 = std::max<int8_t>(s.snr4, std::min(n[i].snr_in4, n[i].snr_out4));
  sitesSave(); _dirty = true; beep(c ? 1 : 2);
}
void App::dProfile() {
  int w = _c->w(), H = _c->h(), sk; char b[96]; _scroll_max = 0;
  if (_site >= (int)_sites.size()) { header("", nullptr); return; }
  SiteRec& s = _sites[_site]; _site_here = siteHere(); bool here = _site_here;
  int top = header(s.name, _goal_site.name, _site_ask ? L("питам") : here ? L("Измери") : L("Изтрий"), A_MOUNT, _site_ask ? 107 : here ? 105 : 106);
  if (_site_ask) _anim = true;
  if (!_prof_ok) { _prof_got = siteLook(s, _prof); _prof_ok = true; if (_prof_got) siteSeen(s, _prof); }
  int by = H - 46, vh = tall() ? 96 : 44, gx = 40, gw = w - gx - 10, gy = top + 8, gh = by - vh - gy - 20, y = gy + gh + 20;
  auto say = [&](const char* t, const Font& f, uint16_t c, int step) { while (*t && y + step <= by) { int n = wrapLine(f, t, w - 24, &sk); _c->text(f, 12, y, std::string(t, n).c_str(), c); t += n + sk; y += step; } };
  if (!_prof_got) { y = gy + 6; say(L("Нямам височините на терена тук. Свали „Височини“ от готовите карти, или ги сложи в папка maps."), F16B, T.ink, 21); if (s.known & 2) { y += 6; say(siteSays(s, true).c_str(), F15, T.ac, 20); } }
  else {
    const Profile& p = _prof; float low = 1e9f, high = -1e9f, mhz = _h.radio().freq > 100 ? _h.radio().freq : 869;
    for (int i = 0; i <= Profile::N; i++) { low = std::min(low, p.h[i]); high = std::max(high, p.h[i]); }
    high = std::max(high, std::max(p.line0, p.line1)); float all = std::max(high - low, 40.f); low -= all * .08f; all *= 1.14f;
    auto Y = [&](float h) { return gy + gh - (int)((h - low) / all * gh + .5f); };
    Sight sg = sight(p); uint16_t ok = sg == SG_FREE ? T.ok : sg == SG_EDGE ? T.ac : T.er, ground = mix(T.bg, T.ink, .30f), zc = mix(T.bg, ok, .22f);
    for (int k = 0; k <= 2; k++) { float h = low + all * (.08f + .42f * k); snprintf(b, sizeof(b), "%d", (int)lroundf(h / 10) * 10); _c->textR(F13, gx - 4, Y(h) - 8, b, T.mu); _c->fill(gx, Y(h), gw, 1, T.ln); }
    for (int x = 0; x < gw; x++) {
      float at = (float)x * Profile::N / (gw - 1); int i = std::min((int)at, Profile::N - 1); float f = at - i, h = p.h[i] * (1 - f) + p.h[i + 1] * f, line = p.line0 + (p.line1 - p.line0) * at / Profile::N, z = zone(p, i, mhz) * (1 - f) + zone(p, i + 1, mhz) * f;
      int a = std::max(gy, Y(line + z)), e = std::min(gy + gh, Y(line - z)); if (e > a) _c->fill(gx + x, a, 1, e - a, zc);
      int g = std::max(gy, Y(h)); _c->fill(gx + x, g, 1, gy + gh - g, ground); _c->fill(gx + x, g, 1, 2, T.ink);
      if (h > line) _c->fill(gx + x, g, 1, std::min(Y(line), gy + gh) - g, T.er);
      _c->fill(gx + x, Y(line), 1, 2, ok);
    }
    _c->fill(gx, Y(p.line0), 2, Y(p.h[0]) - Y(p.line0) + 1, T.ink); _c->fill(gx + gw - 2, Y(p.line1), 2, Y(p.h[Profile::N]) - Y(p.line1) + 1, T.ink);
    std::string d = metres(p.metres); const int nw = (gw - Canvas::textW(F13, d.c_str())) / 2 - 6;   // the names take what the distance leaves
    _c->text(F13, gx, gy + gh + 2, s.name, T.mu, nw); _c->textC(F13, gx + gw / 2, gy + gh + 2, d.c_str(), T.ink);
    int tw = std::min(nw, Canvas::textW(F13, _goal_site.name)); _c->text(F13, gx + gw - tw, gy + gh + 2, _goal_site.name, T.mu, nw);
    if (sg == SG_FREE) snprintf(b, sizeof(b), "%s", L("Чисто: нищо не пречи на връзката")); else if (sg == SG_EDGE) snprintf(b, sizeof(b), L("На ръба: теренът на %s е близо до линията"), metres(p.worst_at).c_str());
    else snprintf(b, sizeof(b), L("Закрито: на %s, с %s над линията"), metres(p.worst_at).c_str(), metres(-p.over).c_str());
    say(b, F14B, sg == SG_FREE ? T.ok : sg == SG_EDGE ? T.ink : T.er, 18);
    if (s.known & 2) { SiteRec q = s; q.known = 2; say(siteSays(q, true).c_str(), F14, T.ink, 18); }
    else if (sg != SG_FREE) { snprintf(b, sizeof(b), L("Загуба от терена: около %d dB"), (int)lroundf(p.loss)); say(b, F14, T.mu, 18); }
  }
  for (int k = 0; k < 2; k++) {                  // [-] 5 m [+] for each end
    int x = 8 + k * (w / 2), hw = w / 2 - 12; const SiteRec& q = k ? _goal_site : s; snprintf(b, sizeof(b), L(tall() ? "%d м" : k ? "там %d м" : "тук %d м"), ANT[q.ant]);
    const int bw = tall() ? 34 : 36; for (int j = 0; j < 2; j++) { const int bx = j ? x + hw - bw : x; stepButton(bx, by, bw, 40, j, A_MOUNT, 110 + k * 2 + j); hit(bx - 3, by - 2, bw + 6, 46, A_MOUNT, 110 + k * 2 + j, j ? "+" : "-"); } _c->textC(tall() ? F14 : F15, x + hw / 2, by + 11, b, T.ink, hw - 2 * bw - 4); if (tall()) _c->textC(F13, x + hw / 2, by - 18, L(k ? "антена там" : "антена тук"), T.mu);
  }
}
bool App::surveyAct(Act a, int arg) {
  if (a == A_COVER) {
    if (arg == 0) covStart(!_cov_on);
    else if (arg == 1) { _cov.clear(); _cov_n = _cov_yes = 0; }
    else if (!_cov.empty()) { Place p; p.cat = C_POINT; p.name = L("Покритие"); p.at = _cov.back().p; mapShow(p, 13); _mm = MM_LOOK; }
    return true;
  }
  if (a == A_PICKSITE) { siteTake(arg); return true; }
  if (a != A_MOUNT) return false;
  if (arg == 100 || arg == 101) { _site_goal = arg == 100; if (!_saved_read) savedLoad(); go(S_PICKSITE); }
  else if (arg == 102) { _sites.clear(); sitesSave(); }
  else if (arg == 105) { covAgain(); if (_h.findNearby()) _site_ask = stamp(); else toast(L("Не може да се изпрати")); }
  else if (arg == 106) { if (_site < (int)_sites.size()) _sites.erase(_sites.begin() + _site); sitesSave(); go(S_MOUNT); }
  else if (arg >= 110 && arg <= 113) {
    if (_site >= (int)_sites.size()) return true;
    uint8_t& n = arg >= 112 ? _goal_site.ant : _sites[_site].ant; n = std::max(0, std::min(n + (arg & 1 ? 1 : -1), ANTS - 1)); _prof_ok = false; sitesJudge(); sitesSave();
  } else if (arg < (int)_sites.size()) { if (!_goal_site.name[0]) { toast(L("Първо избери връзка до кого")); return true; } _site = arg; _prof_ok = false; fixNow(); go(S_PROFILE); }
  return true;
}

}  // namespace l2
