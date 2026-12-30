// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A map made for Garmin receivers (gmapsupp.img and the like), read as it is from the microSD card.
// The file is a small file system of map sheets. A sheet has levels of detail; a level is cut into pieces ("subs") with
// their points, lines and areas in units of 360/2^24 degrees; names are apart, and so is the network for finding a way.
// What a number of a kind looks like comes from the words of the map's own legend (TYP), else from the usual numbers.
// Not read: locked (bought) maps and the newer packed kind ("NT").
#include "MapFile.h"

namespace l2 {

enum LineType : uint8_t { L_CONTOUR = 20, L_CONTOUR100, L_STREAM, L_RIVER, L_CLIFF, L_POWER, L_LIFT, L_RAIL, L_BORDER, L_PATH = 30, L_TRACK, L_FOOTWAY, L_SERVICE, L_STREET, L_TERTIARY, L_SECONDARY, L_PRIMARY, L_MOTORWAY, L_STEPS,
                          L_NONE = 0, L_MARK = 60, L_PLAIN };     // the last two have a colour of their own: the marks of a trail, and lines we do not know
enum AreaType : uint8_t { A_GROUND, A_FOREST, A_SCRUB, A_ROCK, A_WETLAND, A_URBAN, A_ORCHARD, A_PARK, A_WATER, A_INDUSTRY, A_HEIGHT = 20, A_PLAIN = 60, A_LAND };   // A_HEIGHT + 0..10: how high the land is

struct GarminType { uint32_t type = 0; uint8_t what = 0, arg = 0; uint32_t color = 0; bool told = true; };   // points: what = Cat, arg = prio; areas: arg = who is over whom; told: the legend has words for it

// where the map's list of names is kept: a file beside it on the card, made once
class ListFile {
public:
  virtual ~ListFile() {}
  virtual bool open(bool anew) = 0;                 // false = there is none, or the card cannot be written
  virtual bool get(uint32_t ofs, void* to, uint32_t n) = 0;
  virtual bool put(uint32_t ofs, const void* from, uint32_t n) = 0;
  virtual bool flush() = 0;
};

std::string greekToLatin(const std::string& s);     // Όλυμπος is Olympos; what is not Greek stays
class GarminMap {
public:
  enum Kind : uint8_t { POINT, LINE, AREA };
  enum Why : uint8_t { OK, NOT_A_MAP, LOCKED, PACKED, UNREADABLE };
  struct Ref { uint16_t sheet, sub; };
  struct Part { uint32_t a, b; Part(uint32_t a = 0, uint32_t b = 0) : a(a), b(b) {} };
  struct Sub { uint16_t sheet = 0; int lon = 0, lat = 0, shift = 0; Part part[7]; std::vector<uint8_t> b; };       // points, indexed points, lines, areas; the same with long numbers: areas, lines, points
  struct Shape { uint32_t type = 0, label = 0; int lon = 0, lat = 0; const uint8_t* bits = nullptr; int bytes = 0; uint8_t base = 0; bool nodes = false, ext = false, two = false; };

  ~GarminMap() { close(); }
  Why open(MapSource* s, uint32_t size);
  void close();
  bool ok() const { return _src; }
  const std::string& name() const { return _name; }
  uint32_t stamp() const { return _stamp; }         // changes with the file
  bool inside(Pt p) const;
  bool covers(Pt a, Pt b) const;                    // the whole box
  bool touches(Pt a, Pt b) const;
  template <class F> void sheets(F f) const { for (auto& s : _sheets) f(s.a, s.b); }
  int failed() const { return _failed; }

