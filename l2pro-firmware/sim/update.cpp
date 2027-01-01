// SPDX-License-Identifier: GPL-3.0-only
// A repeater is updated over a simulated radio. Its side is the repeater's own code: helpers/LoraOta.h and lib/detools of
// MeshCore (run.sh says where they are). What gets lost, how far each channel reaches and what goes wrong is set per case.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <deque>
#include <functional>
#include <string>
#include <vector>
#include <openssl/sha.h>
#define SHA256 CryptoSha                                 // OpenSSL has a function of that name
class SHA256 {                                          // stands for the Crypto library
  SHA256_CTX c;
public:
  SHA256() { reset(); }
  void reset() { SHA256_Init(&c); }
  void update(const void* d, size_t n) { SHA256_Update(&c, d, n); }
  void finalize(uint8_t* h, size_t n) { uint8_t t[32]; SHA256_Final(t, &c); memcpy(h, t, n < 32 ? n : 32); }
};
#include LORAOTA
#include "../core/RepUpdate.h"
#include "../core/Delta.h"
#include "../core/UpSource.h"
#include "../core/Voice.h"
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
using namespace l2;
typedef std::vector<uint8_t> Bytes;

namespace l2 { void voiceHmac(const uint8_t*, int, const uint8_t*, int, uint8_t*) {} void voiceAes(const uint8_t*, const uint8_t*, uint8_t*) {} }   // of Voice.cpp only the time on air is used here

static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL update %d: %s\n", __LINE__, #x); fails++; } } while (0)
static Bytes sha(const Bytes& b) { Bytes h(32); SHA256 s; s.update(b.data(), b.size()); s.finalize(h.data(), 32); return h; }

struct Flash : OtaTarget {
  Bytes image, next, patch, head_new; uint32_t max_new = 2000000, max_place = 0, head = 0; bool booted = false; std::function<void()> on_boot;
  uint8_t platform() const override { return OTA_PLATFORM_NRF52; }
  uint32_t imageSize() override { return image.size(); }
  bool readImage(uint32_t o, uint8_t* d, size_t n) override { if (o + n > image.size()) return false; memcpy(d, &image[o], n); return true; }
  uint32_t maxNewSize() override { return max_new; }
  bool beginNew(uint32_t) override { next.clear(); head = 0; return true; }
  uint32_t maxInPlaceSize() override { return max_place; }
  bool beginInPlace(uint32_t, uint32_t) override { next.clear(); patch.clear(); head = 1024; return true; }
  uint32_t headSize() override { return head; }
  bool writePatch(const uint8_t* s, size_t n) override { patch.insert(patch.end(), s, s + n); return true; }
  bool readPatch(uint32_t o, uint8_t* d, size_t n) override { if (o + n > patch.size()) return false; memcpy(d, &patch[o], n); return true; }
  void commitInPlace(const uint8_t* h) override { memcpy(next.data(), h, head); boot(); }
  bool writeNew(const uint8_t* s, size_t n) override { next.insert(next.end(), s, s + n); return true; }
  bool finishNew() override { return true; }
  bool readNew(uint32_t o, uint8_t* d, size_t n) override { if (o + n > next.size()) return false; memcpy(d, &next[o], n); return true; }
  void abortNew() override { next.clear(); }
  void commit() override { boot(); }
  void boot() { image = next; booted = true; if (on_boot) on_boot(); }
};

struct Case {
  const char* name; int channel = 0; bool automatic = true; int loss = 0;
  int reach = 0;                                        // the first channel that gets through at all
  bool fsk = true, sack = true, enabled = true, wrong = false, place = false, low = false, deaf = false;
};

