// SPDX-License-Identifier: GPL-3.0-only
#include "RepUpdate.h"
#include <math.h>

namespace l2 {

enum : uint8_t { OP_INFO = 1, OP_BEGIN, OP_DATA, OP_STATUS, OP_END, OP_ABORT, OP_PAUSE };
enum : uint8_t { R_IDLE = 0, R_RECEIVING, R_READY, R_FAILED, R_PAUSED };
enum : uint8_t { RE_BAD_ARG = 9, RE_LOW_BATTERY = 14 };
static constexpr uint32_t MESH_MS = 20000;              // an answer on the mesh channel
static constexpr uint32_t SETTLE_MS = 3500;             // the repeater changes channel 2.5 s after its answer to BEGIN
static constexpr uint16_t SESSION_S = 90;               // the repeater pauses by itself after so much silence
static constexpr uint32_t LOST_MS = 150000;             // and says so on the mesh channel by then
static constexpr uint32_t LONG_WAIT_MS = 45000;         // a longer wait for time on air is spent on the mesh channel
static constexpr uint32_t KEEP_EVERY_MS = 15 * 60000;
static constexpr uint32_t STALL_MS = 10 * 60000;
static constexpr uint32_t BOOT_MS = 30000;
static constexpr float MARGIN_DB = 10;
static constexpr float MARGIN_FSK_DB = 6;   // GFSK: a lost GFSK falls back to LoRa within about a minute (as the app)

// ---------------------------------------------------------------- the channels

UpChannel upChannel(int i, uint32_t main_khz) {
  static const struct { uint32_t bw; uint8_t sf; bool wide; } C[UP_CHANNELS] = {
    {100000, 0, true}, {50000, 0, true}, {250000, 5, true}, {250000, 6, true}, {250000, 7, true}, {125000, 7, false}, {125000, 9, false}};
  if (i < 0 || i >= UP_CHANNELS) i = UP_CHANNELS - 1;
  bool eu = main_khz >= 863000 && main_khz <= 870000;   // 869.40 to 869.65 MHz: 10 % of the time, and 250 kHz fits only in its middle
  UpChannel c;
  c.khz = !eu ? main_khz : C[i].wide ? 869525 : 869470; c.bw = C[i].bw; c.sf = C[i].sf; c.cr = C[i].sf ? 5 : 0;
  return c;
}
bool upFast(int i) { return i < 4; }

uint32_t upAirUs(const UpChannel& c, int data) {
  int bytes = 2 + 4 + (4 + data + 15) / 16 * 16;        // header, path length, hashes, MAC, time, AES blocks
  if (!c.bw) return 0;
  if (!c.sf) return (uint32_t)((32 + 32 + 8 + 8ULL * bytes + 16) * 1000000 / c.bw);
  float sym = (float)(1 << c.sf) * 1e6f / c.bw;
  int de = sym > 16000 ? 1 : 0;
  bool low = c.sf <= 6;
  int n = (int)ceilf((8.f * bytes - 4 * c.sf + (low ? 20 : 28) + 16) / (4.f * (c.sf - 2 * de))) * c.cr;
  return (uint32_t)(((c.sf <= 8 ? 32 : 16) + (low ? 6.25f : 4.25f) + 8 + (n > 0 ? n : 0)) * sym);
}
float upSensitivity(const UpChannel& c) {
  if (c.sf) return -174 + 10 * log10f((float)c.bw) + 6 - 2.5f * (c.sf - 4);
  static const float BW[] = {4.8f, 5.8f, 7.3f, 9.7f, 11.7f, 14.6f, 19.5f, 23.4f, 29.3f, 39, 46.9f, 58.6f, 78.2f, 93.8f, 117.3f, 156.2f, 187.2f, 234.3f, 312, 373.6f, 467};
  float need = c.bw / 1000.f * 1.7f + 20, bw = 467;     // as the receiver of helpers/radiolib/SX126xFsk.h sets it
  for (float b : BW) if (b >= need) { bw = b; break; }
  return -174 + 10 * log10f(bw * 1000) + 6 + 10;
}
int upPick(uint32_t main_khz, float dbm, bool fast) {
  for (int i = 0; i < UP_CHANNELS; i++)
    if (fast || !upFast(i)) {
      UpChannel c = upChannel(i, main_khz);
      if (dbm - upSensitivity(c) >= (c.sf ? MARGIN_DB : MARGIN_FSK_DB)) return i;
    }
  return UP_CHANNELS - 1;
}
int upSlower(int i, uint32_t main_khz, bool fast) {
  float now = upSensitivity(upChannel(i, main_khz));
  for (int k = 2; k < UP_CHANNELS; k++) if (k > i && (fast || !upFast(k)) && upSensitivity(upChannel(k, main_khz)) < now - 2) return k;
  return -1;
}
static uint32_t gapMs(const UpChannel& c, int data) { uint32_t t = upAirUs(c, data) / 20 * 23 / 1000; return t < 40 ? 40 : t; }   // back to back: on the side channel our radio does not wait as long again after a packet
uint32_t upSeconds(const UpChannel& c, uint32_t patch, bool sack, int chunk) {
  uint32_t n = (patch + chunk - 1) / chunk, w = n / (sack ? RepUpdate::WINDOW_SACK : RepUpdate::WINDOW_MAX) + 2;   // the first ones are smaller
  return 40 + (uint32_t)((uint64_t)n * gapMs(c, 4 + chunk) / 1000) + (uint32_t)((uint64_t)w * (800 + 4 * upAirUs(c, 34) / 1000) / 1000);
}

// ---------------------------------------------------------------- what is read

static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> 8 * i; }

