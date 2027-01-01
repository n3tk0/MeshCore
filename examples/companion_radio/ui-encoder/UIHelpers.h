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
  if (!dest || dest_size == 0) return;
  if (!src) { dest[0] = 0; return; }
  const char* a = utf8Skip(src, from);
  const char* b = utf8Skip(a, max_chars);
  size_t n = b - a;
  if (n >= dest_size) {
    n = dest_size - 1;
    // avoid cutting a multi-byte UTF-8 sequence or leaving a lone lead byte
    while (n > 0 && ((unsigned char)a[n] & 0xC0) == 0x80) n--;
  }
  memcpy(dest, a, n);
  dest[n] = 0;
}

// copy a UTF-8 string into a fixed buffer, trimming any trailing partial UTF-8 sequence
inline void utf8Copy(char* dst, const char* src, size_t size) {
  if (!dst || size == 0) return;
  if (!src) { dst[0] = 0; return; }
  size_t n = 0;
  while (n < size - 1 && src[n]) {
    dst[n] = src[n];
    n++;
  }
  if (n > 0) {
    size_t i = n;
    while (i > 0 && ((unsigned char)dst[i - 1] & 0xC0) == 0x80) i--;
    if (i == 0) {
      n = 0;
    } else {
      unsigned char lead = (unsigned char)dst[i - 1];
      size_t need = (lead < 0x80) ? 1
                  : ((lead & 0xE0) == 0xC0) ? 2
                  : ((lead & 0xF0) == 0xE0) ? 3
                  : ((lead & 0xF8) == 0xF0) ? 4 : 0;
      if (need == 0 || n - (i - 1) < need) n = i - 1;
    }
  }
  dst[n] = 0;
}

