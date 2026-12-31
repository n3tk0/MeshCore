// SPDX-License-Identifier: GPL-3.0-only
// Runs the real screens on a computer: draws them to PNG (via PPM), taps through them and tests the message log.
//   sim <folder for the pictures>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include "../core/App.h"
#include "../core/Menu.h"
#include "../core/Backup.h"
#include "../core/Learn.h"
#include "../core/Spare.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
using namespace l2;
static std::string OUT = "."; static int TEXT = 0;   // the size of the letters

struct MemFs : LogFs {
  std::map<std::string, std::string> f;
  long budget = -1;   // bytes still written before the "power cut"
  bool dead = false;
  long total = 8 << 20;
  void list(void (*cb)(const char*, void*), void* a) override { std::vector<std::string> n; for (auto& i : f) n.push_back(i.first); for (auto& i : n) cb(i.c_str(), a); }
  long size(const char* n) override { auto i = f.find(n); return i == f.end() ? -1 : (long)i->second.size(); }
  int read(const char* n, long o, uint8_t* b, int l) override {
    auto i = f.find(n);
    if (i == f.end() || o >= (long)i->second.size()) return 0;
    if (l > (long)i->second.size() - o) l = i->second.size() - o;
    memcpy(b, i->second.data() + o, l); return l;
  }
  bool append(const char* n, const uint8_t* b, int l) override {
    if (dead) return false;
    if (budget >= 0 && l > budget) { f[n].append((const char*)b, budget); dead = true; return false; }
    if (budget >= 0) budget -= l;
    f[n].append((const char*)b, l); return true;
  }
  bool rename(const char* a, const char* b) override { if (dead) return false; f[b] = f[a]; f.erase(a); return true; }
  void remove(const char* n) override { if (!dead) f.erase(n); }
  long freeBytes() override { long u = 0; for (auto& i : f) u += i.second.size(); return total - u; }
};

// the piece of the map around Aleko and Cherni vrah (sim/data, unpacked by run.sh)
struct MemList : ListFile {
  std::string s; bool full = false;
  bool open(bool anew) override { if (anew) s.clear(); return anew || !s.empty(); }
  bool get(uint32_t o, void* t, uint32_t n) override { if (o > s.size() || n > s.size() - o) return false; memcpy(t, s.data() + o, n); return true; }
  bool put(uint32_t o, const void* t, uint32_t n) override { if (full) return false; if (s.size() < o + n) s.resize(o + n); memcpy(&s[o], t, n); return true; }
  bool flush() override { return !full; }
};
struct FileMap : MapSource {
  FILE* f = nullptr; bool broken = false; long kb = 0;
  bool read(uint32_t o, void* t, uint32_t n) override { kb += n / 1024; return !broken && f && !fseek(f, o, SEEK_SET) && fread(t, 1, n, f) == n; }
};

static uint32_t NOW = 1798107720;   // 24 Dec 2026, 12:22 in Sofia
struct SimHost : Host {
  std::vector<Person> ppl; std::vector<std::string> sent; bool bt = true, phone = true, fail = false; int g = 2, bat = 82, saved = 0; bool on = true; Settings applied;
  bool clk = true; uint32_t now() override { return clk ? NOW : 0; }
  uint32_t clock_to = 0; void setClock(uint32_t u) override { clock_to = u; }
  int32_t tzOffset(uint32_t) override { return 7200; }
  int battery() override { return bat; }
  bool phoneConnected() override { return phone; }
  bool bluetoothOn() override { return bt; }
  void setBluetooth(bool o) override { bt = o; phone = false; }
  int wf = 0, wstops = 0, rxs = 0; int wifiBusy() override { return wf; } void wifiStop() override { wf = 0; wstops++; }
  int rxSaving() override { return rxs; } bool setRxSaving(int l) override { rxs = l; return true; }
  int gps() override { return g; }
  void setGps(bool o) override { g = o; }
  bool position(float& a, float& o) override { a = 42.6977f; o = 23.3219f; return g == 2; }
  int people(Person* o, int m) override { int n = 0; for (auto& p : ppl) if (n < m) o[n++] = p; return n; }
  bool send(const ConvKey&, uint32_t id, const char* t) override { sent.push_back(t); wait_id = id; return !fail; }
  int wait = -1, tries = 1; uint32_t wait_id = 0;
  int sending(uint32_t id, int& t) override { t = tries; return id == wait_id ? wait : -1; }
  size_t maxText(const ConvKey&) override { return 150; }
  bool canSend(const ConvKey& k) override { return k.kind != 'x'; }
  Learned words;
  void learn(const char* t) override { words.learn(t, [](const char* w) { return !strcmp(w, "после"); }); }
  int learned() override { return words.count(); }
  void forgetWords() override { words.clear(); }
  void suggest(const char* prev, const char* w, char o[3][32]) override { words.suggest(prev, w, o); if (o[0][0]) return; if (!strcmp(w, "По") || !strcmp(w, "по")) { strcpy(o[0], "после"); strcpy(o[1], "почти"); strcpy(o[2], "пожелавам"); } }
  std::vector<Near> near; int asked = 0;
  bool findNearby() override { asked++; return true; }
  int nearby(Near* o, int m) override { int n = 0; for (auto& x : near) if (n < m) o[n++] = x; return n; }
  uint32_t blePin() override { return 428689; }   // wide digits
  std::map<uint32_t, int> by; int heardBy(uint32_t id) override { auto i = by.find(id); return i == by.end() ? 0 : i->second; }
  bool publicKey(const ConvKey& k, char o[65]) override { for (int i = 0; i < 32; i++) sprintf(o + 2 * i, "%02x", k.kind ? k.id[i % 6] : i * 7); return true; }
  WebState ws; int installs = 0, wst = 0; const char* webStart() override { ws.st = 2; strcpy(ws.net, "Калин-2G"); strcpy(ws.addr, "192.168.1.23"); strcpy(ws.code, "417093"); return nullptr; } void webStop() override { ws = WebState(); wst++; } void web(WebState& s) override { s = ws; } const char* webInstall() override { installs++; return nullptr; }
  int us = 0; const char* usbDisk() override { us = 1; return nullptr; } int usbState() override { return us; } void usbEnd() override { us = 4; }
  std::vector<ReadyMap> rm; bool rm_ok = false; int gmap = 0; const char* gnote = ""; std::string got; const char* mapsLook() override { rm_ok = false; return nullptr; } bool mapsReady(std::vector<ReadyMap>& o) override { o = rm; return rm_ok; } const char* mapGet(const ReadyMap& m) override { got = m.file; gmap = 1; return nullptr; } int mapGetting(const char*& n) override { n = gnote; return gmap; } void mapStop() override { gmap = 0; }
  uint32_t airtime(int n) override { return 10 * n; } bool refr = true; bool rxRefresh() override { return refr; } void setRxRefresh(bool o) override { refr = o; }
  std::string talk; int stops = 0; const char* no_talk = nullptr;
  const char* talkStart(const ConvKey& k) override { if (!no_talk) talk = std::string(1, k.kind) + std::to_string(k.id[0]); return no_talk; }
  void talkStop() override { stops++; }
  int talkLeft() override { return 700; }
  std::string name = "Калин"; Radio rd{869.618f, 62.5f, 8, 8, 22}; bool tx = true, place = false, autoadd = true; int adverts = 0;
  std::vector<Person> fnd; std::map<int, std::string> chans; MemFs bfs; BatLog blog{bfs};
  const char* nodeName() override { return name.c_str(); }
  void setNodeName(const char* s) override { name = s; }
  Radio radio() override { return rd; }
  // 0.24b
  std::map<int, int> rooms; std::vector<std::string> cots; std::vector<std::vector<uint8_t>> wheres; std::string cov_file; std::map<std::string, std::string> files; Heights hills; bool hilly = false; int tak_stops = 0, subs = 0; std::string room_pw;
  std::string contactName(const ConvKey& k) override { for (auto& p : ppl) if (p.key == k) return p.name; return ""; }
  bool sendWhere(const ConvKey&, const uint8_t* d, int n) override { wheres.push_back({d, d + n}); return true; }
  void takSend(const std::vector<std::string>& e) override { cots = e; }
  void takStop() override { tak_stops++; }
  int takState(const char*&) override { return 2; }
    const char* repSubscribe(const ConvKey&) override { subs++; return nullptr; }
  int room(const ConvKey& k) override { for (auto& p : ppl) if (p.key == k && p.type == 3) return rooms.count(k.id[0]) ? rooms[k.id[0]] : 1; return 0; }
  const char* roomLogin(const ConvKey& k, const char* pw) override { if (pw) room_pw = pw; rooms[k.id[0]] = 3; return nullptr; }
  bool covAppend(const std::string& l) override { if (!card) return false; cov_file += l; return true; }
  bool saveFile(const char* n, const void* p, size_t s) override { files[n] = std::string((const char*)p, s); return true; }
  int loadFile(const char* n, void* p, size_t max) override { auto i = files.find(n); if (i == files.end()) return 0; size_t l = std::min(max, i->second.size()); memcpy(p, i->second.data(), l); return l; }
  uint8_t news = 0; int new_keys = 0; uint8_t startNews() override { return news; } void newKey() override { new_keys++; tx = true; }
  float height(double a, double o) override { return hilly ? hills.at(a, o) : NO_HEIGHT; }
  std::string region_ = ""; const char* region() override { return region_.c_str(); } void setRegion(const char* n) override { region_ = n; }
  int maxPower() override { return 22; }
  const char* setRadio(const Radio& r) override { rd = r; return nullptr; }
  bool txOn() override { return tx; }
  void setTx(bool o) override { tx = o; }
  bool advert(bool) override { adverts++; return tx; }
  bool sharePlace() override { return place; }
  void setSharePlace(bool o) override { place = o; }
  bool autoAdd() override { return autoadd; }
  void setAutoAdd(bool o) override { autoadd = o; }
  int found(Person* o, int m) override { int n = 0; for (auto& p : fnd) if (n < m) o[n++] = p; return m ? n : (int)fnd.size(); }
  bool addFound(const ConvKey& k) override { for (size_t i = 0; i < fnd.size(); i++) if (fnd[i].key == k) { ppl.push_back(fnd[i]); fnd.erase(fnd.begin() + i); return true; } return false; }
  bool removeContact(const ConvKey& k) override { for (size_t i = 0; i < ppl.size(); i++) if (ppl[i].key == k) { ppl.erase(ppl.begin() + i); return true; } return false; }
  void forgetPath(const ConvKey& k) override { for (auto& p : ppl) if (p.key == k) p.hops = 0xFF; }
  const char* addChannel(const char*, const char* k, ConvKey& o) override { if (*k && strlen(k) < 32) return "Ключът е 32 знака 0-9 и A-F"; o = ConvKey{}; o.kind = 'c'; o.id[0] = 50 + chans.size(); chans[o.id[0]] = *k ? k : "8B3387E9C5CDEA6AC9E5EDBAA115CD72"; return nullptr; }
  bool channelKeyText(const ConvKey& k, char o[65]) override { auto i = chans.find(k.id[0]); if (k.kind != 'c' || i == chans.end()) return false; strcpy(o, i->second.c_str()); return true; }
  bool removeChannel(const ConvKey& k) override { return chans.erase(k.id[0]); }
  int cell = 3980, offs = 0; bool usb = false; bool powered() override { return usb; } void powerOff() override { offs++; }
  int batteryMv() override { return cell * (1000 + applied.bat_adj) / 1000; }
  void setFav(const ConvKey& k, bool o) override { for (auto& p : ppl) if (p.key == k) p.fav = o; }
  void setTrusted(const ConvKey& k, bool o) override { for (auto& p : ppl) if (p.key == k) p.trusted = o; }
  std::vector<Hidden> hid; bool rep = false; std::vector<int> beeps;
  bool block(const ConvKey& k) override { for (auto& p : ppl) if (p.key == k) { Hidden h{}; h.kind = 'p'; h.slot = 0; strcpy(h.name, p.name); hid.push_back(h); removeContact(k); return true; } return false; }
  bool hideName(const char* n) override { Hidden h{}; h.kind = 's'; h.slot = 1; strcpy(h.name, n); hid.push_back(h); return true; }
  int hidden(Hidden* o, int m) override { int n = 0; for (auto& h : hid) { if (n < m) o[n] = h; n++; } return n; }
  bool unhide(const Hidden& h) override { for (size_t i = 0; i < hid.size(); i++) if (!strcmp(hid[i].name, h.name)) { hid.erase(hid.begin() + i); return true; } return false; }
  bool repeatOn() override { return rep; }
  bool setRepeat(bool o) override { rep = o; return true; }
  void beep(int k) override { beeps.push_back(k); }
  int pr = 0, probes = 0; Probe prb{};
  const char* probe(const ConvKey&) override { pr = 1; probes++; return nullptr; }
  int probeResult(Probe& p) override { int r = pr; if (r == 2) p = prb; if (r >= 2) pr = 0; return r; }
  float noise_now = -112; void air(Air& a) override { a.noise = noise_now; a.tx_ms = 43000; a.window_s = 3600; a.sent = 41; a.received = 1307; a.errors = 12; }
  bool listening = false; int lv = 0;
  void airListen(bool o) override { listening = o; }
  int airLevel() override { lv++; return lv % 17 == 0 ? -78 : lv % 23 == 0 ? -91 : -112 + lv * 7 % 5; }
  int scan(float f) override { int d = (int)((f - 869.6f) * 10); return d == 0 ? -80 : abs(d) < 3 ? -98 : -114 + abs(d * 7) % 6; }
  const char* askTelemetry(const ConvKey&) override { return nullptr; }
  std::string pw, tried; std::vector<std::string> cmds; int stat = 0;
  bool repKnown(const ConvKey&) override { return !pw.empty(); }
  const char* repLogin(const ConvKey&, const char* p) override { tried = p ? p : pw; return nullptr; }
  const char* repStatus(const ConvKey&) override { stat++; return nullptr; }
  const char* repCommand(const ConvKey&, const char* c) override { cmds.push_back(c); return nullptr; }
  void repForget(const ConvKey&) override { pw.clear(); }
  FileMap src; MapFile mf; bool card = false; double lat = 42.6977, lon = 23.3219; int stay = 0; std::string places; std::map<std::string, std::string> gpx; std::string now_rec;
  void cardIn() { if (!src.f) src.f = fopen((OUT + "/vitosha.l2m").c_str(), "rb"); card = src.f && mf.open(&src); }
  bool bad_card = false; bool cardBad() override { return bad_card; }
  MapFile* map() override { return card ? &mf : nullptr; }
  size_t spareMemory() override { return 1400000; }
  FileMap gsrc; GarminMap gm; MemList names; std::string gopen; std::vector<std::string> imgs; uint32_t seen = 1; bool gin = false;      // the map made for Garmin
  GarminMap* garmin() override { return gin && gm.ok() ? &gm : nullptr; }
  uint32_t cardSeen() override { return card || gin ? seen : 0; }
  void garminFiles(std::vector<std::string>& o) override { o = imgs; } std::string own; void ownMap(const char* n) override { own = n; }
  int garminOpen(const char* n) override {
    gm.close(); gopen = n; if (gsrc.f) fclose(gsrc.f); gsrc.f = nullptr;
    if (!*n) return 0;
    if (!(gsrc.f = fopen((OUT + "/" + n).c_str(), "rb"))) return -1;
    fseek(gsrc.f, 0, SEEK_END); int w = gm.open(&gsrc, ftell(gsrc.f)); if (!w) gm.list(&names); return w;
  }
  bool fix(Fix& o) override { if (!g) return false; o.lat = lat; o.lon = lon; o.alt = 1810; o.sats = 11; o.live = g == 2; o.age_s = g == 2 ? 0 : 700; o.phone = g == 3; return true; }     // 1 an old place, 2 now, 3 the phone sent it
  void gpsStay(int o) override { stay = o; }
  void savePlaces(const void* p, size_t n) override { places.assign((const char*)p, n); }
  int loadPlaces(void* p, size_t m) override { m = std::min(m, places.size()); memcpy(p, places.data(), m); return (int)m; }
  bool trackStart() override { if (!card) return false; now_rec = "2026-12-24 12-22.gpx"; gpx[now_rec] = "<?xml version=\"1.0\"?>\n<gpx version=\"1.1\"><trk><trkseg>\n"; return true; }
  bool trackPoint(const Fix& f) override { if (now_rec.empty()) return false; char b[120]; snprintf(b, sizeof(b), "<trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.0f</ele></trkpt>\n", f.lat, f.lon, f.alt); gpx[now_rec] += b; return true; }
  void trackStop() override { if (!now_rec.empty()) gpx[now_rec] += "</trkseg></trk></gpx>\n"; now_rec.clear(); }
  void trackFiles(std::vector<std::string>& o) override { for (auto& i : gpx) o.insert(o.begin(), i.first); }
  int trackRead(const char* n, uint32_t o, char* t, int m) override { auto i = gpx.find(n); if (i == gpx.end() || o >= i->second.size()) return 0; m = std::min<int>(m, i->second.size() - o); memcpy(t, i->second.data() + o, m); return m; }
  const BatLog* batLog() override { return &blog; }
  uint32_t rnd = 12345; uint32_t random() override { return rnd = rnd * 1103515245 + 12345; }
  Health hw; void health(Health& o) override { o = hw; }
  Sky sk; int cold = 0; const Sky& sky() override { return sk; } void gpsRestart() override { cold++; } SatNews sn; int sl = 0; const char* satLook() override { sl++; sn.st = 1; return nullptr; } void satNews(SatNews& n) override { n = sn; }
  int ec = 0, lvl = 60; bool echo(bool o) override { ec = o ? 1 : 0; return hw.mic; }
  int echoPhase() override { return ec; }
  int level() override { return lvl; }
  bool deaf = false; bool bluetoothAsleep() override { return deaf; }
  Versions ver; void versions(Versions& v) override { v = ver; }
  int went_back = 0; const char* oldVersion() override { went_back++; return nullptr; }
  std::vector<Crash> cr; int crashes(Crash* o, int m) override { int n = 0; for (auto& c : cr) if (n < m) o[n++] = c; return n; }
  const char* crashesToCard() override { return card ? nullptr : "Няма карта"; }
  std::vector<std::string> cps; void copies(std::vector<std::string>& o) override { o = cps; }
  std::string jobs; int jv = 0; const char* jn = ""; const char* jobStart(Job j, const char* p, const char* f) override { jobs = std::to_string(j) + "|" + p + "|" + f; jv = 0; return nullptr; }
  int job(const char*& n) override { n = jn; return jv; }
  int heard = 0; bool rp = false; int lastSpeech() override { return heard; }
  bool replay(bool o) override { rp = o; return true; }
  bool replaying() override { return rp; }
  // a repeater that takes new firmware: every request is heard, step by step
  struct Link : UpLink {
    uint32_t tag = 1; uint8_t op = 0; bool on_side = false, mute = false; RepUpdate* u; UpPackage p{}; uint16_t next = 0; int state = 0; uint32_t wait = 0;
    uint32_t ask(const uint8_t* r, int n) override { op = r[1]; if (op == 3 && n > 4 && (r[2] | r[3] << 8) == next && !mute) next++; return ++tag; }
    bool side(const UpChannel* c) override { on_side = c; return true; }
    uint32_t airWait(uint32_t) override { return wait; }
    void airUsed(uint32_t) override {}
    void answer() {
      if (!op || op == 3 || mute) return;
      uint8_t b[128] = {op, 0}; int n = 16;
      if (op == 2) { b[2] = 160; state = 1; } else if (op == 4) { uint32_t got = std::min<uint32_t>(next * 160, p.patch_size); b[2] = state; b[3] = next; b[4] = next >> 8; memcpy(b + 5, &got, 4); n = 32; } else if (op == 7) state = 4; else if (op == 5) state = 2;
      else if (op == 1) { b[2] = 1; b[4] = 5; memcpy(b + 9, p.new_sha, 32); n = 100; }
      op = 0; u->reply(tag, b, n);
    }
  } link;
  RepUpdate run; std::vector<UpPackage> kept; std::vector<uint8_t> patch; int looks = 0, fv = 0; const char* fn = ""; UpWant want; UpFrom from = UF_WIFI; bool app = false, fetching = false; UpPackage ready{}; std::vector<WifiNet> nets; bool scanned = true; std::string wifi; std::map<int, std::string> cfg;
  const char* upLook(const ConvKey&) override { looks++; return nullptr; }
  void upKept(std::vector<UpPackage>& o) override { o = kept; }
  void upDrop(const UpPackage& p) override { for (size_t i = 0; i < kept.size(); i++) if (!memcmp(&kept[i], &p, sizeof(p))) { kept.erase(kept.begin() + i); return; } }
  bool upPhone() override { return app; }
  const char* upFetch(UpFrom f, const UpWant& w) override { want = w; from = f; fetching = true; fv = 0; fn = ""; return nullptr; }
  void upFetchStop() override { fetching = false; }
  int upFetching(const char*& n) override { n = fn; return fv; }
  bool upReady(UpPackage& p) override { p = ready; return true; }
  void upVersions(std::vector<std::string>& o) override { o = {"repeaters-v1.19.0-r11", "repeaters-v1.19.0-r10", "repeaters-v1.19.0-r9", "repeaters-v1.18.0-r5"}; }
  const char* upStart(const ConvKey&, const UpPackage& p, bool place, int ch, bool au, bool fast, bool sack) override { patch.assign(p.patch_size, 7); link = Link(); link.u = &run; link.p = p; run.start(sim_ms, p, patch.data(), place, 869618, ch, au, fast, sack); return nullptr; }
  RepUpdate& upRun() override { return run; }
  uint32_t sim_ms = 0;
  void step(App& a, uint32_t& t, uint32_t ms) { for (uint32_t e = t + ms; t < e;) { t += 20; sim_ms = t; run.step(t, link); link.answer(); a.tick(t); } }
  void wifiScan() override { scanned = false; }
  bool wifiNets(std::vector<WifiNet>& o) override { o = nets; return scanned; }
  bool wh = false;
  void wifiAdd(const char* n, const char* p, bool hid) override { wh = hid; wifi = std::string(n) + "|" + p; for (auto& x : nets) if (!strcmp(x.name, n)) x.known = true; }
  void wifiForget(const char* n) override { for (auto& x : nets) if (!strcmp(x.name, n)) x.known = false; }
  bool upKeepSettings(const ConvKey& k, const std::string& s) override { cfg[k.id[0]] = s; return true; }
  bool upSettings(const ConvKey& k, std::string& s) override { if (!cfg.count(k.id[0])) return false; s = cfg[k.id[0]]; return true; }
  void saveSettings(const Settings&) override { saved++; }
  void applySettings(const Settings& s) override { applied = s; }
  void screen(bool o) override { on = o; }
};

static int spins = 0;   // so that a wrong screen does not go round for ever
static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); fails++; } } while (0)

static ConvKey key(char k, int n) { ConvKey c{}; c.kind = k; c.id[0] = n; c.id[5] = n * 7; return c; }
static Msg msg(const char* t, uint32_t ago, bool out = false, uint8_t st = ST_NONE) { Msg m; m.text = t; m.ts = NOW - ago; m.out = out; m.state = st; return m; }

static void storeTests() {
  {   // what is written comes back
    MemFs fs; MsgStore a(fs); a.begin();
    int i = a.ensure(key('d', 1), "Иво");
    uint32_t id = a.add(i, msg("Здравей", 50));
    uint32_t o = a.add(i, msg("Тук съм", 40, true, ST_SENDING));
    CHECK(id && o > id);
    a.setState(key('d', 1), o, ST_DELIVERED);
    int c = a.ensure(key('c', 1), "Бургас");
    a.add(c, msg("Рая: хей", 30));
    CHECK(a.unreadTotal() == 2);
    a.markRead(i);
    MsgStore b(fs); b.begin();
    CHECK(b.count() == 2 && b.unreadTotal() == 1);
    int j = b.find(key('d', 1));
    CHECK(j >= 0 && !strcmp(b.at(j).name, "Иво"));
    auto& m = b.open(j);
    CHECK(m.size() == 2 && m[0].text == "Здравей" && m[1].out && m[1].state == ST_DELIVERED);
    CHECK(b.add(j, msg("нов", 1)) > o);
    CHECK(b.at(b.find(key('c', 1))).last_in.id == 0);   // no mention
  }
  {   // power cut at every byte: only the message being written may be lost, and writing goes on after it
    std::string base;
    MemFs ref; { MsgStore s(ref); s.begin(); int i = s.ensure(key('d', 1), "Иво"); for (int k = 0; k < 5; k++) s.add(i, msg("съобщение", 100 - k)); }
    long bytes = 0; for (auto& f : ref.f) bytes += f.second.size();
    for (long cut = 0; cut <= bytes; cut++) {
      MemFs fs; fs.budget = cut; int ok = 0;
      { MsgStore s(fs); s.begin(); int i = s.ensure(key('d', 1), "Иво"); for (int k = 0; k < 5; k++) if (s.add(i, msg("съобщение", 100 - k))) ok++; }
      fs.dead = false; fs.budget = -1;
      MsgStore s(fs); s.begin();
      int i = s.ensure(key('d', 1), "Иво"), n = s.open(i).size();
      if (n != ok) { CHECK(n == ok); printf("  cut %ld: stored %d, read %d\n", cut, ok, n); break; }
      s.add(i, msg("след това", 1));
      MsgStore t(fs); t.begin();
      auto& m = t.open(t.find(key('d', 1)));
      if (m.empty() || (int)m.size() != ok + 1 || m.back().text != "след това") { CHECK(!"lost after the cut"); printf("  cut %ld\n", cut); break; }
    }
  }
  {   // channels are trimmed, direct messages are not; a cut while trimming loses nothing
    MemFs fs; MsgStore s(fs); s.begin();
    int c = s.ensure(key('c', 1), "Канал"), d = s.ensure(key('d', 2), "Рая");
    for (int k = 0; k < 999; k++) { s.add(c, msg(("к" + std::to_string(k)).c_str(), 10)); s.add(d, msg("л", 10)); }
    std::string before = "";
    for (long cut = 0; cut < 20000; cut += 997) {
      MemFs f2 = fs; f2.budget = cut;
      { MsgStore x(f2); x.begin(); x.add(x.find(key('c', 1)), msg("к999", 1)); }
      f2.dead = false; f2.budget = -1;
      MsgStore x(f2); x.begin(); int i = x.find(key('c', 1));
      CHECK(i >= 0 && x.open(i).size() >= 499);
      CHECK(x.at(i).last.text == "к998" || x.at(i).last.text == "к999");
    }
    for (int k = 999; k < 1300; k++) { s.add(c, msg(("к" + std::to_string(k)).c_str(), 10)); s.add(d, msg("л", 10)); }
    CHECK(s.at(d).count == 1300);
    CHECK(s.at(c).count >= 500 && s.at(c).count < 1000);
    MsgStore t(fs); t.begin();
    CHECK(t.at(t.find(key('c', 1))).last.text == "к1299" && t.at(t.find(key('d', 2))).count == 1300);
    CHECK(t.at(t.find(key('c', 1))).unread == s.at(c).unread);
  }
  {   // read, then two of ours and three new ones in between: after trimming three are still new
    MemFs fs; MsgStore s(fs); s.begin(); int c = s.ensure(key('c', 1), "Канал");
    for (int k = 0; k < 990; k++) s.add(c, msg("старо", 10));
    s.markRead(c);
    for (int k = 0; k < 10; k++) s.add(c, msg(k % 3 == 1 ? "ново" : "мое", 10, k % 3 != 1));
    CHECK(s.at(c).count < 990 && s.at(c).unread == 3);
    MsgStore t(fs); t.begin(); CHECK(t.at(0).unread == 3);
  }
  {   // a chat without messages keeps its name when it is quiet, and an answer that comes late brings no file back
    MemFs fs; MsgStore s(fs); s.begin(); int c = s.ensure(key('c', 1), "Канал");
    s.setMuted(c, true); { MsgStore t(fs); t.begin(); CHECK(t.count() == 1 && t.at(0).muted && !strcmp(t.at(0).name, "Канал")); }
    s.ensure(key('c', 1), "Нов"); { MsgStore t(fs); t.begin(); CHECK(t.count() == 1 && t.at(0).muted && !strcmp(t.at(0).name, "Нов")); }
    uint32_t o = s.add(c, msg("тук", 10, true, ST_SENDING)); s.clear(c); s.setState(key('c', 1), o, ST_DELIVERED);
    { MsgStore t(fs); t.begin(); CHECK(t.count() == 1 && t.at(0).muted && !t.at(0).count && !strcmp(t.at(0).name, "Нов")); }
    s.setMuted(c, false); CHECK(fs.f.empty());
    o = s.add(c, msg("тук", 10, true, ST_SENDING)); s.clear(c); s.setState(key('c', 1), o, ST_DELIVERED); CHECK(fs.f.empty());
    s.setState(key('c', 1), 1, ST_FAILED); CHECK(fs.f.empty());
  }
  {   // of a long chat only the end is read; it is the same end, with its states, wherever the reading begins
    MemFs fs; MsgStore s(fs); s.begin(); int c = s.ensure(key('d', 1), "Иво"); std::string far; for (int k = 0; k < 60; k++) far += "Ч§";
    uint32_t last = 0;
    for (int k = 0; k < 3000; k++) { std::string x = std::to_string(k) + " " + (k % 2 ? far.substr(0, 4 * (k % 45)) : ""); uint32_t id = s.add(c, msg(x.c_str(), 10, k % 3 == 0, k % 3 ? ST_NONE : ST_SENDING)); if (k % 3 == 0) { s.setState(key('d', 1), id, k % 2 ? ST_DELIVERED : ST_FAILED); last = id; } }
    CHECK(fs.f.begin()->second.size() > 200 * 1024 && last);
    for (int pad = 0; pad < 40; pad++) {
      MsgStore t(fs); t.begin(); t.add(0, msg(std::string(pad % 7 + 1, 'x').c_str(), 5)); auto& m = t.open(0); bool ok = m.size() >= 500; int n = 3000 + pad;
      for (size_t i = 0; i < m.size() && ok; i++) { int k = n + 1 - (int)m.size() + i; if (k < 3000) ok = atoi(m[i].text.c_str()) == k && m[i].state == (k % 3 ? ST_NONE : k % 2 ? ST_DELIVERED : ST_FAILED); }
      CHECK(ok);
    }
    MemFs f2; MsgStore u(f2); u.begin(); int d = u.ensure(key('d', 1), "Иво"); for (int k = 0; k < 300; k++) u.add(d, msg("кратко", 10));       // few messages, a long file: all of them
    uint32_t id = u.at(d).last.id; for (int k = 0; k < 20000; k++) u.setState(key('d', 1), id, ST_SENT);
    MsgStore w(f2); w.begin(); CHECK(w.open(0).size() == 300 && w.open(0).back().state == ST_SENT);
  }
  {   // a ring whose middle is far off the screen, and letters taken from the end
    std::vector<uint16_t> p(320 * 240), q; Canvas c; c.attach(p.data(), 320, 240); c.fill(0, 0, 320, 240, 0); q = p;
    c.ring(3000000, -2500000, 400, 1, 0xFFFF); CHECK(p == q);
    c.ring(160, 100120, 100000, 1, 0xFFFF); CHECK(p[120 * 320 + 160] == 0xFFFF || p[119 * 320 + 160] == 0xFFFF);
    std::string w = "Връх €"; dropSign(w); CHECK(w == "Връх "); dropSign(w); dropSign(w); CHECK(w == "Връ");
  }
  {   // the quick drawing gives the same pixels as the plain rule, also half outside
    std::vector<uint16_t> p(64 * 64), q; Canvas c; c.attach(p.data(), 64, 64); srand(7);
    auto mix15 = [](uint16_t d, uint16_t s, int a) { int r = d >> 11, g = d >> 5 & 63, b = d & 31; r += ((s >> 11) - r) * a / 15; g += ((s >> 5 & 63) - g) * a / 15; b += ((s & 31) - b) * a / 15; return (uint16_t)(r << 11 | g << 5 | b); };
    int bad = 0;
    for (int n = 0; n < 4000; n++) {
      for (auto& v : p) v = rand();
      q = p;
      int x = rand() % 80 - 16, y = rand() % 80 - 16, w = rand() % 60 + 1, h = rand() % 60 + 1, r = rand() % 25; uint16_t k = rand();
      auto dot = [&](int i, int j, int a) { if (i >= 5 && i < 60 && j >= 3 && j < 62 && a > 0) q[j * 64 + i] = a >= 15 ? k : mix15(q[j * 64 + i], k, a); };
      c.clip(5, 3, 55, 59);
      if (n & 1) {
        c.round(x, y, w, h, r, k); r = std::min(r, std::min(w, h) / 2);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { int u = std::min(i, w - 1 - i), v = std::min(j, h - 1 - j); dot(x + i, y + j, u >= r || v >= r ? 15 : (int)((r + .5f - sqrtf((r - u - .5f) * (r - u - .5f) + (r - v - .5f) * (r - v - .5f))) * 15)); }
      } else {
        c.ring(x, y, r + 1, 1, k); int64_t o = r + 2;
        for (int j = 0; j < 64; j++) { int d = j - y, in = (r + 1) * (r + 1) - d * d, out = o * o - d * d; if (out <= 0) continue; int a = (int)sqrtf(out), b = in > 0 ? (int)sqrtf(in) : 0; for (int i = b; i < a; i++) { dot(x + i, j, 15); dot(x - i - 1, j, 15); } }
      }
      bad += p != q;
    }
    CHECK(!bad);
  }
  {   // full flash: the oldest go, the newest stay
    MemFs fs; fs.total = 300000; MsgStore s(fs); s.begin();
    int d = s.ensure(key('d', 1), "Иво"); int bad = 0;
    for (int k = 0; k < 6000; k++) if (!s.add(d, msg(("дълго съобщение номер " + std::to_string(k)).c_str(), 10))) bad++;
    CHECK(bad == 0); CHECK(fs.freeBytes() >= 0); CHECK(s.at(d).last.text == "дълго съобщение номер 5999");
  }
  {   // random damage never crashes
    srand(1);
    MemFs fs; { MsgStore s(fs); s.begin(); int i = s.ensure(key('d', 1), "Иво"); for (int k = 0; k < 40; k++) s.add(i, msg("съобщение", 100 - k)); }
    for (int r = 0; r < 500; r++) { MemFs g = fs; for (auto& f : g.f) for (int k = 0; k < 5; k++) f.second[rand() % f.second.size()] = rand(); MsgStore s(g); s.begin(); for (int i = 0; i < s.count(); i++) s.open(i); }
  }
}

