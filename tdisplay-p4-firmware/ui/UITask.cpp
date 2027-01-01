// SPDX-License-Identifier: GPL-3.0-only
#include <target.h>
#include "UITask.h"
#include <algorithm>
#include <stddef.h>
#include <LittleFS.h>
#include <math.h>
#include <helpers/LocalTime.h>
#include "../../MyMesh.h"
#include <helpers/esp32/SerialBLEInterface.h>
#include "Words.h"
#include "../core/Menu.h"
#include <esp_random.h>
#include <esp_ota_ops.h>
#include <esp_task_wdt.h>
#include <fcntl.h>
#include <unistd.h>

extern MyMesh the_mesh;
extern SerialBLEInterface bluetooth_interface;   // of main.cpp
using namespace l2;

static constexpr uint32_t VALID_EPOCH = CLOCK_VALID_EPOCH;   // platformio.ini. Before that nobody has set the clock: without power it begins on 1 March 2026
static constexpr uint32_t HOLD_MS = 350;               // the User button: shorter = Home, longer = talk
static constexpr const char* SETTINGS_FILE = "/l2ui";
static constexpr const char* AIR_FILE = "/l2air";

// ---------------------------------------------------------------- the message log on its own flash partition

// Past Arduino's File: that one keeps 4 KB in memory and its close() does not tell when they did not fit.
bool flashWrite(const char* path, const uint8_t* d, size_t n, bool add) {
  int f = open(path, O_WRONLY | O_CREAT | (add ? O_APPEND : O_TRUNC), 0666);
  if (f < 0) return false;
  bool ok = true;
  for (size_t i = 0; ok && i < n; ) { ssize_t k = write(f, d + i, std::min<size_t>(4096, n - i)); ok = k > 0; i += ok ? k : 0; esp_task_wdt_reset(); }
  return !close(f) && ok;
}

class FlashLog : public LogFs {
  fs::LittleFSFS _fs;
  bool _ok = false;
  long _free = 0;
  int _age = 1000;
  struct Path { char s[40]; Path(const char* n) { snprintf(s, sizeof(s), "/%s", n); } };
public:
  bool begin() { return _ok = _ok || _fs.begin(true, "/msgs", 6, "msgs"); }
  fs::FS* disk() { return _ok ? &_fs : nullptr; }
  void list(void (*cb)(const char*, void*), void* arg) override {
    if (!_ok) return;
    File d = _fs.open("/");
    for (File f = d.openNextFile(); f; f = d.openNextFile()) if (!f.isDirectory()) cb(f.name(), arg);
  }
  long size(const char* n) override {
    if (!_ok || !_fs.exists(Path(n).s)) return -1;
    File f = _fs.open(Path(n).s, "r");
    return f ? (long)f.size() : -1;
  }
  int read(const char* n, long ofs, uint8_t* buf, int len) override {
    if (!_ok) return 0;
    if (!_rd || _rd_name != n) { if (_rd) _rd.close(); _rd = _fs.open(Path(n).s, "r"); _rd_name = n; _rd_pos = 0; }
    if (!_rd) return 0;
    if (ofs != _rd_pos && !_rd.seek(ofs)) return 0;
    int r = _rd.read(buf, len);
    _rd_pos = ofs + (r > 0 ? r : 0);
    return r > 0 ? r : 0;
  }
  bool append(const char* n, const uint8_t* buf, int len) override {
    if (!_ok) return false;
    done();
    _age++;
    return flashWrite((std::string("/msgs/") + n).c_str(), buf, len, true);
  }
  bool rename(const char* a, const char* b) override { done(); _age = 1000; return _ok && _fs.rename(Path(a).s, Path(b).s); }
  void remove(const char* n) override { done(); _age = 1000; if (_ok && _fs.exists(Path(n).s)) _fs.remove(Path(n).s); }
  long freeBytes() override {   // counting walks the whole file system: only now and then
    if (_ok && _age >= 32) { _free = (long)_fs.totalBytes() - (long)_fs.usedBytes(); _age = 0; }
    return _free;
  }
  void end() { done(); _ok = false; _fs.end(); }
  void done() { if (_rd) _rd.close(); _rd = File(); _rd_name.clear(); }   // a file kept open for reading must not outlive a change
private:
  File _rd;
  std::string _rd_name;
  long _rd_pos = 0;
};
static FlashLog flash_log;
fs::FS* messageFs() { return flash_log.disk(); }
void messageFsEnd() { flash_log.end(); }
void messageFsDone() { flash_log.done(); }
bool messageFsBegin() { return flash_log.begin(); }

// ---------------------------------------------------------------- start

UITask::UITask(mesh::MainBoard* board, P4Display* display) : AbstractUITask(board), _disp(display), _store(flash_log), _bat(flash_log), _app(_store, *this) {}

