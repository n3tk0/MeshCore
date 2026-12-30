// SPDX-License-Identifier: GPL-3.0-only
#include "Router.h"
#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

static constexpr int HEAD = 12, NODE = 16, EDGE = 12, EXTRA = 6;
static constexpr uint32_t DONE_BIT = 0x80000000;
static constexpr uint8_t CACHE = 64;
static constexpr float FASTEST[] = {1.34f, 6.f, 30.f};             // m/s, for the estimate of what is left

Router::Entry* Router::slot(uint32_t id) {
  uint32_t h = id * 2654435761u >> 15;
  while (_tab[h].id != NONE && _tab[h].id != id) h = (h + 1) & (SLOTS - 1);
  return &_tab[h];
}
void Router::release() { if (_g) _g->wayEnd(); _ge = {}; free(_tab); _tab = nullptr; _heap = {}; _tiles = {}; _s = End(); _e = End(); }

const std::vector<uint8_t>* Router::load(uint32_t id) {
  uint32_t key = id >> 16;
  Tile* old = nullptr; size_t bytes = 0;
  for (auto& t : _tiles) {
    if (t.key == key && (t.full || !_full)) { t.used = ++_tick; return &t.b; }
    if (t.key == key) { t.key = NONE; t.used = 0; }
    bytes += t.b.size();
    if (!old || t.used < old->used) old = &t;
  }
  while (bytes > cache_bytes) {                     // the oldest go first
    Tile* o = nullptr;
    for (auto& t : _tiles) if (!t.b.empty() && (!o || t.used < o->used)) o = &t;
    if (!o) break;
    bytes -= o->b.size(); o->b = {}; o->key = NONE; o->used = 0; old = o;
  }
  if (_tiles.size() < CACHE) { _tiles.emplace_back(); old = &_tiles.back(); }
  bool coarse = key >= 65000; const MapFile::Section& s = coarse ? *_coarse : *_fine;
  uint32_t k = coarse ? key - 65000 : key;
  old->key = NONE;
  if (!_f->tile(s, s.x + k % s.nx, s.y + k / s.nx, old->b, !_full)) { _why = W_CARD; return nullptr; }
  auto& b = old->b;
  if (b.size() < HEAD || rd32(&b[4]) > b.size() || (_full && rd32(&b[8]) > b.size()) || HEAD + rd16(&b[0]) * NODE + rd32(&b[4]) * EDGE + (_full ? rd32(&b[4]) * EXTRA + rd32(&b[8]) + rd16(&b[2]) * 4 + 4 : 0) > b.size()) b.assign(HEAD + 4, 0);
  _read += b.size(); old->key = key; old->full = _full; old->used = ++_tick;
  return &b;
}
bool Router::node(uint32_t id, Node& n, const std::vector<uint8_t>*& t) {
  if (_g) { t = &_none; int bad = _g->failed(); uint32_t was = _g->looked(); bool ok = _g->node(id, n, _ge); _read += _g->looked() - was; if (_g->failed() > bad) _why = W_CARD; return ok; }
  t = load(id);
  uint32_t i = id & 0xFFFF;
  if (!t || i >= rd16(&(*t)[0])) return false;
  const uint8_t* p = &(*t)[HEAD + i * NODE];
  bool coarse = id >= COARSE; const MapFile::Section& s = coarse ? *_coarse : *_fine;
  uint32_t k = (id >> 16) - (coarse ? 65000 : 0); int sh = 26 - s.z;
  n.adj = rd32(p); n.other = rd32(p + 4); n.p.x = ((s.x + k % s.nx) << sh) + rd16(p + 8); n.p.y = ((s.y + k / s.nx) << sh) + rd16(p + 10); n.ele = (int16_t)rd16(p + 12); n.n = rd16(p + 14);
  if (!coarse && n.other != NONE) n.other += COARSE;
  uint32_t edges = rd32(&(*t)[4]);
  if (n.n > (int)edges || n.adj > edges - n.n) n.n = 0;
  return true;
}
void Router::edge(const std::vector<uint8_t>& t, uint32_t i, Edge& e) const {
  if (_g) { e = _ge[i]; return; }
  const uint8_t* p = &t[HEAD + rd16(&t[0]) * NODE + i * EDGE];
  e.to = rd32(p); e.len = rd16(p + 4); e.cls = std::min(p[6] & 31, 14); e.rough = p[6] >> 5; e.flags = p[7]; e.speed = p[8]; e.up = p[9] | (p[11] & 15) << 8; e.down = p[10] | (p[11] >> 4) << 8; e.name = 0; e.geom = NONE;
  uint32_t x = HEAD + rd16(&t[0]) * NODE + rd32(&t[4]) * EDGE + i * EXTRA;
  if (_full && x + EXTRA <= t.size()) { e.name = rd16(&t[x]); e.geom = rd32(&t[x + 2]); }
}
std::string Router::name(const std::vector<uint8_t>& t, const Edge& e) const {
  if (_g) return _g->road(e.geom);
  int i = e.name;
  uint32_t n = rd16(&t[2]), o = HEAD + rd16(&t[0]) * NODE + rd32(&t[4]) * (EDGE + EXTRA) + rd32(&t[8]);
  if (i <= 0 || (uint32_t)i >= n) return "";
  uint32_t a = o + (n + 1) * 4 + rd32(&t[o + i * 4]), b = o + (n + 1) * 4 + rd32(&t[o + i * 4 + 4]);
  return b > t.size() || a > b || b - a > 60 ? "" : std::string((const char*)&t[a], b - a);
}

