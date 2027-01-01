// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Joins the portable interface (core/) with MeshCore and the hardware of the L2 Pro.
#include <helpers/ui/AbstractUITask.h>
#include "../core/App.h"
#include "../core/Learn.h"
#include "../core/Voice.h"
#include "Card.h"
#include "Net.h"
#include "VoiceAudio.h"
#include "Motion.h"
#include <atomic>

class P4Display;

// one direct message on its way: sent up to TRIES times, the last time by flood
struct Outgoing {
  uint32_t id = 0;              // in the message log, 0 = free
  l2::ConvKey to;
  uint32_t ts = 0;              // the same for every try, so the recipient sees one message
  uint32_t acks[4] = {0};
  uint8_t tries = 0, sent = 0;   // in this round, and of all: the number in the packet. The same one twice would be dropped as already heard
  bool waiting = false;
  uint32_t start = 0, deadline = 0;
  char text[l2::MAX_TEXT + 1];
};

static constexpr uint32_t FAST_MHZ = F_CPU / 1000000;   // 360, or 400 from chip revision 3
class UITask : public AbstractUITask, private l2::Host {
  static constexpr int OUT_MAX = 8, TRIES = 3, NEAR_MAX = 8;
  P4Display* _disp;
  SensorManager* _sensors = nullptr;
  NodePrefs* _prefs = nullptr;
  l2::MsgStore _store;
  l2::BatLog _bat;
  static constexpr int FOUND_MAX = 16;
  ContactInfo _found[FOUND_MAX]; uint32_t _found_at[FOUND_MAX] = {0};   // heard, but not contacts; 0 = free
  l2::App _app;
  bool _ready = false, _log_ok = false;
  uint32_t _pin = 0;
  Outgoing _out[OUT_MAX];
  int _out_next = 0;
  l2::Near _near[NEAR_MAX];
  uint8_t _near_key[NEAR_MAX][8];
  int _near_n = 0;
  uint32_t _near_tag = 0, _near_until = 0;
  uint32_t _touch_at = 0, _frame_at = 0, _led_at = 0, _dim_at = 0;
  bool _touching = false, _user_down = false, _user_raw = false, _wake_down = false, _screen_on = true, _off_pending = false;
  uint32_t _user_at = 0, _user_change = 0;
  int _tx = 0, _ty = 0;
  float _light = 0, _light_to = 0;
  uint32_t _slow_draw = 0, _slow_push = 0;                        // us, the longest since the start
  static constexpr int SCREENS = 80; uint32_t _still[SCREENS] = {0}, _face_at = 0; bool _face_on = false; uint8_t _face_scr = 0;   // ms, for each screen the longest time it stood still
  bool _settings_dirty = false; uint32_t _settings_at = 0;

  // voice: a call runs inside loop(), the mesh waits meanwhile (half a minute at most)
  VoiceAudio _audio;
  l2::Screen _card_scr = l2::S_HOME;    // the last screen seen: one that needs the card looks for it
  l2::Haptic _haptic; l2::Tilt _tilt; int _tilt_want = -1; uint32_t _tilt_since = 0, _tilt_at = 0;
  void motionLoop(uint32_t ms);
  l2::VoiceBudget _budget;
  l2::VoiceSeen _seen;
  l2::ConvKey _talk_to{};                                          // kind 0 = nobody wants to talk
  bool _talk_held = false, _listen_stop = false, _user_held = false;
  bool _call_in = false;                                          // somebody called
  l2::VoiceCall _call; l2::ConvKey _call_from{}; uint8_t _call_secret[PUB_KEY_SIZE];
  const mesh::Packet* _announce = nullptr; bool _announce_group = false, _announced = false;
  uint32_t _level_at = 0;

