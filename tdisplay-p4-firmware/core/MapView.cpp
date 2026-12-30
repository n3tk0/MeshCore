// SPDX-License-Identifier: GPL-3.0-only
#include "MapView.h"
#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

// ---------------------------------------------------------------- what the kinds look like

static constexpr uint32_t AREA_DAY[] = {0xF6F6EE, 0xC9E2B8, 0xDDE8C4, 0xDEDBD2, 0xCFE3DA, 0xE5E1DC, 0xDDEBBD, 0xCFE8C0, 0xA9D3EC, 0xDEDAE2};
static constexpr uint32_t AREA_NIGHT[] = {0x15181C, 0x123A22, 0x252F18, 0x3B342C, 0x134440, 0x362F2A, 0x3E4216, 0x1D4726, 0x0F4675, 0x3A2F52};
struct Look { uint8_t type; uint32_t day, night; float w12, w14, w16; uint8_t on, off; };       // the width at zoom 12, 14 and 16
static const Look LINES[] = {
  {L_CONTOUR, 0xD9C3A2, 0x4F3F22, .8f, .8f, 1, 0, 0}, {L_CONTOUR100, 0xC4A071, 0x86662F, .9f, 1.2f, 1.6f, 0, 0}, {L_STREAM, 0x74B4DB, 0x45A3DE, .9f, 1.3f, 2, 0, 0}, {L_RIVER, 0x6BB0DA, 0x45A3DE, 1.6f, 3, 5, 0, 0},
  {L_CLIFF, 0x6D665C, 0x8A8276, 1, 1.4f, 2, 3, 2}, {L_POWER, 0xB4B0B8, 0x45424A, .8f, .8f, 1, 0, 0}, {L_LIFT, 0x85838F, 0x86869A, .8f, 1, 1.3f, 8, 4}, {L_RAIL, 0x5A5A62, 0x8E8E98, 1.4f, 2, 2.6f, 7, 4}, {L_BORDER, 0xA050A0, 0xB070B0, 2, 2, 2, 10, 5},
  {L_PATH, 0xA03C14, 0xFFA266, 1.2f, 1.6f, 2.2f, 5, 3}, {L_TRACK, 0x8A6236, 0xDDB06A, 1.1f, 1.6f, 2.4f, 10, 3}, {L_FOOTWAY, 0xB08A80, 0xB48C80, 1, 1.2f, 1.8f, 4, 2}, {L_SERVICE, 0xFFFFFF, 0x7C8488, .8f, 1.3f, 3.5f, 0, 0},
  {L_STREET, 0xFFFFFF, 0x98A0A4, 1.1f, 2.2f, 5.5f, 0, 0}, {L_TERTIARY, 0xFFF3B0, 0xD0BE62, 1.8f, 3.4f, 7, 0, 0}, {L_SECONDARY, 0xFBDC7A, 0xE8C04E, 2.4f, 4, 8, 0, 0}, {L_PRIMARY, 0xF5B45C, 0xF29C42, 2.8f, 4.6f, 9, 0, 0}, {L_MOTORWAY, 0xE8835A, 0xF2724A, 3.2f, 5, 10, 0, 0},
  {L_STEPS, 0xA03C14, 0xFFA266, 1.5f, 2.4f, 4, 2, 2}};
static constexpr uint32_t HEIGHT_DAY[] = {0xE9F0DC, 0xE9F0DC, 0xECF1DA, 0xEFF1D7, 0xF1EFD3, 0xF2EBCB, 0xF1E3BE, 0xEEDAB2, 0xE8CFA6, 0xE0C39B, 0xE6DCD0};      // the land by its height, seen from far
static constexpr uint32_t HEIGHT_NIGHT[] = {0x141B18, 0x141B18, 0x171E19, 0x1B211A, 0x20231B, 0x27261C, 0x2E2A1E, 0x352E21, 0x3C3326, 0x44392B, 0x4C4336};
static uint32_t dim(uint32_t c) { return (c >> 16 & 255) * 2 / 5 << 16 | (c >> 8 & 255) * 2 / 5 << 8 | (c & 255) * 2 / 5; }
static const Look* lookOf(uint8_t t) { for (auto& l : LINES) if (l.type == t) return &l; return nullptr; }
static float width(const Look& l, int z) {
  if (z >= 16) return z > 16 ? l.w16 * 1.5f : l.w16;
  if (z >= 14) return l.w14 + (l.w16 - l.w14) * (z - 14) / 2;
  if (z >= 12) return l.w12 + (l.w14 - l.w12) * (z - 12) / 2;
  return std::max(.8f, l.w12 * (z >= 10 ? .75f : .55f));
}

// pass: 0 all but the roads, 1 their edges, 2 the roads
template <class Fr> static bool lineShown(int type, const Fr& f, int pass) {
  bool solid = type >= L_SERVICE && type <= L_MOTORWAY, draw = pass == 0 ? type < L_SERVICE : pass == 1 ? solid : type >= L_SERVICE;
  if (type == L_CONTOUR && f.z == 14) draw = false;         // too many there: only every hundred metres
  if ((type == L_RIVER && f.z < 9) || ((type == L_CONTOUR || type == L_CONTOUR100 || type == L_STREAM) && f.z < 12)) draw = false;
  if (((type == L_CONTOUR || type == L_CONTOUR100) && f.off >> DT_CONTOUR & 1) || (type == L_LIFT && f.off >> DT_LIFT & 1) || (type == L_POWER && f.off >> DT_POWER & 1)) draw = false;
  if (pass == 0 && (type == L_FOOTWAY || type == L_POWER) && f.z < 15) draw = false;
  return draw;
}
static Pen linePen(const Look& l, int z, bool dark, bool edge) {
  Pen p{width(l, z), rgb(dark ? l.night : l.day), l.on, l.off};
  if (edge) { p.w += z >= 14 ? 2 : 1.2f; p.c = rgb(dark ? 0x0C0E0D : l.type == L_SERVICE || l.type == L_STREET ? 0xA9A79F : 0x8C7F66); }
  return p;
}
// the colour of a trail's marks, so that it is seen on our ground
static uint32_t markColor(uint32_t c, bool dark) {
  int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
  if (r > 150 && g > 150 && b < 120) return dark ? 0xFFD83A : 0xE2A800;       // yellow
  if (r > 150 && g < 100) return dark ? 0xFF5A4C : 0xD8231C;                  // red
  if (b > 150 && r < 100) return dark ? 0x5AA2FF : 0x1F5FD0;                  // blue
  if (g > r && g > b) return dark ? 0x45C860 : 0x1E8E3A;                      // green
  if (r < 60 && g < 60 && b < 60) return dark ? 0xC8CCC4 : 0x26282A;
  return dark ? 0xC98A50 : 0x7B4318;                                          // brown
}

