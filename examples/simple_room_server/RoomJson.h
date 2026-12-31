#pragma once

#include <Arduino.h>

// Appends `s` to `out` as a JSON string, quotes included. Text from the mesh is not trusted:
// quotes, backslashes and control characters are escaped (the page only ever puts it in textContent).
inline void jsonStr(String& out, const char* s) {
  out += '"';
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if (c == '"' || c == '\\') {
      out += '\\';
      out += (char)c;
    } else if (c < 0x20 || c == 0x7F) {
      char esc[8];
      snprintf(esc, sizeof(esc), "\\u%04x", c);
      out += esc;
    } else {
      out += (char)c;
    }
  }
  out += '"';
}
