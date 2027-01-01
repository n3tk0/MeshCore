#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <helpers/UTF8Helpers.h>

// Several posts for a member who is behind, in one message, one "Name: text" per line (less airtime).
// No Arduino dependency.

// Appends a line to `out` (`len` bytes so far, at most `max` without the NUL; `out` holds max + 1).
// `name` may be NULL (the text already says who). A new line inside the text is indented by a space,
// so it cannot pass as somebody else's line. False and nothing changed when it does not fit.
inline bool roomAppendLine(char* out, size_t& len, size_t max, const char* name, const char* text) {
  size_t name_len = name ? mesh::validUtf8PrefixLength(name, strlen(name)) : 0;   // advert names may be cut off
  size_t text_len = mesh::validUtf8PrefixLength(text, strlen(text));
  size_t need = (len ? 1 : 0) + (name_len ? name_len + 2 : 0) + text_len;
  for (size_t i = 0; i < text_len; i++) if (text[i] == '\n') need++;
  if (len + need > max) return false;

  if (len) out[len++] = '\n';
  if (name_len) {
    for (size_t i = 0; i < name_len; i++) out[len++] = (uint8_t)name[i] < 0x20 ? ' ' : name[i];
    out[len++] = ':';
    out[len++] = ' ';
  }
  for (size_t i = 0; i < text_len; i++) {
    // a control character would make the receiver refuse the whole message
    out[len++] = ((uint8_t)text[i] < 0x20 && text[i] != '\n') ? ' ' : text[i];
    if (text[i] == '\n') out[len++] = ' ';
  }
  out[len] = 0;
  return true;
}