struct CatLook { Icon icon; const char* name; uint32_t color; uint8_t zoom; };       // zoom: from where its sign is drawn
static const CatLook CATL[CATS] = {
  {IC_GPS, "Точка", 0x5A5A62, 0}, {IC_HUT, "Хижи и заслони", 0x8C2F1B, 12}, {IC_DROP, "Вода", 0x1C6FB0, 14}, {IC_PEAK, "Върхове", 0x6B4A2B, 12}, {IC_EYE, "Гледки", 0x2E7D46, 14}, {IC_TENT, "Къмпинги", 0x2E7D46, 13},
  {IC_CAVE, "Пещери", 0x4A4038, 14}, {IC_FALL, "Водопади", 0x1C6FB0, 13}, {IC_CHURCH, "Църкви и манастири", 0x6A5470, 15}, {IC_PARKING, "Паркинги", 0x2F5FA8, 16}, {IC_BUS, "Спирки и гари", 0x2F5FA8, 16}, {IC_FUEL, "Бензиностанции", 0x9A5A00, 14},
  {IC_MED, "Аптеки", 0x1E7A4A, 16}, {IC_MED, "Болници", 0xB3261E, 15}, {IC_CART, "Магазини", 0x7A4A8C, 17}, {IC_FOOD, "Храна", 0x9A4A20, 17}, {IC_BED, "Нощувка", 0x7A4A8C, 16}, {IC_SHIELD, "Полиция", 0x2A4A8C, 16}, {IC_STAR, "Забележителности", 0x8A6A1A, 15},
  {IC_PEAK, "Седловини", 0x7A6A5A, 13}, {IC_INFO, "Табели", 0x5A5A62, 16}, {IC_TOWER, "Кули", 0x5A5A62, 15}};
static int labelZoom(uint8_t cat, uint8_t prio, bool named) {       // from where it is shown
  if (cat == C_NONE) return named ? 16 : 99;
  if (cat == C_PEAK && !prio) return 15;
  if (cat == C_WATER && !named) return 15;
  if (cat == C_HUT && prio < 2) return 14;
  return cat < CATS ? CATL[cat].zoom : cat == C_STREET ? 16 : cat == C_QUARTER || cat == C_HAMLET ? 14 : cat == C_VILLAGE || cat == C_LAKE ? 12 : cat == C_TOWN ? (prio ? 9 : 11) : 0;
}
Icon catIcon(uint8_t c) { return c < CATS ? CATL[c].icon : c == C_PERSON ? IC_USER : c == C_SAVED ? IC_FLAG : c == C_LAKE || c == C_RIVER ? IC_DROP : c == C_STREET || c == C_ROAD ? IC_TRAIL : c == C_POINT ? IC_GPS : IC_HOME; }
const char* catName(uint8_t c) {
  if (c < CATS) return CATL[c].name;
  switch (c) { case C_CITY: case C_TOWN: return "град"; case C_VILLAGE: return "село"; case C_HAMLET: return "местност"; case C_QUARTER: return "квартал"; case C_LAKE: return "езеро"; case C_RIVER: return "река"; case C_STREET: return "улица"; case C_ROAD: return "път"; case C_PERSON: return "човек"; case C_SAVED: return "запазено място"; default: return "Точка"; }
}
const char* catOne(uint8_t c) {
  static const char* const ONE[CATS] = {"Точка", "Хижа", "Вода", "Връх", "Гледка", "Къмпинг", "Пещера", "Водопад", "Църква", "Паркинг", "Спирка", "Бензиностанция", "Аптека", "Болница", "Магазин", "Храна", "Нощувка", "Полиция", "Забележителност", "Седловина", "Табела", "Кула"};
  return c < CATS ? ONE[c] : catName(c);
}
uint16_t catColor(uint8_t c, bool dark) { return rgb(c < CATS ? CATL[c].color : dark ? 0x80868A : 0x5A5A62); }

// ---------------------------------------------------------------- lines and areas

