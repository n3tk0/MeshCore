// SPDX-License-Identifier: GPL-3.0-only
// The second half of UITask: contacts' extras, tools for the radio, repeaters.
#include <target.h>
#include "UITask.h"
#include <algorithm>
#include "../../MyMesh.h"
#include "../../ui-encoder/UIHelpers.h"
#include "Words.h"

extern MyMesh the_mesh;
using namespace l2;

static constexpr const char* PASSWORDS_FILE = "/l2pw";
static constexpr const char* WORDS_FILE = "/l2words";
static constexpr const char* PLACES_FILE = "/l2places";
static constexpr size_t ROUTE_MEMORY = 1800000;              // the table of the search for a way and what else it needs
static constexpr uint32_t ANSWER_MIN = 5000, ANSWER_MORE = 3000;

uint32_t UITask::answerBy(uint32_t est) { return millis() + (est > ANSWER_MIN ? est : ANSWER_MIN) + ANSWER_MORE; }

void UITask::beginTools() {
  int n = the_mesh.loadUIFile(PASSWORDS_FILE, (uint8_t*)_pw, sizeof(_pw));
  if (n < 0 || n % sizeof(Password)) memset(_pw, 0, sizeof(_pw));
  for (auto& p : _pw) p.pw[sizeof(p.pw) - 1] = 0;
  std::vector<char> b(36000);                      // the longest file Learn can write is 34 KB
  n = the_mesh.loadUIData(WORDS_FILE, (uint8_t*)b.data(), b.size());
  if (n > 0) _learned.load(b.data(), n);
  _card.begin((P4Board*)_board);
}

// ---------------------------------------------------------------- words

void UITask::suggest(const char* prev, const char* word, char out[3][32]) { _learned.suggest(prev, word, out); if (word[0]) suggestWords(word, out); }
void UITask::learn(const char* text) { _learned.learn(text, knownWord); if (_learned.dirty()) _words_at = millis() | 1; }
void UITask::forgetWords() { _learned.clear(); _words_at = millis() | 1; }

// ---------------------------------------------------------------- contacts

void UITask::setFav(const ConvKey& k, bool on) { ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6); if (c) the_mesh.setContactFav(*c, on); }
void UITask::setTrusted(const ConvKey& k, bool on) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  if (!c) return;
  the_mesh.setContactTelemTrusted(*c, on);
  if (on && (_prefs->telemetry_mode_base == TELEM_MODE_DENY || _prefs->telemetry_mode_loc == TELEM_MODE_DENY)) {   // the mark on a contact counts only then
    if (_prefs->telemetry_mode_base == TELEM_MODE_DENY) _prefs->telemetry_mode_base = TELEM_MODE_ALLOW_FLAGS;
    if (_prefs->telemetry_mode_loc == TELEM_MODE_DENY) _prefs->telemetry_mode_loc = TELEM_MODE_ALLOW_FLAGS;
    the_mesh.savePrefs();
  }
}
bool UITask::block(const ConvKey& k) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  if (!c) return false;
  CBlockResult r = the_mesh.blockContact(*c);
  return r == CBlockResult::ADDED || r == CBlockResult::ALREADY;
}
bool UITask::hideName(const char* name) { return the_mesh.muteSender(name); }
int UITask::hidden(Hidden* out, int max) {
  int n = 0;
  const FilterCommon& f = the_mesh.filter().c;
  for (int i = 0; i < FILTER_BLOCK_COUNT; i++) if (f.block[i].len) {
    if (n < max) {
      Hidden& h = out[n]; h.kind = 'p'; h.slot = i;
      ContactInfo* c = the_mesh.lookupContactByPubKey(f.block[i].key, f.block[i].len);
      if (c) snprintf(h.name, sizeof(h.name), "%.32s", c->name); else snprintf(h.name, sizeof(h.name), "%02X%02X%02X%02X", f.block[i].key[0], f.block[i].key[1], f.block[i].key[2], f.block[i].key[3]);
    }
    n++;
  }
  for (int i = 0; i < FILTER_RULE_COUNT; i++) if (f.sender_rules[i].name[0]) {
    if (n < max) { Hidden& h = out[n]; h.kind = 's'; h.slot = i; snprintf(h.name, sizeof(h.name), "%.32s", f.sender_rules[i].name); }
    n++;
  }
  return n;
}
bool UITask::unhide(const Hidden& h) { return h.kind == 'p' ? the_mesh.unblockSlot(h.slot) : the_mesh.removeSenderSlot(h.slot); }

