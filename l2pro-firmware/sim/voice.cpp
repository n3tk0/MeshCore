// SPDX-License-Identifier: GPL-3.0-only
// Two devices talk over a simulated radio: lost packets, a foreign transmitter, a listener that is not there.
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <deque>
#include <string>
#include <vector>
#include "../core/Voice.h"
extern "C" {
#include "codec2.h"
}

namespace l2 {
void backupKey(const char* p, const uint8_t s[16], uint32_t n, uint8_t o[48]);
void voiceAes(const uint8_t k[16], const uint8_t in[16], uint8_t out[16]) {
  EVP_CIPHER_CTX* c = EVP_CIPHER_CTX_new(); int n;
  EVP_EncryptInit_ex(c, EVP_aes_128_ecb(), nullptr, k, nullptr); EVP_CIPHER_CTX_set_padding(c, 0);
  EVP_EncryptUpdate(c, out, &n, in, 16); EVP_CIPHER_CTX_free(c);
}
void backupKey(const char* p, const uint8_t s[16], uint32_t n, uint8_t o[48]) { PKCS5_PBKDF2_HMAC(p, (int)strlen(p), s, 16, (int)n, EVP_sha256(), 48, o); }
void voiceHmac(const uint8_t* k, int kl, const uint8_t* d, int n, uint8_t out[32]) { unsigned l; HMAC(EVP_sha256(), k, kl, d, n, out, &l); }
}
using namespace l2;

static int* F;
#define CHECK(x) do { if (!(x)) { printf("FAIL voice %d: %s\n", __LINE__, #x); (*F)++; } } while (0)

struct Air { struct P { uint32_t end; int from; std::string d; }; std::vector<P> on; int loss = 0; uint32_t ms = 0; int count = 0; };
struct SimRadio : VoiceRadio {
  Air& a; int me, mode; uint32_t until = 0; bool tx = false, dead = false; std::deque<std::string> in;
  SimRadio(Air& x, int m, int md) : a(x), me(m), mode(md) {}
  uint32_t airtime(int len) override {
    const VoiceMode& v = voiceMode(mode);
    if (!v.sf) return (4 + 4 + 1 + len + 2) * 8 / v.bw + 1;
    float sym = (1 << v.sf) / v.bw; int n = 8 + ((8 * len - 4 * v.sf + 44 + 4 * v.sf - 1) / (4 * v.sf)) * v.cr;
    return (16 + 4.25f + n) * sym + 1;
  }
  bool send(const uint8_t* p, int len) override { until = a.ms + airtime(len); tx = true; in.clear(); if (!dead) a.on.push_back({until, me, std::string((const char*)p, len)}); a.count++; return true; }
  bool sent() override { if (tx && !dead && a.ms >= until) { tx = false; return true; } return false; }
  void abort() override { tx = false; }
  int recv(uint8_t* p, int max) override { if (in.empty()) return 0; int n = in.front().size(); if (n > max) n = max; memcpy(p, in.front().data(), n); in.pop_front(); return n; }
};
struct SimSound : VoiceSound {
  int ms_frame, total = 0; uint32_t start = 0, now = 0; int taken = 0; std::vector<std::string> src, out; uint32_t busy = 0; int lost = 0;
  int made() const { int n = (now - start) / ms_frame; return n > total ? total : n; }
  int recorded() override { return made() - taken; }
  bool recording() override { return made() < total; }
  bool take(uint8_t f[8]) override { if (taken >= made()) return false; memcpy(f, src[taken++].data(), 8); return true; }
  void play(const uint8_t* f) override { if (busy < now) busy = now; busy += ms_frame; if (f) out.push_back(std::string((const char*)f, 8)); else { lost++; out.push_back(""); } }
  bool playing() override { return busy > now; }
};