// the part of a line inside the box, as shares of its length
static bool inBox(float x0, float y0, float dx, float dy, float a, float b, float c, float d, float& t0, float& t1) {
  t0 = 0; t1 = 1;
  const float p[4] = {-dx, dx, -dy, dy}, q[4] = {x0 - a, c - x0, y0 - b, d - y0};
  for (int i = 0; i < 4; i++) {
    if (p[i] == 0) { if (q[i] < 0) return false; continue; }
    float r = q[i] / p[i];
    if (p[i] < 0) { if (r > t0) t0 = r; } else if (r < t1) t1 = r;
    if (t0 > t1) return false;
  }
  return true;
}
void drawLine(Canvas& c, int bx0, int by0, int bx1, int by1, float x0, float y0, float x1, float y1, const Pen& pen, float& phase) {
  float dx = x1 - x0, dy = y1 - y0, sq = dx * dx + dy * dy, len = pen.on ? sqrtf(sq) : 0, t0, t1, half = pen.w / 2, start = phase;
  if (pen.on) phase = fmodf(phase + len, pen.on + pen.off);
  float m = half + 1;
  if (!inBox(x0, y0, dx, dy, bx0 - m, by0 - m, bx1 + m, by1 + m, t0, t1)) return;
  if (sq < .0001f) return;
  bool flat = fabsf(dx) >= fabsf(dy);
  float ax = flat ? x0 : y0, ay = flat ? y0 : x0, ux = flat ? dx : dy, uy = flat ? dy : dx;       // u: along the longer side
  float a = ax + ux * t0, b = ax + ux * t1, k = uy / ux, h = half * sqrtf(1 + k * k), per = len / fabsf(ux);
  if (a > b) std::swap(a, b);
  int i0 = (int)lroundf(a), i1 = (int)lroundf(b);
  int strong = pen.w < 1 ? (int)(15 * pen.w) : 15;
  if (h < .5f) h = .5f;
  const float turn = pen.on + pen.off;
  auto low = [](float v) { int j = (int)v; return j > v ? j - 1 : j; };           // floorf()
  for (int i = i0; i <= i1; i++) {
    float u = i - ax;
    if (pen.on) { float s = start + fabsf(u) * per; s -= (int)(s / turn) * turn; if (s < 0) s += turn; else if (s >= turn) s -= turn; if (s > pen.on) continue; }   // as fmodf(), which is slow
    float mid = ay + u * k, top = mid - h, bot = mid + h;         // pixel j covers j-.5 .. j+.5
    int j0 = low(top + .5f), j1 = low(bot + .5f);
    for (int j = j0; j <= j1; j++) {
      int al = j > j0 && j < j1 ? strong : (int)((std::min(bot, j + .5f) - std::max(top, j - .5f)) * strong + .5f);      // between the edges it is full
      if (al > 0) { if (flat) c.dot(i, j, pen.c, al); else c.dot(j, i, pen.c, al); }
    }
  }
}

// fills the rings by the even-odd rule: the crossings of every row, then the spans between them
struct Filler {
  struct Cross { int16_t y, x; };
  std::vector<Cross> cr; std::vector<uint32_t> at; std::vector<int16_t> xs;
  int x0, y0, x1, y1, lo = 1 << 30, hi = 0;           // lo..hi: the rows it has
  void edge(float ax, float ay, float bx, float by) {
    if (ay == by) return;
    if (ay > by) { std::swap(ax, bx); std::swap(ay, by); }
    int a = (int)ceilf(ay - .5f), b = (int)ceilf(by - .5f);       // rows whose middle is crossed
    a = std::max(a, y0); b = std::min(b, y1);
    if (a >= b) return;
    lo = std::min(lo, a); hi = std::max(hi, b);
    float k = (bx - ax) / (by - ay), x = ax + (a + .5f - ay) * k;
    for (int y = a; y < b; y++, x += k) cr.push_back({(int16_t)y, (int16_t)(x < x0 ? x0 : x > x1 ? x1 : nearest(x))});
  }
  static int nearest(float x) { int i = (int)x; return x - i >= .5f ? i + 1 : i; }       // of 0 and more
  static void sort(int16_t* a, int n) {                 // two mostly
    if (n > 24) { std::sort(a, a + n); return; }
    for (int i = 1; i < n; i++) { int16_t v = a[i]; int j = i; for (; j && a[j - 1] > v; j--) a[j] = a[j - 1]; a[j] = v; }
  }
  void fill(Canvas& c, uint16_t col) {
    if (cr.empty()) return;
    int n = hi - lo;
    at.assign(n + 2, 0);                                // one ahead: after the filing at[i] is where row i begins
    for (auto& q : cr) at[q.y - lo + 2]++;
    for (int i = 1; i <= n; i++) at[i + 1] += at[i];
    xs.resize(cr.size());
    for (auto& q : cr) xs[at[q.y - lo + 1]++] = q.x;
    for (int i = 0; i < n; i++) {
      sort(xs.data() + at[i], at[i + 1] - at[i]);
      for (uint32_t j = at[i]; j + 1 < at[i + 1]; j += 2) if (xs[j + 1] > xs[j]) c.fill(xs[j], lo + i, xs[j + 1] - xs[j], 1, col);
    }
    cr.clear(); lo = 1 << 30; hi = 0;
  }
};

// ---------------------------------------------------------------- frames

MapView::~MapView() { end(); }
bool MapView::begin() {
  for (auto& p : _px) if (!p) p = (uint16_t*)malloc(LONG * SHORT * 2);
  if (_px[0] && _px[1]) return true;
  end();
  return false;
}
void MapView::end() { for (auto& p : _px) { free(p); p = nullptr; } _have = _work = false; _tile = {}; _lab = {}; _refs = {}; _subs = {}; for (auto& f : _f) { f.placed.clear(); f.names.clear(); f.signs.clear(); } }

