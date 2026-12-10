#pragma once

// Ported from Dutch-MeshCore (github.com/Dutch-MeshCore/MeshCore, dmc-dev, e4d65919), MIT.
// Copyright (c) 2025 Scott Powell / rippleradios.com, and the Dutch-MeshCore contributors
// (Elektr0Vodka, Marco, efiten). MIT licence: see license.txt in the repository root.
// Modified for this fork (see docs/packet_filter.md): a non-wrapping uptime clock, look-then-record API.

#include <stdint.h>
#include <string.h>

// Per-origin advert rate limiter: each node's flood advert is forwarded at most once per window, so a
// node that re-advertises every few minutes stops being re-flooded by this repeater while it still stays
// reachable through it once per window.
//
// Memory is fixed however many nodes advertise: the window is cut into a ring of ADVERT_BUCKETS time
// buckets, each a Bloom-style bitset. An origin that passes is recorded in the current bucket only; it
// is held back while any live bucket holds it. A bucket is wiped when the ring comes round to it again,
// so a recorded origin is held back for at least the window and at most one bucket span (window / 7)
// longer. Origins are keyed on the full 32-byte public key, hashed with a per-boot salt into
// ADVERT_PROBES bit positions.
//
// A Bloom set never forgets an origin it holds, so a repeat inside the window is always caught (the old
// 256-entry ring forgot the oldest origins in a busy network). It can wrongly report an origin it never
// saw; such a node is merely held back until the buckets that produced the false hit age out. With
// ADVERT_NOMINAL origins per window that happens to about 2 adverts in 100.
//
// Time is a 64-bit uptime built from millis(), so the 49.7 day wrap is harmless (tick() must see a time
// at least once every 49 days; the repeater calls it from its loop). Header-only for the `native` env.

#define ADVERT_KEY_LEN      32     // full public key
#define ADVERT_MAX_HOURS    720    // 30 days
#ifndef ADVERT_BUCKETS
  #define ADVERT_BUCKETS      8    // time buckets in the ring
#endif
#ifndef ADVERT_BUCKET_BITS
  #define ADVERT_BUCKET_BITS  4096 // bits per bucket (512 bytes): 4 KB in all
#endif
#define ADVERT_PROBES       4      // bit positions per origin
// Origins per window the structure is sized for (false hits stay around 2%). More still works, with a
// steadily rising share of delayed newcomers.
#define ADVERT_NOMINAL      (ADVERT_BUCKETS * (ADVERT_BUCKET_BITS / 16))

class AdvertLimiter {
  uint8_t _bits[ADVERT_BUCKETS][ADVERT_BUCKET_BITS / 8];
  uint16_t _count[ADVERT_BUCKETS];   // origins recorded per bucket
  uint64_t _span_ms;                 // time one bucket covers
  uint64_t _cur_start;               // uptime at which the current bucket began
  uint32_t _salt;
  uint8_t _cur;                      // bucket new origins are recorded in
  bool _started;                     // _cur_start is valid
  uint16_t _hours;                   // 0 = off

  uint64_t _up_ms;
  uint32_t _last_ms;
  bool _have_last;

