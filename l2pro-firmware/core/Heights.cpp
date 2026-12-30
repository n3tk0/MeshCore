// SPDX-License-Identifier: GPL-3.0-only
#include "Heights.h"
#include <math.h>
#include <string.h>

namespace l2 {

bool Heights::open(MapSource* s) {
  _src = nullptr; for (auto& b : _b) b.id = -1;
  uint8_t h[32];
  if (!s || !s->read(0, h, 32) || memcmp(h, "L2H1", 4)) return false;
  _top = (int32_t)rd32(h + 4); _left = (int32_t)rd32(h + 8); _step = rd32(h + 12); _cols = rd32(h + 16); _rows = rd32(h + 20);
  if (!_step || _step > 10000 || !_cols || !_rows || _cols > 4000 || _rows > 4000 || _top > 90000000 || _top < -90000000 || _left < -180000000 || _left > 180000000) return false;
  _src = s;
  return true;
}
bool Heights::covers(double lat, double lon) const {
  double y = (_top - lat * 1e6) / _step, x = (lon * 1e6 - _left) / _step;
  return _src && x >= 0 && y >= 0 && x < (double)_cols * N && y < (double)_rows * N;
}
const Heights::Block* Heights::block(int32_t id) {
  Block* b = &_b[0];
  for (auto& q : _b) { if (q.id == id) { q.used = ++_clock; return &q; } if (q.used < b->used) b = &q; }
  b->id = -1;
  uint8_t t[4], h[4], raw[(N + 1) * (N + 1) * 12 / 8 + 8];
  if (!_src->read(32 + 4 * id, t, 4)) return nullptr;
  uint32_t at = rd32(t); if (!at || !_src->read(at, h, 4)) return nullptr;
  int low = (int16_t)rd16(h), bits = h[2], cells = (N + 1) * (N + 1);
  if (bits > 12) return nullptr;
  uint32_t n = (cells * bits + 7) / 8;
  memset(raw, 0, sizeof(raw));
  if (n && !_src->read(at + 4, raw, n)) return nullptr;
  b->v.resize(cells);
  for (int i = 0; i < cells; i++) { uint32_t o = i * bits; b->v[i] = low + 2 * (int)(rd24(raw + o / 8) >> (o % 8) & ((1u << bits) - 1)); }
  b->id = id; b->used = ++_clock;
  return b;
}
float Heights::at(double lat, double lon) {
  if (!covers(lat, lon)) return NO_HEIGHT;
  double y = (_top - lat * 1e6) / _step, x = (lon * 1e6 - _left) / _step;
  int r = (int)y, c = (int)x; float fy = y - r, fx = x - c;
  const Block* b = block(r / N * _cols + c / N);
  if (!b) return NO_HEIGHT;
  const int16_t* v = &b->v[(r % N) * (N + 1) + c % N];
  return (v[0] * (1 - fx) + v[1] * fx) * (1 - fy) + (v[N + 1] * (1 - fx) + v[N + 2] * fx) * fy;
}

float zone(const Profile& p, int i, float mhz) {
  float a = p.metres * i / Profile::N, b = p.metres - a;
  return p.metres > 0 ? sqrtf(299.79f / mhz * a * b / p.metres) : 0;
}
bool profile(float (*height)(void*, double, double), void* of, double lat0, double lon0, float ant0, double lat1, double lon1, float ant1, float mhz, Profile& p) {
  static constexpr float BENT = 2 * 6371000.f * 4 / 3;     // the air bends the wave: the Earth is as if a third larger
  p = Profile(); p.metres = metresBetween(toWorld(lat0, lon0), toWorld(lat1, lon1));
  for (int i = 0; i <= Profile::N; i++) {
    double k = (double)i / Profile::N; float h = height(of, lat0 + (lat1 - lat0) * k, lon0 + (lon1 - lon0) * k);
    if (h <= NO_HEIGHT) return false;
    float a = p.metres * i / Profile::N; p.h[i] = h + a * (p.metres - a) / BENT;
  }
  p.line0 = p.h[0] + ant0; p.line1 = p.h[Profile::N] + ant1; p.worst = 99;
  for (int i = 1; i < Profile::N; i++) {
    float z = zone(p, i, mhz), free = p.line0 + (p.line1 - p.line0) * i / Profile::N - p.h[i], k = z > .1f ? free / z : 99;
    if (k < p.worst) { p.worst = k; p.worst_at = p.metres * i / Profile::N; p.over = free; }
  }
  float v = -p.worst * 1.41421f;
  if (v > -.78f) p.loss = 6.9f + 20 * log10f(sqrtf((v - .1f) * (v - .1f) + 1) + v - .1f);
  return true;
}
Sight sight(const Profile& p) { return p.worst >= .6f ? SG_FREE : p.worst >= 0 ? SG_EDGE : SG_BLOCKED; }

}  // namespace l2