void MapView::startBack(Pt centre, int zoom, bool dark, bool tall, uint32_t off) {
  Frame& f = _f[!_front];
  int s = shift(zoom);
  f.c = {(centre.x >> s) * (1 << s), (centre.y >> s) * (1 << s)}; f.z = zoom; f.dark = dark; f.tall = tall; f.off = off; f.placed.clear(); f.names.clear(); f.signs.clear(); f.holes.clear();       // on whole pixels, so that a moved frame fits
  _c.attach(_px[!_front], bw(), bh());
  _c.clear(rgb(dark ? AREA_NIGHT[0] : AREA_DAY[0]));
  _dz = zoom <= 9 ? 8 : zoom <= 11 ? 10 : zoom <= 13 ? 12 : 14;
  int t = 26 - _dz, wx = bw() / 2 * (1 << s), wy = bh() / 2 * (1 << s);
  _tx = (f.c.x - wx) >> t; _ty = (f.c.y - wy) >> t;
  _nx = ((f.c.x + wx - 1) >> t) - _tx + 1; _n = _nx * (((f.c.y + wy - 1) >> t) - _ty + 1);
  _i = 0; _work = true; _failed = 0; _lab.clear(); _pass = P_TILES; _refs.clear(); _subs.clear(); _ri = _held = 0;
}
void MapView::look(Pt c, int zoom, bool dark, bool tall, uint32_t off, int part) {
  if (!ready()) return;
  auto near = [&](const Frame& f) {
    int s = shift(zoom);
    return f.z == zoom && f.dark == dark && f.tall == tall && f.off == off && abs(f.c.x - c.x) >> s <= (tall ? SHORT - SCREEN_SHORT : LONG - SCREEN_LONG) / part && abs(f.c.y - c.y) >> s <= (tall ? LONG - SCREEN_LONG : SHORT - SCREEN_SHORT) / part;
  };
  if (_work ? near(_f[!_front]) : _have && near(_f[_front])) return;
  startBack(c, zoom, dark, tall, off);
}
bool MapView::step(MapFile* f, GarminMap* g) {
  if (!_work) return false;
  const Frame& fr = _f[!_front];
  int sh = shift(fr.z); Pt a(fr.c.x - bw() / 2 * (1 << sh), fr.c.y - bh() / 2 * (1 << sh)), b(a.x + bw() * (1 << sh), a.y + bh() * (1 << sh));
  if (_pass == P_TILES) {
    // from the middle outwards would be nicer, but the rows are what the card reads fastest
    const MapFile::Section* s = f && !(g && g->covers(a, b)) ? f->section(MapFile::MAP, _dz) : nullptr;
    while (s && _i < _n) {
      int x = _tx + _i % _nx, y = _ty + _i / _nx;
      _i++;
      if (!f->tile(*s, x, y, _tile)) { _failed++; return true; }
      if (_tile.empty()) { if (f->bare(*s, x, y)) _f[!_front].holes.push_back({{x * (1 << (26 - _dz)), y * (1 << (26 - _dz))}, 1 << (26 - _dz)}); continue; }
      drawTile(x, y, g);
      return true;
    }
    _pass = g && g->touches(a, b) ? P_READ : P_DONE;
    if (_pass == P_READ) {
      g->sheets([&](Pt p, Pt q) {                   // clean ground under its sheets
        auto cut = [](int v, int m) { return v < 0 ? 0 : v > m ? m : v; };
        int x0 = cut((p.x - a.x) >> sh, bw()), y0 = cut((p.y - a.y) >> sh, bh()), x1 = cut((q.x - a.x + (1 << sh) - 1) >> sh, bw()), y1 = cut((q.y - a.y + (1 << sh) - 1) >> sh, bh());
        if (x1 > x0 && y1 > y0) _c.fill(x0, y0, x1 - x0, y1 - y0, rgb(fr.dark ? AREA_NIGHT[0] : AREA_DAY[0]));
      });
      g->subs(a, b, fr.z, _refs);
      _subs.resize(_refs.size()); _layers = 0;
      return true;
    }
  }
  while (_pass < P_DONE && g) {
    if (_ri >= _refs.size() || (_pass == P_EDGES && fr.z < 12) || (_pass == P_AREAS && !_layers)) {
      _ri = 0;
      if (_pass != P_AREAS || !(_layers &= _layers - 1)) _pass++;       // the next layer
      continue;
    }
    GarminMap::Sub& s = _subs[_ri];
    bool kept = !s.b.empty(), did = false;
    if (_pass == P_READ) {
      if (!g->load(_refs[_ri], s)) _failed++;
      else if (_held + s.b.size() <= KEEP) { _held += s.b.size(); _layers |= areas(*g, s, 0); }
      else { areas(*g, s, 0xFFFFFFFF); s.b = {}; }                    // too much to keep: this one all at once, and read again in the next passes
      did = true;
    } else if (_pass == P_AREAS) did = kept && areas(*g, s, _layers & -_layers);
    else if (kept || g->load(_refs[_ri], s)) { drawSub(*g, s); if (!kept) s.b = {}; did = true; }
    _ri++;
    if (did) return true;
  }
  _refs.clear(); _subs.clear();
  labels();
  _front = !_front; _have = true; _work = false;
  return true;
}

