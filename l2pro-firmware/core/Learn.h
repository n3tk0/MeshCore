// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The words this person writes: those the built-in dictionary lacks, and which word came after which.
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace l2 {

class Learned {
  struct Pair { std::string a, b; };
  std::vector<std::string> _w;      // small letters, the latest used first
  std::vector<Pair> _p;
  bool _dirty = false;
public:
  static constexpr size_t WORDS = 300, PAIRS = 400, MAX_WORD = 30;   // MAX_WORD in bytes
  // a message that was sent; known(word) = the dictionary has it
  void learn(const char* text, bool (*known)(const char* word));
  // up to 3 words into out, behind the ones already there; word "" = what usually follows prev
  void suggest(const char* prev, const char* word, char out[3][32]) const;
  void clear() { _w.clear(); _p.clear(); _dirty = true; }
  int count() const { return (int)_w.size(); }
  bool dirty() const { return _dirty; }
  void saved() { _dirty = false; }
  std::string save() const;         // text: a word a line, then an empty line, then "a b" a line
  void load(const char* s, size_t n);
};

std::string lower(const std::string& s);

}  // namespace l2