  // UITools.cpp
  l2::Learned _learned; uint32_t _words_at = 0;
  struct Password { uint8_t key[6]; char pw[16]; };                // of the repeaters, in the device's own flash
  static constexpr int PW_MAX = 32;
  Password _pw[PW_MAX];
  l2::ConvKey _rep{}; l2::RepWait _rep_wait = l2::RW_NONE; uint32_t _rep_until = 0, _rep_tag = 0; char _rep_try[16];
  uint32_t _tel_tag = 0, _tel_until = 0; l2::ConvKey _tel_to{};
  l2::Probe _probe; int _probe_state = 0; uint32_t _probe_tag = 0, _probe_until = 0;
  l2::VoiceBudget _sent_air;                                      // everything we send, for the "air" screen
  bool _listening = false; float _air_top = 0; uint32_t _air_at = 0, _air_seen = 0;
  Card _card;
  // UIDevice.cpp
  struct Work;                                                     // of the job that runs: an update, a copy, its return
  Work* _work = nullptr; int _job = -1, _job_now = 0; const char* _job_note = ""; bool _restored = false;
  l2::Crash _crashes[6]; const char* _say = nullptr; uint32_t _crumb_at = 0, _restart_at = 0; bool _trial = false;
  int _echo = 0; uint32_t _mhz = FAST_MHZ, _fast_at = 0, _dark_at = 0, _usb_frame = 0, _usb_at = 0;
  struct Place { double lat, lon; uint32_t at; } _place{};       // the last one of the GPS, kept over a restart: it finds itself sooner
  uint32_t _place_at = 0; l2::GpsWatch _watch; const char* _gps_say = nullptr;
  l2::BtSaver _bt; l2::GpsPace _pace;                           // when Bluetooth sleeps, when we listen to the GPS
  bool _deep = false;                                             // MeshCore's deep sleep
  bool _bt_down = false, _bt_hand = false, _bt_nap = false;      // its stack and controller are off; turned on with a finger; how it was started
  std::atomic<int> _bt_wake{0};                                  // a task starts it: 1 it runs, 2 done, 3 there is no memory
  uint32_t _bt_again = 0; bool _bt_trial_bad = false; int _gps_how = 0; l2::Fix _fix_kept; uint32_t _fix_kept_at = 0;
  // UIUpdate.cpp: new firmware for repeaters
  struct Link : l2::UpLink {
    UITask& u; Link(UITask& t) : u(t) {}
    uint32_t ask(const uint8_t* req, int len) override;
    bool side(const l2::UpChannel* c) override;
    uint32_t airWait(uint32_t air_ms) override;
    void airUsed(uint32_t air_ms) override;
  } _link{*this};
  struct Phone : l2::UpPhone {
    UITask& u; Phone(UITask& t) : u(t) {}
    uint8_t* take(size_t n) override;
    void give(uint8_t* p) override;
    void sha256(const uint8_t* d, size_t n, uint8_t out[32]) override;
    bool keep(const uint8_t* file, size_t n) override;
  } _phone{*this};
  l2::RepUpdate _up; l2::ConvKey _up_key{}; uint8_t* _patch = nullptr; uint8_t _up_ph = 0; uint32_t _air_kept = 0; bool _air_new = false;
  l2::ConvKey _look_of{}; uint32_t _look_tag = 0, _look_until = 0; int _look_try = 0;
  Net _net; enum Bring : uint8_t { B_NONE, B_WIFI, B_PHONE } _bring = B_NONE; l2::UpPackage _brought{}; int _bring_st = 0; const char* _bring_note = "";
  void loopUpdate(uint32_t ms);
  const char* look();
  void keepAir();
  bool keepPackage(const uint8_t* file, size_t n);
  bool updating() const { return _up.runs() || _look_tag || _net.busy() || _phone.loading() || (_bring == B_PHONE && _bring_st >= 0 && _bring_st <= 1000); }