uint32_t MapView::areas(GarminMap& g, const GarminMap::Sub& s, uint32_t layers) {
  const Frame& f = _f[!_front];
  const int sh = shift(f.z), ox = f.c.x - bw() / 2 * (1 << sh), oy = f.c.y - bh() / 2 * (1 << sh); const float k = 1.f / (1 << sh);
  uint32_t have = 0;
  g.each(s, GarminMap::AREA, [&](const GarminMap::Shape& q) { const GarminType& t = g.area(q.type); if (t.what != A_GROUND) have |= 1u << std::min<int>(t.arg, 31); return true; });
  if (!layers || !(have &= layers)) return have;
  Filler fl; fl.x0 = 0; fl.y0 = 0; fl.x1 = bw(); fl.y1 = bh();
  for (int l = 0; l < 32; l++) if (have >> l & 1) g.each(s, GarminMap::AREA, [&](const GarminMap::Shape& q) {
    const GarminType& t = g.area(q.type);
    if (t.what == A_GROUND || std::min<int>(t.arg, 31) != l) return true;
    float x0 = 0, y0 = 0, lx = 0, ly = 0; bool first = true;
    GarminMap::walk(s, q, [&](int lon, int lat, bool) { Pt p = GarminMap::world(lon, lat); float x = (p.x - ox) * k, y = (p.y - oy) * k; if (first) { x0 = x; y0 = y; first = false; } else fl.edge(lx, ly, x, y); lx = x; ly = y; });
    fl.edge(lx, ly, x0, y0);
    fl.fill(_c, rgb(t.what < 10 || t.what == A_LAND ? (f.dark ? AREA_NIGHT : AREA_DAY)[t.what == A_LAND ? 0 : t.what] : t.what >= A_HEIGHT && t.what <= A_HEIGHT + 10 ? (f.dark ? HEIGHT_NIGHT : HEIGHT_DAY)[t.what - A_HEIGHT] : f.dark ? dim(t.color) : t.color));
    return true;
  });
  return have;
}
void MapView::drawSub(GarminMap& g, const GarminMap::Sub& s) {
  const Frame& f = _f[!_front];
  const int sh = shift(f.z), ox = f.c.x - bw() / 2 * (1 << sh), oy = f.c.y - bh() / 2 * (1 << sh); const float k = 1.f / (1 << sh);
  auto px = [&](int lon, int lat, float& x, float& y) { Pt p = GarminMap::world(lon, lat); x = (p.x - ox) * k; y = (p.y - oy) * k; };
  if (_pass == P_NAMES) {
    g.each(s, GarminMap::POINT, [&](const GarminMap::Shape& q) {
      GarminType t = g.point(q.type);
      if (f.z < labelZoom(t.what, t.what == C_PEAK ? 2 : t.arg, true)) return true;      // its name is not looked up then
      Label l{t.what, t.arg, GarminMap::world(q.lon, q.lat), -32768, {}};
      if (l.cat == C_NONE && !(q.label & 0x3FFFFF)) return true;
      Place p; g.place(s.sheet, q, p);
      l.prio = p.prio; l.ele = p.ele; l.name = std::move(p.name);
      addLabel(std::move(l));
      return true;
    });
    if (f.z >= 13) g.each(s, GarminMap::AREA, [&](const GarminMap::Shape& q) {
      if (g.area(q.type).what != A_WATER || !(q.label & 0x3FFFFF)) return true;
      int a = 1 << 30, b = -a, c = a, d = b; GarminMap::walk(s, q, [&](int lon, int lat, bool) { a = std::min(a, lon); b = std::max(b, lon); c = std::min(c, lat); d = std::max(d, lat); });
      Label l{C_LAKE, 0, GarminMap::world(a / 2 + b / 2, c / 2 + d / 2), -32768, g.label(s.sheet, q, GarminMap::AREA)};
      if (!l.name.empty()) addLabel(std::move(l));
      return true;
    });
    int n = 0;
    if (f.z >= 16) g.each(s, GarminMap::LINE, [&](const GarminMap::Shape& q) {       // streets and rivers, each name once
      uint8_t w = g.line(q.type).what;
      if (!(q.label & 0xBFFFFF) || (q.label & 0x800000 ? false : w != L_RIVER && w != L_STREAM && w < L_PATH) || w >= L_MARK || ++n > 200) return n <= 200;
      Label l{C_STREET, 0, {}, -32768, g.label(s.sheet, q, GarminMap::LINE)};
      if (l.name.empty()) return true;
      for (auto& o : _lab) if (o.cat == C_STREET && o.name == l.name) return true;
      int c = 0, i = 0; GarminMap::walk(s, q, [&](int, int, bool) { c++; }); GarminMap::walk(s, q, [&](int lon, int lat, bool) { if (i++ == c / 2) l.at = GarminMap::world(lon, lat); });
      addLabel(std::move(l));
      return true;
    });
    return;
  }
  auto draw = [&](const GarminMap::Shape& q, const Pen& pen, float phase) {
    float lx = 0, ly = 0; bool first = true;
    GarminMap::walk(s, q, [&](int lon, int lat, bool) { float x, y; px(lon, lat, x, y); x -= .5f; y -= .5f; if (!first) drawLine(_c, 0, 0, bw(), bh(), lx, ly, x, y, pen, phase); first = false; lx = x; ly = y; });
  };
  if (_pass == P_MARKS) {
    // the marks of one trail are lines on the same place, one for each colour: they take turns along it
    struct Mark { uint32_t place, color; const uint8_t* bits; int bytes; };
    std::vector<Mark> m;
    auto placeOf = [](const GarminMap::Shape& q) { return (uint32_t)q.lon * 2654435761u ^ (uint32_t)q.lat * 40503u ^ (uint32_t)q.bytes << 20; };
    g.each(s, GarminMap::LINE, [&](const GarminMap::Shape& q) { const GarminType& t = g.line(q.type); if (t.what == L_MARK) { bool old = false; for (auto& o : m) old |= o.place == placeOf(q) && o.color == t.color; if (!old) m.push_back({placeOf(q), t.color, q.bits, q.bytes}); } return true; });
    if (m.empty()) return;
    float w = f.z >= 16 ? 3.4f : f.z >= 14 ? 2.6f : 2;
    g.each(s, GarminMap::LINE, [&](const GarminMap::Shape& q) {
      const GarminType& t = g.line(q.type);
      if (t.what != L_MARK) return true;
      int n = 0, i = -1; for (auto& o : m) if (o.place == placeOf(q)) { if (o.color == t.color && o.bits == q.bits) i = n; n++; }
      if (i < 0) return true;
      if (!i) draw(q, Pen{w + 2, rgb(f.dark ? 0x0C0E0D : 0xFFFFFF), 0, 0}, 0);
      const int on = 9;
      draw(q, Pen{w, rgb(markColor(t.color, f.dark)), n > 1 ? on : 0, on * (n - 1)}, n > 1 ? (float)(on * (n - i) % (on * n)) : 0);
      return true;
    });
    return;
  }
  g.each(s, GarminMap::LINE, [&](const GarminMap::Shape& q) {
    const GarminType& t = g.line(q.type); int type = t.what;
    if (type == L_PLAIN) { if (_pass == P_THIN && f.z >= 13) draw(q, Pen{std::min(3.f, t.arg ? t.arg * .6f : 1.3f), rgb(f.dark ? t.color ? t.color : 0x80868A : t.color), 0, 0}, 0); return true; }
    const Look* l = type && type < L_MARK ? lookOf(type) : nullptr;
    if (l && lineShown(type, f, _pass == P_THIN ? 0 : _pass == P_EDGES ? 1 : 2)) draw(q, linePen(*l, f.z, f.dark, _pass == P_EDGES), 0);
    return true;
  });
}

