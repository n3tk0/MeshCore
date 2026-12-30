// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The map on the microSD card: one file for the whole country, made by map/gen_file.py (the format is described there).
// Places are in world units: Web Mercator, 4096 units in a tile of zoom 14, about 0.44 m in Bulgaria.
#include <stdint.h>
#include <string>
#include <vector>

namespace l2 {

constexpr int32_t WORLD = 1 << 26;
struct Pt { int32_t x, y; Pt(int32_t a = 0, int32_t b = 0) : x(a), y(b) {} };
Pt toWorld(double lat, double lon);
void toLatLon(Pt p, double& lat, double& lon);
float unitMetres(int32_t y);                        // metres in a unit there
float metresBetween(Pt a, Pt b);
int bearing(Pt a, Pt b);                            // degrees from north, clockwise

class MapSource {
public:
  virtual ~MapSource() {}
  virtual bool read(uint32_t ofs, void* to, uint32_t n) = 0;
};

enum Cat : uint8_t { C_NONE, C_HUT, C_WATER, C_PEAK, C_VIEW, C_CAMP, C_CAVE, C_FALL, C_CHURCH, C_PARKING, C_STOP, C_FUEL, C_PHARMACY, C_HOSPITAL, C_SHOP, C_FOOD, C_HOTEL, C_POLICE, C_SIGHT, C_SADDLE, C_INFO, C_TOWER, CATS,
                     C_CITY = 40, C_TOWN, C_VILLAGE, C_HAMLET, C_QUARTER, C_LAKE, C_RIVER, C_STREET, C_ROAD, C_PERSON = 60, C_SAVED, C_POINT };
struct Place { uint8_t cat = 0, prio = 0; Pt at; int16_t ele = -32768; std::string name, near_to; float dist = 0; };

class MapFile {
public:
  enum Kind { MAP, POI, ROAD, MAIN, KINDS };
  struct Section { uint32_t z = 0, x = 0, y = 0, nx = 0, ny = 0, index = 0; };

  bool open(MapSource* s);                          // false = not a map
  void close() { _src = nullptr; }
  bool ok() const { return _src; }
  uint32_t date() const { return _date; }           // 20261216
  const Section* section(Kind k, int z) const;
  bool tile(const Section& s, int x, int y, std::vector<uint8_t>& out, bool roads_only = false);     // empty = nothing there; false = could not read. roads_only: of a road tile, without shapes and names
  bool inside(Pt p) const;
  bool bare(const Section& s, int x, int y);        // nothing in this tile, nor in those around it: the map does not reach here

  // names that have a word beginning so, the best first
  void find(const char* text, Pt from, std::vector<Place>& out, int max = 24);
  // the nearest of a kind, from the middle outwards, up to about 40 km
  void nearest(uint8_t cat, Pt from, std::vector<Place>& out, int max = 24);

private:
  MapSource* _src = nullptr;
  uint32_t _date = 0, _blocks = 0, _find = 0;
  std::vector<Section> _s; std::vector<uint8_t> _k;
  bool record(uint32_t ofs, Place& p);
};

// a crossing of the roads and what leaves it, as Router sees them
struct RoadNode { Pt p; uint32_t adj, other; int ele, n; };
struct RoadEdge { uint32_t to, len, geom; uint8_t cls, rough, flags, speed; int up, down, name; };

// keeps the names that somebody most likely means, the best first: big places and whole words, then the near ones
class Finder {
public:
  Finder(const std::string& what, Pt from, int max) : _q(what), _from(from), _most(max) {}
  void add(Place&& p, bool whole);
  void done(std::vector<Place>& out);
private:
  std::string _q; Pt _from; int _most; std::vector<std::pair<float, Place>> _r;
};

inline uint32_t rd16(const uint8_t* p) { return p[0] | p[1] << 8; }
inline uint32_t rd24(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16; }
inline uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
// numbers of 7 bits a byte; never reads past the end
struct Reader {
  const uint8_t *p, *e;
  uint32_t u() { return p < e && *p < 128 ? *p++ : more7(); }      // most numbers are one byte
  uint32_t more7() { uint32_t v = 0; for (int s = 0; p < e && s < 35; s += 7) { uint8_t b = *p++; v |= (uint32_t)(b & 127) << (s & 31); if (b < 128) break; } return v; }
  int32_t s() { uint32_t v = u(); return v & 1 ? -(int32_t)((v >> 1) + 1) : (int32_t)(v >> 1); }
  bool more() const { return p < e; }
};
std::string lower(const char* s);                   // Latin and Cyrillic letters

}  // namespace l2
