#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// One byte per letter for Bulgarian (and most Cyrillic) text, to save airtime: a Cyrillic letter is two
// bytes in UTF-8. Header only, no Arduino dependency. Only sent to a receiver that says it can read it
// (TEXT_PACK_CAP, appended to a room login), as TXT_TYPE_SIGNED_PACKED.
//
//   0x01..0x7F  ASCII as it is (0x00 never appears, so packed text is still a C string)
//   0x80..0xBF  U+0410..U+044F (А..я)
//   0xC0..      the characters in textPackExtra()
// Anything else (emoji, other scripts, broken UTF-8) is not packed: the message goes out as UTF-8.

// After the password of a room login: NUL, 'T', 'P', 1 (reads packed text), then the highest level: 2 =
// also several posts in one message (RoomMulti.h). The 1 stays where it is, as a room server that only
// knows packed text compares those four bytes. A stock server compares the password as a C string and
// never looks further; the zero padding of the encryption cannot look like this.
#define TEXT_PACK_CAP       "\0TP\x01\x02"
#define TEXT_PACK_CAP_LEN   5

#define TEXT_CAP_NONE       0
#define TEXT_CAP_PACKED     1
#define TEXT_CAP_MULTI      2

// What a login says it reads; `p`: the `len` bytes from the password's NUL on
inline int textPackCapLevel(const uint8_t* p, size_t len) {
  if (len < 4 || memcmp(p, TEXT_PACK_CAP, 4) != 0) return TEXT_CAP_NONE;
  return (len >= 5 && p[4] >= TEXT_CAP_MULTI) ? TEXT_CAP_MULTI : TEXT_CAP_PACKED;
}

// Code point of the single byte code 0xC0 + i, 0 past the end of the table. Append only.
inline uint16_t textPackExtra(int i) {
  static const uint16_t t[] = {
    0x0401, 0x0451, 0x0400, 0x0450, 0x040D, 0x045D,           // Ё ё Ѐ ѐ Ѝ ѝ
    0x201E, 0x201C, 0x201D, 0x2018, 0x2019, 0x2013, 0x2014,   // „ “ ” ‘ ’ – —
    0x2116, 0x2026, 0x00AB, 0x00BB,                           // № … « »
    0x00B0, 0x20AC, 0x00A7, 0x2022, 0x00D7, 0x00B1            // ° € § • × ±
  };
  return (i >= 0 && i < (int)(sizeof(t) / sizeof(t[0]))) ? t[i] : 0;
}

// Packs the C string `utf8` into `out` (NUL terminated). Returns the packed length, -1 when a character
// has no code or `out_size` is too small.
inline int textPack(const char* utf8, uint8_t* out, size_t out_size) {
  if (out_size == 0) return -1;
  const uint8_t* p = (const uint8_t*)utf8;
  size_t n = 0;
  while (*p) {
    uint32_t cp;
    uint8_t c;
    if (*p < 0x80) {
      cp = *p++;
    } else if (*p >= 0xC2 && *p <= 0xDF && (p[1] & 0xC0) == 0x80) {
      cp = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
      p += 2;
    } else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
      cp = ((uint32_t)(*p & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
      if (cp < 0x800) return -1;   // over long
      p += 3;
    } else {
      return -1;
    }
    if (cp < 0x80) {
      c = (uint8_t)cp;
    } else if (cp >= 0x0410 && cp <= 0x044F) {
      c = (uint8_t)(0x80 + (cp - 0x0410));
    } else {
      int i = 0;
      while (textPackExtra(i) && textPackExtra(i) != cp) i++;
      if (!textPackExtra(i)) return -1;
      c = (uint8_t)(0xC0 + i);
    }
    if (n + 1 >= out_size) return -1;
    out[n++] = c;
  }
  out[n] = 0;
  return (int)n;
}

// Unpacks `len` bytes into the C string `out`. Returns its length, -1 on an unknown code, a zero byte
// or when it does not fit (never writes past `out_size`).
inline int textUnpack(const uint8_t* in, size_t len, char* out, size_t out_size) {
  if (out_size == 0) return -1;
  out[0] = 0;
  size_t n = 0;
  for (size_t k = 0; k < len; k++) {
    uint8_t c = in[k];
    uint32_t cp = c;
    if (c == 0) return -1;
    if (c >= 0xC0) {
      cp = textPackExtra(c - 0xC0);
      if (!cp) return -1;
    } else if (c >= 0x80) {
      cp = 0x0410 + (c - 0x80);
    }
    size_t need = cp < 0x80 ? 1 : (cp < 0x800 ? 2 : 3);
    if (n + need >= out_size) { out[n] = 0; return -1; }
    if (need == 1) {
      out[n++] = (char)cp;
    } else if (need == 2) {
      out[n++] = (char)(0xC0 | (cp >> 6));
      out[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
      out[n++] = (char)(0xE0 | (cp >> 12));
      out[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
      out[n++] = (char)(0x80 | (cp & 0x3F));
    }
  }
  out[n] = 0;
  return (int)n;
}
