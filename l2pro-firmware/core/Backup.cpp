// SPDX-License-Identifier: GPL-3.0-only
#include "Backup.h"
#include "Voice.h"
#include <algorithm>
#include <string.h>

namespace l2 {

static const char MAGIC[5] = {'L', '2', 'B', 'K', 1};
static void wr32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> 8 * i; }
static uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

void Sealed::crypt(uint8_t* d, int n) {
  uint8_t c[16] = {0}, s[16];
  wr32(c, _n);
  for (int i = 0; i < n; i++) {
    if (i % 16 == 0) { wr32(c + 12, i / 16); voiceAes(_k, c, s); }
    d[i] ^= s[i % 16];
  }
}
void Sealed::tag(const uint8_t* d, int n, uint16_t len, uint8_t out[16]) {
  std::vector<uint8_t> m(16 + 6 + n);
  memcpy(m.data(), _salt, 16); wr32(&m[16], _n); m[20] = len; m[21] = len >> 8;
  if (n) memcpy(&m[22], d, n);
  uint8_t h[32];
  voiceHmac(_k + 16, 32, m.data(), (int)m.size(), h);
  memcpy(out, h, 16);
}

bool SealedOut::begin(const char* pw, const uint8_t salt[16]) {
  uint8_t h[25];
  memcpy(h, MAGIC, 5); wr32(h + 5, ROUNDS); memcpy(h + 9, salt, 16); memcpy(_salt, salt, 16);
  backupKey(pw, salt, ROUNDS, _k);
  _n = 0; _b.clear();
  return _ok = _f.write(h, sizeof(h));
}
bool SealedOut::flush(bool last) {
  uint16_t len = _b.size() | (last ? 0x8000 : 0);
  uint8_t l[2] = {(uint8_t)len, (uint8_t)(len >> 8)}, t[16];
  crypt(_b.data(), (int)_b.size());
  tag(_b.data(), (int)_b.size(), len, t);
  _ok = _ok && _f.write(l, 2) && (_b.empty() || _f.write(_b.data(), (int)_b.size())) && _f.write(t, 16);
  _b.clear(); _n++;
  return _ok;
}
bool SealedOut::put(const void* d, int n) {
  const uint8_t* p = (const uint8_t*)d;
  while (n > 0 && _ok) {
    if (_b.size() == CHUNK) flush(false);
    int k = std::min<int>(n, CHUNK - (int)_b.size());
    _b.insert(_b.end(), p, p + k); p += k; n -= k;
  }
  return _ok;
}
bool SealedOut::end() { return _ok && flush(true); }

SealedIn::Open SealedIn::begin(const char* pw) {
  uint8_t h[25];
  _n = 0; _at = 0; _b.clear(); _last = _bad = false;
  if (_f.read(h, sizeof(h)) != sizeof(h) || memcmp(h, MAGIC, 5)) return NOT_OURS;
  uint32_t rounds = get32(h + 5);
  if (rounds < 1000 || rounds > 200000) return NOT_OURS;      // a damaged number would keep the device busy for minutes
  memcpy(_salt, h + 9, 16);
  backupKey(pw, _salt, rounds, _k);
  return next() ? OK : WRONG;
}
bool SealedIn::next() {
  uint8_t l[2], t[16], w[16];
  _at = 0; _b.clear();
  if (_last || _bad || _f.read(l, 2) != 2) { _bad = true; return false; }
  uint16_t len = l[0] | l[1] << 8; int n = len & 0x7FFF;
  if (n > CHUNK) { _bad = true; return false; }
  _b.resize(n);
  if ((n && _f.read(_b.data(), n) != n) || _f.read(t, 16) != 16) { _bad = true; _b.clear(); return false; }
  tag(_b.data(), n, len, w);
  uint8_t diff = 0;
  for (int i = 0; i < 16; i++) diff |= t[i] ^ w[i];
  if (diff) { _bad = true; _b.clear(); return false; }
  crypt(_b.data(), n);
  _last = len & 0x8000; _n++;
  return true;
}
bool SealedIn::get(void* d, int n) {
  uint8_t* p = (uint8_t*)d;
  while (n > 0) {
    if (_at == _b.size() && !next()) return false;
    int k = std::min<int>(n, (int)(_b.size() - _at));
    memcpy(p, &_b[_at], k); p += k; n -= k; _at += k;
  }
  return !_bad;
}
bool SealedIn::finished() { return !_bad && _last && _at == _b.size(); }

bool putHead(SealedOut& o, const FileHead& h) {
  uint8_t b[6] = {h.disk, h.name_len}; wr32(b + 2, h.size);
  return o.put(b, 6) && o.put(h.name, h.name_len);
}
bool getHead(SealedIn& i, FileHead& h) {
  uint8_t b[6];
  h = FileHead();
  if (!i.get(b, 6) || b[1] >= sizeof(h.name)) return false;
  h.disk = b[0]; h.name_len = b[1]; h.size = get32(b + 2);
  return i.get(h.name, h.name_len);
}

}  // namespace l2
