// SPDX-License-Identifier: GPL-3.0-only
#include "Garmin.h"
#include "Canvas.h"
#include <algorithm>
#include <ctype.h>
#include <map>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

static constexpr uint32_t NONE = 0xFFFFFFFF;
static constexpr size_t MOST_SHEETS = 6000;
static constexpr uint32_t MOST_SUB = 700000;        // bytes of one piece
static int sgn24(uint32_t v) { return v & 0x800000 ? (int)v - 0x1000000 : (int)v; }
static int sgn16(const uint8_t* p) { return (int16_t)rd16(p); }

// ---------------------------------------------------------------- places

// Mercator, worked out exactly for the middle of a band of latitude and by its derivatives around it: a crossing and the
// same point of its road give the same number
Pt GarminMap::world(int lon, int lat) {
  struct Band { int k = 1 << 30; double y; float a, b, c; };
  static Band bands[8];
  lat = std::max(-0x3C0000, std::min(0x3C0000, lat)); lon = std::max(-0x800000, std::min(0x7FFFFF, lon));      // a damaged file may tell anything
  int k = lat >> 14;
  Band& b = bands[k & 7];
  if (b.k != k) {
    double mid = (((double)k + .5) * 16384) * 360 / 16777216, f = mid * 3.14159265358979 / 180, u = 6.283185307179586 / 16777216, sec = 1 / cos(f), t = tan(f);
    b.k = k; b.y = (.5 - log(tan(.7853981633974483 + f / 2)) / 6.283185307179586) * WORLD; b.a = (float)(-4 * sec); b.b = (float)(-2 * sec * t * u); b.c = (float)(-4 * sec * (2 * t * t + 1) * u * u / 6);
  }
  float d = lat - (k * 16384 + 8192);
  return {(lon + 0x800000) * 4, (int)floor(b.y + (double)(d * (b.a + d * (b.b + d * b.c))) + .5)};
}

bool GarminMap::inside(Pt p) const { for (auto& s : _sheets) if (p.x >= s.a.x && p.x < s.b.x && p.y >= s.a.y && p.y < s.b.y) return true; return false; }
bool GarminMap::touches(Pt a, Pt b) const { for (auto& s : _sheets) if (a.x < s.b.x && b.x > s.a.x && a.y < s.b.y && b.y > s.a.y) return true; return false; }
bool GarminMap::covers(Pt a, Pt b) const {
  // enough for a screen: a net of points, and the sheets are far bigger than its holes
  if (!_src) return false;
  for (int j = 0; j <= 6; j++) for (int i = 0; i <= 6; i++) if (!inside({a.x + (int)((int64_t)(b.x - a.x) * i / 6), a.y + (int)((int64_t)(b.y - a.y) * j / 6)})) return false;
  return true;
}

// ---------------------------------------------------------------- the file

bool GarminMap::rd(uint32_t at, void* to, uint32_t n) {
  uint8_t* out = (uint8_t*)to;
  if (!_src || !_mem || at > _size || n > _size - at) return false;
  while (n) {
    uint32_t b = at / BLOCK, in = at % BLOCK, k = std::min(n, BLOCK - in), best = 0; bool got = false;
    if (_last < _blk.size() && _blk[_last].at == b) { best = _last; got = true; }
    else for (uint32_t i = 0; i < _blk.size(); i++) { if (_blk[i].at == b) { best = i; got = true; break; } if (_blk[i].used < _blk[best].used) best = i; }
    if (!got) {
      _blk[best].at = NONE;
      uint32_t len = std::min(BLOCK, _size - b * BLOCK);
      if (!_src->read(b * BLOCK, _mem + best * BLOCK, len)) { _failed++; return false; }
      _read += len; _blk[best].at = b;
    }
    _blk[best].used = ++_tick; _last = best;
    memcpy(out, _mem + best * BLOCK + in, k);
    out += k; at += k; n -= k;
  }
  return true;
}

bool GarminMap::blocks(uint32_t n) {
  uint8_t* m = (uint8_t*)malloc((size_t)BLOCK * n);
  if (!m) return false;
  free(_mem); _mem = m; _blk.assign(n, Block());
  return true;
}
void GarminMap::close() {
  listDrop(); free(_mem); _mem = nullptr; _blk = {}; wayEnd();
  _src = nullptr; _sheets = {}; _lines = {}; _areas = {}; _points = {}; _roads = false; _failed = 0; _layers = 1; _have = false; _tried = false; _name.clear();
  for (auto& c : _cuts) c = Cuts();
}

GarminMap::Why GarminMap::open(MapSource* src, uint32_t size) {
  close();
  uint8_t h[512];
  if (size < 4096 || !src->read(0, h, 512)) return UNREADABLE;
  if (memcmp(h + 0x10, "DSKIMG", 6) || h[0]) return NOT_A_MAP;          // h[0]: a very old way to hide the bytes
  if (!blocks(BLOCKS)) return UNREADABLE;
  _src = src; _size = size;
  int shift = h[0x61] + h[0x62];
  auto fail = [&](Why w) { close(); return w; };
  if (shift < 9 || shift > 24) return fail(NOT_A_MAP);
  for (int i = 0; i < 50; i++) { char c = i < 20 ? h[0x49 + i] : h[0x65 + i - 20]; if (!c) break; _name += c; }
  _name = _name.c_str(); while (!_name.empty() && _name.back() == ' ') _name.pop_back();
  for (char& c : _name) if ((uint8_t)c < 32 || (uint8_t)c > 126) c = '?'; else if (c == '_') c = ' ';
  _greek = false;
  _stamp = size ^ rd32(h + 0x39) * 31 ^ rd32(h + 0x3c) * 131;

  // the list of its files: a name of 8 + 3 letters, the length and the blocks
  std::map<std::string, Sheet> found; std::vector<Part> looks; bool packed = false, scattered = false;
  std::string cur; uint32_t cur_first = 0, cur_len = 0; int cur_n = 0;
  for (uint32_t at = h[0x40] * 512u; at + 512 <= size; at += 512) {
    uint8_t e[512];
    if (!rd(at, e, 512)) return fail(UNREADABLE);
    if (e[0] != 1) break;
    std::string n((char*)e + 1, 8), x((char*)e + 9, 3);
    if (n[0] == ' ') continue;
    int part = rd16(e + 16), blocks = 0;
    if (!part) { cur = n + x; cur_first = rd16(e + 32); cur_len = rd32(e + 12); cur_n = 0; }
    else if (cur != n + x) { scattered = true; continue; }
    while (blocks < 240 && rd16(e + 32 + blocks * 2) != 0xFFFF) { if (rd16(e + 32 + blocks * 2) != ((cur_first + (uint32_t)(cur_n + blocks)) & 0xFFFF)) scattered = true; blocks++; }
    cur_n += blocks;
    if (part) continue;
    uint32_t o = cur_first << shift;
    if ((uint64_t)cur_first << shift >= size || cur_len > size - o) continue;
    if (x == "GMP") packed = true;
    else if (x == "TYP") looks.push_back({o, cur_len});
    else if (x == "TRE" || x == "RGN" || x == "LBL" || x == "NET" || x == "NOD") {
      if (found.size() >= MOST_SHEETS && !found.count(n)) continue;
      Sheet& s = found[n];
      (x == "TRE" ? s.tre : x == "RGN" ? s.rgn : x == "LBL" ? s.lbl : x == "NET" ? s.net : s.nod) = o;
    }
  }
  if (scattered) return fail(UNREADABLE);           // nobody makes them so for a receiver
  bool locked = false;
  _sheets.reserve(found.size());
  for (auto& f : found) if (f.second.tre && f.second.rgn) { f.second.id = _sheets.size(); if (sheet(f.second, locked)) _sheets.push_back(std::move(f.second)); }
  if (_sheets.empty()) return fail(locked ? LOCKED : packed ? PACKED : _failed ? UNREADABLE : NOT_A_MAP);
  for (auto& s : _sheets) _roads |= s.nod1_n && s.net1_n;
  for (auto& l : looks) typ(l.a, l.b);
  usual();
  size_t greek = 0; for (auto& q : _sheets) { double a = (q.n / 2 + q.s / 2) * 360. / (1 << 24), o = (q.w / 2 + q.e / 2) * 360. / (1 << 24); greek += a > 34 && a < 41.6 && o > 19 && o < 28.5; }
  _greek = greek * 2 > _sheets.size();
  return OK;
}

bool GarminMap::sheet(Sheet& s, bool& locked) {
  uint8_t h[192];
  auto head = [&](uint32_t at, const char* what, int need) { memset(h, 0, sizeof(h)); uint8_t l[2]; if (!rd(at, l, 2)) return false; int n = rd16(l); return n >= need && rd(at, h, std::min<int>(n, sizeof(h))) && !memcmp(h + 2, what, 10); };
  auto part = [&](uint32_t base, int o, uint32_t& a, uint32_t& n) { a = base + rd32(h + o); n = rd32(h + o + 4); if (a > _size || a < base || n > _size - a) n = 0; };
  if (!head(s.tre, "GARMIN TRE", 0x4a)) return false;
  if (h[0x0d] & 0x80) { locked = true; return false; }
  s.n = sgn24(rd24(h + 0x15)); s.e = sgn24(rd24(h + 0x18)); s.s = sgn24(rd24(h + 0x1b)); s.w = sgn24(rd24(h + 0x1e));
  if (s.n <= s.s || s.e <= s.w || s.n > 0x3C0000 || s.s < -0x3C0000) return false;
  s.a = world(s.w, s.n); s.b = world(s.e, s.s);
  uint32_t lv, lv_n, ext_n; part(s.tre, 0x21, lv, lv_n); part(s.tre, 0x29, s.subs, s.subs_n);
  part(s.tre, 0x7c, s.ext, ext_n); s.ext_rec = rd16(h + 0x84); uint32_t flags = rd32(h + 0x86);
  if (!s.ext_rec || (flags & 7) != 7 || s.ext_rec < 12) ext_n = 0;
  if (lv_n < 4 || lv_n > 64 || !s.subs_n) return false;
  uint8_t l[64];
  if (!rd(lv, l, lv_n)) return false;
  uint32_t first = 0;
  for (uint32_t i = 0; i + 4 <= lv_n; i += 4) { Level v; v.bits = l[i + 1]; v.empty = l[i] & 0x80; v.first = first; v.count = rd16(l + i + 2); first += v.count; if (v.bits < 6 || v.bits > 24 || first > 65000) return false; s.levels.insert(s.levels.begin(), v); }
  s.total = first;
  if (s.ext_rec > 64) ext_n = 0;                    // it is 13 or so; all of the table is read at once
  s.ext_n = ext_n ? std::min<uint32_t>(ext_n / s.ext_rec, first) : 0;
  if ((s.total - s.levels[0].count) * 16u + s.levels[0].count * 14u > s.subs_n) return false;

  if (!head(s.rgn, "GARMIN RGN", 0x1d)) return false;
  static const int RGN[4] = {0x15, 0x1d, 0x39, 0x55};
  int have = rd16(h);
  for (int i = 0; i < 4; i++) if (RGN[i] + 8 <= have) { uint32_t n; part(s.rgn, RGN[i], s.r[i].a, n); s.r[i].b = s.r[i].a + n; }
  if (s.lbl && head(s.lbl, "GARMIN LBL", 0x5f)) {
    part(s.lbl, 0x15, s.names, s.names_n); s.names_m = h[0x1d]; s.code = h[0x1e];
    part(s.lbl, 0x57, s.poi, s.poi_n); s.poi_m = h[0x5f]; if (s.names_m > 8) s.names_n = s.names_m = 0; if (s.poi_m > 8) s.poi_n = s.poi_m = 0;
    if (rd16(h) >= 0xac && rd16(h + 0xaa)) _cp = rd16(h + 0xaa);
    for (int i = 0; i < 2; i++) { uint32_t o = i ? 0x72 : 0x3b, z = rd16(h + o + 8); if (rd16(h) >= o + 10 && z && rd32(h + o + 4) / z > 255) (i ? s.zip_w : s.city_w) = 2; }      // so many of them that their numbers take two bytes
    if (s.code != 6 && s.code != 9 && s.code != 10) s.names_n = 0;       // packed names are not read
  }
  if (s.net && head(s.net, "GARMIN NET", 0x31)) { part(s.net, 0x15, s.net1, s.net1_n); s.net_m = h[0x1d]; part(s.net, 0x27, s.net3, s.net3_n); s.net3_r = h[0x2f]; if (s.net_m > 8) { s.net1_n = 0; s.net_m = 0; } if (s.net3_r != 3 || !s.net1_n) s.net3_n = 0; }
  if (s.nod && head(s.nod, "GARMIN NOD", 0x3a)) {
    part(s.nod, 0x15, s.nod1, s.nod1_n); s.unit = 2.4f * (1 << (rd16(h + 0x1d) >> 5 & 7)); s.align = h[0x21]; s.nod_m = h[0x22]; s.tab_a = rd16(h + 0x23);
    part(s.nod, 0x25, s.nod2, s.nod2_n); part(s.nod, 0x31, s.nod3, s.nod3_n); s.nod3_r = h[0x39];
    if (s.align > 12 || s.nod_m > 6 || s.tab_a < 4 || s.tab_a > 8 || s.nod1_n >= 1 << 24 || s.net1_n >= 1 << 24) { s.nod1_n = s.nod2_n = s.nod3_n = 0; s.nod_m = s.align = 0; }
    if (s.nod3_r < 9) s.nod3_n = 0;
  }
  return true;
}

