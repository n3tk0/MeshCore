#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Ring of room posts in flash for the web room server (docs/room_server_web.md). No Arduino
// dependency: the file access is behind RoomPostIO.
//
// Posts are fixed size records, appended to small segment files. Nothing is ever rewritten in place
// (no header or head index): the oldest segment file is deleted once none of its records is in the
// window any more. A RAM index (timestamp, author prefix, position) of the newest posts means that
// looking for a client's unsynced posts and counting them never reads the flash.

#define ROOM_POSTS_MAX        1000
#define ROOM_POSTS_PER_SEG     100
#define ROOM_POST_TEXT_SIZE    152            // MAX_POST_TEXT_LEN + 1
#define ROOM_POST_MAX_AGE     (30UL * 24 * 60 * 60)
#define ROOM_POST_MAGIC       0xA7
#define ROOM_POST_UNSYNCED    0x01            // flags: written before the clock was set, its age is not known

struct __attribute__((packed)) RoomPostRec {
  uint32_t ts;                 // by OUR clock, strictly increasing
  uint8_t  author[32];
  uint8_t  flags;              // ROOM_POST_*
  char     text[ROOM_POST_TEXT_SIZE];
  uint8_t  magic;
  uint16_t crc;                // of everything before it
};
static_assert(sizeof(RoomPostRec) == 192, "post record size is part of the file format");

class RoomPostIO {
public:
  // segment numbers present, in any order; returns how many were written to `out`
  virtual int list(uint32_t* out, int max) = 0;
  virtual size_t size(uint32_t seg) = 0;
  virtual bool read(uint32_t seg, size_t offset, void* buf, size_t len) = 0;
  virtual bool append(uint32_t seg, const void* buf, size_t len) = 0;
  virtual void remove(uint32_t seg) = 0;
};

class RoomPostStore {
  struct Entry {
    uint32_t ts;
    uint32_t author4;
    uint16_t seg;              // low 16 bits of the segment number
    uint8_t  slot;
    uint8_t  flags;
  };
  static const int MAX_SEGS = ROOM_POSTS_MAX / ROOM_POSTS_PER_SEG + 4;

  RoomPostIO* _io = nullptr;
  Entry _idx[ROOM_POSTS_MAX];  // ring, oldest at _head
  int _head = 0, _count = 0;
  uint32_t _first_seg = 1;     // oldest segment file
  uint32_t _cur_seg = 1;       // segment being appended to
  int _cur_slots = 0;          // records in it
  uint32_t _last_ts = 0;

  static uint16_t crc16(const uint8_t* p, size_t n) {
    uint16_t c = 0xFFFF;
    while (n--) {
      c ^= (uint16_t)(*p++) << 8;
      for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : (c << 1);
    }
    return c;
  }
  static bool valid(const RoomPostRec& r) {
    return r.magic == ROOM_POST_MAGIC && r.crc == crc16((const uint8_t*)&r, sizeof(r) - 2);
  }
  const Entry& at(int i) const { return _idx[(_head + i) % ROOM_POSTS_MAX]; }
  uint32_t fullSeg(uint16_t low) const { return _cur_seg - (uint16_t)((uint16_t)_cur_seg - low); }

  void dropOldest() {
    if (_count == 0) return;
    _head = (_head + 1) % ROOM_POSTS_MAX;
    _count--;
  }
  void push(const RoomPostRec& r, uint32_t seg, int slot) {
    if (_count == ROOM_POSTS_MAX) dropOldest();
    Entry& e = _idx[(_head + _count) % ROOM_POSTS_MAX];
    e.ts = r.ts;
    memcpy(&e.author4, r.author, 4);
    e.seg = (uint16_t)seg;
    e.slot = (uint8_t)slot;
    e.flags = r.flags;
    _count++;
    if (r.ts > _last_ts) _last_ts = r.ts;
  }
  uint32_t keepSeg() const { return _count ? fullSeg(at(0).seg) : _cur_seg; }

public:
  void clear() {
    _head = _count = 0;
    _first_seg = _cur_seg = 1;
    _cur_slots = 0;
    _last_ts = 0;
  }