// a shorter file comes from an older version: the rest stays default. false = there is none
bool UITask::loadSettings(Settings& s) {
  std::vector<uint8_t> b(sizeof(Settings));
  int n = the_mesh.loadUIFile(SETTINGS_FILE, b.data(), b.size()), first = offsetof(Settings, gps_tile);   // what 0.17b added begins there
  constexpr int V17 = offsetof(Settings, sat_hand);      // and this is where it ended
  bool have = n > 0 && b[0] == s.version;
  if (have) {
    memcpy((void*)&s, b.data(), n < V17 ? std::min(n, first) : n);
    if (n < V17) { if (!s.gps_step) s.gps_step = 3; if (s.rotation == 1) s.rotation = 3; }           // every second was the default, and upright was the other way round
  }
  s.unlock = 2; s.sos_keys = 1;                          // the T-Display P4 has only BOOT: it unlocks, held; no SOS by presses
  if (s.haptic > 2) s.haptic = 2;
  if (s.rot_lock > 1 || n <= (int)offsetof(Settings, haptic)) s.rot_lock = 0;   // a copy from the L2 Pro ends before haptic: there it is padding
  if (s.text >= TEXTS) s.text = 0;
  if (s.nav > 2) s.nav = 0;
  if (s.undo > 2) s.undo = 0;
  if (s.theme > 2) s.theme = 0;
  if (s.lock_text > 2) s.lock_text = 0;
  if (s.anim > 2) s.anim = 0;
  if (s.tz > 3) s.tz = 2;
  if (s.talk_mode >= VOICE_MODES) s.talk_mode = 0;
  if (s.talk_in > 2) s.talk_in = 0;
  if (s.color >= COLORS) s.color = 0;
  if (s.night_color > COLORS) s.night_color = 0;
  if (s.map_hide > 4) s.map_hide = 0;
  s.learn &= 1; s.mute &= 1; if (s.sound > 2) s.sound = 0; if (s.quiet > 2) s.quiet = 0;
  if (s.bat_adj < -150 || s.bat_adj > 150) s.bat_adj = 0;
  for (auto& t : s.ready) t[sizeof(t) - 1] = 0;
  s.rotation &= 3; s.off_after &= 3; if (s.unlock > 2) s.unlock = 0; s.home_all &= 1; s.lang &= 1; s.lang_en &= 1;
  if (s.brightness < 5 || s.brightness > 100) s.brightness = 50;
  if (s.volume < 5 || s.volume > 100) s.volume = 60;
  s.tested &= 1; s.bt_off &= 1; s.pin_on &= 1; s.share_every &= 3; s.share_for &= 3; s.sos_keys &= 1; s.sos &= 1;
  if (n < (int)(offsetof(Settings, sos_else) + sizeof(ConvKey)) || s.sos_else.kind != 'c') s.sos_else = ConvKey{};           // the bytes there were padding before 0.19b
  for (ConvKey* k : {&s.share_to, &s.sos_to}) if (k->kind != 'c' && k->kind != 'd') *k = ConvKey{};
  if (!s.sos_to.kind && !s.sos_else.kind) s.sos = 0;
  if (!s.share_to.kind) s.share_until = 0;
  s.bt_nap &= 1; s.wifi_off &= 1; if (s.bt_idle >= BT_IDLES) s.bt_idle = 0; if (s.gps_step >= GPS_STEPS) s.gps_step = 3;
  s.gps_tile &= 1; s.gps_sleep &= 1; s.tall_rot = s.tall_rot == 1 ? 1 : 3; s.wide_rot &= 2; if (s.user_key > 5) s.user_key = 0; if (s.people > 3) s.people = 0;
  for (auto& r : s.radios) r.name[sizeof(r.name) - 1] = 0;
  s.own_map[sizeof(s.own_map) - 1] = 0;
  // since 0.24b; the bytes there were padding or are not in the file
  static constexpr int V24 = offsetof(Settings, sos_else) + sizeof(ConvKey);
  // only a file from before it: a later one that is just shorter (the next field, a copy from the other device) keeps its own
  if (n <= V24) { static const Settings fresh = Settings(); memcpy((uint8_t*)&s + V24, (const uint8_t*)&fresh + V24, sizeof(Settings) - V24); }
  for (int i = 0; i < 3; i++) if (s.tabs[i] >= FN_COUNT) s.tabs[i] = i;
  for (int i = 0; i < 4; i++) if (s.favs[i] >= FN_COUNT) s.favs[i] = FN_TALK + i;
  if (s.back_state > 3 || (!s.back_at && s.back_state)) s.back_state = 0;
  s.team_on &= 1; if (s.team_every > 3) s.team_every = 1; if (s.team_far > 4) s.team_far = 2; if (s.team_quiet > 3) s.team_quiet = 1; s.tak &= 1; s.rooms_off &= 1;
  for (ConvKey* k : {&s.back_to, &s.team}) if (k->kind != 'c' && k->kind != 'd') *k = ConvKey{};
  if (s.team.kind != 'c') s.team_on = 0;
  for (auto& k : s.board) if (k.kind != 'd') k = ConvKey{};
  for (auto& q : s.scopes) { if (q.ch.kind != 'c') q = Scope(); q.region[sizeof(q.region) - 1] = 0; }
  for (auto& r : s.regions) r[sizeof(r) - 1] = 0;
  return have;
}

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* prefs, MultiSerialInterface* serial, mesh::Mesh*, uint32_t pin, const char*, const char*) {
  _sensors = sensors; _prefs = prefs; _interfaceManager = serial; _pin = pin;
  esp_ota_img_states_t trial;
  _trial = esp_ota_get_state_partition(esp_ota_get_running_partition(), &trial) == ESP_OK && trial == ESP_OTA_IMG_PENDING_VERIFY;
  if (!display) return;   // no screen found: works as a plain companion (and a new version that cannot find it is not kept)
  _light = _disp->level();   // the start picture is lit: go on from there
  beginDevice();
  _log_ok = flash_log.begin();
  if (!_log_ok) Serial.println("message log: no file system");
  _store.begin();
  _bat.begin();
  flash_log.done();
  Settings s;
  loadSettings(s);
  if (_bt_trial_bad && s.bt_nap) { s.bt_nap = 0; _settings_dirty = true; }   // it broke while this was on trial
  _app.set = s;
  _card.own(s.own_map);
  syncChannels();
  _audio.begin((P4Board*)_board);
  _haptic.begin(); _tilt.begin();
  _audio.volume(s.volume);
  _net.load(&_card);
  VoiceBudget::Kept air;
  if (the_mesh.loadUIFile(AIR_FILE, (uint8_t*)&air, sizeof(air)) == (int)sizeof(air)) _budget.load(millis(), now(), air);
  beginTools();
  usbDiskStart();
  _app.setScratch(_disp->scratch(), _disp->frameSize());
  _ready = true;
  if (s.bt_off) disableBluetooth();
  if (!_app.set.agc_set) { _app.set.agc_set = 1; _settings_dirty = true; setRxRefresh(true); }
  bluetooth_interface.setCalmAdvertising(true);
  _app.begin(millis());
  { esp_task_wdt_config_t w = {30000, 0, true}; esp_task_wdt_reconfigure(&w); }   // the start may take longer, the rest not: see P4Board::begin()
}

ConvKey UITask::contactKey(const uint8_t* pub) { ConvKey k; k.kind = 'd'; memcpy(k.id, pub, 6); return k; }
ConvKey UITask::channelKey(const mesh::GroupChannel& ch) {   // a hash: the secret itself must not show in a file name
  ConvKey k; k.kind = 'c';
  mesh::Utils::sha256(k.id, 6, ch.secret, sizeof(ch.secret));
  return k;
}
int UITask::channelOf(const ConvKey& k, ChannelDetails& ch) const {
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) if (the_mesh.getChannel(i, ch) && ch.name[0] && channelKey(ch.channel) == k) return i;
  return -1;
}
void UITask::syncChannels() {   // every channel is in the list, also before its first message
  ChannelDetails ch;
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) if (the_mesh.getChannel(i, ch) && ch.name[0]) _store.ensure(channelKey(ch.channel), ch.name);
}

// ---------------------------------------------------------------- messages