const std::vector<GarminMap::Cut>* GarminMap::cuts(int k) {
  Cuts* o = &_cuts[0];
  for (auto& c : _cuts) { if (c.sheet == k) { c.used = ++_tick; return &c.v; } if (c.used < o->used) o = &c; }
  const Sheet& s = _sheets[k];
  o->sheet = -1; o->v.clear(); o->v.resize(s.total);
  std::vector<uint8_t> b((s.total - s.levels[0].count) * 16 + s.levels[0].count * 14), x;
  if (!_src->read(s.subs, b.data(), b.size())) { _failed++; return nullptr; }
  if (s.ext_n) { x.resize((uint32_t)s.ext_n * s.ext_rec); if (!_src->read(s.ext, x.data(), x.size())) { _failed++; return nullptr; } }
  const uint8_t* p = b.data(); int up = s.total - s.levels[0].count;
  for (int i = 0; i < s.total; i++, p += i <= up ? 16 : 14) {
    Cut& c = o->v[i];
    c.ofs = rd24(p); c.kinds = p[3]; c.lon = sgn24(rd24(p + 4)); c.lat = sgn24(rd24(p + 7)); c.w = rd16(p + 10) & 0x7FFF; c.h = rd16(p + 12) & 0x7FFF;
    for (int j = 0; j < 3; j++) c.x[j] = i < s.ext_n ? rd32(&x[i * s.ext_rec + j * 4]) : NONE;
  }
  _read += b.size() + x.size();
  o->sheet = k; o->used = ++_tick;
  return &o->v;
}

void GarminMap::subs(Pt a, Pt b, int zoom, std::vector<Ref>& out) {
  out.clear();
  for (size_t k = 0; k < _sheets.size(); k++) {
    const Sheet& s = _sheets[k];
    if (a.x >= s.b.x || b.x <= s.a.x || a.y >= s.b.y || b.y <= s.a.y) continue;
    int want = std::min(24, zoom + (zoom >= 13 && zoom < 16 ? 9 : 8)), l = 0;
    while (l + 1 < (int)s.levels.size() && s.levels[l + 1].bits >= want && !s.levels[l + 1].empty) l++;
    const std::vector<Cut>* v = cuts(k);
    if (!v) continue;
    const Level& q = s.levels[l]; int sh = 24 - q.bits;
    for (int i = q.first; i < q.first + q.count; i++) {
      const Cut& c = (*v)[i];
      int w = (c.w + 1) << sh, t = (c.h + 1) << sh; Pt lo = world(c.lon - w, c.lat + t), hi = world(c.lon + w, c.lat - t);
      if (a.x < hi.x && b.x > lo.x && a.y < hi.y && b.y > lo.y) out.push_back({(uint16_t)k, (uint16_t)i});
    }
  }
}

bool GarminMap::load(Ref r, Sub& s) { return loadPart(r, s, false); }
bool GarminMap::loadPart(Ref r, Sub& s, bool points) {
  s.b.clear(); for (auto& p : s.part) p = Part();
  if (r.sheet >= _sheets.size()) return false;
  const Sheet& t = _sheets[r.sheet];
  const std::vector<Cut>* v = cuts(r.sheet);
  if (!v || r.sub >= v->size()) return false;
  const Cut& c = (*v)[r.sub]; const Cut* n = r.sub + 1u < v->size() ? &(*v)[r.sub + 1] : nullptr;
  int bits = 24; for (auto& l : t.levels) if (r.sub >= l.first && r.sub < l.first + l.count) bits = l.bits;
  s.sheet = r.sheet; s.lon = c.lon; s.lat = c.lat; s.shift = 24 - bits;
  uint32_t all = t.r[0].b - t.r[0].a, from = c.ofs, to = n ? n->ofs : all;
  if (n && to < from) to = from;
  if (from > all || to > all) return false;
  struct Span { uint32_t at, n; } sp[4] = {{t.r[0].a + from, to - from}, {0, 0}, {0, 0}, {0, 0}};
  int kinds = 0; for (int i = 0; i < 4; i++) kinds += c.kinds >> (4 + i) & 1;
  if (!kinds) sp[0].n = 0;
  uint8_t h[6] = {}; int hn = kinds ? (kinds - 1) * 2 : 0;
  if (hn > (int)sp[0].n) return false;
  if (points && sp[0].n) {                          // only as far as the points go
    int k = (c.kinds >> 4 & 1) + (c.kinds >> 5 & 1);
    if (!k) sp[0].n = 0;
    else if (k < kinds) { if (!rd(sp[0].at, h, hn)) return false; sp[0].n = std::min<uint32_t>(sp[0].n, rd16(h + (k - 1) * 2)); }
  }
  for (int i = 0; i < 3; i++) {
    if (c.x[i] == NONE || (points && i < 2)) continue;
    uint32_t len = t.r[i + 1].b - t.r[i + 1].a, e = n && n->x[i] != NONE ? n->x[i] : len;      // the table has one more at its end, which says the same
    if (c.x[i] <= e && e <= len) sp[i + 1] = {t.r[i + 1].a + c.x[i], e - c.x[i]};
  }
  uint64_t sum = 0; for (auto& q : sp) sum += q.n;
  if (sum > MOST_SUB) return false;
  s.b.resize((size_t)sum + 4);                      // the length of a shape is read before it is checked
  uint32_t o = 0, start[4];
  for (int i = 0; i < 4; i++) {
    start[i] = o;
    if (!sp[i].n) continue;
    bool ok = sp[i].n < BLOCK / 2 || points ? rd(sp[i].at, &s.b[o], sp[i].n) : _src->read(sp[i].at, &s.b[o], sp[i].n);
    if (!ok) { _failed++; s.b.clear(); return false; }
    if (sp[i].n >= BLOCK / 2 && !points) _read += sp[i].n;
    o += sp[i].n;
  }
  if (sp[0].n) {
    uint32_t at = hn; int k = 0;
    for (int i = 0; i < 4; i++) {
      if (!(c.kinds >> (4 + i) & 1)) continue;
      uint32_t e = k < kinds - 1 ? rd16(&s.b[k * 2]) : sp[0].n;
      k++;
      if (e > sp[0].n) e = sp[0].n;
      if (at < e) s.part[i] = {at, e};
      at = std::max(at, e);
      if (at >= sp[0].n) break;
    }
  }
  for (int i = 0; i < 3; i++) s.part[4 + i] = {start[i + 1], start[i + 1] + sp[i + 1].n};
  return true;
}

bool GarminMap::next(const Sub& s, Kind k, bool ext, uint32_t& o, uint32_t end, Shape& q) {
  const uint8_t* p = s.b.data() + o; uint32_t n = end - o;
  q = Shape(); q.ext = ext;
  auto place = [&](const uint8_t* at) { q.lon = s.lon + sgn16(at) * (1 << s.shift); q.lat = s.lat + sgn16(at + 2) * (1 << s.shift); };
  if (!ext) {
    if (n < 8) return false;
    q.label = rd24(p + 1); place(p + 4);
    if (k == POINT) {
      bool sub = q.label & 0x800000;
      if (n < 8u + sub) return false;
      q.type = p[0] << 8 | (sub ? p[8] : 0); o += 8 + sub;
      return true;
    }
    bool two = p[0] & 0x80; uint32_t len = two ? rd16(p + 8) : p[8], h = two ? 11 : 10;       // rd16 past the end only reads the next record: checked below
    if (n < h || len > n - h) return false;
    q.type = (p[0] & (k == LINE ? 0x3F : 0x7F)) << 8; q.base = p[h - 1]; q.bits = p + h; q.bytes = len; q.nodes = q.label & 0x400000;
    o += h + len;
    return true;
  }
  if (n < 6) return false;
  q.type = 0x10000 | p[0] << 8 | (p[1] & 31); place(p + 2);
  uint32_t at = 6;
  if (k != POINT) {
    if (n < 9) return false;
    uint32_t len = p[6]; at = 7;
    if (len & 1) len >>= 1; else { len = rd16(p + 6) >> 2; at = 8; }
    if (!len || at + len > n) return false;
    q.base = p[at]; q.bits = p + at + 1; q.bytes = len - 1; at += len;
  }
  if (p[1] & 0x20) { if (at + 3 > n) return false; q.label = rd24(p + at); at += 3; }
  if (p[1] & 0x80) {                                // more about it, for ships
    if (at >= n) return false;
    uint32_t m = (p[at] >> 5) + 1;
    if (m == 8) { if (at + 3 > n) return false; m = p[at + 1]; m = m & 1 ? (m >> 1) + 2 : (rd16(p + at + 1) >> 2) + 3; }
    at += m;
  }
  if (at > n) return false;
  o += at;
  return true;
}

// ---------------------------------------------------------------- names