bool upReadInfo(const uint8_t* d, int len, UpInfo& i) {
  if (len < 49 || d[0] != OP_INFO || d[1]) return false;
  i = UpInfo();
  i.platform = d[2]; i.state = d[3]; i.flags = d[4]; i.size = u32(d + 5); memcpy(i.sha, d + 9, 32);
  i.max_new = u32(d + 41); i.max_place = u32(d + 45);
  int n = len - 49; if (n > 60) n = 60;
  memcpy(i.ident, d + 49, n);
  for (char* p = i.ident; *p; p++) if ((uint8_t)*p < 32 || (uint8_t)*p > 126) { *p = 0; break; }
  return true;
}
static bool ends(const char* s, int n) {
  for (int i = 0; i < n; i++) { if (!s[i]) return true; if ((uint8_t)s[i] < 32) return false; }
  return false;
}
bool upPackageOk(const UpPackage& p) {
  return !memcmp(p.magic, "L2UP", 4) && p.version == 1 && p.patch_size && p.patch_size <= UP_MAX_PATCH && p.new_size && p.new_size <= 8000000 && p.old_size <= 8000000 &&
         ends(p.env, sizeof(p.env)) && ends(p.name, sizeof(p.name)) && ends(p.from, sizeof(p.from)) && ends(p.to, sizeof(p.to));
}

const char* upErrorText(UpError e, uint8_t s) {
  static const char* const R[] = {"Рипитърът отказа", "Рипитърът не е готов за това", "Файлът е твърде голям за него", "Разликата не е за тази версия", "Проверката на новата версия не мина",
    "Тази платка не може така", "Грешка в паметта на рипитъра", "Някой друг го обновява сега", "Рипитърът трябва да се чува направо", "Рипитърът не може на този канал",
    "Рипитърът работи с друга версия", "Файлът не е за тази платка", "Обновяването е изключено там", "Рипитърът няма достатъчно памет", "Батерията на рипитъра е слаба"};
  switch (e) {
    case UE_NONE: return "";
    case UE_NO_ANSWER: return "Рипитърът не отговори";
    case UE_NO_SIDE: return "Не се чуваме на бързия канал";
    case UE_LOST: return "Връзката се загуби";
    case UE_NO_PROGRESS: return "Нищо не стига до рипитъра";
    case UE_REFUSED: return R[s < sizeof(R) / sizeof(R[0]) ? s : 0];
    case UE_AFTER: return "Не отговори след рестарта";
    case UE_OLD_RUNS: return "Рипитърът остана със старата версия";
    case UE_STOPPED: return "Обновяването е спряно";
    case UE_RADIO: return "Радиото не смени канала";
    case UE_END_LOST: return "Краят не стигна, продължи";
  }
  return "";
}

