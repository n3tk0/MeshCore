#pragma once

#include <stdint.h>
#include <string.h>

// How much of the air the room's post pushes may take, over any rolling hour (docs/room_server_web.md).
// Only the pushes count: ACKs and answers to a member's own requests are not held back. It counts
// this node's transmissions, not what repeaters send on. No Arduino dependency.

#ifndef ROOM_PUSH_AIRTIME_PCT
  #define ROOM_PUSH_AIRTIME_PCT   5
#endif

#define ROOM_HOUR_MS   3600000UL

class RoomAirtime {
  // one sum per minute. One more than 60, so a whole hour is always covered (up to 61 minutes)
  static const int SLOTS = 61;
  uint32_t _ms[SLOTS] = {};
  uint32_t _minute = 0;

  void advance(uint32_t minute) {
    if (minute - _minute >= SLOTS) {
      memset(_ms, 0, sizeof(_ms));
      _minute = minute;
    }
    while (_minute != minute) _ms[++_minute % SLOTS] = 0;
  }

public:
  static constexpr uint32_t LIMIT_MS = ROOM_HOUR_MS / 100 * ROOM_PUSH_AIRTIME_PCT;

  // `minute`: minutes of uptime, never going back
  uint32_t used(uint32_t minute) {
    advance(minute);
    uint32_t sum = 0;
    for (int i = 0; i < SLOTS; i++) sum += _ms[i];
    return sum;
  }
  bool fits(uint32_t minute, uint32_t ms) { return used(minute) + ms <= LIMIT_MS; }
  void add(uint32_t minute, uint32_t ms) {
    advance(minute);
    _ms[minute % SLOTS] += ms;
  }
  // of an hour, in percent
  float percent(uint32_t minute) { return used(minute) * 100.0f / ROOM_HOUR_MS; }
};
