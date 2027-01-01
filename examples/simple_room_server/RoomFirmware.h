#pragma once

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Finding a new firmware of the web room server in the GitHub releases, and telling its images from
// others (docs/room_server_web.md). No ESP32 code here: test/test_room_firmware.
//
// Releases are tagged room-web-<version> (.github/workflows/build-room-web.yml); each has an
// ota-manifest.json with the name, size and SHA-256 of the app image.

#define ROOM_FW_TAG_PREFIX  "room-web-"
#define ROOM_FW_TAG_LEN     40

// "v1.19.0-r9" < "v1.19.0-r10": numbers in them count as numbers
static inline int roomFwCompare(const char* a, const char* b) {
  while (*a && *b) {
    if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
      while (*a == '0') a++;
      while (*b == '0') b++;
      size_t na = strspn(a, "0123456789"), nb = strspn(b, "0123456789");
      if (na != nb) return na < nb ? -1 : 1;
      int c = strncmp(a, b, na);
      if (c) return c < 0 ? -1 : 1;
      a += na;
      b += nb;
    } else {
      if (*a != *b) return (unsigned char)*a < (unsigned char)*b ? -1 : 1;
      a++;
      b++;
    }
  }
  return *a ? 1 : *b ? -1 : 0;
}

// The two newest tags in GitHub's list of tags, read piece by piece. Two: the newest may have no files yet.
class RoomFwTags {
  static constexpr const char* START = "refs/tags/" ROOM_FW_TAG_PREFIX;
  char _tag[ROOM_FW_TAG_LEN];
  size_t _match = 0, _len = 0;
  bool _in = false, _long = false;

  void end() {
    _tag[_len] = 0;
    if (_long || _len <= strlen(ROOM_FW_TAG_PREFIX)) return;
    if (roomFwCompare(_tag, newest[0]) == 0) return;   // each is there twice
    if (roomFwCompare(_tag, newest[0]) > 0) {
      memcpy(newest[1], newest[0], sizeof(newest[1]));
      strcpy(newest[0], _tag);
    } else if (roomFwCompare(_tag, newest[1]) > 0) {
      strcpy(newest[1], _tag);
    }
  }

public:
  char newest[2][ROOM_FW_TAG_LEN] = {"", ""};

  void feed(const char* s, size_t n) {
    for (; n; s++, n--) {
      char c = *s;
      if (_in) {
        if (isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_') {
          if (_len < sizeof(_tag) - 1) _tag[_len++] = c; else _long = true;
          continue;
        }
        end();
        _in = false;
        _match = 0;
      }
      if (c == START[_match]) _match++;
      else _match = c == START[0] ? 1 : 0;
      if (START[_match] == 0) {
        _in = true;
        _long = false;
        _len = strlen(ROOM_FW_TAG_PREFIX);
        memcpy(_tag, ROOM_FW_TAG_PREFIX, _len);
        _match = 0;
      }
    }
  }
};

struct RoomFwFile {
  char name[96];
  uint32_t size;
  uint8_t sha256[32];
};

// a value of `key` between s and end: the text in quotes, or the digits
static inline bool roomFwValue(const char* s, const char* end, const char* key, char* out, size_t max) {
  size_t k = strlen(key);
  for (; s + k + 2 < end; s++) {
    if (*s != '"' || memcmp(s + 1, key, k) != 0 || s[k + 1] != '"') continue;
    const char* v = s + k + 2;
    while (v < end && isspace((unsigned char)*v)) v++;
    if (v >= end || *v != ':') continue;   // it was a value, not a key
    v++;
    while (v < end && isspace((unsigned char)*v)) v++;
    bool quoted = v < end && *v == '"';
    if (quoted) v++;
    size_t n = 0;
    while (v < end && (quoted ? *v != '"' : isdigit((unsigned char)*v) != 0)) {
      if (n + 1 >= max || *v == '\\') return false;
      out[n++] = *v++;
    }
    out[n] = 0;
    return v < end && n > 0;
  }
  return false;
}

// the app image of `env` in an ota-manifest.json (tools/ota-manifest-entry.sh)
static inline bool roomFwManifest(const char* json, const char* env, RoomFwFile& f) {
  const char* at = json;
  while ((at = strchr(at, '{')) != NULL) {
    at++;
    const char* end = at + strcspn(at, "{}");
    char v[96];
    if (*end == '}' && roomFwValue(at, end, "env", v, sizeof(v)) && strcmp(v, env) == 0) {
      if (!roomFwValue(at, end, "dfu", f.name, sizeof(f.name))) return false;
      for (const char* c = f.name; *c; c++) {   // it goes into an address
        if (!isalnum((unsigned char)*c) && !strchr("._-+", *c)) return false;
      }
      if (!roomFwValue(at, end, "dfu_size", v, sizeof(v))) return false;
      f.size = strtoul(v, NULL, 10);
      if (!roomFwValue(at, end, "dfu_sha256", v, sizeof(v)) || strlen(v) != 64) return false;
      for (int i = 0; i < 32; i++) {
        char h[3] = {v[2 * i], v[2 * i + 1], 0};
        if (!isxdigit((unsigned char)h[0]) || !isxdigit((unsigned char)h[1])) return false;
        f.sha256[i] = (uint8_t)strtoul(h, NULL, 16);
      }
      return f.size > 0;
    }
    at = end;
  }
  return false;
}

// Is it an app image of this very firmware? A -merged.bin, a repeater or another board would start
// without the web page, or not at all, and only a cable helps then. Fed the image from its start.
class RoomFwImageCheck {
  const char* _mark;      // text that only this firmware's images hold
  size_t _len, _match = 0;
  uint32_t _at = 0;
  bool _app = true, _found = false;

public:
  explicit RoomFwImageCheck(const char* mark) : _mark(mark), _len(strlen(mark)) { }

  void feed(const uint8_t* s, size_t n) {
    static const uint8_t APP[4] = {0x32, 0x54, 0xCD, 0xAB};   // esp_app_desc_t: the bootloader has none
    for (; n; s++, n--, _at++) {
      if (_at == 0 && *s != 0xE9) _app = false;
      if (_at >= 32 && _at < 36 && *s != APP[_at - 32]) _app = false;
      if (_found) continue;
      // the first character of the mark is nowhere else in it, so there is no need to step back
      if (*s == (uint8_t)_mark[_match]) _match++;
      else _match = *s == (uint8_t)_mark[0] ? 1 : 0;
      if (_match == _len) _found = true;
    }
  }
  bool isApp() const { return _app; }              // false as soon as it is known
  bool ok() const { return _app && _at >= 36 && _found; }
};