static void wordTests() {
  Learned w; auto known = [](const char* s) { return !strcmp(s, "към"); };
  w.learn("Тръгваме към Рила, Калин! Към Рила утре", known);
  char o[3][32] = {}; w.suggest("към", "", o); CHECK(!strcmp(o[0], "рила")); CHECK(w.count() == 4);
  memset(o, 0, sizeof(o)); w.suggest("", "Ри", o); CHECK(!strcmp(o[0], "Рила") && !o[1][0]);
  memset(o, 0, sizeof(o)); w.suggest("рила", "", o); CHECK(!strcmp(o[0], "утре") && !o[1][0]);   // not across the comma
  Learned v; std::string s = w.save(); v.load(s.data(), s.size()); CHECK(v.save() == s);
  for (int i = 0; i < 3000; i++) w.learn(("дума" + std::string(i % 7, 'a') + std::string(1, 'b' + i % 20) + std::string(1, 'b' + i / 20 % 20) + " нещо").c_str(), known);
  CHECK(w.count() <= 300); CHECK(w.save().size() < 20000);
  srand(2); for (int i = 0; i < 300; i++) { std::string x = s; for (int k = 0; k < 4; k++) x[rand() % x.size()] = rand(); Learned y; y.load(x.data(), x.size()); memset(o, 0, sizeof(o)); y.suggest("към", "р", o); y.learn(x.c_str(), known); }
}
static std::vector<uint16_t> px(320 * 240);
static Canvas cv;
static void holdWake(App& a, uint32_t& t);
static bool mid = false;   // keep the movement
static std::map<std::string, std::string> cut_texts;   // texts of ours that end in "…"
static void shot(App& a, const char* name) {
  static int cut_on; cut_on = a.screen(); static const char* where; where = name; static bool up; up = a.set.rotation & 1;
  Canvas::on_cut = [](const char* s) { if (getenv("ALLCUT")) printf("CUT\t%d\t%d\t%s\t%s\t%s\n", Canvas::size, cut_on, up ? "up" : "ly", where, s); if (ownText(s) && !(cut_on == S_HOME && Canvas::size)) cut_texts[s] = std::string(up ? "upright " : "lying ") + where + " screen " + std::to_string(cut_on); };
  bool tall = a.set.rotation & 1;
  cv.attach(px.data(), tall ? 240 : 320, tall ? 320 : 240); cv.overflows = 0;
  if (!mid) { a.draw(cv); a.finishAnim(); cv.overflows = 0; }
  a.cuts = 0;
  // no text over another one, and none below the screen; what a box covers afterwards is gone
  struct Said { int x, y, w, h; std::string s; }; static std::vector<Said> said; said.clear();
  Canvas::on_text = [](int x, int y, int w, int h, const char* s) { if (w > 0) said.push_back({x, y, w, h, s}); };
  Canvas::on_box = [](int x, int y, int w, int h) { said.erase(std::remove_if(said.begin(), said.end(), [&](const Said& t) { int mx = t.x + t.w / 2, my = t.y + t.h / 2; return mx >= x && mx < x + w && my >= y && my < y + h && h > 4; }), said.end()); };
  a.draw(cv);
  Canvas::on_text = nullptr; Canvas::on_box = nullptr;
  if (a.screen() != S_MAP) for (size_t i = 0; i < said.size(); i++) {
    const Said& p = said[i]; if (p.y + p.h > cv.pixelRows() && !a.scrolls()) { printf("text below the screen: %s, %s '%s'\n", name, tall ? "upright" : "lying", p.s.c_str()); fails++; }
    for (size_t j = i + 1; j < said.size(); j++) { const Said& q = said[j];
      if (p.s != q.s && p.x + 2 < q.x + q.w && q.x + 2 < p.x + p.w && p.y + 1 < q.y + q.h && q.y + 1 < p.y + p.h && !(a.screen() == S_KEYS && std::min(p.s.size(), q.s.size()) <= 2 && p.h != q.h)) { printf("texts over each other: %s, %s '%s' and '%s' %d\n", name, tall ? "upright" : "lying", p.s.c_str(), q.s.c_str(), std::min(p.y + p.h - q.y, q.y + q.h - p.y)); fails++; } }
  }
  if (cv.overflows) { printf("text off the screen: %s, screen %d, %s '%s' (%d)\n", name, a.screen(), tall ? "upright" : "lying", a.draft(), cv.overflows); fails++; }
  if (a.cuts) { printf("a value is cut: %s, screen %d, %s\n", name, a.screen(), tall ? "upright" : "lying"); fails++; }
  if (a.screen() != S_KEYS && a.smallTargets()) printf("small buttons: %s on screen %d %s %d\n", name, a.screen(), tall ? "upright" : "lying", a.smallTargets());
  FILE* f = fopen((OUT + "/" + (tall ? "t" : "w") + (a.set.lang ? "e-" : "-") + name + ".ppm").c_str(), "wb");
  if (!f) { perror("ppm"); exit(1); }
  fprintf(f, "P6\n%d %d\n255\n", cv.w(), cv.pixelRows());
  for (int i = 0; i < cv.w() * cv.pixelRows(); i++) { uint16_t p = px[i]; uint8_t c[3] = {(uint8_t)((p >> 11) * 255 / 31), (uint8_t)((p >> 5 & 63) * 255 / 63), (uint8_t)((p & 31) * 255 / 31)}; fwrite(c, 1, 3, f); }
  fclose(f);
}
// a long text in a narrow place: moves from its beginning to its end and never leaves the place
static void tickerTests(App& a) {
  std::vector<uint16_t> p(320 * 60); Canvas c; c.attach(p.data(), 320, 60); const int was = Canvas::size; Canvas::size = 0;
  auto look = [&](uint32_t ms, const char* s) { std::fill(p.begin(), p.end(), 0xFFFF); bool on = a.testTicker(c, ms, F15, 50, s, 60); for (int i = 0; i < 320 * 60; i++) if (p[i] != 0xFFFF) CHECK(i % 320 >= 50 && i % 320 < 110); return on; };
  CHECK(!look(0, "Код")); const char* s = "Kod za telefona, dalag"; const uint32_t go = (Canvas::textW(F15, s) - 60) * 35;
  CHECK(look(0, s)); auto first = p; look(1000, s); CHECK(p == first); look(1500 + go / 2, s); CHECK(p != first); look(1500 + go + 100, s); auto last = p; CHECK(last != first); look(2800 + go, s); CHECK(p == last); look(3000 + go, s); CHECK(p == first);
  const uint8_t an = a.set.anim; a.set.anim = 2; look(0, s); CHECK(p == first); look(2900, s); CHECK(p == first); look(3100, s); CHECK(p == last); a.set.anim = an;
  // inside a list it stays in the list and leaves its clip; a text past the edge is still found there
  c.clip(0, 0, 100, 60); std::fill(p.begin(), p.end(), 0xFFFF); a.testTicker(c, 0, F15, 50, s, 60); for (int i = 0; i < 320 * 60; i++) if (p[i] != 0xFFFF) CHECK(i % 320 < 100); CHECK(!c.overflows); c.fill(0, 0, 320, 1, 0); CHECK(p[0] == p[99] && p[99] != p[100]);
  c.clip(0, 0, 316, 60); c.text(F15, 250, 0, s, 0); CHECK(c.overflows == 1);
  // only a whole word is shortened
  const uint8_t ln = a.set.lang; a.set.lang = 0; CHECK(a.testSide("2 км, север") == "2 км, С" && a.testSide("ул. северна") == "ул. северна" && a.testSide("северна, на изток") == "северна, на И"); a.set.lang = 1; CHECK(a.testSide("western st") == "western st" && a.testSide("the eastern way, east") == "the eastern way, E"); a.set.lang = ln;
  Canvas::size = was; shot(a, "x");
}
// presses a button; with large letters it may first have to be scrolled to
static bool press(App& a, uint32_t t, const char* l, const char* bg = nullptr) {
  auto one = [&] { return a.tapLabel(t, l) || (bg && a.tapLabel(t, bg)); };
  if (one()) return true;
  if (!a.set.text || !a.scrolls()) return false;
  for (int y = 0; y < 3000; y += 30) { a.scrollTo(y); shot(a, "x"); if (one()) return true; }
  return false;
}

// settings, radio, contacts, channels, colours, the battery graph: through the buttons, as a person would
template <class F> static void setup(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto reach = [&](const char* l) { for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l)) { tap(l); return; } } tap(l); };   // scrolls until it is there
  tap("Настройки"); shot(a, "x"); tap("Аз и хората"); shot(a, "61-device");
  tap("Име"); CHECK(a.screen() == S_KEYS && h.name == a.draft()); shot(a, "62-name"); a.touch(t += 100, false, 0, 0); for (int i = 0; i < 5; i++) { tap("Изтрий"); shot(a, "x"); } tap("123"); shot(a, "x"); type("77"); tap("Готово"); CHECK(h.name == "77" && a.screen() == S_GROUP); shot(a, "x"); h.name = "Калин";
  tap("Наоколо"); CHECK(h.adverts == 1); shot(a, "63-advert"); tap("Място в обявата ми"); CHECK(h.place); shot(a, "x"); a.scrollTo(99); shot(a, "x"); tap("Нови хора"); CHECK(!h.autoadd); h.autoadd = true; shot(a, "x");
  a.finishAnim(); tap("Назад"); shot(a, "x"); tap("Радио и региони"); CHECK(a.screen() == S_RADIO); shot(a, "64-radio");
  tap("Честота"); shot(a, "x"); for (int i = 0; i < 7; i++) { tap("Изтрий"); shot(a, "x"); } CHECK(!*a.draft()); type("99"); tap("Готово"); CHECK(a.screen() == S_KEYS); shot(a, "65-freq"); tap("Изтрий"); shot(a, "x"); tap("Изтрий"); shot(a, "x"); type("869,525"); tap("Готово"); CHECK(a.screen() == S_RADIO); shot(a, "66-radio-changed"); CHECK(h.rd.freq < 869.62f && h.rd.freq > 869.61f);
  tap("Запиши"); CHECK(a.screen() == S_ASK); shot(a, "67-radio-ask"); CHECK(h.rd.freq > 869.6f); tap("Да"); CHECK(h.rd.freq < 869.53f && a.screen() == S_RADIO); shot(a, "x"); h.rd.freq = 869.618f;
  a.go(S_COLOR); int was = a.set.color; for (int c = COLORS - 1; c >= 0; c--) { shot(a, "x"); tap(COLOR_NAMES[c]); CHECK(a.set.color == c); shot(a, ("68-color-" + std::to_string(c)).c_str()); }
  // the night has its own colour, or the one of the day
  a.set.color = 0; a.go(S_SETTINGS); shot(a, "x"); reach(tr("Екран и меню", a.set.lang)); shot(a, "x"); reach(tr("Цвят нощем", a.set.lang)); CHECK(a.screen() == S_COLOR); shot(a, "68-night-color"); tap(COLOR_NAMES[2]); CHECK(a.set.night_color == 3 && a.set.color == 0); shot(a, "x");
  a.set.theme = 2; a.go(S_HOME); shot(a, "69-night-home"); uint16_t own = px[0]; a.set.night_color = 0; a.changed(); shot(a, "x"); CHECK(px[0] != own); a.set.night_color = 3; a.set.theme = 0; a.go(S_COLOR); shot(a, "x"); tap("Като деня"); CHECK(a.set.night_color == 0);
  a.set.color = 2; a.go(S_HOME); shot(a, "69-blue-home"); a.set.theme = 2; a.set.color = 1; a.go(S_CHATS); shot(a, "69-green-dark"); a.set.theme = 0; a.set.color = was;
  // a person: found, added, looked at, deleted
  Person p{}; p.key = key('d', 30); strcpy(p.name, "Катя от Банско"); p.type = 1; p.hops = 0; p.heard = NOW - 30; h.fnd.push_back(p); p.key = key('d', 31); strcpy(p.name, "Вихрен"); p.type = 2; h.fnd.push_back(p);
  a.go(S_PEOPLE); shot(a, "70-people-new"); tap("Нови наоколо"); CHECK(a.screen() == S_FOUND); shot(a, "71-found"); size_t n = h.ppl.size(); tap("Катя от Банско"); CHECK(h.ppl.size() == n + 1 && a.screen() == S_FOUND); shot(a, "x"); a.go(S_PEOPLE); shot(a, "x"); reach("Катя от Банско"); CHECK(a.screen() == S_CHAT); shot(a, "x"); tap("Подробности"); CHECK(a.screen() == S_CONTACT); shot(a, "72-contact");
  reach(tr("Изтрий контакта", a.set.lang)); CHECK(a.screen() == S_ASK); shot(a, "73-contact-ask"); tap("Не"); CHECK(h.ppl.size() == n + 1 && a.screen() == S_CONTACT); shot(a, "x"); reach(tr("Изтрий контакта", a.set.lang)); shot(a, "x"); tap("Изтрий"); CHECK(h.ppl.size() == n); shot(a, "x"); h.fnd.clear();
  // channels: "#", then a private one with a new key; the messages, then the channel go
  a.go(S_CHATS); shot(a, "x"); tap("Ново съобщение"); shot(a, "x"); tap("Нов канал"); CHECK(a.screen() == S_KEYS); shot(a, "74-channel-name"); tap("123"); shot(a, "x"); type("5"); tap("Готово"); CHECK(a.screen() == S_KEYS && !*a.draft()); shot(a, "75-channel-key"); type("12"); tap("Готово"); CHECK(a.screen() == S_KEYS); shot(a, "x"); tap("Изтрий"); shot(a, "x"); tap("Изтрий"); shot(a, "x"); tap("Готово"); CHECK(a.screen() == S_CONTACT); shot(a, "76-channel-new"); CHECK(h.chans.size() == 1);
  int c = st.find(ConvKey{'c', {50, 0, 0, 0, 0, 0}}); CHECK(c >= 0); if (c < 0) return; st.add(c, msg("Рая: тест", 5)); a.changed(); shot(a, "x"); tap("Пиши"); CHECK(a.screen() == S_CHAT); shot(a, "x"); a.openChat(c, S_CHATS); shot(a, "x"); tap("Подробности"); CHECK(a.screen() == S_CONTACT); shot(a, "77-channel");
  reach("Изтрий съобщенията"); shot(a, "x"); tap("Изтрий"); CHECK(st.at(st.find(ConvKey{'c', {50, 0, 0, 0, 0, 0}})).count == 0); shot(a, "x"); a.openChat(st.find(ConvKey{'c', {50, 0, 0, 0, 0, 0}}), S_CHATS); shot(a, "x"); tap("Подробности"); shot(a, "x"); reach("Изтрий канала"); shot(a, "x"); tap("Изтрий"); CHECK(h.chans.empty() && st.find(ConvKey{'c', {50, 0, 0, 0, 0, 0}}) < 0); shot(a, "x");
  // a week of battery: down by the day, charged at night twice, one night switched off
  a.go(S_BATTERY); shot(a, "78-battery-empty"); float v = 78;
  for (uint32_t s = NOW - 7 * 86400; s <= NOW; s += 300) { uint32_t hr = (s + 7200) / 3600 % 24, d = (s + 7200) / 86400 % 3; if (d == 1 && hr < 7) continue; v += d == 0 && hr >= 1 && hr < 5 ? 1.7f : -.065f; if (v > 100) v = 100; if (v < 4) v = 4; h.blog.add(s, 3300 + (int)(v * 8.8f), (int)v); }
  h.bat = v; CHECK(h.blog.trend(NOW) < 0); a.changed(); shot(a, "79-battery-day"); tap("24 часа"); shot(a, "80-battery-3"); tap("3 дни"); shot(a, "81-battery-7"); a.set.theme = 2; a.changed(); shot(a, "81-battery-night"); a.set.theme = 0; a.changed(); shot(a, "x");
  { int x = cv.w() * 6 / 10, y = cv.pixelRows() / 2 + 20; a.touch(t += 100, true, x, y); a.touch(t += 20, true, x + 15, y + 2); a.touch(t += 20, false, x + 15, y); shot(a, "82-battery-finger"); }
  BatLog b2(h.bfs); b2.begin(); CHECK(b2.points().size() == h.blog.points().size() && b2.points().back().ts == h.blog.points().back().ts);
  h.bat = 82;
}

// message details, own answers, hiding, the link, the air, words
template <class F> static void extras(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto back = [&] { tap("Назад"); shot(a, "x"); };
  int ch = st.find(key('c', 1)), raya = st.find(key('d', 2));
  a.openChat(ch, S_CHATS); shot(a, "x"); tap("Рая: Хижата е отворена до 18 ч"); CHECK(a.screen() == S_MSG); shot(a, "83-message");
  reach("Отговори му"); CHECK(a.screen() == S_KEYS && !strcmp(a.draft(), "@[Рая] ")); shot(a, "84-reply"); back(); tap("Рая: Хижата е отворена до 18 ч"); shot(a, "x");
  reach("Препрати на друг"); CHECK(a.screen() == S_CHATS); shot(a, "85-forward"); tap("Рая"); CHECK(a.screen() == S_KEYS && !strcmp(a.draft(), "Хижата е отворена до 18 ч")); shot(a, "x"); tap("Прати"); CHECK(h.sent.back() == "Хижата е отворена до 18 ч"); shot(a, "x");
  CHECK(h.learned() >= 2); tap("Хижата е отворена до 18 ч"); CHECK(a.screen() == S_MSG); shot(a, "86-own-message"); tap("Прати пак"); CHECK(a.screen() == S_CHAT); shot(a, "x");
  a.openChat(raya, S_CHATS); shot(a, "x"); h.words.learn("тръгваме към хижата утре", [](const char*) { return false; }); tap("Пиши тук"); shot(a, "x"); h.words.learn("Q към", [](const char*) { return false; }); 
  a.openChat(ch, S_CHATS); shot(a, "x"); tap("Рая: Хижата е отворена до 18 ч"); shot(a, "x"); reach("Скрий този човек"); CHECK(a.screen() == S_ASK); shot(a, "87-hide-ask"); tap("Да"); CHECK(h.hid.size() == 1 && a.screen() == S_CHAT); shot(a, "x");
  tap("Подробности"); shot(a, "x"); reach("Нови съобщения"); CHECK(st.at(ch).muted); shot(a, "88-muted"); reach("Нови съобщения"); CHECK(!st.at(ch).muted);
  // settings of the messages
  a.go(S_SETTINGS); shot(a, "x"); reach("Звук и съобщения"); CHECK(a.screen() == S_GROUP); shot(a, "89-messages"); reach("Готови отговори"); CHECK(a.screen() == S_ANSWERS); shot(a, "90-answers"); tap("Идвам"); CHECK(a.screen() == S_KEYS); shot(a, "91-answer"); while (*a.draft() && ++spins < 3000) { tap("Изтрий"); shot(a, "x"); } tap("123"); shot(a, "x"); type("5"); tap("Готово"); CHECK(a.screen() == S_ANSWERS && !strcmp(a.set.ready[1], "5")); shot(a, "x"); tap("5"); shot(a, "x"); tap("Изтрий"); shot(a, "x"); tap("Готово"); CHECK(!a.set.ready[1][0]); shot(a, "x"); back();
  reach("Научени думи"); CHECK(a.screen() == S_ASK); shot(a, "x"); tap("Да"); CHECK(h.learned() == 0); shot(a, "x"); a.go(S_SETTINGS); shot(a, "x"); reach("Аз и хората"); reach("Скрити хора"); CHECK(a.screen() == S_HIDDEN); shot(a, "92-hidden"); tap("Рая"); CHECK(h.hid.empty()); shot(a, "x"); back();
  // sound: a direct message, not a channel; nothing at night
  Msg m = msg("x", 0); size_t b = h.beeps.size(); a.go(S_HOME); a.newMessage(t, raya, m); CHECK(h.beeps.size() == b + 1); a.newMessage(t, ch, m); CHECK(h.beeps.size() == b + 1); a.set.sound = 1; a.newMessage(t, ch, m); CHECK(h.beeps.size() == b + 2); a.set.quiet = 1; NOW += 11 * 3600; a.newMessage(t, raya, m); CHECK(h.beeps.size() == b + 2); NOW -= 11 * 3600; a.newMessage(t, raya, m); CHECK(h.beeps.size() == b + 3); a.set.quiet = a.set.sound = 0; shot(a, "x");
  // a repeater's page, the link, telemetry
  a.go(S_PEOPLE); shot(a, "x"); reach("Копитото"); CHECK(a.screen() == S_CONTACT); shot(a, "93-repeater"); tap("Любим"); shot(a, "x"); a.go(S_PEOPLE); shot(a, "94-favourite"); tap("Копитото"); shot(a, "x");
  reach("Батерия"); a.telemetry(key('d', 3), 4020, 35, 61); a.scrollTo(80); shot(a, "95-telemetry"); reach("Провери връзката"); CHECK(a.screen() == S_RANGE); a.tick(t += 20); CHECK(h.probes == 1); shot(a, "96-link-waits");
  for (int i = 0; i < 30; i++) { h.prb = Probe{}; h.prb.n = 2; strcpy(h.prb.name[0], "Копитото"); strcpy(h.prb.name[1], "Калин"); h.prb.out4 = h.prb.snr4[0] = 40 - i * 3 + i % 4 * 6; h.prb.back4 = h.prb.snr4[1] = 48 - i * 3; h.pr = i % 9 == 7 ? 3 : 2; a.tick(t += 15000); a.tick(t += 20); }
  CHECK(h.probes > 25); shot(a, "97-link"); CHECK(a.screenOn()); tap("Спри"); int n = h.probes; a.tick(t += 60000); CHECK(h.probes == n); a.userPress(t); a.userPress(t += 100); a.go(S_PEOPLE); shot(a, "x"); h.setFav(key('d', 3), false);
  // the air
  a.go(S_MORE); shot(a, "x"); tap("Мрежа"); shot(a, "Q1-network"); reach("Ефир"); CHECK(a.screen() == S_AIR && h.listening); for (int i = 0; i < 110; i++) a.tick(t += 300); shot(a, "98-air"); tap("Честоти"); for (int i = 0; i < 80; i++) a.tick(t += 45); shot(a, "99-frequencies"); tap("Пакети"); shot(a, "A0-packets-none");
  for (int i = 0; i < 14; i++) { Packet p{}; p.at = t - (14 - i) * 9000; p.tx = i % 5 == 2; p.type = i % 10; p.hops = i % 4; p.len = 20 + i * 9; p.rssi = -90 - i; p.snr4 = 30 - 5 * i; a.packet(p); } shot(a, "A1-packets"); back(); CHECK(!h.listening);
  // battery check against a meter
  a.go(S_MORE); shot(a, "x"); tap("Батерия"); shot(a, "x"); tap("Сверка"); CHECK(a.screen() == S_KEYS); shot(a, "A2-meter"); type("4,05"); tap("Готово"); CHECK(a.screen() == S_BATTERY && a.set.bat_adj == 18 && h.batteryMv() > 4040 && h.batteryMv() < 4060); shot(a, "x"); a.set.bat_adj = 0; h.applySettings(a.set);
}
// a repeater: the password, the state, neighbours, settings, commands
template <class F> static void repeater(App& a, SimHost& h, uint32_t& t, F tap) {
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto back = [&] { tap("Назад"); shot(a, "x"); };
  a.go(S_MORE); shot(a, "x"); tap("Мрежа"); shot(a, "x"); reach("Управление на рипитъри"); CHECK(a.screen() == S_REPS); shot(a, "B0-repeaters"); tap("Копитото"); CHECK(a.screen() == S_KEYS); shot(a, "B1-password"); type("abc"); tap("Готово"); CHECK(a.screen() == S_REP && h.tried == "abc"); shot(a, "B2-login");
  a.repAnswer(RW_LOGIN, nullptr, nullptr, false); CHECK(a.screen() == S_REPS); shot(a, "B3-refused"); h.pw = "abc"; tap("Копитото"); CHECK(a.screen() == S_REP && h.tried == "abc"); shot(a, "x"); a.repAnswer(RW_LOGIN, "", nullptr, true); CHECK(h.stat == 1);
  RepStats s{}; s.mv = 4020; s.noise = -114; s.rssi = -97; s.snr4 = 26; s.up_s = 1050000; s.air_s = 33000; s.sent = 8123; s.received = 21544; a.repAnswer(RW_STATUS, "", &s, false); a.finishAnim(); t += 4000; a.tick(t); shot(a, "B4-state"); tap("Действия"); shot(a, "B5-actions");
  reach("Съседи"); CHECK(h.cmds.back() == "neighbors"); shot(a, "B6-asking"); a.repAnswer(RW_COMMAND, "05000000:340:26\nAB12CD34:7300:-18", nullptr, false); shot(a, "B7-neighbours"); back();
  reach("Настройки му"); CHECK(a.screen() == S_REP_SET); a.tick(t += 20); CHECK(h.cmds.back() == "get name"); shot(a, "B8-reading"); a.repAnswer(RW_COMMAND, "> Копитото", nullptr, false); a.tick(t += 20); CHECK(h.cmds.back() == "get repeat"); a.repAnswer(RW_COMMAND, "> on", nullptr, false); a.tick(t += 20); a.repAnswer(RW_COMMAND, "> 20", nullptr, false); a.tick(t += 20); a.repAnswer(RW_COMMAND, "> 869.618,62.50,8,8", nullptr, false);
  for (const char* r : {"> 64", "> 60", "> 12", "??: owner.info"}) { a.tick(t += 20); a.repAnswer(RW_COMMAND, r, nullptr, false); } size_t n = h.cmds.size(); a.tick(t += 20); CHECK(h.cmds.size() == n); shot(a, "B9-settings");
  tap("Мощност"); CHECK(a.screen() == S_KEYS && !strcmp(a.draft(), "20")); shot(a, "BA-power"); tap("Изтрий"); shot(a, "x"); tap("Изтрий"); shot(a, "x"); type("99"); tap("Готово"); CHECK(a.screen() == S_KEYS); tap("Изтрий"); shot(a, "x"); tap("Изтрий"); shot(a, "x"); type("14"); tap("Готово"); CHECK(a.screen() == S_REP_SET && h.cmds.back() == "set tx 14"); a.repAnswer(RW_COMMAND, "OK", nullptr, false); shot(a, "x");
  int g0 = h.g; h.g = 2; a.scrollTo(0); shot(a, "x"); tap("Препраща"); CHECK(a.screen() == S_ASK); shot(a, "BB-stop-ask"); tap("Не"); CHECK(a.screen() == S_REP_SET); shot(a, "x"); reach("Място = моето"); CHECK(a.screen() == S_ASK); shot(a, "BC-place"); tap("Запиши"); CHECK(h.cmds.back() == "set lat 42.69770"); a.repAnswer(RW_COMMAND, "OK", nullptr, false); CHECK(h.cmds.back() == "set lon 23.32190"); a.repAnswer(RW_COMMAND, "OK", nullptr, false); shot(a, "x"); h.g = g0; back();
  reach("Команди"); shot(a, "BD-cli-empty"); tap("Напиши команда"); shot(a, "x"); type("ver"); tap("Готово"); CHECK(h.cmds.back() == "ver" && a.screen() == S_REP_CLI); a.repAnswer(RW_COMMAND, "v1.18.0 (Build: 02 Nov 2026)", nullptr, false); shot(a, "BE-cli"); back();
  reach("Рестартирай"); CHECK(a.screen() == S_ASK); shot(a, "x"); tap("Да"); CHECK(h.cmds.back() == "reboot" && a.screen() == S_REP); shot(a, "x"); reach("Забрави паролата"); CHECK(h.pw.empty() && a.screen() == S_REPS); shot(a, "x");
}