bool UITask::repeatOn() { return _prefs->isRepeatEn(); }
bool UITask::setRepeat(bool on) { return the_mesh.setRepeat(on); }

const char* UITask::askTelemetry(const ConvKey& k) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  uint32_t est = 0;
  if (_up.onSide()) { _tel_tag = 0; return "Първо да свърши обновяването"; }
  if (!c || the_mesh.uiSendTelemetryReq(*c, _tel_tag, est) == MSG_SEND_FAILED) { _tel_tag = 0; return "Не може да се изпрати"; }
  _tel_to = k; _tel_until = answerBy(est);
  return nullptr;
}

// ---------------------------------------------------------------- the link: a TRACE there and back

static void hopName(uint8_t hash, char out[17]) {   // the one repeater whose key starts so, else its number
  ContactInfo c;
  int hits = 0;
  for (int i = MAX_ANON_CONTACTS; i < (int)the_mesh.getNumContacts() + MAX_ANON_CONTACTS && hits < 2; i++)
    if (the_mesh.getContactByIdx(i, c) && c.type == ADV_TYPE_REPEATER && c.id.pub_key[0] == hash && ++hits == 1) ui::utf8Copy(out, c.name, 17);
  if (hits != 1) snprintf(out, 17, "%02X", hash);
}
// Only repeaters pass a TRACE on: it goes to the repeater itself, or to the last one before a person, and back.
const char* UITask::probe(const ConvKey& k) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  if (!c) return "Не може да се изпрати";
  if (!the_mesh.isTxAllowed()) return "Предаването е изключено";
  if (_up.onSide()) return "Първо да свърши обновяването";
  bool known = c->out_path_len != OUT_PATH_UNKNOWN;
  int n = known ? c->out_path_len & 63 : 0, sz = known ? (c->out_path_len >> 6) + 1 : 1, m = 0;
  uint8_t h[MAX_PATH_SIZE];
  bool rep = c->type == ADV_TYPE_REPEATER;
  if (2 * n + 1 > (int)sizeof(h) || (!rep && !n)) return known && !rep ? "Чувате се направо, няма рипитър" : "Още не знам пътя дотам";
  for (int i = 0; i < n; i++) h[m++] = c->out_path[i * sz];
  if (rep) h[m++] = c->id.pub_key[0];
  for (int i = n - (rep ? 1 : 2); i >= 0; i--) h[m++] = c->out_path[i * sz];
  uint32_t est = 0;
  if (!the_mesh.sendTrace(h, m, _probe_tag, est)) return "Не може да се изпрати";
  _probe_state = 1;
  _probe_until = millis() + (est > 4000 ? est : 4000) + 2000;
  return nullptr;
}
void UITask::onTraceRecv(mesh::Packet* pkt, uint32_t tag, uint32_t, uint8_t flags, const uint8_t* snrs, const uint8_t* hashes, uint8_t len) {
  if (_probe_state != 1 || tag != _probe_tag || (flags & 3) || !len) return;
  Probe p{};
  int mid = (len + 1) / 2;   // the farthest one
  p.out4 = p.back4 = 127;
  int8_t last = (int8_t)(pkt->getSNR() * 4);
  for (int i = 0; i <= len; i++) {
    int8_t v = i < len ? (int8_t)snrs[i] : last;
    if (i < mid) p.out4 = std::min(p.out4, v); else p.back4 = std::min(p.back4, v);
    if (p.n < 10) { p.snr4[p.n] = v; if (i < len) hopName(hashes[i], p.name[p.n]); else ui::utf8Copy(p.name[p.n], _prefs->node_name, 17); p.n++; }
  }
  _probe = p; _probe_state = 2;
}
int UITask::probeResult(Probe& p) {
  if (_probe_state == 1 && (int32_t)(millis() - _probe_until) >= 0) _probe_state = 3;
  if (_probe_state == 2) p = _probe;
  return _probe_state;
}