// ---------------------------------------------------------------- one request and its answer

void RepUpdate::rq(uint32_t ms, Step st, uint8_t op, uint32_t timeout, int tries) {
  _st = st; _timeout = timeout; _left = tries; _asked = _got = false; _tag_n = 0; _at = _window_at = ms;
  _rq[0] = 0x40; _rq[1] = op; _rq_len = 2;
  if (op != OP_BEGIN) return;
  uint8_t* a = _rq + 2;
  UpChannel c = upChannel(_ch, _main);
  put32(a, _p.patch_size); put32(a + 4, _p.new_size); memcpy(a + 8, _p.new_sha, 32); memcpy(a + 40, _p.old_sha, 32); a[72] = CHUNK;   // always the biggest: one paused with smaller pieces goes on with its own
  put32(a + 73, c.khz); put32(a + 77, c.bw); a[81] = c.sf; a[82] = c.cr; a[83] = SESSION_S; a[84] = 0; a[85] = _place ? 1 : 0;
  _rq_len += 86;
}
int RepUpdate::answer(uint32_t ms, UpLink& l) {
  if (_got) { _got = false; return 1; }
  if (_asked && ms - _at < _timeout) return 0;
  if (!_asked && (int32_t)(ms - _at) < 0) return 0;
  if (!_left) return -1;
  uint32_t tag = l.ask(_rq, _rq_len);
  if (!tag) { _asked = false; _at = ms + 500; if (ms - _window_at > 60000) return -1; return 0; }   // the queue is full, or something else is on air
  if (_side) l.airUsed(upAirUs(upChannel(_ch, _main), _rq_len) / 1000 + 1);
  if (_tag_n < 6) _tags[_tag_n++] = tag;
  _left--; _asked = true; _at = ms; _window_at = ms;
  return 0;
}
void RepUpdate::reply(uint32_t tag, const uint8_t* d, int len) {
  if (len < 2 || _got || !_rq_len || d[0] != _rq[1]) return;
  bool ours = false;
  for (int i = 0; i < _tag_n; i++) if (_tags[i] == tag) ours = true;
  if (!ours) return;                                    // an answer to something long given up
  _re_len = len > (int)sizeof(_re) ? (int)sizeof(_re) : len;
  memcpy(_re, d, _re_len);
  _got = true;
}
bool RepUpdate::readStatus(uint8_t& state, uint32_t& next) const {
  if (_re_len < 13) return false;                       // refused: no state in it
  state = _re[2]; next = _re[3] | _re[4] << 8;
  return true;
}
uint32_t RepUpdate::statusMs() const { return upAirUs(upChannel(_ch, _main), 34) * 2 / 1000 + 4000; }

bool RepUpdate::goSide(UpLink& l) { UpChannel c = upChannel(_ch, _main); _side = l.side(&c); return _side; }
void RepUpdate::goMesh(UpLink& l) { if (_side) l.side(nullptr); _side = false; }

// ---------------------------------------------------------------- from outside