void UITask::store(const ConvKey& k, const char* name, Msg& m) {
  int i = _store.ensure(k, name);
  if (!m.out) l2::plainReaction(m.text, k.kind == 'c');
  m.ts = now() ? now() : m.ts;   // our clock, so that the order makes sense; theirs only while ours is not set
  m.id = _store.add(i, m);
  if (m.id) _app.newMessage(millis(), i, m); else _app.lostMessage(millis(), i);
}
void UITask::onMessageRecv(mesh::Packet* pkt, const ContactInfo& from, uint8_t type, uint32_t ts, const char* text) {
  if (_ready && type == TXT_TYPE_CLI_DATA && repeaterReply(from, text)) return;
  if (!_ready || (type != TXT_TYPE_PLAIN && type != TXT_TYPE_SIGNED_PLAIN)) return;
  Msg m;
  m.ts = ts; m.text = text; m.snr4 = pkt->_snr; m.hops = pkt->isRouteFlood() ? pkt->path_len & 63 : 0xFF;
  store(contactKey(from.id.pub_key), from.name, m);
}
// a post in a room: who wrote it stands before the text, as in a channel
void UITask::onRoomPostRecv(mesh::Packet* pkt, const ContactInfo& room, const uint8_t* author, uint32_t ts, const char* text) {
  if (!_ready) return;
  char who[33]; ContactInfo* c = the_mesh.lookupContactByPubKey(author, 4);
  if (c) snprintf(who, sizeof(who), "%.32s", c->name); else snprintf(who, sizeof(who), "%02X%02X%02X%02X", author[0], author[1], author[2], author[3]);
  Msg m;
  m.ts = ts; m.text = std::string(who) + ": " + text; m.snr4 = pkt->_snr; m.hops = pkt->isRouteFlood() ? pkt->path_len & 63 : 0xFF; m.mention = isMention(text);
  store(contactKey(room.id.pub_key), room.name, m);
}
// written on the phone: the same chat goes on here
void UITask::onAppMessageSent(const ContactInfo& to, uint32_t ts, const char* text, uint32_t ack) {
  if (!_ready || to.type == ADV_TYPE_REPEATER || to.type == ADV_TYPE_SENSOR) return;
  ConvKey k = contactKey(to.id.pub_key);
  for (auto& o : _out) if (o.id && o.ts == ts && o.to == k && !strcmp(o.text, text)) { if (ack) o.acks[o.sent++ & 3] = ack; _store.setState(k, o.id, ST_SENT); _app.changed(); return; }   // another attempt of it
  uint32_t id = _app.fromPhone(k, to.name, now() ? now() : ts, text, ST_SENT);
  if (!id) return;
  Outgoing* o = nullptr;
  for (int n = 0; n < OUT_MAX && !o; n++) { Outgoing& x = _out[(_out_next + n) % OUT_MAX]; if (!x.waiting) { o = &x; _out_next = (_out_next + n + 1) % OUT_MAX; } }
  if (!o) return;
  o->waiting = false; o->id = id; o->to = k; o->ts = ts; o->tries = TRIES; memset(o->acks, 0, sizeof(o->acks)); o->acks[0] = ack; o->sent = 1;   // the phone tries again, not we
  snprintf(o->text, sizeof(o->text), "%s", text);
}
void UITask::onAppChannelMessageSent(const mesh::GroupChannel& ch, uint32_t ts, const char* text, size_t len) {
  if (!_ready) return;
  ConvKey k = channelKey(ch);
  uint32_t id = _app.fromPhone(k, nullptr, now() ? now() : ts, std::string(text, len).c_str(), ST_SENT);
  if (!id) return;
  Passed& p = _passed[_passed_next]; _passed_next = (_passed_next + 1) % PASSED_MAX;
  p = Passed(); p.id = id; p.ts = ts; p.to = k;
}
uint8_t UITask::channelScope(const mesh::GroupChannel& ch, uint8_t key[16]) {
  if (!_ready) return 0;
  bool any = false; for (auto& s : _app.set.scopes) any |= s.ch.kind != 0;
  const char* r = any ? _app.channelRegion(channelKey(ch)) : nullptr;
  if (!r) return 0;
  if (!r[0]) return 2;
  MyMesh::uiScopeKey(r, key);
  return 1;
}
void UITask::setRegion(const char* name) { the_mesh.uiSetDefaultScope(name); }
void UITask::onChannelMessageRecv(mesh::Packet* pkt, ChannelDetails& ch, const char* text) {
  if (!_ready) return;
  Msg m;
  m.text = text; m.snr4 = pkt->_snr; m.hops = pkt->isRouteFlood() ? pkt->path_len & 63 : 0xFF; m.mention = isMention(text);
  store(channelKey(ch.channel), ch.name, m);
}

// "@name" or "@[name]" (as the phone app writes it), Latin letters in any case, the whole name only
bool UITask::isMention(const char* text) const {
  const char* name = _prefs->node_name;
  int nl = strlen(name);
  if (!nl) return false;
  for (const char* p = strchr(text, '@'); p; p = strchr(p + 1, '@')) {
    const char* q = p + 1;
    bool bracket = *q == '[';
    if (bracket) q++;
    if (strncasecmp(q, name, nl) != 0) continue;
    uint8_t after = q[nl];
    if (bracket ? after == ']' : !(isalnum(after) || after == '_' || after & 0x80)) return true;
  }
  return false;
}

size_t UITask::maxText(const ConvKey& k) {
  size_t max = MAX_TEXT_LEN - 8;
  if (k.kind == 'c') { size_t n = strlen(_prefs->node_name) + 2; max = max > n ? max - n : 0; }
  return max > MAX_TEXT ? MAX_TEXT : max;
}
bool UITask::canSend(const ConvKey& k) {
  if (!the_mesh.isTxAllowed()) return false;
  if (k.kind == 'c') { ChannelDetails ch; return channelOf(k, ch) >= 0; }
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  return c && c->type != ADV_TYPE_REPEATER && c->type != ADV_TYPE_SENSOR;
}