// time goes in steps of 5 ms; one channel at a time on each side
struct World : UpLink {
  uint32_t ms = 1000; Flash f; LoraOta* ota; RepUpdate up; const Case& c;
  UpChannel mine{}, his{}; uint32_t his_at = 0; int his_next = 0;   // 1 the side channel, 2 the mesh, 3 it starts anew
  std::deque<std::pair<uint32_t, Bytes>> to_him, to_me; uint32_t busy = 0, tag = 100, used = 0, limit = 300000, freed = 0, air_total = 0; int data = 0, sides = 0, eat = 0;
  bool low = false, gone = false; uint8_t me[32] = {1, 2, 3, 4, 5, 6, 7, 8}; bool power = true; uint32_t mesh_ms = 0;
  static bool powerOk(void* w) { return !((World*)w)->low; }
  void boot() {
    delete ota; ota = new LoraOta(&f); ota->setIdent("v1.19.0-r11 24 Dec 2026 eed5246|Test_repeater"); ota->setEnabled(c.enabled); ota->setFskSupported(c.fsk); ota->setPowerCheck(powerOk, this); his = UpChannel();
  }
  explicit World(const Case& k) : ota(nullptr), c(k) { boot(); }
  ~World() { delete ota; }
  static bool same(const UpChannel& a, const UpChannel& b) { return a.khz == b.khz && a.bw == b.bw && a.sf == b.sf; }
  int number(const UpChannel& x) { for (int i = 0; i < UP_CHANNELS; i++) if (same(x, upChannel(i, 869618))) return i; return 99; }
  bool through(const UpChannel& x) { return !gone && !(x.khz && number(x) < c.reach) && rand() % 100 >= c.loss; }
  int row = 0; std::vector<int> rows;                    // pieces in each window
  uint32_t ask(const uint8_t* r, int n) override {
    if (to_him.size() > 4) return 0;
    uint32_t air = mine.khz ? upAirUs(mine, n) / 1000 + 1 : 500;
    if (busy < ms) busy = ms;
    busy += air; air_total += air;
    Bytes b(4); tag++; memcpy(b.data(), &tag, 4); b.insert(b.end(), r, r + n);
    int pad = (16 - (int)b.size() % 16) % 16; b.resize(b.size() + pad);
    if (r[1] == OTA_OP_DATA) { data++; row++; } else if (row) { rows.push_back(row); row = 0; }
    to_him.push_back({busy, b});
    return tag;
  }
  bool side(const UpChannel* x) override { to_him.clear(); mine = x ? *x : UpChannel(); if (x) sides++; return true; }
  uint32_t airWait(uint32_t need) override { if (used + need <= limit) return 0; return 3600000 - (ms - freed); }
  void airUsed(uint32_t a) override { used += a; }
  uint32_t airHour() override { return limit; }
  // a repeater from before SACK: takes only the piece it waits for, and has padding where the kept ones are said
  int handle(const uint8_t* r, int n, uint8_t* out) {
    if (!c.sack && r[1] == OTA_OP_DATA) {
      uint8_t q[2] = {0x40, OTA_OP_STATUS}, s[200];
      if (ota->handleRequest(me, true, q, 2, s, ms) < 5 || r[2] != s[3] || r[3] != s[4]) return 0;
    }
    int k = ota->handleRequest(me, true, r, n, out, ms);
    if (!c.sack && r[1] == OTA_OP_STATUS && k > 13) memset(out + 13, 0xA5, k - 13);
    return k;
  }
  void run() {
    ms += 5;
    if (ms - freed >= 3600000) { freed = ms; used = 0; }
    if (!mine.khz) mesh_ms += 5;
    ota->checkTimeout(ms); act();
    if (his_next && (int32_t)(ms - his_at) >= 0) {
      int n = his_next; his_next = 0;
      if (n == 1) { const OtaRadioParams& p = ota->sideRadio(); his.khz = (uint32_t)(p.freq * 1000 + .5f); his.bw = (uint32_t)(p.bw * 1000 + .5f); his.sf = p.sf; his.cr = p.cr; }
      else if (n == 2) his = UpChannel();
      else { ota->commit(); if (f.booted) { f.booted = false; boot(); } act(); }
    }
    while (!to_him.empty() && to_him.front().first <= ms) {
      Bytes b = to_him.front().second; to_him.pop_front();
      if (!same(mine, his) || !through(mine) || c.deaf) continue;
      uint8_t out[200]; int n = handle(b.data() + 4, b.size() - 4, out); act();
      if (!n || !through(mine)) continue;
      Bytes r(b.begin(), b.begin() + 4); r.insert(r.end(), out, out + n); r.resize((r.size() + 15) / 16 * 16);
      if (eat) { eat--; continue; }
      to_me.push_back({ms + (mine.khz ? 20 : 700), r});
    }
    while (!to_me.empty() && to_me.front().first <= ms) {
      Bytes r = to_me.front().second; to_me.pop_front(); uint32_t t; memcpy(&t, r.data(), 4);
      if (same(mine, his) || his_next) up.reply(t, r.data() + 4, r.size() - 4);
    }
    up.step(ms, *this);
  }
  void act() {
    switch (ota->takeAction()) {
      case LoraOta::ACT_SIDE_RADIO: his_next = 1; his_at = ms + 2500; break;
      case LoraOta::ACT_RESTORE_RADIO: his_next = 2; his_at = ms + 500; break;
      case LoraOta::ACT_COMMIT: his_next = 3; his_at = ms + 10000; break;
      default: break;
    }
  }
};

