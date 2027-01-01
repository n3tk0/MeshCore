// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Direct voice between two L2 Pro (or a group around): push to talk, half duplex, off the mesh frequency.
// The talker announces the call on the mesh with a zero-hop encrypted packet, both sides change to the voice channel,
// the talker streams, and both go back. Portable: the radio, the sound and the cipher come from outside, so that the
// simulator runs a whole conversation with lost packets.
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace l2 {

constexpr int VOICE_FRAME = 8;             // bytes of one Codec2 frame, in both modes
constexpr uint32_t VOICE_MAX_MS = 30000;   // one push
constexpr uint32_t VOICE_HOUR_MS = 300000; // our airtime in a rolling hour: the band allows 10 % (360 s), the mesh needs some too
constexpr uint32_t VOICE_FRESH_S = 600;    // an older announcement is a replay (or a clock far off)
constexpr uint16_t VOICE_DATA_TYPE = 0xFF56;   // channel datagram type, from the range for private use

struct VoiceMode {
  float freq, bw; uint8_t sf, cr;          // sf 0 = GFSK with bw kbit/s, as in MeshCore's radio settings
  uint8_t codec;                           // the CODEC2_MODE_ number
  uint8_t frame_ms, frames;                // one Codec2 frame; frames in a packet
  uint16_t packet_ms;                      // time on air of a full packet, for the timeouts
};
constexpr int VOICE_MODES = 3;             // 0 far: LoRa, 1600 bit/s; 1 clear: GFSK, 3200 bit/s; 2 medium: slower GFSK, 1600 bit/s
const VoiceMode& voiceMode(int m);
uint32_t voiceMaxMs(int mode, uint32_t air_left);   // how long one push may be with so much airtime left; 0 = not at all

// for the device (mbedTLS) and the simulator (OpenSSL)
void voiceAes(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
void voiceHmac(const uint8_t* key, int key_len, const uint8_t* data, int len, uint8_t out[32]);

struct VoiceCall { uint8_t mode = 0; uint8_t nonce[8] = {0}; uint32_t ts = 0; char name[33] = {0}; };
int voiceCallWrite(uint8_t* out, const VoiceCall& c);                  // the announcement, up to 48 bytes
bool voiceCallRead(const uint8_t* in, int len, VoiceCall& c);

// encrypted and authenticated packets of one call
class VoiceSeal {
  uint8_t _enc[16], _mac[16];
  void crypt(uint8_t type, uint16_t seq, uint8_t* p, int len) const;
  void tag(const uint8_t* p, int len, uint8_t out[4]) const;
public:
  void begin(const uint8_t* secret, int secret_len, const VoiceCall& c);
  int seal(uint8_t* out, uint8_t type, uint16_t seq, const uint8_t* data, int len) const;   // len + 7
  int open(uint8_t* packet, int len, uint8_t& type, uint16_t& seq, const uint8_t*& data) const;   // data length, -1 = not ours
};

class VoiceRadio {
public:
  virtual ~VoiceRadio() {}
  virtual bool send(const uint8_t* p, int len) = 0;
  virtual bool sent() = 0;                         // true once, when the transmission is over
  virtual void abort() = 0;                        // a transmission that does not end
  virtual int recv(uint8_t* p, int max) = 0;       // 0 = nothing
  virtual uint32_t airtime(int len) = 0;           // ms
};
class VoiceSound {
public:
  virtual ~VoiceSound() {}
  virtual int recorded() = 0;                      // encoded frames waiting
  virtual bool recording() = 0;                    // the microphone still runs (or its last frame is being encoded)
  virtual bool take(uint8_t frame[VOICE_FRAME]) = 0;
  virtual void play(const uint8_t* frame) = 0;     // null = a lost one: silence of the same length
  virtual bool playing() = 0;                      // there is still something in the queue
};

// one call, from the moment both sides are on the voice channel. step() as often as possible, until it returns false
class VoiceSession {
public:
  enum End : uint8_t { V_RUNNING, V_DONE, V_SILENT, V_LOST, V_RADIO };   // V_SILENT: nothing came at all; V_LOST: it broke off
  void talk(uint32_t ms, int mode, const VoiceSeal& s, bool person);     // person: the other side reports what it heard
  void listen(uint32_t ms, int mode, const VoiceSeal& s, bool person);
  bool step(uint32_t ms, VoiceRadio& r, VoiceSound& a);
  End end() const { return _end; }
  bool closing() const { return _tail; }           // all has been sent or received, only the rest is left
  int heard() const { return _heard; }             // talker: percent the other side received, -1 = no report
  int quality() const;                             // listener: percent of the packets that came so far
  uint32_t airtime() const { return _air; }        // ms on air in this call
  uint32_t frames() const { return _frames; }      // sent or received
private:
  enum : uint8_t { T_VOICE = 1, T_END = 2, T_REPORT = 3 };
  const VoiceMode* _m = nullptr;
  VoiceSeal _s;
  bool _talk = false, _person = false, _tail = false, _busy = false, _any = false;
  End _end = V_RUNNING;
  uint16_t _seq = 0, _got = 0;
  uint8_t _ends = 0;
  bool _reply = false;                             // a report has to go out
  int _heard = -1;
  uint32_t _start = 0, _last = 0, _sent_at = 0, _wait = 0, _air = 0, _frames = 0;
  bool put(uint32_t ms, VoiceRadio& r, uint8_t type, uint16_t seq, const uint8_t* d, int len);
  bool stepTalk(uint32_t ms, VoiceRadio& r, VoiceSound& a);
  bool stepListen(uint32_t ms, VoiceRadio& r, VoiceSound& a);
  bool over(End e) { _end = e; return false; }
};

// airtime of the last hour, in 5 minute steps
class VoiceBudget {
  uint32_t _use[12] = {0}, _slot = 0;
  void turn(uint32_t ms);
public:
  void add(uint32_t ms, uint32_t air) { turn(ms); _use[_slot % 12] += air; }
  uint32_t left(uint32_t ms);                      // ms on air
  uint32_t until(uint32_t ms, uint32_t air);       // ms until so much is left
  struct Kept { uint32_t ts; uint32_t use[12]; };  // for the flash: a restart does not give a new allowance. use: oldest first
  void keep(uint32_t ms, uint32_t utc, Kept& k);
  void load(uint32_t ms, uint32_t utc, const Kept& k);   // without a clock (utc 0) all of it counts as just sent
};

// announcements already answered: a recorded one, sent again, must not take the radio away from the mesh
class VoiceSeen {
  uint8_t _n[16][8] = {{0}}; int _at = 0;
public:
  bool add(const uint8_t nonce[8]);                // false = known
};

}  // namespace l2
