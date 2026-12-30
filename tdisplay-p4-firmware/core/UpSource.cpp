// SPDX-License-Identifier: GPL-3.0-only
#include "UpSource.h"
#include <algorithm>
#include <stdlib.h>
#include <string.h>

namespace l2 {

// ---------------------------------------------------------------- GitHub

static constexpr const char* TAG = "repeaters-v";

static int lastNumber(const std::string& s) { size_t i = s.size(); while (i && s[i - 1] >= '0' && s[i - 1] <= '9') i--; return atoi(s.c_str() + i); }
std::vector<std::string> releaseTags(const char* json, size_t n) {
  std::vector<std::string> out;
  std::string s(json, n), pre = std::string("\"refs/tags/") + TAG;
  for (size_t i = s.find(pre); i != std::string::npos; i = s.find(pre, i + 1)) {
    size_t a = i + 11, e = s.find('"', a);
    if (e == std::string::npos) break;
    if (e - a < 24 && s.find('\\', a) >= e) out.push_back(s.substr(a, e - a));
  }
  std::stable_sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return lastNumber(a) > lastNumber(b); });   // -n3, -r4 ... -r11: one count for all
  return out;
}
std::string releaseTagOf(const char* ident) {
  if (ident[0] != 'v') return "";
  std::string v(ident, strcspn(ident, " |"));
  size_t d = v.rfind('-');
  if (d != std::string::npos && v.size() - d == 8) v.resize(d);     // the commit
  return std::string("repeaters-") + v;
}

static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static bool readSha(const std::string& s, uint8_t out[32]) {
  if (s.size() != 64) return false;
  for (int i = 0; i < 64; i++) { int v = hex(s[i]); if (v < 0) return false; out[i / 2] = i & 1 ? out[i / 2] | v : v << 4; }
  return true;
}
// A walk over the file: the objects two levels deep are the boards, their values are texts and numbers.
bool releaseFile(const char* j, size_t n, const uint8_t* sha, const char* env, ReleaseFile& out) {
  int deep = 0;
  std::string key, val; bool have_key = false;
  ReleaseFile f; bool has_sha = false;
  auto put = [&](const std::string& v) {
    if (key == "env") f.env = v; else if (key == "file") f.file = v; else if (key == "size") f.size = strtoul(v.c_str(), nullptr, 10); else if (key == "sha256") has_sha = readSha(v, f.sha);
  };
  for (size_t i = 0; i < n; i++) {
    char c = j[i];
    if (c == '"') {
      val.clear();
      for (i++; i < n && j[i] != '"'; i++) { if (j[i] == '\\') { if (++i >= n) return false; } val += j[i]; }
      if (deep != 2) continue;
      if (!have_key) { key = val; have_key = true; } else { put(val); have_key = false; }
    } else if (c == '{') { if (++deep == 2) { f = ReleaseFile(); has_sha = have_key = false; } }
    else if (c == '}') {
      if (deep-- == 2 && has_sha && f.size && !f.file.empty() && f.file.find_first_of("/\\?#% ") == std::string::npos &&
          (sha ? !memcmp(sha, f.sha, 32) : f.env == env)) { out = f; return true; }
    } else if (deep == 2 && have_key && c >= '0' && c <= '9') {
      val.clear();
      for (; i < n && j[i] >= '0' && j[i] <= '9'; i++) val += j[i];
      i--; put(val); have_key = false;
    } else if (c == ',' && deep == 2) have_key = false;            // null, true
  }
  return false;
}

// ---------------------------------------------------------------- the phone

static constexpr uint32_t FIRST_MS = 20000, NEXT_MS = 60000;
static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }

void UpPhone::gone() { _known = false; drop(); if (_st > 0 && _st <= 1000) end(-1, "Телефонът прекъсна"); }
void UpPhone::want(uint32_t ms, const UpWish& w) { drop(); _w = w; _list = w.list; _vers.clear(); _heard = false; _at = ms; _st = 1; _note = "Телефонът я подготвя"; }
void UpPhone::cancel() { drop(); _st = 0; _note = ""; }
int UpPhone::wanted(uint8_t* out) const {
  if (_st <= 0 || _st > 1000) { out[0] = 0; return 1; }
  int n = 0;
  out[n++] = 1 | (_list ? 2 : 0);
  memcpy(out + n, _w.key, 6); n += 6;
  out[n++] = _w.info.platform;
  memcpy(out + n, _w.info.sha, 32); n += 32;
  for (const char* s : {(const char*)_w.info.ident, (const char*)_w.tag, (const char*)_w.name}) { int l = strlen(s) + 1; memcpy(out + n, s, l); n += l; }
  return n;                                             // at most 158
}
int UpPhone::state(uint32_t ms, const char*& note) {
  if (_st > 0 && _st <= 1000 && ms - _at > (_heard ? NEXT_MS : FIRST_MS)) { bool h = _heard; drop(); end(-1, h ? "Телефонът прекъсна" : "Телефонът не отговори"); }
  note = _note;
  return _st;
}

