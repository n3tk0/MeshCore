#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <helpers/TextPack.h>
#include <helpers/TxtDataHelpers.h>
#include <helpers/UTF8Helpers.h>

// Several room posts in one datagram, each with its own author and time (TXT_TYPE_SIGNED_MULTI). The
// receiver splits them again; one ACK, over the bytes up to the end of the last post, covers them all.
// Header only, no Arduino dependency.
//
//   4  timestamp of the LAST post (little endian, as all here)
//   1  TXT_TYPE_SIGNED_MULTI << 2 | attempt
//   4  key prefix of the room server
//   1  number of posts, 1 .. ROOM_MULTI_MAX_POSTS, oldest first
//   per post:
//     1      ROOM_MULTI_PACKED (text as in TextPack.h) | ROOM_MULTI_SAME_AUTHOR (as the post before)
//     1      length of the text as sent
//     1..5   not for the first post: timestamp minus the one before it (mod 2^32), LEB128
//     4      author key prefix, left out with ROOM_MULTI_SAME_AUTHOR
//     n      the text, not terminated
//   then only the zeros of the encryption padding
//
// The first post's timestamp is the header's one minus the sum of the differences.

#define ROOM_MULTI_HDR_LEN       10
#define ROOM_MULTI_MAX_LEN       176   // the most createDatagram() takes for a TXT_MSG (11 AES blocks)
#define ROOM_MULTI_MAX_POSTS     16    // no more than the receiver remembers (RoomPostSeen)
#define ROOM_MULTI_TEXT_MAX      151   // UTF-8 bytes of one post (the room server's MAX_POST_TEXT_LEN)

#define ROOM_MULTI_PACKED        0x01
#define ROOM_MULTI_SAME_AUTHOR   0x02

// kept small: the nRF52 framework builds with -Ofast, which inlines and unrolls these into kilobytes, and
// the Wio Tracker L1 companion has next to no flash left
#if defined(NRF52_PLATFORM)
  #define ROOM_MULTI_SMALL  __attribute__((noinline, optimize("Os")))
#else
  #define ROOM_MULTI_SMALL
#endif

struct RoomMultiPost {
  uint8_t  author[4];
  uint32_t timestamp;
  char     text[ROOM_MULTI_TEXT_MAX + 1];
};

struct RoomMultiWriter {
  uint8_t data[ROOM_MULTI_MAX_LEN];
  size_t  len = 0;
  uint8_t count = 0;
  uint32_t last_timestamp = 0;
  uint8_t last_author[4];

  void begin(const uint8_t* server_prefix) {
    memset(data, 0, sizeof(data));
    memcpy(&data[5], server_prefix, 4);
    data[4] = TXT_TYPE_SIGNED_MULTI << 2;   // the sender adds the attempt number
    len = ROOM_MULTI_HDR_LEN;
    count = 0;
  }

  // false and nothing changed when it does not fit
  bool add(const uint8_t* author, uint32_t timestamp, const char* text) {
    if (count >= ROOM_MULTI_MAX_POSTS) return false;

    // one text the receiver refuses would take the others with it: cut off UTF-8 and control characters
    char clean[ROOM_MULTI_TEXT_MAX + 1];
    size_t n = mesh::validUtf8PrefixLength(text, ROOM_MULTI_TEXT_MAX);
    for (size_t i = 0; i < n; i++) {
      char c = text[i];
      clean[i] = ((uint8_t)c < 0x20 && c != '\t' && c != '\n' && c != '\r') ? ' ' : c;
    }
    clean[n] = 0;

    const uint8_t* body = (const uint8_t*)clean;
    uint8_t flags = 0;
    uint8_t packed[ROOM_MULTI_TEXT_MAX + 1];
    int p = textPack(clean, packed, sizeof(packed));
    if (p >= 0 && (size_t)p < n) {
      body = packed;
      n = p;
      flags |= ROOM_MULTI_PACKED;
    }

    uint8_t delta[5];
    size_t d = 0;
    if (count) {
      uint32_t v = timestamp - last_timestamp;
      do {
        delta[d++] = (v & 0x7F) | (v > 0x7F ? 0x80 : 0);
        v >>= 7;
      } while (v);
      if (memcmp(author, last_author, 4) == 0) flags |= ROOM_MULTI_SAME_AUTHOR;
    }
    size_t need = 2 + d + ((flags & ROOM_MULTI_SAME_AUTHOR) ? 0 : 4) + n;
    if (len + need > sizeof(data)) return false;

    data[len++] = flags;
    data[len++] = (uint8_t)n;
    memcpy(&data[len], delta, d);
    len += d;
    if (!(flags & ROOM_MULTI_SAME_AUTHOR)) {
      memcpy(&data[len], author, 4);
      len += 4;
    }
    memcpy(&data[len], body, n);
    len += n;

    memcpy(last_author, author, 4);
    last_timestamp = timestamp;
    memcpy(data, &timestamp, 4);
    data[9] = ++count;
    return true;
  }
};