bool UITask::send(const ConvKey& to, uint32_t id, const char* text) {
  if (!the_mesh.isTxAllowed()) return false;
  if (to.kind == 'c') {
    if (_up.onSide()) return false;
    ChannelDetails ch;
    if (channelOf(to, ch) < 0) return false;
    uint32_t ts = the_mesh.getRTCClock()->getCurrentTimeUnique();
    if (!the_mesh.sendGroupMessage(ts, ch.channel, _prefs->node_name, text, strlen(text))) return false;
    for (auto& x : _passed) if (x.id == id) x.id = 0;                 // sent again
    Passed& p = _passed[_passed_next]; _passed_next = (_passed_next + 1) % PASSED_MAX;
    p = Passed(); p.id = id; p.ts = ts; p.to = to;
    return true;
  }
  Outgoing* o = nullptr;
  for (auto& x : _out) if (x.id == id) o = &x;                 // sent again
  if (!o) for (int k = 0; k < OUT_MAX && !o; k++) { Outgoing& x = _out[(_out_next + k) % OUT_MAX]; if (!x.waiting) { o = &x; _out_next = (_out_next + k + 1) % OUT_MAX; } }
  if (!o) return false;                                         // all of them are still on their way
  if (o->id != id) { o->ts = the_mesh.getRTCClock()->getCurrentTimeUnique(); memset(o->acks, 0, sizeof(o->acks)); o->sent = 0; }
  o->id = id; o->to = to; o->tries = 0;
  snprintf(o->text, sizeof(o->text), "%s", text);
  return attempt(*o);
}
bool UITask::attempt(Outgoing& o) {
  o.waiting = false;
  if (_up.onSide()) { o.start = millis(); o.deadline = o.start + 1000; return o.waiting = true; }   // the radio is with a repeater: it goes right after that
  ContactInfo* c = the_mesh.lookupContactByPubKey(o.to.id, 6);
  if (!c || !the_mesh.isTxAllowed()) return false;
  if (o.tries == TRIES - 1 && c->out_path_len != OUT_PATH_UNKNOWN) the_mesh.resetContactPath(*c);   // the known way does not work: flood
  uint32_t ack = 0, timeout = 0;
  if (the_mesh.sendMessage(*c, o.ts, o.sent, o.text, ack, timeout) == MSG_SEND_FAILED) return false;
  if (ack) the_mesh.expectAck(ack, c);
  o.acks[o.sent & 3] = ack;
  o.tries++; o.sent++;
  o.start = millis(); o.deadline = o.start + timeout + 2000;
  o.waiting = true;
  return true;
}
void UITask::checkOutgoing() {
  for (auto& o : _out) {
    if (!o.waiting || (int32_t)(millis() - o.deadline) < 0) continue;
    if (_up.onSide()) { o.deadline = millis() + 1000; continue; }
    if (o.tries >= TRIES || !attempt(o)) { o.waiting = false; _store.setState(o.to, o.id, ST_FAILED); _app.changed(); }
  }
}
void UITask::onACKRecv(uint32_t ack) {   // also one that comes after we gave up
  if (!ack) return;
  for (auto& o : _out) for (uint32_t a : o.acks) if (o.id && a == ack) {
    o.waiting = false;
    memset(o.acks, 0, sizeof(o.acks));
    _store.setState(o.to, o.id, ST_DELIVERED);
    _app.delivered(o.id);
    return;
  }
}
int UITask::sending(uint32_t id, int& tries) {
  for (auto& o : _out) if (o.id == id && o.waiting) {
    tries = o.tries;
    int32_t left = o.deadline - millis();
    return left <= 0 ? 0 : (int)((uint64_t)left * 1000 / (o.deadline - o.start));
  }
  return -1;
}

// ---------------------------------------------------------------- who is around

void UITask::toPerson(const ContactInfo& c, Person& p) const {
  p = Person{};
  p.key = contactKey(c.id.pub_key);
  snprintf(p.name, sizeof(p.name), "%.32s", c.name);
  p.type = c.type;
  p.hops = c.out_path_len == OUT_PATH_UNKNOWN ? 0xFF : c.out_path_len & 63;
  p.heard = c.lastmod > VALID_EPOCH ? c.lastmod : 0;
  p.has_pos = c.gps_lat || c.gps_lon;
  p.fav = c.isFav(); p.trusted = c.isTelemBaseAllowed();
  p.lat = c.gps_lat / 1e6f; p.lon = c.gps_lon / 1e6f;
}
int UITask::people(Person* out, int max) {
  int n = 0;
  ContactInfo c;
  for (int i = MAX_ANON_CONTACTS; i < the_mesh.getNumContacts() + MAX_ANON_CONTACTS && n < max; i++) {
    if (!the_mesh.getContactByIdx(i, c) || c.type == ADV_TYPE_NONE || the_mesh.isContactBlocked(c)) continue;
    toPerson(c, out[n++]);
  }
  std::sort(out, out + n, [](const Person& a, const Person& b) { return a.heard > b.heard; });
  return n;
}
void UITask::onDiscoveredContact(ContactInfo& c, bool is_new, uint8_t path_len, const uint8_t*) {
  _people_dirty = true;
  int at = 0;
  for (int i = 0; i < FOUND_MAX; i++) {
    if (_found_at[i] && _found[i].id.matches(c.id)) { at = i; if (!is_new) _found_at[i] = 0; break; }
    if (_found_at[i] < _found_at[at]) at = i;   // the oldest goes
  }
  if (!is_new || the_mesh.isContactBlocked(c)) return;
  _found[at] = c;
  _found[at].lastmod = the_mesh.getRTCClock()->getCurrentTime();
  _found_at[at] = millis() | 1;
  (void)path_len;
}
int UITask::found(Person* out, int max) {
  int n = 0;
  for (int i = 0; i < FOUND_MAX; i++) if (_found_at[i]) { if (n < max) toPerson(_found[i], out[n]); n++; }
  if (max) std::sort(out, out + (n < max ? n : max), [](const Person& a, const Person& b) { return a.heard > b.heard; });
  return n;
}
bool UITask::addFound(const ConvKey& k) {
  for (int i = 0; i < FOUND_MAX; i++) if (_found_at[i] && contactKey(_found[i].id.pub_key) == k) {
    if (!the_mesh.lookupContactByPubKey(k.id, 6) && !the_mesh.addContact(_found[i])) return false;   // the list is full
    the_mesh.resetContactPath(_found[i]);   // it also saves the contacts; the path was unknown anyway
    the_mesh.pushContactToApp(_found[i]);
    _found_at[i] = 0;
    return true;
  }
  return false;
}
struct OpenMesh : MyMesh { using MyMesh::onContactOverwrite; };   // drops the stored advert and tells the phone app
bool UITask::removeContact(const ConvKey& k) {
  ContactInfo* p = the_mesh.lookupContactByPubKey(k.id, 6);
  if (!p) return false;
  ContactInfo c = *p;   // the list moves up over it
  if (!the_mesh.removeContact(*p)) return false;
  (the_mesh.*(&OpenMesh::onContactOverwrite))(c.id.pub_key);
  the_mesh.resetContactPath(c);   // saves the contacts
  for (auto& o : _out) if (o.waiting && o.to == k) { o.waiting = false; _store.setState(k, o.id, ST_FAILED); }
  return true;
}
void UITask::forgetPath(const ConvKey& k) { ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6); if (c) the_mesh.resetContactPath(*c); }

bool UITask::findNearby() {
  _near_n = 0;
  if (_up.onSide() || !the_mesh.sendNodeDiscover(_near_tag)) return false;
  _near_until = millis() + 10000;
  return true;
}
void UITask::onControlDataRecv(const mesh::Packet* pkt) {
  if (pkt->payload_len < 14 || (pkt->payload[0] & 0xF0) != CTL_TYPE_NODE_DISCOVER_RESP || (int32_t)(millis() - _near_until) > 0) return;
  uint32_t tag;
  memcpy(&tag, &pkt->payload[2], 4);
  const uint8_t* key = &pkt->payload[6];
  if (tag != _near_tag || _near_n == NEAR_MAX || the_mesh.isPrefixBlocked(key, 8)) return;
  for (int i = 0; i < _near_n; i++) if (!memcmp(_near_key[i], key, 8)) return;
  Near n;
  n.snr_out4 = (int8_t)pkt->payload[1]; n.snr_in4 = pkt->_snr;
  ContactInfo* c = the_mesh.lookupContactByPubKey(key, 8);
  if (c) snprintf(n.name, sizeof(n.name), "%.32s", c->name);
  else snprintf(n.name, sizeof(n.name), "%02X%02X", key[0], key[1]);
  int at = _near_n++;
  for (; at > 0 && _near[at - 1].snr_in4 < n.snr_in4; at--) { _near[at] = _near[at - 1]; memcpy(_near_key[at], _near_key[at - 1], 8); }
  _near[at] = n; memcpy(_near_key[at], key, 8);
  _app.changed();
}
int UITask::nearby(Near* out, int max) { int n = _near_n < max ? _near_n : max; for (int i = 0; i < n; i++) out[i] = _near[i]; return n; }