// classes: 0 motorway, 1 trunk, 2 primary, 3 secondary, 4 tertiary, 5 small road, 6 street, 7 living street, 8 service, 9 pedestrian, 10 cycleway, 11 footway, 12 track, 13 path, 14 steps
uint32_t Router::cost(const Edge& e, bool real, int up, int down) const {
  if (!(e.flags & 1 << _mode)) return NONE;
  float v, c = 1, climb = 0;                        // m/s; how much we would rather not; seconds for the climb
  if (_mode == M_FOOT) {
    static const float LIKE[] = {4, 3, 2, 1.6f, 1.25f, 1.1f, 1.05f, 1, 1.05f, 1, 1.05f, 1, 1, 1, 1.05f};
    v = e.cls == 14 ? .7f : e.rough ? 1.2f : 1.34f; c = LIKE[e.cls]; climb = up * 5.5f + down * (down * 5 > (int)e.len ? 2.f : 0);
  } else if (_mode == M_BIKE) {
    static const float KMH[] = {18, 18, 18, 18, 18, 18, 17, 14, 14, 8, 17, 9, 12, 7, 2.5f}, LIKE[] = {5, 4, 1.9f, 1.4f, 1.1f, 1, 1.05f, 1, 1.1f, 1.1f, .95f, 1.15f, 1.1f, 1.4f, 2};
    v = KMH[e.cls] / 3.6f; if (e.rough == 1 && e.cls < 12) v *= .7f;
    c = LIKE[e.cls]; climb = up * 5.f; if (down * 25 > (int)e.len && e.cls < 12) v *= 1.3f;
  } else {
    float k = e.speed * (e.cls <= 1 ? .92f : e.cls <= 4 ? .8f : .7f);
    if (e.rough == 1) k = std::min(k, 22.f);
    if (e.cls == 12) k = std::min(k, 14.f);
    v = k / 3.6f; if (v < 1) v = 1;
    c = e.cls == 12 ? 1.6f : e.cls >= 8 ? 1.2f : 1;
  }
  float s = (e.len / v + climb) * 10;
  if (!real) s *= c;
  return s < 1 ? 1 : (uint32_t)s;
}
uint32_t Router::rest(Pt p) const { float dx = p.x - _to.x, dy = p.y - _to.y; return (uint32_t)(sqrtf(dx * dx + dy * dy) * _scale * 10 / FASTEST[_mode] * (_mode == M_BIKE ? .95f : 1) * _pull); }

