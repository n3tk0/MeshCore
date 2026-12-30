// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// How the air was over the last day: how much of the time somebody sent, and the noise. A quarter of an hour each.
#include <stdint.h>

namespace l2 {

class AirDay {
public:
  static constexpr int N = 96;
  static constexpr uint32_t PART_MS = 900000;
  void add(uint32_t air_ms) { _busy += air_ms; _min[_mi] = _min[_mi] + air_ms > 60000 ? 60000 : _min[_mi] + air_ms; }   // a packet, ours or somebody's
  void step(uint32_t ms, int noise) {              // now and then; noise 0 = not known
    if (!_began) { _began = true; _part = _minute = ms; }
    if (noise < 0) { _sum += noise; _n++; }
    while (ms - _minute >= 60000) { _minute += 60000; _mi = (_mi + 1) % 60; _min[_mi] = 0; if (_mins < 60) _mins++; }
    while (ms - _part >= PART_MS) {
      for (int i = 0; i + 1 < N; i++) { _b[i] = _b[i + 1]; _d[i] = _d[i + 1]; }
      _b[N - 1] = part(PART_MS); _d[N - 1] = _n ? _sum / _n : 0;
      if (_have < N) _have++;
      _part += PART_MS; _busy = 0; _sum = _n = 0;
    }
  }
  int count(uint32_t ms) const { return _have < N ? _have + (_began && ms - _part >= 60000) : N; }   // the one that goes on counts too, when there is room
  // the newest is N - 1. Busy in thousandths, noise in dBm, 0 = not known
  int busy(int i, uint32_t ms) const { return now(ms) ? i == N - 1 ? part(ms - _part) * 5 : _b[i + 1] * 5 : _b[i] * 5; }
  int noise(int i, uint32_t ms) const { return now(ms) ? i == N - 1 ? _n ? _sum / _n : 0 : _d[i + 1] : _d[i]; }
  int hour(uint32_t ms) const {                    // thousandths of the last hour, or of what there was of it
    uint32_t s = 0, t = _mins * 60000 + (_began ? ms - _minute : 0); if (t > 3600000) t = 3600000;
    for (uint16_t v : _min) s += v;
    return t < 60000 ? 0 : (int)(s > t ? 1000 : (uint64_t)s * 1000 / t);
  }
private:
  uint8_t _b[N] = {0}; int8_t _d[N] = {0}; int _have = 0;
  uint32_t _busy = 0, _part = 0, _minute = 0; int32_t _sum = 0; int _n = 0; bool _began = false;
  uint16_t _min[60] = {0}; int _mi = 0; uint32_t _mins = 0;
  bool now(uint32_t ms) const { return ms - _part >= 60000; }
  uint8_t part(uint32_t of) const { uint32_t v = of ? (uint64_t)_busy * 200 / of : 0; return v > 200 ? 200 : v; }   // half percents
};

}  // namespace l2