// the map: looking, finding, going there, recording, the way back
template <class F> static void mapTests(App& a, SimHost& h, uint32_t& t, F tap) {
  auto settle = [&] { int n = 0; do { a.tick(t += 2); } while (a.mapBusy() && ++n < 20000); CHECK(n < 20000); a.tick(t += 20); };
  auto show = [&](const char* n) { settle(); shot(a, "x"); settle(); shot(a, n); };
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto walk = [&](Pt p) { toLatLon(p, h.lat, h.lon); for (int i = 0; i < 6; i++) a.tick(t += 200); };
  auto light = [&] { if (a.locked()) { a.userPress(t += 3000); a.userPress(t += 1000); a.userPress(t += 250); shot(a, "x"); } };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto grey = [&] { int n = 0; uint16_t c = rgb(0x7A8086); for (int i = 0; i < cv.w() * cv.pixelRows(); i++) n += px[i] == c; return n; };
  a.tick(t += 4000);     // the last message of the screens before goes away
  int g0 = h.g; h.g = 2; h.lat = 42.5822; h.lon = 23.2927;     // near Aleko
  // no card: people, places and directions still work
  a.go(S_MAP); show("M0-no-map"); h.bad_card = true; shot(a, "M0-not-fat32"); tap("Виж как"); CHECK(a.screen() == S_MAPINFO); shot(a, "M1-not-fat32"); tap("Назад"); h.bad_card = false; shot(a, "x"); tap("Виж как"); CHECK(a.screen() == S_MAPINFO); shot(a, "M1-how-to-get-one"); tap("Назад"); shot(a, "x");
  h.cardIn(); CHECK(h.card); if (!h.card) return;
  // under the bar the map is bare; a touch opens the whole one, whose buttons go away by themselves
  a.go(S_HOME); shot(a, "x"); tap("Карта"); show("M1-light"); const char* find = tr("Търси", a.set.lang); const char* route = tr("Маршрут", a.set.lang); CHECK(a.screen() == S_MAP && !a.has(find) && a.has(tr("Меню", a.set.lang)));
  auto touch = [&](int x, int y) { a.touch(t += 300, true, x, y); a.touch(t += 60, false, x, y); shot(a, "x"); };
  auto wait = [&](int ms) { while (ms > 0) { a.tick(t += 100); ms -= 100; } shot(a, "x"); };
  uint8_t off = a.set.off_after; a.set.off_after = 2; a.set.map_hide = 0; touch(120, 100); CHECK(a.has(find) && !a.has(tr("Меню", a.set.lang)) && !a.has(route)); show("M2-whole");
  wait(5200); CHECK(!a.has(find)); show("M2-bare"); touch(120, 100); CHECK(a.has(find) && !a.has(route)); wait(5200); CHECK(!a.has(find));
  a.touch(t += 100, true, 120, 100); a.touch(t += 20, true, 90, 90); shot(a, "x"); CHECK(!a.has(find)); a.touch(t += 20, false, 60, 60); shot(a, "x"); CHECK(!a.has(find));      // a finger that moves the map does not call them
  touch(120, 100); holdWake(a, t); shot(a, "x"); CHECK(a.screenOn() && a.locked() && !a.has(find)); shot(a, "M2-locked"); touch(120, 100); CHECK(a.locked() && !a.has(find)); shot(a, "M2-locked-touch"); a.tick(t += 4000);
  a.screenKey(t += 100); CHECK(!a.screenOn()); a.screenKey(t += 100); shot(a, "x"); CHECK(a.screenOn() && a.locked() && a.screen() == S_MAP); a.userPress(t += 1000); CHECK(a.locked()); a.userPress(t += 250); shot(a, "x"); CHECK(!a.locked() && a.has(find));
  // what is on it
  tap("Детайли на картата"); CHECK(a.screen() == S_GROUP); shot(a, "M2-details"); tap("Хоризонтали"); shot(a, "x"); CHECK(a.set.map_off[2] == (1 << (DT_CONTOUR - 16) | 1 << (DT_LIFT - 16))); reach("Всички видове места"); CHECK(a.set.map_off[0] == 0xFE && a.set.map_off[1] == 0xFF); shot(a, "M2-details-2"); tap("Назад"); CHECK(a.screen() == S_MAP); show("M2-less"); CHECK(a.has(find));
  tap("Детайли на картата"); shot(a, "x"); tap("Хоризонтали"); shot(a, "x"); reach("Всички видове места"); CHECK(!a.set.map_off[0] && !a.set.map_off[1] && a.set.map_off[2] == 1 << (DT_LIFT - 16)); shot(a, "x"); tap("Назад"); shot(a, "x");
  a.set.map_hide = 3; a.set.off_after = off; a.changed(); shot(a, "x");
  tap("Къде съм"); for (int i = 0; i < 9 && a.mapZoom() < 15; i++) { tap("Приближи"); shot(a, "x"); } show("M2-here");
  { int z = a.mapZoom(); for (int i = 0; i < 9 && a.mapZoom() > 10; i++) { tap("Отдалечи"); shot(a, "x"); } show("M2-map-ends"); for (int i = 0; i < 3; i++) { a.touch(t += 300, true, 60, 60); a.touch(t += 20, true, 100, 100); a.touch(t += 20, true, 200, 200); a.touch(t += 500, false, 200, 200); show("x"); } show("M2-no-map-here"); CHECK(a.has(tr("Свали карта", a.set.lang))); tap("Къде съм"); for (int i = 0; i < 9 && a.mapZoom() < z; i++) { tap("Приближи"); shot(a, "x"); } show("x"); CHECK(!a.has(tr("Свали карта", a.set.lang))); }
  // files over Wi-Fi: the page, a new version, a ready map
  a.go(S_MAPS); shot(a, "M2-maps"); h.imgs = {"greece.l2m"}; a.go(S_MORE); shot(a, "x"); a.go(S_MAPS); shot(a, "x"); tap("greece.l2m"); CHECK(h.own == "greece.l2m" && !strcmp(a.set.own_map, "greece.l2m")); h.imgs.clear(); a.set.own_map[0] = 0; reach("Качи от компютър"); CHECK(a.screen() == S_WEB); shot(a, "M2-web"); h.ws.own = true; strcpy(h.ws.net, "L2 Pro"); strcpy(h.ws.pw, "48201733"); a.tick(t += 300); shot(a, "M2-web-own"); h.ws.st = 3; strcpy(h.ws.file, "bulgaria.l2m"); h.ws.part = 437; a.tick(t += 300); shot(a, "M2-web-comes"); h.ws.out = true; strcpy(h.ws.file, "2026-12-27 0914.gpx"); a.tick(t += 300); shot(a, "M2-web-goes"); h.ws.out = false; h.ws.st = 4; strcpy(h.ws.version, "0.18b"); a.tick(t += 300); shot(a, "M2-web-version"); tap("Сложи я и рестартирай"); CHECK(h.installs == 1); h.ws.st = -1; h.ws.note = "Мрежата прекъсна"; a.tick(t += 4000); shot(a, "M2-web-lost"); tap("Опитай пак"); shot(a, "x"); h.ws.files = 2; a.tick(t += 300); shot(a, "M2-web-got"); tap("Назад"); CHECK(a.screen() == S_MAPS && h.wst); shot(a, "x");
  Screen files = a.screen(); a.set.sos = 1; h.us = 0; reach("microSD като USB диск"); CHECK(a.screen() != S_USB && !h.us); a.go(S_SOS); h.us = 3; a.tick(t += 300); CHECK(a.screen() == S_SOS); a.set.sos = 0; h.us = 0; a.go(files); a.tick(t += 6000);
  reach("microSD като USB диск"); CHECK(a.screen() == S_USB); h.us = 2; a.tick(t += 300); shot(a, "M2-usb-waits"); h.us = 3; a.tick(t += 300); shot(a, "M2-usb"); tap("Назад"); a.tick(t += 300); CHECK(a.screen() == S_USB); shot(a, "x"); tap("Край и рестарт"); CHECK(h.us == 4); h.us = 0; a.go(S_MAPS); shot(a, "x");
  { std::vector<WifiNet> ns; bool any = false; h.wifiNets(ns); for (auto& n : ns) any |= n.known; if (!any) h.wifiAdd("Калин-2G", "12345678", false); ReadyMap m; m.file = "bulgaria.l2m"; m.bg = "България"; m.en = "Bulgaria"; m.size = 258000000; m.date = 20261216; h.rm = {m}; }
  reach("Свали готова карта"); CHECK(a.screen() == S_GETMAP); shot(a, "M2-get-asks"); h.rm_ok = true; a.tick(t += 300); shot(a, "M2-get-list"); tap(a.set.lang ? "Bulgaria" : "България"); CHECK(h.got == "bulgaria.l2m"); h.gmap = 431; h.gnote = "Свалям картата"; a.tick(t += 300); shot(a, "M2-getting"); tap("Спри"); CHECK(!h.gmap); shot(a, "x"); tap(a.set.lang ? "Bulgaria" : "България"); h.gmap = -1; h.gnote = "Свалянето прекъсна"; a.tick(t += 300); shot(a, "M2-get-lost"); h.gmap = 0; tap("Опитай пак"); h.rm_ok = true; a.tick(t += 300); shot(a, "x"); tap(a.set.lang ? "Bulgaria" : "България"); h.gmap = 1001; a.tick(t += 300); shot(a, "M2-get-done"); h.gmap = 0; tap("Към картата"); CHECK(a.screen() == S_MAP); show("x"); if (!a.has(tr("Отдалечи", a.set.lang))) { touch(120, 100); }
  tap("Отдалечи"); mid = true; shot(a, "M3-stretched"); mid = false; show("M4-wider"); tap("Приближи"); shot(a, "x");
  { Pt p; (void)p; a.touch(t += 100, true, 120, 100); a.touch(t += 20, true, 90, 90); a.touch(t += 20, true, 60, 60); mid = true; shot(a, "x"); mid = false; a.touch(t += 20, false, 60, 60); CHECK(a.screen() == S_MAP); show("M5-moved"); }
  a.touch(t += 300, true, 120, 100); a.touch(t += 60, false, 120, 100); shot(a, "x"); CHECK(a.has(tr("Маршрут", a.set.lang))); show("M6-a-place");
  tap("Запази"); CHECK(a.screen() == S_KEYS); shot(a, "M7-its-name"); tap("Готово"); CHECK(a.screen() == S_MAP && h.places.size() == sizeof(Saved)); show("M8-kept"); tap("Изтрий"); CHECK(h.places.empty()); shot(a, "M8-deleted"); tap("Запази"); CHECK(a.screen() == S_KEYS); shot(a, "x"); tap("Готово"); CHECK(h.places.size() == sizeof(Saved)); shot(a, "x"); tap("Изтрий"); CHECK(h.places.empty()); shot(a, "x"); tap("Затвори"); shot(a, "x"); CHECK(!a.has(tr("Маршрут", a.set.lang)));
  // finding
  tap("Търси"); CHECK(a.screen() == S_FIND); shot(a, "M9-find"); tap("По име"); shot(a, "x"); if (!a.set.lang_en) { tap("EN"); shot(a, "x"); } type("cherni"); tap("Готово"); shot(a, "MA-by-name"); CHECK(a.screen() == S_PLACES && a.has("Черни връх")); tap("Назад"); shot(a, "x"); CHECK(a.screen() == S_FIND);
  tap("Хижи и заслони"); CHECK(a.screen() == S_PLACES); shot(a, "MA-huts"); tap("Назад"); shot(a, "x"); reach("Върхове"); CHECK(a.screen() == S_PLACES); shot(a, "MB-peaks"); reach("Черни връх"); CHECK(a.screen() == S_MAP); show("MC-cherni-vrah");
  // the way there
  for (int i = 0; i < 4; i++) { static const char* const N[] = {"Маршрут", "С колело", "С кола", "По права линия"}; static const char* const S[] = {"MD-on-foot", "MD-by-bicycle", "MD-by-car", "MD-straight"}; tap(N[i]); a.tick(t += 20); mid = true; if (!i) shot(a, "MD-looking"); mid = false; show(S[i]); if (i < 1) CHECK(a.way().pts.size() > 10 && a.way().metres > 2000 && a.way().metres < 9000); }
  tap("Пеша"); show("x"); std::vector<WayPoint> w = a.way().pts; CHECK(!w.empty()); if (w.empty()) return;
  tap("Тръгни"); CHECK(a.navigating() && h.stay == 2); show("ME-off-we-go"); h.beeps.clear();
  float left = a.wayLeft(); size_t third = w.size() / 3; for (size_t i = 0; i < third; i++) walk(w[i].p);
  CHECK(a.navigating() && a.wayLeft() < left - 100); a.go(S_LOCK); show("MF-on-the-way-dark"); CHECK(a.locked()); light(); show("MF-on-the-way"); CHECK(!a.has(tr("Детайли на картата", a.set.lang)) && a.has(tr("Стоп", a.set.lang))); CHECK(grey() > 100);
  CHECK(a.screen() == S_MAP); const char* bk = tr("Назад", a.set.lang); CHECK(a.has(bk)); a.set.map_hide = 0; a.tick(t += 6000); show("MF-bare"); CHECK(!a.has(bk)); holdWake(a, t); show("MF-locked"); CHECK(a.locked() && !a.has(bk)); a.userPress(t += 3000); a.userPress(t += 250); a.set.map_hide = 3; a.go(S_HOME); shot(a, "x"); tap("Карта"); CHECK(a.navigating()); shot(a, "x"); tap("Цялата карта"); shot(a, "x"); tap("Назад"); CHECK(a.navigating()); show("MF-light"); CHECK(grey() > 100 && !a.has(tr("Стоп", a.set.lang))); tap("Цялата карта"); shot(a, "x");
  a.go(S_FIND); shot(a, "x"); tap("Хора и рипитъри"); shot(a, "x"); tap("Копитото"); float before = a.wayLeft(); walk(w[third].p); show("MF-another-place"); CHECK(a.navigating() && fabsf(a.wayLeft() - before) < 60); tap("Затвори"); show("x"); CHECK(a.has(tr("Стоп", a.set.lang)));
  { Pt off = w[third].p; off.x += 700; off.y += 300; walk(off); CHECK(!h.beeps.empty() && h.beeps.back() == 2); light(); show("MG-off-the-way"); for (int i = 0; i < 80; i++) a.tick(t += 200); settle(); CHECK(a.navigating()); light(); show("MH-new-way"); CHECK(grey() > 100); }
  w = a.way().pts; CHECK(w.size() > 5); for (size_t i = 0; i < w.size() && a.navigating(); i++) walk(w[i].p); CHECK(!a.navigating() && !h.stay && h.beeps.back() == 1); light(); a.go(S_MAP); show("MI-there");
  // a place away from the roads: at their end the way goes straight on to it
  { const char* const AT[] = {"42.5760,23.2700", "42.5700,23.3150", "42.5900,23.2700", "42.5650,23.2600"}; bool far = false;
    for (int k = 0; k < 4 && !far; k++) {
      h.lat = 42.5822; h.lon = 23.2927; for (int i = 0; i < 6; i++) a.tick(t += 200);
      a.go(S_FIND); shot(a, "x"); tap("По име"); shot(a, "x"); tap("123"); shot(a, "x"); type(AT[k]); tap("Готово"); CHECK(a.screen() == S_MAP); shot(a, "x"); tap("Маршрут"); settle(); shot(a, "x"); tap("Пеша"); settle(); shot(a, "x");
      far = a.way().off_end > 120;
    }
    CHECK(far);
    if (far) {
      tap("Тръгни"); w = a.way().pts; for (size_t i = 0; i < w.size() && a.way().pts.size() > 2; i++) walk(w[i].p);
      CHECK(a.navigating() && a.way().pts.size() == 2 && a.wayLeft() > 60); light(); a.go(S_MAP); show("MI-straight-on"); Pt end = a.way().pts[1].p; walk(end); CHECK(!a.navigating()); light(); a.go(S_MAP); shot(a, "x");
    } }
  // straight to a place, without roads
  h.lat = 42.5822; h.lon = 23.2927; for (int i = 0; i < 6; i++) a.tick(t += 200);
  a.go(S_FIND); shot(a, "x"); reach("Върхове"); shot(a, "x"); reach("Черни връх"); shot(a, "x"); tap("Маршрут"); settle(); shot(a, "x"); tap("По права линия"); shot(a, "x"); tap("Тръгни"); walk(toWorld(42.5822, 23.2920)); walk(toWorld(42.5822, 23.2910)); show("MJ-straight"); tap("Стоп"); shot(a, "MF-stop-ask"); CHECK(a.screen() == S_ASK && a.navigating()); tap("Не"); shot(a, "x"); CHECK(a.screen() == S_MAP && a.navigating()); tap("Стоп"); shot(a, "x"); tap("Да"); CHECK(a.screen() == S_MAP && !a.navigating()); CHECK(!a.navigating()); shot(a, "x");
  // recording and the way back
  tap("Пътища"); shot(a, "MK-ways"); tap("Записвай пътя ми"); CHECK(a.recording() && h.stay == 1); shot(a, "x");
  for (int i = 0; i < 40; i++) walk(toWorld(42.5822 + i * .0002, 23.2910 + (i % 20 < 10 ? i % 10 : 10 - i % 10) * .0002));
  CHECK(a.locked() && a.recording()); light(); CHECK(!a.locked()); a.go(S_MAP); show("ML-recording");
  tap("Пътища"); shot(a, "MM-recording"); tap("Върни ме по следите"); CHECK(a.navigating() && a.recording()); show("MN-back"); for (int i = 39; i >= 0; i--) walk(toWorld(42.5822 + i * .0002, 23.2910 + (i % 20 < 10 ? i % 10 : 10 - i % 10) * .0002));
  CHECK(!a.navigating()); light(); a.go(S_MAP); shot(a, "x");
  { std::string rec = h.now_rec; h.now_rec.clear(); walk(toWorld(42.5830, 23.2950)); CHECK(a.recording() && h.beeps.back() == 2); size_t n = h.beeps.size(); walk(toWorld(42.5835, 23.2950)); CHECK(h.beeps.size() == n); h.now_rec = rec; light(); a.go(S_MAP); shot(a, "x"); }   // the card is taken out: told once, still recorded
  tap("Пътища"); shot(a, "x"); tap("Спри записа"); CHECK(!a.recording() && !h.stay); shot(a, "x"); a.go(S_MAP); shot(a, "x"); tap("Пътища"); shot(a, "MO-files"); reach("2026-12-24 12-22.gpx"); CHECK(a.screen() == S_ASK); shot(a, "MP-follow-ask"); tap("Да"); CHECK(a.navigating()); show("MQ-follow"); tap("Стоп"); shot(a, "MF-stop-ask"); CHECK(a.screen() == S_ASK && a.navigating()); tap("Не"); shot(a, "x"); CHECK(a.screen() == S_MAP && a.navigating()); tap("Стоп"); shot(a, "x"); tap("Да"); CHECK(a.screen() == S_MAP && !a.navigating()); shot(a, "x");
  a.go(S_WHERE); shot(a, "MR-where"); tap("Прати мястото си"); CHECK(a.screen() == S_CHATS); shot(a, "MS-send-to"); a.go(S_MAPINFO); shot(a, "MT-about"); a.go(S_FIND); shot(a, "x"); reach("Хора и рипитъри"); shot(a, "MU-people");
  // night, a broken card, coordinates in a text
  NOW += 6 * 3600; a.changed(); a.go(S_MAP); show("MV-night"); a.set.map_hide = 0; NOW -= 6 * 3600; a.changed(); shot(a, "x");
  h.src.broken = true; tap("Отдалечи"); show("x"); a.go(S_FIND); shot(a, "x"); tap("Вода"); shot(a, "x"); h.src.broken = false;
  h.card = false; h.g = g0; h.lat = 42.6977; h.lon = 23.3219; a.go(S_MORE); shot(a, "x");
}
// a map made for Garmin beside ours: chosen, drawn, searched, walked by, taken out
template <class F> static void garminTests(App& a, SimHost& h, uint32_t& t, F tap) {
  auto settle = [&] { int n = 0; do { a.tick(t += 2); } while (a.mapBusy() && ++n < 20000); CHECK(n < 20000); a.tick(t += 20); };
  auto show = [&](const char* n) { settle(); shot(a, "x"); settle(); shot(a, n); };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto find = [&](const char* s) { a.go(S_FIND); shot(a, "x"); tap("По име"); shot(a, "x"); if (!a.set.lang_en) { tap("EN"); shot(a, "x"); } type(s); tap("Готово"); shot(a, "x"); };
  auto choose = [&](const char* n) { a.go(S_TRACKS); shot(a, "x"); tap("Карти"); CHECK(a.screen() == S_MAPS); shot(a, "x"); reach(n); shot(a, "x"); };
  int g0 = h.g; h.g = 2; h.lat = 42.5822; h.lon = 23.2927; h.cardIn(); a.set.map_hide = 3;
  a.tick(t += 4000); a.go(S_TRACKS); shot(a, "x"); tap("Карти"); shot(a, "G0-no-others"); h.imgs = {"garmin.img", "locked.img", "nt.img"}; tap("Назад"); CHECK(a.screen() == S_TRACKS); shot(a, "x"); tap("Карти"); shot(a, "G1-maps");
  // what cannot be read says so and ours stays
  choose("locked.img"); settle(); shot(a, "G2-locked"); CHECK(!a.set.map_file[0] && !h.garmin()); a.tick(t += 4000);
  choose("nt.img"); settle(); CHECK(!a.set.map_file[0]); a.tick(t += 4000);
  // the first time its names are sorted, meanwhile the search works with ours
  choose("garmin.img"); CHECK(!h.gin || !h.garmin()); shot(a, "G3-opening"); h.gin = true; for (int i = 0; i < 3; i++) a.tick(t += 20); CHECK(h.garmin() && !strcmp(a.set.map_file, "garmin.img")); settle(); CHECK(h.garmin()->listed()); shot(a, "G4-chosen");
  { auto was = h.imgs; h.imgs = {"BGMountains.img", "Olympus.img"}; strcpy(a.set.map_file, h.imgs[0].c_str()); a.go(S_HOME); a.go(S_MAPS); shot(a, "GK-list"); h.imgs = was; strcpy(a.set.map_file, "garmin.img"); a.go(S_TRACKS); shot(a, "x"); tap("Карти"); shot(a, "x"); } reach("За картата"); shot(a, "G5-about"); tap("Назад"); CHECK(a.screen() == S_MAPS); shot(a, "x"); tap("Назад"); CHECK(a.screen() == S_TRACKS); a.tick(t += 4000); shot(a, "x");
  a.go(S_MAP); show("x"); tap("Къде съм"); show("G6-map"); tap("Отдалечи"); tap("Отдалечи"); show("G7-edge-and-ours");
  // finding goes over both, a place known to both is told once
  find("probno"); CHECK(a.screen() == S_PLACES && a.has("Пробно село")); shot(a, "G8-found"); find("cherni"); CHECK(a.screen() == S_PLACES && a.has("Черни връх")); shot(a, "G9-once");
  a.go(S_FIND); shot(a, "x"); tap("Вода"); CHECK(a.screen() == S_PLACES); shot(a, "GA-water"); reach("Пробна чешма"); CHECK(a.screen() == S_MAP); show("GB-place");
  tap("Маршрут"); settle(); shot(a, "x"); tap("Пеша"); show("GC-way"); CHECK(a.way().metres > 2300 && a.way().metres < 2700 && a.way().up + a.way().down > 0);
  // a place outside of it: by ours
  a.go(S_FIND); shot(a, "x"); tap("По име"); shot(a, "x"); tap("123"); shot(a, "x"); type("42.6200,23.2900"); tap("Готово"); shot(a, "x"); tap("Маршрут"); settle(); shot(a, "x"); tap("Пеша"); show("GD-by-ours"); CHECK(a.way().metres > 2000);
  // only the other map on the card
  h.card = false; h.seen++; a.tick(t += 1000); a.go(S_MAP); show("GE-alone"); find("chervena"); CHECK(a.screen() == S_PLACES); tap("Червена пътека"); settle(); shot(a, "x"); tap("Маршрут"); settle(); shot(a, "x"); tap("Пеша"); show("GF-no-climb"); CHECK(a.way().metres > 0);
  a.go(S_FIND); shot(a, "x"); tap("По име"); shot(a, "x"); tap("123"); shot(a, "x"); type("42.6200,23.2900"); tap("Готово"); shot(a, "x"); tap("Маршрут"); shot(a, "GG-outside"); settle(); a.tick(t += 4000); shot(a, "x");
  // the card is taken out while a way is looked for, and put in again: it opens by itself
  h.cardIn(); h.seen++; a.tick(t += 20); find("probno"); reach("Пробно село"); settle(); shot(a, "x"); tap("Маршрут"); h.gm.close(); h.gin = h.card = false; for (int i = 0; i < 5; i++) a.tick(t += 20); show("GH-card-out"); h.gin = true; h.cardIn(); h.seen++; settle(); a.go(S_MAP); for (int i = 0; i < 5; i++) a.tick(t += 20); CHECK(h.garmin()); show("x");
  // it breaks: nothing hangs, ours is still there. Then the choice is ours again
  h.gsrc.broken = true; tap("Затвори"); shot(a, "x"); tap("Отдалечи"); show("GI-broken"); h.gsrc.broken = false;
  choose("Нашата, България"); CHECK(!a.set.map_file[0] && !h.garmin()); a.go(S_MAP); show("x");
  // the chosen file is not on this card
  strcpy(a.set.map_file, "other.img"); h.seen++; a.go(S_MAPS); for (int i = 0; i < 5; i++) a.tick(t += 20); CHECK(!strcmp(a.set.map_file, "other.img")); shot(a, "GJ-not-here"); a.set.map_file[0] = 0;
  h.garminOpen(""); h.gin = false; h.imgs.clear(); h.card = false; h.g = g0; h.lat = 42.6977; h.lon = 23.3219; a.set.map_hide = 0; a.tick(t += 4000); a.go(S_MORE); shot(a, "x");
}
// new firmware for a repeater: every way to get it, every screen of the update
template <class F> static void updateTests(App& a, SimHost& h, uint32_t& t, F tap) {
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto back = [&] { tap("Назад"); shot(a, "x"); };
  a.tick(t += 4000); h.pw = "abc"; a.go(S_REPS); shot(a, "x"); tap("Копитото"); a.repAnswer(RW_LOGIN, "", nullptr, true); RepStats s{}; s.mv = 4020; s.rssi = -88; s.snr4 = 26; s.up_s = 1050000; a.repAnswer(RW_STATUS, "", &s, false); a.tick(t += 20);
  UpInfo i; i.platform = 1; i.flags = 5; i.size = 533320; i.max_new = 850000; memset(i.sha, 7, 32); strcpy(i.ident, "v1.19.0-r10-c445ba4 11 Dec 2026|Xiao_nrf52_repeater");
  UpPackage p{}; memcpy(p.magic, "L2UP", 4); p.version = 1; p.patch_size = 16346; p.old_size = 533320; p.new_size = 533368; memset(p.old_sha, 7, 32); memset(p.new_sha, 8, 32); strcpy(p.env, "Xiao_nrf52_repeater"); strcpy(p.name, "Копитото"); strcpy(p.from, "v1.19.0-r10"); strcpy(p.to, "v1.19.0-r11");
  shot(a, "x");  tap("Действия"); shot(a, "x");
  // it does not answer, it cannot, then it does
  reach("Нова версия"); CHECK(a.screen() == S_UP && h.looks == 1); shot(a, "U0-asks"); a.upLooked(nullptr, 0, 0); shot(a, "U1-silent"); tap("Питай пак"); CHECK(h.looks == 2); a.upLooked(nullptr, 5, 0); shot(a, "U1-cannot"); tap("Питай пак");
  i.flags = 4; a.upLooked(&i, 0, -84); shot(a, "U2-turned-off"); reach("Изключено е"); CHECK(a.screen() == S_ASK); shot(a, "U2-ask-on"); tap("Да"); CHECK(h.cmds.back() == "set ota on"); a.repAnswer(RW_COMMAND, "OK - ota on", nullptr, false); CHECK(h.looks == 4); i.flags = 5; a.upLooked(&i, 0, -84); shot(a, "U3-from-where");
  // Wi-Fi: the first time a network is asked for
  h.nets.clear(); reach("През Wi-Fi"); CHECK(a.screen() == S_WIFI); shot(a, "U4-looks-for-networks"); auto net = [&](const char* n, int r, bool k, bool o) { WifiNet w{}; strcpy(w.name, n); w.rssi = r; w.known = k; w.open = o; h.nets.push_back(w); }; net("Дом", -50, false, false); net("Телефонът ми", 0, true, false); net("Cafe", -70, false, true); h.scanned = true; a.tick(t += 800); shot(a, "U5-networks");
  reach("Скрита мрежа"); CHECK(a.screen() == S_KEYS); shot(a, "U5a-hidden"); type("shed"); tap("Готово"); shot(a, "U5b-hidden-password"); tap("123"); shot(a, "x"); type("1234"); tap("Готово"); CHECK(a.screen() == S_KEYS); shot(a, "x"); type("5678"); tap("Готово"); CHECK(h.wifi == "shed|12345678" && h.wh && a.screen() == S_WIFI); shot(a, "x");
  a.scrollTo(0); shot(a, "x"); tap("Дом"); CHECK(a.screen() == S_KEYS); shot(a, "U6-password"); tap("123"); shot(a, "x"); type("1234"); tap("Готово"); CHECK(a.screen() == S_KEYS); type("5678"); tap("Готово"); CHECK(h.wifi == "Дом|12345678" && !h.wh && a.screen() == S_WIFI); shot(a, "x"); a.tick(t += 800); shot(a, "x"); reach("Телефонът ми"); CHECK(a.screen() == S_ASK); shot(a, "U7-forget"); tap("Да"); CHECK(!h.nets[1].known); shot(a, "x"); back(); CHECK(a.screen() == S_UP);
  // nothing newer; a failure; another version; it comes
  reach("През Wi-Fi"); CHECK(a.screen() == S_UP_GET && h.from == UF_WIFI && !h.want.tag[0] && !strcmp(h.want.name, "Копитото")); shot(a, "U8-connects"); h.fv = 1002; a.tick(t += 20); shot(a, "U9-newest"); tap("Добре"); CHECK(a.screen() == S_UP); shot(a, "x");
  reach("През Wi-Fi"); h.fv = -1; h.fn = "Няма връзка с мрежата"; a.tick(t += 20); shot(a, "UA-failed"); tap("Опитай пак"); CHECK(h.fetching && a.screen() == S_UP_GET); shot(a, "x"); h.fn = "Свалям новата версия"; h.fv = 300; a.tick(t += 20); shot(a, "UB-downloads"); tap("Спри"); CHECK(a.screen() == S_UP && !h.fetching); shot(a, "x");
  h.app = true; reach("Друга версия"); CHECK(h.want.list && h.from == UF_PHONE); shot(a, "x"); h.fv = 1001; a.tick(t += 20); CHECK(a.screen() == S_UP_VERS); shot(a, "UC-versions"); reach("v1.18.0-r5"); CHECK(!strcmp(h.want.tag, "repeaters-v1.18.0-r5") && a.screen() == S_UP_GET); shot(a, "UC-older"); tap("Спри"); shot(a, "x"); shot(a, "UD-phone");
  reach("През телефона"); h.ready = p; h.kept = {p}; h.fv = 1001; h.fn = ""; a.tick(t += 20); CHECK(a.screen() == S_UP_ASK); shot(a, "UE-before");
  // the channel; what does not fit, what is dangerous
  tap("Канал"); CHECK(a.screen() == S_UP_CHANNEL); shot(a, "UF-channels"); reach("SF7, 250 kHz"); CHECK(a.screen() == S_UP_ASK); shot(a, "UG-chosen"); tap("Канал"); shot(a, "x"); tap("Избира сам"); shot(a, "x");
  back(); shot(a, "x"); back(); shot(a, "x"); UpInfo big = i; big.max_new = 100; big.max_place = 900000; reach("Нова версия"); reach("Питай пак"); a.upLooked(&big, 0, -84); shot(a, "x"); reach("Подготвена"); shot(a, "UH-in-place"); back(); reach("Питай пак"); big.max_place = 0; a.upLooked(&big, 0, -121); shot(a, "x"); reach("Подготвена"); shot(a, "UI-too-big"); CHECK(!a.has(tr("Обнови го", a.set.lang)));
  back(); reach("Питай пак"); a.upLooked(&i, 0, -84); shot(a, "x"); reach("Подготвени"); CHECK(a.screen() == S_UP_KEPT); shot(a, "UJ-prepared"); tap("Копитото"); CHECK(a.screen() == S_UP_ASK); shot(a, "x");
  // its settings are read first; late answers do not count; then it goes
  int b0 = h.bat; h.bat = 9; tap("Обнови го"); CHECK(a.screen() == S_UP_ASK); a.tick(t += 4000); shot(a, "x"); h.bat = b0; tap("Обнови го"); CHECK(a.screen() == S_UP_CFG); a.tick(t += 20); CHECK(h.cmds.back() == "aa|get name"); a.repAnswer(RW_COMMAND, "aa|> Копитото", nullptr, false); a.tick(t += 20); CHECK(h.cmds.back() == "ab|get tx"); a.repAnswer(RW_COMMAND, "aa|> Копитото", nullptr, false); a.tick(t += 20); CHECK(h.cmds.back() == "ab|get tx"); shot(a, "UK-settings");
  for (int k = 1; k < 28; k++) { a.repAnswer(RW_COMMAND, (h.cmds.back().substr(0, 3) + (k == 9 ? "??: ro.password" : k == 27 ? "> 869.618,62.5,8,8" : "> 1")).c_str(), nullptr, false); a.tick(t += 20); }
  CHECK(a.screen() == S_UP_RUN && h.run.runs()); { std::string& c = h.cfg[h.run.package().key[0]]; CHECK(c.find("\nname Копитото\ntx 1\n") != std::string::npos && c.find("ro.password") == std::string::npos && c.find("\nradio 869.618,62.5,8,8\n") != std::string::npos); }
  shot(a, "UL-begins"); h.step(a, t, 200); shot(a, "UL-changes"); h.step(a, t, 5000); CHECK(h.run.onSide() && h.run.sent() > 2000); shot(a, "UM-runs");
  { size_t n = h.cmds.size(); a.go(S_REP); shot(a, "UM-menu"); reach("Да се обади"); CHECK(h.cmds.size() == n); shot(a, "UM-not-now"); a.tick(t += 4000); reach("Нова версия"); CHECK(a.screen() == S_UP_RUN); shot(a, "x"); }
  tap("Пауза"); h.step(a, t, 500); CHECK(h.run.phase() == RepUpdate::PAUSED && !h.link.on_side); shot(a, "UN-paused"); tap("Канал"); shot(a, "x"); reach("SF7, 250 kHz"); CHECK(a.screen() == S_UP_RUN && h.run.channel() == 4 && !h.run.automatic()); shot(a, "x"); tap("Продължи"); h.step(a, t, 5000); shot(a, "UO-on"); CHECK(h.run.onSide());
  h.link.wait = 1500000; h.step(a, t, 3000); shot(a, "UP-waits"); CHECK(h.run.phase() == RepUpdate::WAIT_AIR); h.link.wait = 0; tap("Пауза"); h.step(a, t, 100); shot(a, "x"); tap("Продължи"); h.step(a, t, 5000);
  h.link.mute = true; h.step(a, t, 70000); CHECK(h.run.phase() == RepUpdate::SLOWER); a.userPress(t += 1000); a.userPress(t += 200); a.go(S_UP_RUN); shot(a, "UQ-slower"); h.step(a, t, 160000); CHECK(h.run.phase() == RepUpdate::FAILED && h.run.resumable()); a.userPress(t += 1000); a.userPress(t += 200); a.go(S_UP_RUN); shot(a, "UR-lost"); tap("Откажи"); CHECK(a.screen() == S_ASK); shot(a, "US-stop"); tap("Не"); CHECK(a.screen() == S_UP_RUN); shot(a, "x");
  h.link.mute = false; tap("Продължи"); h.step(a, t, 9000); a.go(S_HOME); shot(a, "x"); h.step(a, t, 28000); a.go(S_UP_RUN); shot(a, "UT-restarts"); h.step(a, t, 45000); CHECK(h.run.phase() == RepUpdate::DONE); a.userPress(t += 1000); a.userPress(t += 200); a.go(S_UP_RUN); shot(a, "UU-done"); tap("Готово"); CHECK(a.screen() == S_REP); a.repAnswer(RW_STATUS, "", &s, false); shot(a, "x");
  // the settings go back; three silences end it
  reach("Върни настройките"); CHECK(a.screen() == S_ASK); shot(a, "UV-put-back"); tap("Да"); a.tick(t += 20); CHECK(a.screen() == S_UP_CFG && h.cmds.back() == "aa|set name Копитото"); shot(a, "UW-puts-back"); for (int k = 0; k < 26; k++) { a.repAnswer(RW_COMMAND, (h.cmds.back().substr(0, 3) + "OK").c_str(), nullptr, false); a.tick(t += 20); } CHECK(h.cmds.back().find("|set radio ") != std::string::npos); a.repAnswer(RW_COMMAND, (h.cmds.back().substr(0, 3) + "OK").c_str(), nullptr, false); a.tick(t += 20); CHECK(a.screen() == S_REP); shot(a, "UX-back");
  a.tick(t += 4000); reach("Нова версия"); a.upLooked(&i, 0, -84); shot(a, "x"); h.cfg.clear(); reach("Подготвена"); shot(a, "x"); tap("Обнови го"); for (int k = 0; k < 4; k++) { a.tick(t += 20); a.repAnswer(RW_COMMAND, nullptr, nullptr, false); } a.tick(t += 20); CHECK(a.screen() == S_ASK); shot(a, "UY-without"); tap("Да"); CHECK(h.run.runs()); h.step(a, t, 4500); a.set.sos = 1; h.step(a, t, 400); CHECK(!h.run.onSide() && h.run.phase() == RepUpdate::PAUSED); a.set.sos = 0; shot(a, "x"); tap("Откажи"); shot(a, "x"); tap("Спри"); h.step(a, t, 500); CHECK(h.run.error() == UE_STOPPED); shot(a, "UZ-stopped"); tap("Добре"); a.repAnswer(RW_STATUS, "", &s, false); shot(a, "x");
  reach("Нова версия"); a.upLooked(&i, 0, -84); shot(a, "x"); reach("Подготвени"); shot(a, "x"); tap("Изтрий всички"); shot(a, "x"); tap("Изтрий"); CHECK(h.kept.empty()); shot(a, "UJ-none"); a.go(S_MORE); shot(a, "x"); a.tick(t += 4000); h.pw = "";
}
static void hear(Sky& s, const char* t, uint32_t ms) { uint8_t c = 0; for (const char* p = t; *p; p++) c ^= (uint8_t)*p; char b[120]; snprintf(b, sizeof(b), "$%s*%02X\r\n", t, c); for (char* p = b; *p; p++) s.put(*p, ms); }
static void skyTests() {
  Sky s; Sat l[4]; uint32_t t = 0xFFFFFF00; s.clear(t);
  CHECK(!s.talks(t) && !s.heard(t) && !s.list(t, l, 4));
  hear(s, "GPGSV,2,1,05,02,10,100,31,05,20,200,,12,30,300,18,25,40,040,44", t); hear(s, "GPGSV,2,2,05,29,05,010,27", t); hear(s, "BDGSV,1,1,01,07,50,120,35,1", t);
  CHECK(s.good == 3 && !s.bad && s.talks(t) && s.heard(t) == 5 && s.heard(t, Sky::STRONG) == 3 && s.best(t) == 44);
  CHECK(s.list(t, l, 4) == 4 && l[0].id == 25 && l[1].sys == 'B' && l[1].id == 7 && l[2].id == 2 && l[3].snr == 27);
  hear(s, "GNTXT,01,01,01,ANTENNA OPEN", t); CHECK(!strcmp(s.antenna, "ANTENNA OPEN"));
  for (char c : std::string("$GPGSV,1,1,01,09,10,100,40*00\r\n$GPGSV,1,1")) s.put(c, t);
  CHECK(s.bad == 1 && s.heard(t) == 5); for (int i = 0; i < 300; i++) s.put('x', t); CHECK(s.bad == 2);
  hear(s, "GPGGA,,,,,,0,00,,,M,,M,,", t + 5000); hear(s, "GPGSV,1,1,00", t + 5000); hear(s, "GPGSV", t + 5000);
  CHECK(s.heard(t + 7000) == 0 && s.talks(t + 7000) && !s.talks(t + 12000));   // over the end of the milliseconds
  for (int i = 1; i < 200; i++) { char b[60]; snprintf(b, sizeof(b), "GLGSV,1,1,01,%02d,10,100,30", i); hear(s, b, t + 20000); }
  CHECK(s.heard(t + 20000) == Sky::MAX);
}
// signs others send, quotes, the picture of a QR code, the air over a day, the module that hears nothing
static void newTests() {
  auto plain = [](std::string s, bool ch) { plainReaction(s, ch); return s; };
  CHECK(plain("r:1a2b:00", false) == "👍" && plain("Рая: r:1a2b:05", true) == "Рая: 🔥" && plain("Рая: r:1a2b:7f", true) == "Рая: 🙂");
  CHECK(plain("👍\n1a2b3c4d", false) == "👍" && plain("Рая: 👍@[Иво]\n1a2b3c4d", true) == "Рая: 👍" && plain("Да\n1a2b3c4d", false) == "Да\n1a2b3c4d" && plain("r:1a2b:0", false) == "r:1a2b:0");
  Quote q = quoteOf("@[Рая] > Хижата е…\nИдвам"); CHECK(q.rest && std::string(q.who, q.who_n) == "Рая" && std::string(q.text, q.text_n) == "Хижата е…" && !strcmp(q.rest, "Идвам"));
  CHECK(quoteOf("> а\nб").rest && !quoteOf("> а").rest && !quoteOf("> \nб").rest && !quoteOf("5 > 3\nда").rest && !quoteOf("> а\n").rest);
  CHECK(noQuote("Иво: @[Рая] > Хижата\n👍") == "Иво: 👍" && noQuote("> а: б\nв") == "в" && noQuote("час: 5") == "час: 5");
  Qr a("meshcore"); CHECK(a.size == 21 && a.at(0, 0) && a.at(6, 6) && !a.at(7, 7) && a.at(8, 13)); CHECK(Qr(std::string(271, 'x')).size == 57 && !Qr(std::string(272, 'x')).size);
  uint32_t sum = 0; for (size_t i = 0; i < a.dark.size(); i++) sum = sum * 31 + a.dark[i]; CHECK(sum == 879890322u);   // checked against another encoder and all lengths once
  { WebAsk k; std::string h = "PUT /file?name=%D0%9A%D0%B0%D1%80%D1%82%D0%B0%201.l2m&size=4000000000&stamp=1790000000&at=524288 HTTP/1.1\r\nHost: a\r\nx-code:  417093 \r\nContent-Length: 5000\r\n\r\nbody"; std::string s;
    CHECK(webAsk(h.data(), h.size(), k) && k.method == "PUT" && k.path == "/file" && k.name == "Карта 1.l2m" && k.size == 4000000000u && k.stamp == 1790000000 && k.at == 524288 && k.code == "417093" && k.length == 5000);
    CHECK(!webAsk("GET /", 5, k) && !webAsk("GET x HTTP/1.1\r\n\r\n", 18, k) && webAsk("GET /?name HTTP/1.1\r\n\r\n", 24, k) && k.name.empty()); h = "GET /state?size=99999999999&name=%zz% HTTP/1.1\r\nX-Code"; CHECK(webAsk(h.data(), h.size(), k) && !k.size && k.name == "%zz%" && k.code.empty());
    CHECK(webKind("../../a:b.L2M", s) == WK_MAP && s == "a_b.L2M"); CHECK(webKind("C:\\x\\l2pro.bin", s) == WK_FIRMWARE && s == "l2pro.bin"); CHECK(!webKind(".l2m", s) && !webKind("l2pro.txt", s) && !webKind("", s) && !webKind("...", s)); CHECK(webKind(std::string(100, 'a') + ".gpx", s) == WK_TRACK && s.size() == 60 && s.substr(56) == ".gpx");
    CHECK(webPart("a.l2m", 5, 1) != webPart("a.l2m", 5, 2) && webPart("a.l2m", 5, 1) != webPart("b.l2m", 5, 1) && webPart("a.l2m", 0xFFFFFFFF, 1).size() == 21); CHECK(webText("a\"b\\c\n") == "a\\\"b\\\\c ");
    h = "GET /get?t=0a1b&dir=a%2Fb HTTP/1.1\r\nRange: bytes=100-\r\n\r\n"; CHECK(webAsk(h.data(), h.size(), k) && k.ticket == "0a1b" && k.dir == "a/b" && k.ranged && k.from == 100 && k.to == 0xFFFFFFFF);
    h = "GET /get HTTP/1.1\r\nrange: bytes=5-9\r\n\r\n"; CHECK(webAsk(h.data(), h.size(), k) && k.ranged && k.from == 5 && k.to == 9); for (const char* r : {"bytes=-5", "bytes=1-2,4-5", "bytes=", "lines=1-"}) { h = std::string("GET /get HTTP/1.1\r\nRange: ") + r + "\r\n\r\n"; CHECK(webAsk(h.data(), h.size(), k) && !k.ranged); }
    auto path = [](std::string p) { return webPath(p) ? p : std::string("no"); }; CHECK(path("") == "" && path("/") == "" && path("/tracks/") == "tracks" && path("а/б в/x.y") == "а/б в/x.y"); for (const char* bad : {"..", "a/../b", "../x", "a//b", "a\\..\\b", "0:/x", "a/.b", "a\nb"}) CHECK(path(bad) == "no"); CHECK(path(std::string(300, 'a')) == "no");
    CHECK(webPlace("", "a.l2m", s) == WK_MAP && s == "a.l2m" && webPlace("maps", "a.img", s) == WK_GARMIN && s == "a.img" && webPlace("Tracks", "x.gpx", s) == WK_TRACK && s == "x.gpx" && webPlace("", "x.gpx", s) == WK_TRACK && webPlace("", "L2PRO (1).bin", s) == WK_FIRMWARE);
    CHECK(webPlace("", "снимка.jpg", s) == WK_FILE && s == "снимка.jpg" && webPlace("copy", "l2pro.bin", s) == WK_FILE && s == "copy/l2pro.bin" && webPlace("a/b", "../c", s) == WK_FILE && s == "a/b/c" && webPlace("", "other.bin", s) == WK_FILE && webPlace("x", "a.gpx", s) == WK_FILE && s == "x/a.gpx");
    CHECK(!webPlace("", "...", s) && !webPlace("", "0123456789abcdef.part", s)); CHECK(webPlace("", std::string(99, 'a') + "ЯЯЯЯЯЯЯЯЯЯЯЯЯЯ.jpeg", s) == WK_FILE && s.size() <= 120 && s.substr(s.size() - 5) == ".jpeg" && ((uint8_t)s[s.size() - 6] & 0xC0) == 0x80);
    CHECK(webHides(".x") && webHides("0123456789abcdef.down") && !webHides("0123456789abcdeg.down") && !webHides("a.part")); CHECK(webPercent("а b.gpx") == "%D0%B0%20b.gpx"); CHECK(webList({{"a\"b", 4000000000u, false}, {"maps", 0, true}}, true) == "{\"more\":1,\"items\":[[\"a\\\"b\",4000000000,0],[\"maps\",0,1]]}" && webList({}, false) == "{\"items\":[]}");
    WebGate g; g.begin(417093); std::string c = g.code(); CHECK(c.size() == 6 && g.open(c)); for (int i = 0; i < 7; i++) CHECK(!g.open("000000")); CHECK(g.open(c)); for (int i = 0; i < 8; i++) g.open(""); CHECK(g.shut() && !g.open(c));
    std::string sha(64, 'a'), js = "{\"maps\":[{\"file\":\"bulgaria.l2m\",\"bg\":\"България\",\"en\":\"Bulgaria\",\"date\":20261216,\"size\":258000000,\"sha256\":\"" + sha + "\"},{\"file\":\"../x.l2m\",\"size\":5,\"sha256\":\"" + sha + "\"},{\"file\":\"y.l2m\",\"size\":5}]}"; std::vector<ReadyMap> m; readyMaps(js.data(), js.size(), m);
    CHECK(m.size() == 1 && m[0].bg == "България" && m[0].date == 20261216 && m[0].size == 258000000 && m[0].sha[31] == 0xAA); for (size_t i = 0; i < js.size(); i++) readyMaps(js.data(), i, m);
    if (FILE* f = fopen((OUT + "/page.html").c_str(), "w")) { fputs(webPage(false).c_str(), f); fclose(f); } if (FILE* f = fopen((OUT + "/page-en.html").c_str(), "w")) { fputs(webPage(true).c_str(), f); fclose(f); } }
  CHECK(urlText("Ab 1-Я") == "Ab%201-%D0%AF");
  { AirDay d; uint32_t t = 1000; CHECK(!d.count(t)); d.step(t, -110); for (int i = 0; i < 4 * 3600; i++) { d.add(100); d.step(t += 1000, i < 7200 ? -110 : -90); }   // a tenth of the time
    int n = AirDay::N; CHECK(d.count(t) == 16 && abs(d.hour(t) - 100) < 4); CHECK(abs(d.busy(n - 2, t) - 100) <= 5 && d.noise(n - 2, t) == -90 && d.noise(n - 12, t) == -110); d.step(t += 26 * 3600000u, 0); CHECK(d.count(t) == n && !d.hour(t) && !d.busy(n - 1, t) && !d.noise(3, t)); }
  { GpsWatch w; uint32_t t = 0xFFFFF000; int r = 0; GpsWatch::Do d = GpsWatch::KEEP; for (int i = 0; i < 3600; i++) { d = w.step(t += 1000, true, false, 0); if (d == GpsWatch::RESTART) r++; else if (d) break; } CHECK(r == 3 && d == GpsWatch::TELL_DEAF && w.gaveUp());   // deaf: three new starts, then it says so, once
    CHECK(w.step(t += 1000, true, false, 0) == GpsWatch::KEEP); w.step(t += 1000, true, false, 4); CHECK(!w.gaveUp() && !w.tries()); w.step(t += 1000, false, false, 0); r = 0; for (int i = 0; i < 120; i++) { d = w.step(t += 1000, true, true, 0); if (d == GpsWatch::RESTART) r++; else if (d) break; } CHECK(r == 3 && d == GpsWatch::TELL_SHORT); 
    GpsWatch g; for (int i = 0; i < 3600; i++) CHECK(g.step(t += 1000, true, false, i % 100 == 50 ? 3 : 0) == GpsWatch::KEEP); }
  { uint8_t b[GPS_AID_LEN]; CHECK(!gpsAid(b, false, 0, 0, 0, 0)); CHECK(gpsAid(b, true, 42.7, 23.3, NOW, 60) == GPS_AID_LEN); double la, tow; uint16_t wk; memcpy(&la, b + 6, 8); memcpy(&tow, b + 30, 8); memcpy(&wk, b + 58, 2);
    CHECK(la == 42.7 && b[61] == (0x01 | 0x02 | 0x20 | 0x40)); CHECK(wk * 604800.0 + tow == NOW - 315964800.0 + 18); }
}
static const char* const RINEX =
  "     2.11           N: GPS NAV DATA                         RINEX VERSION / TYPE\n"
  "                                                            END OF HEADER\n"
  " 1 26 12 26 14  0  0.0 9.939260780811D-05-7.389644451905D-12 0.000000000000D+00\n"
  "    1.160000000000D+02 1.580937500000D+02 4.173030966347D-09-2.796919580779D+00\n"
  "    8.178874850273D-06 2.457865630277D-03 9.572133421898D-06 5.153730964661D+03\n"
  "    5.688000000000D+05 2.607703208923D-08-2.132341570117D+00 1.117587089539D-08\n"
  "    9.555873949992D-01 1.940312500000D+02 1.621648377421D-01-7.961045895231D-09\n"
  "    1.710785546799D-10 1.000000000000D+00 2.450000000000D+03 0.000000000000D+00\n"
  "    2.000000000000D+00 0.000000000000D+00-9.313225746155D-09 8.840000000000D+02\n"
  "    5.616250000000D+05 4.000000000000D+00\n"
  " 1 26 12 26 12  0  0.0 9.944615885615D-05-7.389644451905D-12 0.000000000000D+00\n"
  "    1.150000000000D+02 1.572187500000D+02 4.305893643468D-09 2.436154884544D+00\n"
  "    8.115544915199D-06 2.458735485561D-03 9.631738066673D-06 5.153729360580D+03\n"
  "    5.616000000000D+05-3.539025783539D-08-2.132283996976D+00 1.676380634308D-08\n"
  "    9.555858516206D-01 1.873750000000D+02 1.621312125701D-01-8.028905864728D-09\n"
  "    1.692927660089D-10 1.000000000000D+00 2.450000000000D+03 0.000000000000D+00\n"
  "    2.000000000000D+00 0.000000000000D+00-9.313225746155D-09 8.830000000000D+02\n"
  "    5.544240000000D+05 4.000000000000D+00\n"
  "32 26 12 26 13 59 44.0 4.180204123259D-04 1.534772309242D-11 0.000000000000D+00\n"
  "    4.000000000000D+01-1.356875000000D+02 4.368753404686D-09-9.749945627914D-01\n"
  "   -6.835907697678D-06 1.001126645133D-02 6.617978215218D-06 5.153645521164D+03\n"
  "    5.687840000000D+05-5.401670932770D-08-1.163618777050D-01 2.328306436539D-07\n"
  "    9.717971300397D-01 2.578125000000D+02-1.950665012753D+00-8.134624554050D-09\n"
  "   -1.885792836555D-10 1.000000000000D+00 2.450000000000D+03 0.000000000000D+00\n"
  "    2.000000000000D+00 0.000000000000D+00 9.313225746155D-10 4.000000000000D+01\n"
  "    5.616240000000D+05 4.000000000000D+00\n";