void RepUpdate::start(uint32_t ms, const UpPackage& p, const uint8_t* patch, bool in_place, uint32_t main_khz, int channel, bool automatic, bool fast, bool sack) {
  if (runs()) return;
  *this = RepUpdate();
  _p = p; _patch = patch; _place = in_place; _main = main_khz; _fast = fast; _auto = automatic; _ch = channel; _sack = sack;
  pieces(CHUNK);
  begin(ms);
}
void RepUpdate::begin(uint32_t ms) {
  _ph = BEGIN; _sure = false; _kept = 0; _err = UE_NONE; _status = 0; _wait_until = 0; _resumable = false;
  rq(ms, T_BEGIN, OP_BEGIN, MESH_MS, 2);
}
void RepUpdate::pause(uint32_t) { if (canPause()) _want_pause = true; }
void RepUpdate::resume(uint32_t ms) { if (_ph == PAUSED || (_ph == FAILED && _resumable)) { _want_pause = false; _stalled = 0; begin(ms); } }
void RepUpdate::stop(uint32_t ms) {
  if (!canStop()) return;
  _want_stop = false; _want_pause = false; _ph = STOPPING; _wait_until = 0;
  if (!_begun) { _st = T_ABORT_SIDE; _left = 0; _asked = false; _got = false; _at = ms; return; }   // nothing is there to drop
  rq(ms, T_ABORT, OP_ABORT, _side ? statusMs() : MESH_MS, 2);
}
void RepUpdate::setChannel(int i, bool automatic) { if (!_side && i >= 0 && i < UP_CHANNELS && (_ph == PAUSED || _ph == FAILED)) { if (i != _ch) _win = WINDOW; _ch = i; _auto = automatic; } }

void RepUpdate::pieces(int chunk) {
  _next = _next * _chunk / chunk; _chunk = chunk;
  _chunks = (_p.patch_size + chunk - 1) / chunk;
}
// STATUS says pieces and bytes: together the size of a piece, also when the answer to BEGIN was lost
bool RepUpdate::settled(uint32_t next) {
  uint32_t bytes = u32(_re + 5);
  if (bytes >= _p.patch_size) { _next = _chunks; _kept = 0; _sure = true; return true; }
  if (next && bytes % next == 0 && bytes / next > (uint32_t)CHUNK) return false;
  if (next && bytes % next == 0 && bytes / next >= 16 && bytes / next <= (uint32_t)CHUNK) { if ((int)(bytes / next) != _chunk) pieces(bytes / next); _sure = true; }
  else if (!next && !_sure) pieces(CHUNK);
  _next = next < _chunks ? next : _chunks;
  _kept = _sack && _re_len >= 17 ? u32(_re + 13) : 0;   // older ones have only the padding there
  return true;
}
// It has pieces bigger than LoRa carries (from Bluetooth): it drops them and starts anew with ours. We are both on the side channel here.
void RepUpdate::drop(uint32_t ms) { _ph = SWITCH; _wait_until = 0; rq(ms, T_DROP, OP_ABORT, statusMs(), 6); }

uint32_t RepUpdate::sent() const { uint32_t b = _next * _chunk; return b < _p.patch_size ? b : _p.patch_size; }
uint32_t RepUpdate::secondsLeft(uint32_t ms) const {
  if (_ph == DONE || _ph == FAILED || _ph == IDLE) return 0;
  if (_ph == RESTART) return (int32_t)(_at + BOOT_MS - ms) > 0 && _st == T_BOOT ? (_at + BOOT_MS - ms) / 1000 + 5 : 5;
  return waitLeft(ms) + upSeconds(upChannel(_ch, _main), _p.patch_size - sent(), _sack, _chunk);
}

void RepUpdate::fail(UpLink& l, UpError e, bool resumable, uint8_t status) {
  goMesh(l);
  _ph = FAILED; _st = T_NONE; _err = e; _status = status; _resumable = resumable; _wait_until = 0;
}
// Silence on the side channel. The repeater pauses after its 90 s and comes back to the mesh channel; there it says what it
// has. Then the rest goes on a channel that reaches farther, if there is one and the choice is ours.
void RepUpdate::lost(uint32_t ms, UpLink& l, UpError e) {
  goMesh(l);
  int s = _auto ? upSlower(_ch, _main, _fast) : -1;
  if (s < 0 && sent() > _lost_at) s = _ch;              // nothing better, but it did get further here: once more
  _lost_at = sent(); _win = WINDOW;
  _err = e;
  if (s < 0) { rq(ms, T_LAST_ASK, OP_STATUS, MESH_MS, 1); return; }
  _ch = s; _ph = SLOWER; _lost_until = ms + LOST_MS;
  rq(ms, T_LOST, OP_STATUS, MESH_MS, 1);
}