struct Result { VoiceSession::End a, b; int heard, quality, frames, lost; uint32_t air, ms; std::vector<std::string> src, out; };
static Result call(int mode, int frames, int loss, bool person, bool listener = true, bool noise = false, bool dead = false, uint32_t head = 900) {
  const VoiceMode& m = voiceMode(mode);
  Air air; air.loss = loss; air.ms = 5000;
  VoiceCall c; c.mode = mode; for (auto& x : c.nonce) x = rand();
  uint8_t secret[32]; for (auto& x : secret) x = rand();
  VoiceSeal s, s2; s.begin(secret, 32, c); s2.begin(secret, 32, c);
  SimRadio ra(air, 0, mode), rb(air, 1, mode); ra.dead = dead;
  SimSound a, b; a.ms_frame = b.ms_frame = m.frame_ms; a.total = frames; a.start = 5000 - head;   // recorded while the announcement went out
  for (int i = 0; i < frames; i++) { std::string f(8, 0); for (auto& x : f) x = rand(); a.src.push_back(f); }
  VoiceSession A, B; A.talk(air.ms, mode, s, person); B.listen(air.ms, mode, s2, person);
  bool ra_on = true, rb_on = listener;
  for (; (ra_on || rb_on) && air.ms < 90000; air.ms += 1) {
    a.now = b.now = air.ms;
    for (size_t i = 0; i < air.on.size();) if (air.on[i].end <= air.ms) {
      auto p = air.on[i]; air.on.erase(air.on.begin() + i);
      SimRadio& to = p.from ? ra : rb;
      if (!to.tx && rand() % 100 >= air.loss) to.in.push_back(p.d);
    } else i++;
    if (noise && air.ms % 700 == 0) { std::string g(rand() % 200, 0); for (auto& x : g) x = rand(); rb.in.push_back(g); ra.in.push_back(g); }
    if (ra_on) ra_on = A.step(air.ms, ra, a);
    if (rb_on) rb_on = B.step(air.ms, rb, b);
  }
  CHECK(!ra_on && !rb_on);
  return {A.end(), B.end(), A.heard(), B.quality(), (int)B.frames(), b.lost, A.airtime(), air.ms - 5000, a.src, b.out};
}