  void begin(RoomPostIO* io) {
    _io = io;
    clear();
    uint32_t segs[MAX_SEGS * 2];
    int n = io->list(segs, MAX_SEGS * 2);
    for (int i = 1; i < n; i++) {          // insertion sort
      uint32_t v = segs[i];
      int k = i;
      for (; k > 0 && segs[k - 1] > v; k--) segs[k] = segs[k - 1];
      segs[k] = v;
    }
    int from = 0;
    while (n - from > MAX_SEGS) io->remove(segs[from++]);
    if (from >= n) return;
    _first_seg = segs[from];
    for (int i = from; i < n; i++) {
      size_t sz = io->size(segs[i]);
      int slots = sz / sizeof(RoomPostRec);
      if (slots > ROOM_POSTS_PER_SEG) slots = ROOM_POSTS_PER_SEG;
      _cur_seg = segs[i];
      _cur_slots = slots;
      // a record cut off by a power loss: never append behind it
      if (sz % sizeof(RoomPostRec)) _cur_slots = ROOM_POSTS_PER_SEG;
      for (int s = 0; s < slots; s++) {
        RoomPostRec r;
        if (!io->read(segs[i], s * sizeof(r), &r, sizeof(r)) || !valid(r)) continue;
        if (r.ts <= _last_ts) continue;    // timestamps must stay in order
        push(r, segs[i], s);
      }
    }
    while (trim()) { }
  }

  // Deletes one segment file that no longer holds a post of the window; false when there is none.
  // Deleting is slow on SPIFFS, so add() and expire() leave it to the caller's loop.
  bool trim() {
    if (!_io || _first_seg >= keepSeg()) return false;
    _io->remove(_first_seg++);
    return true;
  }

  int count() const { return _count; }
  uint32_t lastTimestamp() const { return _last_ts; }
  uint32_t timestampAt(int i) const { return at(i).ts; }
  bool authorIs(int i, const uint8_t* pub_key) const { return memcmp(&at(i).author4, pub_key, 4) == 0; }

  // How many of the oldest posts are over 30 days old at `now` (a clock that has been set). A post
  // written before the clock was set has no real age: it goes once a later post with one is that old.
  int staleCount(uint32_t now) const {
    if (now <= ROOM_POST_MAX_AGE) return 0;
    int n = 0;
    for (int i = 0; i < _count && at(i).ts < now - ROOM_POST_MAX_AGE; i++) {
      if (!(at(i).flags & ROOM_POST_UNSYNCED)) n = i + 1;
    }
    return n;
  }

  // Index of the first post newer than `ts` (count() when there is none).
  int firstAfter(uint32_t ts) const {
    int lo = 0, hi = _count;
    while (lo < hi) {
      int mid = (lo + hi) / 2;
      if (at(mid).ts > ts) hi = mid; else lo = mid + 1;
    }
    return lo;
  }

  bool read(int i, RoomPostRec& r) {
    if (!_io || i < 0 || i >= _count) return false;
    const Entry& e = at(i);
    if (!_io->read(fullSeg(e.seg), e.slot * sizeof(r), &r, sizeof(r)) || !valid(r) || r.ts != e.ts) return false;
    r.text[ROOM_POST_TEXT_SIZE - 1] = 0;
    return true;
  }

  // Appends a post. `ts` is raised when needed so that timestamps only ever go up.
  // Returns the timestamp used, 0 when the flash write failed.
  uint32_t add(const uint8_t* author, uint32_t ts, const char* text, uint8_t flags = 0) {
    if (!_io) return 0;
    if (ts <= _last_ts) ts = _last_ts + 1;
    RoomPostRec r;
    memset(&r, 0, sizeof(r));
    r.ts = ts;
    r.flags = flags;
    memcpy(r.author, author, sizeof(r.author));
    strncpy(r.text, text, ROOM_POST_TEXT_SIZE - 1);
    r.magic = ROOM_POST_MAGIC;
    r.crc = crc16((const uint8_t*)&r, sizeof(r) - 2);

    for (int attempt = 0; attempt < 3; attempt++) {
      if (_cur_slots >= ROOM_POSTS_PER_SEG) {
        _cur_seg++;
        _cur_slots = 0;
        _io->remove(_cur_seg);       // a leftover of the same number
      }
      if (_io->append(_cur_seg, &r, sizeof(r)) && _io->size(_cur_seg) == (size_t)(_cur_slots + 1) * sizeof(r)) {
        push(r, _cur_seg, _cur_slots++);
        return ts;
      }
      _cur_slots = ROOM_POSTS_PER_SEG;   // this file may hold a partial record now
      if (_first_seg < _cur_seg) {       // probably full: give up the oldest segment
        while (_count && fullSeg(at(0).seg) == _first_seg) dropOldest();
        _io->remove(_first_seg++);
      }
    }
    return 0;
  }

  // Forgets posts older than 30 days (see staleCount). Call only with a clock that has been set.
  void expire(uint32_t now) {
    if (!_io) return;
    int n = staleCount(now);
    if (!n) return;
    while (n--) dropOldest();
    if (_count == 0 && _cur_slots > 0) { _cur_seg++; _cur_slots = 0; }   // start a new file, the old ones go
  }
};
