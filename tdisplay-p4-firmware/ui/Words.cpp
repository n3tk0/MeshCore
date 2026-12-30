// SPDX-License-Identifier: GPL-3.0-only
#include "Words.h"
#include <string.h>
#include <stdint.h>
#include "../../ui-encoder/Dictionary.h"   // most frequent first; Cyrillic letters are the single bytes E0..FF

void suggestWords(const char* prefix, char out[3][32]) {
  uint8_t key[16];
  int n = 0;
  size_t plen = strlen(prefix);
  if (plen >= 24) return;
  for (const uint8_t* p = (const uint8_t*)prefix; *p;) {
    if (n == sizeof(key)) return;
    uint8_t b;
    if (*p < 0x80) b = *p++;
    else if ((*p & 0xE0) == 0xC0 && p[1]) {
      int cp = (p[0] & 0x1F) << 6 | (p[1] & 0x3F);
      p += 2;
      if (cp >= 0x410 && cp <= 0x42F) cp += 32;
      if (cp < 0x430 || cp > 0x44F) return;
      b = cp - 0x430 + 0xE0;
    } else return;
    if (b >= 'A' && b <= 'Z') b += 32;
    if (b < 0x80 && (b < 'a' || b > 'z') && b != '\'') return;
    key[n++] = b;
  }
  if (!n) return;
  int found = 0;
  while (found < 3 && out[found][0]) found++;   // the learned ones stay in front
  const int before = found;
  for (const char* w = key[0] >= 0xE0 ? DICT_BG : DICT_EN; *w && found < 3;) {
    int len = strlen(w);
    if (len > n && !memcmp(w, key, n)) {
      char* o = out[found];
      size_t j = plen;
      memcpy(o, prefix, plen);
      bool fits = true;
      for (int i = n; i < len && fits; i++) {
        uint8_t b = w[i];
        if (j + 3 > 32) fits = false;
        else if (b < 0x80) o[j++] = b;
        else { int cp = 0x430 + b - 0xE0; o[j++] = 0xC0 | cp >> 6; o[j++] = 0x80 | (cp & 0x3F); }
      }
      o[fits ? j : 0] = 0;
      for (int i = 0; i < before && fits; i++) if (!strcmp(out[i], o)) { fits = false; o[0] = 0; }
      if (fits) found++;
    }
    w += len + 1;
  }
}

bool knownWord(const char* word) {
  char key[32]; size_t n = 0;
  for (const uint8_t* p = (const uint8_t*)word; *p; n++) {
    if (n + 1 == sizeof(key)) return false;
    if (*p < 0x80) key[n] = *p++;
    else if ((*p & 0xE0) != 0xC0 || !p[1]) return true;   // an emoji or another alphabet: nothing to learn
    else {
      int cp = (p[0] & 0x1F) << 6 | (p[1] & 0x3F); p += 2;
      if (cp < 0x430 || cp > 0x44F) return false;         // a letter that no word of the dictionary has
      key[n] = (char)(cp - 0x430 + 0xE0);
    }
  }
  key[n] = 0;
  for (const char* w = (uint8_t)key[0] >= 0xE0 ? DICT_BG : DICT_EN; *w; w += strlen(w) + 1) if (!strcmp(w, key)) return true;
  return false;
}