static void put(std::string& o, uint32_t c) {
  if (c < 0x80) o += (char)c;
  else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
  else { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63)); }
}
// a letter of the map's alphabet; the Latin ones with signs lose them, as our letters have none
static void letterOf(std::string& o, uint8_t c, int cp) {
  if (c < 0x80) { o += (char)c; return; }
  if (cp == 1251) {
    static const uint16_t HIGH[64] = {0x402, 0x403, 0x201A, 0x453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x409, 0x2039, 0x40A, 0x40C, 0x40B, 0x40F, 0x452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x20, 0x2122, 0x459, 0x203A, 0x45A, 0x45C, 0x45B, 0x45F,
      0x20, 0x40E, 0x45E, 0x408, 0xA4, 0x490, 0xA6, 0xA7, 0x401, 0xA9, 0x404, 0xAB, 0xAC, 0x20, 0xAE, 0x407, 0xB0, 0xB1, 0x406, 0x456, 0x491, 0xB5, 0xB6, 0xB7, 0x451, 0x2116, 0x454, 0xBB, 0x458, 0x405, 0x455, 0x457};
    put(o, c >= 0xC0 ? c - 0xC0 + 0x410 : HIGH[c - 0x80]);
    return;
  }
  static const char L1[] = "E?,f\"...^%S<O?Z?" "?''\"\"*--~TS>o?zY !cLoY|S\"Ca<--R-o+23'uP.,1o>424?" "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
  static const char L2[] = "E?,?\"...?%S<STZZ?''\"\"*--?" "Ts>stzz ^~LoA|S\"CS<--RZo+,l'uP.,as>L\"lzRAAAALCCCEEEEIIDDNNOOOOxRUUUUYTsraaaalccceeeeiiddnnoooo/ruuuuyt'";
  if (cp == 1254) { static const uint8_t T[6] = {0xD0, 0xDD, 0xDE, 0xF0, 0xFD, 0xFE}; for (int i = 0; i < 6; i++) if (c == T[i]) { o += "GISgis"[i]; return; } }
  if (cp == 1253 || cp == 28597) { if (c == 0xA2 && cp == 1253) { put(o, 0x386); return; } if (c == 0xB4) return; if (cp == 28597 && (c == 0xA1 || c == 0xA2)) { o += '\''; return; } if (c >= 0xB6 && c != 0xB7 && c != 0xBB && c != 0xBD && (c >= 0xB8 || cp == 28597)) { put(o, c + 0x2D0); return; } cp = 1252; }
  if (cp == 1250) o += L2[c - 0x80]; else if (cp == 1252 || cp == 1254 || cp == 28591) o += L1[c - 0x80]; else o += '?';
}

// Greek written with Latin letters as on the signs there (ELOT 743): it can be read, and typed on our keyboard
static uint32_t greekPlain(uint32_t c, bool& big, bool& mark) {      // the small letter without its signs, 0 when not Greek; mark: it stands alone, never the second of a pair
  big = mark = false;
  if (c >= 0x1F00 && c < 0x2000) {                  // the old accents
    static const uint16_t OF[16] = {0x3B1, 0x3B5, 0x3B7, 0x3B9, 0x3BF, 0x3C5, 0x3C9, 0, 0x3B1, 0x3B7, 0x3C9, 0x3B1, 0x3B7, 0x3B9, 0x3C5, 0x3C9}, SMALL[8] = {0x3B1, 0x3B5, 0x3B7, 0x3B9, 0x3BF, 0x3C5, 0x3C9, 0};
    int r = c >> 4 & 15; big = c & 8;
    if (r == 7) { big = false; return SMALL[(c & 15) / 2]; }
    if (r == 11 && c > 0x1FBC) return 0;
    if (r == 14 && (c == 0x1FE4 || c == 0x1FE5 || c == 0x1FEC)) return 0x3C1;
    return OF[r];
  }
  switch (c) {
    case 0x386: big = true; return 0x3B1; case 0x388: big = true; return 0x3B5; case 0x389: big = true; return 0x3B7; case 0x38A: big = true; return 0x3B9;
    case 0x38C: big = true; return 0x3BF; case 0x38E: big = true; return 0x3C5; case 0x38F: big = true; return 0x3C9;
    case 0x3AC: return 0x3B1; case 0x3AD: return 0x3B5; case 0x3AE: return 0x3B7; case 0x3AF: return 0x3B9; case 0x3CC: return 0x3BF; case 0x3CD: return 0x3C5; case 0x3CE: return 0x3C9;
    case 0x390: case 0x3CA: mark = true; return 0x3B9; case 0x3B0: case 0x3CB: mark = true; return 0x3C5;
    case 0x3AA: big = mark = true; return 0x3B9; case 0x3AB: big = mark = true; return 0x3C5; case 0x3C2: return 0x3C3;
  }
  if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) { big = true; return c + 32; }
  return c >= 0x3B1 && c <= 0x3C9 ? c : 0;
}
std::string greekToLatin(const std::string& in) {
  static const char* const TO[] = {"a", "v", "g", "d", "e", "z", "i", "th", "i", "k", "l", "m", "n", "x", "o", "p", "r", "", "s", "t", "y", "f", "ch", "ps", "o"};
  struct L { uint32_t raw, c; bool big, mark; };
  std::vector<L> v; std::string o; bool any = false;
  for (const char* p = in.c_str(); *p;) { L l; l.raw = nextCp(p); l.c = greekPlain(l.raw, l.big, l.mark); any |= l.c || l.raw == 0x384 || l.raw == 0x385; v.push_back(l); }
  if (!any) return in;
  auto at = [&](size_t i) { return i < v.size() ? v[i].c : 0u; };
  for (size_t i = 0; i < v.size(); i++) {
    uint32_t c = v[i].c, n = at(i + 1), w = i ? v[i - 1].c : 0;
    if (!c) { if (v[i].raw != 0x384 && v[i].raw != 0x385) put(o, v[i].raw); continue; }
    const char* t = TO[c - 0x3B1]; bool skip = false;
    auto accent = [](uint32_t r) { return r == 0x3AC || r == 0x3AD || r == 0x3AE || r == 0x3CC || r == 0x386 || r == 0x388 || r == 0x389 || r == 0x38C; };
    if (c == 0x3C5 && w && !v[i].mark && !accent(v[i - 1].raw)) {
      if (w == 0x3BF) t = "u";
      else if (w == 0x3B1 || w == 0x3B5 || w == 0x3B7) t = !n || n == 0x3B8 || n == 0x3BA || n == 0x3BE || n == 0x3C0 || n == 0x3C3 || n == 0x3C4 || n == 0x3C6 || n == 0x3C7 || n == 0x3C8 ? "f" : "v";
    } else if (c == 0x3B3 && (n == 0x3B3 || n == 0x3BE || n == 0x3C7)) t = "n";
    else if (c == 0x3BC && n == 0x3C0 && !w) { t = "b"; skip = true; }
    bool loud = v[i].big && (n ? v[i + 1].big : w && v[i - 1].big);      // the whole word is in capitals
    for (const char* q = t; *q; q++) o += v[i].big && (q == t || loud) ? (char)(*q - 32) : *q;
    if (skip) i++;
  }
  return o;
}