static Bytes img_old, img_new, delta;
static UpPackage package() {
  UpPackage p{}; memcpy(p.magic, "L2UP", 4); p.version = 1; p.platform = 1; p.old_size = img_old.size(); p.new_size = img_new.size(); p.patch_size = delta.size();
  memcpy(p.old_sha, sha(img_old).data(), 32); memcpy(p.new_sha, sha(img_new).data(), 32); memcpy(p.patch_sha, sha(delta).data(), 32); strcpy(p.env, "Test_repeater"); return p;
}
struct End { RepUpdate::Phase ph; UpError err; int status, channel; bool resumable; bool updated; uint32_t secs; int data; uint32_t mesh; };
static End play(const Case& c, uint32_t limit_s = 40000, uint32_t hour_ms = 300000) {
  World w(c); w.f.image = c.wrong ? img_new : img_old; w.boot(); w.low = c.low; w.limit = hour_ms;
  if (c.place) { w.f.max_new = 1000; w.f.max_place = 2000000; }
  uint32_t t0 = w.ms;
  w.up.start(w.ms, package(), delta.data(), c.place, 869618, c.channel, c.automatic, c.fsk, c.sack);
  while (w.up.runs() && w.ms - t0 < limit_s * 1000) w.run();
  End e{w.up.phase(), w.up.error(), w.up.status(), w.up.channel(), w.up.resumable(), w.f.image == img_new && !c.wrong, (w.ms - t0) / 1000, w.data, w.mesh_ms / 1000};
  CHECK(!w.up.runs()); CHECK(!w.mine.khz);              // always back on the mesh
  printf("  %-34s %s %d/%d channel %d, %u s, %d packets\n", c.name, e.ph == RepUpdate::DONE ? "done" : "failed", e.err, e.status, e.channel, e.secs, e.data);
  return e;
}
static void until(World& w, std::function<bool()> f, uint32_t secs) { uint32_t t = w.ms; while (!f() && w.ms - t < secs * 1000) w.run(); CHECK(f()); }

// ---------------------------------------------------------------- our releases, and the phone that hands a package over

static void releases() {
  const char* refs = R"([{"ref":"refs/tags/repeaters-v1.18.0-n3","url":"https://x/refs/tags/repeaters-v1.18.0-n3"},{"ref":"refs/tags/repeaters-v1.19.0-r10"},{"ref":"refs/tags/repeaters-v1.19.0-r9"},{"ref":"refs/tags/repeaters-v1.18.0-r4"},{"ref":"refs/tags/bootloader-v7"}])";
  std::vector<std::string> t = releaseTags(refs, strlen(refs));
  CHECK(t.size() == 4 && t[0] == "repeaters-v1.19.0-r10" && t[1] == "repeaters-v1.19.0-r9" && t[2] == "repeaters-v1.18.0-r4" && t[3] == "repeaters-v1.18.0-n3");
  CHECK(releaseTags("", 0).empty() && releaseTags("{\"message\":\"Not Found\"}", 23).empty() && releaseTags(refs, 36).empty());
  CHECK(releaseTagOf("v1.19.0-r10-c445ba4 24 Dec 2026|Xiao") == "repeaters-v1.19.0-r10"); CHECK(releaseTagOf("v1.19.0-r10 24 Dec 2026 c445ba4|Xiao") == "repeaters-v1.19.0-r10"); CHECK(releaseTagOf("dev|x").empty());
  std::string a(64, 'a'), b(64, 'B');
  std::string m = "{\n \"files\": [ {\"env\": \"One\", \"version\": \"v1\", \"file\": \"One-v1.bin\", \"size\": 1207440, \"sha256\": \"" + a + "\", \"dfu_size\": 5, \"title\": \"a {\\\"b\\\"} }\", \"x\": null },"
    "{\"env\":\"Two\",\"none\":true,\"file\":\"Two.bin\",\"size\":77,\"sha256\":\"" + b + "\"},{\"env\":\"Bad\",\"file\":\"../x\",\"size\":1,\"sha256\":\"" + a + "\"},{\"env\":\"Usb\",\"dfu\":\"u.zip\"} ] }";
  ReleaseFile f; uint8_t h[32]; memset(h, 0xBB, 32);
  CHECK(releaseFile(m.data(), m.size(), nullptr, "One", f) && f.file == "One-v1.bin" && f.size == 1207440 && f.sha[31] == 0xAA);
  CHECK(releaseFile(m.data(), m.size(), h, nullptr, f) && f.env == "Two" && f.size == 77);
  CHECK(!releaseFile(m.data(), m.size(), nullptr, "Bad", f) && !releaseFile(m.data(), m.size(), nullptr, "Usb", f) && !releaseFile(m.data(), m.size(), nullptr, "on", f));
  for (size_t n = 0; n < m.size(); n++) releaseFile(m.data(), n, nullptr, "Three", f);
}