bool Router::shape(const std::vector<uint8_t>& t, const Edge& e, Pt from, Pt to, std::vector<Pt>& out) {
  if (_g) return _g->shape(e, from, to, out);
  uint32_t o = HEAD + rd16(&t[0]) * NODE + rd32(&t[4]) * (EDGE + EXTRA), n = rd32(&t[8]);
  out.clear();
  bool back = e.flags & 8;
  Pt p = back ? to : from;
  out.push_back(p);
  if (e.geom < n) {
    Reader r{&t[o + e.geom], &t[o] + n};
    uint32_t k = r.u();
    if (k > 20000) return false;
    for (uint32_t i = 0; i < k && r.more(); i++) { p.x += r.s(); p.y += r.s(); out.push_back(p); }
  }
  out.push_back(back ? from : to);
  if (back) std::reverse(out.begin(), out.end());
  return true;
}

// ---------------------------------------------------------------- the ends

bool Router::snap(Pt p, bool leaving, End& best) {
  best = End();
  if (_g) {
    GarminMap::Snap s; int bad = _g->failed();
    if (!_g->snap(p, _mode, s)) { if (_g->failed() > bad) _why = W_CARD; return false; }
    best.a = s.a; best.b = s.b; best.at = s.at; best.off = s.off; best.along = s.along; best.len = (uint32_t)(s.len + .5f); best.shape = std::move(s.shape);
    float share = std::min(1.f, s.along / std::max(1.f, s.len)); Edge f = s.fwd, b = s.bwd; f.flags = b.flags = 7;
    uint32_t c1 = cost(f, false, 0, 0), c2 = cost(b, false, 0, 0);
    best.to_a = (leaving ? s.can_bwd : s.can_fwd) ? (uint32_t)((leaving ? c2 : c1) * share) + 1 : NONE;
    best.to_b = (leaving ? s.can_fwd : s.can_bwd) ? (uint32_t)((leaving ? c1 : c2) * (1 - share)) + 1 : NONE;
    return true;
  }
  float bd = 1e18f, unit = unitMetres(p.y);
  int tx = p.x >> 12, ty = p.y >> 12;
  std::vector<Pt> pts;
  for (int ring = 0; ring < 5; ring++) {
    if (ring) {                                     // the edge of what has been looked at
      int fx = p.x & 4095, fy = p.y & 4095; float in = std::min(std::min(fx, 4095 - fx), std::min(fy, 4095 - fy)) + (ring - 1) * 4096.f;
      if (bd <= in * in) break;
    }
    for (int j = -ring; j <= ring; j++) for (int i = -ring; i <= ring; i++) {
      if (std::max(abs(i), abs(j)) != ring) continue;
      int cx = tx + i - _fine->x, cy = ty + j - _fine->y;
      if (cx < 0 || cy < 0 || cx >= (int)_fine->nx || cy >= (int)_fine->ny) continue;
      uint32_t base = (uint32_t)(cy * _fine->nx + cx) << 16;
      const std::vector<uint8_t>* t = load(base);
      if (!t) return false;
      int nn = rd16(&(*t)[0]);
      for (int k = 0; k < nn; k++) {
        Node a; const std::vector<uint8_t>* ta;
        if (!node(base + k, a, ta)) continue;
        for (int q = 0; q < a.n; q++) {
          Edge e; edge(*ta, a.adj + q, e);
          if (e.to < base + k && e.to >> 16 == base >> 16) continue;          // seen from its other end
          if (!(e.flags & 1 << _mode)) { if (e.to >> 16 != base >> 16) continue; }
          // the other end: read from the node table when it is in this tile, else worked out from the shape
          Pt z;
          if (e.to >> 16 == base >> 16) { const uint8_t* r = &(*ta)[HEAD + (e.to & 0xFFFF) * NODE]; if ((int)(e.to & 0xFFFF) >= nn) continue; z = {((tx + i) << 12) + (int)rd16(r + 8), ((ty + j) << 12) + (int)rd16(r + 10)}; }
          else {
            float far = sqrtf(bd) + e.len / unit;   // cannot come nearer than this: skip without loading the next tile
            float dx = a.p.x - p.x, dy = a.p.y - p.y; if (dx * dx + dy * dy > far * far) continue;
            Node b; const std::vector<uint8_t>* tb; bool ok = node(e.to, b, tb); ta = load(base);
            if (!ta) return false;
            if (!ok) continue;
            z = b.p;
          }
          { float far = sqrtf(bd) + e.len / unit, dx = a.p.x - p.x, dy = a.p.y - p.y; if (dx * dx + dy * dy > far * far) continue; }
          if (!shape(*ta, e, a.p, z, pts)) continue;
          float run = 0;
          for (size_t m = 1; m < pts.size(); m++) {
            float ux = pts[m].x - pts[m - 1].x, uy = pts[m].y - pts[m - 1].y, l2 = ux * ux + uy * uy, len = sqrtf(l2);
            float s = l2 ? ((float)(p.x - pts[m - 1].x) * ux + (float)(p.y - pts[m - 1].y) * uy) / l2 : 0; s = s < 0 ? 0 : s > 1 ? 1 : s;
            float ex = pts[m - 1].x + ux * s - p.x, ey = pts[m - 1].y + uy * s - p.y, d = ex * ex + ey * ey;
            if (d < bd) {
              // allowed in the direction we need? the edge back is the same road
              Edge r = e; bool fwd = e.flags & 1 << _mode, bwd = false;
              if (e.to >> 16 == base >> 16) { const uint8_t* rn = &(*ta)[HEAD + (e.to & 0xFFFF) * NODE]; uint32_t ad = rd32(rn), cnt = rd16(rn + 14); for (uint32_t w = 0; w < cnt && ad + w < rd32(&(*ta)[4]); w++) { edge(*ta, ad + w, r); if (r.to == base + k && r.len == e.len && r.flags & 1 << _mode) { bwd = true; break; } } }
              else bwd = _mode == M_FOOT || e.cls > 0;
              if (!fwd && !bwd) continue;
              bd = d; best.a = base + k; best.b = e.to; best.at = {(int)(p.x + ex), (int)(p.y + ey)}; best.along = (run + len * s) * unit; best.len = e.len; best.off = sqrtf(d) * unit; best.shape = pts;
              float share = std::min(1.f, best.along / std::max<float>(1, e.len));
              Edge f = e; f.flags = 7;
              uint32_t c1 = cost(f, false, e.up, e.down), c2 = cost(f, false, e.down, e.up);
              // leaving: from the point to a goes against the edge, to b along it; arriving: from a along it, from b against it
              best.to_a = (leaving ? bwd : fwd) ? (uint32_t)((leaving ? c2 : c1) * share) + 1 : NONE;
              best.to_b = (leaving ? fwd : bwd) ? (uint32_t)((leaving ? c1 : c2) * (1 - share)) + 1 : NONE;
            }
            run += len;
          }
        }
      }
    }
  }
  return best.a != NONE;
}

