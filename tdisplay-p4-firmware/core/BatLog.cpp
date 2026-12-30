// SPDX-License-Identifier: GPL-3.0-only
#include "BatLog.h"
#include <math.h>
#include <string.h>

namespace l2 {

static constexpr const char *FILE_NAME = "battery.dat", *TMP_NAME = "battery.tmp";
static constexpr int REC = 8;
static uint8_t sum(const uint8_t* b) { uint8_t c = 0x5A; for (int i = 0; i < 7; i++) c = (c << 1 | c >> 7) ^ b[i]; return c; }

bool BatLog::put(const char* name, const BatPoint& p) {
  uint8_t b[REC];
  memcpy(b, &p.ts, 4); memcpy(b + 4, &p.mv, 2); b[6] = p.pct; b[7] = sum(b);
  return _fs.append(name, b, REC);
}
void BatLog::begin() {
  _p.clear();
  _fs.remove(TMP_NAME);
  long n = _fs.size(FILE_NAME);
  _file = n > 0 ? n / REC : 0;
  if (n > 0 && n % REC) { _fs.remove(FILE_NAME); _file = 0; return; }   // cut in the middle of a record: the rest would be read shifted
  uint8_t b[REC * 32];
  for (int i = _file > KEEP ? _file - KEEP : 0; i < _file;) {
    int r = _fs.read(FILE_NAME, (long)i * REC, b, sizeof(b)) / REC;
    if (r <= 0) break;
    for (int k = 0; k < r; k++) {
      const uint8_t* q = b + k * REC;
      BatPoint p;
      memcpy(&p.ts, q, 4); memcpy(&p.mv, q + 4, 2); p.pct = q[6];
      if (q[7] != sum(q) || p.pct > 100) continue;
      while (!_p.empty() && _p.back().ts >= p.ts) _p.pop_back();   // as in add(): the clock was set back
      _p.push_back(p);
    }
    i += r;
  }
}
void BatLog::add(uint32_t now, int mv, int pct) {
  if (!due(now) || pct < 0) return;
  while (!_p.empty() && _p.back().ts >= now) _p.pop_back();   // the clock was set back
  BatPoint p = {now, (uint16_t)mv, (uint8_t)pct};
  _p.push_back(p);
  if ((int)_p.size() > KEEP) _p.erase(_p.begin(), _p.begin() + 12);
  if (_file < 2 * KEEP) { if (put(FILE_NAME, p)) _file++; return; }
  bool ok = true;
  _fs.remove(TMP_NAME);
  for (auto& q : _p) ok = ok && put(TMP_NAME, q);
  if (ok && _fs.rename(TMP_NAME, FILE_NAME)) _file = _p.size(); else _fs.remove(TMP_NAME);
}
float BatLog::trend(uint32_t now) const {
  // a straight line through the readings since the direction changed, six hours at most
  int n = _p.size();
  if (n < 7 || now > _p[n - 1].ts + GAP_S) return 0;
  int dir = 0, from = n - 1;
  int ext = _p[n - 1].pct;
  for (int i = n - 2; i >= 0 && _p[i + 1].ts - _p[i].ts <= GAP_S && _p[n - 1].ts - _p[i].ts <= 6 * 3600; i--) {
    int d = _p[n - 1].pct - _p[i].pct;
    if (!dir && abs(d) >= 2) dir = d > 0 ? 1 : -1;
    if (dir > 0 && _p[i].pct > ext + 1) break;
    if (dir < 0 && _p[i].pct < ext - 1) break;
    if (dir > 0 ? _p[i].pct < ext : dir < 0 ? _p[i].pct > ext : false) ext = _p[i].pct;
    from = i;
  }
  if (!dir || _p[n - 1].ts - _p[from].ts < 1800) return 0;
  double sx = 0, sy = 0, xx = 0, xy = 0; int k = n - from;
  for (int i = from; i < n; i++) { double x = (_p[i].ts - _p[from].ts) / 3600.0, y = _p[i].pct; sx += x; sy += y; xx += x * x; xy += x * y; }
  double d = k * xx - sx * sx, s = d > 0 ? (k * xy - sx * sy) / d : 0;
  return s * dir > 0.2 ? (float)s : 0;
}

}  // namespace l2