struct TestPhone : UpPhone {
  Bytes kept; bool full = false; int out = 0;
  uint8_t* take(size_t n) override { out++; return (uint8_t*)malloc(n); }
  void give(uint8_t* p) override { out--; free(p); }
  void sha256(const uint8_t* d, size_t n, uint8_t o[32]) override { SHA256 s; s.update(d, n); s.finalize(o, 32); }
  bool keep(const uint8_t* f, size_t n) override { if (full) return false; kept.assign(f, f + n); return true; }
  uint8_t r[200]; int n = 0;
  int go(uint32_t ms, Bytes f) { n = frame(ms, f.data(), f.size(), r); return n > 1 ? r[1] : -1; }
  int bring(uint32_t ms, const Bytes& file, int step) {
    uint32_t s = file.size();
    if (int e = go(ms, {PF_BEGIN, (uint8_t)s, (uint8_t)(s >> 8), (uint8_t)(s >> 16), 0})) return e;
    for (uint32_t i = 0; i < s; i += step) { Bytes d = {PF_DATA, (uint8_t)i, (uint8_t)(i >> 8), (uint8_t)(i >> 16), 0}; d.insert(d.end(), file.begin() + i, file.begin() + std::min<uint32_t>(s, i + step)); if (int e = go(ms, d)) return e; }
    return go(ms, {PF_END});
  }
};
static void phone() {
  TestPhone p; const char* note; UpPackage k = package();
  Bytes file((uint8_t*)&k, (uint8_t*)&k + sizeof(k)); file.insert(file.end(), delta.begin(), delta.end());
  CHECK(!p.known()); CHECK(p.go(0, {PF_CAPS}) == 0 && p.n == 3 && p.r[2] == 1 && p.known()); CHECK(p.go(0, {99}) == -1 && !p.n);
  CHECK(p.go(0, {PF_POLL}) == 0 && p.n == 3 && !p.r[2]);
  CHECK(p.bring(0, file, 170) == PS_OK && p.kept == file && p.state(0, note) == 0 && !p.out);     // for later, nobody asked
  { Bytes bad = file; bad[2000] ^= 1; CHECK(p.bring(0, bad, 100) == PS_BROKEN); CHECK(p.go(0, {PF_BEGIN, 1, 0, 0, 0x7F}) == PS_BAD); CHECK(p.go(0, {PF_BEGIN, 1}) == PS_BAD); CHECK(p.go(0, {PF_DATA, 0, 0, 0, 0, 1}) == PS_BAD); CHECK(p.go(0, {PF_END}) == PS_BAD); CHECK(!p.out); }
  { CHECK(p.go(0, {PF_BEGIN, 0, 8, 0, 0}) == 0); CHECK(p.go(0, {PF_DATA, 0, 0, 0, 0, 7, 7}) == 0 && p.r[2] == 2); CHECK(p.go(0, {PF_DATA, 0, 0, 0, 0, 7, 7}) == PS_OFFSET && p.r[2] == 2); CHECK(p.loading()); p.gone(); CHECK(!p.loading() && !p.known() && !p.out); }
  UpWish w{}; memset(w.key, 7, 6); memcpy(w.info.sha, k.old_sha, 32); w.info.platform = 1; strcpy(w.info.ident, "v1.19.0-r10|Xiao_nrf52_repeater"); strcpy(w.name, "Копитото");
  p.want(1000, w); uint8_t q[200]; int n = p.wanted(q); CHECK(n == 1 + 6 + 1 + 32 + 32 + 1 + 17 && q[0] == 1 && q[7] == 1 && !memcmp(q + 8, k.old_sha, 32) && !strcmp((char*)q + 40, w.info.ident));
  CHECK(p.go(1500, {PF_POLL}) == 0 && p.n == n + 2 && !memcmp(p.r + 2, q, n));
  CHECK(p.go(2000, {PF_PROGRESS, 0xF4, 1}) == 0 && p.state(2000, note) == 300); CHECK(p.state(61000, note) == 300);
  CHECK(p.bring(61000, file, 170) == PS_OK && p.state(61000, note) == 1001 && !memcmp(&p.got(), &k, sizeof(k))); CHECK(p.wanted(q) == 1 && !q[0]);
  p.want(0, w); CHECK(p.state(20001, note) == -1 && !strcmp(note, "Телефонът не отговори")); CHECK(p.go(20002, {PF_PROGRESS, 1, 0}) == PS_BAD);
  p.want(0, w); p.go(10, {PF_FAIL, UN_NEWEST}); CHECK(p.state(10, note) == 1002); p.want(0, w); p.go(10, {PF_FAIL, 200}); CHECK(p.state(10, note) == -1);
  p.want(0, w); p.full = true; CHECK(p.bring(0, file, 170) == PS_SPACE && p.state(0, note) == -1); p.full = false;
  { UpWish o = w; o.info.sha[0] ^= 1; p.want(0, o); CHECK(p.bring(0, file, 170) == PS_OK && p.state(0, note) == 1000); p.full = true; CHECK(p.bring(0, file, 170) == PS_SPACE && p.state(0, note) == 1000); p.full = false; p.cancel(); }   // another package comes first, or has no room
  p.want(0, w); p.go(0, {PF_BEGIN, 0, 8, 0, 0}); CHECK(p.state(60001, note) == -1 && !p.out);
  w.list = true; memset(w.name, 'x', 32); memset(w.info.ident, 'y', 60); memset(w.tag, 'z', 23); p.want(0, w); CHECK(p.wanted(q) + 2 <= UP_FRAME_MAX && q[0] == 3);
  p.go(0, {PF_VERSIONS, 1, 'v', '3', '\n', 'v', '2', '\n'}); CHECK(p.state(0, note) < 1000); p.go(0, {PF_VERSIONS, 2, 'v', '1'}); CHECK(p.state(0, note) == 1001 && p.versions().size() == 3 && p.versions()[2] == "v1");
  for (int i = 0; i < 20000; i++) { Bytes f(rand() % 180); for (auto& x : f) x = rand(); if (!f.empty()) f[0] %= 9; p.go(i, f); if (i % 50 == 0) p.want(i, w); CHECK(p.n <= UP_FRAME_MAX); }
  p.gone(); CHECK(!p.out);
}
static void budget() {
  VoiceBudget b; CHECK(!b.until(1000, 5000)); b.add(1000, 290000); CHECK(!b.until(2000, 9000)); uint32_t w = b.until(2000, 11000); CHECK(w == 3600000 - 2000 && b.left(2000 + w) == 300000);
  VoiceBudget c; for (uint32_t t = 0; t < 12; t++) c.add(t * 300000 + 5, 25000); uint32_t ms = 11 * 300000 + 10; CHECK(!c.left(ms)); for (uint32_t a : {1000u, 25000u, 26000u, 300000u, 900000u}) { VoiceBudget d = c; uint32_t x = d.until(ms, a); CHECK(x && d.left(ms + x) >= std::min(a, 300000u)); VoiceBudget e = c; CHECK(e.left(ms + x - 1) < a); }
}