// ---------------------------------------------------------------- the search

void Router::start(GarminMap* g, Pt from, Pt to, Mode m) {
  release(); _g = g; _f = nullptr;
  prepare(from, to, m);
  if (m == M_STRAIGHT || !g->wayBegin(cache_bytes)) { _state = FAILED; _why = W_CARD; }
}
void Router::start(MapFile* f, Pt from, Pt to, Mode m) {
  release(); _g = nullptr; _f = f;
  prepare(from, to, m);
  _fine = f->section(MapFile::ROAD, 14); _coarse = f->section(MapFile::MAIN, 10);
  if (_fine && _coarse) { _sec[0] = *_fine; _sec[1] = *_coarse; _fine = &_sec[0]; _coarse = &_sec[1]; }
  if (!f->ok() || !_fine || !_coarse || m == M_STRAIGHT) { _state = FAILED; _why = W_CARD; }
}
void Router::prepare(Pt from, Pt to, Mode m) {
  way.clear(); _tiles.reserve(CACHE); _read = 0; _full = true; _pull = m == M_CAR ? 1.15f : 1.25f;      // a little too sure of itself: a third of the work, a way a few percent longer at worst
  _from = from; _to = to; _mode = m; _why = W_NONE; _phase = 0; _try = 0; _looked = 0; _state = WORKING; _scale = unitMetres(from.y / 2 + to.y / 2) * .998f;
}
int Router::progress() const { return _state == DONE ? 100 : _phase < 3 || !_h0 ? 5 : std::max(5, std::min(99, 100 - (int)((uint64_t)_hmin * 95 / _h0))); }