// ---------------------------------------------------------------- the map, places, recorded ways

size_t UITask::spareMemory() { size_t f = ESP.getFreePsram(); return f < ROUTE_MEMORY + 400000 ? 400000 : std::min<size_t>(f - ROUTE_MEMORY, 2000000); }
bool UITask::fix(Fix& f) {
  const uint32_t ms = millis(), step = GPS_STEP_S[_app.set.gps_step];
  if (_gps_how < 2 && step > 1 && _fix_kept.live && _prefs->gps_enabled && ms - _fix_kept_at < step * 1000) { f = _fix_kept; f.age_s += (ms - _fix_kept_at) / 1000; return true; }   // not yet the time for a new one
  LocationProvider* l = _sensors->getLocationProvider();
  LocationProvider::LastFix p;
  if (l) p = l->getLastFix();
  // the phone's position (our Android app, see src/helpers/PhoneLocation.h) when our GPS has none now
  // and the phone's is newer than our last fix
  double plat, plon; uint32_t page;
  bool phone = the_mesh.phoneFix(plat, plon, page);
  if (!p.valid) {                                   // the phone's, the last one of an earlier day, or the place set in the app
    f = Fix();
    if (phone) { f.lat = plat; f.lon = plon; f.age_s = page; f.phone = true; return true; }
    if (_sensors->node_lat == 0 && _sensors->node_lon == 0) return false;
    f.lat = _sensors->node_lat; f.lon = _sensors->node_lon;
    return true;
  }
  f.lat = p.latitude / 1e6; f.lon = p.longitude / 1e6; f.alt = p.altitude / 1000.f; f.sats = p.satellites; f.age_s = l->getLastFixAge();
  f.live = _prefs->gps_enabled && f.age_s < (l->getGpsPeriod() ? l->getGpsPeriod() + 90 : _gps_how < 2 ? step + 9 : 10);
  if (!f.live && phone && page < f.age_s) { f = Fix(); f.lat = plat; f.lon = plon; f.age_s = page; f.phone = true; return true; }
  _fix_kept = f; _fix_kept_at = ms;
  return true;
}
void UITask::gpsStay(int how) { _gps_how = how; }        // loopGps() does it
void UITask::savePlaces(const void* p, size_t n) { if (n) the_mesh.saveUIData(PLACES_FILE, (const uint8_t*)p, n, nullptr, 0); else the_mesh.removeUIData(PLACES_FILE); }
int UITask::loadPlaces(void* p, size_t max) { return the_mesh.loadUIData(PLACES_FILE, (uint8_t*)p, max); }
bool UITask::trackStart() {
  char n[32]; uint32_t t = now();
  if (t) { time_t l = t + tzOffset(t); struct tm g; gmtime_r(&l, &g); strftime(n, sizeof(n), "%Y-%m-%d %H-%M", &g); } else strcpy(n, "track");
  return _card.trackStart(n);
}

// ---------------------------------------------------------------- the air

void UITask::air(Air& a) {
  a.noise = radio_driver.getNoiseFloor();
  a.tx_ms = VOICE_HOUR_MS - _sent_air.left(millis());
  a.window_s = std::min<uint32_t>(millis() / 1000 + 1, 3600);
  a.sent = radio_driver.getPacketsSent(); a.received = radio_driver.getPacketsRecv(); a.errors = radio_driver.getPacketsRecvErrors();
}
void UITask::airListen(bool on) { _listening = on; _air_top = 0; radio_driver.suspendRxDuty(on); }
int UITask::airLevel() { int v = (int)_air_top; _air_top = 0; return v; }
int UITask::scan(float f) {
  float v = 0;
  if (the_mesh.radioOnSideChannel() || !radio_driver.sampleFreqRSSI(f, _prefs->freq, _prefs->bw, _prefs->sf, _prefs->cr, v) || v >= 0) return 0;
  return (int)v;
}