  // the picture
  void subs(Pt a, Pt b, int zoom, std::vector<Ref>& out);
  bool load(Ref r, Sub& s);
  // goes over the shapes of a kind: f(const Shape&) returns false to stop
  template <class F> void each(const Sub& s, Kind k, F f) const {
    static const uint8_t P[3][2] = {{0, 6}, {2, 5}, {3, 4}};
    for (int i = 0; i < 2; i++) {
      const Part& p = s.part[P[k][i]]; uint32_t o = p.a; Shape q;
      while (o < p.b && next(s, k, i, o, p.b, q)) if (!f(q)) return;
      if (k == POINT && !i) { const Part& w = s.part[1]; o = w.a; while (o < w.b && next(s, k, 0, o, w.b, q)) if (!f(q)) return; }
    }
  }
  // the points of a line or an area: f(lon, lat, there is a crossing)
  template <class F> static void walk(const Sub& s, const Shape& q, F f) {
    f(q.lon, q.lat, q.nodes);                       // whether the first is a crossing is not told
    Bits r{q.bits, q.bits + q.bytes, 0};
    int xs = 0, ys = 0;
    if (r.get(1)) xs = r.get(1) ? -1 : 1;
    if (r.get(1)) ys = r.get(1) ? -1 : 1;
    if (q.ext) r.get(1);
    if (q.nodes) r.get(1);
    auto width = [](int b) { return b <= 9 ? 2 + b : 2 * b - 7; };
    int xb = width(q.base & 15), yb = width(q.base >> 4), lon = q.lon, lat = q.lat;
    int need = xb + !xs + yb + !ys + q.nodes;
    auto num = [&](int bits, int sign) -> int {
      if (sign) return sign * (int)r.get(bits);
      const uint32_t top = 1u << bits; int far = 0;
      for (int i = 0; i < 64; i++) {
        uint32_t v = r.get(bits + 1);
        if (v == top) { far += top - 1; continue; }
        return v < top ? (int)v + far : (int)v - (int)(top << 1) - far;
      }
      return 0;
    };
    while (r.left() >= need) {
      int dx = num(xb, xs), dy = num(yb, ys); bool node = q.nodes && r.get(1);
      if (!dx && !dy && !node) { if (r.left() < 8) break; continue; }        // only the end of the last byte
      lon = (int)((uint32_t)lon + ((uint32_t)dx << s.shift)); lat = (int)((uint32_t)lat + ((uint32_t)dy << s.shift));
      f(lon, lat, node);
    }
  }
  static Pt world(int lon, int lat);                // of 24-bit numbers
  const GarminType& line(uint32_t type) const { return look(_lines, type); }
  const GarminType& area(uint32_t type) const { return look(_areas, type); }
  GarminType point(uint32_t type) const;
  int layers() const { return _layers; }            // of the areas
  std::string label(uint16_t sheet, const Shape& q, Kind k);
  void place(uint16_t sheet, const Shape& q, Place& p);
  static int height(std::string& name);             // "Мальовица (2729)": taken out of the name; -32768 = none

  // names, from the list
  void list(ListFile* f) { _list = f; _have = false; _build = false; }
  bool listed() const { return _have; }
  int listing() const;                              // thousandths while the list is made, -1 = it is not
  bool listStep(int subs);                          // makes some more of it; false = nothing to do
  void find(const char* text, Pt from, std::vector<Place>& out, int max = 24);
  void nearest(uint8_t cat, Pt from, std::vector<Place>& out, int max = 24);