bool MapView::blank(Pt p) const {
  if (_have) for (auto& o : _f[_front].holes) if (p.x >= o.a.x && p.y >= o.a.y && p.x - o.a.x < o.side && p.y - o.a.y < o.side) return true;
  return false;
}
void MapView::drawTile(int tx, int ty, const GarminMap* over) {
  const Frame& f = _f[!_front];
  int s = shift(f.z), t = 26 - _dz, u = 14 - _dz;                 // a unit in the tile is 1 << u world units
  int ox = f.c.x - bw() / 2 * (1 << s), oy = f.c.y - bh() / 2 * (1 << s);
  float k = (float)(1 << u) / (1 << s), gx = (float)(tx * (1 << t) - ox) / (1 << s), gy = (float)(ty * (1 << t) - oy) / (1 << s);
  int px0 = (int)floorf(gx + .5f), py0 = (int)floorf(gy + .5f), side = 1 << (t - s);
  int x0 = std::max(0, px0), y0 = std::max(0, py0), x1 = std::min(bw(), px0 + side), y1 = std::min(bh(), py0 + side);
  if (x0 >= x1 || y0 >= y1) return;
  Reader r{_tile.data(), _tile.data() + _tile.size()};
  uint32_t la = r.u(), ll = r.u();
  if (la > (uint32_t)(r.e - r.p) || ll > (uint32_t)(r.e - r.p) - la) return;
  const uint8_t *pa = r.p, *pl = pa + la, *pt = pl + ll;
  _c.clip(x0, y0, x1 - x0, y1 - y0);

  Filler fl; fl.x0 = x0; fl.y0 = y0; fl.x1 = x1; fl.y1 = y1;
  Reader a{pa, pl}; int cx = 0, cy = 0, last = 0;
  while (a.more()) {
    int type = *a.p++; uint32_t n = a.u();
    if (!(type & 128) && last) { fl.fill(_c, rgb(last < 10 ? f.dark ? AREA_NIGHT[last] : AREA_DAY[last] : 0)); }
    if (!(type & 128)) last = type;
    float fx = 0, fy = 0, lx = 0, ly = 0;
    for (uint32_t i = 0; i < n && a.more(); i++) {
      cx += a.s(); cy += a.s();
      float x = gx + cx * k, y = gy + cy * k;
      if (i) fl.edge(lx, ly, x, y); else fx = x, fy = y;
      lx = x; ly = y;
    }
    fl.edge(lx, ly, fx, fy);
  }
  if (last) fl.fill(_c, rgb(last < 10 ? f.dark ? AREA_NIGHT[last] : AREA_DAY[last] : 0));

  // roads get a dark edge first, then their colour, so that crossings are open
  struct Road { const uint8_t* p; int x, y; };
  std::vector<Road> roads;                          // found on the first way through: the numbers are read once more only for them
  auto one = [&](Reader& q, int pass) {
    int type = *q.p++; uint32_t n = q.u();
    const Look* l = lookOf(type);
    bool draw = l && lineShown(type, f, pass);
    Pen pen{1, 0, 0, 0};
    if (draw) pen = linePen(*l, f.z, f.dark, pass == 1);
    float lx = 0, ly = 0, phase = 0;
    for (uint32_t i = 0; i < n && q.more(); i++) {
      cx += q.s(); cy += q.s();
      if (!draw) continue;
      float x = gx + cx * k - .5f, y = gy + cy * k - .5f;
      if (i) drawLine(_c, x0, y0, x1, y1, lx, ly, x, y, pen, phase);
      lx = x; ly = y;
    }
  };
  Reader q{pl, pt}; cx = cy = 0;
  while (q.more()) {
    int type = *q.p;
    if (lookOf(type) && (lineShown(type, f, 1) || lineShown(type, f, 2))) roads.push_back({q.p, cx, cy});
    one(q, 0);                                      // all but the roads
  }
  for (int pass = f.z < 12 ? 2 : 1; pass < 3; pass++) for (auto& o : roads) { q.p = o.p; cx = o.x; cy = o.y; one(q, pass); }      // 1 the edges, 2 the roads
  _c.noClip();
  for (const uint8_t* p = pt; p + 9 <= r.e;) {
    int n = p[8];
    if (p + 9 + n > r.e) break;
    Label b{p[0], p[1], {(tx << t) + (int)(rd16(p + 2) << u), (ty << t) + (int)(rd16(p + 4) << u)}, (int16_t)rd16(p + 6), {}};
    if (!over || !over->inside(b.at)) { b.name.assign((const char*)p + 9, n); addLabel(std::move(b)); }
    p += 9 + n;
  }
}

