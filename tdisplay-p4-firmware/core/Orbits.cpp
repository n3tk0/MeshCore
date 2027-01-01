// SPDX-License-Identifier: GPL-3.0-only
#include "Orbits.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

static constexpr uint32_t GPS_EPOCH = 315964800, LEAP = 18, WEEK = 604800;

uint32_t utcOf(int y, int m, int d, int h, int mi, int s) {
  if (m <= 2) y--;
  int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (uint32_t)((int64_t)(era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + s);
}
void orbitsPath(uint32_t utc, char out[48]) {
  int days = utc / 86400, y = 1970;
  for (;; y++) { int n = y % 4 ? 365 : 366; if (days < n) break; days -= n; }      // until 2099
  snprintf(out, 48, "rinex/%d/%03d/brdc%03d0.%02dn.gz", y, days + 1, days + 1, y % 100);
}
int gzStart(const uint8_t* p, size_t n) {
  if (n < 18 || p[0] != 0x1F || p[1] != 0x8B || p[2] != 8) return 0;
  size_t i = 10;
  if (p[3] & 4) i += 2 + (p[10] | p[11] << 8);
  for (int bit = 8; bit <= 16; bit *= 2) if (p[3] & bit) { while (i < n && p[i]) i++; i++; }      // its name, a remark
  if (p[3] & 2) i += 2;
  return i + 8 < n ? (int)i : 0;
}
uint32_t httpDate(const char* s) {
  static const char M[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  int d, y, h, m, sec; char mon[4];
  const char* c = strchr(s, ',');
  if (!c || sscanf(c + 1, "%d %3s %d %d:%d:%d", &d, mon, &y, &h, &m, &sec) != 6 || strlen(mon) != 3) return 0;
  const char* at = strstr(M, mon);
  if (!at || (at - M) % 3 || d < 1 || d > 31 || y < 2026 || y > 2099 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60) return 0;
  return utcOf(y, (int)(at - M) / 3 + 1, d, h, m, sec);
}

namespace {
// a number of 19 places, with D for the exponent; false = there is none
bool number(const char* line, int len, int at, double& v) {
  char b[20]; int n = 0;
  for (int i = at; i < at + 19 && i < len; i++) { char c = line[i]; if (c == 'D' || c == 'd') c = 'E'; if (c != ' ') b[n++] = c; }
  b[n] = 0; char* end;
  v = strtod(b, &end);
  return n && !*end && isfinite(v);
}
struct Packer {
  uint8_t* p; bool ok = true;
  explicit Packer(uint8_t* to) : p(to) {}
  // v in units of 2^exp, as a whole number of so many bytes
  void put(int at, int bytes, bool sign, double v, int exp) {
    double x = round(ldexp(v, -exp)), top = ldexp(1, bytes * 8 - (sign ? 1 : 0));
    if (!(x < top && x >= (sign ? -top : 0))) { ok = false; return; }
    int64_t k = (int64_t)x;
    for (int i = 0; i < bytes; i++) p[at + i] = (uint8_t)(k >> (8 * i));
  }
};
uint32_t word(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
}

int Orbits::add(const char* t, size_t n, uint32_t utc) {
  static constexpr double PI = 3.14159265358979323846;
  static const float URA[] = {2.4f, 3.4f, 4.85f, 6.85f, 9.65f, 13.65f, 24, 48, 96, 192, 384, 768, 1536, 3072, 6144};
  const char *p = t, *end = t + n; int good = 0;
  auto line = [&](const char*& s, int& len) {
    if (p >= end) return false;
    const char* e = (const char*)memchr(p, '\n', end - p); if (!e) e = end;
    s = p; len = (int)(e - p); if (len && s[len - 1] == '\r') len--;
    p = e < end ? e + 1 : end;
    return true;
  };
  const char* s; int len;
  do if (!line(s, len)) return 0; while (len < 73 || strncmp(s + 60, "END OF HEADER", 13));
  while (line(s, len)) {
    int id, y, mo, d, h, m; float sec; char head[24];
    double v[8][4]; bool ok = len >= 60;
    snprintf(head, sizeof(head), "%.*s", len < 22 ? len : 22, s);
    ok = ok && sscanf(head, "%2d %d %d %d %d %d %f", &id, &y, &mo, &d, &h, &m, &sec) == 7 && id >= 1 && id <= MAX && y >= 0 && y < 100 && mo >= 1 && mo <= 12;
    for (int k = 1; k < 4; k++) ok = ok && number(s, len, 3 + 19 * k, v[0][k]);
    bool whole = true;
    for (int r = 1; r < 8; r++) { if (!line(s, len)) { whole = false; break; } for (int k = 0; k < 4; k++) if (!number(s, len, 3 + 19 * k, v[r][k]) && r < 7) ok = false; }
    if (!whole) break;
    if (!ok) continue;
    const double toe = v[3][0], week = v[5][2];
    if (!(toe >= 0 && toe < WEEK && week >= 2400 && week < 6000) || v[6][1] != 0) continue;         // not healthy
    uint32_t at = GPS_EPOCH - LEAP + (uint32_t)week * WEEK + (uint32_t)toe, was = sat[id - 1].toe;
    auto far = [&](uint32_t x) { return x > utc ? x - utc : utc - x; };
    if (far(at) > GOOD_S || (was && far(was) < far(at))) { good++; continue; }
    uint32_t toc = (utcOf(2000 + y, mo, d, h, m, (int)sec) - GPS_EPOCH) % WEEK;                     // this file counts in the time of the GPS already
    int ura = 0; while (ura < 15 && v[6][0] > URA[ura]) ura++;
    uint8_t b[72] = {}; Packer q(b);
    q.put(4, 4, false, v[2][3], -19); q.put(8, 4, false, v[2][1], -33);
    q.put(12, 4, true, v[4][2] / PI, -31); q.put(16, 4, true, v[1][3] / PI, -31); q.put(20, 4, true, v[4][0] / PI, -31); q.put(24, 4, true, v[3][2] / PI, -31); q.put(28, 4, true, v[4][3] / PI, -43);
    q.put(32, 2, true, v[1][2] / PI, -43); q.put(34, 2, true, v[5][0] / PI, -43);
    q.put(36, 2, true, v[2][0], -29); q.put(38, 2, true, v[2][2], -29); q.put(40, 2, true, v[4][1], -5); q.put(42, 2, true, v[1][1], -5); q.put(44, 2, true, v[3][1], -29); q.put(46, 2, true, v[3][3], -29);
    q.put(48, 2, false, toe, 4); q.put(50, 2, false, (uint32_t)week % 1024, 0); q.put(52, 4, false, toc, 4);
    q.put(56, 4, true, v[0][1], -31); q.put(60, 2, true, v[0][2], -43); q.put(62, 1, true, v[0][3], -55); q.put(63, 1, true, v[6][2], -31);
    q.put(64, 2, false, v[6][3], 0); b[66] = (uint8_t)ura; b[68] = (uint8_t)id; b[69] = 3;           // 3 = it can be used
    if (!q.ok) continue;
    uint32_t sum = 0; for (int i = 4; i < 72; i += 4) sum += word(b + i);
    for (int i = 0; i < 4; i++) b[i] = (uint8_t)(sum >> (8 * i));                                    // "reserved" in the description, but the makers' own file has the sum of the rest there
    sat[id - 1].toe = at; memcpy(sat[id - 1].body, b, 72);
    good++;
  }
  return good;
}
int Orbits::count(uint32_t utc) const { int n = 0, i = 0; uint8_t b[LEN]; while (next(i, utc, b)) n++; return n; }
int Orbits::next(int& i, uint32_t utc, uint8_t out[LEN]) const {
  for (; i < MAX; i++) {
    const One& o = sat[i];
    if (!o.toe || !utc || (o.toe > utc ? o.toe - utc : utc - o.toe) > GOOD_S) continue;
    out[0] = 0xBA; out[1] = 0xCE; out[2] = 72; out[3] = 0; out[4] = 0x08; out[5] = 0x07;
    memcpy(out + 6, o.body, 72);
    uint32_t sum = (0x07u << 24) + (0x08u << 16) + 72;
    for (int k = 0; k < 72; k += 4) sum += word(o.body + k);
    for (int k = 0; k < 4; k++) out[78 + k] = (uint8_t)(sum >> (8 * k));
    i++;
    return LEN;
  }
  return 0;
}

}  // namespace l2
