// SPDX-License-Identifier: GPL-3.0-only
// The map: looking around, finding places, the way to them, following it, and recording where we went.
#include "App.h"
#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

static constexpr uint32_t FIX_MS = 1000;
static constexpr int TRACK_STEP = 10, MAX_SAVED = 60;            // metres between recorded points
static constexpr size_t MAX_TRACK = 20000, MAX_GONE = 6000;
static constexpr int OFF_WAY[] = {45, 60, 90, 0}, WARN_AT[] = {35, 80, 200, 0};      // metres, by the way of moving

static uint16_t wayColor(bool dark) { return rgb(dark ? 0x5FA4FF : 0x1B6FE0); }
static uint16_t goneColor(bool dark) { return rgb(dark ? 0xA9AFB4 : 0x7A8086); }
static uint16_t edgeColor(bool dark) { return rgb(dark ? 0x0A1020 : 0xFFFFFF); }
static uint16_t trackColor(bool dark) { return rgb(dark ? 0xE27BD8 : 0xB0219F); }

std::string App::metres(float m) const {
  char b[24];
  if (m < 1000) snprintf(b, sizeof(b), L("%d м"), (int)(m < 100 ? m + .5f : ((int)(m / 10 + .5f)) * 10));
  else if (m < 100000) { int t = (int)(m / 100 + .5f); snprintf(b, sizeof(b), L("%d,%d км"), t / 10, t % 10); }
  else snprintf(b, sizeof(b), L("%d км"), (int)(m / 1000 + .5f));
  return b;
}
static const char* const SIDES[] = {"север", "североизток", "изток", "югоизток", "юг", "югозапад", "запад", "северозапад"};
std::string App::toThere(Pt p) const {              // "2,3 км, север"
  if (!_me_ok) return "";
  float d = metresBetween(_me, p);
  return d < 15 ? std::string(L("тук")) : metres(d) + ", " + L(SIDES[((bearing(_me, p) + 22) / 45) % 8]);
}
// "2,3 км, СИ" where the whole word does not fit: a side cut in the middle can be read as another one
std::string App::shortSide(const Font& f, std::string s, int w) const {
  static const char* const ABBR[][2] = {{"С", "N"}, {"СИ", "NE"}, {"И", "E"}, {"ЮИ", "SE"}, {"Ю", "S"}, {"ЮЗ", "SW"}, {"З", "W"}, {"СЗ", "NW"}};
  Canvas::Size z(0); if (Canvas::textW(f, s.c_str()) <= w) return s;
  for (int i : {1, 3, 5, 7, 0, 2, 4, 6}) { const std::string n = L(SIDES[i]); auto edge = [](uint8_t c) { return c < 0x80 && !isalnum(c); };     // only a whole word: a street may be "северна"
    for (size_t a = s.find(n); a != std::string::npos; a = s.find(n, a + 1)) if ((!a || edge(s[a - 1])) && (a + n.size() == s.size() || edge(s[a + n.size()]))) return s.replace(a, n.size(), ABBR[i][set.lang ? 1 : 0]); }
  return s;
}
static std::string coords(Pt p) { double a, o; char b[40]; toLatLon(p, a, o); snprintf(b, sizeof(b), "%.5f, %.5f", a, o); return b; }