uint8_t UpPhone::finish() {
  if (!_buf || _have != _size) return PS_BAD;
  UpPackage p; memcpy(&p, _buf, sizeof(p));
  uint8_t h[32];
  bool ok = upPackageOk(p) && p.patch_size + sizeof(p) == _size;
  if (ok) { sha256(_buf + sizeof(p), p.patch_size, h); ok = !memcmp(h, p.patch_sha, 32); }
  uint8_t r = !ok ? PS_BROKEN : keep(_buf, _size) ? PS_OK : PS_SPACE;
  drop();
  if (_st > 0 && _st <= 1000 && !_list) {
    if (ok && memcmp(p.old_sha, _w.info.sha, 32)) return r;   // another one, not what was asked for
    if (r == PS_OK) { _got = p; end(1001, ""); }
    else end(-1, r == PS_BROKEN ? "Файлът пристигна повреден" : "Няма място, изтрий от подготвените");
  }
  return r;
}

int UpPhone::frame(uint32_t ms, const uint8_t* d, int n, uint8_t* out) {
  if (n < 1 || d[0] > PF_POLL) return 0;
  const bool asked = _st > 0 && _st <= 1000;
  _known = true;
  if (asked) { _at = ms; _heard = true; }
  out[0] = d[0]; out[1] = PS_OK;
  const uint8_t* a = d + 1; int an = n - 1;
  switch (d[0]) {
    case PF_CAPS: out[2] = 1; return 3;
    case PF_BEGIN: {
      drop();
      uint32_t size = an >= 4 ? rd32(a) : 0;
      if (size <= sizeof(UpPackage) || size > sizeof(UpPackage) + UP_MAX_PATCH) { out[1] = PS_BAD; return 2; }
      _buf = take(size); _size = size; _have = 0;
      if (!_buf) { out[1] = PS_MEMORY; if (asked) end(-1, "Няма достатъчно памет"); return 2; }
      if (asked) { _st = 600; _note = "Приемам от телефона"; }
      return 2;
    }
    case PF_DATA: {
      if (!_buf || an < 5) { out[1] = PS_BAD; return 2; }
      uint32_t at = rd32(a), l = an - 4;
      if (at != _have || l > _size - _have) out[1] = PS_OFFSET;
      else { memcpy(_buf + _have, a + 4, l); _have += l; }
      wr32(out + 2, _have);
      if (asked && !_list) _st = 600 + (int)((uint64_t)_have * 400 / _size);
      return 6;
    }
    case PF_END: out[1] = finish(); return 2;
    case PF_PROGRESS: {
      if (an < 2) { out[1] = PS_BAD; return 2; }
      int v = a[0] | a[1] << 8;
      if (asked && !_buf) { _st = 1 + std::min(v, 1000) * 599 / 1000; _note = "Телефонът я подготвя"; }
      if (!asked) out[1] = PS_BAD;                       // given up here: the phone can stop too
      return 2;
    }
    case PF_FAIL: {
      static const char* const WHY[] = {"Телефонът прекъсна", "Телефонът няма интернет", "Няма такава версия за тази платка", "Версията му не е от нашите издания"};
      uint8_t w = an ? a[0] : 0;
      drop();
      if (asked) { if (w == UN_NEWEST) end(1002, ""); else end(-1, WHY[w > 3 ? 0 : w]); }
      return 2;
    }
    case PF_VERSIONS: {
      if (!asked || !_list || an < 1) { out[1] = PS_BAD; return 2; }
      if (a[0] & 1) _vers.clear();
      for (int i = 1; i < an;) { int e = i; while (e < an && a[e] != '\n') e++; if (e > i && e - i < 24 && _vers.size() < 60) _vers.push_back(std::string((const char*)a + i, e - i)); i = e + 1; }
      if (a[0] & 2) end(1001, "");
      return 2;
    }
    default: return 2 + wanted(out + 2);
  }
}

}  // namespace l2
