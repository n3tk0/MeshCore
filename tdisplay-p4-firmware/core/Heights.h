// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// How high the ground is: a grid in a file *.l2h beside the map, made by map/gen_heights.py.
//   "L2H1", int32 top (latitude x 1e6), int32 left (longitude x 1e6), u32 step (1e-6 degrees), u32 cols, u32 rows (in blocks), 8 bytes free = 32 bytes
//   cols x rows x u32: where the block begins, 0 = no data there
//   a block: int16 lowest, u8 bits, u8 free, then 33 x 33 values of that many bits, in steps of 2 m; neighbours share their edges
#include "MapFile.h"

namespace l2 {

constexpr int NO_HEIGHT = -32768;

class Heights {
public:
  static constexpr int N = 32;
  bool open(MapSource* s);
  void close() { _src = nullptr; }
  bool ok() const { return _src; }
  bool covers(double lat, double lon) const;
  float at(double lat, double lon);                 // metres; NO_HEIGHT = not known
private:
  struct Block { int32_t id = -1; uint32_t used = 0; std::vector<int16_t> v; };
  MapSource* _src = nullptr; int32_t _top = 0, _left = 0; uint32_t _step = 1, _cols = 0, _rows = 0, _clock = 0;
  Block _b[4];
  const Block* block(int32_t id);
};

// what stands between two antennas
struct Profile {
  static constexpr int N = 160;
  float metres = 0, h[N + 1] = {0};                 // the ground, already bent by the curve of the Earth
  float line0 = 0, line1 = 0;                       // the antennas, above the sea
  float worst = 0, worst_at = 0, over = 0;          // the least free part of the first Fresnel zone (1 = just free, below 0 = the ground is above the line), where, and by how many metres the line passes
  float loss = 0;                                   // dB more than in free space, by the one worst edge
};
enum Sight : uint8_t { SG_FREE, SG_EDGE, SG_BLOCKED };
bool profile(float (*height)(void*, double, double), void* of, double lat0, double lon0, float ant0, double lat1, double lon1, float ant1, float mhz, Profile& p);   // false = no heights for a part of it
Sight sight(const Profile& p);
float zone(const Profile& p, int i, float mhz);     // the radius of the first Fresnel zone there, metres

}  // namespace l2
