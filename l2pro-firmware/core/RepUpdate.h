// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// A repeater gets new firmware over LoRa, from this device: the administrator's half of MeshCore's helpers/LoraOta.h.
// BEGIN goes on the mesh channel, then both change to a side channel, the delta goes in windows with a STATUS after each,
// END, and after its restart the repeater says what it runs. Nothing here waits: step() does what is due and returns.
// Portable: the radio comes from outside, so that the simulator runs it against the repeater's own code with a bad link.
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace l2 {

struct UpChannel { uint32_t khz = 0, bw = 0; uint8_t sf = 0, cr = 0; };   // sf 0 = GFSK and bw is bit/s
constexpr int UP_CHANNELS = 7;                          // the fastest first; 0 and 1 are GFSK
UpChannel upChannel(int i, uint32_t main_khz);          // in Europe in the 869.4 to 869.65 MHz band, elsewhere on the mesh frequency
bool upFast(int i);                                     // needs a repeater whose radio can (UpInfo::fsk)
uint32_t upAirUs(const UpChannel& c, int data);         // microseconds on air for a request with so much data
float upSensitivity(const UpChannel& c);                // dBm
int upPick(uint32_t main_khz, float dbm, bool fast);    // the fastest one with 10 dB to spare, else the farthest one
int upSlower(int i, uint32_t main_khz, bool fast);      // the next LoRa one that reaches farther, -1 = none
uint32_t upSeconds(const UpChannel& c, uint32_t patch, bool sack, int chunk = 160); // without waits for time on air

// what a repeater says about itself
struct UpInfo {
  uint8_t platform = 0, state = 0, flags = 0;
  uint32_t size = 0, max_new = 0, max_place = 0;
  uint8_t sha[32] = {0};
  char ident[61] = {0};                                 // "<version> <date> <commit>|<env>"
  bool enabled() const { return flags & 1; }
  bool fsk() const { return flags & 4; }
  bool rescue() const { return flags & 8; }
  bool sack() const { return flags & 0x40; }            // keeps pieces that come out of order and says which
  const char* env() const { const char* p = strchr(ident, '|'); return p ? p + 1 : ""; }
};
bool upReadInfo(const uint8_t* reply, int len, UpInfo& i);   // reply: [op][status][data]

// a prepared update as a file: this header, then the delta. The app writes the same (L2Package.kt).
#pragma pack(push, 1)
struct UpPackage {
  char magic[4];                                        // "L2UP"
  uint8_t version, platform;
  uint8_t key[6];                                       // the repeater it was made for; zeros = any with this firmware
  uint32_t old_size, new_size, patch_size;
  uint8_t old_sha[32], new_sha[32], patch_sha[32];
  char env[48], name[33], from[20], to[20];
  uint8_t spare[3];
  uint32_t made;                                        // UTC
  uint8_t spare2[8];
};
#pragma pack(pop)
static_assert(sizeof(UpPackage) == 256, "the file header");
constexpr uint32_t UP_MAX_PATCH = 1200000;
bool upPackageOk(const UpPackage& p);                   // the header makes sense and its texts end

class UpLink {
public:
  virtual ~UpLink() {}
  virtual uint32_t ask(const uint8_t* req, int len) = 0;     // a request straight to the repeater; its tag, 0 = could not go now
  virtual bool side(const UpChannel* c) = 0;                 // the whole mesh code changes channel; null = back to the mesh
  virtual uint32_t airWait(uint32_t air_ms) = 0;             // ms until so much more may be sent in this hour
  virtual void airUsed(uint32_t air_ms) = 0;
  virtual uint32_t airHour() { return 300000; }              // the most in one hour: a window must fit in it
};

enum UpError : uint8_t { UE_NONE, UE_NO_ANSWER, UE_NO_SIDE, UE_LOST, UE_NO_PROGRESS, UE_REFUSED, UE_AFTER, UE_OLD_RUNS, UE_STOPPED, UE_RADIO, UE_END_LOST };
const char* upErrorText(UpError e, uint8_t status);     // Bulgarian; status: the repeater's code with UE_REFUSED

class RepUpdate {
public:
  enum Phase : uint8_t { IDLE, BEGIN, SWITCH, SEND, WAIT_AIR, PAUSED, SLOWER, FINISH, RESTART, STOPPING, DONE, FAILED };
  static constexpr int CHUNK = 160, WINDOW = 8;         // the biggest piece LoRa carries; the first window, it grows and shrinks with the losses
  static constexpr int WINDOW_MIN = 4, WINDOW_STEP = 8, WINDOW_MAX = 16, WINDOW_SACK = 31;
  static constexpr uint32_t KEEP_MS = 30 * 60000;       // the repeater keeps a paused update so long from the last request

  // patch stays where it is until the end. channel: 0..UP_CHANNELS-1; automatic: a slower one follows when that is lost
  void start(uint32_t ms, const UpPackage& p, const uint8_t* patch, bool in_place, uint32_t main_khz, int channel, bool automatic, bool fast, bool sack);
  void step(uint32_t ms, UpLink& l);
  void reply(uint32_t tag, const uint8_t* d, int len);  // [op][status][data]; padding at the end does no harm
  void pause(uint32_t ms);
  void resume(uint32_t ms);                             // after pause(), or after an error with resumable()
  void stop(uint32_t ms);                               // the repeater drops it too
  void setChannel(int i, bool automatic);               // while it is paused
  bool canPause() const { return _ph == BEGIN || _ph == SWITCH || _ph == SEND || _ph == WAIT_AIR || _ph == SLOWER; }
  bool canStop() const { return canPause() || _ph == PAUSED || (_ph == FAILED && _resumable); }
  bool runs() const { return _ph != IDLE && _ph != DONE && _ph != FAILED; }
  bool onSide() const { return _side; }

  Phase phase() const { return _ph; }
  UpError error() const { return _err; }
  uint8_t status() const { return _status; }            // the repeater's code, with UE_REFUSED
  bool resumable() const { return _resumable; }
  uint32_t sent() const;                                // bytes of the delta that are there
  uint32_t total() const { return _p.patch_size; }
  uint32_t secondsLeft(uint32_t ms) const;              // of the whole update, as things are now
  uint32_t waitLeft(uint32_t ms) const { return _wait_until && (int32_t)(_wait_until - ms) > 0 ? (_wait_until - ms) / 1000 : 0; }   // for time on air
  int channel() const { return _ch; }
  bool automatic() const { return _auto; }
  const UpInfo& after() const { return _after; }        // with DONE
  const UpPackage& package() const { return _p; }

private:
  enum Step : uint8_t { T_NONE, T_BEGIN, T_DROP, T_SETTLE, T_FIRST, T_DATA, T_STATUS, T_AIR, T_PAUSE, T_HOLD, T_KEEP, T_LOST, T_LOST_REST, T_LAST_ASK, T_END, T_END_STATUS,
                        T_BOOT, T_INFO, T_ABORT, T_ABORT_SIDE };
  UpPackage _p{};
  const uint8_t* _patch = nullptr;
  bool _place = false, _fast = false, _auto = true, _side = false, _tried_side = false, _resumable = false, _ready = false, _want_pause = false, _want_stop = false, _begun = false, _sack = false, _big = false, _sure = false;   // _sure: the piece size is the repeater's own
  uint32_t _main = 0, _kept = 0;                        // _kept bit i: it has piece _next + 1 + i already
  int _chunk = CHUNK, _win = WINDOW;
  uint8_t _probes = 0;                                  // single pieces sent to learn the size
  uint8_t _pend[WINDOW_SACK];                           // the pieces of this window, counted from _next
  int _ch = 0;
  Phase _ph = IDLE;
  Step _st = T_NONE;
  UpError _err = UE_NONE;
  uint8_t _status = 0, _left = 0, _n = 0, _i = 0, _ends = 0;
  uint32_t _at = 0, _timeout = 0, _wait_until = 0, _keep_at = 0, _window_at = 0, _stalled = 0, _next = 0, _chunks = 0, _lost_until = 0, _lost_at = 0;
  uint32_t _tags[6] = {0}; uint8_t _tag_n = 0;
  uint8_t _rq[96]; int _rq_len = 0; bool _asked = false, _got = false;
  uint8_t _re[128]; int _re_len = 0;
  UpInfo _after{};

  void rq(uint32_t ms, Step st, uint8_t op, uint32_t timeout, int tries);
  int answer(uint32_t ms, UpLink& l);                   // 0 it waits, 1 it is in _re, -1 none came
  bool goSide(UpLink& l);
  void goMesh(UpLink& l);
  void begin(uint32_t ms);
  void fail(UpLink& l, UpError e, bool resumable, uint8_t status = 0);
  void lost(uint32_t ms, UpLink& l, UpError e);
  void window(uint32_t ms, UpLink& l);
  void pieces(int chunk);
  bool settled(uint32_t next);                          // from an answer to STATUS; false = pieces that LoRa does not carry
  void drop(uint32_t ms);
  int chunkLen(uint32_t seq) const { uint32_t o = seq * _chunk; return _p.patch_size - o < (uint32_t)_chunk ? _p.patch_size - o : _chunk; }
  uint32_t statusMs() const;
  bool readStatus(uint8_t& state, uint32_t& next) const;
};

}  // namespace l2
