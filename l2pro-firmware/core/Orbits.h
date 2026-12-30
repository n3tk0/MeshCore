// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Where the GPS satellites are, from the internet: with it the module does not have to read the same from the satellites,
// which takes it half a minute at best and never ends when they are heard badly. The source is the hourly broadcast file of
// NOAA (public domain, RINEX 2); each satellite becomes a CASIC message, MSG-GPSEPH (0x08 0x07), for the L76K.
#include <stddef.h>
#include <stdint.h>

namespace l2 {

struct Orbits {
  static constexpr int MAX = 32, LEN = 82;
  static constexpr uint32_t GOOD_S = 14400;             // before and after its hour; then it leads astray
  struct One { uint32_t toe = 0; uint8_t body[72] = {}; };   // toe: the hour it is meant for, UTC; 0 = none
  One sat[MAX];                                         // by number, from 1
  uint32_t got = 0;                                     // when it came, UTC

  int add(const char* text, size_t n, uint32_t utc);    // takes of each satellite what is nearest to utc; how many lines were good
  int count(uint32_t utc) const;                        // satellites that can be used now
  int next(int& i, uint32_t utc, uint8_t out[LEN]) const;   // the message of the next one from i on, i goes after it; 0 = no more
};
void orbitsPath(uint32_t utc, char out[48]);            // of the day's file, "rinex/2026/360/brdc3600.26n.gz"
int gzStart(const uint8_t* p, size_t n);                // where the packed data begins, 0 = not such a file
uint32_t httpDate(const char* s);                       // "Sat, 26 Dec 2026 14:18:35 GMT"; 0 = not a date
uint32_t utcOf(int year, int month, int day, int h, int m, int s);

struct SatNews {                                        // for the screen
  int st = 0;                                           // 0 nothing, 1 it brings them, -1 it failed
  const char* note = "";                                // why
  int count = 0; uint32_t age_s = 0;                    // usable satellites and how old they are
};

}  // namespace l2