bool Router::begin() {
  if (!_tab) _tab = (Entry*)malloc(SLOTS * sizeof(Entry));
  if (!_tab) { _why = W_MEMORY; return false; }
  memset(_tab, 0xFF, SLOTS * sizeof(Entry));
  _heap.clear(); _count = 0; _best = _last = NONE; _same = false;
  float d = metresBetween(_from, _to);
  static const float WHOLE[] = {14000, 6000, 3000}, NEAR[] = {4000, 2000, 1300};       // metres: all roads for a way so short; all roads this near to its ends
  _full = true;
  _use_coarse = d > WHOLE[_mode] || _try;
  _far = _mode == M_CAR ? (_try < 2 ? 3 : 5) : _mode == M_BIKE ? (_try < 1 ? 5 : 12) : 14;
  _near = NEAR[_mode] * (_try == 1 ? 3 : _try == 2 ? 9 : _try == 3 ? .5f : 1) / _scale;
  _h0 = _hmin = std::max<uint32_t>(1, rest(_s.at));
  const std::vector<uint8_t>* t; Node n;
  _full = false;
  if (_s.to_a != NONE && node(_s.a, n, t)) relax(_s.a, _s.to_a, NONE, rest(n.p));
  if (_s.to_b != NONE && node(_s.b, n, t)) relax(_s.b, _s.to_b, NONE, rest(n.p));
  // both ends on one piece of road
  if ((_s.a == _e.a && _s.b == _e.b) || (_s.a == _e.b && _s.b == _e.a)) {
    float ea = _s.a == _e.a ? _e.along : _s.len - _e.along; bool fwd = ea >= _s.along;
    if (_s.len == _e.len && (fwd ? _s.to_b : _s.to_a) != NONE) { _same = true; return true; }
  }
  return true;
}
void Router::relax(uint32_t id, uint32_t g, uint32_t from, uint32_t left) {
  Entry* e = slot(id);
  if (e->id == NONE) { if (_count >= MOST) return; _count++; e->id = id; e->g = 0x7FFFFFFF; }
  if (e->g & DONE_BIT || g >= e->g) return;
  e->g = g; e->from = from;
  _heap.push_back({g + left, (uint32_t)(e - _tab)});
  std::push_heap(_heap.begin(), _heap.end(), [](const Open& a, const Open& b) { return a.f > b.f; });
}
void Router::expand(uint32_t s) {
  uint32_t id = _tab[s].id, g = _tab[s].g;
  _tab[s].g |= DONE_BIT; _looked++;
  Node n; const std::vector<uint8_t>* t;
  if (!node(id, n, t)) return;
  bool main = coarse(id);
  if (id == _e.a && _e.to_a != NONE && g + _e.to_a < _best) { _best = g + _e.to_a; _last = id; }
  if (id == _e.b && _e.to_b != NONE && g + _e.to_b < _best) { _best = g + _e.to_b; _last = id; }
  uint32_t h = rest(n.p); if (h < _hmin) _hmin = h;
  auto near = [&](Pt a) { auto in = [&](Pt b) { float dx = a.x - b.x, dy = a.y - b.y; return dx * dx + dy * dy < _near * _near; }; return in(_s.at) || in(_e.at); };
  bool all = main || !_use_coarse || near(n.p);
  if (n.other != NONE && _use_coarse && (!main || near(n.p))) relax(n.other, g, id, h);
  if (!all && !_g) return;
  const int mask = main ? 0xFFFF : 0xFFF;
  for (int i = 0; i < n.n; i++) {
    Edge e; edge(*t, n.adj + i, e);
    if (main) e.to += COARSE;
    if (!all && e.cls > _far && e.geom != NONE) continue;           // far from both ends only the bigger roads
    uint32_t c = cost(e, false, e.up, e.down);
    if (c == NONE) continue;
    Entry* q = slot(e.to);
    if (q->id != NONE && (q->g & DONE_BIT || g + c >= q->g)) continue;
    // the place of the other end gives the estimate; in another tile it is not read for that: it can be nearer by the length of the road at most
    uint32_t left = 0;
    if (!_g && e.to >> 16 == id >> 16) { const uint8_t* r = &(*t)[HEAD + (e.to & 0xFFFF) * NODE]; if ((e.to & 0xFFFF) >= rd16(&(*t)[0])) continue; Pt o = {(int)(n.p.x & ~mask) + (int)rd16(r + 8), (int)(n.p.y & ~mask) + (int)rd16(r + 10)}; left = rest(o); }
    else { uint32_t by = (uint32_t)(e.len * 10 / FASTEST[_mode] * _pull); left = h > by ? h - by : 0; }
    relax(e.to, g + c, id, left);
  }
}
Router::State Router::step(int nodes) {
  if (_state != WORKING) return _state;
  auto fail = [&](Why w) { if (_why == W_NONE) _why = w; release(); return _state = FAILED; };
  switch (_phase) {
    case 0: if (!snap(_from, true, _s)) return fail(W_NO_ROAD_HERE); _phase = 1; return _state;
    case 1: if (!snap(_to, false, _e)) return fail(W_NO_ROAD_THERE); _phase = 2; return _state;
    case 2: if (!begin()) return fail(W_MEMORY); _phase = _same ? 4 : 3; return _state;
    case 3:
      for (; nodes > 0; nodes--) {
        if (_why == W_CARD) return fail(W_CARD);
        if (_read > (_g ? MAX_READ * 3 : MAX_READ)) return fail(W_NO_WAY);      // minutes from the card already: a place that no road of this kind reaches
        if (_heap.empty() || _heap.front().f >= _best) { _phase = 4; break; }
        std::pop_heap(_heap.begin(), _heap.end(), [](const Open& a, const Open& b) { return a.f > b.f; });
        uint32_t s = _heap.back().slot; _heap.pop_back();
        if (_tab[s].g & DONE_BIT) { nodes++; continue; }
        expand(s);
      }
      if (_phase == 4 && _best == NONE) {           // nothing found: look at more small roads, or at fewer when the table was full
        bool full = _count >= MOST;
        if (_try >= 3 || (!full && (!_use_coarse || _try == 2))) return fail(full ? W_MEMORY : W_NO_WAY);
        _try = full ? 3 : _try + 1;
        _phase = 2;
      }
      return _state;
    default:
      if (!build()) return fail(W_CARD);
      if (_g && _mode != M_CAR && heights) climb(*heights);
      release();
      return _state = DONE;
  }
}