// where the satellites are: a piece of the real file of 26 December 2026
static void orbitTests() {
  const uint32_t T = utcOf(2026, 12, 26, 14, 20, 0); char p[48]; Orbits o; uint8_t b[Orbits::LEN]; int i = 0;
  CHECK(T == 1798294800); orbitsPath(T, p); CHECK(!strcmp(p, "rinex/2026/360/brdc3600.26n.gz")); orbitsPath(utcOf(2028, 12, 31, 23, 59, 59), p); CHECK(!strcmp(p, "rinex/2028/366/brdc3660.28n.gz")); orbitsPath(utcOf(2027, 1, 1, 0, 0, 0), p); CHECK(!strcmp(p, "rinex/2027/001/brdc0010.27n.gz"));
  CHECK(httpDate("Sat, 26 Dec 2026 14:20:00 GMT") == T); CHECK(!httpDate("") && !httpDate("Sat, 26 Foo 2026 14:20:00 GMT") && !httpDate("Sat, 26 anF 2026 14:20:00 GMT") && !httpDate("Sat, 26 Dec 1999 14:20:00 GMT"));
  CHECK(o.add(RINEX, strlen(RINEX), T) == 3 && o.count(T) == 2 && !o.count(0) && !o.count(T + 5 * 3600) && o.count(T + 3 * 3600) == 2);
  CHECK(o.sat[0].toe == utcOf(2026, 12, 26, 13, 59, 42));      // the nearer of the two; its hour is in the time of the GPS, 18 s ahead
  CHECK(o.next(i, T, b) == Orbits::LEN && i == 1 && b[0] == 0xBA && b[1] == 0xCE && b[2] == 72 && b[4] == 8 && b[5] == 7 && b[6 + 68] == 1 && b[6 + 69] == 3);
  auto u = [&](int at) { uint32_t v; memcpy(&v, b + 6 + at, 4); return v; }; uint32_t s = 0, c = 0x07080048; for (int k = 4; k < 72; k += 4) s += u(k); for (int k = 0; k < 72; k += 4) c += u(k); CHECK(u(0) == s && u(72) == c);
  CHECK((u(48) & 0xFFFF) * 16 == 568800 + 18 - 18 && u(52) * 16 == 568800);                                  // Saturday, 14:00
  CHECK(o.next(i, T, b) == Orbits::LEN && i == 32 && b[6 + 68] == 32 && !o.next(i, T, b));
  std::string r = RINEX; Orbits q; for (size_t n = 0; n < r.size(); n += 7) { Orbits x; x.add(r.data(), n, T); CHECK(x.count(T) <= 2); }      // broken off anywhere
  for (size_t n = 150; n < r.size(); n += 11) { std::string y = r; y[n] = '*'; Orbits x; x.add(y.data(), y.size(), T); CHECK(x.count(T) <= 2); }
  size_t at = r.find("\n 1 26 12 26 14"); std::string sick = r; for (int k = 0; k < 7; k++) at = sick.find('\n', at + 1); if (at != std::string::npos) sick.replace(sick.rfind('\n', at - 1) + 23, 18, "1.000000000000D+00"); q.add(sick.data(), sick.size(), T); CHECK(q.sat[0].toe == utcOf(2026, 12, 26, 11, 59, 42));      // not healthy: the one before
  uint8_t g[40] = {0x1F, 0x8B, 8, 8, 0, 0, 0, 0, 0, 3, 'a', 'b', 0, 1}; CHECK(gzStart(g, 40) == 13); g[3] = 0; CHECK(gzStart(g, 40) == 10); g[1] = 0; CHECK(!gzStart(g, 40)); g[1] = 0x8B; g[3] = 4; g[10] = 200; CHECK(!gzStart(g, 40)); CHECK(!gzStart(g, 5));
}
static void saverTests() {
  const uint32_t MIN = 60000; uint32_t t0 = 0xFFFFFFFF - 5 * MIN;   // over the end of the milliseconds
  { BtSaver s; BtSaver::In i; i.idle_min = 30; i.screen = true; uint32_t t = t0;
    auto run = [&](uint32_t min) { BtSaver::Do d = BtSaver::KEEP; for (uint32_t k = 0; k < min * 60 && d == BtSaver::KEEP; k++) d = s.step(t += 1000, i); return d; };
    CHECK(run(40) == BtSaver::KEEP); i.screen = false; uint32_t a = t; CHECK(run(10) == BtSaver::SLEEP && t - a >= 3 * MIN - 1000 && t - a <= 3 * MIN + 1000); i.down = true;   // lit for longer than the wait: three minutes more
    CHECK(run(60) == BtSaver::KEEP); i.screen = true; i.busy = true; CHECK(run(1) == BtSaver::KEEP); i.busy = false; CHECK(run(1) == BtSaver::WAKE); i.down = false; i.screen = false; a = t; CHECK(run(10) == BtSaver::SLEEP && t - a >= 3 * MIN - 1000);
    i.linked = true; CHECK(run(100) == BtSaver::KEEP); i.linked = false; a = t; CHECK(run(29) == BtSaver::KEEP && run(2) == BtSaver::SLEEP);
    i.linked = true; run(1); i.linked = false; i.down = i.busy = true; CHECK(run(5) == BtSaver::KEEP); i.busy = false; CHECK(run(1) == BtSaver::WAKE);   // Wi-Fi took its place for a while
    i.down = true; i.idle_min = 0; CHECK(run(1) == BtSaver::WAKE); i.down = false; CHECK(run(500) == BtSaver::KEEP);
    i.off = i.screen = true; CHECK(run(1) == BtSaver::KEEP); i.screen = false; CHECK(run(1) == BtSaver::SLEEP); i.down = true; i.screen = true; CHECK(run(50) == BtSaver::KEEP); }
  for (uint32_t step : GPS_STEP_S) {   // a receiver that tells the place at each full second, heard only while we listen
    GpsPace p; uint32_t t = t0, fix = 0, on = 0, worst = 0, got = t; bool have = false;
    for (int i = 0; i < 720000; i++) {
      t += 10; bool l = p.step(t, true, step, have, fix); on += l;
      if (l && t % 1000 < 10) { if (have && i > 2000 && t - got > worst) worst = t - got; fix = got = t; have = true; }
      if (!l && step > 1) CHECK(p.left(t) <= step * 1000);
    }
    int pct = on / 7200; printf("gps every %u s: listens %d %% of the time, at most %u ms between two\n", (unsigned)step, pct, (unsigned)worst);
    CHECK(worst <= step * 1000 + 2100 && (step == 1 ? pct == 100 : pct <= (int)(110 / step + 2)));
  }
  { GpsPace p; uint32_t t = 5, on = 0; for (int i = 0; i < 60000; i++) on += p.step(t += 10, true, 10, false, 0); CHECK(on > 60000 * 25 / 100 && on < 60000 * 40 / 100);   // it finds nothing: after the first minute short looks, not all the time
    CHECK(!p.step(t, false, 10, false, 0)); CHECK(p.step(t + 10, true, 10, false, 0)); }
}

static void holdWake(App& a, uint32_t& t) {   // held for over two seconds
  a.wakeDown(t += 100); for (int i = 0; i < 25; i++) { a.tick(t += 100); shot(a, i == 12 ? "05b-hold" : "x"); }
  a.wakeUp(t += 100); a.tick(t += 20);
}
// 0.17b: the first new message, quotes, signs, the cursor, who passed it on, kinds of people, the torch, QR codes, saved radios, what User does
// the menu: what stands in the bar and on top is chosen, regions
template <class F> static void menuTests(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); shot(a, "x"); return; } } tap(bg); };
  const Settings before = a.set; const int font = a.set.nav; int listed = 0;
  a.go(S_SETTINGS); shot(a, "x"); reach("Екран и меню"); reach("Меню и долна лента"); CHECK(a.screen() == S_LAYOUT); shot(a, "Q2-layout");
  a.set.tabs[0] = 0; a.set.tabs[1] = 1; a.set.tabs[2] = 2; tap("Втори бутон"); CHECK(a.screen() == S_PICKFN); shot(a, "Q3-pick"); reach("Карта"); CHECK(a.screen() == S_LAYOUT && a.set.tabs[0] == 2 && a.set.tabs[2] == 0);   // they change places
  a.scrollTo(400); shot(a, "x"); reach("Любим 2"); reach("Ефир"); CHECK(a.set.favs[1] == FN_AIR);
  a.scrollTo(0); shot(a, "x"); for (int i = 0; i < 3; i++) { tap("Подредба"); a.tick(t += 3000); shot(a, "x"); a.go(S_MORE); for (int n = 0; n < 3; n++) { a.set.nav = n; a.changed(); shot(a, ("Q4-menu-" + std::to_string(i) + std::to_string(n)).c_str()); } a.set.nav = font; a.go(S_LAYOUT); shot(a, "x"); }
  // every part opens from the menu and from the bar, and "back" returns there
  for (int f = 0; f < FN_COUNT; f++) for (int from = 0; from < 2; from++) {
    if (f == FN_USB || f == FN_FORMAT || f == FN_ERASE) continue;
    a.set.favs[0] = f; a.set.favs[1] = f == FN_AIR ? FN_TALK : FN_AIR; a.set.favs[2] = 0; a.set.favs[3] = 1; a.set.tabs[0] = f; a.set.tabs[1] = f == 1 ? 0 : 1; a.set.tabs[2] = f == 2 ? 0 : 2;
    a.go(from ? S_HOME : S_MORE); shot(a, "x"); int known = missing_texts; const char* l = tr(FNS[f].brief, a.set.lang); missing_texts = known; tap(l); shot(a, "x");
    CHECK(a.screen() == FNS[f].scr || f == FN_SOS || f == FN_WEB);
    if (f > FN_MAP && f != FN_SOS && f != FN_WEB && f != FN_TORCH) { tap("Назад"); if (a.screen() != (from ? S_HOME : S_MORE)) printf("back from %d\n", f); CHECK(a.screen() == (from ? S_HOME : S_MORE)); }
    a.go(S_HOME); a.tick(t += 4000);
  }
  a.set = before; h.webStop(); a.go(S_MORE); shot(a, "x");
  // the same out of the three lists of the menu, and from the list on to the menu
  static const char* const LISTS[] = {"Група и безопасност", "Мрежа", "Инструменти"};
  for (int m = 0; m < 3; m++) for (int f = FN_MAP + 1; f < FN_COUNT; f++) {
    if (f == FN_USB || f == FN_WEB || f == FN_FORMAT) continue;
    a.go(S_MORE); shot(a, "x"); tap(LISTS[m]); shot(a, "x"); CHECK(a.screen() == S_MENU);
    int known = missing_texts; const char* l = tr(FNS[f].t, a.set.lang); missing_texts = known; bool in = false;
    for (int y = 0; y < 800 && !in; y += 40) { a.scrollTo(y); shot(a, "x"); in = a.has(l); }
    if (!in) continue;
    listed++; tap(FNS[f].t); shot(a, "x"); CHECK(a.screen() == FNS[f].scr); tap(f == FN_TORCH ? "Угаси" : "Назад"); shot(a, "x"); CHECK(a.screen() == S_MENU);
    tap("Назад"); shot(a, "x"); if (a.screen() != S_MORE) printf("no way out of the list after %s\n", FNS[f].t); CHECK(a.screen() == S_MORE); a.tick(t += 4000);
  }
  CHECK(listed == FN_COUNT - FN_MAP - 1 - 3);   // the row SOS opens its screen and calls nobody
  // regions: a common one, and another for one channel
  tap("Настройки"); shot(a, "x"); reach("Радио и региони"); reach("Регион"); CHECK(a.screen() == S_REGION); shot(a, "Q5-region"); tap("Друг регион"); CHECK(a.screen() == S_KEYS); shot(a, "x");
  for (const char* p = "sofia"; *p; p++) { a.tapKey(t += 300, a.set.lang_en ? *p : *p); a.tick(t += 60); shot(a, "x"); } shot(a, "Q6-region-typed"); tap("Готово"); CHECK(h.region_ == "sofia" && a.screen() == S_REGION); shot(a, "Q7-region-set"); tap("Назад"); CHECK(a.screen() == S_RADIO);
  h.chans[1] = "00112233445566778899AABBCCDDEEFF"; int ch = st.find(key('c', 1)); a.openChat(ch, S_CHATS); shot(a, "x"); tap("Подробности"); shot(a, "x"); reach("Регион"); CHECK(a.screen() == S_REGION); tap("Без регион"); CHECK(a.channelRegion(key('c', 1)) && !*a.channelRegion(key('c', 1))); shot(a, "Q8-region-channel"); tap("Общият"); CHECK(!a.channelRegion(key('c', 1))); tap("Назад"); CHECK(a.screen() == S_CONTACT); h.chans.erase(1);
  h.region_ = ""; memset(a.set.regions, 0, sizeof(a.set.regions)); a.tick(t += 4000); a.go(S_MORE); shot(a, "x");
}

