// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The spare copy of what cannot be made again: the key, the settings, the contacts, the channels and the passwords. It lives
// in the partition of the messages, is renewed soon after each change, and at a start puts back what is gone or damaged.
// A copy is the file itself and 12 bytes: "L2SP", its length and its CRC32. Written beside and renamed, so a cut leaves the old one.
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

namespace l2 {

enum SpareNews : uint8_t { SN_KEY = 1, SN_SETTINGS = 2, SN_CONTACTS = 4, SN_CHANNELS = 8, SN_REST = 16, SN_ASK = 128 };   // what was put back; SN_ASK: the key is lost, the person has to choose
enum SpareMark : uint8_t { SM_NEW, SM_USED, SM_ASK };       // kept elsewhere (NVS), where erasing the device erases it too

class Spare {
public:
  static constexpr int FILES = 9;
  Spare(const char* main, const char* copies, bool (*key)(const uint8_t* pub_prv)) : _main(main), _copies(copies), _key(key) {}
  uint8_t start(uint8_t& mark);              // before anybody reads the files; the news
  bool step(uint32_t ms);                    // a little work, some milliseconds; true = there is more now
  void finish(void (*alive)());              // everything that changed, at once: before it switches off
  void clear();                              // the copies go: other data came, or the owner erased the device
private:
  enum State : uint8_t { MISSING, BAD, EMPTY, GOOD };
  struct Sum { int f = -1; uint8_t kind = 0; bool copy = false; uint32_t size = 0, at = 0, crc = 0; uint8_t head[96], tail[12]; char first = 0, last = 0; };
  struct Sig { long size = -1; long when = 0; bool operator==(const Sig& o) const { return size == o.size && when == o.when; } };
  struct Watch { Sig done, now; uint32_t since = 0; bool waits = false; };
  std::string _main, _copies; bool (*_key)(const uint8_t*);
  Watch _w[FILES]; std::vector<uint8_t> _b;
  int _i = 0, _phase = 0, _out = -1; uint32_t _ms = 0, _hold = 0, _look = 0, _crc = 0, _size = 0; Sum _s; Sig _from;
  std::string main(int i) const; std::string copy(int i) const;
  bool open(Sum& s, const std::string& path, int i, bool copy);
  bool piece(Sum& s, bool& ok);              // reads on; false = it ended, ok tells how
  State close(Sum& s, bool ok);
  State check(const std::string& path, int i, bool copy, Sum& s);
  bool putBack(int i);
  Sig sig(int i) const;
  void drop();
  bool work();
};
uint32_t crc32(uint32_t c, const uint8_t* d, size_t n);

}  // namespace l2