// ---------------------------------------------------------------- the way as points and turns

// a Garmin map tells no heights: they come from the crossings of ours along the same way
void Router::climb(MapFile& f) {
  const MapFile::Section* s = f.section(MapFile::ROAD, 14);
  if (!s || way.pts.empty()) return;
  struct High { Pt p; int ele; };
  std::vector<High> near; std::vector<uint8_t> b; int kx = -1, ky = -1, last = -32768, up = 0, down = 0; uint32_t next = 0;
  for (auto& q : way.pts) {
    if (q.m < next && &q != &way.pts.back()) continue;
    next = q.m + 60;
    int cx = q.p.x >> 12, cy = q.p.y >> 12;
    if (cx != kx || cy != ky) {
      kx = cx; ky = cy; near.clear();
      if (!f.tile(*s, cx, cy, b, true)) return;
      if (b.size() >= HEAD) for (uint32_t i = 0; i < rd16(&b[0]) && HEAD + (i + 1) * NODE <= b.size(); i++) { const uint8_t* n = &b[HEAD + i * NODE]; int e = (int16_t)rd16(n + 12); if (e > -500 && e < 9000) near.push_back({{(cx << 12) + (int)rd16(n + 8), (cy << 12) + (int)rd16(n + 10)}, e}); }
    }
    float best = 60 / unitMetres(q.p.y); int e = -32768; best *= best;
    for (auto& h : near) { float dx = h.p.x - q.p.x, dy = h.p.y - q.p.y, d = dx * dx + dy * dy; if (d < best) { best = d; e = h.ele; } }
    if (e == -32768) continue;
    if (last == -32768) last = e;
    if (e - last >= 8) { up += e - last; last = e; } else if (last - e >= 8) { down += last - e; last = e; }      // smaller steps are noise
  }
  way.up = up; way.down = down; way.seconds += (uint32_t)(up * (_mode == M_FOOT ? 5.5f : 5.f)); if (_mode == M_FOOT && down * 8 > (int)way.metres) way.seconds += down * 2;
}

