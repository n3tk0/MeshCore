#pragma once

// Pure helpers of the encoder UI: no Arduino, display or mesh dependencies, so they are unit-tested
// natively (test/test_ui_encoder).

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <helpers/LocalTime.h>

namespace ui {

// ---- UTF-8

inline int utf8Len(const char* s) {
  int n = 0;
  for (const unsigned char* p = (const unsigned char*)s; *p; p++) if ((*p & 0xC0) != 0x80) n++;
  return n;
}

inline const char* utf8Skip(const char* s, int chars) {
  const unsigned char* p = (const unsigned char*)s;
  while (*p && chars > 0) {
    p++;
    while ((*p & 0xC0) == 0x80) p++;
    chars--;
  }
  return (const char*)p;
}

// copy up to max_chars characters starting at character 'from'
inline void utf8Slice(char* dest, size_t dest_size, const char* src, int from, int max_chars) {
  const char* a = utf8Skip(src, from);
  const char* b = utf8Skip(a, max_chars);
  size_t n = b - a;
  if (n >= dest_size) n = dest_size - 1;
  memcpy(dest, a, n);
  dest[n] = 0;
}

// Word wrap into lines of at most line_chars characters, breaking at the last space that fits.
// Fills start offsets (bytes into text) and lengths (characters); returns the number of lines.
inline int wrapLines(const char* text, int line_chars, uint8_t* starts, uint8_t* lens, int max_lines) {
  int n = 0;
  const char* p = text;
  while (*p && n < max_lines) {
    while (*p == ' ') p++;
    if (!*p) break;
    const char* start = p;
    const char* last_space = NULL;
    int chars = 0, chars_at_space = 0;
    const char* q = p;
    while (*q && chars < line_chars) {
      if (*q == ' ') { last_space = q; chars_at_space = chars; }
      q = utf8Skip(q, 1);
      chars++;
    }
    starts[n] = (uint8_t)(start - text);
    if (*q && *q != ' ' && last_space) {   // break at the last space
      lens[n++] = (uint8_t)chars_at_space;
      p = last_space + 1;
    } else {
      lens[n++] = (uint8_t)chars;
      p = q;
    }
  }
  return n;
}

// ---- battery

// LiPo state of charge from the resting voltage (mV), 0..100. The device powers off at 3.3 V,
// so that is 0%; the curve between follows a typical 1-cell LiPo discharge under light load.
inline int lipoPercent(uint16_t mv) {
  static const uint16_t MV[]  = { 3300, 3500, 3600, 3700, 3750, 3800, 3850, 3900, 4000, 4100, 4200 };
  static const uint8_t  PCT[] = {    0,    5,   10,   25,   35,   45,   55,   65,   80,   92,  100 };
  const int N = sizeof(MV) / sizeof(MV[0]);
  if (mv <= MV[0]) return 0;
  if (mv >= MV[N - 1]) return 100;
  for (int i = 1; i < N; i++) {
    if (mv <= MV[i]) {
      return PCT[i - 1] + (int)(mv - MV[i - 1]) * (PCT[i] - PCT[i - 1]) / (MV[i] - MV[i - 1]);
    }
  }
  return 100;
}

// ---- time: helpers/LocalTime.h (shared with the repeater CLI)

// ---- encoder acceleration

// Steps to apply for one detent, from the time since the previous detent in the same direction:
// a fast spin moves further, a slow turn stays one step at a time.
inline int accelSteps(unsigned long since_prev_ms, bool same_direction) {
  if (!same_direction) return 1;
  if (since_prev_ms < 30) return 5;
  if (since_prev_ms < 60) return 3;
  if (since_prev_ms < 100) return 2;
  return 1;
}

// quiet hours (Settings > Messages > Quiet): 0 = off, else one of these spans of local time
#define QUIET_PRESETS 6
static const uint8_t QUIET_FROM[QUIET_PRESETS] = { 0, 22, 23, 0, 22, 23 };
static const uint8_t QUIET_TO[QUIET_PRESETS]   = { 0,  7,  7, 7,  6,  6 };

// local: local time in seconds (localTime()); the span may wrap past midnight
inline bool quietNow(uint32_t local, uint8_t preset) {
  if (preset == 0 || preset >= QUIET_PRESETS) return false;
  int h = (int)((local % 86400) / 3600);
  int from = QUIET_FROM[preset], to = QUIET_TO[preset];
  return from <= to ? (h >= from && h < to) : (h >= from || h < to);
}

// Chat separator: the dotted line between two messages goes in the pixel row at the top of the next message's
// first line when no glyph reaches it, else in the last row of the line above (-1; the built-in font's row 7
// is only the descenders of g p q y). dy = the row where the glyphs start in their cell; ink_top = the first
// glyph row the font draws on common letters (the 6x12 font only puts ` Ё Й on its row 0).
constexpr int sepRow(int dy, int ink_top) { return dy + ink_top > 0 ? 0 : -1; }

// ---- range test

// the app's link bars (LinkQuality.bars), 1..5, from the SNR x 4: 5 from 10 dB, 4 from 5, 3 from 0, 2 from -7.5
inline int linkBars(int8_t snr4) {
  return snr4 >= 40 ? 5 : snr4 >= 20 ? 4 : snr4 >= 0 ? 3 : snr4 >= -30 ? 2 : 1;
}

// buzzes for a range test answer: the weaker of the two directions decides, so a better antenna position gives more
inline int rangePulses(int8_t out4, int8_t back4) { return linkBars(out4 < back4 ? out4 : back4); }

// graph rows: -20 dB (bottom) .. +15 dB (top) spread over h pixel rows starting at 'top'; outside values stick to the edge
#define RANGE_GRAPH_MIN4 (-80)
#define RANGE_GRAPH_MAX4 60
inline int graphY(int snr4, int top, int h) {
  if (snr4 < RANGE_GRAPH_MIN4) snr4 = RANGE_GRAPH_MIN4;
  if (snr4 > RANGE_GRAPH_MAX4) snr4 = RANGE_GRAPH_MAX4;
  return top + (RANGE_GRAPH_MAX4 - snr4) * (h - 1) / (RANGE_GRAPH_MAX4 - RANGE_GRAPH_MIN4);
}

// ---- profiles (Quick menu)

enum { PROF_NORMAL, PROF_QUIET, PROF_STEALTH, PROF_EMERGENCY, PROF_COUNT };

// the settings a profile touches; 0 / 1 flags, bright = brightness level
struct ProfState { uint8_t vibe_quiet, buzzer_quiet, bright, tx, repeat; };

// What a profile sets. Always computed from the snapshot taken when Normal was left, so Quiet -> Stealth -> Normal
// ends exactly where it started.
inline ProfState profileTarget(const ProfState& snap, uint8_t prof, uint8_t lowest_bright) {
  ProfState t = snap;
  if (prof == PROF_QUIET || prof == PROF_STEALTH) {
    t.vibe_quiet = t.buzzer_quiet = 1;
    t.bright = lowest_bright;
    if (prof == PROF_STEALTH) t.tx = 0;   // receive only
  } else if (prof == PROF_EMERGENCY) {
    t.repeat = 1;
    t.tx = 1;
  }
  return t;
}

// the /ui_prof file: version, current profile, snapshot (5 flags and levels), xor of the first 7 bytes
#define PROF_FILE_LEN 8
inline void profEncode(uint8_t cur, const ProfState& snap, uint8_t* buf) {
  const uint8_t b[7] = { 1, cur, snap.vibe_quiet, snap.buzzer_quiet, snap.bright, snap.tx, snap.repeat };
  uint8_t x = 0;
  for (int i = 0; i < 7; i++) { buf[i] = b[i]; x ^= b[i]; }
  buf[7] = x;
}

// false = missing or damaged: the caller stays in Normal
inline bool profDecode(const uint8_t* buf, int n, uint8_t max_bright, uint8_t& cur, ProfState& snap) {
  if (n != PROF_FILE_LEN || buf[0] != 1) return false;
  uint8_t x = 0;
  for (int i = 0; i < 7; i++) x ^= buf[i];
  if (x != buf[7] || buf[1] >= PROF_COUNT || buf[2] > 1 || buf[3] > 1 || buf[4] < 1 || buf[4] > max_bright || buf[5] > 1 || buf[6] > 1) return false;
  cur = buf[1];
  snap = { buf[2], buf[3], buf[4], buf[5], buf[6] };
  return true;
}

// ---- radio text

// a LoRa bandwidth in kHz without trailing zeros: 250, 62.5, 7.8, 31.25
inline void formatBw(char* buf, size_t n, float bw) {
  long x = lroundf(bw * 100);
  if (x < 0) x = 0;
  if (x % 100 == 0) snprintf(buf, n, "%ld", x / 100);
  else if (x % 10 == 0) snprintf(buf, n, "%ld.%ld", x / 100, (x % 100) / 10);
  else snprintf(buf, n, "%ld.%02ld", x / 100, x % 100);
}

// the hop count in front of an age, as a list row shows it: "(0)" direct, "(2)" two hops; path_len is the
// contact's out_path_len (unknown path: no prefix). Empty when hops are unknown.
inline void formatHops(char* buf, size_t n, uint8_t path_len, uint8_t unknown) {
  if (path_len == unknown) { if (n) buf[0] = 0; return; }
  snprintf(buf, n, "(%d)", path_len & 63);
}

}  // namespace ui