void MapView::addLabel(Label&& b) {
  const Frame& f = _f[!_front];
  if (f.z >= labelZoom(b.cat, b.prio, !b.name.empty()) && _lab.size() < (b.cat == C_PEAK && !b.prio ? 600u : 900u) && !(b.cat < CATS && f.off >> b.cat & 1)) _lab.push_back(std::move(b));
}
static int rank(uint8_t cat, uint8_t prio) {        // who gets the room
  switch (cat) {
    case C_CITY: return 100; case C_TOWN: return 90 + prio; case C_VILLAGE: return 70 + prio; case C_HUT: return 85; case C_PEAK: return prio >= 2 ? 80 : prio ? 62 : 30; case C_WATER: return 60;
    case C_LAKE: case C_CAMP: case C_FALL: case C_CAVE: case C_SADDLE: return 55; case C_HAMLET: case C_QUARTER: return 50; case C_STREET: return 40; case C_HOSPITAL: case C_FUEL: return 38; default: return 20;
  }
}
static void halo(Canvas& c, const Font& f, int x, int y, const char* s, uint16_t ink, uint16_t bg) {
  static const int8_t D[][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, 1}, {1, -1}, {-1, 1}};
  for (auto& d : D) c.text(f, x + d[0], y + d[1], s, bg);
  c.text(f, x, y, s, ink);
}
void MapView::labels() {
  Frame& f = _f[!_front];
  int s = shift(f.z);
  std::stable_sort(_lab.begin(), _lab.end(), [](const Label& a, const Label& b) { return rank(a.cat, a.prio) > rank(b.cat, b.prio); });
  std::vector<Box> used;
  auto room = [&](Box b) { for (auto& u : used) if (b.x0 < u.x1 && b.x1 > u.x0 && b.y0 < u.y1 && b.y1 > u.y0) return false; return true; };
  uint16_t bg = rgb(f.dark ? AREA_NIGHT[0] : 0xFBFBF6), ink = rgb(f.dark ? 0xE4E8E2 : 0x20261F), mu = rgb(f.dark ? 0xAAB2A8 : 0x4A5348), blue = rgb(f.dark ? 0x8CC4EA : 0x1C5F94);
  auto name = [&](const Font& fn, int x, int y, int tw, const std::string& t, uint16_t c, int sx = 0, int sy = 0, int r = 0) { f.names.push_back({(int16_t)x, (int16_t)y, (int16_t)tw, (int16_t)sx, (int16_t)sy, (int16_t)r, &fn, c, t}); };   // names() writes it
  int count = 0;
  for (auto& l : _lab) {
    if (count >= 90) break;
    int x = ((l.at.x - f.c.x) >> s) + bw() / 2, y = ((l.at.y - f.c.y) >> s) + bh() / 2;
    if (x < 2 || y < 2 || x >= bw() - 2 || y >= bh() - 2) continue;
    bool sign = l.cat < CATS;
    const Font& fn = l.cat == C_CITY ? (f.z >= 9 ? F16B : F14B) : l.cat == C_TOWN ? F14B : F13;
    std::string t = l.name;
    if (sign && f.z < CATL[l.cat].zoom + 1) t = l.cat == C_PEAK && l.prio >= 2 ? l.name : "";
    if ((l.cat == C_PEAK || l.cat == C_SADDLE) && l.ele > 0 && f.z >= 13) { if (!t.empty()) t += " "; t += std::to_string(l.ele); }
    int tw = t.empty() ? 0 : Canvas::textW(fn, t.c_str());
    if (tw > 150) { while (tw > 150 && !t.empty()) { dropSign(t); tw = Canvas::textW(fn, t.c_str()) + 8; } t += "…"; }
    if (!sign) {
      Box b{(int16_t)(x - tw / 2 - 3), (int16_t)(y - 9), (int16_t)(x + tw / 2 + 3), (int16_t)(y + 9)};
      if (!tw || b.x0 < 0 || b.x1 > bw() || !room(b)) continue;
      used.push_back(b); name(fn, x - tw / 2, y - 8, tw, t, l.cat == C_LAKE ? blue : l.cat == C_STREET || l.cat == C_HAMLET || l.cat == C_QUARTER ? mu : ink);
    } else {
      bool big = l.cat != C_PEAK && l.cat != C_SADDLE;            // a disc with a picture, or a small triangle
      int r = big ? 9 : 5;
      Box b{(int16_t)(x - r - 1), (int16_t)(y - r - 1), (int16_t)(x + r + 1), (int16_t)(y + r + 1)};
      if (!room(b)) continue;
      used.push_back(b); f.signs.push_back(b);
      uint16_t col = catColor(l.cat, f.dark);
      if (big) { _c.round(x - 10, y - 10, 20, 20, 10, bg); _c.round(x - 9, y - 9, 18, 18, 9, col); _c.icon(CATL[l.cat].icon, x - 8, y - 8, 16, rgb(0xFFFFFF)); }
      else { uint16_t c = rgb(f.dark ? 0xD8B48C : CATL[l.cat].color); for (int j = 0; j < 8; j++) _c.fill(x - j / 2 - 1, y - 5 + j, j / 2 * 2 + 2, 1, c); }
      if (tw) {
        Box right{(int16_t)(x + r + 2), (int16_t)(y - 8), (int16_t)(x + r + 6 + tw), (int16_t)(y + 9)}, under{(int16_t)(x - tw / 2 - 2), (int16_t)(y + r + 1), (int16_t)(x + tw / 2 + 2), (int16_t)(y + r + 17)};
        if (right.x1 <= bw() && room(right)) { used.push_back(right); name(fn, x + r + 4, y - 8, tw, t, ink, x, y, r); }
        else if (under.x0 >= 0 && under.x1 <= bw() && under.y1 <= bh() && room(under)) { used.push_back(under); name(fn, x - tw / 2, y + r + 1, tw, t, ink, x, y, r); }
      }
    }
    count++;
    f.placed.push_back(l);
  }
  _lab.clear();
}