// ---------------------------------------------------------------- repeaters

UITask::Password* UITask::password(const ConvKey& k) { for (auto& p : _pw) if (p.pw[0] && !memcmp(p.key, k.id, 6)) return &p; return nullptr; }
void UITask::savePasswords() { the_mesh.saveUIFile(PASSWORDS_FILE, (const uint8_t*)_pw, sizeof(_pw)); }

void UITask::keepPassword(const ConvKey& k, const char* pw) {
  Password* p = password(k);
  if (!p) { p = &_pw[0]; for (auto& x : _pw) if (!x.pw[0]) { p = &x; break; } if (p->pw[0]) { memmove(_pw, _pw + 1, sizeof(_pw) - sizeof(_pw[0])); p = &_pw[PW_MAX - 1]; } }   // full: the oldest goes
  if (!memcmp(p->key, k.id, 6) && !strcmp(p->pw, pw)) return;
  memcpy(p->key, k.id, 6); snprintf(p->pw, sizeof(p->pw), "%s", pw); savePasswords();
}
const char* UITask::repLogin(const ConvKey& k, const char* pw) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  Password* known = password(k);
  if (!c || (!pw && !known)) return "Не може да се изпрати";
  snprintf(_rep_try, sizeof(_rep_try), "%s", pw ? pw : known->pw[0] == 1 ? "" : known->pw);      // 1 = a room we enter as a guest
  uint32_t est = 0;
  if (the_mesh.uiSendLogin(*c, _rep_try, est) == MSG_SEND_FAILED) return "Не може да се изпрати";
  _rep = k; _rep_wait = RW_LOGIN; _rep_until = answerBy(est);
  return nullptr;
}
const char* UITask::repStatus(const ConvKey& k) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  uint32_t est = 0;
  if (!c || the_mesh.uiSendStatusReq(*c, _rep_tag, est) == MSG_SEND_FAILED) return "Не може да се изпрати";
  _rep = k; _rep_wait = RW_STATUS; _rep_until = answerBy(est);
  return nullptr;
}
const char* UITask::repCommand(const ConvKey& k, const char* cmd) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  uint32_t est = 0;
  if (!c || the_mesh.uiSendCliCmd(*c, cmd, est) == MSG_SEND_FAILED) return "Не може да се изпрати";
  _rep = k; _rep_wait = RW_COMMAND; _rep_until = answerBy(est);
  return nullptr;
}
void UITask::repForget(const ConvKey& k) { Password* p = password(k); if (p) { memset(p, 0, sizeof(*p)); savePasswords(); } if (Room* r = roomOf(k, false)) *r = Room(); }