  // the roads, for Router
  bool routable() const { return _roads; }
  bool wayBegin(size_t bytes);                      // takes the memory for a search: so much for what it reads
  void wayEnd();
  bool node(uint32_t id, RoadNode& n, std::vector<RoadEdge>& e);
  bool shape(const RoadEdge& e, Pt from, Pt to, std::vector<Pt>& out);
  std::string road(uint32_t geom);
  struct Snap { uint32_t a = 0xFFFFFFFF, b = 0xFFFFFFFF; Pt at; float off = 0, along = 0, len = 0; std::vector<Pt> shape; RoadEdge fwd, bwd; bool can_fwd = false, can_bwd = false; };
  bool snap(Pt p, int mode, Snap& s);               // the nearest road one may use so
  uint32_t looked() const { return _read; }         // bytes from the card

private:
  struct Bits {
    const uint8_t *p, *e; int at;
    int left() const { return (int)(e - p) * 8 - at; }
    uint32_t get(int n) { uint32_t v = 0; for (int i = 0; i < n;) { int k = at >> 3, o = at & 7, m = std::min(8 - o, n - i); if (p + k >= e) { at += n - i; break; } v |= (uint32_t)(p[k] >> o & ((1 << m) - 1)) << i; i += m; at += m; } return v; }
  };
  struct Level { uint8_t bits; bool empty; uint16_t first, count; };
  struct Sheet {
    uint32_t id = 0, tre = 0, rgn = 0, lbl = 0, net = 0, nod = 0;                         // where they are in the file, 0 = none
    int n = 0, e = 0, s = 0, w = 0; Pt a, b;        // its box, also in world units
    uint32_t subs = 0, subs_n = 0, ext = 0; uint16_t ext_rec = 0, ext_n = 0, total = 0;
    Part r[4];                                      // of RGN: the shapes; the long areas, lines, points
    uint32_t names = 0, names_n = 0, poi = 0, poi_n = 0; uint8_t names_m = 0, poi_m = 0, code = 0, city_w = 1, zip_w = 1;
    uint32_t net1 = 0, net1_n = 0, net3 = 0, net3_n = 0; uint8_t net_m = 0, net3_r = 3;
    uint32_t nod1 = 0, nod1_n = 0, nod2 = 0, nod2_n = 0, nod3 = 0, nod3_n = 0; uint8_t align = 6, nod_m = 0, tab_a = 5, nod3_r = 9; float unit = 2.4f;
    std::vector<Level> levels;                      // from the finest
  };
  struct Cut { uint32_t ofs, x[3]; int lon, lat; uint16_t w, h; uint8_t kinds; };
  struct Cuts { int sheet = -1; uint32_t used = 0; std::vector<Cut> v; };
  struct Block { uint32_t at = 0xFFFFFFFF, used = 0; };
  static constexpr uint32_t BLOCK = 4096, BLOCKS = 96;

  MapSource* _src = nullptr; uint32_t _size = 0, _stamp = 0, _tick = 0, _read = 0; int _failed = 0, _layers = 1;
  std::string _name; int _cp = 1252; bool _greek = false;    // most of it is in Greece
  std::vector<Sheet> _sheets; bool _roads = false;
  std::vector<GarminType> _lines, _areas, _points;
  Cuts _cuts[8];
  uint8_t* _mem = nullptr; std::vector<Block> _blk; uint32_t _last = 0;
  bool blocks(uint32_t n);

  static const GarminType& look(const std::vector<GarminType>& v, uint32_t type);
  bool rd(uint32_t at, void* to, uint32_t n);       // through the blocks kept in memory
  bool sheet(Sheet& s, bool& locked);
  bool typ(uint32_t at, uint32_t n);
  void usual();                                     // fills in the kinds the legend does not tell
  const std::vector<Cut>* cuts(int sheet);
  bool loadPart(Ref r, Sub& s, bool points_only);
  static bool next(const Sub& s, Kind k, bool ext, uint32_t& o, uint32_t end, Shape& q);
  std::string text(const Sheet& s, uint32_t ofs);

  // the list of names: records in blocks chained by the first letter of a word, and by kind
  static constexpr int LETTERS = 72, CHAINS = LETTERS + 32; static constexpr uint32_t LIST_HEAD = 1024;
  ListFile* _list = nullptr; bool _have = false, _build = false, _tried = false;
  uint32_t _chain[CHAINS] = {}; uint8_t* _open = nullptr; uint32_t _end = 0; int _at_sheet = 0, _at_sub = 0; std::vector<uint32_t> _seen;
  static int letter(const char* s);
  bool listOpen();
  void listDrop();
  bool listPut(const Place& p);
  bool listAdd(int chain, const uint8_t* rec, int n);
  template <class F> bool listEach(int chain, F f);

  // the roads
  // a crossing is named by its sheet (its place in _used, the ones met in this search) and where it is in NOD 1; a road likewise in NET 1
  struct Tables { uint16_t sheet = 0xFFFF; uint32_t at = 0; int lon = 0, lat = 0, a = 0, b = 0; std::vector<uint8_t> t; };
  std::vector<uint16_t> _used; Tables _tab;
  uint32_t _road = 0xFFFFFFFF; std::vector<Pt> _road_pts;
  uint32_t pack(uint16_t sheet, uint32_t ofs);      // 0xFFFFFFFF = too many
  bool tables(uint16_t sheet, uint32_t at);
  bool roadPoints(uint32_t geom);                   // into _road_pts
  uint32_t firstNode(uint32_t geom);
};

}  // namespace l2
