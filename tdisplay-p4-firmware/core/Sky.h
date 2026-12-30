// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// What the GPS module hears of each satellite, from its GSV sentences. The place comes from elsewhere; this tells why there is none.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

struct Sat { char sys = 0; uint8_t id = 0, snr = 0; uint32_t at = 0; };   // sys: G GPS, R GLONASS, B BeiDou, E Galileo, Q QZSS; snr in dB-Hz, 0 = known but not heard

class Sky {
public:
  static constexpr int MAX = 40, STRONG = 28;
  static constexpr uint32_t KEEP_MS = 6000;       // each comes once a second
  uint32_t good = 0, bad = 0;                     // whole sentences, broken ones
  uint32_t found_ms = 0;                          // how long the last search took, 0 = not known
  uint8_t tries = 0; bool gave_up = false;        // how many times it was started anew, and that it did not help
  char antenna[24] = {0};                         // what the module says of it, word for word

  void clear(uint32_t ms) { *this = Sky(); _from = ms; }
  uint32_t from() const { return _from; }         // when the search began
  bool shorted() const { return strstr(antenna, "SHORT"); }
  bool talks(uint32_t ms) const { return good && ms - _last < KEEP_MS; }

  void put(char c, uint32_t ms) {
    if (c == '$') { _n = 0; _in = true; return; }
    if (!_in) return;
    if (c != '\r' && c != '\n') { if (_n < (int)sizeof(_line) - 1) _line[_n++] = c; else { _in = false; bad++; } return; }
    _in = false; _line[_n] = 0;
    char* star = strchr(_line, '*');
    uint8_t sum = 0;
    if (star) for (char* p = _line; p < star; p++) sum ^= (uint8_t)*p;
    if (!star || strlen(star) < 3 || strtoul(star + 1, nullptr, 16) != sum) { bad++; return; }
    *star = 0; good++; _last = ms;
    if (strlen(_line) < 6 || _line[5] != ',') return;
    if (!strncmp(_line + 2, "GSV", 3)) satellites(ms);
    else if (!strncmp(_line + 2, "TXT", 3)) { const char* a = strstr(_line, "ANT"); if (a) { strncpy(antenna, a, sizeof(antenna) - 1); } }
  }

  // the strongest first; returns how many there are
  int list(uint32_t ms, Sat* out, int max) const {
    int n = 0;
    for (auto& s : _s) {
      if (!s.sys || ms - s.at >= KEEP_MS) continue;
      int i = n < max ? n++ : max;
      for (; i > 0 && out[i - 1].snr < s.snr; i--) if (i < max) out[i] = out[i - 1];
      if (i < max) out[i] = s;
    }
    return n;
  }
  int heard(uint32_t ms, int least = 1) const { int n = 0; for (auto& s : _s) n += s.sys && ms - s.at < KEEP_MS && s.snr >= least; return n; }
  int best(uint32_t ms) const { int b = 0; for (auto& s : _s) if (s.sys && ms - s.at < KEEP_MS && s.snr > b) b = s.snr; return b; }

private:
  Sat _s[MAX]; char _line[100]; int _n = 0; bool _in = false; uint32_t _from = 0, _last = 0;

  void satellites(uint32_t ms) {
    const char* f[24]; int n = 0;
    for (char* p = _line; p && n < 24; ) { f[n++] = p; p = strchr(p, ','); if (p) *p++ = 0; }
    char sys = _line[0] == 'B' ? 'B' : _line[1] == 'P' ? 'G' : _line[1] == 'L' ? 'R' : _line[1] == 'A' ? 'E' : _line[1] == 'Q' ? 'Q' : _line[1] == 'B' ? 'B' : 'G';
    for (int i = 4; i + 3 < n; i += 4) {           // number, height, direction, strength; a lone field after them is the kind of signal
      int id = atoi(f[i]), snr = atoi(f[i + 3]);
      if (id > 0 && id < 256) note(sys, (uint8_t)id, snr < 0 || snr > 99 ? 0 : (uint8_t)snr, ms);
    }
  }
  void note(char sys, uint8_t id, uint8_t snr, uint32_t ms) {
    Sat* to = nullptr;
    for (auto& s : _s) {
      if (s.sys == sys && s.id == id) { if (ms - s.at < 500 && s.snr > snr) return; to = &s; break; }   // two signals of one: the stronger
      if (!s.sys || ms - s.at >= KEEP_MS) { if (!to) to = &s; }
    }
    if (to) { to->sys = sys; to->id = id; to->snr = snr; to->at = ms; }
  }
};

}  // namespace l2
