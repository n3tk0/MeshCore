// SPDX-License-Identifier: GPL-3.0-only
#include "MapFile.h"
#include "Canvas.h"
#include <algorithm>
#include <math.h>
#include <string.h>

namespace l2 {

static constexpr double TAU = 6.283185307179586;
static constexpr uint32_t BLOCK = 2048;

Pt toWorld(double lat, double lon) {
  lat = lat > 85 ? 85 : lat < -85 ? -85 : lat;
  double a = lat * TAU / 360;
  Pt p;
  p.x = (int32_t)((lon / 360 + .5) * WORLD); p.y = (int32_t)((.5 - log(tan(TAU / 8 + a / 2)) / TAU) * WORLD);
  return p;
}
void toLatLon(Pt p, double& lat, double& lon) {
  lon = ((double)p.x / WORLD - .5) * 360;
  lat = atan(sinh(TAU / 2 * (1 - 2 * (double)p.y / WORLD))) * 360 / TAU;
}
float unitMetres(int32_t y) { return 40075016.7f / WORLD / coshf(3.14159265f * (1 - 2 * (float)y / WORLD)); }
float metresBetween(Pt a, Pt b) { float dx = b.x - a.x, dy = b.y - a.y; return sqrtf(dx * dx + dy * dy) * unitMetres(a.y / 2 + b.y / 2); }
int bearing(Pt a, Pt b) { int d = (int)lroundf(atan2f(b.x - a.x, a.y - b.y) * 57.29578f); return (d + 360) % 360; }

std::string lower(const char* s) {
  std::string o;
  while (*s) {
    uint32_t c = nextCp(s);
    if ((c >= 'A' && c <= 'Z') || (c >= 0x410 && c < 0x430)) c += 32; else if (c >= 0x400 && c < 0x410) c += 80;
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63)); }
  }
  return o;
}

bool MapFile::open(MapSource* src) {
  _src = nullptr; _s.clear(); _k.clear(); _blocks = 0;
  uint8_t h[1024];
  if (!src->read(0, h, sizeof(h)) || memcmp(h, "L2MAP1\0\0", 8)) return false;
  _date = rd32(h + 8);
  uint32_t n = rd32(h + 12);
  if (n > 30) return false;
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t* p = h + 16 + i * 32;
    Section s; s.z = rd32(p + 4); s.x = rd32(p + 8); s.y = rd32(p + 12); s.nx = rd32(p + 16); s.ny = rd32(p + 20); s.index = rd32(p + 24);
    if (!memcmp(p, "FIND", 4)) { _blocks = s.x; _find = s.index; continue; }
    int k = !memcmp(p, "MAP ", 4) ? MAP : !memcmp(p, "POI ", 4) ? POI : !memcmp(p, "ROAD", 4) ? ROAD : !memcmp(p, "MAIN", 4) ? MAIN : KINDS;
    if (k == KINDS || s.z > 14 || !s.nx || !s.ny || s.nx > 4096 || s.ny > 4096) continue;
    _s.push_back(s); _k.push_back(k);
  }
  if (!section(MAP, 14)) return false;
  _src = src;
  return true;
}
const MapFile::Section* MapFile::section(Kind k, int z) const {
  for (size_t i = 0; i < _s.size(); i++) if (_k[i] == k && (int)_s[i].z == z) return &_s[i];
  return nullptr;
}
bool MapFile::inside(Pt p) const {
  const Section* s = section(MAP, 14);
  return s && p.x >> 12 >= (int32_t)s->x && p.x >> 12 < (int32_t)(s->x + s->nx) && p.y >> 12 >= (int32_t)s->y && p.y >> 12 < (int32_t)(s->y + s->ny);
}
bool MapFile::tile(const Section& s, int x, int y, std::vector<uint8_t>& out, bool roads_only) {
  out.clear();
  x -= s.x; y -= s.y;
  if (!_src || x < 0 || y < 0 || x >= (int)s.nx || y >= (int)s.ny) return true;
  uint8_t b[8];
  if (!_src->read(s.index + (y * s.nx + x) * 4, b, 8)) return false;
  uint32_t a = rd32(b), e = rd32(b + 4);
  if (e <= a) return true;
  if (e - a > 600000) return false;
  if (roads_only && e - a > 12) {
    uint8_t h[8];
    if (!_src->read(a, h, 8)) return false;
    e = std::min(e, a + 12 + rd16(h) * 16 + rd32(h + 4) * 12);
  }
  out.resize(e - a);
  if (_src->read(a, out.data(), e - a)) return true;
  out.clear();
  return false;
}

bool MapFile::bare(const Section& s, int x, int y) {
  if (!_src) return false;
  x -= s.x; y -= s.y; int full = 0;                 // a single empty tile is only a field
  for (int j = -1; j <= 1; j++) {
    int a = x - 1, n = 3; uint8_t b[16];
    if (a < 0) { n += a; a = 0; }
    if (a + n > (int)s.nx) n = (int)s.nx - a;
    if (n <= 0 || y + j < 0 || y + j >= (int)s.ny) continue;
    if (!_src->read(s.index + ((y + j) * s.nx + a) * 4, b, (n + 1) * 4)) return false;
    for (int i = 0; i < n; i++) if (rd32(b + 4 * i + 4) > rd32(b + 4 * i)) { if (!j && a + i == x) return false; full++; }
  }
  return full < 6;
}

