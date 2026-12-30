// SPDX-License-Identifier: GPL-3.0-only
#include "Spare.h"
#include <algorithm>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace l2 {

enum Kind : uint8_t { K_KEY, K_JSON, K_CONTACTS, K_CHANNELS, K_ANY };
struct SpareFile { const char* name; const char* as; uint8_t kind, news; };
static const SpareFile FILE_OF[Spare::FILES] = {
  {"/identity/_main.id", "key", K_KEY, SN_KEY}, {"/prefs.json", "prefs", K_JSON, SN_SETTINGS}, {"/contacts3", "contacts", K_CONTACTS, SN_CONTACTS}, {"/channels2", "channels", K_CHANNELS, SN_CHANNELS},
  {"/l2ui", "ui", K_ANY, SN_SETTINGS}, {"/l2pw", "pw", K_ANY, SN_REST}, {"/l2wifi", "wifi", K_ANY, SN_REST}, {"/l2places", "places", K_ANY, SN_REST}, {"/l2sites", "sites", K_ANY, SN_REST}};
static constexpr int CONTACT = 152, CHANNEL = 68;           // bytes each takes in its file, see DataStore of MeshCore
static constexpr int PIECE = 4096, FOOT = 12;
static constexpr uint32_t LOOK_MS = 1500, SOON_MS = 10000, LATER_MS = 600000, AGAIN_MS = 120000;    // AGAIN: it did not work, or the file changed meanwhile

