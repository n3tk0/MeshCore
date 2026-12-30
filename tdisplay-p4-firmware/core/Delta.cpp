// SPDX-License-Identifier: GPL-3.0-only
#include "Delta.h"
#include <string.h>
#include <new>

namespace l2 {

static constexpr int SEED = 8, EVERY = 4, HASH_BITS = 17, DEPTH = 24;
static constexpr int WIN = 256, LOOK = 128;             // of heatshrink, as lib/detools is built

size_t deltaMemory(uint32_t old_size) { return ((size_t)4 << HASH_BITS) + (old_size / EVERY + 1) * 4 + 16384; }

// ---------------------------------------------------------------- heatshrink, as the bytes come

namespace {
struct Out {
  uint8_t* p; uint32_t n, max; bool full;
  void put(uint8_t b) { if (n < max) p[n++] = b; else full = true; }
};
struct Shrink {
  static constexpr int BUF = 4096;
  Out& o;
  uint8_t b[BUF]; int len = 0, at = 0;                  // bytes in b; the next one to write. Before it: the window
  int16_t head[1024], prev[BUF];
  uint8_t cur = 0; int bits = 0;
  explicit Shrink(Out& out) : o(out) { memset(head, 0xFF, sizeof(head)); }
  static int key(const uint8_t* p) { return (p[0] ^ p[1] << 2) & 1023; }
  void bit(int v, int n) { while (n--) { cur = cur << 1 | (v >> n & 1); if (++bits == 8) { o.put(cur); cur = 0; bits = 0; } } }
  void index(int i) { if (i + 1 >= len) return; int k = key(b + i); prev[i] = head[k]; head[k] = i; }
  void step() {
    int max = len - at < LOOK ? len - at : LOOK, best = 0, off = 0;
    if (max >= 2) for (int j = head[key(b + at)]; j >= 0 && at - j <= WIN; j = prev[j]) {
      if (b[j + best] != b[at + best] && best) continue;
      int l = 0;
      while (l < max && b[j + l] == b[at + l]) l++;
      if (l > best) { best = l; off = at - j; if (l == max) break; }
    }
    if (best < 2) { bit(1, 1); bit(b[at], 8); index(at++); return; }
    bit(0, 1); bit(off - 1, 8); bit(best - 1, 7);
    while (best--) index(at++);
  }
  void put(uint8_t v) {
    if (len == BUF) {                                   // the window and what is not written yet go to the front
      int from = at - WIN;
      memmove(b, b + from, len - from); len -= from; at = WIN;
      memset(head, 0xFF, sizeof(head));
      for (int i = 0; i < at; i++) index(i);
    }
    b[len++] = v;
    if (len - at > LOOK) step();
  }
  void end() { while (at < len) step(); if (bits) { o.put(cur << (8 - bits)); bits = 0; } }
};
template <class W> void putSize(W& w, int32_t value) {
  uint32_t v = value < 0 ? -(uint32_t)value : value;
  uint8_t b = (v & 0x3F) | (value < 0 ? 0x40 : 0); v >>= 6;
  if (v) b |= 0x80;
  w.put(b);
  while (v) { b = v & 0x7F; v >>= 7; if (v) b |= 0x80; w.put(b); }
}

struct Index {
  const uint8_t* o; int n;
  int32_t *head, *next;
  static uint32_t hash(const uint8_t* p) { uint32_t a, b; memcpy(&a, p, 4); memcpy(&b, p + 4, 4); return ((a * 2654435761u) ^ (b * 2246822519u) ^ (a >> 15)) >> (32 - HASH_BITS); }
  void build() {
    memset(head, 0xFF, (size_t)4 << HASH_BITS);
    for (int i = (n - SEED) / EVERY; i >= 0 && n >= SEED; i--) {   // backwards: the first place comes first
      const uint8_t* p = o + i * EVERY;
      uint32_t h = hash(p);
      next[i] = head[h]; head[h] = i;
    }
  }
  // the longest piece of the old image that is the same as what stands at p
  int find(const uint8_t* p, int left, int near, int& pos) const {
    int best = 0;
    auto test = [&](int q) {
      if (q < 0 || q >= n || (best && (q + best >= n || best >= left || o[q + best] != p[best]))) return;
      int l = 0, m = n - q < left ? n - q : left;
      while (l < m && o[q + l] == p[l]) l++;
      if (l > best) { best = l; pos = q; }
    };
    test(near);                                         // going on where we are costs the least
    for (int k = 0; k < EVERY && k + SEED <= left; k++) {
      int d = DEPTH;
      for (int32_t i = head[hash(p + k)]; i >= 0 && d--; i = next[i]) test(i * EVERY - k);
    }
    return best;
  }
};
}  // namespace

// ---------------------------------------------------------------- bsdiff

uint32_t deltaMake(const uint8_t* o, uint32_t osz, const uint8_t* n, uint32_t nsz, uint8_t* out, uint32_t max, const DeltaMem& mem, bool (*tick)(void*, int), void* arg) {
  if (!nsz) return 0;
  Index ix; ix.o = o; ix.n = (int)osz;
  ix.head = (int32_t*)mem.take((size_t)4 << HASH_BITS);
  ix.next = (int32_t*)mem.take((osz / EVERY + 1) * 4);
  Out w{out, 0, max, false};
  void* sm = mem.take(sizeof(Shrink));
  uint32_t size = 0;
  if (ix.head && ix.next && sm) {
    ix.build();
    w.put(0 << 4 | 4);                                  // sequential, heatshrink
    putSize(w, (int32_t)nsz);
    w.put((8 - 4) << 4 | (7 - 3));
    Shrink& s = *new (sm) Shrink(w);
    putSize(s, 0);                                      // no data format patch
    const int N = (int)nsz, O = (int)osz;
    int scan = 0, len = 0, pos = 0, last_scan = 0, last_pos = 0, last_off = 0, told = 0;
    bool go = true;
    while (scan < N && go && !w.full) {
      int same = 0;
      scan += len;
      for (int sc = scan; scan < N; scan++) {
        if (scan - told > 2048) { told = scan; if (tick && !tick(arg, (int)((int64_t)scan * 1000 / N))) { go = false; break; } }
        len = ix.find(n + scan, N - scan, scan + last_off, pos);
        for (; sc < scan + len; sc++) if (sc + last_off >= 0 && sc + last_off < O && o[sc + last_off] == n[sc]) same++;
        if ((len == same && len) || len > same + 8) break;
        if (scan + last_off >= 0 && scan + last_off < O && o[scan + last_off] == n[scan]) same--;
      }
      if (!go) break;
      if (len == same && scan != N) continue;
      int sum = 0, best = 0, fwd = 0;
      for (int q = 0; last_scan + q < scan && last_pos + q < O;) {
        if (o[last_pos + q] == n[last_scan + q]) sum++;
        q++;
        if (sum * 2 - q > best * 2 - fwd) { best = sum; fwd = q; }
      }
      int back = 0;
      if (scan < N) {
        sum = 0; best = 0;
        for (int q = 1; scan >= last_scan + q && pos >= q; q++) {
          if (o[pos - q] == n[scan - q]) sum++;
          if (sum * 2 - q > best * 2 - back) { best = sum; back = q; }
        }
      }
      if (last_scan + fwd > scan - back) {
        int over = last_scan + fwd - (scan - back), k = 0;
        sum = 0; best = 0;
        for (int r = 0; r < over; r++) {
          if (n[last_scan + fwd - over + r] == o[last_pos + fwd - over + r]) sum++;
          if (n[scan - back + r] == o[pos - back + r]) sum--;
          if (sum > best) { best = sum; k = r + 1; }
        }
        fwd += k - over; back -= k;
      }
      int extra = scan - back - (last_scan + fwd);
      putSize(s, fwd);
      for (int k = 0; k < fwd; k++) s.put(n[last_scan + k] - o[last_pos + k]);
      putSize(s, extra);
      for (int k = 0; k < extra; k++) s.put(n[last_scan + fwd + k]);
      putSize(s, scan < N ? pos - back - (last_pos + fwd) : 0);
      last_scan = scan - back; last_pos = pos - back; last_off = pos - scan;
    }
    if (go) { s.end(); if (!w.full) size = w.n; }
  }
  if (sm) mem.give(sm);
  if (ix.next) mem.give(ix.next);
  if (ix.head) mem.give(ix.head);
  return size;
}

// ---------------------------------------------------------------- the way back

namespace {
struct Expand {
  const uint8_t* p; uint32_t bits, at = 0;
  uint8_t w[WIN]; uint32_t n = 0; int left = 0, off = 0;
  bool bad = false;
  Expand(const uint8_t* d, uint32_t len) : p(d), bits(len * 8) { memset(w, 0, sizeof(w)); }
  int get(int c) { if (at + c > bits) { bad = true; return 0; } int v = 0; while (c--) { v = v << 1 | (p[at >> 3] >> (7 - (at & 7)) & 1); at++; } return v; }
  uint8_t next() {
    uint8_t b;
    if (!left) {
      if (get(1)) { b = get(8); w[n++ % WIN] = b; return b; }
      off = get(8) + 1; left = get(7) + 1;
    }
    b = w[(n - off) % WIN]; w[n++ % WIN] = b; left--;
    return b;
  }
  int32_t size() {
    uint8_t b = next(); bool neg = b & 0x40; uint32_t v = b & 0x3F;
    for (int s = 6; b & 0x80 && s < 32; s += 7) { b = next(); v |= (uint32_t)(b & 0x7F) << s; }
    return neg ? -(int32_t)v : (int32_t)v;
  }
};
struct Raw { const uint8_t* p; uint32_t n, at; uint8_t next() { return at < n ? p[at++] : 0; } };
}
bool deltaCheck(const uint8_t* o, uint32_t osz, const uint8_t* n, uint32_t nsz, const uint8_t* patch, uint32_t len) {
  if (len < 4 || patch[0] != 4) return false;
  Raw r{patch, len, 0}; r.next();
  uint8_t b = r.next(); uint32_t to = b & 0x3F;
  for (int s = 6; b & 0x80 && s < 32; s += 7) { b = r.next(); to |= (uint32_t)(b & 0x7F) << s; }
  if (to != nsz || r.next() != 0x44) return false;
  Expand e(patch + r.at, len - r.at);
  if (e.size()) return false;
  int64_t from = 0, at = 0;
  while (at < nsz && !e.bad) {
    int32_t d = e.size();
    if (d < 0 || at + d > nsz || from + d > osz) return false;
    for (int32_t k = 0; k < d; k++) if ((uint8_t)(e.next() + o[from + k]) != n[at + k]) return false;
    from += d; at += d;
    int32_t x = e.size();
    if (x < 0 || at + x > nsz || (!d && !x && at < nsz && e.bad)) return false;
    for (int32_t k = 0; k < x; k++) if (e.next() != n[at + k]) return false;
    at += x; from += e.size();
    if (from < 0 || from > osz) return false;
  }
  return !e.bad && at == nsz;
}

}  // namespace l2
