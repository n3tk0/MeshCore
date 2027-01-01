#pragma once

#include <stdint.h>

class RateLimiter {
  uint32_t _start_timestamp;
  uint32_t _secs;
  uint16_t _maximum, _count;

public:
  RateLimiter(uint16_t maximum, uint32_t secs): _maximum(maximum), _secs(secs), _start_timestamp(0), _count(0) { }

  bool allow(uint32_t now) {
    if (_maximum == 0) return false;
    // now < start: the clock was set back, start a new window (else it would deny until the old time)
    if (now >= _start_timestamp && now - _start_timestamp < _secs) {
      if (_count >= _maximum) return false;   // deny
      _count++;
    } else {   // time window now expired
      _start_timestamp = now;
      _count = 1;
    }
    return true;
  }
};