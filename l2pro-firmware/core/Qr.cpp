// SPDX-License-Identifier: GPL-3.0-only
#include "Qr.h"
#include <stdlib.h>
#include <string.h>

namespace l2 {

static constexpr int MOST = 10;
static const uint16_t WORDS[MOST] = {26, 44, 70, 100, 134, 172, 196, 242, 292, 346};   // all of them; of them the correction for each block; the blocks
static const uint8_t FIX[MOST] = {7, 10, 15, 20, 26, 18, 20, 24, 30, 18}, BLOCKS[MOST] = {1, 1, 1, 1, 1, 2, 2, 2, 2, 4};
static const uint8_t ALIGN[MOST][2] = {{0, 0}, {18, 0}, {22, 0}, {26, 0}, {30, 0}, {34, 0}, {22, 38}, {24, 42}, {26, 46}, {28, 50}};

static uint8_t times(uint8_t a, uint8_t b) { int r = 0; for (int i = 7; i >= 0; i--) { r = r << 1 ^ (r >> 7) * 0x11D; if (b >> i & 1) r ^= a; } return r; }
static bool masked(int m, int x, int y) {
  switch (m) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
  }
}

Qr::Qr(const std::string& s, int mask) {
  int v = 1, room = 0;                                    // the smallest that holds it
  for (; v <= MOST; v++) { room = WORDS[v - 1] - FIX[v - 1] * BLOCKS[v - 1]; if ((int)s.size() + (v < 10 ? 2 : 3) <= room) break; }
  if (v > MOST) return;
  // the data: kind, length, bytes, an end, then filling
  std::vector<uint8_t> d; int bits = 0;
  auto put = [&](uint32_t val, int n) { while (n--) { if (bits % 8 == 0) d.push_back(0); d.back() |= (val >> n & 1) << (7 - bits % 8); bits++; } };
  put(4, 4); put(s.size(), v < 10 ? 8 : 16);
  for (char c : s) put((uint8_t)c, 8);
  put(0, (int)d.size() * 8 - bits + ((int)d.size() * 8 == bits && (int)d.size() < room ? 4 : 0));
  for (int i = 0; (int)d.size() < room; i++) d.push_back(i % 2 ? 0x11 : 0xEC);
  // the correction of each block, then all of them in turns
  int nb = BLOCKS[v - 1], ne = FIX[v - 1], brief = room / nb, longer = room % nb;
  std::vector<uint8_t> gen(ne, 0); gen[ne - 1] = 1;
  uint8_t root = 1;
  for (int i = 0; i < ne; i++, root = times(root, 2)) for (int j = 0; j < ne; j++) { gen[j] = times(gen[j], root); if (j + 1 < ne) gen[j] ^= gen[j + 1]; }
  std::vector<std::vector<uint8_t>> part, fix;
  for (int b = 0, at = 0; b < nb; b++) {
    int n = brief + (b >= nb - longer);
    part.emplace_back(d.begin() + at, d.begin() + at + n); at += n;
    std::vector<uint8_t> r(ne, 0);
    for (uint8_t c : part[b]) { uint8_t f = c ^ r[0]; r.erase(r.begin()); r.push_back(0); for (int j = 0; j < ne; j++) r[j] ^= times(gen[j], f); }
    fix.push_back(r);
  }
  std::vector<uint8_t> all;
  for (int i = 0; i <= brief; i++) for (auto& p : part) if (i < (int)p.size()) all.push_back(p[i]);
  for (int i = 0; i < ne; i++) for (auto& r : fix) all.push_back(r[i]);
  // the picture: what is always the same, then the data in a snake from the lower right corner
  size = 17 + 4 * v; dark.assign(size * size, 0);
  std::vector<uint8_t> held(size * size, 0);
  auto set = [&](int x, int y, bool on) { if (x < 0 || y < 0 || x >= size || y >= size) return; dark[y * size + x] = on; held[y * size + x] = 1; };
  for (int i = 0; i < size; i++) { set(6, i, i % 2 == 0); set(i, 6, i % 2 == 0); }
  for (int k = 0; k < 3; k++) for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) { int r = abs(x) > abs(y) ? abs(x) : abs(y); set((k == 1 ? size - 4 : 3) + x, (k == 2 ? size - 4 : 3) + y, r != 2 && r != 4); }
  int pos[3] = {6, ALIGN[v - 1][0], ALIGN[v - 1][1]}, np = pos[1] ? pos[2] ? 3 : 2 : 0;
  for (int a = 0; a < np; a++) for (int b = 0; b < np; b++) {
    if ((!a && !b) || (!a && b == np - 1) || (a == np - 1 && !b)) continue;       // a corner stands there
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) set(pos[a] + x, pos[b] + y, (abs(x) > abs(y) ? abs(x) : abs(y)) != 1);
  }
  if (v >= 7) {
    int r = v; for (int i = 0; i < 12; i++) r = r << 1 ^ (r >> 11) * 0x1F25;
    int w = v << 12 | r;
    for (int i = 0; i < 18; i++) { set(size - 11 + i % 3, i / 3, w >> i & 1); set(i / 3, size - 11 + i % 3, w >> i & 1); }
  }
  auto form = [&](int m) {
    int f = 1 << 3 | m, r = f; for (int i = 0; i < 10; i++) r = r << 1 ^ (r >> 9) * 0x537;
    int w = (f << 10 | r) ^ 0x5412;
    for (int i = 0; i < 6; i++) set(8, i, w >> i & 1);
    set(8, 7, w >> 6 & 1); set(8, 8, w >> 7 & 1); set(7, 8, w >> 8 & 1);
    for (int i = 9; i < 15; i++) set(14 - i, 8, w >> i & 1);
    for (int i = 0; i < 8; i++) set(size - 1 - i, 8, w >> i & 1);
    for (int i = 8; i < 15; i++) set(8, size - 15 + i, w >> i & 1);
    set(8, size - 8, true);
  };
  form(0);
  size_t n = 0;
  for (int right = size - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int k = 0; k < size; k++) for (int j = 0; j < 2; j++) {
      int x = right - j, y = (right + 1) & 2 ? k : size - 1 - k;       // up and down in turns
      if (held[y * size + x]) continue;
      if (n < all.size() * 8) { dark[y * size + x] = all[n / 8] >> (7 - n % 8) & 1; n++; }
    }
  }
  auto turn = [&](int m) { for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) if (!held[y * size + x] && masked(m, x, y)) dark[y * size + x] ^= 1; };
  if (mask < 0) {                                         // long lines and squares of one colour are hard to read
    int least = 1 << 30;
    for (int m = 0; m < 8; m++) {
      turn(m); form(m);
      int bad = 0, on = 0;
      for (int k = 0; k < 2; k++) for (int y = 0; y < size; y++) for (int x = 0, run = 0; x < size; x++) { bool c = k ? at(y, x) : at(x, y), p = x && (k ? at(y, x - 1) : at(x - 1, y)); run = x && c == p ? run + 1 : 1; bad += run == 5 ? 3 : run > 5; }
      for (int y = 1; y < size; y++) for (int x = 1; x < size; x++) if (at(x, y) == at(x - 1, y) && at(x, y) == at(x, y - 1) && at(x, y) == at(x - 1, y - 1)) bad += 3;
      for (uint8_t c : dark) on += c;
      bad += abs(on * 20 - size * size * 10) / (size * size) * 10;
      if (bad < least) { least = bad; mask = m; }
      turn(m);
    }
  }
  turn(mask); form(mask);
}

std::string urlText(const char* s) {
  std::string o; static const char H[] = "0123456789ABCDEF";
  for (; *s; s++) { uint8_t c = *s; if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || strchr("-_.~", c)) o += (char)c; else { o += '%'; o += H[c >> 4]; o += H[c & 15]; } }
  return o;
}

}  // namespace l2
