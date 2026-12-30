// SPDX-License-Identifier: GPL-3.0-only
#include "Learn.h"
#include <ctype.h>
#include <string.h>

namespace l2 {

std::string lower(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    uint8_t c = s[i];
    if (c >= 'A' && c <= 'Z') o += (char)(c + 32);
    else if (c == 0xD0 && i + 1 < s.size() && (uint8_t)s[i + 1] >= 0x90 && (uint8_t)s[i + 1] <= 0xAF) {   // А..Я
      int cp = 0x410 + (uint8_t)s[++i] - 0x90 + 32;
      o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 63));
    } else o += (char)c;
  }
  return o;
}
static int letters(const std::string& s) { int n = 0; for (char c : s) if ((c & 0xC0) != 0x80) n++; return n; }

void Learned::learn(const char* text, bool (*known)(const char*)) {
  std::string prev;
  for (const char* p = text; *p;) {
    std::string w;
    while (*p && (uint8_t)*p < 0xE2 && ((uint8_t)*p >= 0x80 || isalpha((uint8_t)*p))) w += *p++;
    char sep = *p;
    if (*p) p++;
    while ((*p & 0xC0) == 0x80) p++;                // the rest of an emoji or a long dash
    w = lower(w);
    if (w.size() > MAX_WORD) w.clear();
    if (!w.empty() && !prev.empty()) {
      size_t i = 0;
      while (i < _p.size() && !(_p[i].a == prev && _p[i].b == w)) i++;
      if (i < _p.size()) _p.erase(_p.begin() + i);
      _p.insert(_p.begin(), Pair{prev, w});
      if (_p.size() > PAIRS) _p.pop_back();
      _dirty = true;
    }
    prev = sep == ' ' || !sep ? w : "";   // punctuation breaks the chain
    if (letters(w) < 3 || known(w.c_str())) continue;
    size_t i = 0;
    while (i < _w.size() && _w[i] != w) i++;
    if (i < _w.size()) _w.erase(_w.begin() + i);
    _w.insert(_w.begin(), w);
    if (_w.size() > WORDS) _w.pop_back();
    _dirty = true;
  }
}

void Learned::suggest(const char* prev, const char* word, char out[3][32]) const {
  int n = 0;
  while (n < 3 && out[n][0]) n++;
  auto put = [&](const std::string& s) {
    if (s.size() > 31) return;
    for (int i = 0; i < n; i++) if (lower(out[i]) == lower(s)) return;
    if (n < 3) strcpy(out[n++], s.c_str());
  };
  std::string a = lower(prev), w = lower(word);
  if (!a.empty()) for (auto& p : _p) if (p.a == a && p.b.size() > w.size() && !p.b.compare(0, w.size(), w)) put(word + p.b.substr(w.size()));
  if (!w.empty()) for (auto& s : _w) if (s.size() > w.size() && !s.compare(0, w.size(), w)) put(word + s.substr(w.size()));
}

std::string Learned::save() const {
  std::string s;
  for (auto& w : _w) s += w + "\n";
  s += "\n";
  for (auto& p : _p) s += p.a + " " + p.b + "\n";
  return s;
}
void Learned::load(const char* s, size_t n) {
  _w.clear(); _p.clear(); _dirty = false;
  bool pairs = false;
  for (size_t i = 0; i < n;) {
    size_t e = i;
    while (e < n && s[e] != '\n') e++;
    if (e == n) break;   // no end of line: cut short
    std::string l(s + i, e - i);
    i = e + 1;
    if (l.empty()) { pairs = true; continue; }
    if (!pairs) { if (l.size() <= MAX_WORD && _w.size() < WORDS) _w.push_back(l); }
    else { size_t k = l.find(' '); if (k != std::string::npos && l.size() <= 2 * MAX_WORD + 1 && _p.size() < PAIRS) _p.push_back(Pair{l.substr(0, k), l.substr(k + 1)}); }
  }
}

}  // namespace l2
