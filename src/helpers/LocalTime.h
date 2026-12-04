#pragma once

// Calendar and local time without Arduino or RTC dependencies: UTC epoch -> local time with a zone offset
// (hours, half-hour zones allowed: the tz.offset register of the companion and the repeater CLI) and the EU
// summer time rule. Used by the encoder UI (unit-tested natively) and by CommonCLI's clock replies.

#include <stdint.h>
#include <math.h>

namespace ui {

// ---- time

// days since 1970-01-01 of a civil date (Howard Hinnant's algorithm)
inline int32_t daysFromCivil(int32_t y, uint32_t m, uint32_t d) {
  y -= m <= 2;
  int32_t era = (y >= 0 ? y : y - 399) / 400;
  uint32_t yoe = (uint32_t)(y - era * 400);
  uint32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int32_t)doe - 719468;
}

inline void civilFromDays(int32_t z, int32_t& y, uint32_t& m, uint32_t& d) {
  z += 719468;
  int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  uint32_t doe = (uint32_t)(z - era * 146097);
  uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int32_t)yoe + era * 400;
  uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  uint32_t mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y += m <= 2;
}

// unix time of 01:00 UTC on the last Sunday of a month (EU summer time switches at that moment)
inline uint32_t lastSunday0100(int32_t year, uint32_t month) {
  int32_t next = month == 12 ? daysFromCivil(year + 1, 1, 1) : daysFromCivil(year, month + 1, 1);
  int32_t last = next - 1;
  int32_t weekday = (last + 4) % 7;   // 1970-01-01 was a Thursday; 0 = Sunday
  if (weekday < 0) weekday += 7;
  return (uint32_t)(last - weekday) * 86400UL + 3600UL;
}

// EU rule: summer time from the last Sunday of March to the last Sunday of October, 01:00 UTC
inline bool euSummerTime(uint32_t utc) {
  int32_t y; uint32_t m, d;
  civilFromDays((int32_t)(utc / 86400UL), y, m, d);
  if (m < 3 || m > 10) return false;
  if (m > 3 && m < 10) return true;
  uint32_t edge = lastSunday0100(y, m);
  return m == 3 ? utc >= edge : utc < edge;
}

// local time: UTC plus the zone offset (hours) plus an hour of EU summer time when enabled
// (tz_offset is a float since upstream #3610: half-hour zones such as +5.5 set from the app)
inline uint32_t localTime(uint32_t utc, float tz_hours, bool eu_dst) {
  // unsigned (wrapping) sum: stays right past 2038, where a signed one would overflow
  uint32_t t = utc + (uint32_t)(int32_t)lroundf(tz_hours * 3600.0f);
  if (eu_dst && euSummerTime(utc)) t += 3600;
  return t;
}

}  // namespace ui