// 0.24b: the timer "I am back", the group, my repeaters, the diagnosis, rooms, coverage, a place for a repeater
struct Bytes : MapSource { std::vector<uint8_t> v; bool read(uint32_t o, void* to, uint32_t n) override { if (o + (size_t)n > v.size()) return false; memcpy(to, v.data() + o, n); return true; } };
static Bytes hillFile(double top, double left, int cols, int rows, float (*f)(double, double)) {   // the same format as map/gen_heights.py writes
  Bytes b; auto u32 = [&](uint32_t x) { for (int i = 0; i < 4; i++) b.v.push_back(x >> 8 * i); };
  for (char c : {'L', '2', 'H', '1'}) b.v.push_back(c);
  u32((int32_t)lround(top * 1e6)); u32((int32_t)lround(left * 1e6)); u32(833); u32(cols); u32(rows); u32(0); u32(0);
  size_t at = b.v.size(); for (int i = 0; i < cols * rows; i++) u32(0);
  for (int r = 0; r < rows; r++) for (int c = 0; c < cols; c++) {
    int v[33 * 33], low = 99999, high = 0; for (int y = 0; y < 33; y++) for (int x = 0; x < 33; x++) { int h = lroundf(f(top - (r * 32 + y) * 833e-6, left + (c * 32 + x) * 833e-6)); v[y * 33 + x] = h; low = std::min(low, h); high = std::max(high, h); }
    int bits = 0; while ((high - low + 1) / 2 >> bits) bits++;
    uint32_t o = b.v.size(); for (int i = 0; i < 4; i++) b.v[at + 4 * (r * cols + c) + i] = o >> 8 * i;
    b.v.push_back(low & 255); b.v.push_back(low >> 8); b.v.push_back(bits); b.v.push_back(0);
    std::vector<uint8_t> d((33 * 33 * bits + 7) / 8); for (int i = 0; i < 33 * 33; i++) for (int k = 0; k < bits; k++) if ((v[i] - low + 1) / 2 >> k & 1) d[(i * bits + k) / 8] |= 1 << (i * bits + k) % 8;
    b.v.insert(b.v.end(), d.begin(), d.end());
  }
  return b;
}
static float ridge(double lat, double lon) { (void)lat; double d = (lon - 23.40) / .02; return 600 + 500 * exp(-d * d); }
template <class F> static void tests24(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); shot(a, "x"); return; } } tap(bg); };
  auto run = [&](int secs) { for (int i = 0; i < secs; i++) { Screen s = a.screen(); a.tick(t += 1000); if (NOW) NOW++; if (a.locked()) { a.userPress(t += 5); a.userPress(t += 200); a.go(s); } } shot(a, "x"); };
  const Settings before = a.set; const int g0 = h.g; const float la = h.lat, lo = h.lon; const uint32_t now0 = NOW; const std::vector<Person> ppl0 = h.ppl; const bool card0 = h.card; const std::string pw0 = h.pw; h.g = 2; h.lat = 42.65; h.lon = 23.30; a.set.off_after = 3;
  // "I am back"
  a.set.back_to = ConvKey{}; a.go(S_BACKHOME); shot(a, "R0-back"); tap("Тръгвам"); CHECK(!a.set.back_state); a.tick(t += 3000); shot(a, "x"); tap("Кой да научи"); CHECK(a.screen() == S_CHATS); shot(a, "x"); tap("Рая"); CHECK(a.screen() == S_BACKHOME && a.set.back_to.kind); shot(a, "R1-back-who");
  for (int i = 0; i < 3; i++) { tap("− 30 мин"); shot(a, "x"); } size_t n = h.sent.size(); tap("Тръгвам"); CHECK(a.set.back_state == 1 && a.set.back_at == NOW + 1800); a.tick(t += 3000); shot(a, "R2-back-runs"); a.go(S_HOME); run(1495); CHECK(a.screen() == S_HOME); run(10); CHECK(a.screen() == S_BACKHOME && a.set.back_state == 1 && h.sent.size() == n); shot(a, "R3-back-soon");
  a.go(S_HOME); run(300); CHECK(a.set.back_state == 2 && h.sent.size() == n + 1); double x, y; CHECK(findCoords(h.sent.back().c_str(), x, y) && fabs(x - 42.65) < .001); run(905); CHECK(h.sent.size() == n + 2); a.go(S_BACKHOME); a.tick(t += 3000); shot(a, "R4-back-late"); a.screenOff(t += 100); shot(a, "R4-back-lock"); a.userPress(t += 100); a.userPress(t += 200); a.go(S_BACKHOME); shot(a, "x");
  tap("Дай ми още 30 минути"); CHECK(a.set.back_state == 1); run(1801); CHECK(a.set.back_state == 2 && h.sent.size() == n + 3); a.go(S_BACKHOME); shot(a, "x"); tap("Прибрах се"); CHECK(!a.set.back_state && h.sent.size() == n + 4); CHECK(!findCoords(h.sent.back().c_str(), x, y)); shot(a, "x"); a.tick(t += 4000);
  // the group
  a.go(S_MORE); shot(a, "x"); a.set.team = ConvKey{}; h.wheres.clear(); a.go(S_TEAM); shot(a, "R5-group-off"); tap("Включи групата"); CHECK(!a.set.team_on); a.tick(t += 3000); shot(a, "x"); tap("Канал на групата"); CHECK(a.screen() == S_CHATS); shot(a, "R6-group-channel"); tap("Планина"); CHECK(a.screen() == S_TEAM && a.set.team == key('c', 1)); shot(a, "x"); tap("Включи групата"); CHECK(a.set.team_on); a.tick(t += 3000); shot(a, "R7-group-empty"); CHECK(h.wheres.size() == 1);
  std::vector<uint8_t> w = h.wheres[0]; CHECK(w.size() == 15 + strlen(h.nodeName())); a.groupData(t, key('c', 1), w.data(), w.size()); shot(a, "x"); CHECK(!a.has("На картата"));   // it is our own
  auto from = [&](const char* name, double lat, double lon, int bat, bool sos) { std::vector<uint8_t> d(15); int32_t p = lround(lat * 1e6), q = lround(lon * 1e6); d[0] = 1; for (int i = 0; i < 4; i++) { d[1 + i] = NOW >> 8 * i; d[5 + i] = (uint32_t)p >> 8 * i; d[9 + i] = (uint32_t)q >> 8 * i; } d[13] = bat; d[14] = sos; d.insert(d.end(), name, name + strlen(name)); a.groupData(t, key('c', 1), d.data(), d.size()); };
  from("Иво", 42.6512, 23.3015, 71, false); from("Мария Петрова", 42.6495, 23.2990, 255, false); a.groupData(t, key('c', 2), w.data(), w.size()); a.groupData(t, key('c', 1), w.data(), 9); shot(a, "R8-group"); CHECK(a.has("Иво"));
  { Msg m; m.text = "Стоян: Място: 42.65300, 23.30400"; m.ts = NOW; int c = st.ensure(key('c', 1), nullptr); m.id = st.add(c, m); a.newMessage(t, c, m); } from("Иво", 42.6580, 23.3040, 70, false); run(10); shot(a, "R9-group-far"); a.scrollTo(400); shot(a, "R9b-group-rows"); run(1000); a.scrollTo(0); shot(a, "RA-group-silent"); a.screenOff(t += 100); shot(a, "RA-lock"); a.userPress(t += 100); a.userPress(t += 200); a.go(S_TEAM); shot(a, "x");
  a.scrollTo(400); shot(a, "x"); h.cots.clear(); reach("Към TAK по Wi-Fi"); CHECK(a.set.tak); run(40); CHECK(h.cots.size() == 4 && h.cots[1].find("callsign=\"Иво\"") != std::string::npos && h.cots[0].find("<point lat=\"42.65") != std::string::npos); shot(a, "RB-group-tak"); from("Иво", 42.6513, 23.3016, 70, true); a.scrollTo(0); shot(a, "RC-group-sos"); tap("На картата"); CHECK(a.screen() == S_MAP); shot(a, "RD-group-map"); a.go(S_TEAM); shot(a, "x");
  // his clock was set back a day: an older time right after a newer one is a late copy, a minute and a half later it is him
  NOW -= 86400; from("Иво", 42.6600, 23.3016, 70, false); run(16); CHECK(h.cots[1].find("lat=\"42.651300\"") != std::string::npos); run(90); from("Иво", 42.6600, 23.3016, 70, false); run(16); CHECK(h.cots[1].find("lat=\"42.660000\"") != std::string::npos); NOW += 86400;
  // the longest line there is: far away, SOS, a while ago
  a.scrollTo(0); from("Иво", 43.9900, 26.8000, 100, true); a.go(S_TEAM); shot(a, "RC2-group-far"); run(780); a.go(S_TEAM); shot(a, "RC3-group-far-old"); CHECK(!a.cuts);
  a.scrollTo(900); shot(a, "x"); reach("Спри групата"); CHECK(!a.set.team_on); run(20); CHECK(h.tak_stops == 1); a.set.tak = 0;
  // my repeaters
  h.pw = "abc"; h.card = card0; a.go(S_MORE); shot(a, "x"); a.go(S_BOARD); shot(a, "RE-board-empty"); tap("Добави рипитър"); CHECK(a.screen() == S_REPS); shot(a, "x"); tap("Копитото"); CHECK(a.screen() == S_BOARD && a.set.board[0].kind); shot(a, "x"); a.go(S_HOME);
  h.tried = ""; h.subs = 0; run(4); a.repAnswer(RW_LOGIN, "", nullptr, true); run(12); CHECK(h.subs == 1); a.subscribed(t, true, 3600); run(12); { RepStats s{}; s.mv = 3920; s.noise = -112; s.up_s = 90000; a.repAnswer(RW_STATUS, "", &s, false); } a.boardPushed(t, a.set.board[0], 3910, 124); a.go(S_BOARD); a.finishAnim(); shot(a, "RF-board"); CHECK(!a.locked());
  a.boardPushed(t, a.set.board[0], 3420, 80); shot(a, "RG-board-low"); run(2900); CHECK(h.subs == 2); a.subscribed(t, false, 0); a.repAnswer(RW_SUBSCRIBE, nullptr, nullptr, false); for (int i = 0; i < 6; i++) { run(1000); a.repAnswer(RW_STATUS, nullptr, nullptr, false); a.repAnswer(RW_LOGIN, nullptr, nullptr, false); } a.go(S_BOARD); shot(a, "RH-board-lost");
  // the diagnosis of one
  tap("Копитото"); shot(a, "x"); if (a.screen() == S_REP) { a.repAnswer(RW_LOGIN, "", nullptr, true); RepStats s{}; s.mv = 3920; a.repAnswer(RW_STATUS, "", &s, true); shot(a, "x"); tap("Действия"); shot(a, "x"); } reach("Диагноза"); CHECK(a.screen() == S_DIAG); a.tick(t += 4000); shot(a, "RI-diagnose"); tap("Бърза, около 2 минути"); CHECK(!h.cmds.empty() && h.cmds.back() == "diagnose start quick"); a.repAnswer(RW_COMMAND, "OK - quick ~80 s", nullptr, false); run(21); CHECK(!h.cmds.empty() && h.cmds.back() == "diagnose"); a.repAnswer(RW_COMMAND, "run quick 4/6 noise 25s 42%", nullptr, false); shot(a, "RJ-diagnose-runs");
  run(21); a.repAnswer(RW_COMMAND, "done quick 2w 1h", nullptr, false); run(1); CHECK(!h.cmds.empty() && h.cmds.back() == "diagnose result 1"); a.repAnswer(RW_COMMAND, "d1/2|v=1 m=q t=1799990000 up=86400 bm=4012 btx=3680 sag=332 txp=22 nfn=-117 nfa=-113", nullptr, false); run(1); CHECK(!h.cmds.empty() && h.cmds.back() == "diagnose result 2"); a.repAnswer(RW_COMMAND, "d2/2|rx=41 ce=3 nb=1 sb=26 w=power,antenna", nullptr, false); a.tick(t += 4000); shot(a, "RK-diagnose-result"); CHECK(!a.has(tr("Спри", a.set.lang))); a.scrollTo(500); shot(a, "x"); tap("Провери пак"); a.repAnswer(RW_COMMAND, "Unknown command", nullptr, false); shot(a, "RL-diagnose-old"); tap("Назад"); CHECK(a.screen() == S_REP);
  // a room
  { Person p{}; p.key = key('d', 77); strcpy(p.name, "Стая Рила"); p.type = 3; p.hops = 1; p.heard = NOW; h.ppl.push_back(p); } h.rooms.clear(); int rm = st.ensure(key('d', 77), "Стая Рила"); a.openChat(rm, S_CHATS); shot(a, "RM-room-out"); tap("Влез в стаята"); CHECK(a.screen() == S_KEYS); shot(a, "RN-room-password"); for (const char* q = "hut"; *q; q++) { a.tapKey(t += 300, *q); a.tick(t += 60); shot(a, "x"); } tap("Готово"); CHECK(h.room_pw == "hut" && a.screen() == S_CHAT);
  for (const char* q : {"Иво: снегът на Мальовица е до коляно", "Иво: веригите трябват", "A1B2C3D4: благодаря, тръгваме"}) { Msg m; m.text = q; m.ts = NOW; m.id = st.add(rm, m); a.newMessage(t += 100, rm, m); } shot(a, "RO-room"); a.go(S_CHATS); shot(a, "x");
  // written on the phone
  int raya = st.ensure(key('d', 1), nullptr), cnt = st.at(raya).count; CHECK(a.fromPhone(key('d', 1), nullptr, NOW, "От телефона", ST_SENT)); CHECK(st.at(raya).count == cnt + 1 && st.at(raya).last.out && !st.at(raya).unread);
  // coverage
  h.card = true; h.near.clear(); a.go(S_COVER); shot(a, "RP-coverage"); int asked = h.asked; h.cov_file = ""; tap("Започни"); run(1); CHECK(h.asked == asked + 1); { Near q{}; strcpy(q.name, "=Хижа, Алеко"); q.snr_in4 = 30; q.snr_out4 = 24; h.near = {q}; } run(8); for (int i = 1; i < 14; i++) { h.lat += .0011; if (i == 5) h.near.clear(); if (i == 8) { Near q{}; strcpy(q.name, "Копитото"); q.snr_in4 = -30; q.snr_out4 = 4; h.near = {q}; } Packet p{}; p.rssi = -101; p.snr4 = 8; p.len = 30; p.at = t; a.packet(p); run(17); } a.finishAnim(); shot(a, "RQ-coverage-runs"); CHECK(h.asked == asked + 14); run(61); CHECK(h.cov_file.find(",6,") != std::string::npos && h.cov_file.find(",0,") != std::string::npos && h.cov_file.find(",5,") != std::string::npos && h.cov_file.find(",'=Хижа  Алеко,") != std::string::npos);
  h.asked = asked; run(100); CHECK(h.asked == asked); tap("На картата"); CHECK(a.screen() == S_MAP); shot(a, "RR-coverage-map"); a.go(S_COVER); shot(a, "x"); tap("Спри записа"); a.tick(t += 4000); shot(a, "RS-coverage-done");
  // a place for a repeater
  Bytes hf = hillFile(42.80, 23.10, 20, 10, ridge); CHECK(h.hills.open(&hf)); CHECK(fabsf(h.hills.at(42.65, 23.40) - 1100) < 4 && fabsf(h.hills.at(42.701, 23.2) - 600) < 3 && h.hills.at(43.9, 23.4) == NO_HEIGHT); h.hilly = true; h.lat = 42.65; h.lon = 23.30; { Person p{}; p.key = key('d', 78); strcpy(p.name, "Връх отсреща"); p.type = 2; p.heard = NOW; p.has_pos = true; p.lat = 42.65; p.lon = 23.50; h.ppl.push_back(p); }
  a.go(S_MOUNT); shot(a, "RT-mount"); tap("Връзка до"); CHECK(a.screen() == S_PICKSITE); shot(a, "RU-mount-pick"); auto over = [&] { int k = missing_texts; const char* kt = missing_text; reach("Връх отсреща"); missing_texts = k; missing_text = kt; }; over(); CHECK(a.screen() == S_MOUNT); tap("Добави място"); shot(a, "x"); tap("Тук, където съм"); CHECK(a.screen() == S_PROFILE); shot(a, "RV-profile-blocked"); for (int i = 0; i < 9; i++) { int n0 = 0; (void)n0; a.tapLabel(t += 300, "+"); a.tick(t += 60); shot(a, "x"); } shot(a, "RW-profile-higher");
  h.near.clear(); { Near q{}; strcpy(q.name, "Копитото"); q.snr_in4 = 30; q.snr_out4 = 24; h.near = {q}; } run(2); tap("Измери"); run(8); shot(a, "RX-profile-measured"); tap("Назад"); h.lon = 23.405; run(2); tap("Добави място"); shot(a, "x"); tap("Тук, където съм"); shot(a, "RY-profile-free"); tap("Назад"); shot(a, "RZ-mount-two"); CHECK(h.files.count("/l2sites")); h.hilly = false; reach("Връзка до"); over(); { int k = missing_texts; const char* kt = missing_text; std::string one = std::string(tr("Място ", a.set.lang)) + "1"; tap(one.c_str()); missing_texts = k; missing_text = kt; } shot(a, "Ra-profile-no-heights"); tap("Назад"); shot(a, "x"); tap("Изтрий местата"); shot(a, "x");
  h.near.clear(); h.stat = 0; h.hills.close(); h.ppl = ppl0; h.pw = pw0; h.card = card0; a.set = before; h.g = g0; h.lat = la; h.lon = lo; NOW = now0; a.tick(t += 4000); a.go(S_MORE); shot(a, "x"); a.screenOff(t += 10); a.userPress(t += 100); a.userPress(t += 200); a.go(S_MORE); shot(a, "x");
}

// what came with 0.27b: the spare copy, on real files
static bool pairOk(const uint8_t* k) { for (int i = 0; i < 32; i++) if (k[i] != (uint8_t)(k[32 + i] ^ 0x5A)) return false; return true; }
static std::string keyFile(int n) { std::string s(128, 'n'); for (int i = 0; i < 32; i++) { s[32 + i] = n * 7 + i; s[i] = s[32 + i] ^ 0x5A; } return s; }
static void spareTests() {
  char d[] = "/tmp/l2spareXXXXXX"; CHECK(mkdtemp(d)); const std::string m = std::string(d) + "/m", c = std::string(d) + "/c"; mkdir(m.c_str(), 0777); mkdir((m + "/identity").c_str(), 0777);
  auto put = [&](const std::string& n, const std::string& s) { FILE* f = fopen(n.c_str(), "wb"); fwrite(s.data(), 1, s.size(), f); fclose(f); };
  auto get = [&](const std::string& n) { std::string s; if (FILE* f = fopen(n.c_str(), "rb")) { int k; while ((k = fgetc(f)) != EOF) s += (char)k; fclose(f); } else s = "none"; return s; };
  const std::string K = m + "/identity/_main.id", P = m + "/prefs.json", C = m + "/contacts3", U = m + "/l2ui", H = m + "/channels2"; uint32_t t = 0;
  auto work = [&](Spare& s, int secs) { int n = 0; for (uint32_t end = t + secs * 1000; t < end; t += 20) n += s.step(t); return n; };
  uint8_t mark = SM_NEW;
  { Spare s(m.c_str(), c.c_str(), pairOk); CHECK(s.start(mark) == 0 && mark == SM_USED); }                      // the first start: nothing to say
  const std::string people(152 * 60, 'p'), chans(68 * 3, 'c'); put(K, keyFile(1)); put(P, "{\"a\":1}"); put(C, people); put(U, "settings"); put(H, chans);
  { Spare s(m.c_str(), c.c_str(), pairOk); CHECK(s.start(mark) == 0); CHECK(work(s, 60) > 5); CHECK(get(c + "/key").size() == 140 && get(c + "/contacts").size() == people.size() + 12); CHECK(work(s, 60) == 0);
    put(U, "settings two"); work(s, 5); CHECK(get(c + "/ui").size() == 20); work(s, 40); CHECK(get(c + "/ui").size() == 24);                                                                        // ten seconds after the change
    std::string q = people; q[5] = 'x'; put(C, q); struct timespec ts[2] = {{5000, 0}, {5000, 0}}; utimensat(AT_FDCWD, C.c_str(), ts, 0); work(s, 120); CHECK(get(c + "/contacts")[5] == 'p'); work(s, 600); CHECK(get(c + "/contacts")[5] == 'x');   // heard again: it can wait
    q += std::string(152, 'n'); put(C, q); work(s, 40); CHECK(get(c + "/contacts").size() == q.size() + 12);                                                                                       // a new one cannot
    put(P, "{\"a\":"); work(s, 40); CHECK(get(c + "/prefs").substr(0, 7) == "{\"a\":1}"); put(P, "{\"a\":1}"); work(s, 40);                                                                       // a damaged one never takes the place of a good copy
    put(U, "at the end"); s.finish([] {}); CHECK(get(c + "/ui").substr(0, 10) == "at the end"); }
  const std::string q = get(C);
  auto start = [&](uint8_t& k) { Spare s(m.c_str(), c.c_str(), pairOk); return s.start(k); };
  unlink(K.c_str()); CHECK(start(mark) == SN_KEY && get(K) == keyFile(1)); { std::string b = keyFile(1); b[3] ^= 1; put(K, b); } CHECK(start(mark) == SN_KEY && get(K) == keyFile(1)); put(K, "short"); CHECK(start(mark) == SN_KEY);
  put(P, ""); put(C, q.substr(0, 1000)); unlink(H.c_str()); put(U, ""); CHECK(start(mark) == (SN_SETTINGS | SN_CONTACTS | SN_CHANNELS) && get(P) == "{\"a\":1}" && get(C) == q && get(H) == chans && get(U) == "at the end"); CHECK(start(mark) == 0);
  unlink(P.c_str()); put(P + ".tmp", "{\"b\":22}"); CHECK(start(mark) == 0 && get(P) == "{\"b\":22}");                          // the newer one was only not renamed yet
  { std::string b = get(c + "/key"); b[40] ^= 4; put(c + "/key", b); unlink(K.c_str()); CHECK(start(mark) == SN_ASK && mark == SM_ASK && get(K) == "none"); put(K, keyFile(2)); CHECK(start(mark) == SN_ASK); }   // both are damaged: it asks, also after another restart
  mark = SM_USED; CHECK(start(mark) == 0); { Spare s(m.c_str(), c.c_str(), pairOk); s.finish([] {}); CHECK(get(c + "/key").substr(0, 128) == keyFile(2)); s.clear(); CHECK(get(c + "/key") == "none"); s.finish([] {}); CHECK(get(c + "/key") != "none"); }
  { Spare s(m.c_str(), c.c_str(), pairOk); put(C, ""); s.finish([] {}); unlink(C.c_str()); }  CHECK(start(mark) == 0);            // the last contact was deleted: it does not come back
  mark = SM_NEW; unlink(K.c_str()); unlink(U.c_str()); CHECK(start(mark) == 0 && mark == SM_USED && get(U) == "none" && get(c + "/ui") == "none");      // erased by its owner
  { srand(5); put(K, keyFile(3)); put(U, "abcdef"); Spare s(m.c_str(), c.c_str(), pairOk); s.finish([] {}); const std::string ok = get(c + "/key"); for (int i = 0; i < 400; i++) { std::string b = ok; if (i & 1) b[rand() % b.size()] ^= 1 << rand() % 8; else b.resize(rand() % b.size()); put(c + "/key", b); unlink(K.c_str()); mark = SM_USED; uint8_t r = start(mark); CHECK(r == SN_ASK && get(K) == "none"); } }
  std::string rm = std::string("rm -r ") + d; CHECK(!system(rm.c_str()));
}
template <class F> static void tests27(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  const Settings before = a.set; const int g0 = h.g; const float la = h.lat, lo = h.lon; const bool tx0 = h.tx; a.tick(t += 6000);
  // the first screen after something was lost
  for (int k : {(int)SN_ASK, SN_KEY | SN_SETTINGS | SN_CONTACTS | SN_CHANNELS | SN_REST, (int)SN_KEY}) {
    MemFs fs; MsgStore s2(fs); s2.begin(); SimHost h2; App b(s2, h2); uint32_t u = 1000; b.set = before; b.set.tested = 1; h2.news = k; h2.tx = k != SN_ASK; b.begin(u); for (int i = 0; i < 20; i++) { b.tick(u += 200); shot(b, "x"); }
    if (b.locked()) { b.userPress(u += 100); b.userPress(u += 200); b.tick(u += 200); shot(b, "x"); }
    CHECK(b.screen() == S_LOST); shot(b, k == SN_ASK ? "W0-lost-key" : k == SN_KEY ? "W2-back-key" : "W1-back-all");
    auto press = [&](const char* l) { if (!b.tapLabel(u += 500, tr(l, b.set.lang))) CHECK(!"no such button"); b.tick(u += 200); shot(b, "x"); };
    if (k == SN_ASK) { b.go(S_HOME); b.tick(u += 200); shot(b, "x"); CHECK(b.screen() == S_LOST && !h2.tx); press("Върни от копие на microSD"); CHECK(b.screen() == S_COPY); b.go(S_HOME); b.tick(u += 200); CHECK(b.screen() == S_LOST); shot(b, "x"); press("Продължи с нов ключ"); CHECK(h2.new_keys == 1 && h2.tx); }
    else { press("Добре"); CHECK(!h2.new_keys); }
    CHECK(b.screen() == S_HOME); b.tick(u += 5000); shot(b, "x"); CHECK(b.screen() == S_HOME);
  }
  // "all is well" waits until the radio can
  h.g = 2; h.lat = 42.65; h.lon = 23.30; a.set.back_to = key('d', 1); a.set.back_state = 2; a.set.back_at = NOW - 60; h.fail = false; h.tx = true; a.tick(t += 1000); a.go(S_BACKHOME); shot(a, "x"); size_t n = h.sent.size(); int had = st.at(st.find(key('d', 1))).count;
  h.tx = false; tap("Прибрах се"); CHECK(a.set.back_state == 3 && h.sent.size() == n); shot(a, "W3-back-waits"); for (int i = 0; i < 100; i++) a.tick(t += 1000); CHECK(h.sent.size() == n && st.at(st.find(key('d', 1))).count == had); h.tx = true; for (int i = 0; i < 16; i++) a.tick(t += 1000); CHECK(!a.set.back_state && h.sent.size() == n + 1);
  { MemFs fs; MsgStore s2(fs); s2.begin(); SimHost h2; h2.ppl = h.ppl; App b(s2, h2); b.set = before; b.set.tested = 1; b.set.back_to = key('d', 1); b.set.back_state = 3; uint32_t u = 1000; b.begin(u); for (int i = 0; i < 30; i++) b.tick(u += 1000); CHECK(!b.set.back_state && h2.sent.size() == 1); }
  // the way between two places over two files of heights
  { Bytes w = hillFile(42.80, 23.10, 8, 10, ridge), e = hillFile(42.80, 23.10 + 7 * 32 * 833e-6, 12, 10, ridge); static Heights A, B; CHECK(A.open(&w) && B.open(&e)); Profile p;
    auto f = [](void*, double y, double x) { float v = A.at(y, x); return v == NO_HEIGHT ? B.at(y, x) : v; }; CHECK(profile(f, nullptr, 42.65, 23.15, 5, 42.65, 23.50, 5, 869, p)); auto one = [](void*, double y, double x) { return A.at(y, x); }; CHECK(!profile(one, nullptr, 42.65, 23.15, 5, 42.65, 23.50, 5, 869, p)); A.close(); B.close(); }
  a.set = before; h.g = g0; h.lat = la; h.lon = lo; h.tx = tx0; a.tick(t += 6000); a.go(S_MORE); shot(a, "x");
}