bool UITask::repeaterReply(const ContactInfo& from, const char* text) {
  if (_rep_wait != RW_COMMAND || !(contactKey(from.id.pub_key) == _rep)) return false;
  _rep_wait = RW_NONE;
  _app.repAnswer(RW_COMMAND, text, nullptr, false);
  return true;
}
bool UITask::onUnhandledResponse(const ContactInfo& from, uint32_t tag, const uint8_t* d, uint8_t len) {
  if (!_ready) return false;
  ConvKey k = contactKey(from.id.pub_key);
  if (_tel_tag && tag == _tel_tag) {
    uint16_t mv = 0; int16_t t = 0; uint8_t hum = 0; bool hb, ht, hh;
    ui::parseLppTelemetry(d, len, mv, t, hum, hb, ht, hh);
    _tel_tag = 0;
    _app.telemetry(k, hb ? mv : 0, ht ? t : -32768, hh ? hum : -1);
    return true;
  }
  if (pushed(k, tag, d, len) || roomAnswer(k, d, len)) return true;
  if (_rep_wait == RW_LOGIN && k == _rep) {
    bool old = len >= 2 && !memcmp(d, "OK", 2);
    if (!old && !(len >= 9 && d[0] == 0)) return false;
    _rep_wait = RW_NONE;
    keepPassword(k, _rep_try);
    _app.repAnswer(RW_LOGIN, "", nullptr, old || d[2]);
    return true;
  }
  if (_look_tag && tag == _look_tag && len >= 2 && d[0] == 1) {
    UpInfo i;
    bool ok = !d[1] && upReadInfo(d, len, i);
    _look_tag = 0;
    _app.upLooked(ok ? &i : nullptr, ok ? 0 : d[1] ? d[1] : 1, (int)(radio_driver.getLastRSSI() + std::min(radio_driver.getLastSNR(), 0.f)));
    return true;
  }
  if (_up.runs() && k == _up_key && len >= 2 && d[0] >= 1 && d[0] <= 7 && !(_rep_wait != RW_NONE && tag == _rep_tag)) { _up.reply(tag, d, len); return true; }
  if (_rep_wait == RW_STATUS && tag == _rep_tag) {
    struct { uint16_t mv, queue; int16_t noise, rssi; uint32_t recv, sent, air, up, sf, sd, rf, rd; uint16_t err; int16_t snr4; uint16_t dd, fd; uint32_t rx_air, recv_err; } s;   // RepeaterStats of the repeater's firmware
    memset(&s, 0, sizeof(s));
    memcpy(&s, d, std::min<size_t>(len, sizeof(s)));
    RepStats r{};
    r.mv = s.mv; r.noise = s.noise; r.rssi = s.rssi; r.snr4 = s.snr4; r.up_s = s.up; r.air_s = s.air; r.rx_air_s = s.rx_air; r.sent = s.sent; r.received = s.recv; r.errors = s.recv_err;
    _rep_wait = RW_NONE;
    _app.repAnswer(RW_STATUS, "", len >= 24 ? &r : nullptr, false);
    return true;
  }
  return false;
}

void UITask::loopTools(uint32_t ms) {
  loopRooms(ms);
  _audio.loop();
  static const Screen CARD_SCREENS[] = {S_MAP, S_TRACKS, S_MAPINFO, S_MAPS, S_VERSION, S_COPY, S_CRASH, S_GETMAP, S_USB, S_WEB, S_TEST, S_PROFILE, S_COVER};
  if (_app.screen() != _card_scr) { _card_scr = _app.screen(); for (Screen s : CARD_SCREENS) if (s == _card_scr) _card.lookAgain(); }
  _card.loop();
  if (_rep_wait != RW_NONE && (int32_t)(ms - _rep_until) >= 0) {
    RepWait w = _rep_wait; _rep_wait = RW_NONE;
    _app.repAnswer(w, nullptr, nullptr, false);
  }
  if (_tel_tag && (int32_t)(ms - _tel_until) >= 0) { _tel_tag = 0; _app.telemetry(_tel_to, 0, -32768, -1); }
  if (_listening && ms - _air_at >= 25) {
    _air_at = ms;
    float v;
    uint32_t got = radio_driver.getPacketsRecv();
    if (got != _air_seen) { _air_seen = got; v = radio_driver.getLastRSSI(); if (v < 0 && (!_air_top || v > _air_top)) _air_top = v; }   // a packet: its own level
    if (radio_driver.sampleIdleRSSI(v) && v < 0 && (!_air_top || v > _air_top)) _air_top = v;
  }
  if (_words_at && (int32_t)(ms - _words_at) > 5000 && !_app.sliding() && !_touching) saveWords();
}
void UITask::saveWords() {
  if (!_words_at) return;
  _words_at = 0;
  std::string s = _learned.save();
  if (the_mesh.saveUIData(WORDS_FILE, nullptr, 0, (const uint8_t*)s.data(), s.size())) _learned.saved();
}