// ---------------------------------------------------------------- the work

void RepUpdate::window(uint32_t ms, UpLink& l) {
  if (_next >= _chunks) { _ph = FINISH; _ends = 0; _ready = false; rq(ms, T_END, OP_END, statusMs(), 2); return; }
  UpChannel c = upChannel(_ch, _main);
  int most = _sure || _next ? _win : 1;                 // the answer to BEGIN was lost: one piece shows which size it takes
  _n = _i = 0;
  uint32_t need = 0, ask = upAirUs(c, 2) / 1000 + 1;
  for (int k = 0; _n < most && k <= WINDOW_SACK && _next + k < _chunks; k++) {
    if (k && _kept >> (k - 1) & 1) continue;            // it is there already
    if (_n == WINDOW_SACK) break;
    uint32_t t = upAirUs(c, 4 + chunkLen(_next + k)) / 1000 + 1;
    if (_n && need + t + ask > l.airHour()) break;      // more would wait for ever
    _pend[_n++] = k; need += t;
  }
  need += ask;
  uint32_t w = l.airWait(need);
  if (w > LONG_WAIT_MS) {                               // the mesh works in the meantime
    _ph = WAIT_AIR; _wait_until = (ms + w) | 1;
    rq(ms, T_PAUSE, OP_PAUSE, statusMs(), 2);
    return;
  }
  _wait_until = w ? (ms + w) | 1 : 0; _ph = w ? WAIT_AIR : SEND;
  _st = w ? T_AIR : T_DATA; _at = ms + w; _window_at = ms + w;
}