// what came with 0.26b
template <class F> static void tests26(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  const Settings before = a.set; const int g0 = h.g; const float la = h.lat, lo = h.lon; a.tick(t += 6000);
  auto touch = [&](int x, int y) { a.touch(t += 300, true, x, y); a.touch(t += 60, false, x, y); a.tick(t += 10); };
  auto reach = [&](const char* l) { for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(tr(l, a.set.lang))) break; } tap(l); };
  int c1 = st.find(key('c', 1)); double x, y; h.g = 2; h.lat = 42.65; h.lon = 23.30;
  // my place, out of the ready answers of a chat
  a.set.undo = 0; a.openChat(c1, S_CHATS); shot(a, "x"); tap("Готови отговори"); CHECK(a.screen() == S_READY); shot(a, "V0-ready"); size_t n = h.sent.size(); tap("Моето място"); a.tick(t += 4000); a.tick(t += 20);
  CHECK(h.sent.size() == n + 1 && findCoords(h.sent.back().c_str(), x, y) && fabs(x - 42.65) < .001); shot(a, "V1-my-place");
  // sent once from "Сподели къде съм", without beginning anything
  a.set.share_until = 0; a.set.share_to = ConvKey{}; a.go(S_SHARE); shot(a, "x"); n = h.sent.size(); tap("Прати веднъж"); CHECK(h.sent.size() == n && a.toasts());
  a.set.share_to = key('c', 1); a.changed(); shot(a, "x"); tap("Прати веднъж"); a.tick(t += 20); CHECK(h.sent.size() == n + 1 && !a.set.share_until && findCoords(h.sent.back().c_str(), x, y)); shot(a, "V2-sent-now");
  // a message at the top goes away with the first touch; on it the touch does nothing else, below it does what it says
  CHECK(a.toasts()); touch(20, 20); CHECK(!a.toasts() && a.screen() == S_SHARE); shot(a, "x"); touch(20, 20); CHECK(a.screen() != S_SHARE);
  a.go(S_SHARE); a.say("x"); shot(a, "x"); { uint8_t e0 = a.set.share_every; int yy = a.spotY(tr("През", a.set.lang)); CHECK(yy > 0); touch(100, yy); CHECK(!a.toasts() && a.screen() == S_CHOICE && a.set.share_every == e0); shot(a, "XA-every"); tap("1 час"); CHECK(a.screen() == S_SHARE && a.set.share_every == 3); shot(a, "x"); a.set.share_every = e0; }
  // the row for the size of the text goes through all of them and the screen stays usable
  { uint8_t k0 = a.set.text; a.set.sos = 0; int lc = st.ensure(key('d', 2), nullptr); st.add(lc, msg("Чакам ви на чешмата под хижата, има вода и сянка", 1)); a.openChat(lc, S_CHATS); shot(a, "x"); for (int i = 1; i <= TEXTS; i++) { a.go(S_SETTINGS); shot(a, "x"); tap("Екран и меню"); shot(a, "x"); tap("Размер на текста"); CHECK(a.screen() == S_CHOICE); shot(a, "V3-size"); { static const char* const K[] = {"обикновен", "по-едър", "едър", "най-едър"}; reach(K[(k0 + i) % TEXTS]); } CHECK(a.screen() == S_GROUP); shot(a, "x"); CHECK(a.set.text == (k0 + i) % TEXTS); a.openChat(lc, S_CHATS); shot(a, "V3-chat"); } CHECK(a.set.text == k0); }
  // SOS from the menu opens the screen and calls nobody; the finger off after two seconds does not end one that runs
  a.go(S_MORE); shot(a, "x"); tap("Група и безопасност"); shot(a, "x"); tap("SOS"); CHECK(a.screen() == S_SOS && !a.sosRuns()); n = h.sent.size(); shot(a, "V4-sos"); a.tick(t += 12000); if (a.locked()) { a.userPress(t += 5); a.userPress(t += 200); a.go(S_SOS); } CHECK(h.sent.size() == n && !a.sosRuns());
  // upright, at the edge between two keys, the one that makes a word
  if (cv.w() == 240) {
    const uint8_t l0 = a.set.lang_en; a.set.lang_en = 0; int d1 = st.find(key('d', 1)), kx, ky, kw; a.openChat(d1, S_CHATS); shot(a, "x"); tap("Пиши тук"); shot(a, "x");
    auto word = [&](const char* s) { while (*a.draft()) { tap("Изтрий"); shot(a, "x"); } for (const char* q = s; *q;) { uint32_t cp = nextCp(q); if (!a.tapKey(t += 300, cp)) a.tapKey(t += 300, cp - 32); shot(a, "x"); } };
    word("п"); CHECK(a.keySpot(0x43F, kx, ky, kw)); touch(kx + 1, ky); shot(a, "V5-edge"); CHECK(!strcmp(a.draft(), "По"));
    word("п"); CHECK(a.keySpot(0x43F, kx, ky, kw)); touch(kx + kw / 2, ky); CHECK(!strcmp(a.draft(), "Пп"));
    word("п"); CHECK(a.keySpot(0x438, kx, ky, kw)); touch(kx + kw - 2, ky); CHECK(!strcmp(a.draft(), "По"));
    word("п"); CHECK(a.keySpot(0x43E, kx, ky, kw)); touch(kx + kw - 2, ky); CHECK(!strcmp(a.draft(), "По"));      // a word already: stays
    while (*a.draft()) { tap("Изтрий"); shot(a, "x"); } a.set.lang_en = l0;
  }
  a.set = before; h.g = g0; h.lat = la; h.lon = lo; a.changed(); a.go(S_MORE); a.tick(t += 6000); shot(a, "x");
}
template <class F> static void news(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto at = [&](int x, int y) { a.touch(t += 300, true, x, y); a.touch(t += 60, false, x, y); shot(a, "x"); };
  const int ch = st.find(key('c', 1)), ivo = st.find(key('d', 1)), l = a.set.lang; const bool tall = a.set.rotation & 1; const Settings before = a.set;
  a.go(S_CHATS); shot(a, "x"); st.markRead(ch);
  for (int i = 0; i < 14; i++) { char b[64]; snprintf(b, sizeof(b), "Рая: новина номер %d за всички", i); Msg m = msg(b, 60 - i); st.add(ch, m); a.newMessage(t, ch, m); }
  CHECK(st.at(ch).unread == 14); a.tick(t += 3000); a.openChat(ch, S_CHATS); shot(a, "N1-first-new"); CHECK(a.scroll() > 60 && a.has(tr("Най-новите", l)) && !st.at(ch).unread); CHECK(a.has("Рая: новина номер 0 за всички") || a.has("Рая: новина номер 1 за всички"));
  int s0 = a.scroll(); { Msg m = msg("Иво: още едно, докато чета", 0); st.add(ch, m); a.newMessage(t, ch, m); } shot(a, "N2-more-comes"); CHECK(a.scroll() > s0 && st.at(ch).unread == 1); tap("Най-новите"); shot(a, "x"); CHECK(!a.scroll() && !st.at(ch).unread);
  // a quote, a sign
  tap("Иво: още едно, докато чета"); CHECK(a.screen() == S_MSG); shot(a, "N3-message"); reach("Отговори с цитат"); CHECK(a.screen() == S_KEYS && !strcmp(a.draft(), "@[Иво] > още едно, докато чета\n")); shot(a, "N4-quote"); if (!a.set.lang_en) { tap("EN"); shot(a, "x"); } type("ok"); shot(a, "N5-quote-typed"); tap("Прати"); shot(a, "N6-quoted"); CHECK(a.screen() == S_CHAT && h.sent.back() == "@[Иво] > още едно, докато чета\nOk");
  { uint32_t id = st.open(ch).back().id; h.by[id] = 3; a.changed(); shot(a, "N7-heard-by"); h.by[id] = 1; a.changed(); shot(a, "x"); }
  tap("Иво: още едно, докато чета"); a.scrollTo(0); shot(a, "x"); tap("👍"); CHECK(a.screen() == S_CHAT); t += 3100; a.tick(t); CHECK(h.sent.back() == "@[Иво] > още едно, докато чета\n👍"); shot(a, "N8-sign");
  // the empty keyboard shows what is answered; the cursor goes where the finger is
  a.openChat(ivo, S_CHATS); shot(a, "x"); tap("Пиши тук"); shot(a, "N9-answering"); type("abcd"); at(tall ? 12 : 44, tall ? 60 : 20); type("x"); CHECK(!strcmp(a.draft(), "xAbcd") || !strcmp(a.draft(), "XAbcd")); shot(a, "Na-cursor"); at(tall ? 230 : 200, tall ? 60 : 20); tap("Изтрий"); shot(a, "x"); CHECK(strlen(a.draft()) == 4); type("ddddddddddddddddddddddddddddddddddddddd"); at(tall ? 100 : 100, tall ? 60 : 20); shot(a, "Nb-long-cursor"); size_t n = strlen(a.draft()); tap("Изтрий"); CHECK(strlen(a.draft()) == n - 1);
  a.touch(t += 300, true, 100, tall ? 60 : 20); for (int i = 0; i < 60; i++) { a.touch(t += 100, true, tall ? 5 : 45, tall ? 60 : 20); a.draw(cv); } a.touch(t += 50, false, tall ? 5 : 45, tall ? 60 : 20); shot(a, "x"); type("z"); CHECK((a.draft()[0] | 32) == 'z'); while (*a.draft() && ++spins < 3000) { at(tall ? 230 : 200, tall ? 110 : 20); tap("Изтрий"); shot(a, "x"); if (strlen(a.draft()) > 60) break; if (tall) break; }
  a.go(S_CHATS); shot(a, "x");
  // no clock: "sent" alone, and one question
  h.clk = false; a.set.clock_told = 0; a.openChat(ch, S_CHATS); shot(a, "x"); tap("Пиши тук"); shot(a, "x"); tap("Изтрий"); type("a"); tap("Прати"); CHECK(a.screen() == S_ASK && a.set.clock_told); shot(a, "Nc-no-clock"); tap("Не"); CHECK(a.screen() == S_CHAT); shot(a, "Nd-sent-only");
  a.set.clock_told = 0; tap("Пиши тук"); shot(a, "x"); type("b"); tap("Прати"); shot(a, "x"); tap("Да"); CHECK(a.screen() == S_CLOCK); shot(a, "x"); tap("Назад"); shot(a, "x"); CHECK(a.screen() == S_CHAT); h.clk = true; shot(a, "x");
  // people by kind
  a.go(S_PEOPLE); shot(a, "Ne-people"); tap("Рипитъри"); CHECK(a.set.people == 2); shot(a, "Nf-repeaters"); tap("Любими"); shot(a, "Ng-favourites"); tap("Хора"); shot(a, "x"); if (a.screen() == S_PEOPLE) tap("Всички"); a.set.people = 0; a.changed(); shot(a, "x");
  // codes
  a.go(S_CHATS); a.openChat(ivo, S_CHATS); shot(a, "x"); tap("Подробности"); shot(a, "x"); reach("QR код"); CHECK(a.screen() == S_QR); shot(a, "Nh-qr"); tap("Назад"); CHECK(a.screen() == S_CONTACT); a.go(S_SETTINGS); shot(a, "x"); reach("Аз и хората"); reach("Моят QR код"); CHECK(a.screen() == S_QR); shot(a, "Ni-my-qr"); tap("Назад"); CHECK(a.screen() == S_GROUP);
  // radio
  a.go(S_RADIO); reach(tall ? "Опреснявай" : "Опреснявай приемника"); CHECK(!h.refr); reach("Запазени настройки"); CHECK(a.screen() == S_SLOTS); shot(a, "Nj-slots-empty"); tap("Запази сегашните"); CHECK(a.screen() == S_KEYS); shot(a, "Nk-slot-name"); type("club"); tap("Готово"); CHECK(a.screen() == S_SLOTS && !strcmp(a.set.radios[0].name, "Club")); a.tick(t += 3000); shot(a, "Nl-slots"); tap("Club"); CHECK(a.screen() == S_RADIO); reach("Запазени настройки"); shot(a, "x"); tap("Изтрий запазена"); shot(a, "Nm-slot-delete"); tap("Club"); CHECK(a.screen() == S_ASK); shot(a, "x"); tap("Изтрий"); CHECK(a.screen() == S_SLOTS && !a.set.radios[0].name[0]); shot(a, "x");
  // the air over a day
  a.go(S_AIR); shot(a, "x"); tap("24 ч"); shot(a, "Nn-day-empty"); for (int i = 0; i < 9000; i++) { if (i % 3 == 0) { Packet p{}; p.at = t; p.len = 20 + (i * 37) % 190 + (i / 1200 % 3) * 200; a.packet(p); } h.noise_now = -112 + (i / 900) % 9; a.tick(t += 10000); } h.noise_now = -112; a.userPress(t += 1000); a.userPress(t += 200); a.go(S_AIR); shot(a, "x"); tap("24 ч"); shot(a, "No-day"); tap("Сигнал"); shot(a, "x");
  // the torch: from the tiles and with User
  a.go(S_QUICK); shot(a, "Np-quick"); tap("Фенерче"); CHECK(a.screen() == S_TORCH); shot(a, "Nq-torch"); for (int i = 0; i < 100; i++) a.tick(t += 1000); CHECK(a.screenOn() && a.screen() == S_TORCH); at(100, 100); CHECK(a.screen() == S_QUICK);
  a.go(S_HOME); shot(a, "x"); for (int k = 1; k < 6; k++) { static const Screen TO[] = {S_HOME, S_MAP, S_CHATS, S_CHAT, S_PEOPLE, S_TORCH}; a.set.user_key = k; a.userPress(t += 2000); a.tick(t += 600); shot(a, "x"); CHECK(a.screen() == TO[k]); if (k == 1) { shot(a, "Nr-map"); a.userPress(t += 2000); shot(a, "Ns-map-moves"); } a.go(S_HOME); shot(a, "x"); }
  a.set.user_key = before.user_key; a.go(S_MORE); shot(a, "x");
}
// the device itself: the check, versions, copies, the code, where I am and SOS
template <class F> static void quick(App& a, SimHost& h, uint32_t& t, F tap) {   // the tiles, the small lock, the group with the links
  auto toast = [&] { a.tick(t += 4000); shot(a, "x"); };
  CHECK(!a.set.bt_off); tap("Bluetooth"); CHECK(a.set.bt_off && !h.bt); shot(a, "28c-quick-bt-off"); tap("Bluetooth"); CHECK(!a.set.bt_off && h.bt); h.phone = true;
  h.wf = 2; a.tick(t += 20); shot(a, "28d-quick-wifi"); tap("Wi-Fi"); CHECK(a.set.wifi_off && h.wstops == 1 && !h.wf); tap("Wi-Fi"); CHECK(!a.set.wifi_off);
  h.g = 2; a.set.gps_step = 0; a.changed(); shot(a, "x");
  toast(); tap("GPS"); CHECK(!h.g); toast(); tap("GPS"); CHECK(h.g && a.set.gps_step == 0);      // off and on: the step it had; pressed again soon, the next one
  for (int i = 1; i <= GPS_STEPS; i++) { tap("GPS"); CHECK(h.g && a.set.gps_step == i % GPS_STEPS); if (i == 3) shot(a, "28e-quick-gps"); a.tick(t += 500); shot(a, "x"); if (i == 4) shot(a, "28f-quick-gps-60"); }
  a.set.gps_step = 3; toast(); tap("GPS"); CHECK(!h.g); toast(); tap("GPS"); CHECK(h.g && a.set.gps_step == 3); h.g = 2;
  a.set.gps_tile = 1; tap("GPS"); CHECK(!h.g && a.set.gps_step == 3); tap("GPS"); CHECK(h.g && a.set.gps_step == 3); a.set.gps_tile = 0; h.g = 2; toast();   // the tile only on and off
  a.set.share_until = 0xFFFFFFFF; toast(); tap("GPS"); CHECK(h.g && a.set.gps_step == 3); toast(); a.set.share_until = 0; a.set.gps_step = 0;   // needed: never off
  tap("Заключи"); CHECK(a.locked() && !a.screenOn()); a.userPress(t += 1000); a.userPress(t += 200); CHECK(a.screen() == S_HOME); shot(a, "x");
  a.go(S_SETTINGS); shot(a, "x"); tap("Bluetooth и Wi-Fi"); shot(a, "25b-links"); CHECK(a.screen() == S_GROUP);
  const char* idle = a.set.rotation & 1 ? "Заспива" : "Без телефон заспива";
  { const uint8_t k0 = a.set.bt_idle; tap(idle); CHECK(a.screen() == S_CHOICE); shot(a, "XB-sleeps"); tap("Назад"); CHECK(a.screen() == S_GROUP && a.set.bt_idle == k0); shot(a, "x"); tap(idle); shot(a, "x"); tap("след 5 мин"); CHECK(a.screen() == S_GROUP && a.set.bt_idle != k0); shot(a, "x"); a.set.bt_idle = k0; }
  tap("Дреме и с телефон"); CHECK(a.set.bt_nap == 1); shot(a, "25c-links-trial"); tap("Дреме и с телефон"); CHECK(!a.set.bt_nap);
  tap("Назад"); shot(a, "x"); tap("GPS и карта"); shot(a, "25d-gps-map"); tap("GPS обновява"); CHECK(a.screen() == S_CHOICE); shot(a, "x"); tap("на 10 сек"); CHECK(a.set.gps_step == 3 && a.screen() == S_GROUP); shot(a, "x"); tap("GPS"); CHECK(!h.g); toast(); shot(a, "x"); tap("GPS"); CHECK(h.g && a.set.gps_step == 3); h.g = 2; a.set.gps_step = 0; toast();
  tap("Назад"); shot(a, "x"); tap("Bluetooth и Wi-Fi"); shot(a, "x"); tap("Wi-Fi"); CHECK(a.set.wifi_off); shot(a, "x"); h.scanned = true; a.scrollTo(300); shot(a, "x"); tap("Мрежи за Wi-Fi"); CHECK(a.screen() == S_WIFI && h.scanned); shot(a, "25e-wifi-off"); tap("Включи Wi-Fi"); CHECK(!a.set.wifi_off && !h.scanned); shot(a, "x"); h.scanned = true; tap("Назад"); CHECK(a.screen() == S_GROUP); shot(a, "x");
  a.go(S_SETTINGS); shot(a, "x"); tap("Радио и региони"); a.scrollTo(300); shot(a, "64b-radio-saving"); tap("Пести при слушане"); CHECK(a.screen() == S_CHOICE); shot(a, "x"); tap("леко"); CHECK(a.screen() == S_ASK && !h.rxs); shot(a, "64c-saving-ask"); tap("Не"); CHECK(!h.rxs && a.screen() == S_RADIO);
  a.scrollTo(500); shot(a, "x"); tap("Пести при слушане"); shot(a, "x"); tap("средно"); shot(a, "x"); tap("Да"); CHECK(h.rxs == 2 && a.screen() == S_RADIO); a.scrollTo(500); shot(a, "x"); for (const char* v : {"силно", "не"}) { tap("Пести при слушане"); shot(a, "x"); tap(v); a.scrollTo(500); shot(a, "x"); CHECK(h.rxs == (strcmp(v, "не") ? 3 : 0) && a.screen() == S_RADIO); }
  a.go(S_QUICK); shot(a, "x");
}
template <class F> static void deviceTests(App& a, SimHost& h, MsgStore& st, uint32_t& t, F tap) {
  auto type = [&](const char* s) { for (const char* p = s; *p; p++) { t += 300; if (!a.tapKey(t, *p)) { printf("no key '%c' on screen %d\n", *p, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); } };
  auto reach = [&](const char* bg) { int known = missing_texts; const char* l = tr(bg, a.set.lang); missing_texts = known; for (int y = 0; y < 2000; y += 40) { a.scrollTo(y); shot(a, "x"); if (a.has(l) || a.has(bg)) { tap(bg); return; } } tap(bg); };
  auto back = [&] { tap("Назад"); shot(a, "x"); };
  auto stopSos = [&](int ms) { int x = cv.w() / 2, y = cv.pixelRows() - 40; a.touch(t += 300, true, x, y); for (int k = 0; k < ms; k += 100) { a.tick(t += 100); if (k == 1500) shot(a, "DU-sos-held"); } a.touch(t += 20, false, x, y); shot(a, "x"); };
  auto pin = [&](const char* s) { shot(a, "x"); for (; *s; s++) { char k[2] = {*s, 0}; tap(k); shot(a, "x"); } tap("Готово"); shot(a, "x"); };
  auto run = [&](int n) { while (n--) a.tick(t += 2000); };
  a.tick(t += 4000);
  // the check
  a.go(S_MORE); shot(a, "x"); tap("Инструменти"); shot(a, "D0-tools"); reach("Проверка"); CHECK(a.screen() == S_TEST); a.tick(t += 1100); h.hw.card_bad = true; a.tick(t += 1100); shot(a, "D1-check-broken"); h.hw.card_bad = false;
  Health& w = h.hw; w.expander = w.touch = w.speaker = w.mic = w.radio = w.card = w.map = w.gps_on = w.gps_talks = true; w.mv = 3980; w.heard = 4; w.card_mb = 30436; w.noise = -112;
  a.tick(t += 1100); shot(a, "D2-check"); tap("Микрофон, звук"); CHECK(a.screen() == S_TEST_SOUND); shot(a, "D3-sound"); tap("Започни"); a.tick(t += 20); shot(a, "D4-listens"); h.ec = 2; a.tick(t += 20); shot(a, "D5-plays"); h.ec = 3; a.tick(t += 20); shot(a, "D6-heard"); tap("Да"); CHECK(a.screen() == S_TEST && h.ec == 0); shot(a, "x");
  tap("Допир"); shot(a, "D7-touch"); for (const char* n : {"1", "2", "3", "4", "5"}) { tap(n); shot(a, "D8-touched"); } back(); CHECK(a.screen() == S_TEST);
  tap("Бутони"); shot(a, "x"); a.userPress(t += 1000); shot(a, "D9-keys"); CHECK(a.screen() == S_TEST_KEYS); a.screenKey(t += 100); CHECK(a.screenOn()); shot(a, "x"); back();
  { int was = h.g; h.g = 1; h.sk.clear(t - 200000); reach("GPS"); CHECK(a.screen() == S_SKY); shot(a, "DAa-sky-silent");
    hear(h.sk, "GPGGA,,,,,,0,00,,,M,,M,,", t); shot(a, "DAb-sky-none");
    hear(h.sk, "GPGSV,3,1,09,02,10,100,31,05,20,200,,12,30,300,18,25,40,040,44", t); hear(h.sk, "GPGSV,3,2,09,29,05,010,27,31,05,010,22,30,05,010,12,04,05,010,38", t); hear(h.sk, "BDGSV,1,1,04,07,50,120,35,10,50,120,29,22,50,120,15,41,50,120,24", t); hear(h.sk, "GPTXT,01,01,01,ANTENNA OPEN", t);
    shot(a, "DAc-sky"); h.wifiAdd("Калин-2G", "12345678", false); tap(a.set.rotation & 1 ? "По Wi-Fi" : "Данни по Wi-Fi"); CHECK(h.sl > 0 && a.screen() == S_SKY); shot(a, "DAd-sky-gets"); h.sn.st = 0; h.sn.count = 31; h.sn.age_s = 1200; shot(a, "DAe-sky-knows"); h.sn.st = -1; h.sn.note = "Няма интернет в тази мрежа"; shot(a, "DAf-sky-no-net"); h.sn = SatNews(); tap("Отначало"); CHECK(h.cold == 1); a.tick(t += 4000); shot(a, "x"); back(); CHECK(a.screen() == S_TEST); h.g = was; }
  w.fix = true; w.sats = 9; a.tick(t += 1100); shot(a, "DA-check-good");
  reach("Батерия"); CHECK(a.screen() == S_BATTERY); shot(a, "x"); back(); CHECK(a.screen() == S_TEST); back(); CHECK(a.screen() == S_GROUP || a.screen() == S_HOME || a.screen() == S_MENU);
  // versions
  strcpy(h.ver.now, "8, 24.12.2026"); a.go(S_VERSION); shot(a, "DB-version-no-card"); a.go(S_MORE); strcpy(h.ver.card, "9, 2.01.2027"); strcpy(h.ver.old, "7"); h.ver.back = true; a.go(S_VERSION); shot(a, "DC-version");
  int b0 = h.bat; h.bat = 10; tap("Обнови от картата"); CHECK(a.screen() == S_VERSION); h.bat = b0; shot(a, "x"); tap("Обнови от картата"); CHECK(a.screen() == S_ASK); shot(a, "DD-update-ask"); tap("Да"); CHECK(a.screen() == S_JOB && h.jobs == "0||"); h.jv = 420; a.tick(t += 50); shot(a, "DE-updating"); a.userPress(t += 100); a.screenKey(t += 1000); CHECK(a.screen() == S_JOB && a.screenOn()); a.tick(t += 90000); CHECK(a.screenOn());
  h.jv = -1; h.jn = "Файлът е повреден, старата версия остава"; a.tick(t += 50); shot(a, "DF-update-failed"); tap("Добре"); CHECK(a.screen() == S_VERSION); shot(a, "x"); tap("Върни предишната"); shot(a, "x"); tap("Да"); CHECK(h.went_back == 1); shot(a, "x");
  // copies
  h.cps = {"l2pro 2026-12-24.l2b", "l2pro 2026-12-01.l2b"}; a.go(S_COPY); shot(a, "DG-copy"); tap("Направи копие"); CHECK(a.screen() == S_KEYS); shot(a, "x"); tap("123"); shot(a, "x"); type("123"); tap("Готово"); CHECK(a.screen() == S_KEYS); shot(a, "DH-password"); type("456"); tap("Готово"); CHECK(a.screen() == S_JOB && h.jobs == "1|123456|"); shot(a, "x"); h.jv = 1001; h.jn = "Копието е готово и проверено"; a.tick(t += 50); shot(a, "DI-copied"); tap("Добре"); CHECK(a.screen() == S_COPY); shot(a, "x");
  tap("l2pro 2026-12-01.l2b"); CHECK(a.screen() == S_ASK); shot(a, "DJ-restore-ask"); tap("Замени"); CHECK(a.screen() == S_KEYS); shot(a, "x"); tap("123"); shot(a, "x"); type("123456"); tap("Готово"); CHECK(h.jobs == "2|123456|l2pro 2026-12-01.l2b"); h.jv = -1; h.jn = "Грешна парола или повреден файл"; a.tick(t += 50); shot(a, "x"); tap("Добре"); shot(a, "x");
  // the card made FAT32: only after a question, and it says what comes next
  h.jobs = ""; a.go(S_MORE); shot(a, "x"); h.bad_card = true; bool c0 = h.card; bool m0 = h.gin; h.card = h.gin = false; a.go(S_MAPINFO); shot(a, "DY-format"); tap("Форматирай"); CHECK(a.screen() == S_ASK && h.jobs.empty()); shot(a, "DZ-format-ask"); tap("Не"); CHECK(a.screen() == S_MAPINFO && h.jobs.empty()); shot(a, "x");
  tap("Форматирай"); shot(a, "x"); tap("Форматирай"); CHECK(a.screen() == S_JOB && h.jobs == "3||"); h.jv = 420; a.tick(t += 50); shot(a, "Da-formats"); h.bad_card = false; h.jv = 1001; h.jn = "Готова е. Копирай картите (.l2m, .img) в папка maps."; a.tick(t += 50); shot(a, "Db-formatted"); tap("Добре"); CHECK(a.screen() == S_MAPINFO); shot(a, "x");
  a.go(S_MORE); shot(a, "x"); tap("Инструменти"); shot(a, "x"); h.jobs = ""; reach("Форматирай microSD"); CHECK(a.screen() == S_MENU && h.jobs.empty()); shot(a, "x"); h.card = c0; h.gin = m0;   // no card: nothing to ask
  // erasing the device: held, with the code when there is one, and the chats by choice
  { a.go(S_MORE); shot(a, "x"); tap("Инструменти"); shot(a, "x"); h.jobs = ""; reach("Изтрий устройството"); CHECK(a.screen() == S_ERASE); shot(a, "Dc-erase"); auto hold = [&](int ms) { int y = a.spotY(tr("Задръж 3 сек и изтрий", a.set.lang)); CHECK(y > 0); a.touch(t += 300, true, cv.w() / 2, y); for (int i = 0; i < ms; i += 100) { a.tick(t += 100); if (a.screen() == S_ERASE) shot(a, i == 1500 ? "Dd-erase-held" : "x"); } a.touch(t += 10, false, cv.w() / 2, y); a.tick(t += 10); shot(a, "x"); };
    hold(1000); CHECK(a.screen() == S_ERASE && h.jobs.empty()); a.tick(t += 6000); shot(a, "x"); hold(3300); CHECK(a.screen() == S_JOB && h.jobs == "4||all"); h.jv = 420; a.tick(t += 50); shot(a, "De-erasing"); h.jv = -1; h.jn = "Не стана"; a.tick(t += 50); shot(a, "x"); tap("Добре"); CHECK(a.screen() == S_ERASE); shot(a, "x");
    h.jobs = ""; tap("И чатовете"); shot(a, "Df-erase-keep"); hold(3300); CHECK(h.jobs == "4||"); h.jv = -1; a.tick(t += 50); shot(a, "x"); tap("Добре"); shot(a, "x"); tap("Назад"); CHECK(a.screen() == S_MENU); shot(a, "x"); }
  // the clock by hand
  a.tick(t += 4000); a.go(S_SETTINGS); shot(a, "x"); reach("Система"); shot(a, "Dc-time"); tap("Дата и час"); CHECK(a.screen() == S_CLOCK); shot(a, "Dd-clock"); h.clock_to = 0; auto digits = [&](const char* s) { for (; *s; s++) { char k[2] = {*s, 0}; tap(k); shot(a, "x"); } };
  digits("0905"); tap("Готово"); CHECK(h.clock_to == NOW / 86400 * 86400 + 7 * 3600 + 300 && a.screen() == S_GROUP); shot(a, "x");
  { uint32_t keep = NOW; NOW = 0; h.clock_to = 0; a.go(S_CLOCK); shot(a, "De-clock-first"); digits("310220270000"); tap("Готово"); CHECK(a.screen() == S_CLOCK && !h.clock_to); shot(a, "Df-clock-wrong"); for (int i = 0; i < 12; i++) { tap("Изтрий"); shot(a, "x"); } digits("010320282359"); tap("Готово"); CHECK(h.clock_to == 1835560740); a.go(S_CLOCK); shot(a, "x"); digits("011120260000"); tap("Готово"); CHECK(a.screen() == S_CLOCK && h.clock_to == 1835560740); NOW = keep; }
  // the empty battery: only after the check with a meter, and only when it stays so for a minute
  a.go(S_HOME); h.cell = 3250; a.set.bat_adj = 0; a.set.bat_ok = 0; h.applied.bat_adj = 0; run(60); CHECK(a.screen() != S_EMPTY && !h.offs); a.userPress(t += 100); a.userPress(t += 200); a.go(S_SETTINGS); shot(a, "x"); reach("Система"); shot(a, "x"); reach("Изключва се при празна"); CHECK(a.screen() == S_BATTERY); shot(a, "x"); a.set.bat_ok = 1;
  h.usb = true; run(60); CHECK(a.screen() != S_EMPTY); h.usb = false; run(20); CHECK(a.screen() != S_EMPTY); run(14); CHECK(a.screen() == S_EMPTY && a.screenOn()); shot(a, "Dg-empty"); tap("Още 10 минути"); CHECK(a.screen() == S_HOME); run(200); CHECK(!h.offs); run(120); CHECK(h.offs == 1);
  h.cell = 3250; run(34); CHECK(a.screen() == S_EMPTY); h.cell = 3700; run(6); CHECK(a.screen() == S_HOME && h.offs == 1);            // on a charger
  h.cell = 3250; run(34); CHECK(a.screen() == S_EMPTY); a.talkBegin(t, key('d', 1), TK_LISTEN); run(3); CHECK(a.screen() == S_TALK); a.talkEnd(t, "Спряно", 0, 3, false, "Иво", App::TONE_PLAIN); a.set.sos = 1; a.set.sos_to = key('c', 1); run(60); CHECK(h.offs == 1); a.set.sos = 0; a.set.bat_stay = 1; run(60); CHECK(h.offs == 1); a.set.bat_ok = a.set.bat_stay = 0; h.cell = 3980; run(8);
  a.screenKey(t += 5000); if (!a.screenOn()) a.screenKey(t += 5000); a.userPress(t += 1000); a.userPress(t += 200); a.go(S_HOME); shot(a, "x");
  // emoji: a page of them on the keyboard, one goes away whole
  { int iv = st.ensure(key('d', 77), "Ема 🌲"); st.add(iv, msg("Стигнахме! 🏔️👍🏽 Чакаме ви 😀❤️ до хижата 🏠", 60)); st.add(iv, msg("Супер 🎉🇧🇬 след 1 час 🤷‍♂️", 30, true, ST_DELIVERED)); st.add(iv, msg("👌", 10)); a.openChat(iv, S_CHATS); shot(a, "Dh-emoji-chat"); tap("Пиши тук"); shot(a, "x"); tap("123"); shot(a, "Di-digits"); tap("Емоджи"); shot(a, "Dj-emoji"); tap("👍"); shot(a, "x"); CHECK(!strcmp(a.draft(), "👍")); for (int k = 0; k < (cv.w() == 240 ? 5 : 3); k++) { tap("→"); shot(a, k ? "x" : "Dk-emoji-2"); } tap("🇧🇬"); shot(a, "Dl-emoji-last"); CHECK(!strcmp(a.draft(), "👍🇧🇬")); tap("Изтрий"); shot(a, "x"); CHECK(!strcmp(a.draft(), "👍")); tap("→"); shot(a, "x"); tap("👍"); tap("Изтрий"); shot(a, "x"); tap("абв"); shot(a, "x"); CHECK(a.tapKey(t += 300, a.set.lang_en ? 'a' : 0x438)); shot(a, "x"); tap("Изтрий"); shot(a, "x"); tap("Изтрий"); shot(a, "x"); CHECK(!*a.draft()); a.go(S_CHATS); shot(a, "Dm-emoji-chats"); }
  // what broke
  a.go(S_CRASH); shot(a, "DK-no-crash"); a.go(S_HOME); h.cr.push_back({NOW - 7000, 93000, 0x42012345, 2, 3, "loopTask", "8"}); h.cr.push_back({0, 40, 0, 3, 0, "", "7"}); a.go(S_CRASH); shot(a, "DL-crashes");
  // the code
  a.go(S_SETTINGS); shot(a, "x"); reach("Защита"); shot(a, "DM-protection"); reach("Код за отключване"); CHECK(a.screen() == S_PIN); shot(a, "DN-new-code"); pin("12"); CHECK(a.screen() == S_PIN); pin("34"); CHECK(a.screen() == S_GROUP && a.set.pin_on); shot(a, "DO-code-set");
  auto locked = [&] { return a.screen() == S_LOCK || a.screen() == S_PIN; };
  a.screenOff(t += 100); a.userPress(t += 3000); a.userPress(t += 200); CHECK(a.screen() == S_PIN); shot(a, "DP-code"); h.us = 3; for (const char* k : {"1", "2"}) { a.tick(t += 300); shot(a, "x"); tap(k); } a.tick(t += 300); pin("34"); a.tick(t += 300); CHECK(a.screen() == S_USB); h.us = 0; a.screenOff(t += 100); a.userPress(t += 3000); a.userPress(t += 200); CHECK(a.screen() == S_PIN); a.go(S_CHATS); CHECK(a.screen() == S_PIN); a.openChat(0, S_CHATS); CHECK(a.screen() == S_PIN); a.userPress(t += 1000); CHECK(a.screen() == S_PIN); shot(a, "x");
  tap("1"); shot(a, "DQ-typing"); tap("Изтрий"); shot(a, "x"); for (int i = 0; i < 5; i++) { CHECK(a.set.pin_fails == i); pin("9999"); } shot(a, "DR-wait"); pin("1234"); CHECK(locked()); a.tick(t += 31000); shot(a, "x"); a.userPress(t += 1000); a.userPress(t += 200); shot(a, "x"); pin("1234"); CHECK(!locked() && !a.set.pin_fails); shot(a, "x");
  // a call while it is locked shows no more than the call
  a.screenOff(t += 100); a.talkBegin(t += 100, key('d', 1), TK_LISTEN); CHECK(a.screen() == S_TALK); a.talkEnd(t += 3000, "Спряно", 0, 3, false, "Иво", App::TONE_PLAIN); shot(a, "x"); for (Screen s : {S_CHATS, S_MORE, S_SHARE, S_GROUP}) { a.go(s); CHECK(locked()); } a.tick(t += 60000);
  a.userPress(t += 1000); a.userPress(t += 200); shot(a, "x"); pin("1234"); CHECK(!locked());
  // SOS works without the code, stopping it does not
  a.set.sos_to = key('c', 1); a.screenOff(t += 100); size_t n = h.sent.size(); for (int i = 0; i < 5; i++) a.userPress(t += 250); CHECK(a.screen() == S_SOS && a.screenOn()); shot(a, "DS-sos-soon"); CHECK(h.sent.size() == n); tap("Не пращай"); a.tick(t += 12000); CHECK(h.sent.size() == n && !a.sosRuns());
  for (int i = 0; i < 5; i++) a.userPress(t += 250);
  int g0 = h.g; h.g = 0; run(6); CHECK(a.sosRuns() && h.sent.size() == n + 1 && h.stay && h.g); a.tick(t += 20); shot(a, "DT-sos"); { const int was = h.g; h.g = 3; shot(a, "DT2-sos-phone"); h.g = was; } CHECK(h.sent.back().find("SOS") == 0);
  h.g = 2; run(31); CHECK(h.sent.size() == n + 2); double x, y; CHECK(findCoords(h.sent.back().c_str(), x, y)); CHECK(h.sent.back().size() <= 150); run(151); CHECK(h.sent.size() == n + 3);
  while (a.screen() != S_SOS) { a.go(S_SOS); } a.userPress(t += 3000); shot(a, "x"); tap("Задръж 3 сек за край"); CHECK(a.sosRuns() && a.screen() == S_SOS); stopSos(2500); CHECK(a.sosRuns() && a.screen() == S_SOS); stopSos(3300); CHECK(a.sosRuns() && a.screen() == S_PIN); shot(a, "x"); pin("1234"); CHECK(a.screen() == S_SOS && a.sosRuns()); shot(a, "DU-sos-code"); a.go(S_HOME); shot(a, "DU-home-sos"); tap("SOS АКТИВЕН"); CHECK(a.screen() == S_SOS); shot(a, "x"); stopSos(3300); CHECK(!a.sosRuns() && !h.stay); shot(a, "x"); h.g = g0;
  { h.jobs = ""; a.go(S_ERASE); a.tick(t += 6000); shot(a, "x"); int y = a.spotY(tr("Задръж 3 сек и изтрий", a.set.lang)); a.touch(t += 300, true, cv.w() / 2, y); for (int i = 0; i < 33; i++) a.tick(t += 100); a.touch(t += 10, false, cv.w() / 2, y); shot(a, "x"); CHECK(a.screen() == S_PIN && h.jobs.empty());      // erasing asks for the code
    pin("4321"); CHECK(a.screen() == S_PIN && h.jobs.empty()); a.tick(t += 4000); shot(a, "x"); pin("1234"); CHECK(a.screen() == S_JOB && h.jobs == "4||all"); h.jv = -1; h.jn = "Не стана"; a.tick(t += 50); shot(a, "x"); tap("Добре"); CHECK(a.screen() == S_ERASE); }
  a.go(S_SETTINGS); shot(a, "x"); reach("Защита"); shot(a, "x"); reach("Код за отключване"); pin("1234"); CHECK(!a.set.pin_on); a.screenOff(t += 100); a.userPress(t += 3000); a.userPress(t += 200); CHECK(a.screen() == S_HOME); shot(a, "x");
  // where I am
  { // to a person: what arrived is counted; a contact that is gone is not a goal for SOS
    ConvKey who = key('d', 1), was = a.set.sos_to; a.set.pin_on = 0; a.set.sos_to = who; h.g = 2; for (int i = 0; i < 5; i++) a.userPress(t += 250); CHECK(a.screen() == S_SOS); a.tick(t += 11000); a.tick(t += 20); CHECK(a.sosRuns()); a.delivered(st.at(st.find(who)).last.id); shot(a, "DU2-sos-arrived");
    a.forgetTo(who); CHECK(!a.sosRuns() && !a.set.sos_to.kind); a.go(S_HOME); a.set.sos_to = key('x', 1); t += 3000; for (int i = 0; i < 5; i++) a.userPress(t += 250); CHECK(a.screen() == S_SOS && !a.sosRuns()); a.set.sos_to = was; t += 3000; a.tick(t); }
  a.go(S_MORE); shot(a, "x"); tap("Група и безопасност"); shot(a, "Q0-safety"); reach("Сподели къде съм"); CHECK(a.screen() == S_SHARE); shot(a, "DV-share"); h.g = 2; tap("Започни"); CHECK(!a.set.share_until); shot(a, "x"); tap("Пращай до"); CHECK(a.screen() == S_CHATS); shot(a, "DW-share-to"); tap("Планина"); CHECK(a.screen() == S_SHARE && a.set.share_to == key('c', 1)); shot(a, "x"); n = h.sent.size(); int un = st.at(st.find(key('c', 1))).unread; tap("Започни"); a.tick(t += 20); CHECK(h.sent.size() == n + 1 && findCoords(h.sent.back().c_str(), x, y)); CHECK(st.at(st.find(key('c', 1))).unread == un); shot(a, "DX-sharing");
  run(460); CHECK(h.sent.size() == n + 2); uint32_t now0 = NOW; NOW += 4 * 3600; run(460); CHECK(!a.set.share_until && h.sent.size() == n + 2); NOW = now0; h.g = g0;
  // an SOS of somebody else lights the screen and sounds, also with the sound off
  a.go(S_HOME); a.screenOff(t += 100); a.set.mute = 1; size_t bp = h.beeps.size(); a.newMessage(t += 100, st.find(key('c', 1)), msg("Рая: SOS! Нужна е помощ. 42.58220, 23.29270", 0)); CHECK(a.screenOn() && h.beeps.size() == bp + 1); a.set.mute = 0;
  { // it covers everything and rings until it is confirmed by holding; a touch is not enough
    auto see = [&](const char* bg) { return a.has(tr(bg, a.set.lang)); }; ConvKey ch = key('c', 1); auto hold = [&](uint32_t ms) { a.touch(t += 20, true, 60, a.set.rotation & 1 ? 280 : 200); for (uint32_t k = 0; k <= ms; k += 50) a.tick(t += 50); shot(a, "DZ2-alarm-held"); a.touch(t += 10, false, 60, a.set.rotation & 1 ? 280 : 200); a.tick(t += 10); shot(a, "x"); };
    shot(a, "DZ-alarm-locked"); CHECK(see("Задръж: видях") && !see("Чат")); size_t b0 = h.beeps.size(); for (int i = 0; i < 100; i++) a.tick(t += 100); CHECK(a.screenOn() && h.beeps.size() >= b0 + 3);
    a.userPress(t += 1000); b0 = h.beeps.size(); for (int i = 0; i < 50; i++) a.tick(t += 100); CHECK(h.beeps.size() == b0); shot(a, "x"); CHECK(see("Задръж: видях"));      // quiet, but not gone
    tap("Задръж: видях"); CHECK(see("Задръж: видях")); hold(400); CHECK(see("Задръж: видях")); hold(1100); CHECK(!see("Задръж: видях"));
    a.newMessage(t += 60000, st.find(ch), msg("Рая: SOS! Нужна е помощ. 42.58220, 23.29270", 0)); shot(a, "x"); CHECK(!see("Задръж: видях"));                                      // the same one, five minutes later
    a.go(S_HOME); a.newMessage(t += 60000, st.find(ch), msg("Мони: SOS! Нужна е помощ. 42.58220, 23.29270. Батерия 41%", 0)); a.newMessage(t += 1000, st.find(key('d', 1)), msg("SOS! Нужна е помощ. Не знам къде съм.", 0)); shot(a, "DZ1-alarm"); CHECK(see("Чат"));
    tap("Чат"); CHECK(!see("Задръж: видях") || a.screen() == S_CHAT); shot(a, "DZ3-alarm-next"); CHECK(see("Задръж: видях")); hold(1100); CHECK(!see("Задръж: видях") && a.screen() == S_CHAT);
    a.newMessage(t += 100, st.find(ch), msg("Рая: SOSна дума", 0)); shot(a, "x"); CHECK(!see("Задръж: видях"));
    a.newMessage(t += 100, st.find(ch), msg("Гост: SOS", 0)); a.talkBegin(t += 100, key('d', 1), TK_LISTEN); shot(a, "x"); CHECK(!see("Задръж: видях")); a.talkEnd(t += 3000, "Край, чу се всичко", 100, 3, false, "Иво", App::TONE_GOOD); shot(a, "x"); CHECK(see("Задръж: видях")); hold(1100); a.go(S_HOME); shot(a, "x");
  }
  { // nobody chosen: the SOS goes to the spare channel; with none of the two it says so
    ConvKey was = a.set.sos_to; a.set.sos_to = ConvKey{}; a.set.sos_else = ConvKey{}; auto five = [&] { t += 2000; for (int i = 0; i < 5; i++) a.userPress(t += 250); };
    size_t b0 = h.beeps.size(); five(); CHECK(a.screen() == S_SOS && h.beeps.size() > b0 && !a.sosRuns()); shot(a, "x");
    reach("SOS без получател"); CHECK(a.screen() == S_CHATS); shot(a, "DZ4-spare-channel"); CHECK(!a.has("Иво")); tap("Планина"); CHECK(a.screen() == S_SOS && a.set.sos_else == key('c', 1)); shot(a, "DZ5-spare-chosen");
    size_t n0 = h.sent.size(); five(); CHECK(a.screen() == S_SOS); a.tick(t += 11000); a.tick(t += 20); CHECK(a.sosRuns() && h.sent.size() == n0 + 1); shot(a, "DZ6-sos-spare"); tap("Назад"); shot(a, "x"); CHECK(a.screen() == S_MENU && a.sosRuns()); a.go(S_SOS); shot(a, "x"); stopSos(3300); CHECK(!a.sosRuns()); shot(a, "x");
    reach("SOS без получател"); shot(a, "x"); tap("Без резервен канал"); CHECK(!a.set.sos_else.kind); a.set.sos_to = was; a.tick(t += 20000);
  }
  { // what was begun stays in its chat, also when something else is typed meanwhile
    int c1 = st.find(key('c', 1)), d1 = st.find(key('d', 1)); a.openChat(c1, S_CHATS); shot(a, "x"); tap("Пиши тук"); shot(a, "x"); tap("123"); shot(a, "x"); type("15"); std::string one = a.draft(); CHECK(!one.empty());
    a.openChat(d1, S_CHATS); shot(a, "x"); CHECK(one != a.draft()); tap("Пиши тук"); shot(a, "x"); tap("123"); shot(a, "x"); type("7"); std::string two = a.draft(); a.go(S_CHATS); shot(a, "DZ7-drafts");
    a.go(S_ANSWERS); shot(a, "x"); a.openChat(c1, S_CHATS); shot(a, "x"); CHECK(one == a.draft()); a.openChat(d1, S_CHATS); shot(a, "x"); CHECK(two == a.draft());
    tap("Пиши тук"); shot(a, "x"); tap("Прати"); shot(a, "x"); CHECK(!*a.draft()); a.openChat(c1, S_CHATS); shot(a, "x"); CHECK(one == a.draft()); tap("Пиши тук"); shot(a, "x"); while (*a.draft() && ++spins < 3000) tap("Изтрий"); a.go(S_HOME); a.tick(t += 20000);
  }
  // the last voice once more
  a.userPress(t += 3000); a.userPress(t += 200); shot(a, "x"); h.heard = 7; if (!a.voiceOn()) { a.go(S_MORE); shot(a, "x"); tap("Инструменти"); shot(a, "x"); reach("Говори"); shot(a, "x"); tap("Включи говора"); } a.talkBegin(t += 100, key('d', 1), TK_LISTEN); a.talkEnd(t += 7000, "Край, чу се всичко", 100, 7, false, "Иво", App::TONE_GOOD); shot(a, "DY-again"); tap("Чуй пак"); CHECK(h.rp); shot(a, "x"); tap("Спри"); CHECK(!h.rp); a.tick(t += 20000);
}
struct MemFile : ByteFile { std::string d; size_t at = 0; bool write(const void* p, int n) override { d.append((const char*)p, n); return true; } int read(void* p, int n) override { n = std::min<int>(n, d.size() - at); memcpy(p, d.data() + at, n); at += n; return n; } };
static void backupTests() {
  uint8_t salt[16]; for (int i = 0; i < 16; i++) salt[i] = i * 7;
  std::vector<std::string> files = {"", "x", std::string(5000, 'a'), std::string(2048 - 6 - 2, 'b')};
  MemFile f; { SealedOut o(f); CHECK(o.begin("тайна1", salt)); for (size_t i = 0; i < files.size(); i++) { FileHead h; h.disk = 1 + i % 2; h.name_len = 2; h.name[0] = '/'; h.name[1] = 'a' + i; h.size = files[i].size(); CHECK(putHead(o, h) && o.put(files[i].data(), files[i].size())); } CHECK(putHead(o, FileHead()) && o.end()); }
  auto check = [&](const std::string& d, const char* pw) { MemFile g; g.d = d; SealedIn in(g); if (in.begin(pw) != SealedIn::OK) return -1; FileHead h; int n = 0; while (getHead(in, h) && h.disk) { if (h.size > 100000) return -2; std::string s(h.size, 0); if (!in.get(&s[0], h.size)) return -2; if (n >= 4 || s != files[n] || h.name[1] != 'a' + n) return -3; n++; } return in.finished() && !h.disk ? n : -2; };
  CHECK(check(f.d, "тайна1") == 4); CHECK(check(f.d, "тайна2") == -1); CHECK(f.d.find("aaaa") == std::string::npos);
  srand(3); for (int i = 0; i < 60; i++) { std::string s = f.d; s[9 + rand() % (s.size() - 9)] ^= 1 << rand() % 8; int r = check(s, "тайна1"); CHECK(r == -1 || r == -2); }   // any change is seen
  for (int i = 0; i < 40; i++) { int r = check(f.d.substr(0, rand() % f.d.size()), "тайна1"); CHECK(r == -1 || r == -2); }      // and any cut
}
// things that go wrong
// what gets to the panel, by the driver as it is: a picture of more than 32767 pixels is cut in parts, and each part begins at its first row again
static void panelTests() {
  srand(3);
  for (int tall = 0; tall < 2; tall++) {
    int w = tall ? 240 : 320, h = tall ? 320 : 240; std::vector<uint16_t> f(w * h), s(w * h), glass(w * h);
    auto send = [&](int y, int rows, const uint16_t* px) {
      int step = 32767 / w, first = w * rows <= 32767 ? rows : (rows - 1) % step + 1;
      for (int from = 0, n = first; from < rows; from += n, n = step) memcpy(&glass[y * w], px + from * w, n * w * 2);
    };
    for (int r = 0; r < 60; r++) {
      int a = rand() % h, n = 1 + rand() % (h - a); if (r % 10 == 0) { a = 0; n = h; }
      for (int i = a * w; i < (a + n) * w; i++) f[i] = rand();
      l2::changedRows(f.data(), s.data(), w, h, !r, send); CHECK(glass == f && s == f);
    }
  }
}
static void signTests() {
  auto n = [](const char* s) { int k = 0; while (*s) { nextSign(s); k++; } return k; };
  CHECK(n("Иво") == 3); CHECK(n("👍🏽") == 1); CHECK(n("🤷‍♂️!") == 2); CHECK(n("🇧🇬🇬🇷") == 3); CHECK(n("❤️") == 1); CHECK(n("1️⃣") <= 3); CHECK(n("🏔️👍") == 2);
  const char* s = "🇬🇷"; CHECK(nextSign(s) == 'G' && nextSign(s) == 'R' && !*s); s = "👍🏽"; CHECK(nextSign(s) == EMO); s = "🧿"; CHECK(nextSign(s) == 0x1F9FF);
  std::string cut = std::string("Ема 👍").substr(0, 9); CHECK(Canvas::textW(F16B, cut.c_str()) == Canvas::textW(F16B, "Ема "));       // cut in the middle: no box
  CHECK(lastSign("Да🤷‍♂️") == 4 && lastSign("") == 0 && lastSign("а") == 0);
  for (int i = 0; i < EMOJIS; i++) { const char* p = EMOJI_TEXT[i]; CHECK(nextSign(p) == EMO + i && !*p); }
  srand(5); for (int i = 0; i < 20000; i++) { char b[12]; int k = rand() % 11; for (int j = 0; j < k; j++) b[j] = "\xF0\x9F\x87\xA7\xE2\x80\x8D\xEF\xB8\x8F\xAC" "a"[rand() % 12]; b[k] = 0; const char* p = b; while (*p) nextSign(p); CHECK(p == b + strlen(b)); lastSign(b); int sk; wrapLine(F15, b, 20, &sk); }
  Learned w; w.learn("Идвам 👍 скоро 👍", [](const char*) { return false; }); w.learn("Идвам 👍 скоро 👍", [](const char*) { return false; }); char o[3][32]; memset(o, 0, sizeof(o)); w.suggest("", "👍", o); CHECK(!o[0][0]); w.suggest("", "ско", o); CHECK(!strcmp(o[0], "скоро"));
}
static void edgeTests() {
  {   // a clock that was wrong for a while does not hide what was measured after it
    MemFs fs; BatLog b(fs); b.begin(); uint32_t t = 1700000000;
    for (int i = 0; i < 5; i++) b.add(t + i * 600, 3900, 80);
    b.add(t + 90000000, 3900, 80);
    for (int i = 5; i < 9; i++) b.add(t + i * 600, 3890, 79);
    BatLog c(fs); c.begin(); CHECK(c.points().size() == b.points().size() && c.points().back().ts == t + 8 * 600);
  }
  MemFs fs; MsgStore st(fs); st.begin(); SimHost h; App a(st, h); uint32_t t = 1000; a.set.tested = 1; a.begin(t); shot(a, "x");
  auto tap = [&](const char* l) { t += 500; if (!press(a, t, l)) { printf("no button '%s' on screen %d\n", l, a.screen()); fails++; } t += 60; a.tick(t); shot(a, "x"); };
  int ivo = st.ensure(key('d', 1), "Иво"), ch = st.ensure(key('c', 9), "Поход"); st.add(ivo, msg("Къде си", 1)); st.setMuted(ch, true); st.add(ch, msg("Рая: тайна", 2));
  // a message half written when the screen goes off is still there
  a.openChat(ivo, S_CHATS); shot(a, "x"); tap("Пиши тук"); CHECK(a.tapKey(t += 300, 0x438)); shot(a, "x"); std::string d = a.draft(); CHECK(!d.empty());
  a.screenOff(t += 100); a.userPress(t += 5000); a.userPress(t += 200); CHECK(a.screen() == S_HOME); a.openChat(ivo, S_CHATS); CHECK(d == a.draft()); a.openChat(ch, S_CHATS); CHECK(!*a.draft()); a.openChat(ivo, S_CHATS); CHECK(d == a.draft());      // since 0.19b each chat keeps its own
  // the frequency has to be a number
  a.go(S_SETTINGS); shot(a, "x"); tap("Радио и региони"); tap("Честота"); while (*a.draft() && ++spins < 3000) tap("Изтрий"); tap("абв"); if (!a.set.lang_en) tap("EN"); for (char c : {'n', 'a', 'n'}) { a.tapKey(t += 300, c); shot(a, "x"); } CHECK(*a.draft()); tap("Готово"); CHECK(a.screen() == S_KEYS);
  // a password is typed in Latin letters, and then the keyboard is as it was
  a.set.lang_en = 0; a.go(S_CHATS); shot(a, "x"); tap("Ново съобщение"); tap("Нов канал"); CHECK(a.tapKey(t += 300, 0x438)); shot(a, "x"); tap("Готово"); CHECK(a.set.lang_en == 1); a.go(S_HOME); CHECK(a.set.lang_en == 0);
  // a long answer keeps its last word
  a.talkBegin(t += 100, key('d', 1), TK_CALL); a.talkEnd(t += 3000, "Не отговори: далеч е или говорът му е изключен", 0, 0, true, "", App::TONE_BAD); shot(a, "x");
  // the lock screen does not tell what a muted channel says
  st.add(ivo, msg("Обади се", 3)); st.add(ch, msg("Рая: тайна", 4)); a.set.lock_text = 1; a.go(S_LOCK); shot(a, "33-lock-muted");
}
// anything is tapped in any order; from wherever that leads, "back" gets out
static void lostTests() {
  int ways = 0, offs = 0; std::map<int, int> dead, seen;
  for (int seed = 0; seed < 240; seed++) {
    MemFs fs; MsgStore st(fs); st.begin(); SimHost h; App a(st, h); uint32_t t = 1000; a.set.tested = 1; a.set.rotation = seed & 1; a.set.lang = seed >> 1 & 1; a.begin(t); shot(a, "x"); srand(100 + seed);
    st.add(st.ensure(key('d', 1), "Иво"), msg("Къде си", 1)); st.add(st.ensure(key('c', 1), "Поход"), msg("Рая: тук", 2));
    std::vector<std::string> l; std::string path;
    for (int round = 0; round < 12; round++) {
      if (!a.screenOn()) { a.screenKey(t += 700); a.tick(t += 700); offs++; }   // something tapped before turned it off
      a.go(rand() % 3 ? S_MORE : rand() % 2 ? S_SETTINGS : S_HOME); shot(a, "x"); path.clear();
      for (int k = 0, n = 1 + rand() % 8; k < n; k++) {
        if (rand() % 3 == 0) { a.scrollTo(rand() % 500); shot(a, "x"); }
        a.labels(l); if (l.empty() || a.screen() == S_USB) break;   // the card is a disk of a computer now: only a restart ends that
        const std::string s = l[rand() % l.size()]; path += " > " + s; a.tapLabel(t += 500, s.c_str()); a.tick(t += 200); shot(a, "x"); seen[a.screen()]++;
        if (rand() % 12 == 0) { a.userPress(t += 700); a.tick(t += 600); shot(a, "x"); path += " > (User)"; }
      }
      if (a.screen() == S_USB) break;
      int n = 0; std::string out;
      for (;; n++) {
        const char* back = tr("Назад", a.set.lang); a.labels(l); bool b = std::find(l.begin(), l.end(), back) != l.end(); if (!b || n > 14) break;
        a.tapLabel(t += 500, back); a.tick(t += 200); shot(a, "x"); out += " " + std::to_string(a.screen());
      }
      if (n > 14) { printf("lost, seed %d:%s | back:%s, lit %d\n", seed, path.c_str(), out.c_str(), a.screenOn()); fails++; }
      const char* home = tr("Начало", a.set.lang); if (std::find(l.begin(), l.end(), home) == l.end()) dead[a.screen()]++;
      ways++; a.tick(t += 4000);
    }
  }
  printf("%d ways, %d screens, %d times off; no back and no bar on:", ways, (int)seen.size(), offs); for (auto& d : dead) printf(" %d(%d)", d.first, d.second); printf("\n");
}
// the file itself, whole and damaged: whatever is in it, nothing is read outside of it and nothing goes on for ever
struct MemMap : MapSource { std::string b; int reads = 0; bool read(uint32_t o, void* t, uint32_t n) override { reads++; if (o > b.size() || n > b.size() - o) return false; memcpy(t, b.data() + o, n); return true; } };
static void greekTests() {
  static const char* const T[][2] = {{"Όλυμπος", "Olympos"}, {"ΟΛΥΜΠΟΣ", "OLYMPOS"}, {"Θεσσαλονίκη", "Thessaloniki"}, {"ΘΑΣΟΣ", "THASOS"}, {"Μπάνσκο", "Bansko"}, {"Αγγελοχώρι", "Angelochori"}, {"Λευκάδα", "Lefkada"}, {"Εύβοια", "Evvoia"}, {"Ναύπλιο", "Nafplio"},
    {"Ουρανούπολη", "Ouranoupoli"}, {"Μαΐου", "Maiou"}, {"Ψαρά Χίος", "Psara Chios"}, {"Σταυρός", "Stavros"}, {"Βραΰλα", "Vrayla"}, {"Ἅγιον Ὄρος", "Agion Oros"}, {"E4 Прионија Priónia", "E4 Прионија Priónia"}, {"Γκιώνα 2.510 μ.", "Gkiona 2.510 m."}, {"", ""}};
  for (auto& t : T) { std::string o = greekToLatin(t[0]); if (o != t[1]) printf("%s: %s\n", t[0], o.c_str()); CHECK(o == t[1]); }
  for (const char* f : {"greek", "greek-iso", "greek-utf"}) {
    MemMap s; if (FILE* q = fopen((OUT + "/" + f + ".img").c_str(), "rb")) { char c[65536]; size_t n; while ((n = fread(c, 1, sizeof(c), q)) > 0) s.b.append(c, n); fclose(q); }
    GarminMap g; CHECK(g.open(&s, s.b.size()) == GarminMap::OK); MemList l; g.list(&l); while (g.listStep(1)) {} CHECK(g.listed());
    Pt me = toWorld(42.5822, 23.2927); std::vector<Place> o;
    g.find("olymp", me, o); CHECK(o.size() == 1 && o[0].name == "Olympos" && o[0].ele == 2917); for (auto& p : o) printf("%s: %s %d\n", f, p.name.c_str(), p.ele);
    o.clear(); g.find("mytikas", me, o); CHECK(o.size() == 1 && o[0].name == "Mytikas" && o[0].ele == 2918);      // told in feet
    { Router r; r.start(&g, me, toWorld(42.5637, 23.2786), M_FOOT); int n = 0; while (r.step(2) == Router::WORKING && ++n < 100000) {} CHECK(r.state() == Router::DONE && r.way.metres > 2200 && r.way.metres < 2600); }      // more towns than one byte counts
    o.clear(); g.find("efstath", me, o); CHECK(o.size() == 1 && o[0].name == "Pigi Agiou Efstathiou"); o.clear(); g.find("litochoro", me, o); CHECK(o.size() == 1);
    o.clear(); g.nearest(C_WATER, me, o); CHECK(o.size() == 1 && o[0].name == "Pigi Agiou Efstathiou");
  }
}
static void garminFileTests() {
  std::string good; if (FILE* f = fopen((OUT + "/garmin.img").c_str(), "rb")) { char c[65536]; size_t n; while ((n = fread(c, 1, sizeof(c), f)) > 0) good.append(c, n); fclose(f); }
  CHECK(good.size() > 10000); if (good.size() < 10000) return;
  Pt aleko = toWorld(42.5822, 23.2927), top = toWorld(42.5637, 23.2786), far = toWorld(42.5950, 23.3300);
  auto way = [&](GarminMap& g, Pt a, Pt b, Mode m) { Router r; r.start(&g, a, b, m); int n = 0; while (r.step(2) == Router::WORKING && ++n < 100000) {} CHECK(n < 100000); return r.state() == Router::DONE ? r.way : Way(); };
  { MemMap s; s.b = good; GarminMap g; CHECK(g.open(&s, s.b.size()) == GarminMap::OK && g.routable() && g.name() == "Test map" && g.inside(aleko) && !g.inside(toWorld(42.70, 23.29)));
    MemList l; g.list(&l); while (g.listStep(1)) {} CHECK(g.listed()); std::vector<Place> o; g.find("черни", aleko, o); CHECK(o.size() == 1 && o[0].ele == 2290 && o[0].name == "Черни връх" && metresBetween(o[0].at, top) < 5); o.clear(); g.nearest(C_HUT, aleko, o); CHECK(o.size() == 1 && o[0].dist < 5);
    Way w = way(g, aleko, top, M_FOOT); CHECK(w.metres > 2200 && w.metres < 2600 && w.off_start < 5 && w.off_end < 5); CHECK(way(g, aleko, far, M_CAR).metres > 3300); CHECK(way(g, top, far, M_FOOT).metres > 5500);   // over the edge between the sheets
    CHECK(way(g, aleko, top, M_CAR).off_end > 1000);      // no car goes by a path
    // the list of another file, one cut short and a full card
    GarminMap k; MemMap q; q.b = good; k.open(&q, q.b.size()); k.list(&l); q.reads = 0; CHECK(!k.listStep(1) && k.listed() && q.reads == 0); q.b += std::string(512, 0); k.open(&q, q.b.size()); k.list(&l); CHECK(k.listStep(1)); k.close(); MemList f; f.full = true; k.open(&q, q.b.size()); k.list(&f); while (k.listStep(1)) {} CHECK(!k.listed()); o.clear(); k.nearest(C_HUT, aleko, o); CHECK(o.size() == 1); }
  srand(7); int opened = 0; MapView v; CHECK(v.begin());
  for (int r = 0; r < 400; r++) {
    MemMap s; s.b = good; int kind = r % 4;
    if (kind == 0) s.b.resize(4096 + rand() % (good.size() - 4096)); else for (int i = 0; i < (kind == 1 ? 1 : kind == 2 ? 12 : 200); i++) s.b[(kind == 3 ? 3072 : 1024) + rand() % (good.size() - 3072)] = rand();
    GarminMap g; if (g.open(&s, s.b.size()) != GarminMap::OK) continue;
    opened++; s.reads = 0; MemList l; g.list(&l); int n = 0; while (g.listStep(4) && ++n < 100000) {} CHECK(n < 100000);
    std::vector<Place> o; g.find("п", aleko, o); g.nearest(C_WATER, aleko, o); v.redraw(); v.look(aleko, 12 + r % 6, r & 1, false); n = 0; while (v.step(nullptr, &g) && ++n < 100000) {} CHECK(n < 100000);
    way(g, aleko, r & 1 ? top : far, r & 2 ? M_FOOT : M_CAR); CHECK(s.reads < 200000);
  }
  CHECK(opened > 200);
}
static void placeTests() {
  double a, o;
  CHECK(findCoords("Място: 42.58220, 23.29270", a, o) && fabs(a - 42.5822) < 1e-6 && fabs(o - 23.2927) < 1e-6);
  CHECK(findCoords("ела на 42.5822 23.2927!", a, o)); CHECK(!findCoords("в 12.30, 14.20 ч", a, o)); CHECK(!findCoords("1234567", a, o)); CHECK(!findCoords("", a, o)); CHECK(!findCoords("99.12345, 23.12345", a, o));
  Pt p = toWorld(42.7, 23.3), q = toWorld(42.7, 23.4); CHECK(fabs(metresBetween(p, q) - 8172) < 40); CHECK(bearing(p, q) == 90 && bearing(q, p) == 270); toLatLon(p, a, o); CHECK(fabs(a - 42.7) < 1e-5 && fabs(o - 23.3) < 1e-5);
  // a damaged map must not break anything
  std::string b; if (FILE* f = fopen((OUT + "/vitosha.l2m").c_str(), "rb")) { char c[65536]; size_t n; while ((n = fread(c, 1, sizeof(c), f)) > 0) b.append(c, n); fclose(f); }
  struct Mem : MapSource { std::string d; bool read(uint32_t o, void* t, uint32_t n) override { if ((uint64_t)o + n > d.size()) return false; memcpy(t, d.data() + o, n); return true; } };
  srand(5); MapView v; CHECK(v.begin());
  {   // a card that does not answer for a moment leaves holes only until the next try
    struct Bad : Mem { int n = 0, from = 1 << 30, to = 0; bool read(uint32_t o, void* t, uint32_t l) override { n++; return !(n >= from && n < to) && Mem::read(o, t, l); } } m; m.d = b;
    MapFile f; CHECK(f.open(&m)); Pt x = toWorld(42.5822, 23.2927); std::vector<uint16_t> p(320 * 240), q; Canvas c; c.attach(p.data(), 320, 240);
    auto run = [&] { int k = 0; while (v.step(&f) && ++k < 5000) {} v.show(c, 0, 0, 320, 240, x, 14, 0); };
    v.look(x, 14, false, false); run(); CHECK(!v.failed()); q = p;
    v.redraw(); m.from = m.n + 1; m.to = m.n + 6; v.look(x, 14, false, false); run(); CHECK(v.failed()); CHECK(p != q);
    v.look(x, 14, false, false); CHECK(!v.busy()); v.again(); CHECK(v.busy()); m.to = 0; run(); CHECK(!v.failed() && p == q); v.again(); CHECK(!v.busy());
  }
  for (int r = 0; r < 12; r++) {
    Mem m; m.d = b; for (int k = 0; k < (int)(b.size() / 400); k++) m.d[(r < 6 ? 1024 : 0) + rand() % (b.size() - 1024)] = rand(); if (r > 9) m.d.resize(b.size() / 2);
    MapFile f; if (!f.open(&m)) continue;
    Pt x = toWorld(42.5822, 23.2927); v.redraw(); v.look(x, 13 + r % 4, false, false); int n = 0; while (v.step(&f) && ++n < 500) {}
    std::vector<Place> l; f.find("ч", x, l); f.nearest(C_PEAK, x, l);
    Router t; t.start(&f, x, toWorld(42.5636, 23.2784), (Mode)(r % 3)); n = 0; while (t.step(200) == Router::WORKING && ++n < 3000) {} CHECK(n < 3000);
  }
}

static void screens(int rotation, bool en) {
  MemFs fs; MsgStore st(fs); SimHost h; st.begin();
  auto person = [&](int n, const char* name, int type, int hops, uint32_t ago, float dlat, float dlon) { Person p{}; p.key = key('d', n); strcpy(p.name, name); p.type = type; p.hops = hops; p.heard = NOW - ago; p.has_pos = dlat || dlon; p.lat = 42.6977f + dlat; p.lon = 23.3219f + dlon; h.ppl.push_back(p); };
  person(1, "Иво", 1, 0, 180, .012f, .009f); person(2, "Рая", 1, 0, 700, -.004f, .003f); person(3, "Копитото", 2, 0, 900, -.05f, -.06f);
  person(4, "Мирослав К.", 1, 2, 7000, .2f, .3f); person(5, "Хижа Алеко", 2, 1, 90000, -.11f, .02f); person(6, "Дядо Петър", 1, 0xFF, 400000, 0, 0);
  int raya = st.ensure(key('d', 2), "Рая"), ch = st.ensure(key('c', 1), "Планина"), pub = st.ensure(key('c', 2), "Public"), mir = st.ensure(key('d', 4), "Мирослав К."), ivo = st.ensure(key('d', 1), "Иво");
  st.add(raya, msg("Взе ли въжето?", 90000)); st.add(raya, msg("Да, в раницата е", 89000, true, ST_DELIVERED)); st.markRead(raya);
  st.add(pub, msg("LZ1ABC: Тест от Витоша, чувате ли ме?", 8000)); st.markRead(pub);
  st.add(mir, msg("Утре в 7:30 на гарата", 5000)); st.add(mir, msg("Не забравяй картата и челника", 4900));
  st.add(ch, msg("Рая: Хижата е отворена до 18 ч", 1200)); st.add(ch, msg("Копитото е в мъгла", 1100));
  st.add(ivo, msg("Къде сте?", 1500)); st.add(ivo, msg("Почти сме на билото", 1400, true, ST_DELIVERED)); st.add(ivo, msg("Ще закъснеем малко", 900, true, ST_FAILED));
  st.markRead(ivo); st.add(ivo, msg("Чакам ви на чешмата под хижата, има вода и сянка", 180));

  std::vector<uint16_t> scratch(2 * 320 * 240);
  App a(st, h); a.setScratch(scratch.data()); a.set.rotation = rotation; a.set.lang = en; a.set.tested = 1; a.set.text = TEXT;
  uint32_t t = 1000;
  a.begin(t); CHECK(a.tick(t));
  shot(a, "01-home");
  auto tap = [&](const char* bg) { int known = missing_texts; const char* kt = missing_text; const char* l = a.screen() == S_ASK && !strcmp(bg, "Да") ? a.yesWord() : tr(bg, a.set.lang); missing_texts = known; missing_text = kt; t += 500; if (!press(a, t, l, bg)) { printf("no button '%s' on screen %d\n", l, a.screen()); fails++; } t += 60; a.tick(t); };
  const char* first = a.set.text > 1 ? "Добре" : "Идвам";      // large letters leave room for one ready answer
  tap(first); shot(a, "02-undo"); CHECK(h.sent.empty());
  tap("Отмени"); shot(a, "03-cancelled"); t += 5000; a.tick(t); CHECK(h.sent.empty()); shot(a, "01-home");
  tap(first); shot(a, "02-undo"); t += 3100; a.tick(t); CHECK(h.sent.size() == 1 && h.sent[0] == tr(first, en));
  shot(a, "01b-home");
  a.set.undo = 2; tap("Добре"); shot(a, "04-ask"); t += 9000; a.tick(t); CHECK(h.sent.size() == 1);
  shot(a, "04-ask"); tap("Прати"); CHECK(h.sent.size() == 2); a.set.undo = 0; shot(a, "x");
  a.set.undo = 1; tap("Добре"); CHECK(h.sent.size() == 3); a.set.undo = 0; t += 3000; a.tick(t); shot(a, "x");
  { // two on their way at once: opened again, the first is not called lost while the radio still waits. A message that comes under the finger does not take the answer
    int other = st.find(key('c', 1)); Msg m; m.out = 1; m.state = ST_SENDING; m.text = "едно"; uint32_t one = st.add(ivo, m); m.text = "две"; uint32_t two = st.add(ivo, m);
    st.open(other); const auto& o = st.open(ivo); CHECK(o[o.size() - 2].id == one && o[o.size() - 2].state == ST_SENDING);
    st.setState(key('d', 1), one, ST_DELIVERED); st.setState(key('d', 1), two, ST_DELIVERED); }
  { Packet q{}; q.at = t; a.packet(q); }   // the mesh is alive
  tap("Чатове"); CHECK(a.screen() == S_CHATS); mid = true; t += 60; a.tick(t); shot(a, "x"); t += 40; CHECK(a.tick(t)); shot(a, "05a-mark-slides"); mid = false; shot(a, "05-chats");
  tap("Иво"); CHECK(a.screen() == S_CHAT);
  { mid = true; shot(a, "x"); t += 40; CHECK(a.tick(t)); shot(a, "05b-chat-slides"); int n = 0; while (a.tick(t += 16) && n < 50) { shot(a, "x"); n++; } CHECK(n > 3 && n < 12);   // it ends by itself
    std::vector<uint16_t> last = px; mid = false; shot(a, "x"); CHECK(last == px); }
  shot(a, "06-chat"); CHECK(st.at(ivo).unread == 0);
  // drag to older messages
  a.touch(t += 100, true, 100, 80); a.touch(t += 20, true, 100, 150); shot(a, "07-chat-up"); a.touch(t += 20, true, 100, 230); a.touch(t += 20, false, 100, 230); shot(a, "07-chat-up");
  for (int i = 0; i < 6 && !a.has(tr("Прати пак", a.set.lang)); i++) { a.touch(t += 100, true, 100, 80); a.touch(t += 20, true, 100, 150); a.touch(t += 400, false, 100, 150); shot(a, "x"); } tap("Прати пак"); CHECK(h.sent.back() == "Ще закъснеем малко");
  a.touch(t += 100, true, 100, 200); a.touch(t += 20, true, 100, 60); a.touch(t += 20, false, 100, 10); shot(a, "x");
  { // a quick flick runs on after the finger and stops by itself; a touch stops it at once
    mid = true; a.touch(t += 300, true, 100, 90); for (int k = 0; k < 4; k++) a.touch(t += 16, true, 100, 90 + k * 12); a.touch(t += 8, false, 100, 126); int s0 = a.scroll(), n = 0; for (; n < 300 && (a.tick(t += 16) || n < 3); n++) shot(a, "x"); CHECK(a.scroll() > s0); CHECK(n < 200);
    a.touch(t += 300, true, 100, 90); a.touch(t += 16, true, 100, 60); a.touch(t += 16, true, 100, 20); a.touch(t += 8, false, 100, 20); a.tick(t += 1500); a.touch(t += 100, true, 100, 100); a.touch(t += 20, false, 100, 100); mid = false; shot(a, "x"); if (a.screen() == S_MSG) tap("Назад"); a.scrollTo(0); shot(a, "x"); }
  tap("Пиши тук"); CHECK(a.screen() == S_KEYS); shot(a, "08-keys");
  // П and о through the grid
  auto keyAt = [&](float col, int cols, int row) { int w = cv.w(), kh = w == 240 ? 42 : 39; int x = w * (col + .5f) / cols, y = cv.pixelRows() - (4 - row) * kh + kh / 2; a.touch(t += 200, true, x, y); a.draw(cv); shot(a, "09-key-down"); a.touch(t += 60, false, x, y); shot(a, "x"); };
  keyAt(10, 11, 0); CHECK(!strcmp(a.draft(), "П")); keyAt(9, 11, 0); CHECK(!strcmp(a.draft(), "По"));
  shot(a, "10-suggest"); tap("после"); CHECK(!strcmp(a.draft(), "после ")); shot(a, "x");
  for (int i = 0; i < 40; i++) { keyAt(1, 11, 0); if (i % 6 == 5) tap("интервал"); }
  shot(a, "11-long"); CHECK(strlen(a.draft()) <= 150);
  for (int i = 0; i < 120; i++) { tap("Изтрий"); shot(a, "x"); } CHECK(!*a.draft());
  tap("123"); shot(a, "12-digits"); tap("абв"); shot(a, "x"); tap("EN"); shot(a, "13-english"); keyAt(0, 10, 0); CHECK(!strcmp(a.draft(), "Q")); keyAt(1, 10, 0); CHECK(!strcmp(a.draft(), "Qw")); tap("BG"); shot(a, "x");
  size_t n = h.sent.size(); tap("Прати"); CHECK(h.sent.size() == n + 1 && h.sent.back() == "Qw" && a.screen() == S_CHAT);
  h.wait = 640; h.tries = 2; shot(a, "14-sent"); CHECK(!a.tick(t + 30)); CHECK(a.tick(t + 70)); h.wait = -1; shot(a, "x");
  st.setState(key('d', 1), h.wait_id, ST_DELIVERED); a.delivered(h.wait_id); mid = true; a.tick(t += 120); shot(a, "14b-arrived"); mid = false; shot(a, "14c-received");
  { Msg m = msg("Добре, чакам ви", 0); st.add(ivo, m); a.newMessage(t, ivo, m); mid = true; a.tick(t += 60); shot(a, "14d-comes-in"); mid = false; shot(a, "x"); CHECK(st.at(ivo).unread == 0); }
  tap("Готови отговори"); shot(a, "15-ready"); tap("Къде си?"); shot(a, "16-chat-undo"); t += 3100; a.tick(t); CHECK(h.sent.back() == tr("Къде си?", en)); shot(a, "x");
  tap("Назад"); shot(a, "x"); CHECK(a.screen() == S_CHATS); tap("Планина"); shot(a, "17-channel"); tap("Назад"); shot(a, "x");
  tap("Ново съобщение"); shot(a, "18-pick"); a.touch(t += 100, true, 100, 200); a.touch(t += 20, true, 100, 100); a.touch(t += 20, true, 100, 10); a.touch(t += 20, false, 100, 10); shot(a, "x"); tap("Дядо Петър"); CHECK(a.screen() == S_CHAT); shot(a, "19-empty-chat"); tap("Назад"); shot(a, "x"); CHECK(a.screen() == S_CHATS);
  tap("Хора"); shot(a, "20-people"); a.touch(t += 100, true, 100, 150); a.touch(t += 20, true, 100, 20); a.touch(t += 20, false, 100, 20); shot(a, "21-people-down");
  tap("Карта"); shot(a, "22-map"); tap("Меню"); shot(a, "23-more"); { Packet q{}; q.at = t; a.packet(q); q.tx = true; a.packet(q); } mid = true; a.tick(t += 30); shot(a, "23b-packets"); mid = false; shot(a, "x");
  tap("Мрежа"); shot(a, "x"); tap("Кой ме чува"); CHECK(a.screen() == S_NEAR && h.asked == 1); shot(a, "x"); t += 900; a.tick(t); shot(a, "24a-search");
  { Near n{}; strcpy(n.name, "Копитото"); n.snr_out4 = 28; n.snr_in4 = 34; h.near.push_back(n); strcpy(n.name, "Хижа Алеко"); n.snr_out4 = -22; n.snr_in4 = 9; h.near.push_back(n); }
  shot(a, "24b-found"); t += 7000; a.tick(t); shot(a, "24c-done"); tap("Пак"); CHECK(h.asked == 2); shot(a, "x"); t += 7000; a.tick(t); h.near.clear(); shot(a, "24d-nobody"); tap("Назад"); shot(a, "x");
  // voice: choose whom, hold the button on the screen, then the User button in a chat, then somebody calls
  h.talk = ""; a.go(S_MORE); shot(a, "x"); tap("Говори"); CHECK(a.screen() == S_TALK); shot(a, "50-talk-off"); CHECK(!a.voiceOn()); a.userHold(t += 100); shot(a, "x"); CHECK(h.talk == ""); tap("Включи говора"); CHECK(a.voiceOn()); shot(a, "50-talk-on"); a.tick(t += 4000); shot(a, "50-talk-first"); tap("Изключи"); CHECK(!a.voiceOn()); shot(a, "x"); tap("Включи говора"); a.tick(t += 4000); shot(a, "x"); tap("Избери с кого"); CHECK(a.screen() == S_CHATS); shot(a, "51-talk-pick"); tap("Назад"); shot(a, "x"); CHECK(a.screen() == S_TALK);
  tap("Избери с кого"); a.scrollTo(150); shot(a, "x"); tap("Рая"); CHECK(a.screen() == S_TALK); shot(a, "52-talk");
  auto levels = [&](int n) { for (int i = 0; i < n; i++) { a.tick(t += 50); a.talkLevel(i % 13 < 3 ? 6 : 30 + (i * 37) % 65); } };
  a.touch(t += 100, true, cv.w() / 2, cv.pixelRows() - 40); CHECK(h.talk == "d2"); a.talkBegin(t, key('d', 2), TK_CALL); shot(a, "53-calling"); a.talkPhase(t += 700, TK_TALK); levels(60); shot(a, "54-talking");
  a.touch(t += 20, true, 10, 60); CHECK(h.stops == 0); a.touch(t += 20, false, 10, 60); CHECK(h.stops == 1); a.talkPhase(t, TK_SENDING); shot(a, "55-sending");
  a.talkEnd(t += 500, "Чу %d%% от думите", 92, 4, true, "", App::TONE_GOOD); shot(a, "56-heard"); CHECK(st.at(raya).last.text == tr("Глас, 4 сек", false) || en); CHECK(st.at(raya).last.state == ST_DELIVERED);
  a.tick(t += 9000); CHECK(a.screen() == S_TALK);
  a.talkBegin(t, key('c', 1), TK_LISTEN); a.setSpeaker("Мирослав К."); levels(50); shot(a, "57-listening"); tap("Спри"); CHECK(h.stops == 2); a.talkEnd(t, "Край, чу се всичко", 100, 3, false, "Мирослав К.", App::TONE_GOOD); CHECK(st.at(ch).last.text.find("Мирослав К.: ") == 0); shot(a, "58-over"); a.tick(t += 9000); CHECK(a.screen() == S_TALK);   // it was open before the call
  tap("Назад"); CHECK(a.screen() == S_MORE); shot(a, "x"); h.no_talk = "Радиото е заето"; a.userHold(t += 100); shot(a, "59-busy"); h.no_talk = nullptr; tap("Назад"); shot(a, "x");
  a.openChat(ivo, S_CHATS); shot(a, "x"); tap("Пиши тук"); shot(a, "x"); keyAt(0, 11, 0); a.talkBegin(t += 100, key('d', 2), TK_LISTEN); CHECK(a.screen() == S_TALK); a.talkEnd(t += 3000, "Връзката прекъсна", 0, 2, false, "Рая", App::TONE_BAD); shot(a, "60-answer"); a.tick(t += 8100); CHECK(a.screen() == S_KEYS && *a.draft()); shot(a, "x"); tap("Изтрий"); shot(a, "x");
  a.userHold(t += 100); CHECK(h.talk == "d1" && a.screen() == S_TALK); a.userRelease(t += 1000); tap("Назад"); shot(a, "x"); a.go(S_MORE); shot(a, "x");
  a.screenKey(t += 100); CHECK(!a.screenOn()); h.talk = ""; a.userHold(t += 100); CHECK(a.screenOn() && !a.locked() && h.talk == ""); holdWake(a, t); CHECK(a.locked()); a.screenKey(t += 100); CHECK(!a.screenOn());
  a.talkBegin(t += 100, key('d', 2), TK_LISTEN); CHECK(a.screenOn() && a.screen() == S_TALK); shot(a, "x"); a.talkEnd(t += 2000, "Край, чу се всичко", 100, 2, false, "Рая", App::TONE_BAD); CHECK(st.at(raya).unread == 1); a.tick(t += 8100); CHECK(a.locked() && !a.screenOn()); st.markRead(raya);
  a.userPress(t += 1000); a.userPress(t += 200); CHECK(a.screen() == S_HOME); shot(a, "x"); a.go(S_MORE); shot(a, "x"); h.stops = 0;
  tap("Батерия"); shot(a, "24-battery"); tap("Назад"); shot(a, "x"); setup(a, h, st, t, tap); menuTests(a, h, st, t, tap); extras(a, h, st, t, tap); news(a, h, st, t, tap); repeater(a, h, t, tap); updateTests(a, h, t, tap); mapTests(a, h, t, tap); garminTests(a, h, t, tap); deviceTests(a, h, st, t, tap); a.go(S_MORE); shot(a, "x"); tap("Настройки"); shot(a, "25-settings");
  tap("Екран и меню"); shot(a, "25a-screen"); tap("Долна лента"); shot(a, "x"); a.go(S_MORE); shot(a, "26-bar-icons"); a.set.nav = 2; a.changed(); shot(a, "27-bar-text"); a.set.nav = 0;
  shot(a, "x"); tap("Бързи настройки"); mid = true; shot(a, "x"); t += 40; a.tick(t); shot(a, "27b-quick-slides"); mid = false; shot(a, "28-quick"); h.phone = false; shot(a, "28b-quick-code"); h.phone = true; tickerTests(a); shot(a, "x");
  auto spot = [&](const char* l) { int v; for (int s = 0; s < 400; s += 10) { a.scrollTo(s); shot(a, "x"); if ((v = a.spotY(tr(l, a.set.lang))) > 0 && a.has(tr(l, a.set.lang))) return v; } CHECK(!"no slider"); return 100; };
  int y = spot("Яркост"); a.touch(t += 100, true, 60, y); a.touch(t += 20, true, cv.w() - 58, y); a.touch(t += 20, false, cv.w() - 58, y); CHECK(a.set.brightness >= 95); CHECK(h.applied.brightness == a.set.brightness);
  CHECK(h.saved > 0); shot(a, "29-bright");
  { size_t n = h.beeps.size(); tap("Звук"); shot(a, "29b-mute"); CHECK(a.set.mute && h.beeps.size() == n); Msg m = msg("x", 0); a.newMessage(t, raya, m); CHECK(h.beeps.size() == n);
    a.missed(t, st.at(raya).key, "Рая"); CHECK(st.at(st.find(key('d', 2))).last.text == tr("Търси те с глас, но говорът ти е изключен", a.set.lang)); shot(a, "x"); tap("Звук"); shot(a, "29c-sound"); CHECK(!a.set.mute && h.beeps.size() == n + 1);
    y = spot("Сила"); a.touch(t += 100, true, 60, y); a.touch(t += 20, false, 60, y); CHECK(a.set.volume == 5); a.set.volume = 60;
    int th = a.set.theme; for (int k = 1; k <= 3; k++) { shot(a, "x"); tap("Тема"); shot(a, k == 1 ? "29d-theme" : "x"); CHECK(a.set.theme == (th + k) % 3); } a.tick(t += 4000); shot(a, "x"); }
  quick(a, h, t, tap);
  int rot = a.set.rotation; tap("Завърти"); CHECK((a.set.rotation & 1) != (rot & 1)); a.set.rotation = rot; shot(a, "x");
  tap("Затвори"); shot(a, "x");
  t += 27500; a.tick(t); shot(a, "29b-off-soon"); a.touch(t, true, 1, 100); a.touch(t, false, 1, 100); shot(a, "x"); a.go(S_HOME); shot(a, "x");
  // lock and unlock; a new message lights the screen, a channel does not
  st.add(raya, msg("Стигнахме!", 20)); st.add(ch, msg("Рая: Здравейте", 10));
  t += 31000; a.tick(t); CHECK(a.locked() && !a.screenOn() && !h.on);
  Msg m = msg("x", 0); a.newMessage(t, ch, m); CHECK(!a.screenOn()); a.newMessage(t, raya, m); CHECK(a.screenOn() && a.locked()); shot(a, "30-lock");
  a.set.lock_text = 1; shot(a, "31-lock-text"); a.set.lock_text = 2; shot(a, "32-lock-count"); a.set.lock_text = 0;
  a.touch(t += 50, true, 100, 100); a.touch(t += 50, false, 100, 100); CHECK(a.locked());
  a.userPress(t += 1000); CHECK(a.locked()); a.userPress(t += 2000); CHECK(a.locked()); a.userPress(t += 250); CHECK(a.screen() == S_HOME);
  // none and saving: nothing slides
  for (int l = 1; l < 3; l++) { a.set.anim = l; mid = true; shot(a, "x"); tap("Чатове"); shot(a, "x"); std::vector<uint16_t> p = px; t += 50; a.tick(t); shot(a, "x"); CHECK(p == px); mid = false; tap("Начало"); shot(a, "x"); } a.set.anim = 0;
  // night
  NOW += 6 * 3600; a.changed(); CHECK(a.dark()); shot(a, "33-night-home"); tap("Чатове"); shot(a, "34-night-chats"); tap("Иво"); shot(a, "35-night-chat"); tap("Пиши тук"); shot(a, "36-night-keys");
  NOW -= 6 * 3600; CHECK(!a.dark()); tests24(a, h, st, t, tap); tests26(a, h, st, t, tap); tests27(a, h, st, t, tap);
  // nothing yet, clock not set, no battery reading
  MemFs f0; MsgStore s0(f0); s0.begin(); SimHost h0; h0.bat = -1; h0.g = 0; App e(s0, h0); e.set.rotation = rotation; e.set.lang = en; e.begin(1); uint32_t keep = NOW; NOW = 0;
  shot(e, "X0-first"); { uint32_t u = 1000; auto te = [&](const char* l) { if (!e.tapLabel(u += 300, tr(l, e.set.lang)) && !e.tapLabel(u, l)) { printf("no %s\n", l); fails++; } }; te("Часови пояс"); CHECK(e.screen() == S_CHOICE); shot(e, "X1-zones"); for (int y = 0; y < 2200; y += 130) { e.scrollTo(y); shot(e, "x"); } e.scrollTo(700); shot(e, "X2-zones-more"); te("Назад"); CHECK(e.screen() == S_FIRST); shot(e, "x"); te("Мрежа"); CHECK(e.screen() == S_RADIO); shot(e, "x"); te("Назад"); CHECK(e.screen() == S_FIRST); shot(e, "x"); te("Напред"); CHECK(e.screen() == S_TEST && e.set.tested); }
  shot(e, "40-first-home"); e.go(S_CHATS); shot(e, "41-first-chats"); e.go(S_PEOPLE); shot(e, "42-first-people"); e.go(S_QUICK); shot(e, "43-first-quick"); e.go(S_LOCK); shot(e, "44-first-lock"); NOW = keep;
  // one after another from the same person: one name, the time at the end of each
  { int g = s0.ensure(key('c', 9), "Планина"); auto put = [&](const char* s, int ago, bool out) { Msg m = msg(s, ago); m.out = out; m.state = out ? ST_SENT : 0; m.id = s0.add(g, m); };
    put("Рая: Тръгнахме от Алеко", 1500, false); put("Рая: Вали слаб сняг", 1450, false); put("Рая: На Черни връх сме след около час, ако времето не се развали съвсем", 1400, false); put("Иво: Чакам ви там", 1300, false); put("Добре", 900, true); put("Взимам чай", 880, true); put("И котките", 100, true);
    e.openChat(g, S_CHATS); shot(e, "E1-group"); e.scrollTo(500); shot(e, "E2-group-up"); CHECK(e.tapLabel(9000, "Рая: Вали слаб сняг") && e.screen() == S_MSG); }
}

// the very first start: it asks again until it was answered; every zone against what the tz database says
static void firstTests(App& a, SimHost&) {
  uint32_t t = 2000; auto tap = [&](const char* l) { CHECK(a.tapLabel(t += 300, l)); a.tick(t += 60); shot(a, "x"); };
  tap("English"); CHECK(a.set.lang == 1 && a.set.lang_en == 1 && a.screen() == S_FIRST); a.screenOff(t += 100); a.userPress(t += 3000); a.userPress(t += 200); shot(a, "x"); CHECK(a.screen() == S_FIRST);
  tap("Time zone"); a.scrollTo(700); shot(a, "x"); tap("Berlin, Rome, Belgrade"); CHECK(a.set.tz == 1 && a.screen() == S_FIRST); tap("Български"); CHECK(!a.set.lang); tap("Напред"); CHECK(a.screen() == S_TEST && a.set.tested); tap("Назад"); CHECK(a.screen() == S_HOME);
  struct { int zone; uint32_t utc; int minutes; } Z[] = {{0, 1815000000, 60}, {0, 1800000000, 0}, {3, 1815000000, 180}, {4, 1815000000, 0}, {13, 1815000000, 345},
    {27, 1805002199, -210}, {27, 1805002200, -150}, {27, 1825561799, -150}, {27, 1825561800, -210}, {27, 1836451799, -210}, {27, 1836451800, -150}, {27, 1857011399, -150}, {27, 1857011400, -210}, {27, 1962854999, -210}, {27, 1962855000, -150}, {27, 1983414599, -150}, {27, 1983414600, -210}, {28, 1805003999, -240}, {28, 1805004000, -180}, {28, 1825563599, -180}, {28, 1825563600, -240}, {28, 1836453599, -240}, {28, 1836453600, -180}, {28, 1857013199, -180}, {28, 1857013200, -240}, {28, 1962856799, -240}, {28, 1962856800, -180}, {28, 1983416399, -180}, {28, 1983416400, -240}, {30, 1805007599, -300}, {30, 1805007600, -240}, {30, 1825567199, -240}, {30, 1825567200, -300}, {30, 1836457199, -300}, {30, 1836457200, -240}, {30, 1857016799, -240}, {30, 1857016800, -300}, {30, 1962860399, -300}, {30, 1962860400, -240}, {30, 1983419999, -240}, {30, 1983420000, -300}, {32, 1805011199, -360}, {32, 1805011200, -300}, {32, 1825570799, -300}, {32, 1825570800, -360}, {32, 1836460799, -360}, {32, 1836460800, -300}, {32, 1857020399, -300}, {32, 1857020400, -360}, {32, 1962863999, -360}, {32, 1962864000, -300}, {32, 1983423599, -300}, {32, 1983423600, -360}, {34, 1805014799, -420}, {34, 1805014800, -360}, {34, 1825574399, -360}, {34, 1825574400, -420}, {34, 1836464399, -420}, {34, 1836464400, -360}, {34, 1857023999, -360}, {34, 1857024000, -420}, {34, 1962867599, -420}, {34, 1962867600, -360}, {34, 1983427199, -360}, {34, 1983427200, -420}, {36, 1805018399, -480}, {36, 1805018400, -420}, {36, 1825577999, -420}, {36, 1825578000, -480}, {36, 1836467999, -480}, {36, 1836468000, -420}, {36, 1857027599, -420}, {36, 1857027600, -480}, {36, 1962871199, -480}, {36, 1962871200, -420}, {36, 1983430799, -420}, {36, 1983430800, -480}, {37, 1805021999, -540}, {37, 1805022000, -480}, {37, 1825581599, -480}, {37, 1825581600, -540}, {37, 1836471599, -540}, {37, 1836471600, -480}, {37, 1857031199, -480}, {37, 1857031200, -540}, {37, 1962874799, -540}, {37, 1962874800, -480}, {37, 1983434399, -480}, {37, 1983434400, -540}, {0, 1806195599, 0}, {0, 1806195600, 60}, {0, 1824944399, 60}, {0, 1824944400, 0}, {0, 1837645199, 0}, {0, 1837645200, 60}, {0, 1856393999, 60}, {0, 1856394000, 0}, {0, 1964048399, 0}, {0, 1964048400, 60}, {0, 1982797199, 60}, {0, 1982797200, 0}, {1, 1806195599, 60}, {1, 1806195600, 120}, {1, 1824944399, 120}, {1, 1824944400, 60}, {1, 1837645199, 60}, {1, 1837645200, 120}, {1, 1856393999, 120}, {1, 1856394000, 60}, {1, 1964048399, 60}, {1, 1964048400, 120}, {1, 1982797199, 120}, {1, 1982797200, 60}, {4, 1806195599, -60}, {4, 1806195600, 0}, {4, 1824944399, 0}, {4, 1824944400, -60}, {4, 1837645199, -60}, {4, 1837645200, 0}, {4, 1856393999, 0}, {4, 1856394000, -60}, {4, 1964048399, -60}, {4, 1964048400, 0}, {4, 1982797199, 0}, {4, 1982797200, -60}, {2, 1806195599, 120}, {2, 1806195600, 180}, {2, 1824944399, 180}, {2, 1824944400, 120}, {2, 1837645199, 120}, {2, 1837645200, 180}, {2, 1856393999, 180}, {2, 1856394000, 120}, {2, 1964048399, 120}, {2, 1964048400, 180}, {2, 1982797199, 180}, {2, 1982797200, 120}};
  for (auto& z : Z) { if (zoneOffset(z.zone, z.utc) != z.minutes * 60) printf("zone %d at %u: %d\n", z.zone, z.utc, (int)zoneOffset(z.zone, z.utc) / 60); CHECK(zoneOffset(z.zone, z.utc) == z.minutes * 60); }
}

void voiceTests(int& fails);
// sim <folder> [part]: 0 the log, the voice and the sun; 1..4 the screens (lying/upright, Bulgarian/English). run.sh runs them side by side
int main(int c, char** v) {
  OUT = c > 1 ? v[1] : ".";
  int part = c > 2 ? atoi(v[2]) : 0;
  if (c > 3) TEXT = atoi(v[3]);
  if (part) screens((part - 1) & 1, (part - 1) & 2);
  else {
  storeTests(); spareTests(); wordTests(); placeTests(); panelTests(); signTests(); greekTests(); garminFileTests(); edgeTests(); lostTests(); backupTests(); saverTests(); orbitTests(); newTests(); skyTests(); { MemFs fs; MsgStore st(fs); st.begin(); SimHost h; App a(st, h); a.begin(1000); CHECK(a.screen() == S_FIRST && !a.set.tested); shot(a, "x"); firstTests(a, h); } voiceTests(fails);
  int r, s; CHECK(sunTimes(NOW, 42.7f, 23.32f, r, s));   // Sofia, 24 Dec: 7:54 and 16:57 local
  printf("sun %d:%02d %d:%02d\n", (r + 120) / 60, (r + 120) % 60, (s + 120) / 60, (s + 120) % 60);
  CHECK(abs(r + 120 - 474) < 5 && abs(s + 120 - 1017) < 5);
  }
  CHECK(missing_texts == 0); if (missing_texts) printf("  no English for: %s\n", missing_text);
  for (auto& c : cut_texts) { printf("wrong: a text is cut: %s, %s\n", c.first.c_str(), c.second.c_str()); fails++; }
  printf(fails ? "part %d: %d FAILED\n" : "part %d: all passed\n", part, fails);
  return fails != 0;
}
