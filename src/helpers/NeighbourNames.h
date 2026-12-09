#pragma once

#include <helpers/UTF8Helpers.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/** Max stored buffer per cached neighbor name (31 UTF-8 bytes + NUL, matching advert name field). */
#define NEIGHBOUR_NAME_MAX 32

namespace NeighbourNames {

struct CliEntry {
  const uint8_t* pub_key;
  uint32_t secs_ago;
  int8_t snr;
  const char* name;
};

inline void clearName(char dest[NEIGHBOUR_NAME_MAX]) {
  if (dest) memset(dest, 0, NEIGHBOUR_NAME_MAX);
}

inline bool isAsciiSpace(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/**
 * Copies [src] into [dest] (up to 31 valid UTF-8 bytes + NUL), replacing ':' and ASCII control
 * chars with '_'. If [src] is null, empty, or whitespace-only, [dest] is left unchanged so a
 * subsequent nameless DISCOVER_RESP does not wipe a previously heard advert name.
 */
inline void setName(char dest[NEIGHBOUR_NAME_MAX], const char* src) {
  if (!dest || !src || *src == '\0') return;

  size_t raw_len = strlen(src);
  size_t start = 0;
  while (start < raw_len && isAsciiSpace(static_cast<unsigned char>(src[start]))) start++;
  size_t end = raw_len;
  while (end > start && isAsciiSpace(static_cast<unsigned char>(src[end - 1]))) end--;
  if (end <= start) return;

  char sanitized[64];
  size_t copy_len = end - start;
  if (copy_len >= sizeof(sanitized)) copy_len = sizeof(sanitized) - 1;
  for (size_t i = 0; i < copy_len; i++) {
    unsigned char c = static_cast<unsigned char>(src[start + i]);
    if (c < 0x20 || c == 0x7F || c == ':') {
      sanitized[i] = '_';
    } else {
      sanitized[i] = static_cast<char>(c);
    }
  }
  sanitized[copy_len] = '\0';

  size_t valid_len = mesh::validUtf8PrefixLength(sanitized, NEIGHBOUR_NAME_MAX - 1);
  if (valid_len == 0) return;
  memcpy(dest, sanitized, valid_len);
  memset(dest + valid_len, 0, NEIGHBOUR_NAME_MAX - valid_len);
}

/**
 * Formats sorted neighbor entries starting at [offset] for the `neighbors.names [offset]` CLI command:
 * `<8-hex>:<secs_ago>:<snr_x4>:<name>` separated by `\n`, fitting within [maxLen] (default 155 bytes).
 * Appends `\n+` when additional entries remain beyond [offset]. Writes `-none-` when empty/out-of-range.
 */
inline void formatCliReply(const CliEntry* sorted, int count, int offset, char* reply, size_t maxLen = 155) {
  if (!reply || maxLen < 8) return;
  if (!sorted || count <= 0 || offset < 0 || offset >= count) {
    strcpy(reply, "-none-");
    return;
  }

  static const char hex_chars[] = "0123456789ABCDEF";
  size_t used = 0;
  bool more = false;

  for (int i = offset; i < count; i++) {
    const CliEntry& item = sorted[i];
    if (!item.pub_key) continue;

    char hex[9];
    for (int b = 0; b < 4; b++) {
      uint8_t v = item.pub_key[b];
      hex[b * 2] = hex_chars[v >> 4];
      hex[b * 2 + 1] = hex_chars[v & 0x0F];
    }
    hex[8] = '\0';

    char safe_name[NEIGHBOUR_NAME_MAX];
    clearName(safe_name);
    setName(safe_name, item.name);

    char line[72];
    int n = snprintf(line, sizeof(line), "%s%s:%lu:%d:%s",
                     (used > 0 ? "\n" : ""),
                     hex,
                     static_cast<unsigned long>(item.secs_ago),
                     static_cast<int>(item.snr),
                     safe_name);
    if (n <= 0) continue;
    size_t line_len = static_cast<size_t>(n);
    if (line_len >= sizeof(line)) line_len = sizeof(line) - 1;

    // Reserve 2 bytes for "\n+" whenever another entry follows so the continuation marker always fits.
    size_t reserve = (i + 1 < count) ? 2 : 0;
    if (used + line_len + reserve > maxLen) {
      more = true;
      break;
    }

    memcpy(reply + used, line, line_len);
    used += line_len;
  }

  if (used == 0) {
    strcpy(reply, "-none-");
    return;
  }
  if (more && used + 2 <= maxLen) {
    reply[used++] = '\n';
    reply[used++] = '+';
  }
  reply[used] = '\0';
}

/**
 * Encodes one REQ_TYPE_GET_NEIGHBOURS v1 binary entry:
 * `[pubkey_prefix][heard_seconds_ago 4B LE][snr 1B][name_len 1B][name UTF-8]`.
 * Returns bytes written, or 0 if it does not fit in [bufCap].
 */
inline size_t packV1Entry(uint8_t* buf, size_t bufCap, const uint8_t* pubKey, uint8_t prefixLen,
                          uint32_t secsAgo, int8_t snr, const char* name) {
  if (!buf || !pubKey || prefixLen == 0) return 0;

  char safe_name[NEIGHBOUR_NAME_MAX];
  clearName(safe_name);
  setName(safe_name, name);
  size_t name_len = strlen(safe_name);

  size_t need = static_cast<size_t>(prefixLen) + 4 + 1 + 1 + name_len;
  if (need > bufCap) return 0;

  size_t p = 0;
  memcpy(buf + p, pubKey, prefixLen);
  p += prefixLen;
  buf[p++] = static_cast<uint8_t>(secsAgo & 0xFF);
  buf[p++] = static_cast<uint8_t>((secsAgo >> 8) & 0xFF);
  buf[p++] = static_cast<uint8_t>((secsAgo >> 16) & 0xFF);
  buf[p++] = static_cast<uint8_t>((secsAgo >> 24) & 0xFF);
  buf[p++] = static_cast<uint8_t>(snr);
  buf[p++] = static_cast<uint8_t>(name_len);
  if (name_len > 0) {
    memcpy(buf + p, safe_name, name_len);
    p += name_len;
  }
  return p;
}

}  // namespace NeighbourNames