void RepUpdate::step(uint32_t ms, UpLink& l) {
  if (_want_pause && canPause()) {
    // on the way to the side channel or in the middle of a request: at the next quiet place
    if (_st == T_DATA || _st == T_AIR || _st == T_STATUS) { _want_pause = false; _ph = PAUSED; _wait_until = 0; rq(ms, T_PAUSE, OP_PAUSE, statusMs(), 2); }
    else if (_st == T_HOLD || _st == T_KEEP) { _want_pause = false; _ph = PAUSED; _wait_until = 0; }   // it waited for time on air
  }
  uint8_t state; uint32_t next;
  switch (_st) {
    case T_NONE: return;

    case T_BEGIN: {
      int a = answer(ms, l);
      if (!a) return;
      if (a > 0) {
        uint8_t s = _re[1];
        if (s == RE_BAD_ARG && _auto) {                 // an older repeater, or a radio that cannot do this
          int n = upSlower(_ch, _main, false);
          if (n >= 0) { _ch = n; rq(ms, T_BEGIN, OP_BEGIN, MESH_MS, 2); return; }
        }
        if (s) { fail(l, UE_REFUSED, s == RE_LOW_BATTERY, s); return; }
        _begun = true;
        int c = _re_len > 2 ? _re[2] : 0;
        _big = c < 16 || c > CHUNK;                     // pieces that LoRa does not carry: dropped once we are on the side channel, where it goes now
        if (!_big) { pieces(c); _sure = true; }         // one paused by an older version goes on with its own
      }
      _tried_side = a > 0;                              // silence may only mean that the answer was lost, or that it is on the side channel already
      _ph = SWITCH; _st = T_SETTLE; _at = ms; _begun = true;
      return;
    }
    case T_DROP: {
      int a = answer(ms, l);
      if (!a) return;
      if (a < 0) { lost(ms, l, UE_LOST); return; }
      goMesh(l); _next = 0;
      begin(ms); _at = ms + 1500;                       // it comes back to the mesh channel first
      return;
    }
    case T_SETTLE:
      if (ms - _at < SETTLE_MS) return;
      if (!goSide(l)) { fail(l, UE_RADIO, true); return; }
      if (_big) { _big = false; drop(ms); return; }
      rq(ms, T_FIRST, OP_STATUS, statusMs(), 6);
      return;
    case T_FIRST: case T_STATUS: {
      int a = answer(ms, l);
      if (!a) return;
      if (a < 0) { lost(ms, l, _st == T_STATUS ? UE_LOST : _tried_side ? UE_NO_SIDE : UE_NO_ANSWER); return; }
      if (!readStatus(state, next)) { fail(l, UE_REFUSED, false, _re[1]); return; }
      if (state == R_FAILED) { fail(l, UE_REFUSED, false, _re[1]); return; }
      if (state == R_READY) { _next = _chunks; window(ms, l); return; }
      if (state != R_RECEIVING) { lost(ms, l, UE_LOST); return; }
      if (_st == T_STATUS) {
        uint32_t was = _next, had = _kept; int lost = 0;
        uint32_t chunk = _chunk;
        bool probe = !_sure && !was;
        if (!settled(next)) { drop(ms); return; }
        if (probe && !_sure && ++_probes == 4) { drop(ms); return; }   // it takes no piece of ours, and has none to lose
        if ((int)chunk == _chunk) for (int k = 0; k < _n; k++) {
          uint32_t seq = was + _pend[k];
          if (seq >= _next && !(seq > _next && seq - _next <= 31 && _kept >> (seq - _next - 1) & 1)) lost++;
        }
        int most = _sack ? WINDOW_SACK : WINDOW_MAX;
        if (probe) ;                                    // one piece says nothing about the channel
        else if (lost) _win = _win / 2 < WINDOW_MIN ? WINDOW_MIN : _win / 2; else _win = _win + WINDOW_STEP > most ? most : _win + WINDOW_STEP;
        if ((int)chunk == _chunk && _next <= was && (_next < was || !(_kept & ~had))) {
          _stalled += gapMs(upChannel(_ch, _main), 4 + _chunk) * _n + (ms - _window_at);
          if (_stalled >= STALL_MS) { fail(l, UE_NO_PROGRESS, true); return; }
        } else _stalled = 0;
      } else { if (!settled(next)) { drop(ms); return; } _stalled = 0; }
      window(ms, l);
      return;
    }
    case T_AIR:
      if ((int32_t)(ms - _at) < 0) return;
      _wait_until = 0; window(ms, l);
      return;
    case T_DATA: {
      if ((int32_t)(ms - _at) < 0) return;
      if (_i >= _n) { rq(ms, T_STATUS, OP_STATUS, statusMs(), 6); return; }
      uint32_t seq = _next + _pend[_i];
      int n = chunkLen(seq);
      uint8_t d[4 + CHUNK] = {0x40, OP_DATA, (uint8_t)seq, (uint8_t)(seq >> 8)};
      memcpy(d + 4, _patch + seq * _chunk, n);
      if (!l.ask(d, 4 + n)) { if (ms - _window_at > 60000) { lost(ms, l, UE_LOST); return; } _at = ms + 100; return; }
      UpChannel c = upChannel(_ch, _main);
      l.airUsed(upAirUs(c, 4 + n) / 1000 + 1);
      _i++; _at = ms + gapMs(c, 4 + n);
      return;
    }
    case T_PAUSE:                                       // heard or not: it pauses by itself too
      if (!answer(ms, l)) return;
      goMesh(l);
      _st = T_HOLD; _keep_at = ms;
      return;
    case T_HOLD:
      if (_ph == WAIT_AIR && (int32_t)(ms - _wait_until) >= 0) { begin(ms); return; }
      if (ms - _keep_at >= KEEP_EVERY_MS) { rq(ms, T_KEEP, OP_STATUS, MESH_MS, 1); }
      return;
    case T_KEEP: {
      int a = answer(ms, l);
      if (!a) return;
      _st = T_HOLD; _keep_at = a > 0 ? ms : ms - KEEP_EVERY_MS + 60000;   // none: again after a minute
      return;
    }
    case T_LOST: {
      int a = answer(ms, l);
      if (!a) return;
      if (a > 0 && readStatus(state, next)) {
        if (state == R_FAILED) { fail(l, UE_REFUSED, false, _re[1]); return; }
        if (state == R_PAUSED || state == R_IDLE) { if (_want_pause) { _want_pause = false; _ph = PAUSED; _st = T_HOLD; _keep_at = ms; } else begin(ms); return; }
      }
      if ((int32_t)(ms - _lost_until) >= 0) { fail(l, _err, true); return; }
      _st = T_LOST_REST; _at = ms;
      return;
    }
    case T_LOST_REST:
      if (ms - _at >= 5000) { rq(ms, T_LOST, OP_STATUS, MESH_MS, 1); }
      return;
    case T_LAST_ASK: {                                  // it may have given up by itself: then going on is no use
      int a = answer(ms, l);
      if (!a) return;
      if (a > 0 && readStatus(state, next) && state == R_FAILED) { fail(l, UE_REFUSED, false, _re[1]); return; }
      if (_want_pause) { _want_pause = false; _ph = PAUSED; _st = T_HOLD; _keep_at = ms; return; }
      fail(l, _err, true);
      return;
    }
    case T_END: {
      int a = answer(ms, l);
      if (!a) return;
      if (a > 0) {
        if (_re[1] == RE_LOW_BATTERY) { fail(l, UE_REFUSED, true, _re[1]); return; }
        if (_re[1]) { fail(l, UE_REFUSED, false, _re[1]); return; }
      } else if (++_ends < 3) { rq(ms, T_END_STATUS, OP_STATUS, statusMs(), 6); return; }
      _begun = a <= 0;
      goMesh(l);
      _ph = RESTART; _st = T_BOOT; _at = ms;
      return;
    }
    case T_END_STATUS: {
      int a = answer(ms, l);
      if (!a) return;
      if (a > 0 && readStatus(state, next) && state == R_RECEIVING) { rq(ms, T_END, OP_END, statusMs(), 2); return; }
      if (a > 0 && readStatus(state, next) && state == R_FAILED) { fail(l, UE_REFUSED, false, _re[1]); return; }
      goMesh(l);                                        // ready, or gone to restart
      _ph = RESTART; _st = T_BOOT; _at = ms;
      return;
    }
    case T_BOOT:                                        // it copies the new version and starts
      if (ms - _at < BOOT_MS) return;
      rq(ms, T_INFO, OP_INFO, 30000, 4);
      return;
    case T_INFO: {
      int a = answer(ms, l);
      if (!a) return;
      if (a < 0 || !upReadInfo(_re, _re_len, _after)) { fail(l, UE_AFTER, false); return; }
      if (_after.state == R_PAUSED || _after.state == R_RECEIVING) { fail(l, UE_END_LOST, true); return; }
      if (memcmp(_after.sha, _p.new_sha, 32)) { fail(l, UE_OLD_RUNS, false); return; }
      _ph = DONE; _st = T_NONE; _begun = false;
      return;
    }
    case T_ABORT: {
      int a = answer(ms, l);
      if (!a) return;
      if (a < 0 && !_side && goSide(l)) { rq(ms, T_ABORT_SIDE, OP_ABORT, statusMs(), 2); return; }   // it was on its way there
      fail(l, UE_STOPPED, false);
      return;
    }
    case T_ABORT_SIDE: if (answer(ms, l)) fail(l, UE_STOPPED, false); return;
  }
}

}  // namespace l2
