// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The microSD card: the map (any *.l2m in /maps), another one made for Garmin (*.img there too, chosen by hand) and the recorded ways (GPX in /tracks). FAT32 only.
// The card is on the SDMMC pins with one data line. The map is read by sectors: finding a place in a file of 250 MB
// through the file system would walk its chain of clusters every time.
#include <Arduino.h>
#include <sdmmc_cmd.h>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include "../core/Garmin.h"
#include "../core/Heights.h"
#include "../core/Web.h"

class P4Board;

class Card {
  static constexpr int SECTOR = 512, BUFFER = 16;                 // sectors read at once
  struct Piece { uint32_t file, disk, n; };                       // sectors in a row
  struct Laid : public l2::MapSource {                            // a file and where it lies on the card
    Card* card = nullptr; std::vector<Piece> pieces; uint32_t size = 0;
    bool read(uint32_t ofs, void* to, uint32_t n) override { return card->read(*this, ofs, to, n); }
    void drop() { pieces = {}; size = 0; }
  };
  // the names of the Garmin map: written through the file system, read by sectors as the maps are
  struct Names : public l2::ListFile {
    Card* card = nullptr; std::string path; FILE* f = nullptr; Laid laid;
    bool open(bool anew) override;
    bool get(uint32_t ofs, void* to, uint32_t n) override;
    bool put(uint32_t ofs, const void* from, uint32_t n) override;
    bool flush() override;
    void close() { if (f) fclose(f); f = nullptr; laid.drop(); }
  };
  P4Board* _board = nullptr;
  bool _in = false, _was = false;
  bool _bad = false; int _tries = 0;                              // the card answers, but holds no FAT32
  sdmmc_card_t* _sd = nullptr;
  bool _lent = false;
  volatile int _fmt = 0;                                          // 0 no, 1..1000 it runs, 1001 done, -1 failed
  uint32_t _fmt_sectors = 0, _fmt_done = 0;
  uint32_t _look_at = 0; int _failed = 0, _changed = 0;
  uint8_t* _buf = nullptr; const Laid* _buf_of = nullptr; uint32_t _buf_at = 0; int _buf_n = 0;      // what is in the buffer, by sectors of the file
  uint8_t _drive = 0; void* _fs = nullptr; mutable std::atomic<bool> _counts{false}; bool _writes = false;   // _writes: somebody else writes, the card is not broken
  uint32_t _long_at = (uint32_t)-60000; bool _ask = false; uint32_t _seen = 0;
  std::string _ours_name, _own;                                               // which *.l2m, "" = whatever there is
  std::string _dir;                                               // "maps/", or "" when there is no such folder
  std::string mapPath(const std::string& name) const;
  void tidy();                                                    // the maps into their folder
  void look();                                                    // for our map
  Laid _ours, _other, _hills; Names _names; l2::Heights _heights; std::vector<std::string> _hill_files;
  l2::MapFile _map; l2::GarminMap _garmin;
  FILE* _rd = nullptr; std::string _rd_name; uint32_t _rd_at = 0;   // the way being read
  bool _rec = false; std::string _track_path; FILE* _track = nullptr; long _track_end = 0; std::string _points; uint32_t _written = 0;

  std::mutex _hold_mx; int _held = 0;                             // another task has a file open: the card is not let go under it
  bool hold(bool on);
  bool dropFree();                                                // drop(), unless it is held

  bool present();
  bool sectors(uint32_t from, int n);                             // into the buffer
  bool format();
  friend struct FormatDisk;
  void power(bool on);
  void take();                                                    // mounts it and looks for the map
  void drop();
  bool lay(const char* name, Laid& to);                           // where the file lies on the card
  bool read(const Laid& l, uint32_t ofs, void* to, uint32_t n);
  void flush();

public:
  struct Hold {                                                   // ok = there is a card, and it stays until the end of this
    Card* c; bool ok;
    explicit Hold(Card* card) : c(card), ok(card->hold(true)) {}
    Hold(const Hold&) = delete;
    ~Hold() { if (ok) c->hold(false); }
  };
  void begin(P4Board* board);
  bool formatStart();                                             // makes it FAT32, in a task of its own: everything on it goes
  int formatting();                                               // thousandths; 1001 = done and mounted, -1 = it did not work
  void lookAgain() { if (!_in) _ask = true; }   // the screen came on, or one that needs the card opened
  void loop();                                                    // a card put in or taken out; the points not yet written
  bool in() const { return _in; }
  bool bad() const { return !_in && _bad && (_tries >= 2 || !_was); }
  uint32_t megabytes() const;
  l2::MapFile* map() { return _in && _map.ok() ? &_map : nullptr; }
  l2::GarminMap* garmin() { return _in && _garmin.ok() ? &_garmin : nullptr; }
  uint32_t seen() const { return _in ? _seen : 0; }               // goes up with every card
  bool lend(sdmmc_card_t& to);                                    // to the computer: until the restart it is not ours
  bool room(uint32_t bytes) const;                                // slow: it may count the free clusters
  bool accept(const char* part, const char* name, l2::WebKind kind);      // a file that came whole gets its name; the maps open anew
  bool list(const std::string& dir, std::vector<l2::WebFile>& out, bool& more);     // false = no such folder. From any task that holds the card
  float height(double lat, double lon);                            // of the ground, from the file that has this place; NO_HEIGHT = none has
  bool append(const char* dir, const char* name, const char* head, const std::string& lines);     // head: when the file is new
  void own(const char* name);
  void garminFiles(std::vector<std::string>& out);
  int garminOpen(const char* name);                               // GarminMap::Why, -1 = no such file; "" closes it

  bool trackStart(const char* name);
  bool trackPoint(double lat, double lon, float ele, uint32_t utc);     // false = the file is lost: the card is out or full
  void trackStop();
  void trackFiles(std::vector<std::string>& out);
  int trackRead(const char* name, uint32_t ofs, char* to, int max);
};