  static uint32_t mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    h *= 0xC2B2AE35UL;
    h ^= h >> 16;
    return h;
  }

  // FNV-1a over the key, folded with the salt, then a murmur-style finaliser; double hashing for the probes.
  void positions(const uint8_t* key, uint16_t* pos) const {
    uint32_t h = 2166136261UL ^ _salt;
    for (int i = 0; i < ADVERT_KEY_LEN; i++) {
      h ^= key[i];
      h *= 16777619UL;
    }
    uint32_t h1 = mix(h);
    uint32_t h2 = mix(h ^ 0x9E3779B9UL ^ (_salt << 1)) | 1u;   // odd step
    for (int i = 0; i < ADVERT_PROBES; i++) pos[i] = (uint16_t)((h1 + (uint32_t)i * h2) % ADVERT_BUCKET_BITS);
  }

  bool holds(int b, const uint16_t* pos) const {
    for (int i = 0; i < ADVERT_PROBES; i++) {
      if ((_bits[b][pos[i] >> 3] & (1u << (pos[i] & 7))) == 0) return false;
    }
    return true;
  }

  void wipe(int b) {
    memset(_bits[b], 0, sizeof(_bits[b]));
    _count[b] = 0;
  }

  // Moves the ring forward to the current uptime, wiping every bucket that falls out.
  void advance() {
    if (!_started) {
      _started = true;
      _cur_start = _up_ms;
      return;
    }
    uint64_t elapsed = _up_ms - _cur_start;
    if (elapsed >= _span_ms * ADVERT_BUCKETS) {   // silent for a whole ring: nothing is still live
      clear();
      _started = true;
      _cur_start = _up_ms;
      return;
    }
    while (elapsed >= _span_ms) {
      _cur = (uint8_t)((_cur + 1) % ADVERT_BUCKETS);
      wipe(_cur);   // the oldest bucket becomes the new current one
      _cur_start += _span_ms;
      elapsed -= _span_ms;
    }
  }

public:
  AdvertLimiter() : _span_ms(0), _cur_start(0), _salt(0x5EED1234UL), _cur(0), _started(false), _hours(0),
                    _up_ms(0), _last_ms(0), _have_last(false) {
    clear();
  }

  // Changing the window clears every origin: the bucket span depends on it.
  void setWindowHours(uint16_t hours) {
    if (hours > ADVERT_MAX_HOURS) hours = ADVERT_MAX_HOURS;
    if (hours == _hours) return;
    _hours = hours;
    uint64_t window_ms = (uint64_t)hours * 3600ULL * 1000ULL;
    // N buckets, N-1 full spans behind the current one: an origin is held back for at least the window
    _span_ms = hours == 0 ? 0 : (window_ms + (ADVERT_BUCKETS - 2)) / (ADVERT_BUCKETS - 1);
    clear();
  }
  uint16_t getWindowHours() const { return _hours; }
  uint64_t getSpanMs() const { return _span_ms; }

  // Origins currently remembered (each one recorded once per window).
  int getCount() const {
    int n = 0;
    for (int b = 0; b < ADVERT_BUCKETS; b++) n += _count[b];
    return n;
  }
  int getCapacity() const { return ADVERT_NOMINAL; }

  // Reseeds the probe positions and forgets every origin. A per-boot salt keeps anyone from grinding keys
  // that shadow a given node on every repeater alike.
  void setSalt(uint32_t salt) {
    _salt = salt;
    clear();
  }

  void clear() {
    memset(_bits, 0, sizeof(_bits));
    memset(_count, 0, sizeof(_count));
    _cur = 0;
    _started = false;
  }

  // Feeds the clock. Cheap; call with every millis() reading that is at hand.
  void tick(uint32_t now_ms) {
    if (_have_last) _up_ms += (uint32_t)(now_ms - _last_ms);   // unsigned: wrap-safe
    _last_ms = now_ms;
    _have_last = true;
  }

  // True when the advert from `key` (ADVERT_KEY_LEN bytes) may be forwarded now, false when the same
  // origin already passed inside the current window (or, rarely, a false hit stands in for it).
  // `stamp` false only looks; the caller records with a second call once the packet is really
  // forwarded, so an advert a later check drops is not held back for the whole window as well.
  bool allow(const uint8_t* key, uint32_t now_ms, bool stamp = true) {
    tick(now_ms);
    if (_hours == 0 || key == nullptr) return true;
    advance();

    uint16_t pos[ADVERT_PROBES];
    positions(key, pos);
    for (int b = 0; b < ADVERT_BUCKETS; b++) {
      if (_count[b] > 0 && holds(b, pos)) return false;
    }
    if (stamp) {
      for (int i = 0; i < ADVERT_PROBES; i++) _bits[_cur][pos[i] >> 3] |= (uint8_t)(1u << (pos[i] & 7));
      if (_count[_cur] < 0xFFFF) _count[_cur]++;
    }
    return true;
  }
};
