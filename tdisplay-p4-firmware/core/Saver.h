// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// When Bluetooth may sleep and when we need to listen to the GPS. Only the decisions; the device does the work.
#include <stdint.h>
#include <string.h>

namespace l2 {

constexpr int BT_IDLES = 5, GPS_STEPS = 5;
constexpr uint32_t BT_IDLE_MIN[BT_IDLES] = {30, 60, 0, 5, 15};     // without a phone, by Settings::bt_idle; 0 = it never sleeps
constexpr uint32_t GPS_STEP_S[GPS_STEPS] = {1, 3, 5, 10, 60};      // by Settings::gps_step

// Bluetooth without a phone: down after a while, back when the screen lights.
class BtSaver {
  uint32_t _seen = 0, _lit = 0; bool _began = false;
public:
  enum Do : uint8_t { KEEP, SLEEP, WAKE };
  static constexpr uint32_t STAY_MS = 180000;    // after the screen was on: time for the phone to find it
  struct In {
    bool off = false;       // turned off by hand
    bool down = false;      // it sleeps now
    bool linked = false;    // a phone is there, or is being let in
    bool busy = false;      // something else needs the memory or the radio: change nothing
    bool screen = false;
    uint32_t idle_min = 0;  // 0 = never
  };
  Do step(uint32_t ms, const In& i) {
    if (!_began) { _began = true; _seen = _lit = ms; }
    if (i.linked) _seen = ms;
    if (i.screen || i.linked) _lit = ms;
    if (ms - _seen > 0x40000000) _seen = ms - 0x40000000;          // the clock of milliseconds starts again after 49 days
    if (ms - _lit > 0x40000000) _lit = ms - 0x40000000;
    if (i.busy) return KEEP;
    if (i.off) return i.down || i.screen ? KEEP : SLEEP;            // it takes a moment: not under the finger
    if (i.down) { if (!i.screen && i.idle_min && ms - _seen >= i.idle_min * 60000) return KEEP; _lit = ms; return WAKE; }   // it may have made room for Wi-Fi: then its time is not over
    return i.idle_min && ms - _seen >= i.idle_min * 60000 && ms - _lit >= STAY_MS ? SLEEP : KEEP;
  }
};

// The receiver works all the time and says where we are every second. With a longer step we listen to it only now and then,
// and with a dark screen the processor sleeps in between.
class GpsPace {
  uint32_t _from = 0, _next = 0, _long_at = 0, _fix = 0; bool _on = false, _open = false, _long = false, _first = false, _clock = false;
public:
  static constexpr uint32_t SLEEP_S = 120;       // on trial: with a dark screen the module has no power between two places
  static constexpr uint32_t WINDOW_MS = 2500, LONG_MS = 10000, LONG_EVERY_MS = 1800000, FIRST_MS = 60000;   // now and then a long one, for the clock: it needs a few seconds in a row
  // fix_at: when the last place came; true = listen now
  bool step(uint32_t ms, bool on, uint32_t step_s, bool have, uint32_t fix_at) {
    if (!on) { _on = false; return false; }
    if (!_on) { _on = _open = _first = true; _long = _clock = false; _from = ms; _fix = fix_at; }
    if (step_s <= 1) { _open = true; _from = ms; return true; }
    if (!_open) {
      if ((int32_t)(ms - _next) < 0 && _next - ms <= step_s * 1000) return false;        // the step may have become shorter
      _open = true; _from = ms; _fix = fix_at;
    }
    bool fresh = have && fix_at != _fix;
    if (fresh && !_long && (!_clock || ms - _long_at >= LONG_EVERY_MS)) { _long = true; _from = ms; }
    if (_long ? ms - _from >= LONG_MS : fresh || ms - _from >= (_first ? FIRST_MS : WINDOW_MS)) {
      if (_long) { _long_at = ms; _clock = true; }
      _open = _long = _first = false; _next = _from + step_s * 1000;
      if ((int32_t)(_next - ms) < 500) _next = ms + 500;
      return false;
    }
    return true;
  }
  uint32_t left(uint32_t ms) const { return _open || (int32_t)(_next - ms) < 0 ? 0 : _next - ms; }   // until we listen again
};

// The GPS module sometimes starts badly: its antenna reads as shorted, or it hears nothing at all. Then it starts anew by
// itself, three times at most, and after that somebody is told. Indoors it hears nothing either: the message says that too.
class GpsWatch {
  uint32_t _from = 0, _good = 0; int _tries = 0; bool _on = false, _told = false, _short = false;
public:
  enum Do : uint8_t { KEEP, RESTART, TELL_SHORT, TELL_DEAF };
  static constexpr uint32_t SHORT_MS = 15000, DEAF_MS = 180000; static constexpr int TRIES = 3;
  // shorted: what the module says of its antenna; heard: satellites heard now
  Do step(uint32_t ms, bool on, bool shorted, int heard) {
    if (!on) { _on = false; return KEEP; }
    if (!_on) { _on = true; _tries = 0; _told = _short = false; _from = _good = ms; }
    if (heard) { _good = ms; _tries = 0; _told = false; }
    _short = shorted && !heard;
    if (_told || ms - _from < SHORT_MS || ms - _good < (_short ? SHORT_MS : DEAF_MS)) return KEEP;
    if (_tries < TRIES) { _tries++; _from = _good = ms; return RESTART; }
    _told = true;
    return _short ? TELL_SHORT : TELL_DEAF;
  }
  int tries() const { return _tries; }
  bool gaveUp() const { return _on && _told; }
};

// What helps the module to find itself sooner: about where it is and what time it is. CASIC protocol 4.2, message AID-INI
// (0x0B 0x01). age_s: how old the place may be. Returns the length; without a time and a place 0.
constexpr int GPS_AID_LEN = 66;
inline int gpsAid(uint8_t out[GPS_AID_LEN], bool have_place, double lat, double lon, uint32_t utc, uint32_t age_s) {
  if (!have_place && !utc) return 0;
  memset(out, 0, GPS_AID_LEN);
  out[0] = 0xBA; out[1] = 0xCE; out[2] = 56; out[4] = 0x0B; out[5] = 0x01;
  uint8_t* p = out + 6;
  double none = 0; float drift = 0, far = age_s < 3600 ? 5000 : age_s < 86400 ? 50000 : 300000, late = 60;   // metres; seconds: the clock may have been set by hand
  uint32_t t = utc - 315964800 + 18;                             // GPS time began on 6 January 1980 and does not have the 18 leap seconds
  double tow = t % 604800; uint16_t week = t / 604800;
  if (have_place) { memcpy(p, &lat, 8); memcpy(p + 8, &lon, 8); memcpy(p + 16, &none, 8); memcpy(p + 36, &far, 4); p[55] |= 0x01 | 0x20 | 0x40; }   // latitude and longitude, no height
  if (utc) { memcpy(p + 24, &tow, 8); memcpy(p + 40, &late, 4); memcpy(p + 52, &week, 2); p[55] |= 0x02; }
  memcpy(p + 32, &drift, 4);
  uint32_t sum = (0x01u << 24) + (0x0Bu << 16) + 56;
  for (int i = 0; i < 56; i += 4) { uint32_t w; memcpy(&w, p + i, 4); sum += w; }
  memcpy(p + 56, &sum, 4);
  return GPS_AID_LEN;
}

}  // namespace l2