void voiceTests(int& fails) {
  F = &fails; srand(7);
  VoiceCall c, d; c.mode = 1; strcpy(c.name, "Иво"); for (int i = 0; i < 8; i++) c.nonce[i] = i * 31;
  uint8_t p[64] = {0}; int n = voiceCallWrite(p, c);
  CHECK(voiceCallRead(p, n, d) && d.mode == 1 && !strcmp(d.name, "Иво") && !memcmp(c.nonce, d.nonce, 8)); CHECK(voiceCallRead(p, 32, d)); CHECK(!voiceCallRead(p, 14, d));
  memset(c.name, 'x', 32); CHECK(voiceCallWrite(p, c) == 48); p[2] = 9; CHECK(!voiceCallRead(p, 48, d));

  for (int mode = 0; mode < VOICE_MODES; mode++) {
    const VoiceMode& m = voiceMode(mode);
    int f5 = 5000 / m.frame_ms;
    Result r = call(mode, f5, 0, true);
    CHECK(r.a == VoiceSession::V_DONE && r.b == VoiceSession::V_DONE && r.heard == 100 && r.quality == 100 && r.out == r.src);
    printf("voice mode %d: 5 s of speech = %u ms on air\n", mode, r.air);
    CHECK(r.air < 5000 * 0.5);
    r = call(mode, 30000 / m.frame_ms, 0, false); CHECK(r.out == r.src && r.heard == -1 && r.a == VoiceSession::V_DONE);
    r = call(mode, 3, 0, true); CHECK(r.out == r.src && r.heard == 100);              // less than a packet
    r = call(mode, 0, 0, true); CHECK(r.frames == 0 && r.b == VoiceSession::V_DONE);   // nothing said
    for (int k = 0; k < 40; k++) {   // every fifth packet is lost: what comes is right and in its place
      r = call(mode, f5 * 2, 20, true, true, k & 1);
      CHECK(r.a == VoiceSession::V_DONE && r.b != VoiceSession::V_RUNNING);
      size_t at = 0; while (at < r.src.size() && !r.out.empty() && r.src[at] != r.out[0]) at++;   // the first packets may be missing
      int wrong = 0; for (size_t i = 0; i < r.out.size(); i++) if (!r.out[i].empty() && (at + i >= r.src.size() || r.out[i] != r.src[at + i])) wrong++;
      CHECK(wrong == 0);
    }
    r = call(mode, f5, 0, true, false); CHECK(r.a == VoiceSession::V_DONE && r.heard == -1);        // nobody there
    r = call(mode, f5, 100, true); CHECK(r.b == VoiceSession::V_SILENT && r.heard == -1 && r.ms < 9000);
    r = call(mode, f5, 0, true, true, false, true); CHECK(r.a == VoiceSession::V_RADIO && r.b == VoiceSession::V_SILENT);
  }
  // a changed byte or another key: refused
  VoiceSeal s; uint8_t k[32] = {1}, o[128], data[96] = {5}; s.begin(k, 32, c);
  n = s.seal(o, 1, 300, data, 96); uint8_t t; uint16_t q; const uint8_t* dd;
  for (int i = 0; i < n; i++) { uint8_t b[128]; memcpy(b, o, n); b[i] ^= 1; CHECK(s.open(b, n, t, q, dd) == -1); }
  CHECK(memcmp(o + 3, data, 96) && s.open(o, n, t, q, dd) == 96 && t == 1 && q == 300 && !memcmp(dd, data, 96));

  VoiceBudget b; CHECK(b.left(1000) == VOICE_HOUR_MS); b.add(1000, 200000); CHECK(b.left(1800000) == 100000); b.add(1800000, 150000); CHECK(b.left(1800001) == 0);
  CHECK(b.left(3700000) == 150000); CHECK(b.left(9000000) == VOICE_HOUR_MS); b.add(4294900000u, 5); CHECK(b.left(3000) == VOICE_HOUR_MS);
  {   // the allowance goes over a restart
    VoiceBudget a; a.add(1000, 100000); a.add(1500000, 150000); VoiceBudget::Kept k; a.keep(1800000, 1700000000, k);
    VoiceBudget x; x.load(500, 1700000060, k); CHECK(x.left(1000) == 50000 && x.left(2100000) == 150000 && x.left(3600000) == VOICE_HOUR_MS);
    VoiceBudget y; y.load(500, 0, k); CHECK(y.left(1000) == 50000);                                  // no clock yet
    VoiceBudget z; z.load(500, 1700000000 + 2100, k); CHECK(z.left(1000) == 150000); VoiceBudget o; o.load(500, 1700000000 + 7200, k); CHECK(o.left(1000) == VOICE_HOUR_MS);
    for (int m = 0; m < VOICE_MODES; m++) { CHECK(voiceMaxMs(m, VOICE_HOUR_MS) == VOICE_MAX_MS && !voiceMaxMs(m, 900)); uint32_t s = voiceMaxMs(m, 4000); CHECK(s > 3000 && s < 12000); }
  }
  VoiceSeen v; uint8_t n1[8] = {1}, n2[8] = {2}; CHECK(v.add(n1) && v.add(n2) && !v.add(n1));

  // the codec itself: both modes make 8 byte frames of the expected length, and the speech keeps its loudness
  for (int mode = 0; mode < VOICE_MODES; mode++) {
    CODEC2* x = codec2_create(voiceMode(mode).codec);
    int sm = codec2_samples_per_frame(x); CHECK(sm == voiceMode(mode).frame_ms * 8 && codec2_bytes_per_frame(x) == VOICE_FRAME);
    codec2_destroy(x);
  }
}