static Turn turnOf(int d) {                         // -180..180, right is positive
  int a = abs(d);
  if (a < 28) return T_NONE;
  if (a > 165) return T_BACK;
  if (d < 0) return a < 55 ? T_SLIGHT_LEFT : a < 125 ? T_LEFT : T_SHARP_LEFT;
  return a < 55 ? T_SLIGHT_RIGHT : a < 125 ? T_RIGHT : T_SHARP_RIGHT;
}
// the direction of the last (or first) stretch of about 20 m
static int headOf(const std::vector<Pt>& p, bool end) {
  float len = 0, unit = unitMetres(p[0].y);
  int n = p.size(), i = end ? n - 1 : 0, s = end ? -1 : 1, k = i;
  while (k + s >= 0 && k + s < n && len < 20) { len += hypotf(p[k + s].x - p[k].x, p[k + s].y - p[k].y) * unit; k += s; }
  return end ? bearing(p[k], p[i]) : bearing(p[i], p[k]);
}
// a shape cut from one place along it to another, in metres
static std::vector<Pt> cutShape(const std::vector<Pt>& in, float a, float b) {
  std::vector<Pt> o; float at = 0, unit = unitMetres(in[0].y);
  auto mix = [](Pt p, Pt q, float s) { return Pt{(int)(p.x + (float)(q.x - p.x) * s), (int)(p.y + (float)(q.y - p.y) * s)}; };
  for (size_t i = 1; i < in.size(); i++) {
    float l = hypotf(in[i].x - in[i - 1].x, in[i].y - in[i - 1].y) * unit;
    if (at + l >= a && at <= b && l > 0) {
      if (o.empty()) o.push_back(mix(in[i - 1], in[i], std::max(0.f, (a - at) / l)));
      o.push_back(b < at + l ? mix(in[i - 1], in[i], (b - at) / l) : in[i]);
    }
    at += l;
  }
  if (o.empty()) o.push_back(in.back());
  if (o.size() < 2) o.push_back(o[0]);
  return o;
}