// Word wrap into lines of at most line_chars characters, breaking at the last space that fits.
// Fills start offsets (bytes into text) and lengths (characters); returns the number of lines.
inline int wrapLines(const char* text, int line_chars, uint8_t* starts, uint8_t* lens, int max_lines) {
  if (line_chars <= 0) line_chars = 1;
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

// Steps per tick while a joystick direction is held (used only on screens that want acceleration)
inline int joyRepeatStep(uint8_t repeats) {
  if (repeats >= 24) return 3;
  if (repeats >= 12) return 2;
  return 1;
}

// Remap a 4-way direction index (0=UP, 1=DOWN, 2=LEFT, 3=RIGHT) by axes bitmask (bit 0 flip UD, bit 1 flip LR,
// bit 2 swap axes) and optional 180-degree display flip.
inline uint8_t remapDirIdx(uint8_t dir, uint8_t axes, bool flip180) {
  dir &= 3;
  if (axes & 4) dir ^= 2;
  if ((axes & 1) && dir < 2) dir ^= 1;
  if ((axes & 2) && dir >= 2) dir ^= 1;
  if (flip180) dir ^= 1;
  return dir;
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
  if (x > 99999) x = 99999;
  unsigned int xu = (unsigned int)x;
  if (xu % 100 == 0) snprintf(buf, n, "%u", xu / 100);
  else if (xu % 10 == 0) snprintf(buf, n, "%u.%u", xu / 100, (xu % 100) / 10);
  else snprintf(buf, n, "%u.%02u", xu / 100, xu % 100);
}

// the hop count in front of an age, as a list row shows it: "(0)" direct, "(2)" two hops; path_len is the
// contact's out_path_len (unknown path: no prefix). Empty when hops are unknown.
inline void formatHops(char* buf, size_t n, uint8_t path_len, uint8_t unknown) {
  if (path_len == unknown) { if (n) buf[0] = 0; return; }
  snprintf(buf, n, "(%d)", path_len & 63);
}

// Semtech LoRa time-on-air in ms (explicit header, CRC on). cr is 5..8 (or 1..4 -> +4).
inline uint32_t loraAirtimeMs(uint8_t sf, float bw_khz, uint8_t cr, uint8_t payload_bytes, uint16_t preamble = 16) {
  if (sf < 5 || sf > 12 || bw_khz <= 0.1f) return 0;
  if (cr >= 1 && cr <= 4) cr += 4;
  if (cr < 5 || cr > 8) cr = 5;
  float t_sym = (float)(1u << sf) / bw_khz;   // ms
  float t_pre = (preamble + 4.25f) * t_sym;
  int de = (t_sym >= 16.0f) ? 1 : 0;
  int num = 8 * (int)payload_bytes - 4 * (int)sf + 28 + 16;
  int den = 4 * ((int)sf - 2 * de);
  int blk = 0;
  if (num > 0 && den > 0) blk = (num + den - 1) / den;
  int n_pay = 8 + blk * (int)cr;
  return (uint32_t)lroundf(t_pre + n_pay * t_sym);
}

// Short 3-char label for MeshCore PAYLOAD_TYPE_* (0..15)
inline const char* packetTypeName(uint8_t type) {
  static const char* const NAMES[16] = {
    "REQ", "RSP", "TXT", "ACK", "ADV", "GRP", "GDT", "ANR",
    "PTH", "TRC", "MPC", "CTL", "T12", "T13", "T14", "RAW"
  };
  return NAMES[type & 0x0F];
}

// 6-character Maidenhead grid locator (e.g. "KN12pq")
inline void maidenhead(char* buf, size_t n, double lat, double lon) {
  if (n < 7) { if (n) buf[0] = 0; return; }
  double a = lon + 180.0;
  double b = lat + 90.0;
  if (a < 0) a = 0;
  if (a >= 360.0) a = 359.9999;
  if (b < 0) b = 0;
  if (b >= 180.0) b = 179.9999;
  int lon_f = (int)(a / 20.0);
  int lat_f = (int)(b / 10.0);
  double lon_r = a - lon_f * 20.0;
  double lat_r = b - lat_f * 10.0;
  int lon_s = (int)(lon_r / 2.0);
  int lat_s = (int)(lat_r / 1.0);
  int lon_ss = (int)((lon_r - lon_s * 2.0) * 12.0);
  int lat_ss = (int)((lat_r - lat_s * 1.0) * 24.0);
  if (lon_ss > 23) lon_ss = 23;
  if (lat_ss > 23) lat_ss = 23;
  buf[0] = 'A' + lon_f;
  buf[1] = 'A' + lat_f;
  buf[2] = '0' + lon_s;
  buf[3] = '0' + lat_s;
  buf[4] = 'a' + lon_ss;
  buf[5] = 'a' + lat_ss;
  buf[6] = 0;
}

// Haversine distance (metres) and initial bearing (0..359 deg)
inline void geoDistBearing(double lat1, double lon1, double lat2, double lon2, float& dist_m, int& bearing_deg) {
  const double D2R = 0.017453292519943295;
  double p1 = lat1 * D2R, p2 = lat2 * D2R;
  double dp = (lat2 - lat1) * D2R, dl = (lon2 - lon1) * D2R;
  double s1 = sin(dp * 0.5), s2 = sin(dl * 0.5);
  double h = s1 * s1 + cos(p1) * cos(p2) * s2 * s2;
  if (h > 1.0) h = 1.0;
  dist_m = (float)(2.0 * 6371000.0 * asin(sqrt(h)));
  double y = sin(dl) * cos(p2);
  double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  int deg = (int)lround(atan2(y, x) / D2R);
  bearing_deg = ((deg % 360) + 360) % 360;
}

inline const char* compassDir(int deg) {
  static const char* const DIRS[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
  return DIRS[(((deg % 360) + 360 + 22) / 45) % 8];
}

// Compact CayenneLPP decoder for contact telemetry responses: battery voltage (type 116, 0.01V),
// temperature (type 103, 0.1C signed), humidity (type 104, 0.5%).
inline bool parseLppTelemetry(const uint8_t* data, size_t len, uint16_t& batt_mv, int16_t& temp_c10,
                              uint8_t& hum_pct, bool& has_batt, bool& has_temp, bool& has_hum) {
  has_batt = has_temp = has_hum = false;
  batt_mv = 0; temp_c10 = 0; hum_pct = 0;
  size_t i = 0;
  while (i + 2 <= len) {
    uint8_t type = data[i + 1];
    i += 2;
    size_t sz = 0;
    if (type == 116) {          // LPP_VOLTAGE: 2 bytes unsigned, 0.01 V
      sz = 2;
      if (i + sz <= len && !has_batt) {
        uint16_t raw = ((uint16_t)data[i] << 8) | data[i + 1];
        batt_mv = raw * 10;
        has_batt = true;
      }
    } else if (type == 103) {   // LPP_TEMPERATURE: 2 bytes signed, 0.1 C
      sz = 2;
      if (i + sz <= len && !has_temp) {
        temp_c10 = (int16_t)(((uint16_t)data[i] << 8) | data[i + 1]);
        has_temp = true;
      }
    } else if (type == 104) {   // LPP_RELATIVE_HUMIDITY: 1 byte unsigned, 0.5 %
      sz = 1;
      if (i + sz <= len && !has_hum) {
        hum_pct = data[i] / 2;
        has_hum = true;
      }
    } else if (type == 0 || type == 1 || type == 102 || type == 142) sz = 1;   // digital in/out, presence, switch
    else if (type == 2 || type == 3 || type == 101 || type == 115 || type == 117 || type == 121 ||
             type == 125 || type == 128 || type == 132) sz = 2;   // analog, lux, pressure, current, altitude, ppm, power, direction
    else if (type == 135) sz = 3;   // colour
    else if (type == 100 || type == 118 || type == 130 || type == 131 || type == 133) sz = 4;   // generic, Hz, distance, energy, time
    else if (type == 113 || type == 134) sz = 6;   // accelerometer, gyrometer
    else if (type == 136) sz = 9;   // LPP_GPS
    else break;   // unknown LPP type: stop safely
    if (i + sz > len) break;
    i += sz;
  }
  return has_batt || has_temp || has_hum;
}

}  // namespace ui