// ---------------------------------------------------------------- the rest of Host

uint32_t UITask::now() { uint32_t t = rtc_clock.getCurrentTime(); return t >= VALID_EPOCH ? t : 0; }
void UITask::setClock(uint32_t utc) { rtc_clock.setCurrentTime(utc); the_mesh.allowClockResync(); }
int32_t UITask::tzOffset(uint32_t utc) { int h = _app.set.tz; return (h + (h <= 2 && ui::euSummerTime(utc) ? 1 : 0)) * 3600; }
int UITask::gaugePercent() { return ((P4Board*)_board)->batteryPercent(); }
int UITask::battery() {
  static const uint16_t V[] = {3300, 3482, 3623, 3663, 3687, 3710, 3745, 3800, 3864, 4040, 4180};   // 0 %, 10 % ... 100 %
  int mv = _board->getBattMilliVolts();
  if (!mv) return -1;
  if (mv <= V[0]) return 0;
  for (int i = 1; i <= 10; i++) if (mv < V[i]) return i * 10 - 10 + (mv - V[i - 1]) * 10 / (V[i] - V[i - 1]);
  return 100;
}
int UITask::gps() {
  LocationProvider* l = _sensors->getLocationProvider();
  if (!_prefs->gps_enabled || !l) return 0;
  return l->isValid() || l->getLastFixAge() < 1800 ? 2 : 1;
}
void UITask::setGps(bool on) {
  _sensors->setSettingValue("gps", on ? "1" : "0");
  _prefs->gps_enabled = on;
  the_mesh.savePrefs();
}
bool UITask::position(float& lat, float& lon) {
  if (_sensors->node_lat == 0 && _sensors->node_lon == 0) return false;   // the last fix, or the place set from the phone
  lat = _sensors->node_lat; lon = _sensors->node_lon;
  return true;
}
bool UITask::setRxSaving(int level) {   // the same receive saving as in our repeaters, after the Dutch firmware
  if (!radio_driver.setRxPowerSave(level)) return false;
  _prefs->rx_powersave = level;
  the_mesh.savePrefs();
  return true;
}
void UITask::setNodeName(const char* s) { StrHelper::strncpy(_prefs->node_name, s, sizeof(_prefs->node_name)); the_mesh.savePrefs(); }
Radio UITask::radio() { Radio r; r.freq = _prefs->freq; r.bw = _prefs->bw; r.sf = _prefs->sf; r.cr = _prefs->cr; r.power = _prefs->tx_power_dbm; return r; }
int UITask::maxPower() { return MAX_LORA_TX_POWER; }
const char* UITask::setRadio(const Radio& r) {
  if (the_mesh.radioOnSideChannel()) return "Радиото е заето";
  Radio was = radio(), only_power = was;
  only_power.power = r.power;
  if (!(only_power == r) && !the_mesh.setRadioParams(r.freq, r.bw, r.sf, r.cr)) return "Радиото не може така";
  if (was.power != r.power) the_mesh.setTxPower(r.power);
  return nullptr;
}
bool UITask::txOn() { return the_mesh.isTxAllowed(); }
void UITask::setTx(bool on) { the_mesh.setTxAllowed(on); }
bool UITask::advert(bool all) { return !_up.onSide() && the_mesh.advert(all); }
bool UITask::sharePlace() { return _prefs->advert_loc_policy != ADVERT_LOC_NONE; }
void UITask::setSharePlace(bool on) { _prefs->advert_loc_policy = on ? ADVERT_LOC_SHARE : ADVERT_LOC_NONE; the_mesh.savePrefs(); }
void UITask::setAutoAdd(bool on) {
  if (on) _prefs->manual_add_contacts &= ~1;
  else { _prefs->manual_add_contacts |= 1; _prefs->autoadd_config &= 1; }   // bit 0: overwrite the oldest; the rest let some types in by themselves
  the_mesh.savePrefs();
}

// "#name" is open to everyone who knows the name: its key comes from it (docs/companion_protocol.md). Any other needs a key.
const char* UITask::addChannel(const char* name, const char* key, ConvKey& out) {
  ChannelDetails ch, x;
  memset(&ch, 0, sizeof(ch));
  StrHelper::strncpy(ch.name, name, sizeof(ch.name));
  if (ch.name[0] == '#') {
    for (char* p = ch.name + 1; *p; p++) { if (*p >= 'A' && *p <= 'Z') *p += 32; if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-')) return "След # само a-z, 0-9 и -"; }
    if (!ch.name[1]) return "След # само a-z, 0-9 и -";
    uint8_t h[32];
    mesh::Utils::sha256(h, sizeof(h), (const uint8_t*)ch.name, strlen(ch.name));
    memcpy(ch.channel.secret, h, 16);
  } else if (!*key) esp_fill_random(ch.channel.secret, 16);
  else {
    int n = 0;
    for (const char* p = key; *p; p++) {
      if (*p == ' ') continue;
      int v = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
      if (v < 0 || n >= 32) return "Ключът е 32 знака 0-9 и A-F";
      ch.channel.secret[n / 2] |= n & 1 ? v : v << 4; n++;
    }
    if (n != 32) return "Ключът е 32 знака 0-9 и A-F";
  }
  int slot = -1;
  out = channelKey(ch.channel);
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    if (!the_mesh.getChannel(i, x) || !x.name[0]) { if (slot < 0) slot = i; continue; }
    if (channelKey(x.channel) == out) return "Този канал вече го имаш";
  }
  if (slot < 0) return "Няма място за още канали";
  return the_mesh.setChannelAndSave(slot, ch) ? nullptr : "Не стана";
}
bool UITask::channelKeyText(const ConvKey& k, char out[65]) {
  ChannelDetails ch;
  if (channelOf(k, ch) < 0) return false;
  int n = 16;
  for (int i = 16; i < 32; i++) if (ch.channel.secret[i]) n = 32;
  for (int i = 0; i < n; i++) sprintf(out + 2 * i, "%02X", ch.channel.secret[i]);
  return true;
}
bool UITask::removeChannel(const ConvKey& k) {
  ChannelDetails ch;
  int i = channelOf(k, ch);
  if (i < 0) return false;
  memset(&ch, 0, sizeof(ch));
  return the_mesh.setChannelAndSave(i, ch);
}