bool findCoords(const char* s, double& lat, double& lon) {       // "42.69770, 23.32190" anywhere in a text
  for (const char* p = s; *p; p++) {
    if (!(*p >= '0' && *p <= '9') || (p > s && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.'))) continue;
    char *e, *f;
    double a = strtod(p, &e);
    const char* dot = (const char*)memchr(p, '.', e - p);
    if (!dot || e - dot < 4) continue;              // fewer digits are a time or a price
    while (*e == ' ') e++;
    if (*e == ',' || *e == ';') e++;
    while (*e == ' ') e++;
    if (!((*e >= '0' && *e <= '9') || *e == '-')) continue;
    double o = strtod(e, &f);
    dot = (const char*)memchr(e, '.', f - e);
    if (!dot || f - dot < 4 || a > 85 || o > 180 || o < -180) continue;
    if (p > s && p[-1] == '-') a = -a;
    lat = a; lon = o;
    return true;
  }
  return false;
}

// ---------------------------------------------------------------- opening, moving

void App::mapOpen() {                               // called when the screen is entered
  savedLoad();
  if (!_view.ready() && !_view.begin()) { toast(L("Няма памет за картата")); return; }   // after our places: keeping one more must not lose the others
  fixNow();
  if (!_map_set) { _mc = _me_ok ? _me : toWorld(42.73, 25.3); _mz = _me_ok ? 14 : 7; _follow = _me_ok; _map_set = true; }
  loadPeople();
}
void App::savedLoad() {
  if (!_saved_read) { _saved_read = true; _saved.resize(MAX_SAVED); int n = _h.loadPlaces(_saved.data(), MAX_SAVED * sizeof(Saved)); _saved.resize(n > 0 ? n / sizeof(Saved) : 0); for (auto& s : _saved) s.name[sizeof(s.name) - 1] = 0; }
}
void App::mapShow(const Place& p, int zoom) {
  if (!_view.ready()) _view.begin();
  _sel = p; _mm = MM_PLACE; _mc = p.at; if (_mz < zoom || !_map_set) _mz = zoom; _map_set = true; _follow = false; _full = true; go(S_MAP);
}
bool App::mapUi() const {
  static const uint32_t HIDE[] = {5000, 10000, 30000, 0, 3000};
  return _full && !_map_lock && (_mm == MM_PLACE || _mm == MM_WAY || (_down && !_ui_tap) || set.map_hide == 3 || _ms - _ui_at < HIDE[set.map_hide % 5]);
}
void App::zoom(int d) {
  int z = _mz + d;
  if (z < MapView::MIN_ZOOM || z > MapView::MAX_ZOOM) return;
  _mz = z; _dirty = true;
}
void App::panTo(int x, int y) {
  int s = MapView::shift(_mz);
  _mc.x = _pan0.x - (x - _x0) * (1 << s); _mc.y = _pan0.y - (y - _y0) * (1 << s);
  if (abs(x - _x0) > 6 || abs(y - _y0) > 6) _panned = true;
  if (_panned) { _follow = false; _dirty = true; } else _mc = _pan0;
}
void App::mapTap(int x, int y) {
  if (_mm == MM_NAV || _mm == MM_WAY) return;
  int s = MapView::shift(_mz);
  Pt p{_mc.x + (x - _map_w / 2) * (1 << s), _mc.y + (y - _map_h / 2) * (1 << s)};
  Place best; bool got = false; int bd = 22 * 22;
  auto close = [&](Pt q) { int dx = (q.x - p.x) >> s, dy = (q.y - p.y) >> s; int d = abs(dx) > 40 || abs(dy) > 40 ? 9999 : dx * dx + dy * dy; if (d >= bd) return false; bd = d; got = true; best = Place(); best.at = q; return true; };
  if (!left(DT_SAVED)) for (auto& q : _saved) if (close({q.x, q.y})) { best.cat = C_SAVED; best.name = q.name; }
  for (auto& q : _ppl) if (q.has_pos && !left(q.type == 2 ? DT_REPEATERS : DT_PEOPLE) && (q.type != 2 || _mz >= 11) && close(toWorld(q.lat, q.lon))) { best.cat = C_PERSON; best.name = q.name; best.prio = q.type; }
  if (!got && !_view.pick(p, _mz, best)) { if (_mm == MM_PLACE) { _mm = MM_LOOK; return; } best = Place(); best.cat = C_POINT; best.at = p; }
  _sel = best; _mm = MM_PLACE;
}

// ---------------------------------------------------------------- where we are

bool App::fixNow() {
  Fix f;
  if (!_h.fix(f)) return false;
  Pt p = toWorld(f.lat, f.lon);
  _fix = f;
  if (!_me_ok) { _me_ok = true; _me = _head_at = p; }
  _me = p;
  float d = metresBetween(_head_at, p);
  if (f.live && d > 8) { if (d < 1000) { _head = bearing(_head_at, p); _head_ms = stamp(); } _head_at = p; }      // further: the last place is an old one
  if (_ms - _head_ms > 30000) _head = -1;           // standing still: no direction, there is no compass
  if (_follow) { _mc = p; }
  return true;
}

void App::mapTick(uint32_t ms) {
  bool here = _scr == S_MAP && _on, ui = mapUi();
  if (here && ui != _ui_was) _dirty = true;        // its time is up
  _ui_was = ui;
  if (here || _nav || _rec) if (ms - _fix_ms >= FIX_MS) {
    _fix_ms = ms;
    Pt was = _me;
    if (fixNow()) {
      if (was.x != _me.x || was.y != _me.y) _dirty |= here;
      if (_fix.live) { if (_rec) trackPoint(); if (_nav) navStep(); }
    }
  }
  garminTick();
  if (_router.state() == Router::WORKING) {
    if (_router.step(60) != Router::WORKING) wayReady();
    if (here) _anim = true;
  }
  MapFile* f = _h.map(); GarminMap* g = _h.garmin();
  if (!(_router.garmin() ? (void*)g : (void*)f) && _router.state() == Router::WORKING) { _router.cancel(); _off_at = stamp(); toast(L(noMapWhy())); }   // the card was taken out
  if (!f && !g) _view.redraw();                          // nothing to draw it from
  if (!here || !_view.ready() || !(f || g)) return;
  bool dk = dark();
  _view.look(_mc, _mz, dk, _map_tall, mapOff() & ((1u << DT_PEOPLE) - 1), _full ? 3 : 2);
  if (_view.step(f, g) && !_view.busy()) {
    _dirty = true;
    if (!_view.failed()) _holes = 0; else if (_holes < 3) { _holes++; _holes_at = (ms + 700 * _holes) | 1; }       // the card did not answer for a moment
  }
  if (_holes_at && (int32_t)(ms - _holes_at) >= 0) { _holes_at = 0; _view.again(); }
  if (_view.busy()) _anim = true;
  if (_router.state() == Router::WORKING || (_nav && (_tail ? _tail_of : _mode) != M_FOOT)) _input = ms;      // on foot the screen goes off as always and lights before each turn
}

// ---------------------------------------------------------------- the way

void App::wayAsk(Mode m) {
  if (_nav) navEnd();                               // somewhere else now
  _mode = m; _mm = MM_WAY; _way_ok = false; _router.cancel();
  if (!_me_ok) { toast(L("Още не знам къде си")); _mm = MM_PLACE; return; }
  _way.clear();
  if (m == M_STRAIGHT || !(_h.map() || _h.garmin())) {
    _mode = M_STRAIGHT; _way.metres = (uint32_t)metresBetween(_me, _sel.at); _way.pts = {{_me, 0}, {_sel.at, _way.metres}}; _way.turns = {{_way.metres, T_END, ""}}; _way.seconds = 0; _way_ok = true;
    wayFit();
    return;
  }
  wayStart(false);
}
// from here to the goal: by the trails of the other map when it has both ends, else by ours. ours: the other one found none
void App::wayStart(bool ours) {
  MapFile* f = _h.map(); GarminMap* g = _h.garmin(); Pt a = _me, b = goal().at;
  bool by_f = f && f->inside(a) && f->inside(b), by_g = !ours && g && g->routable() && g->inside(a) && g->inside(b);
  if (by_f && _mode == M_CAR && metresBetween(a, b) > 100000) by_g = false;       // ours keeps the big roads apart and finds a long way many times sooner
  _router.cache_bytes = _h.spareMemory(); _router.heights = f;
  if (by_g) _router.start(g, a, b, _mode);
  else if (f) _router.start(f, a, b, _mode);
  else { _router.cancel(); toast(L("Целта е извън картата")); if (_nav) _off_at = stamp(); }
}
void App::wayFit() {                                // the whole way on the screen
  if (_way.pts.empty()) return;
  Pt a = _way.pts[0].p, b = a;
  for (auto& q : _way.pts) { a.x = std::min(a.x, q.p.x); a.y = std::min(a.y, q.p.y); b.x = std::max(b.x, q.p.x); b.y = std::max(b.y, q.p.y); }
  _mc = {a.x / 2 + b.x / 2, a.y / 2 + b.y / 2}; _follow = false;
  int w = std::max(100, _map_w - 60), h = std::max(80, _map_h - 40);
  for (_mz = 16; _mz > MapView::MIN_ZOOM; _mz--) if ((b.x - a.x) >> MapView::shift(_mz) < w && (b.y - a.y) >> MapView::shift(_mz) < h) break;
}
void App::wayReady() {
  _dirty = true;
  bool again = _nav;
  if (_router.state() == Router::FAILED && _router.garmin() && _h.map()) { wayStart(true); return; }
  if (again && _router.state() == Router::DONE) keepDone();
  if (_router.state() == Router::DONE) {
    _way = std::move(_router.way); _router.way.clear(); _way_ok = true;
    if (again) { MapMode was = _mm; bool f = _follow; navBegin(); if (was != MM_NAV) { _mm = was; _follow = f; } }      // looking at another place meanwhile
    else if (_mm == MM_WAY) wayFit();
    return;
  }
  static const char* const WHY[] = {"Няма път дотам", "Тук наблизо няма път", "Там наблизо няма път", "Няма път дотам", "Няма памет за толкова дълъг път", "Картата не се чете"};
  toast(L(WHY[_router.why()]));
  if (again) _off_at = stamp();                     // the old way stays; asked again later
}
void App::navBegin() {
  if (!_nav) { _tail = false; _goal = _sel; _done.clear(); _gone.clear(); _was_off = false; }
  _nav = true; _mm = MM_NAV; _nav_i = 0; _nav_turn = 0; _told = 0; _off = 0; _off_at = 0; _re_off = _back_way || _mode == M_STRAIGHT ? 0 : _way.off_start; _follow = true;
  gpsNeed();
  if (_mz < 15) _mz = _mode == M_CAR ? 15 : 16;
  navStep();
}
void App::navEnd() { if (_tail) { _mode = _tail_of; _tail = false; } _nav = false; _back_way = false; _mm = MM_LOOK; _router.cancel(); _way.clear(); _way_ok = false; _done.clear(); _gone.clear(); gpsNeed(); showUi(); }

// ---- what we walked: the parts of the way itself, and our own trail where there is no way
Pt App::wayAt(uint32_t m) const {
  const auto& P = _way.pts;
  size_t i = std::lower_bound(P.begin(), P.end(), m, [](const WayPoint& a, uint32_t v) { return a.m < v; }) - P.begin();
  if (!i) return P[0].p;
  if (i >= P.size()) return P.back().p;
  float d = P[i].m - P[i - 1].m, k = d > 0 ? (m - P[i - 1].m) / d : 1;
  return {P[i - 1].p.x + (int)((P[i].p.x - P[i - 1].p.x) * k), P[i - 1].p.y + (int)((P[i].p.y - P[i - 1].p.y) * k)};
}
static void addGone(std::vector<WayPoint>& g, Pt p, bool first) {   // m = 0 begins a new piece
  if (g.size() >= MAX_GONE) { size_t k = 0; for (size_t i = 0; i < g.size(); i++) if (!g[i].m || i % 2) g[k++] = g[i]; g.resize(k); if (k >= MAX_GONE) g.erase(g.begin(), g.begin() + k / 2); }
  g.push_back({p, g.empty() || first ? 0u : 1u});
}
void App::goneStep(bool off, float at) {
  if (off) {
    if (!_was_off) addGone(_gone, _mode == M_STRAIGHT || _done.empty() ? _me : wayAt((uint32_t)_nav_seen), true);
    if (metresBetween(_gone.back().p, _me) >= TRACK_STEP / 2) addGone(_gone, _me, false);
    _was_off = true;
    return;
  }
  uint32_t m = (uint32_t)at, gap = _mode == M_CAR ? 400 : _mode == M_BIKE ? 150 : 80;    // more than this between two fixes was not walked
  if (_was_off) { addGone(_gone, _me, false); addGone(_gone, wayAt(m), false); _was_off = false; }
  if (!_done.empty() && m + gap >= _done.back().first && m <= _done.back().second + gap) { _done.back().first = std::min(_done.back().first, m); _done.back().second = std::max(_done.back().second, m); }
  else { if (_done.size() > 100) _done.erase(_done.begin()); _done.push_back({m, m}); }
  _nav_seen = at;
}
// before a new way takes its place
void App::keepDone() {
  for (auto& d : _done) if (d.second > d.first) {
    addGone(_gone, wayAt(d.first), true);
    for (auto& q : _way.pts) if (q.m > d.first && q.m < d.second) addGone(_gone, q.p, false);
    addGone(_gone, wayAt(d.second), false);
  }
  _done.clear();
  if (_was_off) { addGone(_gone, _me, true); }      // our own trail goes on from here
}
void App::drawWay() {
  bool dk = dark(); uint16_t grey = goneColor(dk), edge = edgeColor(dk);
  line(_way.pts, wayColor(dk), 4.5f, edge);
  if (!_nav) return;
  for (size_t i = 0; i < _gone.size();) { size_t k = i + 1; while (k < _gone.size() && _gone[k].m) k++; line(_gone, grey, 4.5f, edge, i, k); i = k; }
  auto by = [](const WayPoint& a, uint32_t v) { return a.m < v; };
  for (auto& d : _done) if (d.second > d.first) {
    Pt a = wayAt(d.first), b = wayAt(d.second);
    line(_way.pts, grey, 4.5f, edge, std::lower_bound(_way.pts.begin(), _way.pts.end(), d.first + 1, by) - _way.pts.begin(), std::lower_bound(_way.pts.begin(), _way.pts.end(), d.second, by) - _way.pts.begin(), &a, &b);
  }
}

// the roads end here, the place itself is further on
void App::navTail() {
  keepDone(); _router.cancel();
  _tail = true; _tail_of = _mode; _mode = M_STRAIGHT;
  _way.clear(); _way.metres = (uint32_t)metresBetween(_me, goal().at); _way.pts = {{_me, 0}, {goal().at, _way.metres}}; _way.turns = {{_way.metres, T_END, ""}};
  _nav_i = _nav_turn = 0; _off = 0; _off_at = 0;
  toast(L("Пътят свърши, нататък направо")); beep(1); wake();
  navStep();
}
// the nearest place on the way: first a little ahead of the last one, then anywhere
void App::navStep() {
  if (!_nav || _way.pts.size() < 2) return;
  if (_mode == M_STRAIGHT) {
    _left = metresBetween(_me, goal().at); _off = 0; goneStep(true, 0);
    if (_left < 20) { toast(L("Пристигна")); beep(1); wake(); navEnd(); }
    return;
  }
  auto look = [&](size_t a, size_t b, float& at, size_t& where) {
    float best = 1e9f, u = unitMetres(_me.y);
    for (size_t i = a; i + 1 < b; i++) {
      Pt p = _way.pts[i].p, q = _way.pts[i + 1].p;
      float ux = q.x - p.x, uy = q.y - p.y, l2 = ux * ux + uy * uy, s = l2 > 0 ? ((float)(_me.x - p.x) * ux + (float)(_me.y - p.y) * uy) / l2 : 0;
      s = s < 0 ? 0 : s > 1 ? 1 : s;
      float d = hypotf(p.x + ux * s - _me.x, p.y + uy * s - _me.y) * u;
      if (d < best - .5f) { best = d; where = i; at = _way.pts[i].m + (_way.pts[i + 1].m - _way.pts[i].m) * s; }
    }
    return best;
  };
  size_t n = _way.pts.size(), i = _nav_i; float at = 0;
  size_t ahead = _nav_i; while (ahead < n && _way.pts[ahead].m < _way.pts[_nav_i].m + 600) ahead++;
  float d = look(_nav_i > 3 ? _nav_i - 3 : 0, std::min(n, ahead + 2), at, i);
  float lim = OFF_WAY[_mode];
  if (_re_off > 0) { if (d < lim * .7f) _re_off = 0; else lim = std::max(lim, _re_off + lim); }       // on the way to its beginning
  if (d > lim) { size_t j = i; float at2 = at, d2 = look(0, n, at2, j); if (d2 < d * .5f) { d = d2; at = at2; i = j; } }
  _nav_i = i; _nav_m = at; _off = d; _left = _way.metres > at ? _way.metres - at : 0;
  goneStep(d > OFF_WAY[_mode], at);
  while (_nav_turn + 1 < _way.turns.size() && _way.turns[_nav_turn].m < at + 3) _nav_turn++;
  while (_nav_turn > 0 && _way.turns[_nav_turn - 1].m > at + 5) _nav_turn--;
  const WayTurn& t = _way.turns[_nav_turn];
  float to = t.m - at;
  if (d < lim) {
    _off_at = 0;
    if (_left < 20 && metresBetween(_me, _way.pts.back().p) < 30) {
      if (!_back_way && metresBetween(_me, goal().at) > 40) { navTail(); return; }
      toast(L("Пристигна")); beep(1); wake(); navEnd(); return; }
    if (t.turn != T_END && to < WARN_AT[_mode] && _told != _nav_turn + 1) { _told = _nav_turn + 1; beep(3); wake(); }
  } else if (!_off_at) { _off_at = stamp(); beep(2); wake(); }
  else if (!_back_way && _ms - _off_at > 12000 && _router.state() != Router::WORKING && (_h.map() || _h.garmin())) {      // a new way from here
    _off_at = stamp(); wayStart(false);
  }
}

// ---------------------------------------------------------------- recording

void App::trackPoint() {
  if (!_track.empty()) { float d = metresBetween(_track.back().p, _me); if (d < TRACK_STEP) return; if (d > 2000 && _ms - _track_ms < 20000) return; _track_m += d; }
  _track_ms = _ms;
  _track.push_back({_me, (uint32_t)_track_m});
  if (_track.size() > MAX_TRACK) { size_t k = 0; for (size_t i = 0; i < _track.size(); i += 2) _track[k++] = _track[i]; _track.resize(k); }    // half as dense
  if (!_h.trackPoint(_fix) && _rec_card) { _rec_card = false; toast(L("microSD спря, записвам в паметта")); beep(2); }
  if (_scr == S_MAP) _dirty = true;
}
void App::trackStart() {
  _track.clear(); _track_m = 0; _rec = true; gpsNeed();
  _rec_card = _h.trackStart();
  toast(_rec_card ? L("Записвам пътя") : L("Записвам само в паметта, няма карта"));
}
void App::trackStop() { _rec = false; _h.trackStop(); gpsNeed(); toast(_rec_card ? L("Пътят е записан") : L("Записът е само в паметта")); }
// the recorded points from the last one to the first
void App::wayBack(std::vector<WayPoint> t, bool turn) {
  if (t.size() < 2) { toast(L("Още няма записан път")); return; }
  if (turn) std::reverse(t.begin(), t.end());
  _router.cancel(); _way.clear();
  float m = 0;
  for (size_t i = 0; i < t.size(); i++) { if (i) m += metresBetween(t[i - 1].p, t[i].p); _way.pts.push_back({t[i].p, (uint32_t)m}); }
  _way.metres = (uint32_t)m; _way.seconds = (uint32_t)(m / 1.2f); _way.turns = {{_way.metres, T_END, ""}};
  _sel = Place(); _sel.cat = C_POINT; _sel.at = t.back().p; _sel.name = L("Началото");
  if (!turn) _sel.name = L("Краят на пътя");
  _mode = M_FOOT; _back_way = true; _way_ok = true;
  mapShow(_sel, 15); _nav = false; navBegin();
}
// the points of a GPX file, thinned out while reading
bool App::readGpx(const char* name, std::vector<WayPoint>& out) {
  out.clear();
  std::string b; char buf[1025]; uint32_t at = 0; int got, step = TRACK_STEP;
  while ((got = _h.trackRead(name, at, buf, 1024)) > 0) {
    at += got; b.append(buf, got);
    size_t i = 0;
    while (true) {
      size_t a = b.find("lat=\"", i), e = a == std::string::npos ? a : b.find('>', a);
      if (e == std::string::npos) break;
      size_t s = b.rfind('<', a), o = s == std::string::npos ? s : b.find("lon=\"", s);
      if (o != std::string::npos && o < e && (!b.compare(s, 6, "<trkpt") || !b.compare(s, 6, "<rtept"))) {
        Pt p = toWorld(strtod(b.c_str() + a + 5, nullptr), strtod(b.c_str() + o + 5, nullptr));
        if (out.empty() || metresBetween(out.back().p, p) >= step) out.push_back({p, 0});
        if (out.size() > MAX_TRACK / 2) { size_t k = 0; for (size_t q = 0; q < out.size(); q += 2) out[k++] = out[q]; out.resize(k); step *= 2; }
      }
      i = e + 1;
    }
    size_t keep = b.rfind('<'); b.erase(0, keep == std::string::npos || keep < i ? i : keep);
    if (b.size() > 4000) b.clear();
  }
  return out.size() > 1;
}

// ---------------------------------------------------------------- drawing

// the points from..to, with one more before and after when given
void App::line(const std::vector<WayPoint>& p, uint16_t c, float width, uint16_t edge, size_t from, size_t to, const Pt* first, const Pt* last) {
  int s = MapView::shift(_mz), w = _map_w, h = _map_h; float u = 1.f / (1 << s);
  to = std::min(to, p.size());
  for (int pass = edge ? 0 : 1; pass < 2; pass++) {
    Pen pen{pass ? width : width + 3, pass ? c : edge, 0, 0}; float ph = 0, lx = 0, ly = 0; bool any = false;
    auto put = [&](Pt q, bool must) {
      float x = (q.x - _mc.x) * u + w / 2, y = (q.y - _mc.y) * u + h / 2;
      if (any && !must && fabsf(x - lx) < 2 && fabsf(y - ly) < 2) return;
      if (any) drawLine(*_c, 0, 0, w, h, lx, ly, x, y, pen, ph);
      lx = x; ly = y; any = true;
    };
    if (first) put(*first, true);
    for (size_t i = from; i < to; i++) put(p[i].p, i + 1 == to);
    if (last) put(*last, true);
  }
}
void App::square(int x, int y, Icon ic, Act a, int arg, const char* label, bool on, bool lit) {   // on: it is running, lit: only the icon in colour
  bool p = pressed(a, arg);
  _c->round(x - 1, y - 1, 42, 42, 9, T.ln); _c->round(x, y, 40, 40, 8, p ? T.ink : on ? T.ac : T.bg);
  if ((int)ic >= 0) _c->icon(ic, x + 9, y + 9, 22, p ? T.bg : on ? T.on : lit ? T.ac : T.ink);
  hit(x - 2, y - 1, 44, 43, a, arg, label);
}
static Icon turnIcon(Turn t) {
  switch (t) { case T_SLIGHT_LEFT: return IC_SLEFT; case T_LEFT: case T_SHARP_LEFT: return IC_TLEFT; case T_SLIGHT_RIGHT: return IC_SRIGHT; case T_RIGHT: case T_SHARP_RIGHT: return IC_TRIGHT; case T_BACK: return IC_UTURN; case T_END: return IC_FLAG; default: return IC_FWD; }
}
static const char* turnName(Turn t) {
  switch (t) { case T_SLIGHT_LEFT: return "Леко наляво"; case T_LEFT: return "Наляво"; case T_SHARP_LEFT: return "Рязко наляво"; case T_SLIGHT_RIGHT: return "Леко надясно"; case T_RIGHT: return "Надясно"; case T_SHARP_RIGHT: return "Рязко надясно"; case T_BACK: return "Обърни"; case T_END: return "Целта"; default: return "Направо"; }
}
std::string App::hours(uint32_t s) const { char b[24]; uint32_t m = (s + 30) / 60; if (m < 60) snprintf(b, sizeof(b), L("%d мин"), (int)m); else snprintf(b, sizeof(b), L("%d:%02d ч"), (int)(m / 60), (int)(m % 60)); return b; }

void App::navBanner(int y) {
  Canvas::Size z(0);
  int w = _c->w();
  _c->fill(0, y, w, 44, T.ink);
  std::string a, b, brief; Icon ic = IC_FWD; bool lost = true, side = false;      // side: a direction is written below, not a name
  uint16_t fg = T.bg;
  if (!_fix.live) { a = L("GPS търси сателити"); b = goal().name.empty() ? std::string(L("Точка")) : goal().name; ic = IC_GPS; }
  else if (_mode == M_STRAIGHT) {
    int to = bearing(_me, goal().at);
    a = metres(_left) + ", " + L(SIDES[((to + 22) / 45) % 8]);
    if (_head >= 0) { int d = (to - _head + 540) % 360 - 180; ic = turnIcon(abs(d) < 25 ? T_NONE : d < 0 ? (d > -60 ? T_SLIGHT_LEFT : d > -140 ? T_LEFT : T_BACK) : d < 60 ? T_SLIGHT_RIGHT : d < 140 ? T_RIGHT : T_BACK); b = L(abs(d) < 25 ? "Направо" : abs(d) > 140 ? "Обърни" : d < 0 ? "Повече наляво" : "Повече надясно"); }
    else { ic = IC_ME; b = L("Тръгни, за да покажа посоката"); }
  } else if (_off > OFF_WAY[_mode]) {
    char q[64]; snprintf(q, sizeof(q), L("Встрани на %s"), metres(_off).c_str()); a = q; ic = IC_INFO; side = true;
    Pt p = _way.pts[_nav_i].p; b = _router.state() == Router::WORKING ? std::string(L("Търся нов път")) : std::string(L("Пътят е на ")) + L(SIDES[((bearing(_me, p) + 22) / 45) % 8]);
  } else if (_nav_turn < _way.turns.size()) {
    const WayTurn& t = _way.turns[_nav_turn]; float d = t.m > _nav_m ? t.m - _nav_m : 0;
    lost = false; ic = turnIcon(t.turn); char q[48]; snprintf(q, sizeof(q), L("След %s"), metres(d).c_str()); a = q; brief = metres(d);
    b = t.turn == T_END ? (goal().name.empty() ? std::string(L("Целта")) : goal().name) : t.name.empty() ? std::string(L(turnName(t.turn))) : std::string(L(turnName(t.turn))) + ", " + t.name;
    if (d > 800 && t.turn != T_END) ic = IC_FWD;
  }
  int x = 10; bool back = _scr == S_MAP && mapUi();  // the arrow back to the menu is there only with the other buttons
  if (back) x = 48;
  // on the right: how far, how long and when we are there
  int r = w - 10, r1 = 0, r2 = 0;
  if (_scr == S_MAP && _map_lock) { _c->icon(IC_LOCK, w - 28, y + 11, 22, fg); r = w - 34; }
  if (_mode != M_STRAIGHT && _way.metres && !(lost && tall())) {
    uint32_t sec = (uint32_t)((uint64_t)_way.seconds * (uint32_t)_left / _way.metres), at = _h.now(); std::string c = metres(_left), d = hours(sec);
    char q[16] = "", l[24];
    if (at) { at += sec + _h.tzOffset(at + sec); snprintf(q, sizeof(q), "%d:%02d", (int)(at / 3600 % 24), (int)(at / 60 % 60)); }
    if (!tall()) { c += " · " + d; d = q[0] ? std::string(L("в ")) + q : ""; }
    else if (q[0]) {
      int m = (sec + 30) / 60;                      // no room for the word "h" next to the time
      if (m < 60) snprintf(l, sizeof(l), L("%d мин"), m); else snprintf(l, sizeof(l), "%d:%02d", m / 60, m % 60);
      d = std::string(l) + " · " + q;
    }
    if (tall() && q[0] && Canvas::textW(F13, b.c_str()) + Canvas::textW(F13, d.c_str()) + x + 44 > r) d = q;
    r1 = Canvas::textW(F14B, c.c_str()) + 8; r2 = Canvas::textW(F13, d.c_str()) + 8;
    _c->textR(F14B, r, y + 4, c.c_str(), fg); _c->textR(F13, r, y + 24, d.c_str(), fg);
  }
  if (back) {
    if (pressed(A_CLOSE, 0)) _c->fill(0, y, 42, 44, mix(T.ink, T.bg, .3f));
    _c->icon(IC_BACK, 10, y + 11, 22, fg); _c->fill(41, y + 10, 1, 24, mix(T.ink, T.bg, .45f)); hit(0, y, 44, 44, A_CLOSE, 0, L("Назад"));
  }
  if (!back || ic != IC_INFO) { _c->icon(ic, x, y + 9, 26, fg); x += 36; }     // the words need the room more
  int aw = r - r1 - x; if (!brief.empty() && Canvas::textW(F16B, a.c_str()) > aw) a = brief;
  bool big = Canvas::textW(F19B, a.c_str()) <= aw;
  _c->text(big ? F19B : F16B, x, y + (big ? 1 : 3), shortSide(F16B, a, aw).c_str(), fg, aw); _c->text(F13, x, y + 24, (side ? shortSide(F13, b, r - r2 - x) : b).c_str(), fg, r - r2 - x);
}

void App::dMap() {
  int w = _c->w(), H = _c->h(), nav_h = set.nav ? 42 : 48;
  _map_tall = tall();
  // under the bottom bar: only the map, where we are and the way. The whole map has everything else
  bool ui = mapUi(); int panel = !_full ? nav_h : _mm == MM_PLACE ? 98 : _mm == MM_WAY ? 104 : 0;
  int h = H - panel, top = _full && _mm == MM_NAV ? 44 : 0;
  _map_w = w; _map_h = h;
  bool dk = dark();
  MapFile* f = _h.map(); GarminMap* g = _h.garmin(); bool any = f || g;
  uint16_t empty = rgb(dk ? 0x161A17 : 0xF6F6EE);
  _view.show(*_c, 0, 0, w, h, _mc, _mz, empty);
  if (_full || _map_move) hit(0, 0, w, h, A_MAP, 0); else hit(0, 0, w, h, A_FULL, 0);
  int s = MapView::shift(_mz);
  auto X = [&](Pt p) { return ((p.x - _mc.x) >> s) + w / 2; };
  auto Y = [&](Pt p) { return ((p.y - _mc.y) >> s) + h / 2; };
  _c->clip(0, 0, w, h);
  {                                                 // names keep away from what stands over the map
    std::vector<MapView::Box> no; auto box = [&](int x, int y, int bw, int bh) { no.push_back({(int16_t)(x - 3), (int16_t)(y - 3), (int16_t)(x + bw + 3), (int16_t)(y + bh + 3)}); };
    int t = top + 6;
    if (!_full) { box(w - 46, h - 46, 40, 40); if (_map_move) for (int i = 0; i < 3; i++) box(w - 46, t + 44 * i, 40, 40); }
    if (_map_lock) box(w - 36, 6, 30, 30);
    if (top) box(0, 0, w, top);
    if (ui) {
      for (int i = 0; i < 3; i++) box(w - 46, t + 44 * i, 40, 40);
      if (_mm == MM_LOOK) for (int i = 0; i < 4; i++) box(6, t + 44 * i, 40, 40);
      if (_mm == MM_NAV) box(5, h - 47, 90, 42); else box(0, h - 18, w, 18);
    }
    if ((_mm != MM_LOOK || _nav) && !(_mm == MM_NAV && _back_way)) box(X(_sel.at) - 10, Y(_sel.at) - 26, 20, 26);
    if (_me_ok) box(X(_me) - 9, Y(_me) - 9, 18, 18);
    _view.names(*_c, w, h, _mc, _mz, no);
  }
  // where no map reaches: a net of dots that moves and grows with the map, and rings of distance around us, so that people and points still make sense
  int dots = 0, blank = 0;
  auto bare = [&](int x, int y) { Pt p{_mc.x + (x - w / 2) * (1 << s), _mc.y + (y - h / 2) * (1 << s)}; return !any || (!(g && g->inside(p)) && (f ? _view.blank(p) : true)); };
  { const int D = 32 << s, x0 = X({(_mc.x - w / 2 * (1 << s)) / D * D, 0}), y0 = Y({0, (_mc.y - h / 2 * (1 << s)) / D * D});
    for (int y = y0; y < h; y += 32) for (int x = x0; x < w; x += 32) { dots++; if (bare(x, y)) { blank++; _c->fill(x - 1, y - 1, 2, 2, T.mu); } } }
  const bool lost = bare(w / 2, h / 2);
  if (lost || blank * 3 > dots) {
    int cx = X(_me_ok ? _me : _mc), cy = Y(_me_ok ? _me : _mc); float px = 1 / (unitMetres(_mc.y) * (1 << s));
    static const int R[] = {50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000};
    int k = 0; while (k < 10 && R[k] * px < 45) k++;
    for (int i = 1; i <= 3; i++) { int r = (int)(R[k] * i * px); _c->ring(cx, cy, r, 1, T.ln); std::string t = metres(R[k] * i); size_t z = t.find(",0"); if (z == std::string::npos) z = t.find(".0"); if (z != std::string::npos) t.erase(z, 2); int tw = Canvas::textW(F13, t.c_str()) / 2 + 2, y = cy - r - 8; if (cx > tw && cx < w - tw && y > top && y < h - 16) _c->textC(F13, cx, y, t.c_str(), T.mu); }
    _c->clip(0, 0, w, h);
  }
  if (_full && _shown.size() > 1) line(_shown, trackColor(dk), 3, 0);
  if (_way_ok && (_mm == MM_WAY || _nav)) {
    if (_mode == M_STRAIGHT) { for (size_t i = 0; i < _gone.size();) { size_t k = i + 1; while (k < _gone.size() && _gone[k].m) k++; line(_gone, goneColor(dk), 4.5f, edgeColor(dk), i, k); i = k; }
      Pen p{3, wayColor(dk), 8, 5}; float ph = 0; drawLine(*_c, 0, 0, w, h, X(_me), Y(_me), X(goal().at), Y(goal().at), p, ph); }
    else {
      drawWay();
      Pen p{2, wayColor(dk), 4, 4}; float ph = 0;    // the pieces without a road
      if (!_nav && _way.off_start > 15) drawLine(*_c, 0, 0, w, h, X(_me), Y(_me), X(_way.pts[0].p), Y(_way.pts[0].p), p, ph);
      if (_way.off_end > 15) drawLine(*_c, 0, 0, w, h, X(_way.pts.back().p), Y(_way.pts.back().p), X(goal().at), Y(goal().at), p, ph);
    }
  }
  if (_full && !_nav && (_rec || (_track.size() > 1 && _mm != MM_WAY))) line(_track, trackColor(dk), 3, 0);
  auto disc = [&](Pt p, int r, uint16_t c, Icon ic) { int x = X(p), y = Y(p); if (x < -r || y < -r || x > w + r || y > h + r) return; _c->round(x - r - 1, y - r - 1, 2 * r + 2, 2 * r + 2, r + 1, T.bg); _c->round(x - r, y - r, 2 * r, 2 * r, r, c); _c->icon(ic, x - 8, y - 8, 16, rgb(0xFFFFFF)); };
  if (_full && !_cov.empty()) covDraw(w, h);
  if (_full) for (auto& m : _mates) { Pt q = toWorld(m.lat, m.lon); uint16_t c = m.sos ? T.er : m.silent ? rgb(0x808890) : rgb(0x1E8E5A); disc(q, 11, c, m.sos ? IC_WARN : IC_USER); int x = X(q), y = Y(q); if (x > 0 && x < w && y > 0 && y < h) { std::string t = m.name + ", " + span((_ms - m.at) / 1000); int tw = Canvas::textW(F13, t.c_str()); _c->round(x - tw / 2 - 3, y + 13, tw + 6, 17, 4, T.bg); _c->text(F13, x - tw / 2, y + 13, t.c_str(), T.ink); } }
  if (_full) for (auto& p : _ppl) if (p.has_pos && (!set.team_on || std::none_of(_mates.begin(), _mates.end(), [&](const Mate& m) { return m.name == p.name; })) && !left(p.type == 2 ? DT_REPEATERS : DT_PEOPLE) && (p.type != 2 || _mz >= 11)) {
    Pt q = toWorld(p.lat, p.lon); disc(q, 10, p.type == 2 ? rgb(0x4A5560) : T.ac, p.type == 2 ? IC_TOWER : IC_USER);
    int x = X(q), y = Y(q); if (p.type != 2 && x > 0 && x < w && y > 0 && y < h) { int tw = Canvas::textW(F13, p.name); _c->round(x - tw / 2 - 3, y + 12, tw + 6, 17, 4, T.bg); _c->text(F13, x - tw / 2, y + 12, p.name, T.ink); }
  }
  if (_full && !left(DT_SAVED)) for (auto& q : _saved) disc({q.x, q.y}, 10, rgb(0x8A6A1A), IC_FLAG);
  if (_me_ok) {
    int x = X(_me), y = Y(_me); uint16_t blue = rgb(0x1B6FE0);
    if (_head >= 0) {                               // a point in the direction we go
      float a = _head * .0174533f, sx = sinf(a), cy = -cosf(a);
      for (int j = -21; j <= 21; j++) for (int i = -21; i <= 21; i++) {
        float along = i * sx + j * cy, in = (21 - along) * .62f - fabsf(i * cy - j * sx) + .5f;
        if (along > 5 && in > 0) _c->dot(x + i, y + j, blue, in >= 1 ? 15 : (int)(in * 15));
      }
    }
    _c->round(x - 9, y - 9, 18, 18, 9, rgb(0xFFFFFF)); _c->round(x - 7, y - 7, 14, 14, 7, _fix.live ? blue : rgb(0x808890));
  }
  if (_mm != MM_LOOK || _nav) {                     // the pin: its foot is the place
    int x = X(_sel.at), y = Y(_sel.at); if (_mm != MM_NAV || !_back_way) { for (int i = 0; i < 9; i++) _c->fill(x - i / 2 - 1, y - 9 + (8 - i), i / 2 * 2 + 2, 1, T.er); _c->round(x - 10, y - 26, 20, 20, 10, T.er); _c->round(x - 4, y - 20, 8, 8, 4, rgb(0xFFFFFF)); }
  }
  // the scale and whose data this is
  if (ui && _mm != MM_NAV) { float px = 1 / (unitMetres(_mc.y) * (1 << s)); static const int R[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000}; int k = 0; while (k < 12 && R[k + 1] * px < 70) k++;
    foot(panel + 20);
    int bw = (int)(R[k] * px), y = h - 18; std::string t = metres(R[k]); int tw = Canvas::textW(F13, t.c_str());
    size_t z = t.find(",0"); if (z == std::string::npos) z = t.find(".0"); if (z != std::string::npos) { t.erase(z, 2); tw = Canvas::textW(F13, t.c_str()); }
    _c->round(4, y, bw + tw + 14, 16, 4, T.bg); _c->fill(8, y + 10, bw, 2, T.ink); _c->fill(8, y + 6, 1, 5, T.ink); _c->fill(7 + bw, y + 6, 1, 5, T.ink); _c->text(F13, 12 + bw, y, t.c_str(), T.ink);
    if (any && _mm == MM_LOOK) { std::string by = g && g->inside(_mc) ? "© " + (g->name().empty() ? mapName(set.map_file) : g->name()) : tall() && bw + tw > 90 ? "© OSM" : "© OSM, Overture"; int most = w - bw - tw - 40; while (Canvas::textW(F13, by.c_str()) > most && by.size() > 4) { dropSign(by); }
      const char* o = by.c_str(); int ow = Canvas::textW(F13, o); _c->round(w - 10 - ow, y, ow + 6, 16, 4, T.bg); _c->text(F13, w - 7 - ow, y, o, T.mu); } }
  if (_view.busy() && any && !_down) { int p = (_ms / 5) % (w + 60) - 60; _c->fill(p, h - 2, 60, 2, T.ac); }
  _c->noClip();

  auto noMap = [&](int cx, int y, int most) {        // what is missing and, under it, what to do about it
    const bool card = _h.cardSeen(); const char *t = L(_gm_open ? "Отварям картата" : any ? "Тук няма карта" : noMapWhy()), *d = _gm_open ? "" : card ? L("Свали карта") : L("Виж как");
    int tw = std::min(most, std::max(Canvas::textW(F13, t), Canvas::textW(F14B, d)) + 20), x = cx - tw / 2, h = *d ? 40 : 24;
    _c->round(x - 1, y - 1, tw + 2, h + 2, 7, T.ln); _c->round(x, y, tw, h, 6, T.bg); _c->textC(F13, cx, y + 4, t, T.ink, tw - 12); if (*d) _c->textC(F14B, cx, y + 20, d, T.ac, tw - 12);
    if (*d) hit(x, y, tw, h, card ? A_ROW : A_GO, card ? (int)D_GETMAP : (int)S_MAPINFO, d); };
  int bx = w - 46, by = top + 6;
  if (!_full) {
    if (lost) noMap(bx / 2, h - 46, bx - 12);
    if (_map_move) { square(bx, by, IC_PLUS, A_ZOOM, 1, L("Приближи")); square(bx, by + 44, IC_MINUS, A_ZOOM, 0, L("Отдалечи")); square(bx, by + 88, IC_ME, A_ME, 0, L("Къде съм"), false, _follow); }
    int x = bx, y = h - 46; square(x, y, (Icon)-1, A_FULL, 0, L("Цялата карта"));
    uint16_t c = pressed(A_FULL, 0) ? T.bg : T.ink;
    for (int i = 0; i < 4; i++) { int X = i & 1 ? x + 28 : x + 10, Y = i & 2 ? y + 28 : y + 10; _c->fill(i & 1 ? X - 6 : X, Y, 8, 2, c); _c->fill(X, i & 2 ? Y - 6 : Y, 2, 8, c); }
    return;
  }
  if (_mm == MM_NAV) navBanner(0);
  else if (_map_lock) { _c->round(w - 36, 6, 30, 30, 6, T.bg); _c->icon(IC_LOCK, w - 32, 10, 22, T.ink); }
  if (lost && _mm == MM_LOOK) noMap(w / 2, h - 64, w - 24);
  if (ui) {
    square(bx, by, IC_PLUS, A_ZOOM, 1, L("Приближи")); square(bx, by + 44, IC_MINUS, A_ZOOM, 0, L("Отдалечи")); square(bx, by + 88, IC_ME, A_ME, 0, L("Къде съм"), false, _follow);
    if (_mm == MM_LOOK) square(6, by, IC_BACK, A_CLOSE, 0, L("Назад"));   // while navigating it is in the banner
    if (_mm == MM_LOOK) { square(6, by + 44, IC_FIND, A_GO, S_FIND, L("Търси")); square(6, by + 88, IC_TRAIL, A_GO, S_TRACKS, L("Пътища"), _rec); square(6, by + 132, IC_LAYERS, A_DETAILS, 0, L("Детайли на картата")); }
    if (_mm == MM_NAV) { _c->round(5, h - 47, 90, 42, 7, T.ln); button(6, h - 46, 88, 40, L("Стоп"), A_NAV, 0, true, F16B); }
  }
  if (_mm == MM_LOOK || _mm == MM_NAV) return;
  foot(panel);
  _c->fill(0, h, w, panel, T.bg); _c->fill(0, h, w, 1, T.ln);
  std::string t = _sel.name, sub = L(_sel.cat == C_PERSON && _sel.prio == 2 ? "рипитър" : catOne(_sel.cat)), there = toThere(_sel.at);
  if (t.empty()) t = sub;
  if (_sel.ele > 0) { char q[24]; snprintf(q, sizeof(q), L("%d м"), _sel.ele); t += ", "; t += q; }
  if (_sel.cat == C_POINT || (there.empty() && !_sel.name.empty())) sub = coords(_sel.at);
  if (!there.empty()) {
    const std::string s = there + (_sel.name.empty() && _sel.cat != C_POINT ? "" : " · " + sub); sub = shortSide(F14, s, w - 60);
    Canvas::Size z(0); if (Canvas::textW(F14, sub.c_str()) > w - 60) sub = shortSide(F14, there, w - 60);      // half of a coordinate is no use
  }
  _c->icon(IC_CLOSE, w - 32, h + 10, 22, T.ac); hit(w - 46, h, 46, 42, A_CLOSE, 0, L("Затвори"));
  if (_mm == MM_PLACE) {
    _c->text(F16B, 12, h + 6, t.c_str(), T.ink, w - 60); _c->text(F14, 12, h + 27, sub.c_str(), T.mu, w - 60);
    int bw = (w - 24 - 12) / 3;
    button(12, h + 52, bw, 40, L("Маршрут"), A_WAY, _mode, true, F14B); button(18 + bw, h + 52, bw, 40, L("Прати"), A_PLACE_SEND, 0, false, F14B);
    button(24 + 2 * bw, h + 52, bw, 40, _sel.cat == C_SAVED ? L("Изтрий") : L("Запази"), A_PLACE_KEEP, 0, false, F14B);
    return;
  }
  // choosing how to go
  static const Icon MI[] = {IC_FOOT, IC_BIKE, IC_CAR, IC_FWD}; static const char* const MN[] = {"Пеша", "С колело", "С кола", "По права линия"};
  int mw = (w - 24 - 46 - 12) / 4;
  for (int i = 0; i < 4; i++) { int x = 12 + i * (mw + 4); bool on = _mode == i, p = pressed(A_WAY, i); _c->round(x, h + 6, mw, 40, 6, p ? T.ink : on ? T.ac : T.me); _c->icon(MI[i], x + mw / 2 - 11, h + 15, 22, p ? T.bg : on ? T.on : T.ink); hit(x, h + 2, mw, 46, A_WAY, i, L(MN[i])); }
  Canvas::Size z(tall() ? 0 : 1); int gw = Canvas::textW(F16B, L("Тръгни")) + 28;           // beside it go the length, the time and the climb
  if (_router.state() == Router::WORKING) { _c->text(F15, 12, h + 56, L("Търся път"), T.ink); int bw = w - gw - 40; _c->round(12, h + 82, bw, 6, 3, T.me); _c->round(12, h + 82, std::max(6, bw * _router.progress() / 100), 6, 3, T.ac); }
  else if (_way_ok) {
    std::string a = metres(_way.metres) + (_mode == M_STRAIGHT ? "" : ", " + hours(_way.seconds)); _c->text(F16B, 12, h + 54, a.c_str(), T.ink, w - gw - 30);
    char q[64]; if (_mode == M_STRAIGHT) snprintf(q, sizeof(q), "%s", L("Само посоката")); else snprintf(q, sizeof(q), L("нагоре %d м, надолу %d м"), _way.up, _way.down);
    if (_mode != M_STRAIGHT && _router.garmin() && !_way.up && !_way.down) snprintf(q, sizeof(q), "%s", _mode == M_CAR ? "" : tall() ? L("без изкачването") : L("без времето за изкачване"));      // a Garmin map tells no heights
    else if (tall() && _mode != M_STRAIGHT) snprintf(q, sizeof(q), "+%d / -%d %s", _way.up, _way.down, L("м"));
    _c->text(F14, 12, h + 77, q, T.mu, w - gw - 30);
    button(w - gw - 10, h + 54, gw, 44, L("Тръгни"), A_NAV, 1, true);
  } else { _c->icon(IC_WARN, 12, h + 64, 18, T.er); _c->text(F16B, 36, h + 63, L("Няма път дотам"), T.er, w - 48); }
}

// ---------------------------------------------------------------- finding

static const uint8_t NEARBY[] = {C_HUT, C_WATER, C_PEAK, C_CAMP, C_VIEW, C_CAVE, C_FALL, C_PARKING, C_STOP, C_FUEL, C_PHARMACY, C_HOSPITAL, C_SHOP, C_FOOD, C_HOTEL, C_SIGHT, C_CHURCH, C_POLICE};
void App::dFind() {
  int top = header(L("Търси"), nullptr);
  std::vector<Row> l;
  l.push_back({IC_FIND, L("По име"), tall() ? "" : L("връх, село, улица"), A_EDIT, E_FIND, false});
  if (!_saved.empty()) l.push_back({IC_FLAG, L("Моите места"), std::to_string(_saved.size()), A_NEARBY, C_SAVED, false});
  int n = 0; for (auto& p : _ppl) n += p.has_pos;
  if (n) l.push_back({IC_USER, L("Хора и рипитъри"), std::to_string(n), A_NEARBY, C_PERSON, false});
  for (uint8_t c : NEARBY) l.push_back({catIcon(c), L(catName(c)), "", A_NEARBY, c, false});
  if (GarminMap* g = _h.garmin()) if (g->listing() >= 0) { char b[16]; snprintf(b, sizeof(b), "%d%%", g->listing() / 10); l.insert(l.begin() + 1, {IC_LIST, L("Подреждам имената"), b, A_NONE, 0, false, true}); }
  rows(top, l);
}
// both maps know many of the places: from ours only those that the other one has not
static void unite(std::vector<Place>& a, std::vector<Place>& ours) {
  size_t n = a.size();
  for (auto& p : ours) {
    std::string l = lower(p.name.c_str()); bool there = false;
    for (size_t i = 0; i < n && !there; i++) {
      float d = metresBetween(a[i].at, p.at);
      there = d < 2000 && l == lower(a[i].name.c_str()) && (l.empty() ? d < 60 : d < 300 || (p.cat >= C_CITY && p.cat < C_STREET)) && (!l.empty() || a[i].cat == p.cat);
      there |= d < 30 && a[i].cat == p.cat;
      if (there && a[i].near_to.empty()) a[i].near_to = p.near_to;
      if (there && a[i].ele == -32768) a[i].ele = p.ele;
    }
    if (!there) a.push_back(std::move(p));
  }
}
void App::nearby(int cat) {
  _places.clear(); Pt from = _me_ok ? _me : _mc;
  if (cat == C_SAVED) for (auto& q : _saved) { Place p; p.cat = C_SAVED; p.at = {q.x, q.y}; p.name = q.name; p.dist = metresBetween(from, p.at); _places.push_back(p); }
  else if (cat == C_PERSON) { for (auto& q : _ppl) if (q.has_pos) { Place p; p.cat = C_PERSON; p.prio = q.type; p.at = toWorld(q.lat, q.lon); p.name = q.name; p.dist = metresBetween(from, p.at); _places.push_back(p); } }
  else if (_h.map() || _h.garmin()) {
    std::vector<Place> ours;
    if (GarminMap* g = _h.garmin()) g->nearest(cat, from, _places, 30);
    if (MapFile* f = _h.map()) f->nearest(cat, from, ours, 30);
    unite(_places, ours);
  } else { toast(L(noMapWhy())); return; }
  std::sort(_places.begin(), _places.end(), [](const Place& a, const Place& b) { return a.dist < b.dist; });
  if (_places.size() > 30 && cat < CATS) _places.resize(30);
  _places_t = cat == C_SAVED ? "Моите места" : cat == C_PERSON ? "Хора и рипитъри" : catName(cat); go(S_PLACES);
}
// a Bulgarian name written with Latin letters
static std::string cyrillic(const char* s) {
  static const char* const T[][2] = {{"sht", "щ"}, {"zh", "ж"}, {"ts", "ц"}, {"ch", "ч"}, {"sh", "ш"}, {"yu", "ю"}, {"ya", "я"}, {"a", "а"}, {"b", "б"}, {"c", "ц"}, {"d", "д"}, {"e", "е"}, {"f", "ф"}, {"g", "г"}, {"h", "х"}, {"i", "и"}, {"j", "ж"}, {"k", "к"}, {"l", "л"},
    {"m", "м"}, {"n", "н"}, {"o", "о"}, {"p", "п"}, {"q", "я"}, {"r", "р"}, {"s", "с"}, {"t", "т"}, {"u", "у"}, {"v", "в"}, {"w", "в"}, {"x", "х"}, {"y", "й"}, {"z", "з"}};
  std::string l = lower(s), o;
  for (size_t i = 0; i < l.size();) {
    size_t n = 0;
    for (auto& t : T) if (!l.compare(i, strlen(t[0]), t[0])) { o += t[1]; n = strlen(t[0]); break; }
    if (!n) { o += l[i]; n = 1; }
    i += n;
  }
  return o;
}
bool App::findName(const char* s) {
  MapFile* f = _h.map(); GarminMap* g = _h.garmin();
  double a, o;
  if (findCoords(s, a, o)) { Place p; p.cat = C_POINT; p.at = toWorld(a, o); mapShow(p, 15); return true; }
  if (!f && !g) { toast(L(noMapWhy())); return true; }
  auto look = [&](const std::string& q) {
    Pt from = _me_ok ? _me : _mc; std::vector<Place> ours;
    _places.clear();
    if (g) g->find(q.c_str(), from, _places);
    if (f) f->find(q.c_str(), from, ours);
    if (_places.empty()) { _places = std::move(ours); return; }
    unite(_places, ours);
    std::string l = lower(q.c_str()); Finder best(l, from, 24);
    auto edge = [](char c) { return c == ' ' || c == ',' || c == '-' || c == '(' || c == ')' || c == '"' || c == '.'; };
    for (auto& p : _places) { std::string n = lower(p.name.c_str()); bool whole = false; for (size_t i = n.find(l); i != std::string::npos && !whole; i = n.find(l, i + 1)) whole = (!i || edge(n[i - 1])) && (i + l.size() >= n.size() || edge(n[i + l.size()])); best.add(std::move(p), whole); }
    _places.clear(); best.done(_places);
  };
  look(s);
  if (_places.empty()) look(cyrillic(s));
  if (_places.empty()) { toast(L(g && g->listing() >= 0 ? "Още подреждам имената" : "Няма такова име")); return false; }
  _places_t = "Намерени"; go(S_PLACES);
  return true;
}
void App::dPlaces() {
  int w = _c->w(), H = _c->h(), top = header(L(_places_t), nullptr), rh = 48;
  scrollArea(top, H, (int)_places.size() * rh);
  _c->clip(0, top, w - 4, H - top);
  for (int i = 0; i < (int)_places.size(); i++) {
    int y = top + i * rh - _scroll; if (y <= top - rh || y >= H) continue;
    const Place& p = _places[i];
    if (pressed(A_PLACE, i)) _c->fill(0, y, w, rh, T.me);
    _c->icon(p.cat == C_PERSON && p.prio == 2 ? IC_TOWER : catIcon(p.cat), 12, y + 12, 22, T.ac);
    std::string d = metres(p.dist), k = _me_ok || p.dist ? L(SIDES[((bearing(_me_ok ? _me : _mc, p.at) + 22) / 45) % 8]) : "";
    Canvas::Size cap(Canvas::both(F14B, p.name.c_str(), F15, d.c_str(), w - 64)), cap2(p.near_to.empty() && p.ele <= 0 && p.cat < CATS ? Canvas::both(F14B, p.name.c_str(), F13, k.c_str(), w - 64) : TEXTS); int dw = Canvas::textW(F15, d.c_str()), kw = Canvas::textW(F13, k.c_str());
    std::string n = p.name.empty() ? L(catOne(p.cat)) : p.name, sub = p.near_to; if (p.ele > 0) { char q[16]; snprintf(q, sizeof(q), L("%d м"), p.ele); sub = sub.empty() ? q : std::string(q) + ", " + sub; }
    if (sub.empty() && p.cat >= CATS) sub = L(p.cat == C_PERSON && p.prio == 2 ? "рипитър" : catName(p.cat));
    _c->textFit(F16B, F14B, 44, y + (sub.empty() ? 14 : 5), n.c_str(), T.ink, w - 44 - (sub.empty() ? std::max(dw, kw) : dw) - 20); if (!sub.empty()) _c->text(F13, 44, y + 27, sub.c_str(), T.mu, w - 44 - kw - 20);
    _c->textR(F15, w - 12, y + 5, d.c_str(), T.ink); _c->textR(F13, w - 12, y + 27, k.c_str(), T.mu);
    _c->fill(0, y + rh - 1, w, 1, T.ln);
    int a = std::max(y, top), z = std::min(y + rh, H); hit(0, a, w, z - a, A_PLACE, i, p.name.c_str());
  }
  _c->noClip();
  if (_places.empty()) _c->textC(F15, w / 2, top + 34, L("Няма наблизо"), T.mu);
}

// ---------------------------------------------------------------- recorded ways, about the map

void App::dTracks() {
  int top = header(L("Пътища"), nullptr);
  std::vector<Row> l;
  l.push_back({IC_TRAIL, _rec ? L("Спри записа") : L("Записвай пътя ми"), _rec ? metres(_track_m) : "", A_ROW, D_TRACK, _rec});
  if (_track.size() > 1) l.push_back({IC_UTURN, L("Върни ме по следите"), "", A_ROW, D_BACK, false});
  if (_nav) l.push_back({IC_CLOSE, L("Спри навигацията"), "", A_NAV, 0, true});
  if (!_shown.empty()) l.push_back({IC_CLOSE, L("Махни показания път"), "", A_ROW, D_HIDE_TRACK, false});
  l.push_back({IC_ME, L("Къде съм"), "", A_GO, S_WHERE, false});
  l.push_back({IC_LAYERS, L("Карти"), set.map_file[0] ? mapName(set.map_file) : std::string(L("нашата")), A_GO, S_MAPS, false});
  for (int i = 0; i < (int)_files.size(); i++) l.push_back({IC_LIST, _files[i].c_str(), "", A_TRACK, i, false});
  rows(top, l);
}
void App::dWhere() {
  int top = header(L("Къде съм"), nullptr);
  std::vector<Row> l; char b[48];
  if (!_me_ok) l.push_back({IC_GPS, _h.gps() ? L("GPS търси сателити") : L("GPS е изключен"), "", _h.gps() ? A_NONE : A_GPS, 1, false});
  if (_h.gps()) l.push_back({IC_RANGE, L("Сателити"), _fix.live ? std::to_string(_fix.sats) : std::string(L("чува %d")).replace(std::string(L("чува %d")).find("%d"), 2, std::to_string(_h.sky().heard(_ms))), A_GO, S_SKY, false});
  { float a, o; int r, s; uint32_t t = _h.now();
    if (t && _h.position(a, o)) {
      if (sunTimes(t, a, o, r, s)) { auto hm = [&](int m) { m = (m + _h.tzOffset(t) / 60 + 2880) % 1440; snprintf(b, sizeof(b), "%d:%02d", m / 60, m % 60); return std::string(b); }; std::string up = hm(r); l.push_back({IC_SUN, L("Изгрев, залез"), up + ", " + hm(s), A_NONE, 0, false}); }
    } }
  if (_me_ok) {
    l.insert(l.begin(), {IC_GPS, L("Място"), coords(_me), A_NONE, 0, false});
    if (_fix.live) { snprintf(b, sizeof(b), L("%d м"), (int)_fix.alt); l.push_back({IC_PEAK, L("Височина"), b, A_NONE, 0, false}); }
    else if (_fix.phone) l.push_back({IC_RANGE, L("От телефона"), _fix.age_s < 60 ? std::string(L("сега")) : span(_fix.age_s), A_NONE, 0, false});
    else l.push_back({IC_RANGE, L("Последно от GPS"), _fix.age_s == 0xFFFFFFFF ? L("няма") : span(_fix.age_s), A_NONE, 0, false});
    l.push_back({IC_CHAT, L("Прати мястото си"), "", A_ROW, D_SEND_ME, false}); l.push_back({IC_FLAG, L("Запази мястото"), "", A_ROW, D_KEEP_ME, false});
    if (!_h.gps()) l.push_back({IC_SUN, L("Включи GPS"), "", A_GPS, 1, false});
  }
  rows(top, l);
}
const char* App::noMapWhy() { return _h.cardBad() ? "microSD не е във FAT32" : "Няма карта на microSD"; }
void App::dMapInfo() {
  int w = _c->w(), top = header(L("За картата"), nullptr), y = top + 8, sk; char b[160];
  _scroll_max = 0;
  MapFile* f = _h.map(); GarminMap* g = _h.garmin();
  auto say = [&](const Font& fn, const char* s, uint16_t c) { while (*s) { int n = wrapLine(fn, s, w - 24, &sk); _c->text(fn, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += fn.height + 1; } y += 6; };
  if (g) { say(F16B, g->name().empty() ? mapName(set.map_file).c_str() : g->name().c_str(), T.ink); say(F14, L("Карта за Garmin. Правата са на автора ѝ, виж неговите условия."), T.ink); if (!g->routable()) say(F14, L("Тя няма данни за маршрути, пътят се търси по нашата."), T.ink); }
  if (f) { uint32_t d = f->date(); snprintf(b, sizeof(b), L("Данни от %d.%02d.%d"), (int)(d % 100), (int)(d / 100 % 100), (int)(d / 10000)); say(F16B, b, T.ink); say(F14, L("© участниците в OpenStreetMap (ODbL), Overture Maps Foundation; височини от SRTM"), T.ink); say(F14, L("Пътищата не са проверени на място. В планината вярвай на маркировката."), T.mu); }
  else if (!g) {
    say(F16B, L(noMapWhy()), T.ink);
    if (_h.cardBad()) { say(F14, L("Новите карти над 32 GB са в друг формат. Форматирай я тук, после копирай картите (.l2m или .img) в папка maps."), T.ink); button(12, _c->h() - 60, w - 24, 48, L("Форматирай"), A_ROW, D_FORMAT, true, F17B); return; }
    if (_h.cardSeen()) {
      say(F14, L("Свали карта направо тук през Wi-Fi или я прати от браузър на компютър или телефон."), T.ink);
      int bw = (w - 30) / 2; button(12, _c->h() - 60, bw, 48, L("Свали"), A_ROW, D_GETMAP, true, F17B); button(18 + bw, _c->h() - 60, bw, 48, L("Качи"), A_ROW, D_WEB, false, F17B);
      return;
    }
    say(F14, L("Копирай картите (.l2m, а за Garmin .img) в папка maps на microSD с FAT32, сложи я и рестартирай."), T.ink); say(F14, L("Без нея виждаш хората, местата си и посоката към тях."), T.mu); }
}

std::string App::mapName(const std::string& f) const { return f.size() > 4 ? f.substr(0, f.size() - 4) : f; }
void App::dMaps() {
  int top = header(L("Карти"), nullptr);
  std::vector<Row> l; GarminMap* g = _h.garmin();
  auto state = [&](bool on) { return std::string(on ? L(_gm_open ? "отварям" : "избрана") : ""); };
  bool bg = !set.own_map[0] || !strcasecmp(set.own_map, "bulgaria.l2m"); _own_row = bg ? L("Нашата, България") : mapName(set.own_map);     // the row keeps a pointer
  l.push_back({IC_MAP, _own_row.c_str(), !_h.map() ? std::string(L("няма я")) : state(!g && !_gm_open), A_MAPFILE, 0, false});
  for (size_t i = 0; i < _maps.size(); i++) {
    bool on = _maps[i] == set.map_file;
    l.push_back({IC_LAYERS, _maps[i].c_str(), on && !g && !_gm_open ? std::string(L("не се отвори")) : state(on), A_MAPFILE, (int)i + 1, on && !g && !_gm_open});
  }
  if (g && g->listing() >= 0) { char b[16]; snprintf(b, sizeof(b), "%d%%", g->listing() / 10); l.push_back({IC_LIST, L("Подреждам имената"), b, A_NONE, 0, false, true}); }
  if (_maps.empty() && !_late) l.push_back({IC_INFO, L("Няма други карти"), L("сложи в maps"), A_NONE, 0, false, true});
  l.push_back({IC_DOWN, L("Свали готова карта"), "", A_ROW, D_GETMAP, false});
  l.push_back({IC_WIFI, L("Качи от компютър"), "", A_ROW, D_WEB, false});
  l.push_back({IC_USB, L("microSD като USB диск"), "", A_ROW, D_USB, false});
  l.push_back({IC_INFO, L("За картата"), "", A_GO, S_MAPINFO, false});
  rows(top, l);
}
bool App::garminUse(const char* name) {
  if (strlen(name) >= sizeof(set.map_file)) return false;
  if (_router.garmin()) { _router.cancel(); if (_mm == MM_WAY) _mm = MM_PLACE; }
  snprintf(set.map_file, sizeof(set.map_file), "%s", name); _h.saveSettings(set);
  _h.garminOpen(""); _view.redraw();
  _gm_open = name[0] ? 1 : 0; _gm_hand = _gm_open;
  return true;
}
void App::garminTick() {
  GarminMap* g = _h.garmin(); uint32_t card = _h.cardSeen();
  if (g != _gm_was || card != _gm_card) {           // another map, or the card was changed: nothing of the old one is used any more
    if (_router.state() == Router::WORKING) { _router.cancel(); _off_at = stamp(); }
    _view.redraw(); _dirty = true; _gm_was = g; _gm_card = card;
    if (_scr == S_MAPS) { _h.garminFiles(_maps); }
  }
  bool here = _on && (_scr == S_MAP || _scr == S_FIND || _scr == S_MAPS || _scr == S_MAPINFO);
  if (!card || !set.map_file[0]) _gm_open = 0;
  else if (!g && !_gm_open && here && _gm_seen != card) _gm_open = 1;
  if (_gm_open && here) {
    if (_gm_open == 1) { _gm_open = 2; _dirty = _anim = true; return; }       // first the screen says it: the opening takes a while
    if (_gm_open == 2) { _gm_open = 3; _anim = true; return; }
    int why = _h.garminOpen(set.map_file);
    static const char* const WHY[] = {"", "Този файл не е карта", "Заключена карта, не се чете", "Карти NT не се четат", "Картата не се чете"};
    _gm_open = 0; _gm_seen = card; _dirty = true;
    if (why) { toast(L(why < 0 ? "Избраната карта я няма" : WHY[std::min(why, 4)])); if (_gm_hand) { set.map_file[0] = 0; _h.saveSettings(set); } }
    _gm_hand = false;
    return;
  }
  bool was = _listing; int at = g ? g->listing() : -1;
  _listing = false;
  if (g && here && !_down && !g->listed() && !(_scr == S_MAP && _view.busy()) && _router.state() != Router::WORKING) { _listing = g->listStep(4); if (_scr != S_MAP && (g->listing() / 10 != at / 10 || _listing != was)) _dirty = true; }
}

void App::mapSend(const Place& p) { std::string t = coords(p.at); if (!p.name.empty()) t = p.name + ": " + t; else t = std::string(L("Място: ")) + t; go(S_CHATS); _fwd = t; _fwd_back = S_MAP; }
void App::mapKeep(const Place& p) {
  if (_saved.size() >= MAX_SAVED) { toast(L("Няма място за още")); return; }
  _keep = p; startEdit(E_PLACE, p.name.c_str(), _scr);
}
void App::savePlaces() { _h.savePlaces(_saved.data(), _saved.size() * sizeof(Saved)); }
void App::keepNamed(const std::string& s) {
  Saved q{}; q.x = _keep.at.x; q.y = _keep.at.y; std::string n = s.substr(0, sizeof(q.name) - 1); while (!n.empty() && n.size() < s.size() && (s[n.size()] & 0xC0) == 0x80) n.pop_back();
  memcpy(q.name, n.c_str(), n.size() + 1); _saved.push_back(q); savePlaces(); toast(L("Записано")); if (_edit_back == S_MAP) { _sel = _keep; _sel.cat = C_SAVED; _sel.name = q.name; }
}

bool App::mapAct(Act a, int arg) {
  switch (a) {
    case A_MAP: return true;
    case A_ZOOM: zoom(arg ? 1 : -1); return true;
    case A_ME: if (!fixNow() && !_me_ok) { if (!_h.gps()) { _h.setGps(true); toast(L("Включих GPS, търси сателити")); } else toast(L("GPS търси сателити")); return true; } _mc = _me; _follow = true; if (_mz < 14) _mz = 15; return true;
    case A_FULL: _full = true; showUi(); return true;
    case A_DETAILS: _grp = 6; _grp_map = true; go(S_GROUP); return true;
    case A_MAPFILE: { std::string n = arg && arg <= (int)_maps.size() ? _maps[arg - 1] : "";
      if (n.size() > 4 && !strcasecmp(n.c_str() + n.size() - 4, ".l2m")) { if (_router.state() == Router::WORKING) _router.cancel(); snprintf(set.own_map, sizeof(set.own_map), "%s", n.c_str()); _h.ownMap(n.c_str()); garminUse(""); _h.garminFiles(_maps); return true; }
      if (n != set.map_file || (arg && !_h.garmin() && !_gm_open))
        garminUse(n.c_str());
      return true; }
    case A_DETAIL: {
      static constexpr uint32_t PLACES = (1u << CATS) - 2;
      uint32_t m = mapOff(); m = arg ? m ^ 1u << arg : m & PLACES ? m & ~PLACES : m | PLACES;
      for (int i = 0; i < 4; i++) set.map_off[i] = m >> 8 * i;
      _h.saveSettings(set); return true;
    }
    case A_CLOSE: if (_mm == MM_LOOK || _mm == MM_NAV) { _full = false; _follow |= _me_ok; return true; }
      showUi(); if (_mm == MM_WAY) { _router.cancel(); _way_ok = false; _mm = MM_PLACE; } else _mm = MM_LOOK; if (_nav) { _mm = MM_NAV; _sel = _goal; _follow = true; } return true;
    case A_WAY: wayAsk((Mode)arg); return true;
    case A_NAV: if (arg) { if (!_h.gps()) { _h.setGps(true); toast(L("Включих GPS, търси сателити")); } _back_way = false; navBegin(); } else ask(L("Да спра ли навигацията?"), L("Спри"), D_NAV_STOP); return true;
    case A_PLACE_SEND: mapSend(_sel); return true;
    case A_PLACE_KEEP:
      if (_sel.cat == C_SAVED) { for (size_t i = 0; i < _saved.size(); i++) if (_saved[i].x == _sel.at.x && _saved[i].y == _sel.at.y) { _saved.erase(_saved.begin() + i); break; } savePlaces(); _sel.cat = C_POINT; toast(L("Изтрито")); }
      else mapKeep(_sel);
      return true;
    case A_NEARBY: nearby(arg); return true;
    case A_PLACE: if (arg < (int)_places.size()) mapShow(_places[arg], _places[arg].cat == C_CITY ? 12 : _places[arg].cat == C_TOWN || _places[arg].cat == C_VILLAGE ? 13 : 15); return true;
    case A_TRACK: if (arg < (int)_files.size()) { if (!readGpx(_files[arg].c_str(), _shown)) { _shown.clear(); toast(L("Не се чете")); return true; } _ask_track = arg; ask(_files[arg] + ": " + L("да те водя ли по този път?"), L("Води ме"), D_FOLLOW); } return true;
    default: return false;
  }
}
bool App::mapDo(Do d) {
  switch (d) {
    case D_TRACK: if (_rec) trackStop(); else { if (!_h.gps()) _h.setGps(true); trackStart(); } return true;
    case D_BACK: wayBack(_track, true); return true;
    case D_HIDE_TRACK: _shown.clear(); return true;
    case D_NAV_STOP: if (_nav) navEnd(); go(S_MAP); return true;
    case D_FOLLOW: { if (!fixNow() && !_me_ok) { toast(L("Още не знам къде си")); go(S_MAP); return true; }        // from the end that is nearer
      bool turn = metresBetween(_me, _shown.back().p) < metresBetween(_me, _shown.front().p); std::vector<WayPoint> t = _shown; wayBack(t, turn); return true; }
    case D_SEND_ME: { Place p; p.at = _me; p.cat = C_POINT; mapSend(p); return true; }
    case D_KEEP_ME: { Place p; p.at = _me; p.cat = C_POINT; mapKeep(p); return true; }
    case D_MAP_WHO: for (auto& q : _ppl) if (q.key == _who && q.has_pos) { Place p; p.cat = C_PERSON; p.prio = q.type; p.name = q.name; p.at = toWorld(q.lat, q.lon); mapShow(p, 14); return true; } toast(L("не казва къде е")); return true;
    default: return false;
  }
}

}  // namespace l2