bool Router::build() {
  _full = true;
  way.clear();
  way.off_start = _s.off; way.off_end = _e.off;
  std::string last_name; int head = -1; float total = 0, unit = 1; bool first = true;
  auto add = [&](const std::vector<Pt>& p, const std::string& nm, int ways) {
    if (p.size() < 2) return;
    int h = headOf(p, false);
    if (head >= 0) {
      int d = (h - head + 540) % 360 - 180; Turn t = turnOf(d);
      if (t != T_NONE && (ways > 2 || abs(d) > 70) && (ways > 2)) way.turns.push_back({(uint32_t)total, t, nm});
    }
    for (size_t i = way.pts.empty() ? 0 : 1; i < p.size(); i++) {
      if (!way.pts.empty()) { unit = unitMetres(p[i].y); total += hypotf(p[i].x - way.pts.back().p.x, p[i].y - way.pts.back().p.y) * unit; }
      way.pts.push_back({p[i], (uint32_t)total});
    }
    head = headOf(p, true); last_name = nm; first = false;
  };
  auto part = [&](const End& e, float a, float b) { std::vector<Pt> p = a <= b ? cutShape(e.shape, a, b) : cutShape(e.shape, b, a); if (a > b) std::reverse(p.begin(), p.end()); return p; };
  auto timeOf = [&](const End& e, uint32_t piece, uint32_t whole) { (void)e; (void)whole; return piece == NONE ? 0 : piece; };
  uint32_t tenths = 0;
  if (_same) {
    float ea = _s.a == _e.a ? _e.along : _s.len - _e.along;
    add(part(_s, _s.along, ea), "", 0);
    float share = fabsf(ea - _s.along) / std::max(1.f, (float)_s.len); uint32_t c = _s.to_a == NONE ? _s.to_b : _s.to_b == NONE ? _s.to_a : _s.to_a + _s.to_b; tenths = (uint32_t)(c * std::min(1.f, share));
  } else {
    std::vector<uint32_t> ids;
    for (uint32_t id = _last; id != NONE && ids.size() < 60000; id = slot(id)->from) ids.push_back(id);
    std::reverse(ids.begin(), ids.end());
    bool to_a = ids[0] == _s.a; add(part(_s, _s.along, to_a ? 0 : _s.len * 2.f), "", 0); tenths += timeOf(_s, to_a ? _s.to_a : _s.to_b, 0);
    std::vector<Pt> p;
    for (size_t i = 0; i + 1 < ids.size(); i++) {
      uint32_t u = ids[i], v = ids[i + 1];
      if (coarse(u) != coarse(v)) continue;             // the same crossing in the other network
      Node a, b; const std::vector<uint8_t>* t;
      if (!node(v, b, t) || !node(u, a, t)) return false;
      Edge best{}; uint32_t bc = NONE; int ways = 0;
      for (int k = 0; k < a.n; k++) {
        Edge e; edge(*t, a.adj + k, e); if (coarse(u)) e.to += COARSE;
        uint32_t c = cost(e, false, e.up, e.down);
        if ((c != NONE || _mode != M_CAR) && !(_g && e.geom == NONE)) ways++;
        if (e.to == v && c < bc) { bc = c; best = e; }
      }
      if (bc != NONE && _g && best.geom == NONE) continue;      // the same crossing on the next sheet
      if (bc == NONE || !shape(*t, best, a.p, b.p, p)) return false;
      add(p, name(*t, best), ways); way.up += best.up; way.down += best.down; tenths += cost(best, true, best.up, best.down);
    }
    bool from_a = _last == _e.a; Node z; const std::vector<uint8_t>* t; int ways = node(_last, z, t) ? z.n : 0;
    add(part(_e, from_a ? 0 : _e.len * 2.f, _e.along), "", ways); tenths += timeOf(_e, from_a ? _e.to_a : _e.to_b, 0);
  }
  (void)first;
  // turns closer than 12 m are one
  for (size_t i = 1; i < way.turns.size();) if (way.turns[i].m - way.turns[i - 1].m < 12) { if (way.turns[i - 1].name.empty()) way.turns[i - 1].name = way.turns[i].name; way.turns.erase(way.turns.begin() + i); } else i++;
  way.metres = (uint32_t)total; way.turns.push_back({way.metres, T_END, ""});
  float walk = _mode == M_FOOT ? (_s.off + _e.off) / 1.f : (_s.off + _e.off) / 1.2f;
  way.seconds = tenths / 10 + (uint32_t)walk;
  return true;
}

}  // namespace l2