void UITask::applySettings(const Settings& s) {
  _audio.volume(s.volume);
  ((P4Board*)_board)->batteryAdjust(s.bat_adj);
  if ((s.rotation & 1) != (_disp->canvas.h() > _disp->canvas.w()) || s.rotation != _rotation) { _rotation = s.rotation; _disp->rotate(s.rotation); _app.finishAnim(); }
  _light_to = powf(s.brightness / 100.f, 2.2f) * 251 + 4;   // the eye does not see brightness in a straight line
  if (!_screen_on) _light_to = 0;
}
void UITask::screen(bool on) {
  _screen_on = on;
  if (on) { bluetooth_interface.hurry(); speed(FAST_MHZ); _off_pending = false; _disp->turnOn(); applySettings(_app.set); _card.lookAgain(); }
  else { _light_to = 0; _off_pending = true; _dark_at = millis(); }
}

// the light goes up and down in about 200 ms, then the panel sleeps
void UITask::fade(uint32_t ms) {
  if (ms - _dim_at < 12) return;
  float dt = ms - _dim_at > 100 ? 12 : ms - _dim_at;
  _dim_at = ms;
  if (_light != _light_to && (_light > 0 || _disp->fresh())) {        // dark until the panel has its first picture after a sleep
    int al = _app.animLevel();
    float step = (al ? dt / 200.f : 1.f) * (fabsf(_light_to - _light) > 60 ? 255 : 120);
    if (fabsf(_light_to - _light) <= step) _light = _light_to; else _light += _light_to > _light ? step : -step;
    if (!_disp->backlight((uint8_t)(_light + .5f)) && _light == _light_to) _light += _light_to > 0 ? -1 : 1;      // not taken: the last step once more
  }
  if (_off_pending && _light <= 0) { _off_pending = false; _disp->turnOff(); }
}

// ---------------------------------------------------------------- voice

// A message to a channel is the same bytes in every copy, so a repeater's copy is known by its beginning. When it goes
// out, the time in it tells which of ours it is: the phone sends to channels too.
void UITask::passedOn(const mesh::Packet* pkt, bool tx) {
  if (pkt->getPayloadType() != PAYLOAD_TYPE_GRP_TXT || !pkt->isRouteFlood() || pkt->payload_len < sizeof(Passed::head)) return;
  if (tx) {
    if (pkt->getPathHashCount()) return;
    for (auto& p : _passed) {
      ChannelDetails ch; uint8_t plain[MAX_PACKET_PAYLOAD]; uint32_t ts;
      if (!p.id || p.sent || channelOf(p.to, ch) < 0) continue;
      if (mesh::Utils::MACThenDecrypt(ch.channel.secret, plain, pkt->payload + 1, pkt->payload_len - 1) < 5) continue;
      memcpy(&ts, plain, 4);
      if (ts == p.ts) { memcpy(p.head, pkt->payload, sizeof(p.head)); p.sent = true; return; }
    }
    return;
  }
  for (auto& p : _passed) {
    if (!p.sent || memcmp(p.head, pkt->payload, sizeof(p.head))) continue;
    int size = pkt->getPathHashSize(), was = p.n;
    for (int i = 0; i < pkt->getPathHashCount() && (i + 1) * size <= MAX_PATH_SIZE; i++) {
      uint32_t h = size; for (int k = 0; k < size && k < 3; k++) h = h << 8 | pkt->path[i * size + k];
      if (p.n < 12 && std::find(p.by, p.by + p.n, h) == p.by + p.n) p.by[p.n++] = h;
    }
    if (p.n != was) _app.changed();
    return;
  }
}
int UITask::heardBy(uint32_t id) { for (auto& p : _passed) if (id && p.id == id) return p.n; return 0; }
uint32_t UITask::airtime(int len) { return radio_driver.getEstAirtimeFor(len); }
bool UITask::publicKey(const ConvKey& k, char out[65]) {
  const uint8_t* p = the_mesh.self_id.pub_key;
  if (k.kind) { ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6); if (!c) return false; p = c->id.pub_key; }
  mesh::Utils::toHex(out, p, PUB_KEY_SIZE); out[64] = 0;
  return true;
}
void UITask::setRxRefresh(bool on) { _prefs->agc_reset_interval = on ? 75 : 0; the_mesh.savePrefs(); }      // in units of four seconds

void UITask::onPacketLogged(const mesh::Packet* pkt, bool tx, int8_t rssi, int8_t snr4) {
  if (!_ready) return;
  Packet p{};
  p.at = millis(); p.tx = tx; p.type = pkt->getPayloadType(); p.hops = pkt->isRouteFlood() ? pkt->path_len & 63 : 0xFF; p.len = pkt->getRawLength(); p.rssi = rssi; p.snr4 = snr4;
  if (tx) _sent_air.add(p.at, radio_driver.getEstAirtimeFor(p.len));
  _app.packet(p);
  passedOn(pkt, tx);
  if (tx && (pkt == _announce || (_announce_group && pkt->getPayloadType() == PAYLOAD_TYPE_GRP_DATA && pkt->isRouteDirect()))) _announced = true;
}

// The announcement: encrypted like a message to that person or channel, zero hops, so no repeater passes it on.
bool UITask::announce(const ConvKey& to, const VoiceCall& c, uint8_t secret[PUB_KEY_SIZE]) {
  uint8_t d[4 + 48];
  _announced = false; _announce = nullptr; _announce_group = false;
  if (to.kind == 'c') {
    ChannelDetails ch;
    if (channelOf(to, ch) < 0) return false;
    memcpy(secret, ch.channel.secret, PUB_KEY_SIZE);
    int n = voiceCallWrite(d, c);
    uint8_t no_path = 0;
    return _announce_group = the_mesh.sendGroupData(ch.channel, &no_path, 0, VOICE_DATA_TYPE, d, n);
  }
  ContactInfo* p = the_mesh.lookupContactByPubKey(to.id, 6);
  if (!p) return false;
  memcpy(secret, p->getSharedSecret(the_mesh.self_id), PUB_KEY_SIZE);
  uint32_t ts = the_mesh.getRTCClock()->getCurrentTimeUnique();
  memcpy(d, &ts, 4);
  int n = voiceCallWrite(d + 4, c);
  mesh::Packet* pkt = the_mesh.createDatagram(PAYLOAD_TYPE_REQ, p->id, secret, d, 4 + n);
  if (!pkt) return false;
  _announce = pkt;
  the_mesh.sendZeroHop(pkt);
  return true;
}
void UITask::incoming(const VoiceCall& c, const ConvKey& from, const uint8_t* secret) {
  uint32_t t = now();
  if (t && c.ts > VALID_EPOCH && (c.ts > t ? c.ts - t : t - c.ts) > VOICE_FRESH_S) return;   // an old one, played back
  if (!_seen.add(c.nonce) || _call_in || _job >= 0 || _restart_at || _app.talking() || the_mesh.radioOnSideChannel() || !_audio.present()) return;
  if (!_app.voiceOn()) { if (from.kind == 'd') _app.missed(millis(), from, c.name); return; }   // the radio stays with the mesh
  _call = c; _call_from = from; memcpy(_call_secret, secret, PUB_KEY_SIZE);
  _call_in = true;   // loop() takes it from here
}
uint8_t UITask::onUnhandledRequest(const ContactInfo& from, uint32_t, const uint8_t* data, uint8_t len, uint8_t*) {
  VoiceCall c;
  if (!_ready || _app.set.talk_in == 2 || from.type != ADV_TYPE_CHAT || !voiceCallRead(data, len, c)) return 0;
  snprintf(c.name, sizeof(c.name), "%.32s", from.name);   // the name we know, not the one they claim
  incoming(c, contactKey(from.id.pub_key), from.getSharedSecret(the_mesh.self_id));
  return 0;
}
void UITask::onChannelDataRecv(mesh::Packet* pkt, const mesh::GroupChannel& ch, uint16_t type, const uint8_t* data, size_t len) {
  if (_ready && whereRecv(ch, type, data, len)) return;
  VoiceCall c;
  if (!_ready || _app.set.talk_in != 0 || type != VOICE_DATA_TYPE || !pkt->isRouteDirect() || !voiceCallRead(data, len, c)) return;
  incoming(c, channelKey(ch), ch.secret);
}

