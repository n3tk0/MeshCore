// SPDX-License-Identifier: GPL-3.0-only
#include "Canvas.h"
#pragma GCC optimize("O2")          // every pixel goes through here: speed before size
#include "assets.h"
#include "emoji.h"
#include <string.h>
#include <math.h>

namespace l2 {

uint32_t nextCp(const char*& s) {
  const uint8_t* p = (const uint8_t*)s;
  int n; uint32_t c;
  if (p[0] < 0x80) { s++; return p[0]; }
  if ((p[0] & 0xE0) == 0xC0) { n = 1; c = p[0] & 0x1F; }
  else if ((p[0] & 0xF0) == 0xE0) { n = 2; c = p[0] & 0x0F; }
  else if ((p[0] & 0xF8) == 0xF0) { n = 3; c = p[0] & 0x07; }
  else { s++; return 0xFFFD; }
  for (int i = 1; i <= n; i++) {
    if ((p[i] & 0xC0) != 0x80) { s += i; return 0xFFFD; }
    c = (c << 6) | (p[i] & 0x3F);
  }
  s += n + 1;
  return c;
}

uint32_t nextSign(const char*& s) {
  uint32_t c = nextCp(s);
  if (c == 0xFFFD && !*s) return 0x200D;           // a name cut in the middle of a sign: nothing instead of a box
  const char* q = s;
  if (c >= 0x1F1E6 && c <= 0x1F1FF) {              // the letters of a flag: ours is a picture, the others are read
    if (c == 0x1F1E7 && nextCp(q) == 0x1F1EC) { s = q; c = EMO_FLAG; } else return 'A' + c - 0x1F1E6;
  } else if (c >= 0x2190) while ((uint8_t)*s >= 0xE0) {   // what only changes the sign before it
    uint32_t n = nextCp(q);
    if (n == 0x200D) { if (*q) nextCp(q); }
    else if (!(n >= 0xFE00 && n <= 0xFE0F) && n != 0x20E3 && !(n >= 0x1F3FB && n <= 0x1F3FF) && !(n >= 0xE0020 && n <= 0xE007F)) break;
    s = q;
  }
  if (c < 0x2190) return c;
  int a = 0, b = sizeof(EMO_OF) / sizeof(EMO_OF[0]) - 1;
  while (a <= b) { int m = (a + b) / 2; if (EMO_OF[m].cp == c) return EMO + EMO_OF[m].i; if (EMO_OF[m].cp < c) a = m + 1; else b = m - 1; }
  return c;
}
void clipText(std::string& s, size_t bytes) { if (s.size() <= bytes) return; while (bytes && ((uint8_t)s[bytes] & 0xC0) == 0x80) bytes--; s.resize(bytes); }
size_t lastSign(const char* s) { const char *p = s, *at = s; while (*p) { at = p; nextSign(p); } return at - s; }
void dropSign(std::string& s) { if (!s.empty()) s.resize(lastSign(s.c_str())); }

static const Glyph* find(const Font& f, uint32_t cp) {
  // the Latin and the Cyrillic letters stand in one piece each, at the same place in all fonts: no search
  uint32_t k = cp - 0x20 < 0x5F ? cp - 0x20 : cp - 0x400 < 0x60 ? cp - 0x400 + 102 : f.n;
  if (k < f.n && f.g[k].cp == cp) return &f.g[k];
  int a = 0, b = f.n - 1;
  while (a <= b) {
    int m = (a + b) / 2;
    if (f.g[m].cp == cp) return &f.g[m];
    if (f.g[m].cp < cp) a = m + 1; else b = m - 1;
  }
  return nullptr;
}
static bool invisible(uint32_t cp) { return cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F) || cp < 32; }
static int adv16(const Font& f, uint32_t cp, const Glyph*& g) {
  g = cp >= EMO ? nullptr : find(f, cp);
  return g ? g->adv16 : invisible(cp) ? 0 : cp >= EMO ? (EMO_SIZE + 2) * 16 : f.ascent * 12;   // an unknown sign is a small box
}
static int adv16(const Font& f, uint32_t cp) { const Glyph* g; return adv16(f, cp, g); }

// n / 15 without a division, rounded towards 0 as the division does; for -945..945
static inline int by15(int n) { return (n * 4370 + (n < 0 ? 65535 : 0)) >> 16; }
static inline uint16_t over(uint16_t d, uint16_t c, int a) {     // a 1..14
  int r = d >> 11, g = (d >> 5) & 63, b = d & 31;
  r += by15(((c >> 11) - r) * a); g += by15((((c >> 5) & 63) - g) * a); b += by15(((c & 31) - b) * a);
  return r << 11 | g << 5 | b;
}
static inline void run(uint16_t* p, int n, uint16_t c) {
  typedef uint32_t __attribute__((may_alias)) two;
  if (n > 0 && ((uintptr_t)p & 2)) { *p++ = c; n--; }
  two* q = (two*)p; const uint32_t cc = (uint32_t)c << 16 | c;
  for (; n >= 16; n -= 16, q += 8) { q[0] = cc; q[1] = cc; q[2] = cc; q[3] = cc; q[4] = cc; q[5] = cc; q[6] = cc; q[7] = cc; }
  for (; n >= 2; n -= 2) *q++ = cc;
  if (n > 0) *(uint16_t*)q = c;
}