std::string GarminMap::text(const Sheet& s, uint32_t ofs) {
  std::string o; uint8_t b[96];
  ofs <<= s.names_m;
  if (!ofs || ofs >= s.names_n) return o;
  uint32_t n = std::min<uint32_t>(sizeof(b), s.names_n - ofs);
  if (!rd(s.names + ofs, b, n)) return o;
  if (s.code == 6) {                                // six bits a letter
    static const char PLAIN[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ~~   0123456789~~~~~~", SIGNS[] = "@!\"#$%&'()*+,-./~~~~~~~~~~:;<=>?~~~~~~~~~~~[\\]^_";
    int mode = 0; bool begins = true;
    for (uint32_t i = 0; i * 6 + 6 <= n * 8 && i < 100; i++) {
      uint32_t at = i * 6; int c = (b[at >> 3] << 8 | (at / 8 + 1 < n ? b[(at >> 3) + 1] : 0)) >> (10 - (at & 7)) & 63;
      if (c > 0x2F) break;
      if (c == 0x1B || c == 0x1C) { mode = c - 0x1A; continue; }
      char x = mode == 2 ? SIGNS[c] : PLAIN[c];
      if (x == '~') { mode = 0; continue; }
      if (x >= 'A' && x <= 'Z') { if (mode == 1 || !begins) x += 32; begins = false; } else begins = x == ' ' || x == '-' || x == '(';      // they come in capitals only
      o += x; mode = 0;
    }
  } else {
    bool utf = s.code == 10 && _cp == 65001;
    for (uint32_t i = 0; i < n && b[i]; i++) {
      if (b[i] == 0x1F && i + 1 < n && b[i + 1] >= '0' && b[i + 1] <= '9') {      // a height, always in feet
        int v = 0; while (i + 1 < n && b[i + 1] >= '0' && b[i + 1] <= '9' && v < 100000) v = v * 10 + b[++i] - '0';
        o += (o.empty() || o.back() == ' ' ? "" : " ") + std::to_string((int)(v * .3048f + .5f)) + " m"; continue;
      }
      if (b[i] < 32) { if (b[i] >= 0x1B && !o.empty() && o.back() != ' ') o += ' '; continue; }       // signs of road numbers, breaks
      if (utf) o += (char)b[i]; else letterOf(o, b[i], _cp);
    }
    if (utf) { const char* p = o.c_str(); std::string q; while (*p) { uint32_t c = nextCp(p); if (c >= 0xC0 && c < 0x100) letterOf(q, c, 1252); else if (c < 0x10000) put(q, c); } o = q; }
  }
  o = greekToLatin(o);
  for (size_t i = 0; i + 2 < o.size(); i++)          // "THessalonike", as some maps have it
    if ((!i || !isalpha((uint8_t)o[i - 1])) && ((strchr("CDKPST", o[i]) && o[i + 1] == 'H') || (o[i] == 'P' && o[i + 1] == 'S')) && o[i + 2] >= 'a' && o[i + 2] <= 'z') o[i + 1] += 32;
  size_t a = 0; while (a < o.size() && o[a] == ' ') a++;
  o.erase(0, a); while (!o.empty() && o.back() == ' ') o.pop_back();
  clipText(o, 60);
  return o;
}

std::string GarminMap::label(uint16_t k, const Shape& q, Kind kind) {
  const Sheet& s = _sheets[k]; uint32_t l = q.label & 0x3FFFFF; uint8_t b[3];
  if (kind == POINT && !q.ext && q.label & 0x400000) {
    if (((uint64_t)l << s.poi_m) + 3 > s.poi_n || !rd(s.poi + (l << s.poi_m), b, 3)) return "";
    l = rd24(b) & 0x3FFFFF;
  } else if (kind == LINE && !q.ext && q.label & 0x800000) {
    if (((uint64_t)l << s.net_m) + 3 > s.net1_n || !rd(s.net1 + (l << s.net_m), b, 3)) return "";
    l = rd24(b) & 0x3FFFFF;
  }
  return l ? text(s, l) : "";
}

int GarminMap::height(std::string& n) {
  size_t e = n.size(); bool metres = false;
  while (e && (n[e - 1] == ')' || n[e - 1] == ' ')) e--;
  if (e > 2 && !n.compare(e - 2, 2, "м")) { e -= 2; metres = true; } else if (e > 1 && n[e - 1] == 'm') { e--; metres = true; }
  if (metres && e && n[e - 1] == ' ') e--;
  size_t a = e; while (a && n[a - 1] >= '0' && n[a - 1] <= '9') a--;
  if (e - a < 1 || e - a > 4 || (a && n[a - 1] != '(' && n[a - 1] != ' ')) return -32768;
  if (a && n[a - 1] == ' ' && !metres && e - a < 3) return -32768;            // "Кота 12"
  int v = atoi(n.c_str() + a);
  if (a && n[a - 1] == '(') a--;
  while (a && n[a - 1] == ' ') a--;
  n.resize(a);
  return v;
}

// ---------------------------------------------------------------- what the kinds are

const GarminType& GarminMap::look(const std::vector<GarminType>& v, uint32_t t) {
  static const GarminType none;
  auto i = std::lower_bound(v.begin(), v.end(), t, [](const GarminType& a, uint32_t b) { return a.type < b; });
  return i != v.end() && i->type == t ? *i : none;
}

struct Word { const char* w; uint8_t what, arg; };
// the first that begins a word of the legend's text counts; a space at the end: only the whole word
static const Word POINTS[] = {
  {"drinking water", C_WATER, 1}, {"питейна", C_WATER, 1}, {"вода за пиене", C_WATER, 1}, {"spring", C_WATER, 1}, {"извор", C_WATER, 1}, {"чешма", C_WATER, 1}, {"fountain", C_WATER, 1}, {"well ", C_WATER, 0}, {"кладенец", C_WATER, 0},
  {"waterfall", C_FALL, 0}, {"водопад", C_FALL, 0}, {"saddle", C_SADDLE, 0}, {"mountain pass", C_SADDLE, 0}, {"седловина", C_SADDLE, 0}, {"hunting lodge", C_HUT, 0}, {"ловна", C_HUT, 0}, {"shed ", C_HUT, 0}, {"навес", C_HUT, 0},
  {"refuge", C_HUT, 1}, {"shelter", C_HUT, 1}, {"заслон", C_HUT, 1}, {"hut ", C_HUT, 2}, {"alpine hut", C_HUT, 2}, {"chalet", C_HUT, 2}, {"хижа", C_HUT, 2}, {"camp", C_CAMP, 0}, {"къмпинг", C_CAMP, 0}, {"бивак", C_CAMP, 0}, {"picnic", C_CAMP, 0},
  {"triangulation", C_PEAK, 0}, {"кота", C_PEAK, 0}, {"elevation", C_PEAK, 0}, {"spot height", C_PEAK, 0}, {"peak", C_PEAK, 1}, {"summit", C_PEAK, 1}, {"връх", C_PEAK, 1}, {"cave", C_CAVE, 0}, {"пещера", C_CAVE, 0}, {"viewpoint", C_VIEW, 0}, {"scenic", C_VIEW, 0}, {"гледка", C_VIEW, 0},
  {"parking", C_PARKING, 0}, {"паркинг", C_PARKING, 0}, {"church", C_CHURCH, 0}, {"църква", C_CHURCH, 0}, {"chapel", C_CHURCH, 0}, {"параклис", C_CHURCH, 0}, {"monastery", C_CHURCH, 1}, {"манастир", C_CHURCH, 1}, {"mosque", C_CHURCH, 0}, {"synagogue", C_CHURCH, 0}, {"consecrated", C_CHURCH, 0},
  {"hospital", C_HOSPITAL, 0}, {"болница", C_HOSPITAL, 0}, {"mountain rescue", C_HOSPITAL, 0}, {"pharmacy", C_PHARMACY, 0}, {"аптека", C_PHARMACY, 0}, {"police", C_POLICE, 0}, {"полиция", C_POLICE, 0}, {"gas station", C_FUEL, 0}, {"petrol", C_FUEL, 0}, {"fuel", C_FUEL, 0}, {"бензин", C_FUEL, 0},
  {"bus st", C_STOP, 0}, {"station", C_STOP, 0}, {"спирка", C_STOP, 0}, {"railway st", C_STOP, 0}, {"tram", C_STOP, 0}, {"museum", C_SIGHT, 1}, {"музей", C_SIGHT, 1}, {"archae", C_SIGHT, 1}, {"археолог", C_SIGHT, 1}, {"monument", C_SIGHT, 0}, {"паметник", C_SIGHT, 0}, {"castle", C_SIGHT, 1}, {"fort", C_SIGHT, 1},
  {"ruins", C_SIGHT, 0}, {"руини", C_SIGHT, 0}, {"sight", C_SIGHT, 1}, {"attraction", C_SIGHT, 1}, {"nature phen", C_SIGHT, 1}, {"природ", C_SIGHT, 1}, {"rock", C_SIGHT, 0}, {"скал", C_SIGHT, 0}, {"hotel", C_HOTEL, 0}, {"хотел", C_HOTEL, 0}, {"motel", C_HOTEL, 0}, {"hostel", C_HOTEL, 0}, {"guest", C_HOTEL, 0},
  {"food", C_FOOD, 0}, {"храна", C_FOOD, 0}, {"restaurant", C_FOOD, 0}, {"ресторант", C_FOOD, 0}, {"cafe", C_FOOD, 0}, {"bar ", C_FOOD, 0}, {"supermarket", C_SHOP, 0}, {"shop", C_SHOP, 0}, {"store", C_SHOP, 0}, {"магазин", C_SHOP, 0}, {"tower", C_TOWER, 0}, {"кула", C_TOWER, 0},
  {"guidepost", C_INFO, 0}, {"information", C_INFO, 0}, {"signpost", C_INFO, 0}, {"trailhead", C_INFO, 0}, {"mark ", C_INFO, 0}, {"winter mark", C_INFO, 0}, {"маркировка", C_INFO, 0}, {"locality", C_HAMLET, 0}, {"местност", C_HAMLET, 0}, {"meadow", C_HAMLET, 0}, {"поляна", C_HAMLET, 0},
  {"capital", C_CITY, 2}, {"столица", C_CITY, 2}};
static const Word LINE_WORDS[] = {
  {"tourist marking", L_NONE, 0}, {"bridge", L_NONE, 0}, {"tunnel", L_NONE, 0}, {"fence", L_NONE, 0}, {"wall", L_NONE, 0}, {"pier", L_NONE, 0}, {"recommended route", L_NONE, 0}, {"anchor", L_NONE, 0}, {"fishing", L_NONE, 0}, {"pipeline", L_NONE, 0}, {"restricted", L_BORDER, 0}, {"military", L_BORDER, 0},
  {"red ", L_MARK, 0}, {"blue ", L_MARK, 0}, {"green ", L_MARK, 0}, {"yellow ", L_MARK, 0}, {"brown ", L_MARK, 0}, {"black ", L_MARK, 0}, {"white ", L_MARK, 0}, {"червен", L_MARK, 0}, {"синя", L_MARK, 0}, {"зелен", L_MARK, 0}, {"жълт", L_MARK, 0},
  {"motorway", L_MOTORWAY, 0}, {"highway", L_MOTORWAY, 0}, {"магистрала", L_MOTORWAY, 0}, {"trunk", L_PRIMARY, 0}, {"primary", L_PRIMARY, 0}, {"първокласен", L_PRIMARY, 0}, {"secondary", L_SECONDARY, 0}, {"второкласен", L_SECONDARY, 0}, {"tertiary", L_TERTIARY, 0}, {"третокласен", L_TERTIARY, 0},
  {"unpaved", L_TRACK, 0}, {"macadam", L_TRACK, 0}, {"track", L_TRACK, 0}, {"черен път", L_TRACK, 0}, {"marked road", L_TRACK, 0}, {"without path", L_FOOTWAY, 0}, {"pedestrian", L_FOOTWAY, 0}, {"footway", L_FOOTWAY, 0}, {"steps", L_STEPS, 0}, {"стълби", L_STEPS, 0}, {"path", L_PATH, 0}, {"trail", L_PATH, 0}, {"marked path", L_PATH, 0}, {"hiking", L_PATH, 0}, {"пътека", L_PATH, 0},
  {"other road", L_STREET, 0}, {"residential", L_STREET, 0}, {"street", L_STREET, 0}, {"улица", L_STREET, 0}, {"service", L_SERVICE, 0}, {"road", L_STREET, 0}, {"major contour", L_CONTOUR100, 0}, {"intermediate contour", L_CONTOUR, 0}, {"minor contour", L_CONTOUR, 0}, {"contour", L_CONTOUR, 0}, {"хоризонтал", L_CONTOUR, 0},
  {"intermittent", L_STREAM, 0}, {"stream", L_STREAM, 0}, {"поток", L_STREAM, 0}, {"ditch", L_STREAM, 0}, {"канал", L_STREAM, 0}, {"canal", L_STREAM, 0}, {"river", L_RIVER, 0}, {"река", L_RIVER, 0}, {"border", L_BORDER, 0}, {"boundary", L_BORDER, 0}, {"граница", L_BORDER, 0},
  {"cables", L_POWER, 0}, {"power", L_POWER, 0}, {"електро", L_POWER, 0}, {"lift", L_LIFT, 0}, {"лифт", L_LIFT, 0}, {"cable car", L_LIFT, 0}, {"rail", L_RAIL, 0}, {"железен път", L_RAIL, 0}, {"cliff", L_CLIFF, 0}};
static const Word AREA_WORDS[] = {
  {"forest", A_FOREST, 0}, {"wood", A_FOREST, 0}, {"гора", A_FOREST, 0}, {"scrub", A_SCRUB, 0}, {"shrub", A_SCRUB, 0}, {"pine-scrub", A_SCRUB, 0}, {"heath", A_SCRUB, 0}, {"клек", A_SCRUB, 0}, {"храсти", A_SCRUB, 0}, {"rock", A_ROCK, 0}, {"stone", A_ROCK, 0}, {"scree", A_ROCK, 0}, {"rubble", A_ROCK, 0}, {"скали", A_ROCK, 0}, {"сипей", A_ROCK, 0}, {"sand", A_ROCK, 0}, {"beach", A_ROCK, 0}, {"пясък", A_ROCK, 0},
  {"wetland", A_WETLAND, 0}, {"marsh", A_WETLAND, 0}, {"swamp", A_WETLAND, 0}, {"блато", A_WETLAND, 0}, {"plantation", A_ORCHARD, 0}, {"orchard", A_ORCHARD, 0}, {"vineyard", A_ORCHARD, 0}, {"farm", A_ORCHARD, 0}, {"arable", A_ORCHARD, 0}, {"нива", A_ORCHARD, 0}, {"park ", A_PARK, 0}, {"парк ", A_PARK, 0}, {"grass", A_ORCHARD, 0}, {"meadow", A_ORCHARD, 0}, {"трева", A_ORCHARD, 0}, {"golf", A_PARK, 0}, {"cemetery", A_PARK, 0}, {"sport", A_PARK, 0}, {"skiing", A_PARK, 0},
  {"lake", A_WATER, 0}, {"large lake", A_WATER, 0}, {"river", A_WATER, 0}, {"water", A_WATER, 0}, {"sea ", A_WATER, 0}, {"ocean", A_WATER, 0}, {"reservoir", A_WATER, 0}, {"езеро", A_WATER, 0}, {"река", A_WATER, 0}, {"море", A_WATER, 0}, {"building", A_INDUSTRY, 0}, {"сграда", A_INDUSTRY, 0}, {"public", A_INDUSTRY, 0}, {"industr", A_INDUSTRY, 0}, {"military", A_INDUSTRY, 0}, {"air", A_INDUSTRY, 0}, {"hospital", A_INDUSTRY, 0}, {"education", A_INDUSTRY, 0},
  {"town", A_URBAN, 0}, {"housing", A_URBAN, 0}, {"residential", A_URBAN, 0}, {"urban", A_URBAN, 0}, {"village", A_URBAN, 0}, {"град", A_URBAN, 0}, {"населено", A_URBAN, 0}, {"parking", A_URBAN, 0}, {"shop", A_URBAN, 0}, {"square", A_URBAN, 0}, {"road", A_URBAN, 0}};

template <size_t N> static const Word* wordOf(const Word (&t)[N], const std::string& s) {
  const Word* best = nullptr; size_t at = std::string::npos;
  for (auto& w : t) {                               // the earliest in the text; of two there, the longer
    std::string k = w.w; bool whole = k.back() == ' '; if (whole) k.pop_back();
    for (size_t p = s.find(k); p != std::string::npos && p <= at; p = s.find(k, p + 1)) {
      if (p && s[p - 1] != ' ' && s[p - 1] != '|' && s[p - 1] != ',' && s[p - 1] != '(' && s[p - 1] != '/') continue;
      if (whole && p + k.size() < s.size() && !strchr(" |,/", s[p + k.size()])) continue;
      if (p < at || strlen(w.w) > strlen(best->w)) { best = &w; at = p; }
      break;
    }
  }
  return best;
}

// the legend of the map: colours, patterns and words for its numbers
bool GarminMap::typ(uint32_t at, uint32_t n) {
  if (n < 0x5b || n > 1500000) return false;
  std::vector<uint8_t> t(n);
  if (!_src->read(at, t.data(), n) || memcmp(&t[2], "GARMIN TYP", 10)) return false;
  int cp = rd16(&t[0x15]);
  std::map<uint32_t, int> order; int top = 0;       // who is drawn over whom
  { uint32_t o = rd32(&t[0x51]), r = rd16(&t[0x55]), z = rd32(&t[0x57]); int l = 1;
    if (r == 5 && o < n && z <= n - o) for (uint32_t i = 0; i + 5 <= z; i += 5) {
      uint32_t ty = t[o + i], m = rd32(&t[o + i + 1]);
      if (!ty) { l++; continue; }
      if (!m) order[ty << 8] = l; else for (int b = 0; b < 32; b++) if (m >> b & 1) order[0x10000 | ty << 8 | b] = l;
      top = std::max(top, l);
    } }
  auto col = [&](uint32_t p) -> uint32_t { return p + 3 <= n ? t[p + 2] << 16 | t[p + 1] << 8 | t[p] : 0; };
  auto words = [&](uint32_t p) {                    // in all its languages
    std::string s;
    if (p + 2 > n) return s;
    uint32_t l = t[p]; if (l & 1) { l >>= 1; p++; } else { l = rd16(&t[p]) >> 2; p += 2; }
    uint32_t e = std::min(n, p + l);
    while (p < e) { p++; s += '|'; while (p < e && t[p]) { if (t[p] >= 32) { if (cp == 65001) s += (char)t[p]; else letterOf(s, t[p], cp); } p++; } p++; }
    return lower(s.c_str());
  };
  static const uint8_t DATA[3] = {0x17, 0x1f, 0x27}, INDEX[3] = {0x33, 0x3d, 0x47};
  for (int k = 0; k < 3; k++) {
    uint32_t d = rd32(&t[DATA[k]]), io = rd32(&t[INDEX[k]]), r = rd16(&t[INDEX[k] + 4]), z = rd32(&t[INDEX[k] + 6]);
    if (r < 3 || r > 6 || io > n || z > n - io || d >= n) continue;
    auto& v = k == 0 ? _points : k == 1 ? _lines : _areas;
    for (uint32_t i = io; i + r <= io + z; i += r) {
      uint32_t w = rd16(&t[i]), o = 0; for (uint32_t b = 2; b < r; b++) o |= (uint32_t)t[i + b] << 8 * (b - 2);
      o += d;
      if (o < d || o + 8 > n) continue;
      GarminType g; g.told = false; g.type = w & 0x2000 ? 0x10000 | (w >> 5 & 0xFF) << 8 | (w & 31) : (w >> 5 & 0x7F) << 8 | (w & 31);
      const uint8_t* p = &t[o]; const Word* q = nullptr;
      if (k == 0) {
        uint32_t pw = p[1], ph = p[2], nc = p[3], ct = p[4], m = 5; auto bpp = [](uint32_t c, uint32_t n) -> uint32_t { return c == 0x10 ? n == 0 ? 1 : n <= 2 ? 2 : n <= 14 ? 4 : 8 : !n ? 16 : n == 1 ? 1 : n <= 3 ? 2 : n <= 15 ? 4 : 8; };
        if (!(p[0] & 4)) continue;
        auto skip = [&](uint32_t n2, uint32_t c2) { m += c2 == 0x20 ? (n2 * 28 + 7) / 8 : n2 * 3; };
        skip(nc, ct); m += (pw * bpp(ct, nc) + 7) / 8 * ph;
        if ((p[0] & 3) == 3 && o + m + 2 < n) { uint32_t n2 = p[m], c2 = p[m + 1]; m += 2; skip(n2, c2); m += (pw * bpp(c2, n2) + 7) / 8 * ph; }
        std::string s = o + m < n ? words(o + m) : ""; q = wordOf(POINTS, s);
        if (!q) continue;
        g.what = q->what; g.arg = q->arg;
        if (g.what == C_CITY && g.type >= 0x100 && g.type < 0x1200 && g.type != 0x200) continue;     // their size is in the number
      } else if (k == 1) {
        static const uint8_t COLORS[8] = {2, 4, 0, 3, 0, 3, 1, 2};
        uint32_t c = p[0] & 7, rows = p[0] >> 3, m = 2 + COLORS[c] * 3; g.color = col(o + 2); bool empty = false;
        if (rows) { if (o + m + rows * 4 > n) continue; empty = c >= 5; for (uint32_t b = 0; b < rows * 4; b++) empty &= !p[m + b]; m += rows * 4; } else { if (o + m >= n) continue; g.arg = p[m]; m += c == 0 || c == 1 || c == 3 || c == 5 ? 2 : 1; }
        std::string s = p[1] & 1 && o + m < n ? words(o + m) : ""; q = wordOf(LINE_WORDS, s); g.told = !s.empty();
        g.what = empty ? (uint8_t)L_NONE : q ? q->what : (uint8_t)L_PLAIN; if (g.type == 0x1600 && g.what == L_FOOTWAY) g.what = L_PATH;                   // empty: a road drawn by other lines, here only to be found
      } else {
        static const uint8_t COLORS[16] = {0, 4, 0, 0, 0, 0, 1, 2, 2, 4, 0, 3, 0, 3, 1, 2};
        uint32_t c = p[0] & 15, m = 1 + COLORS[c] * 3; g.color = col(o + 1); if (c != 6 && c != 7) m += 128;
        std::string s = p[0] & 0x10 && o + m < n ? words(o + m) : ""; q = wordOf(AREA_WORDS, s); g.told = !s.empty();
        size_t a = 0; while (a < s.size() && s[a] == '|') a++;
        int h = atoi(s.c_str() + a); size_t e = a; while (e < s.size() && s[e] >= '0' && s[e] <= '9') e++;
        if (e > a && e < s.size() && s[e] == '-') g.what = A_WATER;      // how deep
        else if (e > a) { static const int H[] = {100, 200, 300, 400, 600, 1000, 1500, 2000, 2500, 3000}; int x = 0; while (x < 10 && h > H[x]) x++; g.what = A_HEIGHT + x; }
        else g.what = q ? q->what : (uint8_t)A_PLAIN;
        auto l = order.find(g.type); g.arg = l != order.end() ? l->second : 0;
      }
      v.push_back(g);
    }
  }
  _layers = std::max(_layers, std::min(top, 12) + 1);
  return true;
}

// the numbers everybody uses, for what the legend leaves out
void GarminMap::usual() {
  auto add = [](std::vector<GarminType>& v, uint32_t t, uint8_t what, uint8_t arg = 0, uint32_t c = 0) { for (auto& g : v) if (g.type == t) { if (!g.told && what && (g.what == L_PLAIN || g.what == A_PLAIN)) g.what = what; return; } GarminType g; g.type = t; g.what = what; g.arg = arg; g.color = c; v.push_back(g); };
  // the last one counts where a type is told twice
  for (auto* v : {&_lines, &_areas, &_points}) { std::stable_sort(v->begin(), v->end(), [](const GarminType& a, const GarminType& b) { return a.type < b.type; }); std::vector<GarminType> o; for (auto& g : *v) if (!o.empty() && o.back().type == g.type) o.back() = g; else o.push_back(g); *v = o; }
  static const uint8_t LINES[][2] = {{0x01, L_MOTORWAY}, {0x02, L_PRIMARY}, {0x03, L_SECONDARY}, {0x04, L_TERTIARY}, {0x05, L_STREET}, {0x06, L_STREET}, {0x07, L_SERVICE}, {0x08, L_STREET}, {0x09, L_PRIMARY}, {0x0a, L_TRACK}, {0x0b, L_PRIMARY}, {0x0c, L_STREET}, {0x14, L_RAIL}, {0x15, L_STREAM}, {0x16, L_PATH}, {0x18, L_STREAM}, {0x1c, L_BORDER}, {0x1d, L_NONE}, {0x1e, L_BORDER},
    {0x1f, L_RIVER}, {0x20, L_CONTOUR}, {0x21, L_CONTOUR}, {0x22, L_CONTOUR100}, {0x26, L_STREAM}, {0x29, L_POWER}};
  for (auto& l : LINES) add(_lines, l[0] << 8, l[1]);
  static const uint8_t AREAS[][2] = {{0x01, A_URBAN}, {0x02, A_URBAN}, {0x03, A_URBAN}, {0x04, A_INDUSTRY}, {0x05, A_URBAN}, {0x06, A_INDUSTRY}, {0x07, A_INDUSTRY}, {0x08, A_URBAN}, {0x0a, A_INDUSTRY}, {0x0b, A_INDUSTRY}, {0x0c, A_INDUSTRY}, {0x0e, A_INDUSTRY}, {0x13, A_INDUSTRY}, {0x17, A_PARK}, {0x18, A_PARK}, {0x19, A_PARK}, {0x1a, A_PARK}, {0x28, A_WATER}, {0x32, A_WATER},
    {0x3c, A_WATER}, {0x3d, A_WATER}, {0x3e, A_WATER}, {0x3f, A_WATER}, {0x40, A_WATER}, {0x41, A_WATER}, {0x42, A_WATER}, {0x43, A_WATER}, {0x44, A_WATER}, {0x46, A_WATER}, {0x47, A_WATER}, {0x48, A_WATER}, {0x49, A_WATER}, {0x4b, A_LAND}, {0x4c, A_WATER}, {0x4e, A_ORCHARD}, {0x4f, A_SCRUB}, {0x50, A_FOREST}, {0x51, A_WETLAND}, {0x53, A_ROCK}};
  for (auto& a : AREAS) add(_areas, a[0] << 8, a[1], a[1] == (int)A_WATER || a[1] == (int)A_INDUSTRY ? _layers - 1 : a[1] != (int)A_LAND && _layers > 1 ? 1 : 0);
  static const uint16_t POINTS2[][3] = {{0x2b03, C_CAMP, 0}, {0x2c02, C_SIGHT, 1}, {0x2c04, C_SIGHT, 1}, {0x2c0b, C_CHURCH, 0}, {0x2c0c, C_WATER, 0}, {0x2e05, C_PHARMACY, 0}, {0x2f01, C_FUEL, 0}, {0x2f04, C_STOP, 0}, {0x2f08, C_STOP, 0}, {0x2f0b, C_PARKING, 0}, {0x2f0c, C_INFO, 0}, {0x2f17, C_STOP, 0}, {0x3001, C_POLICE, 0}, {0x3002, C_HOSPITAL, 0}, {0x4c00, C_INFO, 0}, {0x4800, C_CAMP, 0}, {0x4a00, C_CAMP, 0},
    {0x5000, C_WATER, 1}, {0x5100, C_VIEW, 0}, {0x5200, C_VIEW, 0}, {0x6402, C_NONE, 0}, {0x6403, C_CHURCH, 0}, {0x6404, C_CHURCH, 0}, {0x640a, C_SIGHT, 0}, {0x6411, C_TOWER, 0}, {0x6414, C_WATER, 1}, {0x6508, C_FALL, 0}, {0x650c, C_HAMLET, 0}, {0x6511, C_WATER, 1}, {0x6601, C_CAVE, 0}, {0x6616, C_PEAK, 1}, {0x660b, C_HAMLET, 0}, {0x661a, C_NONE, 0}};
  for (auto& p : POINTS2) add(_points, p[0], p[1], p[2]);
  for (auto* v : {&_lines, &_areas, &_points}) std::sort(v->begin(), v->end(), [](const GarminType& a, const GarminType& b) { return a.type < b.type; });
}
GarminType GarminMap::point(uint32_t t) const {
  GarminType g = look(_points, t);
  if (g.type || t >= 0x10000) return g;
  int k = t >> 8; g.type = t;
  auto set = [&](uint8_t c, uint8_t p) { g.what = c; g.arg = p; };
  if (k >= 1 && k <= 8) set(C_CITY, k <= 6 ? 2 : k == 7 ? 1 : 0); else if (k == 9 || k == 10) set(C_TOWN, k == 9 ? 1 : 0); else if (k >= 11 && k <= 16) set(C_VILLAGE, k <= 13 ? 1 : 0); else if (k == 17 || k == 0x28) set(C_HAMLET, 0);
  else if (k == 0x2a) set(C_FOOD, 0); else if (k == 0x2b) set(C_HOTEL, 0); else if (k == 0x2c) set(C_SIGHT, 0); else if (k == 0x2e) set(C_SHOP, 0);
  return g;
}

// ---------------------------------------------------------------- the list of names

int GarminMap::letter(const char* s) {
  uint32_t c = nextCp(s);
  return c >= 0x430 && c < 0x450 ? c - 0x430 : c >= 'a' && c <= 'z' ? 32 + c - 'a' : c >= '0' && c <= '9' ? 58 + c - '0' : 68 + (c & 3);
}
static bool wordChar(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c >= 0x400 && c < 0x530) || (c >= 0xC0 && c < 0x250); }