  void beginDevice();
  void loopDevice(uint32_t ms);
  void speed(uint32_t mhz);
  void rest(uint32_t ms);
  void nap();
  bool usbHost(uint32_t ms);
  bool gpsQuiet(uint32_t ms);
  void loopGps(uint32_t ms);
  void keepPlace();
  l2::Orbits* _orbits = nullptr; int _sat_st = 0; const char* _sat_note = ""; uint32_t _sat_at = 0, _net_at = 0;   // kept over a restart; when we looked last, when Wi-Fi was last in use
  void loopOrbits(uint32_t ms, bool search);
  int gpsHint(uint8_t* out);
  bool loadSettings(l2::Settings& s);
  void loopBluetooth(uint32_t ms);
  void sleepBluetooth();
  void wakeBluetooth();
  void restartSoon();
  void saveAll();
  void saveWords();
  void jobEnd(int result, const char* note);
  void loopJob(uint32_t ms);
  void updateStep(Work& w);
  void copyStep(Work& w);
  void restoreStep(Work& w);
  void restoreAll(Work& w); void eraseAll(bool chats);
  int checkPart(Work& w);

  // UIMore.cpp
  struct Room { l2::ConvKey key{}; bool in = false; uint8_t fails = 0; uint32_t next = 0; };      // next: when it is asked again
  static constexpr int ROOMS = PW_MAX;                                 // one for each password: none pushes another out
  Room _rooms[ROOMS]; l2::ConvKey _room_wait{}; uint32_t _room_until = 0, _room_look = 0; char _room_try[16];
  uint32_t _push_tag = 0;                                         // what repeaters tell by themselves carries it
  Room* roomOf(const l2::ConvKey& k, bool make);
  bool roomAnswer(const l2::ConvKey& k, const uint8_t* d, uint8_t len);
  void loopRooms(uint32_t ms);
  bool pushed(const l2::ConvKey& k, uint32_t tag, const uint8_t* d, uint8_t len);
  bool whereRecv(const mesh::GroupChannel& ch, uint16_t type, const uint8_t* d, size_t n);
  static uint32_t answerBy(uint32_t est);
  void keepPassword(const l2::ConvKey& k, const char* pw);

  void beginTools();
  void loopTools(uint32_t ms);
  Password* password(const l2::ConvKey& k);
  void savePasswords();
  bool repeaterReply(const ContactInfo& from, const char* text);

  bool announce(const l2::ConvKey& to, const l2::VoiceCall& c, uint8_t secret[PUB_KEY_SIZE]);
  bool radioFree(uint32_t wait_ms);
  void voiceRadio(int mode);
  void meshRadio();
  void talk();
  bool canTalk(const l2::ConvKey& k);
  void listen();
  void face(uint32_t ms);
  void incoming(const l2::VoiceCall& c, const l2::ConvKey& from, const uint8_t* secret);

  bool attempt(Outgoing& o);
  void checkOutgoing();
  void pollButtons(uint32_t ms);
  void pollTouch(uint32_t ms);
  void fade(uint32_t ms);
  bool isMention(const char* text) const;
  void store(const l2::ConvKey& k, const char* name, l2::Msg& m);
  void syncChannels();
  int channelOf(const l2::ConvKey& k, ChannelDetails& ch) const;
  void toPerson(const ContactInfo& c, l2::Person& p) const;
  static l2::ConvKey contactKey(const uint8_t* pub);
  static l2::ConvKey channelKey(const mesh::GroupChannel& ch);

