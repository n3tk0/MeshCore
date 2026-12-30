// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The picture of the map. It is drawn a tile at a time into a frame larger than the screen, while the frame before it
// is still shown (moved or stretched), so that moving and zooming answer at once.
#include "Canvas.h"
#include "Garmin.h"

namespace l2 {

Icon catIcon(uint8_t cat);
const char* catName(uint8_t cat);                   // in Bulgarian, for L(); of many, as in a list
const char* catOne(uint8_t cat);                    // of one place
uint16_t catColor(uint8_t cat, bool dark);

enum Detail : uint8_t { DT_CONTOUR = CATS, DT_LIFT, DT_POWER, DT_PEOPLE, DT_REPEATERS, DT_SAVED, DETAILS };   // after the kinds of places

class MapView {
public:
  struct Box { int16_t x0, y0, x1, y1; };
  static constexpr int SCREEN_LONG = 616, SCREEN_SHORT = 284;   // the screen in points (T-Display P4 AMOLED; the TFT is smaller)
  static constexpr int LONG = SCREEN_LONG + 128, SHORT = SCREEN_SHORT + 128, MIN_ZOOM = 7, MAX_ZOOM = 17;
  ~MapView();
  bool begin();                                     // takes the memory; false = there is not enough
  void end();                                       // gives it back
  bool ready() const { return _px[0]; }
  static int shift(int zoom) { return 18 - zoom; }  // world units in a pixel, as a power of two

  // off: a bit for each kind left out (Cat, Detail); part: how much of the spare edge may be used up before drawing anew, 1/part
  void look(Pt centre, int zoom, bool dark, bool tall, uint32_t off = 0, int part = 3);
  bool step(MapFile* f, GarminMap* g = nullptr);    // draws one more tile or piece; false = nothing left to do. g lies over f where it has something
  bool busy() const { return _work; }
  void again() { if (!_work && _have && _failed) { const Frame& f = _f[_front]; startBack(f.c, f.z, f.dark, f.tall, f.off); } }      // the same once more, for the tiles that could not be read
  void redraw() { _have = false; _work = false; }
  void show(Canvas& c, int x, int y, int w, int h, Pt centre, int zoom, uint16_t bg);   // what there is
  void names(Canvas& c, int w, int h, Pt centre, int zoom, const std::vector<Box>& avoid) const;   // over show(): the ones with room
  bool pick(Pt at, int zoom, Place& out) const;     // the place whose sign is under the finger
  bool blank(Pt at) const;                          // the map does not reach there
  int failed() const { return _failed; }            // tiles that could not be read

private:
  struct Label { uint8_t cat, prio; Pt at; int16_t ele; std::string name; };
  struct Name { int16_t x, y, w, sx, sy, r; const Font* f; uint16_t ink; std::string s; };   // where in the frame its text starts; the sign it belongs to, r 0 = none
  struct Hole { Pt a; int side; };
  struct Frame { std::vector<Hole> holes; Pt c; int z = 0; bool dark = false, tall = false; uint32_t off = 0; std::vector<Label> placed; std::vector<Name> names; std::vector<Box> signs; };
  uint16_t* _px[2] = {nullptr, nullptr};
  int _front = 0;
  Frame _f[2];
  bool _have = false, _work = false;                // the front one is whole; the back one is being drawn
  int _i = 0, _n = 0, _tx = 0, _ty = 0, _nx = 0, _dz = 14, _failed = 0;
  std::vector<uint8_t> _tile;
  std::vector<Label> _lab;
  Canvas _c;
  void startBack(Pt centre, int zoom, bool dark, bool tall, uint32_t off);
  void drawTile(int tx, int ty, const GarminMap* over);
  void addLabel(Label&& l);
  // the map made for Garmin: its pieces one after another, a few times over: areas by who lies over whom, thin lines, edges of roads, roads, marks, names
  enum Pass : uint8_t { P_TILES, P_READ, P_AREAS, P_THIN, P_EDGES, P_ROADS, P_MARKS, P_NAMES, P_DONE };
  static constexpr size_t KEEP = 900000;            // bytes of them kept between the passes
  uint8_t _pass = P_TILES; size_t _ri = 0, _held = 0; uint32_t _layers = 0;
  std::vector<GarminMap::Ref> _refs; std::vector<GarminMap::Sub> _subs;
  void drawSub(GarminMap& g, const GarminMap::Sub& s);
  uint32_t areas(GarminMap& g, const GarminMap::Sub& s, uint32_t layers);        // draws those of these layers, or for 0 tells which there are
  void labels();
  int bw() const { return _f[!_front].tall ? SHORT : LONG; }
  int bh() const { return _f[!_front].tall ? LONG : SHORT; }
};

// a line with soft edges; dash: pixels drawn and left out, 0 = whole
struct Pen { float w; uint16_t c; int on, off; };
void drawLine(Canvas& c, int cx0, int cy0, int cx1, int cy1, float x0, float y0, float x1, float y1, const Pen& p, float& phase);

}  // namespace l2