void GarminMap::place(uint16_t k, const Shape& q, Place& p) {
  GarminType g = point(q.type);
  p = Place(); p.cat = g.what; p.prio = g.arg; p.at = world(q.lon, q.lat); p.name = label(k, q, POINT);
  if (p.cat == C_PEAK || p.cat == C_SADDLE || (p.cat == C_HUT && !p.name.empty() && p.name.back() != ')')) { p.ele = height(p.name); if (p.cat == C_PEAK && p.prio == 1 && p.ele >= 2000 && !p.name.empty()) p.prio = 2; }
}

bool GarminMap::listOpen() {
  _tried = true;
  uint8_t h[LIST_HEAD];
  if (!_list || !_list->open(false) || !_list->get(0, h, sizeof(h)) || memcmp(h, "L2NAMES3", 8) || rd32(h + 8) != _stamp || rd32(h + 12) != CHAINS) return false;
  for (int i = 0; i < CHAINS; i++) _chain[i] = rd32(h + 16 + i * 4);
  return _have = true;
}
void GarminMap::listDrop() { free(_open); _open = nullptr; _build = false; _seen = {}; }
int GarminMap::listing() const { return !_build || _sheets.empty() ? -1 : (int)((uint64_t)_at_sheet * 1000 / _sheets.size()); }