  // l2::Host
  uint32_t now() override;
  int32_t tzOffset(uint32_t utc) override;
  int battery() override;
  bool phoneConnected() override { return hasConnection(); }
  bool bluetoothOn() override { return isBluetoothEnabled(); }
  void setBluetooth(bool on) override;
  int gps() override;
  void setGps(bool on) override;
  bool position(float& lat, float& lon) override;
  int people(l2::Person* out, int max) override;
  bool send(const l2::ConvKey& to, uint32_t id, const char* text) override;
  int sending(uint32_t id, int& attempt) override;
  size_t maxText(const l2::ConvKey& to) override;
  bool canSend(const l2::ConvKey& to) override;
  void suggest(const char* prev, const char* word, char out[3][32]) override;
  void learn(const char* text) override;
  int learned() override { return _learned.count(); }
  void forgetWords() override;
  bool findNearby() override;
  int nearby(l2::Near* out, int max) override;
  uint32_t blePin() override { return _pin; }
  const char* talkStart(const l2::ConvKey& to) override;
  void talkStop() override;
  int talkLeft() override;
  const char* nodeName() override { return _prefs->node_name; }
  void setNodeName(const char* s) override;
  l2::Radio radio() override;
  const char* region() override { return _prefs->default_scope_name; }
  void setRegion(const char* name) override;
  std::string contactName(const l2::ConvKey& k) override;       // from here to height(): UIMore.cpp
  bool sendWhere(const l2::ConvKey& channel, const uint8_t* d, int n) override;
  void takSend(const std::vector<std::string>& events) override { _net.takSend(events); }
  void takStop() override { _net.takStop(); }
  int takState(const char*& note) override { return _net.takState(note); }
  const char* repSubscribe(const l2::ConvKey& k) override;
  int room(const l2::ConvKey& k) override;
  const char* roomLogin(const l2::ConvKey& k, const char* pw) override;
  bool covAppend(const std::string& lines) override;
  bool saveFile(const char* name, const void* p, size_t n) override;
  int loadFile(const char* name, void* p, size_t max) override;
  float height(double lat, double lon) override { return _card.height(lat, lon); }
  int maxPower() override;
  const char* setRadio(const l2::Radio& r) override;
  uint8_t startNews() override;                                // UISpare.cpp
  void newKey() override;
  void loopSpare(uint32_t ms); void onStorageFull() override; void saveSettingsNow(uint32_t ms); bool _full = false; int _save_bad = 0;
  bool txOn() override;
  void setTx(bool on) override;
  bool advert(bool all) override;
  bool sharePlace() override;
  void setSharePlace(bool on) override;
  bool autoAdd() override { return !(_prefs->manual_add_contacts & 1); }
  void setAutoAdd(bool on) override;
  int found(l2::Person* out, int max) override;
  bool addFound(const l2::ConvKey& k) override;
  bool removeContact(const l2::ConvKey& k) override;
  void forgetPath(const l2::ConvKey& k) override;
  const char* addChannel(const char* name, const char* key, l2::ConvKey& out) override;
  bool channelKeyText(const l2::ConvKey& k, char out[65]) override;
  bool removeChannel(const l2::ConvKey& k) override;
  void setFav(const l2::ConvKey& k, bool on) override;
  void setTrusted(const l2::ConvKey& k, bool on) override;
  bool block(const l2::ConvKey& k) override;
  bool hideName(const char* name) override;
  int hidden(l2::Hidden* out, int max) override;
  bool unhide(const l2::Hidden& h) override;
  bool repeatOn() override;
  bool setRepeat(bool on) override;
  void beep(int kind) override { _audio.chime(kind); }
  void vibrate(int kind) override { _haptic.buzz((l2::Haptic::Kind)kind, millis()); }
  const char* probe(const l2::ConvKey& k) override;
  int probeResult(l2::Probe& p) override;
  void air(l2::Air& a) override;
  void airListen(bool on) override;
  int airLevel() override;
  int scan(float freq) override;
  const char* askTelemetry(const l2::ConvKey& k) override;
  bool repKnown(const l2::ConvKey& k) override { return password(k); }
  const char* repLogin(const l2::ConvKey& k, const char* pw) override;
  const char* repStatus(const l2::ConvKey& k) override;
  const char* repCommand(const l2::ConvKey& k, const char* cmd) override;
  void repForget(const l2::ConvKey& k) override;
  const char* upLook(const l2::ConvKey& k) override;
  void upKept(std::vector<l2::UpPackage>& out) override;
  void upDrop(const l2::UpPackage& p) override;
  bool upPhone() override { return hasConnection() && _phone.known(); }
  const char* upFetch(l2::UpFrom from, const l2::UpWant& w) override;
  void upFetchStop() override;
  int upFetching(const char*& note) override;
  bool upReady(l2::UpPackage& p) override;
  void upVersions(std::vector<std::string>& out) override;
  const char* upStart(const l2::ConvKey& k, const l2::UpPackage& p, bool in_place, int channel, bool automatic, bool fast, bool sack) override;
  l2::RepUpdate& upRun() override { return _up; }
  void wifiScan() override { if (!_app.set.wifi_off) _net.look(); }
  int wifiBusy() override { return _net.busy() ? _net.brings() ? 2 : 1 : 0; }
  void wifiStop() override { if (_bring == B_WIFI) upFetchStop(); _net.halt(); }
  int rxSaving() override { return _prefs->rx_powersave; }
  bool rxRefresh() override { return _prefs->agc_reset_interval; }
  void setRxRefresh(bool on) override;
  int heardBy(uint32_t id) override;
  bool publicKey(const l2::ConvKey& k, char out[65]) override;
  uint32_t airtime(int len) override;
  bool setRxSaving(int level) override;
  const char* webStart() override { return _app.set.wifi_off ? "Wi-Fi е изключен" : _job >= 0 ? "Не стана" : _net.webStart(_app.set.lang); }
  void webStop() override { _net.webStop(); }
  void web(l2::WebState& s) override { _net.web(s); }
  const char* webInstall() override;
  const char* mapsLook() override { return _app.set.wifi_off ? "Wi-Fi е изключен" : _net.mapsLook(); }
  bool mapsReady(std::vector<l2::ReadyMap>& out) override { return _net.mapsReady(out); }
  const char* mapGet(const l2::ReadyMap& m) override { return _app.set.wifi_off ? "Wi-Fi е изключен" : _job >= 0 ? "Не стана" : _net.mapGet(m); }
  int mapGetting(const char*& note) override { return _net.mapGetting(note); }
  void mapStop() override { _net.mapStop(); }
  const char* usbDisk() override;
  int usbState() override { return _usb; }
  void usbEnd() override;
  void ownMap(const char* name) override { _card.own(name); }
  bool wifiNets(std::vector<l2::WifiNet>& out) override { return _net.nets(out); }
  void wifiAdd(const char* name, const char* password, bool hidden) override { _net.add(name, password, hidden); }
  void wifiForget(const char* name) override { _net.forget(name); }
  bool upKeepSettings(const l2::ConvKey& k, const std::string& s) override;
  bool upSettings(const l2::ConvKey& k, std::string& s) override;
  l2::MapFile* map() override { return _card.map(); }
  bool cardBad() override { return _card.bad(); }
  l2::GarminMap* garmin() override { return _card.garmin(); }
  uint32_t cardSeen() override { return _card.seen(); }
  void garminFiles(std::vector<std::string>& out) override { _card.garminFiles(out); }
  int garminOpen(const char* name) override { return _card.garminOpen(name); }
  size_t spareMemory() override;
  bool fix(l2::Fix& f) override;
  void gpsStay(int how) override;
  void savePlaces(const void* p, size_t n) override;
  int loadPlaces(void* p, size_t max) override;
  bool trackStart() override;
  bool trackPoint(const l2::Fix& f) override { return _card.trackPoint(f.lat, f.lon, f.alt, now()); }
  void trackStop() override { _card.trackStop(); }
  void trackFiles(std::vector<std::string>& out) override { _card.trackFiles(out); }
  int trackRead(const char* name, uint32_t ofs, char* to, int max) override { return _card.trackRead(name, ofs, to, max); }
  void setClock(uint32_t utc) override;
  bool powered() override { return usbHost(millis()); }
  void powerOff() override;
  int batteryMv() override { return _board->getBattMilliVolts(); }
  int gaugePercent() override;
  uint32_t random() override;
  void health(l2::Health& h) override;
  const l2::Sky& sky() override;
  void gpsRestart() override;
  const char* satLook() override;
  void satNews(l2::SatNews& n) override;
  bool echo(bool on) override;
  int echoPhase() override { return _echo; }
  int level() override { return _audio.level(); }
  bool bluetoothAsleep() override { return !_app.set.bt_off && !isBluetoothEnabled(); }
  void versions(l2::Versions& v) override;
  const char* oldVersion() override;
  int crashes(l2::Crash* out, int max) override;
  const char* crashesToCard() override;
  void copies(std::vector<std::string>& out) override;
  const char* jobStart(l2::Job j, const char* password, const char* file) override;
  int job(const char*& note) override { note = _job_note; return _job_now; }
  int lastSpeech() override { return _audio.kept(); }
  bool replay(bool on) override { return on ? _audio.replay() : (_audio.endSelf(), true); }
  bool replaying() override { return _audio.replaying(); }
  const l2::BatLog* batLog() override { return &_bat; }
  void saveSettings(const l2::Settings& s) override { _settings_dirty = true; _settings_at = millis(); (void)s; }
  void applySettings(const l2::Settings& s) override;
  void screen(bool on) override;

public:
  UITask(mesh::MainBoard* board, P4Display* display);
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* prefs, MultiSerialInterface* serial, mesh::Mesh* mesh, uint32_t pin,
             const char* version, const char* build_date);
  void loop() override;
  void notify(UIEventType) override {}

  // MeshEventListener
  void onMessageRecv(mesh::Packet* pkt, const ContactInfo& from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onRoomPostRecv(mesh::Packet* pkt, const ContactInfo& room, const uint8_t* author, uint32_t ts, const char* text) override;
  void onAppMessageSent(const ContactInfo& to, uint32_t ts, const char* text, uint32_t ack) override;
  void onAppChannelMessageSent(const mesh::GroupChannel& ch, uint32_t ts, const char* text, size_t len) override;
  uint8_t channelScope(const mesh::GroupChannel& ch, uint8_t key[16]) override;
  void onChannelMessageRecv(mesh::Packet* pkt, ChannelDetails& ch, const char* text) override;
  void onQueueSizeChanged(int) override {}
  void onDiscoveredContact(ContactInfo& c, bool is_new, uint8_t, const uint8_t*) override;
  void onACKRecv(uint32_t ack) override;
  void onControlDataRecv(const mesh::Packet* pkt) override;
  // our last messages to channels and the repeaters that passed them on
  struct Passed { uint32_t id = 0, ts = 0; l2::ConvKey to; uint8_t head[8]; bool sent = false; uint8_t n = 0; uint32_t by[12]; };
  int _usb = 0; uint32_t _usb_from = 0; void loopUsb(uint32_t ms); void usbDiskStart();      // UsbDisk.cpp; as Host::usbState()
  static constexpr int PASSED_MAX = 32;
  Passed _passed[PASSED_MAX]; int _passed_next = 0;
  void passedOn(const mesh::Packet* pkt, bool tx);
  void onPacketLogged(const mesh::Packet* pkt, bool tx, int8_t rssi, int8_t snr4) override;
  void onTraceRecv(mesh::Packet* pkt, uint32_t tag, uint32_t auth, uint8_t flags, const uint8_t* snrs, const uint8_t* hashes, uint8_t len) override;
  bool onUnhandledResponse(const ContactInfo& from, uint32_t tag, const uint8_t* data, uint8_t len) override;
  uint8_t onUnhandledRequest(const ContactInfo& from, uint32_t ts, const uint8_t* data, uint8_t len, uint8_t* reply) override;
  void onChannelDataRecv(mesh::Packet* pkt, const mesh::GroupChannel& ch, uint16_t type, const uint8_t* data, size_t len) override;
  void onDeepSleep(bool sleeping) override;
  int onAppFrame(const uint8_t* data, size_t len, uint8_t* out) override;

private:
  bool _people_dirty = false;
  uint8_t _rotation = 0;
};