int main() {
  srand(7);
  // images like firmware: code that moved a little, new parts, changed addresses
  img_old.resize(180000); for (size_t i = 0; i < img_old.size(); i++) img_old[i] = i % 7 < 3 ? (uint8_t)(i / 64) : (uint8_t)(rand() % 40);
  img_new.assign(img_old.begin(), img_old.begin() + 60000);
  for (int i = 0; i < 6000; i++) img_new.push_back(rand());
  img_new.insert(img_new.end(), img_old.begin() + 61000, img_old.end());
  for (size_t i = 70000; i < img_new.size(); i += 53) img_new[i] += 4;
  DeltaMem m{malloc, free}; delta.resize(400000);
  uint32_t n = deltaMake(img_old.data(), img_old.size(), img_new.data(), img_new.size(), delta.data(), delta.size(), m, nullptr, nullptr);
  CHECK(n > 6000 && n < 30000); delta.resize(n);
  CHECK(deltaCheck(img_old.data(), img_old.size(), img_new.data(), img_new.size(), delta.data(), n));
  { Bytes d = delta; int bad = 0; for (int i = 0; i < 200; i++) { d = delta; d[5 + rand() % (n - 5)] ^= 1 << rand() % 8; if (!deltaCheck(img_old.data(), img_old.size(), img_new.data(), img_new.size(), d.data(), n)) bad++; } CHECK(bad >= 150); }   // some bits only choose between equal copies
  { Bytes e(1), out(100); CHECK(deltaMake(e.data(), 0, img_new.data(), 60, out.data(), 100, m, nullptr, nullptr) > 60); CHECK(!deltaMake(img_old.data(), 1000, img_new.data() + 60000, 5000, out.data(), 100, m, nullptr, nullptr));
    CHECK(!deltaMake(img_old.data(), img_old.size(), img_new.data(), img_new.size(), delta.data(), delta.size(), m, [](void*, int) { return false; }, nullptr));
    deltaMake(img_old.data(), img_old.size(), img_new.data(), img_new.size(), delta.data(), delta.size(), m, nullptr, nullptr); }
  { UpPackage p = package(); CHECK(upPackageOk(p)); memset(p.name, 'x', sizeof(p.name)); CHECK(!upPackageOk(p)); }

  releases(); phone(); budget();

  // the choice of the channel
  CHECK(upPick(869618, -60, true) == 0); CHECK(upPick(869618, -60, false) == 4); CHECK(upPick(869618, -130, true) == 6);
  CHECK(upSlower(0, 869618, true) > 1); CHECK(upSlower(6, 869618, true) == -1);
  for (int i = 0; i < UP_CHANNELS; i++) { UpChannel a = upChannel(i, 869618); CHECK(a.khz - a.bw / 2000 >= 869400 && a.khz + a.bw / 2000 <= 869650); }

  End e;
  for (int i = 0; i < UP_CHANNELS; i++) { Case c{"every channel"}; c.channel = i; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated && e.channel == i); }
  { Case c{"10 % lost"}; c.loss = 10; c.channel = 4; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated); }
  { int done = 0; for (int i = 0; i < 12; i++) { Case c{"30 % lost"}; c.loss = 30; c.channel = 5; e = play(c); if (e.ph == RepUpdate::DONE) { done++; CHECK(e.updated); } else CHECK(e.resumable || e.err == UE_AFTER || e.err == UE_REFUSED); } CHECK(done >= 9); }
  { Case c{"GFSK does not reach"}; c.reach = 3; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated && e.channel >= 3); }
  { Case c{"only the farthest reaches"}; c.reach = 6; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated && e.channel == 6); }
  { Case c{"nothing reaches"}; c.reach = 99; e = play(c); CHECK(e.ph == RepUpdate::FAILED && e.resumable && !e.updated); }
  { Case c{"his own choice does not reach"}; c.reach = 3; c.automatic = false; e = play(c); CHECK(e.ph == RepUpdate::FAILED && e.err == UE_NO_SIDE && e.resumable && e.channel == 0); }
  { Case c{"a repeater without GFSK"}; c.fsk = false; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated && e.channel >= 4); }
  { Case c{"the same, chosen by hand"}; c.fsk = false; c.automatic = false; e = play(c); CHECK(e.err == UE_REFUSED && e.status == 9); }
  { Case c{"updates are off"}; c.enabled = false; e = play(c); CHECK(e.err == UE_REFUSED && e.status == 12 && !e.resumable); }
  { Case c{"another version runs"}; c.wrong = true; e = play(c); CHECK(e.err == UE_REFUSED && e.status == 10); }
  { Case c{"it does not answer"}; c.deaf = true; e = play(c); CHECK(e.err == UE_NO_ANSWER && e.secs < 420); }
  { Case c{"a repeater that drops what is early"}; c.sack = false; c.channel = 4; c.loss = 10; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated); }
  { Case c{"every tenth is lost, only it again"}; c.channel = 5; c.loss = 10; int with = 0, without = 0; for (int i = 0; i < 5; i++) { c.sack = true; with += play(c).data; c.sack = false; without += play(c).data; } CHECK(with < without); }
  for (int at = 0; at < 12; at += 5) for (int eat = 0; eat < 4; eat += 2) {   // paused by an older version with pieces of 128 bytes; the answers to our BEGIN get lost
    Case c{"paused with smaller pieces"}; World w(c); w.f.image = img_old; w.boot(); UpPackage p = package(); uint8_t out[200];
    Bytes b = {0x40, OTA_OP_BEGIN}; auto n4 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back(v >> 8 * i); };
    n4(p.patch_size); n4(p.new_size); b.insert(b.end(), p.new_sha, p.new_sha + 32); b.insert(b.end(), p.old_sha, p.old_sha + 32); b.push_back(128); n4(0); n4(0); b.push_back(0); b.push_back(0); b.push_back(90); b.push_back(0); b.push_back(0);
    CHECK(w.ota->handleRequest(w.me, true, b.data(), b.size(), out, w.ms) == 3 && !out[1] && out[2] == 128);
    for (int i = 0; i < at; i++) { Bytes d = {0x40, OTA_OP_DATA, (uint8_t)i, 0}; d.insert(d.end(), delta.begin() + i * 128, delta.begin() + (i + 1) * 128); w.ota->handleRequest(w.me, true, d.data(), d.size(), out, w.ms); }
    uint8_t q[2] = {0x40, OTA_OP_PAUSE}; w.ota->handleRequest(w.me, true, q, 2, out, w.ms); w.ota->takeAction(); CHECK(w.ota->getState() == OTA_STATE_PAUSED);
    w.eat = eat; w.up.start(w.ms, p, delta.data(), false, 869618, 4, true, true, true); until(w, [&] { return !w.up.runs(); }, 2000);
    CHECK(w.up.phase() == RepUpdate::DONE && w.f.image == img_new); CHECK(w.data <= (int)(delta.size() / 128 + 3) - at); }
  for (int got = 0; got < 3; got += 2) for (int eat = 0; eat < 4; eat += 2) {   // it is at work with pieces from Bluetooth, too big for LoRa
    Case c{"at work with bigger pieces"}; World w(c); w.f.image = img_old; w.boot(); UpPackage p = package(); uint8_t out[200]; UpChannel x = upChannel(4, 869618);
    Bytes b = {0x40, OTA_OP_BEGIN}; auto n4 = [&](uint32_t v) { for (int i = 0; i < 4; i++) b.push_back(v >> 8 * i); };
    n4(p.patch_size); n4(p.new_size); b.insert(b.end(), p.new_sha, p.new_sha + 32); b.insert(b.end(), p.old_sha, p.old_sha + 32); b.push_back(200); n4(x.khz); n4(x.bw); b.push_back(x.sf); b.push_back(x.cr); b.push_back(90); b.push_back(0); b.push_back(0);
    w.ota->handleRequest(w.me, true, b.data(), b.size(), out, w.ms); CHECK(!out[1] && out[2] == 200);
    for (int i = 0; i < got; i++) { Bytes d = {0x40, OTA_OP_DATA, (uint8_t)i, 0}; d.insert(d.end(), delta.begin() + i * 200, delta.begin() + (i + 1) * 200); w.ota->handleRequest(w.me, true, d.data(), d.size(), out, w.ms); }
    w.act(); w.eat = eat; uint32_t t0 = w.ms; w.up.start(w.ms, p, delta.data(), false, 869618, 4, true, true, true); until(w, [&] { return !w.up.runs(); }, 2000);
    printf("  %-34s %d got, %d eaten, %u s\n", c.name, got, eat, (w.ms - t0) / 1000);
    CHECK(w.up.phase() == RepUpdate::DONE && w.f.image == img_new && w.up.channel() == 4 && w.ms - t0 < 300000); }
  { Case c{"a window over the hour"}; c.channel = 5; e = play(c, 40000, 4000); CHECK(e.ph == RepUpdate::DONE && e.updated); }
  { Case c{"in place"}; c.place = true; e = play(c); CHECK(e.ph == RepUpdate::DONE && e.updated); }
  { Case c{"too big for it"}; World w(c); w.f.image = img_old; w.f.max_new = 1000; w.up.start(w.ms, package(), delta.data(), false, 869618, 0, true, true, true); until(w, [&] { return !w.up.runs(); }, 100); CHECK(w.up.status() == 2); }
  { Case c{"little time on air"}; c.channel = 5; e = play(c, 40000, 12000); CHECK(e.ph == RepUpdate::DONE && e.updated && e.secs > 3600 && e.mesh > 3000); }
  { Case c{"weak battery"}; c.low = true; c.channel = 0; World w(c); w.f.image = img_old; w.boot(); w.low = true;
    w.up.start(w.ms, package(), delta.data(), false, 869618, 0, true, true, true); until(w, [&] { return !w.up.runs(); }, 1000);
    CHECK(w.up.status() == 14 && w.up.resumable()); w.low = false; int was = w.data; w.up.resume(w.ms); until(w, [&] { return !w.up.runs(); }, 1000);
    CHECK(w.up.phase() == RepUpdate::DONE && w.f.image == img_new && w.data == was); }
  { Case c{"pause, another channel, on"}; World w(c); w.f.image = img_old; w.boot(); w.up.start(w.ms, package(), delta.data(), false, 869618, 5, true, true, true);
    until(w, [&] { return w.up.sent() > 5000; }, 1000); w.up.pause(w.ms); until(w, [&] { return w.up.phase() == RepUpdate::PAUSED && !w.up.onSide(); }, 60);
    uint32_t at = w.up.sent(); for (int i = 0; i < 100 * 60 * 200; i++) w.run();   // 100 minutes: it is kept
    CHECK(w.up.phase() == RepUpdate::PAUSED && w.ota->getState() == OTA_STATE_PAUSED);
    w.up.setChannel(1, false); w.up.resume(w.ms); until(w, [&] { return w.up.phase() == RepUpdate::SEND; }, 60); CHECK(w.up.sent() >= at && w.up.channel() == 1);
    size_t had = w.rows.size(); CHECK(*std::max_element(w.rows.begin(), w.rows.end()) > RepUpdate::WINDOW); until(w, [&] { return w.rows.size() > had; }, 60); CHECK(w.rows[had] == RepUpdate::WINDOW);   // another channel starts small
    until(w, [&] { return !w.up.runs(); }, 1000); CHECK(w.up.phase() == RepUpdate::DONE && w.f.image == img_new); }
  for (int when = 0; when < 60; when += 3) {            // pause and stop at any moment
    Case c{"stop"}; World w(c); w.f.image = img_old; w.boot(); w.up.start(w.ms, package(), delta.data(), false, 869618, 1, true, true, true);
    for (int i = 0; i < when * 100; i++) w.run();
    if (when % 2) { w.up.pause(w.ms); until(w, [&] { return !w.up.canPause() && !w.up.onSide(); }, 400); if (w.up.phase() != RepUpdate::PAUSED) { CHECK(w.up.phase() == RepUpdate::RESTART || !w.up.runs()); continue; } }
    if (!w.up.canStop()) continue;
    w.up.stop(w.ms); until(w, [&] { return !w.up.runs(); }, 200); CHECK(w.up.error() == UE_STOPPED); CHECK(!w.mine.khz);
    for (int i = 0; i < 1000; i++) w.run();
    CHECK(w.ota->getState() == OTA_STATE_IDLE || w.ota->getState() == OTA_STATE_PAUSED); CHECK(w.f.image == img_old);
  }
  { Case c{"the repeater goes away and comes back"}; World w(c); w.f.image = img_old; w.boot(); w.up.start(w.ms, package(), delta.data(), false, 869618, 4, true, true, true);
    until(w, [&] { return w.up.sent() > 4000; }, 1000); w.gone = true; until(w, [&] { return !w.up.runs(); }, 1000); CHECK(w.up.resumable() && w.up.error() == UE_LOST);
    w.gone = false; uint32_t at = w.up.sent(); w.up.resume(w.ms); until(w, [&] { return w.up.phase() == RepUpdate::SEND; }, 100); CHECK(w.up.sent() >= at); until(w, [&] { return !w.up.runs(); }, 2000); CHECK(w.up.phase() == RepUpdate::DONE); }
  printf(fails ? "update: %d FAILED\n" : "update: all passed\n", fails);
  return fails != 0;
}