bool MapFile::record(uint32_t ofs, Place& p) {
  uint8_t b[128];
  if (!_src->read(ofs, b, sizeof(b))) return false;
  p.cat = b[0]; p.prio = b[1]; p.at.x = rd32(b + 2); p.at.y = rd32(b + 6); p.ele = (int16_t)rd16(b + 10);
  int n = b[12];
  if (n > 60) return false;
  p.name.assign((char*)b + 13, n);
  int m = b[13 + n];
  if (m > 50) return false;
  p.near_to.assign((char*)b + 14 + n, m);
  return true;
}

static bool worse(const std::pair<float, Place>& a, const std::pair<float, Place>& b) { return a.first < b.first; }
void Finder::add(Place&& p, bool whole) {
  p.dist = metresBetween(_from, p.at);
  float w = sqrtf(p.dist / 1000 + 1);
  w *= p.cat == C_CITY ? .1f : p.cat == C_TOWN ? .3f : p.cat == C_VILLAGE ? .5f : p.cat == C_HUT ? .4f : p.cat == C_PEAK ? (p.prio >= 2 ? .2f : .6f) : p.cat == C_STREET ? 2 : 1;
  if (whole) w *= .6f;
  if ((int)_r.size() >= _most && w * .3f >= _r.front().first) return;
  if (lower(p.name.c_str()) == _q) w *= .3f;
  _r.push_back({w, std::move(p)});
  std::push_heap(_r.begin(), _r.end(), worse);
  if ((int)_r.size() > _most) { std::pop_heap(_r.begin(), _r.end(), worse); _r.pop_back(); }
}
void Finder::done(std::vector<Place>& out) {
  std::sort(_r.begin(), _r.end(), worse);
  for (auto& x : _r) out.push_back(std::move(x.second));
  _r.clear();
}

void MapFile::find(const char* text, Pt from, std::vector<Place>& out, int max) {
  out.clear();
  std::string q = lower(text);
  while (!q.empty() && q.back() == ' ') q.pop_back();
  if (!_src || q.empty() || !_blocks) return;
  std::string key = q.substr(0, 24);
  if (q.size() > 24) while (!key.empty() && (q[key.size()] & 0xC0) == 0x80) key.pop_back();
  std::vector<uint8_t> b(BLOCK);
  // the last block that begins before the word: the first match may be in it
  uint32_t lo = 0, hi = _blocks;
  while (hi - lo > 1) {
    uint32_t m = (lo + hi) / 2; uint8_t h[32];
    if (!_src->read(_find + m * BLOCK, h, sizeof(h))) return;
    std::string f((char*)h + 1, std::min<int>(h[0], 24));
    if (f < key) lo = m; else hi = m;
  }
  struct Got { uint32_t ofs; bool whole; };
  std::vector<Got> got;
  bool over = false;
  for (uint32_t k = lo; k < _blocks && !over && got.size() < 600; k++) {
    if (!_src->read(_find + k * BLOCK, b.data(), BLOCK)) return;
    for (uint32_t i = 0; i + 5 < BLOCK && b[i];) {
      int n = b[i];
      if (i + 5 + n > BLOCK) break;
      int c = memcmp(b.data() + i + 1, key.data(), std::min<size_t>(n, key.size()));
      if (!c && n >= (int)key.size()) got.push_back({rd32(b.data() + i + 1 + n), n == (int)key.size()});
      else if (c > 0) { over = true; break; }
      i += 5 + n;
    }
  }
  std::sort(got.begin(), got.end(), [](const Got& a, const Got& b2) { return a.ofs < b2.ofs; });
  Finder r(q, from, max);
  uint32_t last = 0;
  for (auto& g : got) {
    if (g.ofs == last) continue;
    last = g.ofs;
    Place p;
    if (!record(g.ofs, p)) continue;
    std::string l = lower(p.name.c_str());
    if (l.find(q) == std::string::npos) continue;
    r.add(std::move(p), g.whole);
  }
  r.done(out);
}

void MapFile::nearest(uint8_t cat, Pt from, std::vector<Place>& out, int max) {
  out.clear();
  const Section* s = _src ? section(POI, 12) : nullptr;
  if (!s) return;
  int shift = 14, cx = from.x >> shift, cy = from.y >> shift;
  float side = (1 << shift) * unitMetres(from.y);
  std::vector<uint8_t> b;
  for (int ring = 0; ring < 7; ring++) {
    if ((int)out.size() >= max && out[max - 1].dist < (ring - 1) * side) break;    // nothing nearer can come
    for (int j = -ring; j <= ring; j++) for (int i = -ring; i <= ring; i++) {
      if (std::max(abs(i), abs(j)) != ring) continue;
      if (!tile(*s, cx + i, cy + j, b)) continue;
      for (size_t o = 0; o + 9 <= b.size();) {
        int n = b[o + 8];
        if (o + 9 + n > b.size()) break;
        if (b[o] == cat) {
          Place p; p.cat = cat; p.prio = b[o + 1]; p.at.x = ((cx + i) << shift) + rd16(&b[o + 2]); p.at.y = ((cy + j) << shift) + rd16(&b[o + 4]); p.ele = (int16_t)rd16(&b[o + 6]);
          p.name.assign((char*)&b[o + 9], n); p.dist = metresBetween(from, p.at);
          out.push_back(p);
        }
        o += 9 + n;
      }
    }
    std::sort(out.begin(), out.end(), [](const Place& a, const Place& c) { return a.dist < c.dist; });
    if ((int)out.size() > max * 4) out.resize(max * 4);
  }
  if ((int)out.size() > max) out.resize(max);
}

}  // namespace l2