bool GarminMap::listAdd(int c, const uint8_t* rec, int n) {
  uint8_t* b = _open + (size_t)c * BLOCK; int used = rd16(b + 4);
  if (6 + used + n > (int)BLOCK) {                  // full: to the card, the next one points back to it
    if (!_list->put(_end, b, BLOCK)) return false;
    memset(b, 0, BLOCK); b[0] = _end; b[1] = _end >> 8; b[2] = _end >> 16; b[3] = _end >> 24;
    _end += BLOCK; used = 0;
  }
  memcpy(b + 6 + used, rec, n); used += n; b[4] = used; b[5] = used >> 8;
  return true;
}
bool GarminMap::listPut(const Place& p) {
  uint8_t r[80]; int n = std::min<size_t>(p.name.size(), 60);
  auto w32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) r[o + i] = v >> 8 * i; };
  r[0] = p.cat; r[1] = p.prio; w32(2, p.at.x); w32(6, p.at.y); r[10] = p.ele; r[11] = p.ele >> 8; r[12] = n; memcpy(r + 13, p.name.data(), n);
  if (p.cat < CATS && p.cat != C_NONE && !listAdd(LETTERS + p.cat, r, 13 + n)) return false;
  uint8_t done[LETTERS / 8 + 1] = {}; std::string l = lower(p.name.c_str()); bool before = false;
  for (const char* s = l.c_str(); *s;) {
    const char* at = s; bool w = wordChar(nextCp(s));
    if (w && !before) { int c = letter(at); if (!(done[c / 8] >> c % 8 & 1)) { done[c / 8] |= 1 << c % 8; if (!listAdd(c, r, 13 + n)) return false; } }
    before = w;
  }
  return true;
}
bool GarminMap::listStep(int subs) {
  if (!_src || !_list || _have) return false;
  if (!_build) {
    if (_tried || listOpen()) return false;
    uint8_t zero[LIST_HEAD] = {};
    if (!(_open = (uint8_t*)calloc(CHAINS, BLOCK)) || !_list->open(true) || !_list->put(0, zero, LIST_HEAD)) { listDrop(); return false; }     // no memory, or a full card: without a list then
    _build = true; _end = LIST_HEAD; _at_sheet = _at_sub = 0; _seen.clear();
  }
  bool good = true;
  Sub s; Place p;
  for (int i = 0; i < subs && good && _at_sheet < (int)_sheets.size(); i++) {
    const Sheet& t = _sheets[_at_sheet]; const Level& l = t.levels[0]; int streets = t.net3_n / 3;
    if (_at_sub < l.count) {
      if (loadPart({(uint16_t)_at_sheet, (uint16_t)(l.first + _at_sub)}, s, true)) each(s, POINT, [&](const Shape& q) {
        place(_at_sheet, q, p);
        if (!p.name.empty() || (p.cat != C_NONE && p.cat < CATS && p.cat != C_PEAK && p.cat != C_SADDLE && p.cat != C_SIGHT && p.cat != C_TOWER && p.cat != C_INFO)) good = listPut(p);
        return good;
      });
      _at_sub++;
    } else if (_at_sub - l.count < streets) {       // the roads with names; where they are: the middle of a piece
      uint8_t b[24] = {}; uint32_t o = 0;
      for (int k = 0; k < 8 && good && _at_sub - l.count < streets; k++, _at_sub++) {
        if (!rd(t.net3 + (_at_sub - l.count) * 3, b, 3)) continue;
        uint32_t w = rd24(b); o = (w & 0x3FFFFF) << t.net_m;
        if (w >> 22 || o + 12 > t.net1_n) continue;
        memset(b, 0, sizeof(b));
        if (!rd(t.net1 + o, b, std::min<uint32_t>(sizeof(b), t.net1_n - o))) continue;
        uint32_t name = rd24(b) & 0x3FFFFF; int at = 0; while (at < 12 && !(b[at + 2] & 0x80)) at += 3;
        if (at >= 12 || !name) continue;
        int c = at + 3 + 4; while (c < 18 && !(b[c] & 0x80)) c++;
        c++;
        int sub = c + 3 <= (int)sizeof(b) ? (int)rd16(b + c + 1) - 1 : -1;
        const std::vector<Cut>* v = cuts(_at_sheet);
        if (!v || sub < 0 || sub >= (int)v->size() || std::find(_seen.begin(), _seen.end(), name) != _seen.end()) continue;
        if (_seen.size() < 4000) _seen.push_back(name);
        p = Place(); p.cat = C_STREET; p.at = world((*v)[sub].lon, (*v)[sub].lat); p.name = text(t, name);
        if (!p.name.empty()) good = listPut(p);
      }
    } else { _at_sheet++; _at_sub = 0; _seen.clear(); }
    if (_failed > 5) good = false;
  }
  if (good && _at_sheet >= (int)_sheets.size()) {
    uint8_t h[LIST_HEAD] = {}; memcpy(h, "L2NAMES3", 8);
    auto w32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) h[o + i] = v >> 8 * i; };
    w32(8, _stamp); w32(12, CHAINS);
    for (int c = 0; c < CHAINS && good; c++) {
      uint8_t* b = _open + (size_t)c * BLOCK; _chain[c] = 0;
      if (!rd16(b + 4)) continue;
      good = _list->put(_end, b, BLOCK); _chain[c] = _end; w32(16 + c * 4, _end); _end += BLOCK;
    }
    good = good && _list->flush() && _list->put(0, h, LIST_HEAD) && _list->flush();         // the head last: a list cut short is not taken for a whole one
    listDrop(); _have = good;
    return false;
  }
  if (!good) { listDrop(); return false; }
  return true;
}
template <class F> bool GarminMap::listEach(int c, F f) {
  std::vector<uint8_t> b(BLOCK); int guard = 0;
  for (uint32_t at = _chain[c]; at >= LIST_HEAD && guard < 20000; guard++) {
    if (!_list->get(at, b.data(), BLOCK)) return false;
    uint32_t used = std::min<uint32_t>(rd16(&b[4]), BLOCK - 6);
    for (uint32_t o = 6; o + 13 <= 6 + used;) { int n = b[o + 12]; if (o + 13 + n > 6 + used) break; f(&b[o], n); o += 13 + n; }
    uint32_t back = rd32(&b[0]);
    if (back >= at) break;                          // they only point back
    at = back;
  }
  return true;
}
static void readPlace(const uint8_t* r, int n, Place& p) { p = Place(); p.cat = r[0]; p.prio = r[1]; p.at.x = rd32(r + 2); p.at.y = rd32(r + 6); p.ele = (int16_t)rd16(r + 10); p.name.assign((const char*)r + 13, n); }

