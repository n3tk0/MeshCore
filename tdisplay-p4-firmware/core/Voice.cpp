// SPDX-License-Identifier: GPL-3.0-only
#include "Voice.h"

namespace l2 {

// 869.4625 MHz, 125 kHz wide, stays inside 869.40-869.525: the mesh (869.618, 62.5 kHz) is not touched
static const VoiceMode MODES[VOICE_MODES] = {
  {869.4625f, 125.0f, 7, 5, 2, 40, 8, 170},   // 320 ms of speech in about 130 ms
  {869.4625f, 9.6f, 0, 0, 0, 20, 12, 130},    // 240 ms of speech in about 100 ms
  {869.4625f, 4.8f, 0, 0, 2, 40, 12, 230},    // 480 ms of speech in about 190 ms
};
const VoiceMode& voiceMode(int m) { return MODES[m >= 0 && m < VOICE_MODES ? m : 0]; }
uint32_t voiceMaxMs(int mode, uint32_t left) {
  static constexpr uint32_t REST = 1000;            // the last packet, which may be half full, and the ends
  const VoiceMode& m = voiceMode(mode);
  uint32_t ms = left > REST ? (left - REST) / m.packet_ms * m.frames * m.frame_ms : 0;
  return ms < VOICE_MAX_MS ? ms : VOICE_MAX_MS;
}

// ---------------------------------------------------------------- the announcement: 'V', version, mode, nonce, time, name

int voiceCallWrite(uint8_t* o, const VoiceCall& c) {
  o[0] = 'V'; o[1] = 1; o[2] = c.mode;
  memcpy(o + 3, c.nonce, 8);
  memcpy(o + 11, &c.ts, 4);
  int n = 0;
  while (n < 32 && c.name[n]) { o[15 + n] = c.name[n]; n++; }
  o[15 + n] = 0;
  return 16 + n;
}
bool voiceCallRead(const uint8_t* p, int len, VoiceCall& c) {   // a direct datagram is padded with zeros
  if (len < 15 || p[0] != 'V' || p[1] != 1 || p[2] >= VOICE_MODES) return false;
  c = VoiceCall{};
  c.mode = p[2];
  memcpy(c.nonce, p + 3, 8);
  memcpy(&c.ts, p + 11, 4);
  for (int i = 0; i < 32 && 15 + i < len && p[15 + i]; i++) c.name[i] = p[15 + i];
  return true;
}

// ---------------------------------------------------------------- packets: type, seq, data (AES-CTR), 4 bytes of HMAC

void VoiceSeal::begin(const uint8_t* secret, int n, const VoiceCall& c) {
  uint8_t d[14] = {'v', 'o', 'i', 'c', 'e'}, k[32];
  d[5] = c.mode; memcpy(d + 6, c.nonce, 8);
  voiceHmac(secret, n, d, sizeof(d), k);
  memcpy(_enc, k, 16); memcpy(_mac, k + 16, 16);
}
void VoiceSeal::crypt(uint8_t type, uint16_t seq, uint8_t* p, int len) const {
  uint8_t c[16] = {type, (uint8_t)seq, (uint8_t)(seq >> 8)}, k[16];   // the key is new for every call
  for (int i = 0; i < len; i++) {
    if (i % 16 == 0) { c[15] = i / 16; voiceAes(_enc, c, k); }
    p[i] ^= k[i % 16];
  }
}
void VoiceSeal::tag(const uint8_t* p, int len, uint8_t out[4]) const { uint8_t h[32]; voiceHmac(_mac, 16, p, len, h); memcpy(out, h, 4); }
int VoiceSeal::seal(uint8_t* o, uint8_t type, uint16_t seq, const uint8_t* d, int len) const {
  o[0] = type; o[1] = seq; o[2] = seq >> 8;
  if (len) memcpy(o + 3, d, len);
  crypt(type, seq, o + 3, len);
  tag(o, 3 + len, o + 3 + len);
  return len + 7;
}
int VoiceSeal::open(uint8_t* p, int len, uint8_t& type, uint16_t& seq, const uint8_t*& d) const {
  if (len < 7) return -1;
  uint8_t t[4];
  tag(p, len - 4, t);
  if (memcmp(t, p + len - 4, 4)) return -1;
  type = p[0]; seq = p[1] | p[2] << 8;
  crypt(type, seq, p + 3, len - 7);
  d = p + 3;
  return len - 7;
}

// ---------------------------------------------------------------- a call

static constexpr uint32_t FIRST_MS = 2500;    // the listener waits this long for the first packet
static constexpr uint32_t GAP_MS = 2000;      // and this long for the next one
static constexpr uint32_t SETTLE_MS = 250;    // before the first packet: the other side is changing over
static constexpr uint32_t TURN_MS = 30;       // the talker needs this to listen for the report
static constexpr int ENDS = 3;

void VoiceSession::talk(uint32_t ms, int mode, const VoiceSeal& s, bool person) {
  *this = VoiceSession(); _m = &voiceMode(mode); _s = s; _talk = true; _person = person; _start = _last = ms;
}
void VoiceSession::listen(uint32_t ms, int mode, const VoiceSeal& s, bool person) { talk(ms, mode, s, person); _talk = false; }
int VoiceSession::quality() const { return _seq ? (int)(_got * 100L / _seq) : 0; }

bool VoiceSession::put(uint32_t ms, VoiceRadio& r, uint8_t type, uint16_t seq, const uint8_t* d, int len) {
  uint8_t p[7 + 12 * VOICE_FRAME];
  int n = _s.seal(p, type, seq, d, len);
  if (!r.send(p, n)) return false;
  _busy = true; _sent_at = ms; _air += r.airtime(n);
  return true;
}
bool VoiceSession::step(uint32_t ms, VoiceRadio& r, VoiceSound& a) {
  if (_end != V_RUNNING) return false;
  if (_busy) {
    if (r.sent()) { _busy = false; _last = ms; }
    else if (ms - _sent_at > _m->packet_ms * 4u) { r.abort(); _busy = false; _last = ms; if (_talk) return over(V_RADIO); }
    else return true;
  }
  return _talk ? stepTalk(ms, r, a) : stepListen(ms, r, a);
}

bool VoiceSession::stepTalk(uint32_t ms, VoiceRadio& r, VoiceSound& a) {
  if (!_any && ms - _start < SETTLE_MS) return true;
  if (!_tail) {
    int have = a.recorded();
    bool rec = a.recording();   // asked after recorded(): a frame that comes in between is not forgotten
    if (rec) have = have < _m->frames ? 0 : _m->frames;
    else { have = a.recorded(); if (have > _m->frames) have = _m->frames; }
    if (!have) { if (rec) return true; _tail = true; }
    else {
      uint8_t d[12 * VOICE_FRAME];
      for (int i = 0; i < have; i++) a.take(d + i * VOICE_FRAME);
      _any = true; _frames += have;
      return put(ms, r, T_VOICE, _seq++, d, have * VOICE_FRAME) || over(V_RADIO);
    }
  }
  // the end is sent again until the other side reports
  uint8_t p[256]; uint8_t type; uint16_t seq; const uint8_t* d;
  int n = _ends ? r.recv(p, sizeof(p)) : 0;
  if (n > 0 && (n = _s.open(p, n, type, seq, d)) == 1 && type == T_REPORT) { _heard = d[0] > 100 ? 100 : d[0]; return over(V_DONE); }
  if (_ends && ms - _last < _wait) return true;
  if (_ends == ENDS) return over(V_DONE);
  _ends++;
  _wait = _person ? 450 : 80;
  return put(ms, r, T_END, _seq, nullptr, 0) || over(V_RADIO);
}

bool VoiceSession::stepListen(uint32_t ms, VoiceRadio& r, VoiceSound& a) {
  uint8_t p[256]; uint8_t type; uint16_t seq; const uint8_t* d;
  int n = r.recv(p, sizeof(p));
  if (n > 0 && (n = _s.open(p, n, type, seq, d)) >= 0) {
    if (type == T_VOICE && seq >= _seq && !_tail && n % VOICE_FRAME == 0 && n / VOICE_FRAME <= _m->frames && seq - _seq < 40) {
      if (_any) for (int i = (seq - _seq) * _m->frames; i > 0; i--) a.play(nullptr);   // what was lost keeps its length
      for (int i = 0; i < n; i += VOICE_FRAME) a.play(d + i);
      _frames += n / VOICE_FRAME; _got++; _seq = seq + 1; _any = true; _last = ms;
    } else if (type == T_END && n == 0) {
      if (!_tail) _seq = seq > _seq ? seq : _seq;
      _tail = true; _last = ms; _reply = _person; _wait = ms;
    }
  }
  if (_reply && ms - _wait >= TURN_MS) {
    _reply = false;
    uint8_t q = quality();
    put(ms, r, T_REPORT, _ends++, &q, 1);
    return true;
  }
  if (_tail) return ms - _last < (_person ? 700 : 300) || a.playing() || over(V_DONE);   // the talker may not have heard the report
  if (!_any) return ms - _start < FIRST_MS || over(V_SILENT);
  if (ms - _last >= GAP_MS) return a.playing() || over(V_LOST);
  return ms - _start < VOICE_MAX_MS + 10000 || over(V_LOST);
}

// ----------------------------------------------------------------

void VoiceBudget::turn(uint32_t ms) {
  uint32_t s = ms / 300000;
  if (s - _slot >= 12) memset(_use, 0, sizeof(_use));
  else for (uint32_t k = _slot + 1; k <= s; k++) _use[k % 12] = 0;
  _slot = s;
}
uint32_t VoiceBudget::left(uint32_t ms) {
  turn(ms);
  uint32_t sum = 0;
  for (uint32_t u : _use) sum += u;
  return sum < VOICE_HOUR_MS ? VOICE_HOUR_MS - sum : 0;
}
uint32_t VoiceBudget::until(uint32_t ms, uint32_t air) {
  uint32_t have = left(ms);
  if (air > VOICE_HOUR_MS) air = VOICE_HOUR_MS;
  for (uint32_t k = 1; k <= 12; k++) {                  // the oldest five minutes fall out first
    if (have >= air) return k == 1 ? 0 : (_slot + k - 1) * 300000 - ms;
    uint32_t sum = 0;
    for (uint32_t i = k + 1; i <= 12; i++) sum += _use[(_slot + i) % 12];
    have = sum < VOICE_HOUR_MS ? VOICE_HOUR_MS - sum : 0;
  }
  return (_slot + 12) * 300000 - ms;
}
void VoiceBudget::keep(uint32_t ms, uint32_t utc, Kept& k) {
  turn(ms);
  k.ts = utc;
  for (uint32_t i = 0; i < 12; i++) k.use[i] = _use[(_slot % 12 + 1 + i) % 12];
}
void VoiceBudget::load(uint32_t ms, uint32_t utc, const Kept& k) {
  turn(ms);
  uint32_t ago = k.ts && utc > k.ts ? (utc - k.ts) / 300 : 0;      // steps of 5 minutes
  for (uint32_t i = 0; i < 12; i++) {
    uint32_t age = ago < 12 ? 11 - i + ago : 12;
    if (age < 12) _use[(_slot % 12 + 12 - age) % 12] += k.use[i] < VOICE_HOUR_MS ? k.use[i] : VOICE_HOUR_MS;
  }
}
bool VoiceSeen::add(const uint8_t n[8]) {
  for (auto& x : _n) if (!memcmp(x, n, 8)) return false;
  memcpy(_n[_at], n, 8); _at = (_at + 1) % 16;
  return true;
}

}  // namespace l2