const char* UITask::talkStart(const ConvKey& to) {
  if (!the_mesh.isTxAllowed()) return "Предаването е изключено";
  if (!canTalk(to)) return "Тук не може с глас";
  if (!_audio.present()) return "Няма микрофон";
  if (_up.onSide()) return "Първо да свърши обновяването";
  if (_call_in || _talk_to.kind || the_mesh.radioOnSideChannel()) return "Радиото е заето";
  int b = battery();
  if (b >= 0 && b < 5) return "Батерията е слаба за глас";
  if (_budget.left(millis()) < 3000) return "Лимитът за този час свърши";
  _talk_to = to; _talk_held = true;
  return nullptr;
}
bool UITask::canTalk(const ConvKey& k) {
  if (k.kind == 'c') { ChannelDetails ch; return channelOf(k, ch) >= 0; }
  ContactInfo* c = the_mesh.lookupContactByPubKey(k.id, 6);
  return c && c->type == ADV_TYPE_CHAT;
}
void UITask::talkStop() { _talk_held = false; _listen_stop = true; _audio.stopMic(); }
int UITask::talkLeft() { return _budget.left(millis()) * 10 / 4500; }   // a second of speech is about 0.45 s on air

struct CallRadio : VoiceRadio {
  bool send(const uint8_t* p, int len) override { return radio_driver.startSendRaw(p, len); }
  bool sent() override { if (!radio_driver.isSendComplete()) return false; radio_driver.onSendFinished(); return true; }
  void abort() override { radio_driver.onSendFinished(); }
  int recv(uint8_t* p, int max) override { return radio_driver.recvRaw(p, max); }
  uint32_t airtime(int len) override { return radio_driver.getEstAirtimeFor(len); }
};
void UITask::keepAir() { VoiceBudget::Kept air; _budget.keep(millis(), now(), air); the_mesh.saveUIFile(AIR_FILE, (const uint8_t*)&air, sizeof(air)); }
// The mesh may be in the middle of sending something: let it finish.
bool UITask::radioFree(uint32_t wait_ms) {
  uint32_t t = millis();
  while (!radio_driver.isInRecvMode()) { if (millis() - t > wait_ms) return false; the_mesh.loop(); delay(1); }
  return true;
}
void UITask::voiceRadio(int mode) {
  const VoiceMode& m = voiceMode(mode);
  radio_driver.suspendRxDuty(true);
  radio_driver.setParams(m.freq, m.bw, m.sf, m.cr);
}
void UITask::meshRadio() {
  radio_driver.setParams(_prefs->freq, _prefs->bw, _prefs->sf, _prefs->cr);
  radio_driver.suspendRxDuty(false);
}

void UITask::talk() {
  speed(FAST_MHZ);
  ConvKey to = _talk_to;
  uint32_t t0 = millis();
  VoiceCall c;
  c.mode = _app.set.talk_mode; c.ts = now();
  esp_fill_random(c.nonce, sizeof(c.nonce));
  snprintf(c.name, sizeof(c.name), "%s", _prefs->node_name);
  _app.talkBegin(t0, to, TK_CALL);
  const uint32_t most = voiceMaxMs(c.mode, _budget.left(t0));
  _app.talkLimit(most);
  const char* note = nullptr;
  int pct = 0;
  App::Tone tone = App::TONE_BAD;
  uint32_t secs = 0;
  if (!_audio.startMic(c.mode, most)) note = "Няма микрофон";   // it records from the first moment, also while the call goes out
  auto wait = [&](uint32_t ms) { if (ms - _level_at >= 50) { _level_at = ms; _app.talkLevel(_audio.level()); } face(ms); delay(1); };
  while (!note && millis() - t0 < 250) { wait(millis()); if (!_talk_held) { note = "Твърде кратко, задръж по-дълго"; tone = App::TONE_PLAIN; } }
  uint8_t secret[PUB_KEY_SIZE];
  if (!note && !announce(to, c, secret)) note = "Не може да се изпрати";
  for (uint32_t t = millis(); !note && !_announced; ) { the_mesh.loop(); wait(millis()); if (millis() - t > 4000) note = "Ефирът е зает, опитай пак"; }
  _announce = nullptr; _announce_group = false;
  if (!note && !radioFree(2000)) note = "Ефирът е зает, опитай пак";
  if (!note) {
    _seen.add(c.nonce);
    VoiceSeal seal; seal.begin(secret, sizeof(secret), c);
    VoiceSession s; CallRadio r;
    voiceRadio(c.mode);
    s.talk(millis(), c.mode, seal, to.kind == 'd');
    TalkPhase p = TK_CALL;
    while (s.step(millis(), r, _audio)) {
      wait(millis());
      TalkPhase q = _audio.recording() ? TK_TALK : TK_SENDING;
      if (q != p) { p = q; _app.talkPhase(millis(), p); }
    }
    meshRadio();
    _budget.add(millis(), s.airtime()); _sent_air.add(millis(), s.airtime());
    keepAir();
    secs = (s.frames() * voiceMode(c.mode).frame_ms + 999) / 1000;
    pct = s.heard() > 0 ? s.heard() : 0;
    note = s.end() != VoiceSession::V_DONE ? "Радиото не изпрати" : to.kind == 'c' ? "Изпратено до канала" : pct >= 98 ? "Чу всичко" : pct ? "Чу %d%% от думите" : "Не отговори: далеч е или говорът му е изключен";
    if (s.end() == VoiceSession::V_DONE) tone = to.kind == 'c' ? App::TONE_PLAIN : pct >= App::GOOD_HEARD ? App::TONE_GOOD : pct ? App::TONE_PLAIN : App::TONE_BAD;
    Serial.printf("voice: sent %u s, heard %d %%, %u ms on air, slowest frame %u us\n", (unsigned)secs, s.heard(), (unsigned)s.airtime(), (unsigned)_audio.slowestFrameUs());
  }
  _audio.stop();
  _talk_to.kind = 0; _talk_held = false;
  _app.talkEnd(millis(), note, pct, secs, true, "", tone);
}

