// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Finds a way over the roads and paths of the map: on foot, by bicycle, by car. The search runs in small steps, so that
// the rest of the device goes on. Long ways use only the bigger roads in their middle (the coarse network of the file).
#include "Garmin.h"

namespace l2 {

enum Mode : uint8_t { M_FOOT, M_BIKE, M_CAR, M_STRAIGHT };
enum Turn : uint8_t { T_NONE, T_SLIGHT_LEFT, T_LEFT, T_SHARP_LEFT, T_SLIGHT_RIGHT, T_RIGHT, T_SHARP_RIGHT, T_BACK, T_END };

struct WayPoint { Pt p; uint32_t m; };              // metres from the start
struct WayTurn { uint32_t m; Turn turn; std::string name; };
struct Way {
  std::vector<WayPoint> pts;
  std::vector<WayTurn> turns;                       // the last one is the end
  uint32_t metres = 0, seconds = 0; int up = 0, down = 0;
  float off_start = 0, off_end = 0;                 // metres without a road before and after
  void clear() { *this = Way(); }
};

class Router {
public:
  enum State : uint8_t { IDLE, WORKING, DONE, FAILED };
  enum Why : uint8_t { W_NONE, W_NO_ROAD_HERE, W_NO_ROAD_THERE, W_NO_WAY, W_MEMORY, W_CARD };

  void start(MapFile* f, Pt from, Pt to, Mode m);
  void start(GarminMap* g, Pt from, Pt to, Mode m); // the same over the network of a Garmin map
  bool garmin() const { return _g; }                // which of them the last search went over
  State step(int nodes);                            // looks at about so many crossings
  void cancel() { _state = IDLE; release(); }
  State state() const { return _state; }
  Why why() const { return _why; }
  int progress() const;                             // 0..100, a guess
  Way way;                                          // when DONE
  MapFile* heights = nullptr;                       // ours, for the climb of a way over a Garmin map
  size_t cache_bytes = 1400000;                     // for the tiles in use; the device sets what it can spare
  uint32_t looked() const { return _looked; }

private:
  static constexpr uint32_t SLOTS = 1 << 17, MOST = 112000, NONE = 0xFFFFFFFF, COARSE = 65000u << 16;
  static constexpr uint32_t MAX_READ = 16u << 20;    // bytes from the card for one way; the longest across the country needs 6
  struct Entry { uint32_t id, g, from; };           // g in tenths of a second, the top bit: finished
  struct Open { uint32_t f, slot; };
  struct Tile { uint32_t key = NONE, used = 0; bool full = false; std::vector<uint8_t> b; };
  struct End {                                      // the nearest place on a road
    uint32_t a = NONE, b = NONE; Pt at; float off = 0, along = 0; uint32_t len = 0;       // edge a -> b, metres from a
    uint32_t to_a = NONE, to_b = NONE;              // the cost of the pieces, in the direction of travel; NONE = not allowed
    std::vector<Pt> shape;                          // from a to b
  };
  MapFile* _f = nullptr;
  const MapFile::Section *_fine = nullptr, *_coarse = nullptr; MapFile::Section _sec[2];   // copies: the card may be changed meanwhile
  Pt _from, _to; Mode _mode = M_FOOT; State _state = IDLE; Why _why = W_NONE; int _phase = 0, _try = 0;
  int _far = 14; float _near = 0, _pull = 1, _scale = 1; bool _use_coarse = false;
  Entry* _tab = nullptr; uint32_t _count = 0, _looked = 0, _read = 0, _tick = 0;
  std::vector<Open> _heap;
  std::vector<Tile> _tiles;
  End _s, _e; uint32_t _best = NONE, _last = NONE, _h0 = 1, _hmin = 0; bool _same = false;

  GarminMap* _g = nullptr; std::vector<RoadEdge> _ge; std::vector<uint8_t> _none;       // the edges of the node read last
  void prepare(Pt from, Pt to, Mode m);
  void release();
  bool coarse(uint32_t id) const { return !_g && id >= COARSE; }
  bool _full = true;                                // shapes and names are needed too
  const std::vector<uint8_t>* load(uint32_t id);
  bool snap(Pt p, bool leaving, End& e);
  using Node = RoadNode; using Edge = RoadEdge;
  bool node(uint32_t id, Node& n, const std::vector<uint8_t>*& t);
  void edge(const std::vector<uint8_t>& t, uint32_t i, Edge& e) const;
  uint32_t cost(const Edge& e, bool real, int up, int down) const;       // tenths of a second; NONE = not allowed. real: the time, not what we like
  uint32_t rest(Pt p) const;
  void relax(uint32_t id, uint32_t g, uint32_t from, uint32_t left);
  Entry* slot(uint32_t id);
  bool begin();
  void expand(uint32_t s);
  bool build();
  void climb(MapFile& f);
  bool shape(const std::vector<uint8_t>& t, const Edge& e, Pt from, Pt to, std::vector<Pt>& out);   // the points from `from` to `to`, both included
  std::string name(const std::vector<uint8_t>& t, const Edge& e) const;
};

}  // namespace l2