class RoomMultiReader {
  const uint8_t* _data = NULL;
  size_t _len = 0, _pos = 0, _end = 0;
  int _count = 0, _next = 0;
  uint32_t _timestamp = 0;
  uint8_t _author[4];

  // the post at _pos, `delta` seconds after the one before; false when anything is wrong with it
  ROOM_MULTI_SMALL bool read(int i, uint32_t& delta, RoomMultiPost& post) {
    if (_len - _pos < 2) return false;
    uint8_t flags = _data[_pos++];
    size_t n = _data[_pos++];
    if (flags & ~(ROOM_MULTI_PACKED | ROOM_MULTI_SAME_AUTHOR)) return false;
    if (n > ROOM_MULTI_TEXT_MAX) return false;
    delta = 0;
    if (i > 0) {
      for (int shift = 0; ; shift += 7) {
        if (_pos >= _len || shift > 28) return false;
        uint8_t b = _data[_pos++];
        if (shift == 28 && b > 0x0F) return false;   // over 32 bits
        delta |= (uint32_t)(b & 0x7F) << shift;
        if (!(b & 0x80)) break;
      }
    }
    if (flags & ROOM_MULTI_SAME_AUTHOR) {
      if (i == 0) return false;
    } else {
      if (_len - _pos < 4) return false;
      memcpy(_author, &_data[_pos], 4);
      _pos += 4;
    }
    memcpy(post.author, _author, 4);
    if (_len - _pos < n) return false;
    const uint8_t* body = &_data[_pos];
    _pos += n;

    size_t text_len = n;
    if (n && memchr(body, 0, n)) return false;
    if (flags & ROOM_MULTI_PACKED) {
      int u = textUnpack(body, n, post.text, sizeof(post.text));
      if (u < 0) return false;
      text_len = u;
    } else {
      memcpy(post.text, body, n);
      post.text[n] = 0;
    }
    return mesh::isValidUtf8TextAndPadding((const uint8_t*)post.text, text_len);
  }

public:
  // Checks the whole message. False when any part is wrong: then none of it may be used.
  ROOM_MULTI_SMALL bool open(const uint8_t* data, size_t len) {
    _data = data;
    _len = len;
    _count = _next = 0;
    if (len < ROOM_MULTI_HDR_LEN || (data[4] >> 2) != TXT_TYPE_SIGNED_MULTI) return false;
    int count = data[9];
    if (count < 1 || count > ROOM_MULTI_MAX_POSTS) return false;

    RoomMultiPost post;
    uint32_t delta, sum = 0;
    _pos = ROOM_MULTI_HDR_LEN;
    for (int i = 0; i < count; i++) {
      if (!read(i, delta, post)) return false;
      sum += delta;
    }
    _end = _pos;
    for (size_t i = _end; i < len; i++) if (data[i]) return false;

    memcpy(&_timestamp, data, 4);
    _timestamp -= sum;
    _count = count;
    _pos = ROOM_MULTI_HDR_LEN;
    return true;
  }
  size_t length() const { return _end; }   // without the padding: what the ACK is computed over
  int count() const { return _count; }

  ROOM_MULTI_SMALL bool next(RoomMultiPost& post) {
    if (_next >= _count) return false;
    uint32_t delta;
    if (!read(_next++, delta, post)) return false;
    _timestamp += delta;
    post.timestamp = _timestamp;
    return true;
  }
};

// The room posts shown last, so that a retry of a multi-post message does not show them again.
class RoomPostSeen {
  struct Entry { uint8_t room[4]; uint8_t author[4]; uint32_t timestamp; bool used; };
  Entry _list[ROOM_MULTI_MAX_POSTS] = {};
  int _next = 0;
public:
  ROOM_MULTI_SMALL bool has(const uint8_t* room, const uint8_t* author, uint32_t timestamp) const {
    for (const Entry& e : _list) {
      if (e.used && e.timestamp == timestamp && memcmp(e.author, author, 4) == 0 && memcmp(e.room, room, 4) == 0) return true;
    }
    return false;
  }
  ROOM_MULTI_SMALL void add(const uint8_t* room, const uint8_t* author, uint32_t timestamp) {
    if (has(room, author, timestamp)) return;
    Entry& e = _list[_next];
    _next = (_next + 1) % ROOM_MULTI_MAX_POSTS;
    memcpy(e.room, room, 4);
    memcpy(e.author, author, 4);
    e.timestamp = timestamp;
    e.used = true;
  }
  ROOM_MULTI_SMALL void forget(const uint8_t* room) {
    for (Entry& e : _list) if (memcmp(e.room, room, 4) == 0) e.used = false;
  }
};
