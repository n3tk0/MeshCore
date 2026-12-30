// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The battery over the last week: one reading every five minutes, kept in flash next to the messages.
#include "MsgStore.h"

namespace l2 {

struct BatPoint { uint32_t ts; uint16_t mv; uint8_t pct; };

class BatLog {
  LogFs& _fs;
  std::vector<BatPoint> _p;      // oldest first
  int _file = 0;                 // records in the file
  bool put(const char* name, const BatPoint& p);
public:
  static constexpr uint32_t STEP_S = 300, GAP_S = 1800;   // a longer pause = switched off: a gap in the graph
  static constexpr int KEEP = 7 * 288;
  explicit BatLog(LogFs& fs) : _fs(fs) {}
  void begin();
  bool due(uint32_t now) const { return now && (_p.empty() || now >= _p.back().ts + STEP_S || now + 3600 < _p.back().ts); }
  void add(uint32_t now, int mv, int pct);
  const std::vector<BatPoint>& points() const { return _p; }
  // percent an hour over the last hours in which it went one way (0 = steady or not known yet); > 0 it charges
  float trend(uint32_t now) const;
};

}  // namespace l2