void MapView::show(Canvas& c, int x, int y, int w, int h, Pt centre, int zoom, uint16_t bg) {
  c.clip(x, y, w, h);
  if (!_have) { c.fill(x, y, w, h, bg); c.noClip(); return; }
  const Frame& f = _f[_front];
  int fw = f.tall ? SHORT : LONG, fh = f.tall ? LONG : SHORT, s = shift(zoom), fs = shift(f.z);
  const uint16_t* px = _px[_front];
  // the world place of each screen pixel, and with it the pixel of the frame
  int wx = centre.x - (w / 2) * (1 << s), wy = centre.y - (h / 2) * (1 << s), ox = f.c.x - fw / 2 * (1 << fs), oy = f.c.y - fh / 2 * (1 << fs);
  // the map is made in points; each one becomes K x K pixels of the panel
  uint16_t* to = c.pixels(); const int pw = c.physW();
  for (int j = 0; j < h; j++) {
    int fy = (wy + j * (1 << s) - oy) >> fs;
    uint16_t* d = to + (y + j) * K * pw + x * K;
    const uint16_t* row = fy < 0 || fy >= fh ? nullptr : px + fy * fw;
    for (int i = 0; i < w; i++) {
      int fx = s == fs ? ((wx - ox) >> fs) + i : (wx + i * (1 << s) - ox) >> fs;
      uint16_t v = !row || fx < 0 || fx >= fw ? bg : row[fx];
      for (int q = 0; q < K; q++) d[i * K + q] = v;
    }
    for (int r = 1; r < K; r++) memcpy(d + r * pw, d, w * K * 2);
  }
  c.noClip();
}
// The names are not in the picture of the map but written over it each time: the ones under a button or a pin are left out
// whole, instead of showing half a word, unless they fit on another side of their sign.
void MapView::names(Canvas& c, int w, int h, Pt centre, int zoom, const std::vector<Box>& avoid) const {
  if (!_have) return;
  const Frame& f = _f[_front];
  int fw = f.tall ? SHORT : LONG, fh = f.tall ? LONG : SHORT, s = shift(zoom), fs = shift(f.z);
  if (s > fs) return;                               // the frame before, made smaller: they would lie on each other
  uint16_t bg = rgb(f.dark ? AREA_NIGHT[0] : 0xFBFBF6);
  int dx = f.c.x - fw / 2 * (1 << fs) - (centre.x - (w / 2) * (1 << s)), dy = f.c.y - fh / 2 * (1 << fs) - (centre.y - (h / 2) * (1 << s));
  int over = c.overflows;                           // a name that runs off the edge of a map is not a mistake
  auto X = [&](int x) { return (dx + x * (1 << fs)) >> s; };
  auto Y = [&](int y) { return (dy + y * (1 << fs)) >> s; };
  auto hits = [](const Box& a, const Box& b) { return a.x0 < b.x1 && a.x1 > b.x0 && a.y0 < b.y1 && a.y1 > b.y0; };
  auto at = [](int x, int y, int tw) { return Box{(int16_t)x, (int16_t)y, (int16_t)(x + tw), (int16_t)(y + 16)}; };
  std::vector<Box> put; std::vector<const Name*> moved;
  auto clear = [&](const Box& q) { for (auto& b : avoid) if (hits(q, b)) return false; return true; };
  auto write = [&](const Name& n, const Box& q) { put.push_back(q); halo(c, *n.f, q.x0, q.y0, n.s.c_str(), n.ink, bg); };
  for (auto& n : f.names) {
    Box q = at(X(n.x + n.w / 2) - n.w / 2, Y(n.y + 8) - 8, n.w);
    if (q.x1 < 0 || q.x0 > w || q.y1 < 0 || q.y0 > h) continue;
    if (clear(q)) write(n, q); else if (n.r) moved.push_back(&n);
  }
  for (const Name* n : moved) {
    int x = X(n->sx), y = Y(n->sy);
    const Box side[] = {at(x + n->r + 4, y - 8, n->w), at(x - n->r - 4 - n->w, y - 8, n->w), at(x - n->w / 2, y + n->r + 1, n->w), at(x - n->w / 2, y - n->r - 17, n->w)};
    for (auto& q : side) {
      bool ok = q.x0 >= 0 && q.x1 <= w && q.y0 >= 0 && q.y1 <= h && clear(q);
      for (size_t i = 0; ok && i < put.size(); i++) ok = !hits(q, put[i]);
      for (size_t i = 0; ok && i < f.signs.size(); i++) { const Box& g = f.signs[i]; int gx = X((g.x0 + g.x1) / 2), gy = Y((g.y0 + g.y1) / 2), r = (g.x1 - g.x0) / 2 - 1; ok = !hits(q, Box{(int16_t)(gx - r), (int16_t)(gy - r), (int16_t)(gx + r), (int16_t)(gy + r)}); }
      if (ok) { write(*n, q); break; }
    }
  }
  c.overflows = over;
}
bool MapView::pick(Pt at, int zoom, Place& out) const {
  if (!_have || _f[_front].z != zoom) return false;
  int s = shift(zoom), best = 16 * 16;
  bool got = false;
  for (auto& l : _f[_front].placed) {
    if (l.cat == C_STREET) continue;
    int dx = (l.at.x - at.x) >> s, dy = (l.at.y - at.y) >> s;
    if (abs(dx) > 20 || abs(dy) > 20) continue;
    int d = dx * dx + dy * dy;
    if (d < best) { best = d; got = true; out = Place(); out.cat = l.cat; out.prio = l.prio; out.at = l.at; out.ele = l.ele; out.name = l.name; }
  }
  return got;
}

}  // namespace l2