int Canvas::size = 0;
void Canvas::stretch(int percent, int top, int foot) {
  _lh = _h; _span = 0; _top = top; _foot = foot;
  if (percent <= 100) return;
  _span = _h - top - foot; _lspan = _span * 100 / percent; _lh = top + _lspan + foot;
}
void Canvas::clip(int x, int y, int w, int h) {
  const int y0 = real(y), y1 = real(y + h);
  _cx0 = x < 0 ? 0 : x; _cy0 = y0 < 0 ? 0 : y0;
  _cx1 = x + w > _w ? _w : x + w; _cy1 = y1 > _h ? _h : y1;
  _list = y >= _top && y + h <= _top + _lspan;
}
void Canvas::blend(int x, int y, uint16_t c, int a) {
  if (x < _cx0 || x >= _cx1 || y < _cy0 || y >= _cy1 || a <= 0) return;
  for (int j = 0; j < K; j++) for (int i = 0; i < K; i++) { uint16_t& d = _px[(y * K + j) * _pw + x * K + i]; d = a >= 15 ? c : over(d, c, a); }
}
void Canvas::pblend(int x, int y, uint16_t c, int a) {
  if (x < _cx0 * K || x >= _cx1 * K || y < _cy0 * K || y >= _cy1 * K || a <= 0) return;
  uint16_t& d = _px[y * _pw + x];
  d = a >= 15 ? c : over(d, c, a);
}
void Canvas::fill(int x, int y, int w, int h, uint16_t c) {
  if (_span) { const int a = real(y), b = real(y + h); if (h > 3) h = b - a; y = a; }        // a line stays as thin as it is
  box(x, y, w, h, c);
}
void Canvas::box(int x, int y, int w, int h, uint16_t c) {
  int x0 = x < _cx0 ? _cx0 : x, x1 = x + w > _cx1 ? _cx1 : x + w;
  int y0 = y < _cy0 ? _cy0 : y, y1 = y + h > _cy1 ? _cy1 : y + h;
  if (x0 >= x1 || y0 >= y1) return;
#ifndef ARDUINO
  if (on_box) on_box(x0, y0, x1 - x0, y1 - y0);
#endif
  pbox(x0 * K, y0 * K, (x1 - x0) * K, (y1 - y0) * K, c);
}
void Canvas::pbox(int x, int y, int w, int h, uint16_t c) {
  int x0 = x < _cx0 * K ? _cx0 * K : x, x1 = x + w > _cx1 * K ? _cx1 * K : x + w;
  int y0 = y < _cy0 * K ? _cy0 * K : y, y1 = y + h > _cy1 * K ? _cy1 * K : y + h;
  if (x0 >= x1 || y0 >= y1) return;
  if (x1 - x0 == _pw) { run(_px + y0 * _pw, (y1 - y0) * _pw, c); return; }
  for (int j = y0; j < y1; j++) run(_px + j * _pw + x0, x1 - x0, c);
}
// How a corner of radius r looks, row by row: where it begins, how many soft pixels it has and how strong they are. Roots are
// slow, and the same few radii come back in every picture: they stay.
struct Corner { uint8_t r, from[Canvas::ROUND_MAX * K], n[Canvas::ROUND_MAX * K], soft[Canvas::ROUND_MAX * K * 2]; };
static const Corner& corner(int r) {
  static Corner kept[8];
  Corner& k = kept[r & 7];
  if (k.r == r) return k;
  k.r = r;
  uint8_t* to = k.soft;
  for (int j = 0, from = r; j < r; j++) {
    auto part = [&](int i) { float d = sqrtf((r - i - .5f) * (r - i - .5f) + (r - j - .5f) * (r - j - .5f)); return (int)((r + .5f - d) * 15); };
    while (from > 0 && part(from - 1) > 0) from--;                  // further down it begins further left
    k.from[j] = from; k.n[j] = 0;
    for (int i = from, a; i < r && (a = part(i)) < 15; i++) { *to++ = a; k.n[j]++; }
  }
  return k;
}
void Canvas::round(int x, int y, int w, int h, int r, uint16_t c) {
  if (_span) {
    const int a = real(y), b = real(y + h);
    if (h <= 14) y = (a + b - h) / 2;                                // a dot, a mark, a timer
    else {
      if (r * 2 >= h) { const int d = b - a - w; if (d > 0) { x -= d / 2; w += d; } r = b - a; }      // a pill or a circle stays one
      y = a; h = b - a;
    }
  }
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  if (r > ROUND_MAX) r = ROUND_MAX;
  if (x >= _cx1 || x + w <= _cx0 || y >= _cy1 || y + h <= _cy0 || w <= 0 || h <= 0) return;
#ifndef ARDUINO
  if (on_box) { int x0 = std::max(x, _cx0), y0 = std::max(y, _cy0); on_box(x0, y0, std::min(x + w, _cx1) - x0, std::min(y + h, _cy1) - y0); }
#endif
  x *= K; y *= K; w *= K; h *= K; r *= K;          // the rest in pixels: soft edges of the panel's own size
  pbox(x, y + r, w, h - 2 * r, c);
  // each row of the corners: a few soft pixels, and from the first full one on a straight run to the other side
  const Corner& k = corner(r); const uint8_t* a = k.soft;
  for (int j = 0; j < r; j++) {
    const int y0 = y + j, y1 = y + h - 1 - j;
    int i = k.from[j];
    for (int n = k.n[j]; n; n--, i++, a++) {
      pblend(x + i, y0, c, *a); pblend(x + w - 1 - i, y0, c, *a);
      pblend(x + i, y1, c, *a); pblend(x + w - 1 - i, y1, c, *a);
    }
    pbox(x + i, y0, w - 2 * i, 1, c); pbox(x + i, y1, w - 2 * i, 1, c);
  }
}
void Canvas::ring(int cx, int cy, int r, int width, uint16_t c) {
  cy = real(cy) * K + K / 2; cx = cx * K + K / 2; r *= K; width *= K;
  const int64_t o = r + width;
  const int y0 = cy - o < _cy0 * K ? _cy0 * K : (int)(cy - o), y1 = cy + o >= _cy1 * K ? _cy1 * K : (int)(cy + o + 1);
  // the root of the row before is nearly the one of this row; from 2000 up the float ones differ from the whole ones
  int xo = -1, xi = -1;
  auto root = [&](int64_t v, int& last) {
    if (v <= 0) return last = 0;
    if (o > 2000 || last < 0) return last = (int)sqrtf((float)v);
    int x = last, n = (int)v;
    while ((x + 1) * (x + 1) <= n) x++;
    while (x * x > n) x--;
    return last = x;
  };
  for (int y = y0; y < y1; y++) {
    const int64_t dy = (int64_t)y - cy, out = o * o - dy * dy;      // the middle can be far off the screen
    if (out <= 0) continue;
    root(out, xo); root((int64_t)r * r - dy * dy, xi);
    pbox(cx - xo, y, xo - xi, 1, c); pbox(cx + xi, y, xo - xi, 1, c);
  }
}
void Canvas::alpha4(int x, int y, int w, int h, uint32_t ofs, uint16_t c) {
  const uint8_t* p = ALPHA + ofs;                   // how it is packed: pack() in tools/gen_assets.py; x, y, w, h in pixels
  const int cx0 = _cx0 * K, cx1 = _cx1 * K, cy0 = _cy0 * K, cy1 = _cy1 * K;
  const int i0 = x < cx0 ? cx0 - x : 0, i1 = x + w > cx1 ? cx1 - x : w, j0 = y < cy0 ? cy0 - y : 0, j1 = y + h > cy1 ? cy1 - y : h;
  if (i0 >= i1 || j0 >= j1) return;
  uint16_t under = 0, have = 0, mixed[16];          // what is below is mostly one colour: each of its mixtures is made once
  uint16_t* row = _px + y * _pw + x;                // of the row j; only touched inside the clip
  int half = -1;
  auto next = [&]() __attribute__((always_inline)) { if (half >= 0) { int a = half; half = -1; return a; } int b = *p++; half = b & 15; return b >> 4; };
  for (int i = 0, j = 0; j < j1;) {
    const int a = next();
    if (a == 0 || a == 14) {
      for (int n = next() + (a ? 3 : 1); n && j < j1;) {
        const int k = n < w - i ? n : w - i;
        if (a && j >= j0) { const int f = i < i0 ? i0 : i, e = i + k > i1 ? i1 : i + k; for (int q = f; q < e; q++) row[q] = c; }
        n -= k; i += k;
        if (i == w) { i = 0; j++; row += _pw; }
      }
      continue;
    }
    if (j >= j0 && i >= i0 && i < i1) {
      uint16_t& d = row[i];
      if (a == 15) d = c;
      else {
        if (d != under) { under = d; have = 0; }
        if (!(have >> a & 1)) { mixed[a] = over(under, c, a); have |= 1 << a; }
        d = mixed[a];
      }
    }
    if (++i == w) { i = 0; j++; row += _pw; }
  }
}
// x, y in pixels
void Canvas::emoji(int i, int x, int y) {
  constexpr int S = EMO_SIZE * K;
  if (x >= _cx1 * K || x + S <= _cx0 * K) return;
  const uint16_t* p = EMO_RGB + i * S * S; const uint8_t* a = EMO_A + i * S * S / 2;
  for (int k = 0, j = 0; j < S; j++) for (int l = 0; l < S; l++, k++) pblend(x + l, y + j, p[k], k & 1 ? a[k / 2] & 15 : a[k / 2] >> 4);
}
void Canvas::icon(Icon i, int x, int y, int size, uint16_t c) {
  int k = size <= 16 ? 0 : size <= 18 ? 1 : size <= 22 ? 2 : 3;
  static const uint8_t S[] = {16, 18, 22, 26};
  alpha4(x * K, (_span ? (real(y) + real(y + S[k]) - S[k]) / 2 : y) * K, S[k] * K, S[k] * K, ICON_OFS[i][k], c);
}
int Canvas::textW(const Font& font, const char* s, const char* end) {
  const Font& f = up(font);
  int w = 0;
  while (*s && (!end || s < end)) w += adv16(f, nextSign(s));
  return (w + 15) / 16;
}
#ifndef ARDUINO
void (*Canvas::on_cut)(const char*) = nullptr;
void (*Canvas::on_text)(int, int, int, int, const char*) = nullptr;
void (*Canvas::on_box)(int, int, int, int) = nullptr;
#endif
int Canvas::text(const Font& font, int x, int y, const char* s, uint16_t c, int max_w) {
  // Larger letters that do not fit get smaller. What does not fit even with the usual ones is cut, and may as well be large.
  int k = size ? fits(font, s, max_w > 0 ? max_w : _w - x) : 0;
  if (size && !k && max_w > 0) { Size z(0); if (textW(font, s) > max_w) k = z.was; }
  Size z(k); const Font& f = up(font);
  if (_span || k) y = (real(y) + real(y + font.height) - f.height) / 2;       // around the middle of its line
  bool cut = max_w > 0 && textW(font, s) > max_w;
  low = std::max(low, y + f.height * 4 / 5);
#ifndef ARDUINO
  if (cut && on_cut) on_cut(s);
  if (on_text && _px) { const int w = cut ? max_w : textW(font, s), t = f.height / 5, m = y + f.height / 2; if (m > _cy0 && m < _cy1) { const int a = std::max(y + t, _cy0), z = std::min(y + f.height - t + 1, _cy1); on_text(x, a, w, z - a, s); } }
#endif
  int limit = cut ? (max_w - textW(font, "…")) * 16 : 0x7FFFFFFF, pos = 0;
  while (*s) {
    uint32_t cp = nextSign(s); const Glyph* g;
    int a = adv16(f, cp, g);
    if (pos + a > limit) break;
    if (cp >= EMO) emoji(cp - EMO, (x + 1) * K + (pos * K + 8) / 16, (y + f.ascent - EMO_SIZE + 3) * K);
    else if (g) alpha4(x * K + (pos * K + 8) / 16 + g->x, y * K + g->y, g->w, g->h, g->ofs, c);
    else if (a) { int bx = x + pos / 16 + 1, bw = a / 16 - 2, bh = f.ascent * 7 / 10, by = y + f.ascent - bh;
      box(bx, by, bw, 1, c); box(bx, by + bh - 1, bw, 1, c); box(bx, by, 1, bh, c); box(bx + bw - 1, by, 1, bh, c); }
    pos += a;
  }
  int end = x + (pos + 15) / 16;
  if (cut) if (const Glyph* g = find(f, 0x2026)) { alpha4(x * K + (pos * K + 8) / 16 + g->x, y * K + g->y, g->w, g->h, g->ofs, c); end = x + (pos + 8) / 16 + (g->adv16 + 15) / 16; }
  if (end > _w + 1) overflows++;
  return end;
}

int wrapLine(const Font& font, const char* s, int max_w, int* skip) {
  const Font& f = Canvas::up(font);
  const char *p = s, *brk = nullptr;
  int w = 0;
  *skip = 0;
  while (*p) {
    if (*p == '\n') { *skip = 1; return p - s; }
    const char* q = p;
    if (*p == ' ') brk = p;
    w += adv16(f, nextSign(p));
    if (w > max_w * 16 && *q != ' ') {
      if (brk && brk > s) { *skip = 1; return brk - s; }
      return q > s ? q - s : p - s;   // a word longer than the line is cut
    }
  }
  return p - s;
}
int countLines(const Font& f, const char* s, int max_w) {
  int n = 0, sk;
  while (*s) { int l = wrapLine(f, s, max_w, &sk); s += l + sk; n++; if (l + sk == 0) break; }
  return n ? n : 1;
}

}  // namespace l2