// Greek names are written with Latin letters in more ways than one: Volos and Bolos, Thessaloniki and Thessalonike, Stavros and Stayros. All of them come out the same
static std::string alike(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    char c = s[i], n = i + 1 < s.size() ? s[i + 1] : 0;
    if ((c == 'a' || c == 'e') && n && strchr("vbfuy", n)) { o += c == 'a' ? "af" : "ef"; i++; continue; }
    if (c == 'o' && (n == 'u' || n == 'y')) { c = 'u'; i++; }
    else if (n == 'h' && (c == 'p' || c == 'c' || c == 'k' || c == 't')) { c = c == 'p' ? 'f' : c == 't' ? 't' : 'h'; i++; }
    else if (c == 'e' || c == 'y') c = 'i';
    else if (c == 'b') c = 'v';
    if (o.empty() || o.back() != c) o += c;
  }
  return o;
}
void GarminMap::find(const char* text, Pt from, std::vector<Place>& out, int max) {
  std::string q = lower(text);
  while (!q.empty() && q.back() == ' ') q.pop_back();
  if (!_have || q.empty()) return;
  Finder r(q, from, max); Place p;
  std::vector<uint32_t> want; for (const char* s = q.c_str(); *s;) want.push_back(nextCp(s));
  auto low = [](uint32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0x410 && c < 0x430) ? c + 32 : c >= 0x400 && c < 0x410 ? c + 80 : c; };
  const std::string soft = _greek ? alike(q) : "";
  auto look = [&](const uint8_t* rec, int n) {
    char name[64]; n = std::min(n, 63); memcpy(name, rec + 13, n); name[n] = 0;
    bool before = false;
    for (const char* s = name; *s;) {
      const char* at = s; bool w = wordChar(nextCp(s));
      if (w && !before) {
        const char* m = at; size_t i = 0; while (i < want.size() && *m && low(nextCp(m)) == want[i]) i++;
        if (i == want.size()) { const char* z = m; readPlace(rec, n, p); r.add(std::move(p), !*m || !wordChar(nextCp(z))); return; }
        if (soft.size() > 2) { std::string l = alike(lower(at)); if (!l.compare(0, soft.size(), soft)) { readPlace(rec, n, p); r.add(std::move(p), l.size() == soft.size() || !wordChar((uint8_t)l[soft.size()])); return; } }
      }
      before = w;
    }
  };
  static const char* const SAME[] = {"vb", "iey", "fp", "hck", "uo"};
  std::string first(1, q[0]);                       // the lists where it may be
  if (soft.size() > 2) for (auto* x : SAME) if (x[0] == soft[0]) for (const char* c = x; *c; c++) if (first.find(*c) == std::string::npos) first += *c;
  if ((uint8_t)q[0] >= 0x80) listEach(letter(q.c_str()), look); else for (char c : first) { char one[2] = {c, 0}; listEach(letter(one), look); }
  r.done(out);
}

void GarminMap::nearest(uint8_t cat, Pt from, std::vector<Place>& out, int max) {
  if (!_src || cat >= CATS) return;
  std::vector<Place> got; float far = 1e9f;
  auto trim = [&] { std::sort(got.begin(), got.end(), [](const Place& a, const Place& b) { return a.dist < b.dist; }); if ((int)got.size() > max) got.resize(max); if ((int)got.size() == max) far = got.back().dist; };
  auto add = [&](Place&& p) { if (p.dist < far && p.dist < 40000) { got.push_back(std::move(p)); if ((int)got.size() >= max * 3) trim(); } };
  if (_have) listEach(LETTERS + cat, [&](const uint8_t* r, int n) { Pt at((int)rd32(r + 2), (int)rd32(r + 6)); float d = metresBetween(from, at); if (d < far) { Place p; readPlace(r, n, p); p.dist = d; add(std::move(p)); } });
  else {                                            // no list yet: what is around, from the map itself
    int m = (int)(5000 / unitMetres(from.y)); std::vector<Ref> v; Sub s;
    subs({from.x - m, from.y - m}, {from.x + m, from.y + m}, 17, v);
    for (size_t i = 0; i < v.size() && i < 400; i++) if (loadPart(v[i], s, true)) each(s, POINT, [&](const Shape& q) { if (point(q.type).what == cat) { Place p; place(v[i].sheet, q, p); p.dist = metresBetween(from, p.at); add(std::move(p)); } return true; });
  }
  trim();
  for (auto& p : got) out.push_back(std::move(p));
}

// ---------------------------------------------------------------- the roads

bool GarminMap::wayBegin(size_t bytes) {
  wayEnd();
  if (bytes / BLOCK > BLOCKS) blocks(std::min<uint32_t>(bytes / BLOCK, 512));       // without it the search is only slower
  return _roads;
}
void GarminMap::wayEnd() {
  if (_blk.size() > BLOCKS) blocks(BLOCKS);
  _used = {}; _tab = Tables(); _road = NONE; _road_pts = {};
}

uint32_t GarminMap::pack(uint16_t sheet, uint32_t ofs) {
  size_t i = 0; while (i < _used.size() && _used[i] != sheet) i++;
  if (i == _used.size()) { if (i >= 254) return NONE; _used.push_back(sheet); }
  return ofs < 1u << 24 ? (uint32_t)i << 24 | ofs : NONE;
}
bool GarminMap::tables(uint16_t k, uint32_t at) {
  if (_tab.sheet == k && _tab.at == at) return true;
  const Sheet& s = _sheets[k]; uint8_t h[9];
  _tab.sheet = 0xFFFF;
  if (at + 9 > s.nod1_n || !rd(s.nod1 + at, h, 9)) return false;
  _tab.lon = sgn24(rd24(h + 1)); _tab.lat = sgn24(rd24(h + 4)); _tab.a = h[7]; _tab.b = h[8];
  uint32_t n = _tab.a * s.tab_a + _tab.b * 3;
  if (at + 9 + n > s.nod1_n) return false;
  _tab.t.resize(n);
  if (n && !rd(s.nod1 + at + 9, _tab.t.data(), n)) return false;
  _tab.sheet = k; _tab.at = at;
  return true;
}

bool GarminMap::node(uint32_t id, RoadNode& nd, std::vector<RoadEdge>& out) {
  out.clear();
  if (id >> 24 >= _used.size()) return false;
  uint16_t k = _used[id >> 24]; const Sheet& s = _sheets[k]; uint32_t ofs = id & 0xFFFFFF;
  uint8_t b[512 + 16] = {};                         // an arc is read to its end before it is checked
  if (ofs + 8 > s.nod1_n) return false;
  uint32_t n = std::min<uint32_t>(512, s.nod1_n - ofs);
  if (!rd(s.nod1 + ofs, b, n)) return false;
  uint32_t at = (ofs + (1u << s.align) + ((uint32_t)b[0] << s.align)) & ~((1u << s.align) - 1);
  if (!tables(k, at)) return false;
  uint8_t fl = b[1]; uint32_t p = 2; int lon, lat;
  if (fl & 0x20) { lon = sgn16(b + 2); lat = sgn16(b + 4); p = 6; }
  else { uint32_t v = rd24(b + 2); lon = v & 0xFFF; lat = v >> 12; if (lon & 0x800) lon -= 0x1000; if (lat & 0x800) lat -= 0x1000; p = 5; }
  lon += _tab.lon; lat += _tab.lat;
  nd.p = world(lon, lat); nd.adj = 0; nd.other = NONE; nd.ele = 0;
  if (fl & 0x40) {
    bool first = true, large = false, have = false, last_sign = false; int road = 0;
    while (p + 5 < n) {
      uint8_t f = b[p++], c = b[p++]; bool end = c & 0x80, forward = f & 0x40, fresh = first || f & 0x80; uint32_t to = NONE;
      if (c & 0x40) { int i = c & 63; if (i == 63) i = b[p++]; if (i < _tab.b) to = pack(k, rd24(&_tab.t[_tab.a * s.tab_a + i * 3]) << s.nod_m); }
      else { int d = ((c & 63) << 8 | b[p++]); if (d & 0x2000) d -= 0x4000; d *= 1 << s.nod_m; if ((int64_t)ofs + d >= 0 && ofs + d < s.nod1_n) to = pack(k, ofs + d); }
      if (fresh) road = b[p++];
      uint32_t len; bool curve = f & 0x20;
      if ((f & 0x38) == 0x38) {
        uint32_t l = b[p++];
        if (!(l & 0x80)) { len = (l & 0x7F) | b[p++] << 7; curve = true; }
        else if (l & 0x40) { len = (l & 63) | b[p] << 6 | b[p + 1] << 14; p += 2; curve = true; }
        else { len = (l & 63) | b[p++] << 6; curve = false; }
      } else len = (f & 0x18) << 5 | b[p++];
      if (first) { large = !(f & 0x80); have = false; }
      if (fresh || forward != last_sign) { if (large) p++; else if (have) have = false; else { p++; have = true; } }        // which way it leaves
      if (curve) { if (p < n && !(b[p] & 0xE0)) p++; p++; }
      if (p > n) break;
      if (to != NONE && road < _tab.a) {
        const uint8_t* a = &_tab.t[road * s.tab_a]; uint32_t w = rd24(a); int cls = a[3] >> 4 & 7, sp = a[3] & 7, no = s.tab_a >= 5 ? a[4] : 0; bool one = a[3] & 8;
        static const uint8_t KMH[8] = {6, 20, 40, 56, 72, 93, 108, 128};
        RoadEdge e{}; e.to = to; e.len = (uint32_t)((len + .5f) * s.unit); e.geom = pack(k, (w & 0x3FFFFF) << s.net_m); e.speed = KMH[sp]; e.name = 1;
        e.cls = cls >= 4 ? (sp >= 6 ? 0 : 1) : cls == 3 ? 2 : cls == 2 ? 3 : cls == 1 ? 4 : sp == 0 ? 13 : sp == 1 ? 12 : sp == 2 ? 6 : 5;
        e.rough = e.cls == 12 ? 1 : 0;
        bool against = one && !forward;
        e.flags = (no & 0x10 || e.cls == 0 ? 0 : 1) | (no & 0x20 || against || e.cls == 0 ? 0 : 2) | (no & 1 || against || e.cls == 13 ? 0 : 4);
        out.push_back(e);
      }
      first = false; last_sign = forward;
      if (end) break;
    }
  }
  if (fl & 0x08) for (size_t j = 0; j < _sheets.size(); j++) {      // at the edge of the sheet: the same crossing in the next one
    const Sheet& o = _sheets[j];
    if (j == k || !o.nod3_n || lon < o.w - 4 || lon > o.e + 4 || lat < o.s - 4 || lat > o.n + 4) continue;
    uint8_t r[9];
    for (uint32_t i = 0; i + o.nod3_r <= o.nod3_n; i += o.nod3_r) {
      if (!rd(o.nod3 + i, r, 9)) break;
      if (sgn24(rd24(r)) != lon || sgn24(rd24(r + 3)) != lat) continue;
      RoadEdge e{}; e.to = pack(j, rd24(r + 6) << o.nod_m); e.geom = NONE; e.flags = 7; e.speed = 50; e.cls = 7;
      if (e.to != NONE) out.push_back(e);
      break;
    }
  }
  nd.n = out.size();
  return true;
}

