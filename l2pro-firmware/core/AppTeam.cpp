// SPDX-License-Identifier: GPL-3.0-only
// The people we go with: "I am back" (somebody learns when I am late), the group on the map, and the same group for the TAK apps.
#include "Menu.h"
#include <algorithm>
#include <math.h>
#include <string.h>
#include <time.h>

namespace l2 {

static constexpr uint32_t BACK_WARN_S = 300, BACK_EVERY_MS = 900000, BACK_AGAIN_MS = 60000, BACK_ALL_MS = 15000, TAK_MS = 15000;
static constexpr int BACK_STEP = 30, BACK_MOST = 24 * 60;
static constexpr uint32_t TEAM_MS[] = {120000, 300000, 600000, 900000}, TEAM_QUIET_MS[] = {600000, 900000, 1800000, 3600000};
static constexpr uint32_t TEAM_OLD_MS = 90000;                // less than the shortest step between two places of one person
static constexpr int TEAM_FAR[] = {200, 300, 500, 1000, 2000};
static constexpr uint8_t WHERE_FORM = 1; static constexpr int WHERE_LEN = 18, MATES = 24;

// ---------------------------------------------------------------- "I am back"

std::string App::backText(bool ok) const {
  if (ok) return L("Прибрах се, всичко е наред.");
  return std::string(L("Няма потвърждение, че се прибрах до ")) + when(set.back_at, false) + ". ";
}
void App::backTick(uint32_t ms) {
  if (!set.back_state) return;
  if (set.back_state == 3) {                     // whoever was worried has to learn that all is well: until it goes out, also after a restart
    if ((int32_t)(ms - _back_next) < 0) return;
    _back_next = ms + BACK_ALL_MS;
    if (_h.txOn() && autoSend(set.back_to, backText(true))) { set.back_state = 0; _h.saveSettings(set); toast(L("Казах, че всичко е наред")); }
    return;
  }
  uint32_t now = _h.now();
  if (set.back_state == 1) {
    if (!now) return;
    if (now + BACK_WARN_S < set.back_at) { _back_told = 0; return; }
    if (now < set.back_at) {
      if (!_back_told || ms - _back_told >= BACK_AGAIN_MS) { bool first = !_back_told; _back_told = stamp(); wake(); _h.beep(2); if (first) { gpsNeed(); if (_tk == TK_IDLE && !working() && !_sos_at && _scr != S_KEYS) go(S_BACKHOME); } _dirty = true; }
      return;
    }
    set.back_state = 2; _back_n = 0; _back_here = true; _back_next = ms; _h.saveSettings(set); gpsNeed(); wake(); _h.beep(2); _dirty = true;
  }
  if ((int32_t)(ms - _back_next) < 0) return;
  if (!_h.txOn()) { _back_next = ms + BACK_ALL_MS; return; }       // else each try leaves a message that did not go
  std::string t = backText(false), w; bool known = whereText(w); int b = _h.battery();
  t += known ? L("Място: ") + w : std::string(L("Още не знам къде съм."));
  if (b >= 0) t += std::string(". ") + L("Батерия ") + std::to_string(b) + "%";
  bool ok = autoSend(set.back_to, t); if (ok) _back_n++;
  _back_next = ms + (ok ? BACK_EVERY_MS : BACK_AGAIN_MS); _dirty = true;
}
void App::backEnd() {
  bool told = set.back_state == 2 && (_back_n || !_back_here);      // before a restart: perhaps
  set.back_state = told ? 3 : 0; _back_next = _ms; _h.saveSettings(set); gpsNeed();
  if (!told) { toast(L("Чудесно, спирам да чакам")); return; }
  backTick(_ms);
  if (set.back_state) toast(L("Ще му кажа, щом радиото може"));
}
void App::dBack() {
  int w = _c->w(), H = _c->h(), top = header(L("„Прибрах се“"), nullptr), y = top + 6, sk; char b[96];
  _scroll_max = 0;
  uint32_t now = _h.now(), at = backOn() ? set.back_at : now + _back_min * 60;
  bool late = backOn() == 2;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  uint32_t l = at + _h.tzOffset(at); snprintf(b, sizeof(b), "%u:%02u", (unsigned)(l / 3600 % 24), (unsigned)(l / 60 % 60));
  int x = _c->text(F30B, 12, y, now ? b : "--:--", late ? T.er : T.ink);
  int left = now ? ((int)(at - now) + (backOn() ? 59 : 0)) / 60 : 0;
  if (late) snprintf(b, sizeof(b), L("закъсняваш с %s"), span(now > at ? now - at : 0).c_str()); else if (left < 60) snprintf(b, sizeof(b), L(backOn() ? "остават %d мин" : "след %d мин"), left); else snprintf(b, sizeof(b), L(backOn() ? "остават %d ч %02d мин" : "след %d ч %02d мин"), left / 60, left % 60);
  if (now && x + 22 + Canvas::textW(F15, b) > w) { y += 40; x = 2; y -= 12; }   // a long one goes below the hour
  if (now) _c->text(F15, x + 10, y + 12, b, late ? T.er : T.mu, w - x - 22);
  y += x == 2 ? 38 : 44;
  int half = (w - 32) / 2, by = H - 58;
  if (!backOn()) {
    button(12, y, half, 38, L("− 30 мин"), A_BACKH, 1, false, F15); button(20 + half, y, half, 38, L("+ 30 мин"), A_BACKH, 2, false, F15); y += 44;
    bool p = pressed(A_BACKH, 3); if (p) _c->fill(0, y, w, 38, T.me);
    _c->icon(IC_USER, 12, y + 8, 22, T.ac); Canvas::Size z(Canvas::both(F16B, L("Кой да научи"), F15, whoIs(set.back_to).c_str(), w - 66)); int e = _c->text(F16B, 42, y + 9, L("Кой да научи"), T.ink); std::string who = whoIs(set.back_to); int room = w - e - 24; _c->text(F15, w - 12 - std::min(room, Canvas::textW(F15, who.c_str())), y + 10, who.c_str(), T.ac, room);
    hit(0, y, w, 38, A_BACKH, 3, L("Кой да научи")); y += 42;
    if (y + 18 * (tall() ? 4 : 1) < by) say(tall() ? L("Ако не потвърдиш до този час, този човек получава къде си, на всеки 15 минути.") : L("Без потвърждение му пращам къде си."), F14, T.mu, 18);
    button(12, by, w - 24, 50, L("Тръгвам"), A_BACKH, 4, true, F17B);
    return;
  }
  if (late) { snprintf(b, sizeof(b), _back_n == 1 ? L("Пратих къде си на %s, веднъж.") : L("Пратих къде си на %s, пъти: %d."), whoIs(set.back_to).c_str(), _back_n); say(b, F15, T.ink, 20); }
  else { snprintf(b, sizeof(b), L("После %s научава къде си."), whoIs(set.back_to).c_str()); say(b, F15, T.ink, 20); }
  if (!_h.canSend(set.back_to)) say(_h.txOn() ? L("Този контакт вече го няма") : L("Предаването е изключено"), F16B, T.er, 21);
  button(12, by - 46, w - 24, 40, L("Дай ми още 30 минути"), A_BACKH, 2, false, F15);
  button(12, by, w - 24, 50, L("Прибрах се"), A_BACKH, 5, true, F17B);
}

// ---------------------------------------------------------------- the group

App::Mate* App::mate(const std::string& name) {
  for (auto& m : _mates) if (m.name == name) return &m;
  if (_mates.size() >= MATES) { size_t o = 0; for (size_t i = 1; i < _mates.size(); i++) if (_ms - _mates[i].at > _ms - _mates[o].at) o = i; _mates.erase(_mates.begin() + o); }
  _mates.push_back(Mate()); _mates.back().name = name;
  return &_mates.back();
}
void App::mateAt(const std::string& name, double lat, double lon, int bat, bool sos, uint32_t utc) {
  if (name.empty() || name == _h.nodeName() || !(fabs(lat) <= 85) || !(fabs(lon) <= 180) || (!lat && !lon)) return;
  Mate* m = mate(name);
  if (utc && m->utc && (int32_t)(utc - m->utc) < 0 && _ms - m->at < TEAM_OLD_MS) return;       // an older one that went round; later it is their clock, which was set back
  if (m->silent) { m->silent = false; if (set.team_on) toast((name + L(" се обади пак")).c_str()); }
  m->lat = lat; m->lon = lon; m->bat = bat; m->sos = sos; m->utc = utc; m->at = stamp(); _dirty = true;
}
// time u32, lat i32, lon i32 (x 1e6), battery u8 (255 = not known), flags u8 (1 = SOS), the name
void App::groupData(uint32_t ms, const ConvKey& ch, const uint8_t* d, int n) {
  _ms = ms;
  if (!set.team_on || !(ch == set.team) || n < WHERE_LEN - 2 || d[0] != WHERE_FORM) return;
  mateAt(std::string((const char*)d + 15, strnlen((const char*)d + 15, std::min(n - 15, 32))), (int32_t)rd32(d + 5) / 1e6, (int32_t)rd32(d + 9) / 1e6, d[13] == 255 ? -1 : d[13], d[14] & 1, rd32(d + 1));
}
// others write it as a message; "name: ... 42.58220, 23.29270"
void App::teamText(const ConvKey& ch, const Msg& m) {
  if (!set.team_on || m.out || !(ch == set.team)) return;
  size_t c = m.text.find(": "); double a, o;
  if (c == std::string::npos || c > 32 || quoteOf(m.text.c_str() + c + 2).rest || !findCoords(m.text.c_str() + c + 2, a, o)) return;
  mateAt(m.text.substr(0, c), a, o, -1, !m.text.compare(c + 2, 3, "SOS"), 0);
}
void App::teamTick(uint32_t ms) {
  if (!set.team_on) { if (set.tak && _tak_on) { _tak_on = false; _h.takStop(); } return; }
  Fix f; bool here = _h.fix(f) && (f.live || f.age_s < 600);
  if ((int32_t)(ms - _team_next) >= 0) {
    _team_next = ms + (here ? TEAM_MS[set.team_every & 3] : 30000);
    if (here && !_h.upRun().onSide()) {
      uint8_t d[WHERE_LEN + 32]; uint32_t t = _h.now(); int32_t a = lround(f.lat * 1e6), o = lround(f.lon * 1e6); int b = _h.battery(); const char* n = _h.nodeName(); size_t l = std::min<size_t>(strlen(n), 32);
      d[0] = WHERE_FORM; for (int i = 0; i < 4; i++) { d[1 + i] = t >> 8 * i; d[5 + i] = (uint32_t)a >> 8 * i; d[9 + i] = (uint32_t)o >> 8 * i; }
      d[13] = b < 0 ? 255 : b; d[14] = set.sos ? 1 : 0; memcpy(d + 15, n, l);
      if (_h.sendWhere(set.team, d, 15 + l)) _team_n++; else _team_next = ms + 30000;
      _dirty = true;
    }
  }
  if (ms - _team_look >= 5000) {
    _team_look = ms;
    int far = TEAM_FAR[set.team_far % 5]; uint32_t quiet = std::max(TEAM_QUIET_MS[set.team_quiet & 3], TEAM_MS[set.team_every & 3] * 2);
    for (auto& m : _mates) {
      char b[128]; b[0] = 0; m.metres = here ? metresBetween(toWorld(f.lat, f.lon), toWorld(m.lat, m.lon)) : -1;
      if (!m.silent && ms - m.at > quiet) { m.silent = true; snprintf(b, sizeof(b), L("%s мълчи от %s"), m.name.c_str(), span((ms - m.at) / 1000).c_str()); }
      else if (!m.silent && here && !m.far && m.metres > far) { m.far = true; snprintf(b, sizeof(b), L("%s е на %s от теб"), m.name.c_str(), metres(m.metres).c_str()); }
      else if (m.far && here && m.metres < far * .8f) m.far = false;
      if (b[0]) { wake(); toast(b); _h.beep(2); _team_note = b; _dirty = true; }
    }
    if (std::none_of(_mates.begin(), _mates.end(), [](const Mate& m) { return m.far || m.silent; })) _team_note.clear();
  }
  if (set.tak && !set.wifi_off && ms - _tak_at >= TAK_MS && _h.now()) {
    _tak_at = ms; _tak_on = true; std::vector<std::string> l;
    if (here) l.push_back(cot(_h.nodeName(), f.lat, f.lon, _h.battery(), set.sos, 0));
    for (auto& m : _mates) l.push_back(cot(m.name, m.lat, m.lon, m.bat, m.sos, (ms - m.at) / 1000));
    if (!l.empty()) _h.takSend(l);
  } else if ((!set.tak || set.wifi_off) && _tak_on) { _tak_on = false; _h.takStop(); }
}
// one event for ATAK, iTAK, WinTAK
std::string App::cot(const std::string& name, double lat, double lon, int bat, bool sos, uint32_t age) {
  uint32_t t = _h.now(), h = 2166136261u; for (char c : name) h = (h ^ (uint8_t)c) * 16777619u;
  auto iso = [](uint32_t u, char* b, size_t n) { time_t q = u; struct tm g; gmtime_r(&q, &g); strftime(b, n, "%Y-%m-%dT%H:%M:%SZ", &g); };
  std::string who; for (char c : name) who += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : (uint8_t)c < 32 ? "" : std::string(1, c);
  char now[24], then[24], stale[24], b[560]; iso(t, now, 24); iso(t - age, then, 24); iso(t - age + 1800, stale, 24);
  snprintf(b, sizeof(b), "<?xml version=\"1.0\" encoding=\"UTF-8\"?><event version=\"2.0\" uid=\"L2PRO-%08X\" type=\"a-f-G-U-C\" how=\"m-g\" time=\"%s\" start=\"%s\" stale=\"%s\"><point lat=\"%.6f\" lon=\"%.6f\" hae=\"9999999.0\" ce=\"30\" le=\"9999999.0\"/><detail>", (unsigned)h, now, then, stale, lat, lon);
  std::string s = b;
  s += "<contact callsign=\"" + who + "\"/><__group name=\"Cyan\" role=\"Team Member\"/>";
  if (bat >= 0) s += "<status battery=\"" + std::to_string(bat) + "\"/>";
  if (sos) s += "<remarks>SOS</remarks>";
  return s + "</detail></event>";
}

std::string App::teamFar(int i) const { return metres(TEAM_FAR[i % 5]); }
void App::dTeam() {
  bool any = !_mates.empty();
  int top = header(L("Група"), set.team_on ? whoIs(set.team).c_str() : nullptr, any ? L("На картата") : nullptr, A_TEAM, 100);
  std::vector<Row> l; std::vector<std::string> v; char b[64];
  if (!set.team_on) {
    l.push_back({IC_HASH, L("Канал на групата"), whoIs(set.team), A_TEAM, 101, false});
    l.push_back({IC_FWD, L("Включи групата"), "", A_TEAM, 102, false});
  }
  for (size_t i = 0; i < _mates.size(); i++) {
    const Mate& m = _mates[i]; std::string dir, d = distance(m.lat, m.lon, &dir);
    const int room = _c->w() - 70; std::string head = m.sos ? "SOS, " : "", tail = since(m.at);
    if (m.bat >= 0 && !tall()) { snprintf(b, sizeof(b), ", %d%%", m.bat); tail += b; }
    std::string s = d.empty() ? head + tail : shortSide(F14, head + d + " " + dir + ", " + tail, room);
    { Canvas::Size z(0); if (!d.empty() && Canvas::textW(F14, s.c_str()) > room) s = head + d + ", " + tail; }      // how far and how long ago matter more than where to
    l.push_back({m.sos ? IC_WARN : IC_USER, m.name.c_str(), s, A_TEAM, (int)i, m.sos || m.far || m.silent});
  }
  if (set.team_on && !any) l.push_back({IC_USER, L("Още няма никого"), "", A_NONE, 0, false});
  l.push_back({-1, optionName(28), optionText(28, set.team_every), A_SET, 28, false});
  l.push_back({-1, tall() ? L("Тревога над") : L("Тревога, ако е по-далеч от"), optionText(29, set.team_far), A_SET, 29, false});
  l.push_back({-1, tall() ? L("Тревога, мълчи") : L("Тревога, ако мълчи"), optionText(30, set.team_quiet), A_SET, 30, false});
  const char* note = ""; int st = set.tak && set.team_on ? _h.takState(note) : 0;
  l.push_back({IC_WIFI, L("Към TAK по Wi-Fi"), !set.tak ? L("не") : st < 0 ? L(note) : st == 1 ? L("свързвам се") : st == 2 ? L("праща") : L("да"), A_SET, 31, st < 0});
  if (set.team_on) l.push_back({IC_CLOSE, L("Спри групата"), "", A_TEAM, 102, true});
  rows(top, l);
}
void App::teamMap() {                         // the nearest with me on one map
  if (_mates.empty()) return;
  const Mate* n = &_mates[0]; for (auto& m : _mates) if (m.metres >= 0 && (n->metres < 0 || m.metres < n->metres)) n = &m;
  Place p; p.cat = C_PERSON; p.prio = 1; p.name = n->name; p.at = toWorld(n->lat, n->lon); mapShow(p, 14);
}
bool App::teamAct(Act a, int arg) {
  if (a == A_BACKH) {
    if (arg == 1 || (arg == 2 && !backOn())) { _back_min += arg == 1 ? -BACK_STEP : BACK_STEP; _back_min = std::max(BACK_STEP, std::min(_back_min, BACK_MOST)); }
    else if (arg == 2) { uint32_t now = _h.now(); set.back_at = std::max(set.back_at, now) + BACK_STEP * 60; set.back_state = 1; _back_told = 0; _h.saveSettings(set); gpsNeed(); }
    else if (arg == 3) { _pick_for = 4; _tk_pick = true; go(S_CHATS); }
    else if (arg == 4) {
      uint32_t now = _h.now();
      if (!now) toast(L("Часът не е сверен")); else if (!set.back_to.kind) toast(L("Първо избери до кого")); else if (!_h.canSend(set.back_to)) toast(_h.txOn() ? L("Този контакт вече го няма") : L("Предаването е изключено"));
      else { set.back_at = now + _back_min * 60; set.back_state = 1; _back_told = 0; _back_n = 0; _back_here = true; _h.saveSettings(set); toast(L("Лек път")); }
    } else if (arg == 5) backEnd();
    return true;
  }
  if (a != A_TEAM) return false;
  if (arg == 100) teamMap();
  else if (arg == 101) { _pick_for = 5; _tk_pick = true; go(S_CHATS); }
  else if (arg == 102) {
    if (set.team_on) set.team_on = 0;
    else if (!set.team.kind || !_h.canSend(set.team)) { toast(L("Първо избери канал")); return true; }
    else { set.team_on = 1; _team_next = _ms; _team_n = 0; _mates.clear(); }
    _team_note.clear(); _h.saveSettings(set); gpsNeed();
  } else if (arg < (int)_mates.size()) { const Mate& m = _mates[arg]; Place p; p.cat = C_PERSON; p.prio = 1; p.name = m.name; p.at = toWorld(m.lat, m.lon); mapShow(p, 15); }
  return true;
}

}  // namespace l2