uint32_t crc32(uint32_t c, const uint8_t* d, size_t n) {
  static const uint32_t T[16] = {0, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
  c = ~c;
  while (n--) { c ^= *d++; c = c >> 4 ^ T[c & 15]; c = c >> 4 ^ T[c & 15]; }
  return ~c;
}
static uint32_t r32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static bool put(int f, const uint8_t* d, size_t n) { while (n) { ssize_t k = write(f, d, n); if (k <= 0) return false; d += k; n -= k; } return true; }

std::string Spare::main(int i) const { return _main + FILE_OF[i].name; }
std::string Spare::copy(int i) const { return _copies + "/" + FILE_OF[i].as; }
Spare::Sig Spare::sig(int i) const { struct stat st; Sig s; if (!stat(main(i).c_str(), &st)) { s.size = st.st_size; s.when = st.st_mtime; } return s; }

bool Spare::open(Sum& s, const std::string& path, int i, bool copy) {
  struct stat st;
  s = Sum(); s.kind = FILE_OF[i].kind; s.copy = copy;
  if (stat(path.c_str(), &st) || (s.f = ::open(path.c_str(), O_RDONLY)) < 0) return false;
  s.size = st.st_size;
  if (copy) s.size = s.size >= FOOT ? s.size - FOOT : 0;
  _b.resize(PIECE);
  return true;
}
bool Spare::piece(Sum& s, bool& ok) {
  ok = true;
  if (s.at >= s.size) { if (s.copy) ok = read(s.f, s.tail, FOOT) == FOOT; return false; }
  int n = std::min<uint32_t>(PIECE, s.size - s.at);
  if (read(s.f, _b.data(), n) != n) { ok = false; return false; }
  if (!s.at) { s.first = _b[0]; memcpy(s.head, _b.data(), std::min<int>(n, sizeof(s.head))); }
  s.last = _b[n - 1]; s.crc = crc32(s.crc, _b.data(), n); s.at += n;
  return true;
}
Spare::State Spare::close(Sum& s, bool ok) {
  if (s.f < 0) return MISSING;
  ::close(s.f); s.f = -1;
  if (!ok || (s.copy && (memcmp(s.tail, "L2SP", 4) || r32(s.tail + 4) != s.size || r32(s.tail + 8) != s.crc))) return BAD;
  if (!s.size) return EMPTY;
  switch (s.kind) {
    case K_KEY: ok = s.size >= 96 && _key(s.head); break;
    case K_JSON: ok = s.first == '{' && s.last == '}' && s.size > 2; break;
    case K_CONTACTS: ok = s.size % CONTACT == 0; break;
    case K_CHANNELS: ok = s.size % CHANNEL == 0; break;
    default: break;
  }
  return ok ? GOOD : BAD;
}
Spare::State Spare::check(const std::string& path, int i, bool copy, Sum& s) {
  if (!open(s, path, i, copy)) return MISSING;
  bool ok; while (piece(s, ok)) {}
  return close(s, ok);
}

// it is checked first, and what was written is read again
bool Spare::putBack(int i) {
  Sum s, t; std::string to = main(i); bool ok;
  if (check(copy(i), i, true, s) != GOOD || !open(t, copy(i), i, true)) return false;
  size_t slash = to.rfind('/'); if (slash > _main.size()) mkdir(to.substr(0, slash).c_str(), 0777);
  unlink(to.c_str());
  int f = ::open(to.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
  bool good = f >= 0;
  for (uint32_t was = 0; good && piece(t, ok); was = t.at) good = put(f, _b.data(), t.at - was);
  close(t, ok);
  if (f >= 0) good = !::close(f) && good;
  return good && check(to, i, false, t) == GOOD && t.crc == s.crc && t.size == s.size;
}

uint8_t Spare::start(uint8_t& mark) {
  uint8_t news = 0; Sum s;
  for (int i = 0; i < FILES; i++) {
    State st = check(main(i), i, false, s);
    if (st == MISSING && i) {                    // cut between the two steps of a saving: the new one is there under its other name, and newer than ours
      std::string tmp = main(i) + ".tmp";
      if (check(tmp, i, false, s) == GOOD && !rename(tmp.c_str(), main(i).c_str())) st = GOOD;
    }
    if (st == GOOD) continue;
    if (!i && mark == SM_NEW && st == MISSING) { clear(); break; }      // it never had one, or was erased by its owner
    if (putBack(i)) news |= FILE_OF[i].news;
    else if (!i) mark = SM_ASK;
  }
  if (mark == SM_NEW) mark = SM_USED;
  return news | (mark == SM_ASK ? SN_ASK : 0);
}
void Spare::clear() {
  drop();
  for (int i = 0; i < FILES; i++) { unlink(copy(i).c_str()); _w[i] = Watch(); }
}
void Spare::drop() {
  if (_s.f >= 0) ::close(_s.f);
  if (_out >= 0) { ::close(_out); unlink((_copies + "/new").c_str()); }
  _s.f = _out = -1; _phase = 0;
}

bool Spare::step(uint32_t ms) {
  _ms = ms;
  if (_phase) return work();
  if (ms - _look < LOOK_MS || (_hold && (int32_t)(ms - _hold) < 0)) return false;
  _look = ms; _i = (_i + 1) % FILES;
  Watch& w = _w[_i];
  w.now = sig(_i);
  if (w.now.size < 0 || w.now == w.done) { w.waits = false; return false; }      // removed: the copy stays
  if (!w.waits) { w.waits = true; w.since = ms; }
  // contacts are written again for each one that was heard: those can wait, a new one cannot
  uint32_t wait = FILE_OF[_i].kind == K_CONTACTS && w.done.size == w.now.size ? LATER_MS : SOON_MS;
  if (ms - w.since < wait) return false;
  _phase = 1; _from = w.now;
  return true;
}
// 1 opens it, 2 reads it and compares, 3 writes the new copy, a piece each time
bool Spare::work() {
  Watch& w = _w[_i]; bool ok;
  auto done = [&](bool good) { drop(); w.waits = !good && w.waits; _hold = good ? 0 : (_ms + AGAIN_MS) | 1; if (good) w.done = _from; return false; };
  if (_phase == 1) { if (!open(_s, main(_i), _i, false)) return done(false); _phase = 2; return true; }
  if (_phase == 2) {
    if (piece(_s, ok)) return true;
    State st = close(_s, ok);
    bool none = st == EMPTY && (_s.kind == K_CONTACTS || _s.kind == K_CHANNELS);      // the last one was deleted
    if (st != GOOD && !none) return done(st != BAD || !ok ? false : true);            // a damaged file never takes the place of a good copy
    _size = _s.size; _crc = _s.crc;
    uint8_t t[FOOT]; int f = ::open(copy(_i).c_str(), O_RDONLY); struct stat was;
    bool same = f >= 0 && !stat(copy(_i).c_str(), &was) && (uint32_t)was.st_size == _size + FOOT && lseek(f, _size, SEEK_SET) == (off_t)_size && read(f, t, FOOT) == FOOT && !memcmp(t, "L2SP", 4) && r32(t + 4) == _size && r32(t + 8) == _crc;
    if (f >= 0) ::close(f);
    if (same) return done(true);
    mkdir(_copies.c_str(), 0777);
    _out = ::open((_copies + "/new").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (_out < 0 || !open(_s, main(_i), _i, false)) return done(false);
    _phase = 3;
    return true;
  }
  uint32_t was = _s.at;
  if (piece(_s, ok)) return put(_out, _b.data(), _s.at - was) ? true : done(false);
  uint8_t t[FOOT]; memcpy(t, "L2SP", 4); for (int k = 0; k < 4; k++) { t[4 + k] = _size >> 8 * k; t[8 + k] = _crc >> 8 * k; }
  ok = ok && _s.size == _size && _s.crc == _crc && put(_out, t, FOOT);
  ok = !::close(_out) && ok; _out = -1;
  ok = ok && sig(_i) == _from && !rename((_copies + "/new").c_str(), copy(_i).c_str());
  if (!ok) unlink((_copies + "/new").c_str());
  return done(ok);
}
void Spare::finish(void (*alive)()) {
  drop();
  for (_i = 0; _i < FILES; _i++) {
    _from = sig(_i);
    if (_from.size < 0 || _from == _w[_i].done) continue;
    _phase = 1; while (work()) alive();
  }
  _i = 0;
}

}  // namespace l2