// the whole road, from the pieces of its lines
bool GarminMap::roadPoints(uint32_t geom) {
  if (_road == geom) return !_road_pts.empty();
  _road = geom; _road_pts.clear();
  if (geom == NONE || geom >> 24 >= _used.size()) return false;
  uint16_t k = _used[geom >> 24]; const Sheet& s = _sheets[k]; uint32_t o = geom & 0xFFFFFF;
  uint8_t b[256]; uint32_t n = o < s.net1_n ? std::min<uint32_t>(sizeof(b), s.net1_n - o) : 0, p = 0;
  if (n < 12 || !rd(s.net1 + o, b, n)) return false;
  while (p + 3 < n && !(b[p + 2] & 0x80)) p += 3;
  p += 3 + 4;
  if (p >= n) return false;
  int count = b[p] & 0x7F;
  while (p < n && !(b[p] & 0x80)) p++;
  p++;
  Sub sub; int have = -1;
  for (int i = 0; i < count && p + 3 <= n; i++, p += 3) {
    int line = b[p], at = (int)rd16(b + p + 1) - 1;
    if (at < 0 || at >= s.total) return false;
    if (have != at) { if (!load({k, (uint16_t)at}, sub)) return false; have = at; }
    int c = 0; bool got = false;
    each(sub, LINE, [&](const Shape& q) {
      if (q.ext) return false;
      if (++c < line) return true;
      if (c == line && q.label & 0x800000 && (q.label & 0x3FFFFF) << s.net_m == o) { got = true; walk(sub, q, [&](int lon, int lat, bool) { Pt w = world(lon, lat); if (_road_pts.empty() || _road_pts.back().x != w.x || _road_pts.back().y != w.y) _road_pts.push_back(w); }); }
      return false;
    });
    if (!got) break;
  }
  return !_road_pts.empty();
}
static bool same(Pt a, Pt b) { return abs(a.x - b.x) <= 2 && abs(a.y - b.y) <= 2; }
static float between(const std::vector<Pt>& p, int a, int b) { float m = 0, u = unitMetres(p[a].y); for (int i = a; i < b; i++) m += hypotf(p[i + 1].x - p[i].x, p[i + 1].y - p[i].y) * u; return m; }

bool GarminMap::shape(const RoadEdge& e, Pt from, Pt to, std::vector<Pt>& out) {
  out.clear();
  if (e.geom == NONE || !roadPoints(e.geom)) { out = {from, to}; return true; }
  auto& r = _road_pts; std::vector<int> a, b;
  for (int i = 0; i < (int)r.size(); i++) { if (same(r[i], from)) a.push_back(i); if (same(r[i], to)) b.push_back(i); }
  int ba = -1, bb = -1; float bd = 1e18f;           // a road may pass a place twice: the piece as long as told
  for (int i : a) for (int j : b) if (i != j) { float d = fabsf(between(r, std::min(i, j), std::max(i, j)) - e.len); if (d < bd) { bd = d; ba = i; bb = j; } }
  if (ba < 0) { out = {from, to}; return true; }
  for (int i = ba;; i += ba < bb ? 1 : -1) { out.push_back(r[i]); if (i == bb) break; }
  out.front() = from; out.back() = to;
  return true;
}
std::string GarminMap::road(uint32_t geom) {
  if (geom == NONE || geom >> 24 >= _used.size()) return "";
  Shape q; const Sheet& s = _sheets[_used[geom >> 24]]; q.label = 0x800000 | (geom & 0xFFFFFF) >> s.net_m;
  return label(_used[geom >> 24], q, LINE);
}

uint32_t GarminMap::firstNode(uint32_t geom) {
  uint16_t k = _used[geom >> 24]; const Sheet& s = _sheets[k]; uint32_t o = geom & 0xFFFFFF, n = o < s.net1_n ? s.net1_n - o : 0, p = 0; uint8_t b[3];
  auto byte = [&](uint32_t i) -> int { uint8_t v; return i < n && rd(s.net1 + o + i, &v, 1) ? v : -1; };
  auto word = [&](uint32_t i) { int a = byte(i), c = byte(i + 1); return a < 0 || c < 0 ? 0 : a | c << 8; };
  while (p < 30 && !(byte(p + 2) & 0x80)) p += 3;
  p += 3; int fl = byte(p); p += 4;
  if (fl < 0 || !(fl & 0x40)) return NONE;
  int lines = 0, v; do { v = byte(p++); if (v < 0) return NONE; lines += v & 0x7F; } while (!(v & 0x80));
  p += lines * 3;
  if (fl & 0x10) {                                  // houses: skipped
    int a = byte(p + 1); p += 2;
    for (int i = 0; i < 3; i++) switch (a >> (2 + 2 * i) & 3) { case 0: p += 1 + byte(p); break; case 1: p += 2 + word(p); break; case 2: p += i == 0 ? s.zip_w : i == 1 ? s.city_w : 1; break; default: break; }
  }
  int m = byte(p++); if (m < 0) return NONE;
  uint32_t at = 0; for (int i = 0; i <= (m & 3); i++) at |= (uint32_t)std::max(0, byte(p + i)) << 8 * i;
  uint8_t h[4];
  if (at + 4 > s.nod2_n || !rd(s.nod2 + at, h, 4) || !(h[0] & 1)) return NONE;
  (void)b;
  return pack(k, rd24(h + 1) << s.nod_m);
}

bool GarminMap::snap(Pt p, int mode, Snap& best) {
  best = Snap();
  static const int FAR[] = {250, 1000, 3000, 8000};
  float unit = unitMetres(p.y); std::vector<Ref> v; Sub s;
  struct Near { float d; uint32_t geom; };
  for (int far : FAR) {
    int m = (int)(far / unit); std::vector<Near> c;
    subs({p.x - m, p.y - m}, {p.x + m, p.y + m}, 17, v);
    if (v.size() > 250) v.resize(250);
    for (auto& r : v) {
      if (!load(r, s)) continue;
      const Sheet& t = _sheets[r.sheet];
      each(s, LINE, [&](const Shape& q) {
        if (q.ext) return false;
        if (!(q.label & 0x800000)) return true;
        Pt a; bool have = false; float d = 1e18f;
        walk(s, q, [&](int lon, int lat, bool) {
          Pt b = world(lon, lat);
          if (have) { float ux = b.x - a.x, uy = b.y - a.y, l = ux * ux + uy * uy, k = l > 0 ? ((float)(p.x - a.x) * ux + (float)(p.y - a.y) * uy) / l : 0; k = k < 0 ? 0 : k > 1 ? 1 : k; float ex = a.x + ux * k - p.x, ey = a.y + uy * k - p.y; d = std::min(d, ex * ex + ey * ey); }
          a = b; have = true;
        });
        d = sqrtf(d) * unit;
        if (d > far) return true;
        uint32_t g = pack(r.sheet, (q.label & 0x3FFFFF) << t.net_m);
        if (g == NONE) return true;
        for (auto& x : c) if (x.geom == g) { x.d = std::min(x.d, d); return true; }
        c.push_back({d, g});
        if (c.size() > 80) { std::sort(c.begin(), c.end(), [](const Near& a, const Near& b) { return a.d < b.d; }); c.resize(40); }
        return true;
      });
    }
    std::sort(c.begin(), c.end(), [](const Near& a, const Near& b) { return a.d < b.d; });
    for (size_t i = 0; i < c.size() && i < 30; i++) {
      if (!roadPoints(c[i].geom)) continue;
      std::vector<Pt> r = _road_pts; uint32_t id = firstNode(c[i].geom);
      if (id == NONE || r.size() < 2) continue;
      // its crossings, one after another along the road
      std::vector<std::pair<uint32_t, Pt>> seen; std::vector<uint32_t> todo{id}; std::vector<RoadEdge> es; RoadNode nd;
      while (!todo.empty() && seen.size() < 600) {
        uint32_t x = todo.back(); todo.pop_back(); bool old = false;
        for (auto& y : seen) old |= y.first == x;
        if (old || !node(x, nd, es)) continue;
        seen.push_back({x, nd.p});
        for (auto& e : es) if (e.geom == c[i].geom) todo.push_back(e.to);
      }
      // where on it we are
      int seg = 0; float bk = 0, bd = 1e18f;
      for (int j = 0; j + 1 < (int)r.size(); j++) { float ux = r[j + 1].x - r[j].x, uy = r[j + 1].y - r[j].y, l = ux * ux + uy * uy, k = l > 0 ? ((float)(p.x - r[j].x) * ux + (float)(p.y - r[j].y) * uy) / l : 0; k = k < 0 ? 0 : k > 1 ? 1 : k; float ex = r[j].x + ux * k - p.x, ey = r[j].y + uy * k - p.y, d = ex * ex + ey * ey; if (d < bd) { bd = d; seg = j; bk = k; } }
      int ia = -1, ib = -1; uint32_t a = NONE, b = NONE;
      for (auto& y : seen) for (int j = 0; j < (int)r.size(); j++) if (same(r[j], y.second)) { if (j <= seg && j > ia) { ia = j; a = y.first; } if (j > seg && (ib < 0 || j < ib)) { ib = j; b = y.first; } }
      if (a == NONE || b == NONE) {                 // past its last crossing: that one then
        int x = a == NONE ? ib : ia, y = -1; uint32_t w = NONE; if (x < 0) continue;
        for (auto& z : seen) for (int j = 0; j < (int)r.size(); j++) if (j != x && same(r[j], z.second) && (y < 0 || abs(j - x) < abs(y - x))) { y = j; w = z.first; }
        if (y < 0) continue;
        if (a == NONE) { ia = ib; a = b; ib = y; b = w; seg = ia; bk = 0; } else { ib = ia; b = a; ia = y; a = w; seg = ib - 1; bk = 1; }
        if (ia > ib) continue;
      }
      Snap q; q.a = a; q.b = b; q.fwd = q.bwd = RoadEdge{};
      if (!node(a, nd, es)) continue;
      for (auto& e : es) if (e.to == b && e.geom == c[i].geom && !q.fwd.len) q.fwd = e;
      if (!node(b, nd, es)) continue;
      for (auto& e : es) if (e.to == a && e.geom == c[i].geom && !q.bwd.len) q.bwd = e;
      q.can_fwd = q.fwd.len && q.fwd.flags >> mode & 1; q.can_bwd = q.bwd.len && q.bwd.flags >> mode & 1;
      if (!q.can_fwd && !q.can_bwd) continue;
      if (!q.fwd.len) q.fwd = q.bwd;
      if (!q.bwd.len) q.bwd = q.fwd;
      q.at = {r[seg].x + (int)((r[seg + 1].x - r[seg].x) * bk), r[seg].y + (int)((r[seg + 1].y - r[seg].y) * bk)};
      q.off = metresBetween(p, q.at); q.shape.assign(r.begin() + ia, r.begin() + ib + 1); q.len = between(r, ia, ib); q.along = between(r, ia, seg) + metresBetween(r[seg], q.at);
      best = q;
      return true;
    }
  }
  return false;
}

}  // namespace l2