void UITask::listen() {
  bool go = !_talk_to.kind && radioFree(1500);   // unless we are about to talk ourselves
  _call_in = false;                              // only now: until here a second call would overwrite this one
  if (!go) return;
  speed(FAST_MHZ);
  _echo = 0;                                     // a check of the microphone gives way
  voiceRadio(_call.mode);
  VoiceSeal seal; seal.begin(_call_secret, sizeof(_call_secret), _call);
  VoiceSession s; CallRadio r;
  s.listen(millis(), _call.mode, seal, _call_from.kind == 'd' && the_mesh.isTxAllowed());   // the report at the end is a transmission too
  _listen_stop = false;
  bool sound = _audio.startSpeaker(_call.mode);    // without it the call still shows on the screen
  _app.talkBegin(millis(), _call_from, TK_LISTEN);
  _app.setSpeaker(_call.name);
  bool stopped = false;
  while (sound && s.step(millis(), r, _audio)) {
    uint32_t ms = millis();
    if (ms - _level_at >= 50) { _level_at = ms; _app.talkLevel(_audio.level()); }
    face(ms);
    if (_listen_stop) { stopped = true; break; }
    delay(1);
  }
  meshRadio();
  _budget.add(millis(), s.airtime()); _sent_air.add(millis(), s.airtime());
  int q = s.quality();
  Serial.printf("voice: received %u frames, %d %%, end %d, slowest frame %u us\n", (unsigned)s.frames(), q, s.end(), (unsigned)_audio.slowestFrameUs());
  if (s.frames()) _audio.keep();                 // to be heard once more
  _audio.stop();
  const char* note = !sound ? "Няма високоговорител" : stopped ? "Спряно" : s.end() == VoiceSession::V_SILENT ? "Обади се, но не се чу" : s.end() == VoiceSession::V_LOST ? "Връзката прекъсна" : q >= 98 ? "Край, чу се всичко" : "Край, чу се %d%%";
  _app.talkEnd(millis(), note, q, (s.frames() * voiceMode(_call.mode).frame_ms + 999) / 1000, false, _call.name, stopped ? App::TONE_PLAIN : !sound || s.end() == VoiceSession::V_SILENT || s.end() == VoiceSession::V_LOST ? App::TONE_BAD : q >= App::GOOD_HEARD ? App::TONE_GOOD : App::TONE_PLAIN);
}

// ---------------------------------------------------------------- buttons and touch

// BOOT is the only button: brief = screen off, held = lock and unlock (as Wake on the L2 Pro). Talk is on the screen only
void UITask::pollButtons(uint32_t ms) {
  static uint32_t last = 0;
  if (ms - last < 10) return;
  last = ms;
  bool d = ((P4Board*)_board)->wakePressed();
  if (d != _wake_down) { noteInput(); the_mesh.noteUserActivity(); if (d) _app.wakeDown(ms); else _app.wakeUp(ms); }
  _wake_down = d;
}
// The gyroscope's chip turns the picture when the device is held another way for 0.6 s, unless that is locked
void UITask::motionLoop(uint32_t ms) {
  _haptic.loop(ms);
  if (!_tilt.present() || _app.set.rot_lock || !_screen_on || _touching || _app.talking() || ms - _tilt_at < 150) return;
  _tilt_at = ms;
  int r = _tilt.read();
  if (r < 0 || r == _app.set.rotation) { _tilt_want = -1; return; }
  if (r != _tilt_want) { _tilt_want = r; _tilt_since = ms; return; }
  if (ms - _tilt_since < 600) return;
  _tilt_want = -1;
  _app.set.rotation = r; (r & 1 ? _app.set.tall_rot : _app.set.wide_rot) = r;   // kept in memory; written with the next change of settings
  applySettings(_app.set);
  _app.redraw();
}
void UITask::pollTouch(uint32_t ms) {
  if (!_disp->isOn() || !_screen_on || ms - _touch_at < (_touching ? 12 : 24)) return;
  _touch_at = ms;
  int x, y;
  bool d = _disp->touch(x, y);
  if (d && !_touching && _app.set.haptic == 2) _haptic.buzz(Haptic::TAP, ms);
  if (d) { _fast_at = ms; _tx = x; _ty = y; _touching = true; _app.touch(ms, true, x, y); noteInput(); the_mesh.noteUserActivity(); }
  else if (_touching) { _touching = false; _app.touch(ms, false, _tx, _ty); }
}

void UITask::onDeepSleep(bool sleeping) { _deep = sleeping; if (_ready && sleeping && _app.screenOn()) _app.screenOff(millis()); }

// buttons, touch and the picture: also while a call has the radio
void UITask::face(uint32_t ms) {
  if (_screen_on && _face_on && _app.screen() < SCREENS) { uint32_t& s = _still[_face_scr]; s = std::max(s, ms - _face_at); }   // how long nothing moved
  _face_at = ms; _face_on = _screen_on; _face_scr = _app.screen();
  esp_task_wdt_reset();
  motionLoop(ms);
  pollButtons(ms);
  pollTouch(ms);
  if (_app.tick(ms) && _disp->isOn()) {
    static uint32_t chan_at = 0;
    if (ms - chan_at > 5000) { chan_at = ms; syncChannels(); }   // one added from the phone
    speed(FAST_MHZ); _fast_at = ms;
    uint32_t t = micros();
    _app.draw(_disp->canvas);
    uint32_t u = micros(); _slow_draw = std::max(_slow_draw, u - t);
    _disp->push();
    _slow_push = std::max<uint32_t>(_slow_push, micros() - u);
  }
  fade(ms);
}
void UITask::loop() {
  if (!_ready) return;
  uint32_t ms = millis();
  if (_people_dirty && !_touching && !_app.sliding()) { _people_dirty = false; _app.peopleChanged(); }
  face(ms);
  checkOutgoing();
  loopTools(ms);
  loopDevice(ms);
  loopUpdate(ms);
  if (_bat.due(now()) && _board->getBattMilliVolts()) { _bat.add(now(), _board->getBattMilliVolts(), battery()); if (_app.screen() == S_BATTERY) _app.changed(); }
  if (_call_in) listen();
  if (_talk_to.kind) talk();
  if (_settings_dirty && (int32_t)(ms - _settings_at) > 1500 && !_app.sliding() && !_touching) {   // one write for a row of changes
    saveSettingsNow(ms);
  }
  loopSpare(ms);
  if (!the_mesh.inDeepSleep()) rest(ms);
}
