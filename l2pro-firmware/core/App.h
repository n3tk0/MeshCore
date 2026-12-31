// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The screens and their logic. Portable: the device (ui/UITask) and the simulator (sim/) both implement Host.
// Every frame is drawn whole; while drawing, each button adds its touch area to a list, and a tap looks it up.
#include "Canvas.h"
#include "MsgStore.h"
#include "AirDay.h"
#include "BatLog.h"
#include "MapView.h"
#include "Router.h"
#include "Qr.h"
#include "Web.h"
#include "RepUpdate.h"
#include "Saver.h"
#include "Orbits.h"
#include "Sky.h"
#include "Heights.h"
#include <stdio.h>

namespace l2 {

struct Radio {
  float freq = 0, bw = 0; uint8_t sf = 0, cr = 0;   // MHz, kHz
  int8_t power = 0;                                 // dBm
  bool operator==(const Radio& o) const { return (int)(freq * 1000 + .5f) == (int)(o.freq * 1000 + .5f) && (int)(bw * 10 + .5f) == (int)(o.bw * 10 + .5f) && sf == o.sf && cr == o.cr && power == o.power; }
};
struct RadioSlot { char name[24] = {0}; Radio r; };

struct Scope { ConvKey ch{}; char region[25] = {0}; };   // region "" = none, though there is a common one

struct Settings {           // saved as is: only add at the end
  uint8_t version = 1;
  uint8_t nav = 0;          // bottom bar: 0 icons and text, 1 icons, 2 text
  uint8_t undo = 0;         // ready answers: 0 = 3 s to cancel, 1 = at once, 2 = ask first
  uint8_t rotation = 0;     // 0 lying, 1 upright with the antenna down, 2 lying upside down, 3 upright with the antenna up
  uint8_t theme = 0;        // 0 by sunrise and sunset, 1 light, 2 dark
  uint8_t off_after = 1;    // screen off after 15 s, 30 s, 1 min, 5 min
  uint8_t brightness = 50;  // percent
  uint8_t volume = 60;
  uint8_t unlock = 0;       // User unlocks with 0 a double press, 1 a single press, 2 not at all: only Wake, held
  uint8_t home_all = 0;     // Home: 0 direct messages and mentions, 1 the last of anything
  uint8_t lock_text = 0;    // lock screen: 0 names, 1 with the text, 2 only how many
  uint8_t lang_en = 0;      // keyboard: 1 = the last used layout was Latin
  uint8_t lang = 0;         // interface: 0 Bulgarian, 1 English
  uint8_t anim = 0;         // 0 all, 1 saving (timers and progress only), 2 none
  uint8_t tz = 2;           // a line of ZONES (AppSetup.cpp)
  uint8_t talk_mode = 0;    // voice: 0 far (LoRa), 1 clear, 2 medium (GFSK); the one who talks chooses
  uint8_t talk_in = 0;      // voice comes from 0 anyone, 1 people only (no channels), 2 nobody
  uint8_t color = 0;        // the accent, see SEEDS
  uint8_t learn = 0;        // 0 = the keyboard learns the words written, 1 = it does not
  uint8_t sound = 0;        // a new message sounds: 0 direct ones and mentions, 1 all, 2 none
  uint8_t quiet = 0;        // no sound and no light at night: 0 off, 1 from 22 to 7, 2 from 23 to 8
  int16_t bat_adj = 0;      // the measured battery voltage is this many thousandths too low
  char ready[8][64] = {};   // own ready answers, "" = the usual one
  uint8_t night_color = 0;  // the accent at night: 0 = as by day, else SEEDS + 1
  uint8_t map_hide = 0;     // the buttons on the map go after 0: 5 s, 1: 10 s, 2: 30 s, 3: never, 4: 3 s
  uint8_t map_off[4] = {0, 0, 0x80, 0};  // what the map leaves out, a bit for each kind of place and Detail; lifts at first
  uint8_t mute = 0;         // 1 = no sounds; a voice is still heard
  uint8_t tested = 0;       // 0 = never been to the check of the hardware: it opens by itself once
  uint8_t bt_off = 0;       // Bluetooth was turned off by hand
  uint8_t pin_on = 0, pin_fails = 0;   // a code opens the lock screen; wrong ones in a row
  uint8_t pin[16] = {0};    // salt and what the code gives with it
  uint8_t share_every = 1, share_for = 1;   // where I am: every 5, 15, 30, 60 min; for 1, 3, 8 h or until stopped
  uint8_t sos_keys = 0;     // SOS with five presses of User: 0 yes, 1 no
  uint8_t sos = 0;          // 1 = it is being sent, also after a restart
  ConvKey share_to{}, sos_to{};   // kind 0 = not chosen
  uint32_t share_until = 0; // 0 = off, 0xFFFFFFFF = until stopped, else UTC
  uint8_t bt_idle = 0;      // without a phone Bluetooth sleeps after a while, see BT_IDLE_MIN
  uint8_t bt_nap = 0;       // on trial: its radio sleeps also while a phone is connected
  uint8_t wifi_off = 0;     // 1 = Wi-Fi may not be used
  uint8_t gps_step = 3;     // how often we want to know the place, see GPS_STEP_S
  char map_file[96] = {};   // a map made for Garmin, a file in the folder maps; "" = only ours
  uint8_t bat_ok = 0;       // the voltage was compared with a meter: only then may the device switch itself off
  uint8_t bat_stay = 0;     // 1 = it does not switch itself off with an empty battery
  uint8_t gps_tile = 0;     // since 0.17b. The GPS tile: 0 also changes the step, 1 only on and off
  uint8_t gps_sleep = 0;    // on trial: with a dark screen the GPS has no power between two places
  uint8_t tall_rot = 3, wide_rot = 0;   // how it was last turned upright and lying: what the tile goes back to
  uint8_t user_key = 0;     // a short press of User: 0 home, 1 map, 2 chats, 3 the last chat, 4 people, 5 the torch
  uint8_t people = 0;       // the list of people shows 0 all, 1 people, 2 repeaters, 3 favourites
  uint8_t clock_told = 0;   // 1 = it was said once that the clock is not set
  uint8_t agc_set = 0;      // 1 = the pace of the receiver refresh was chosen here
  RadioSlot radios[4];      // radio settings kept under a name, "" = free
  char own_map[64] = {0};   // which *.l2m on the card, "" = bulgaria.l2m or whatever there is
  uint8_t sat_hand = 0;     // since 0.18b. 1 = where the satellites are comes over Wi-Fi only when asked for
  ConvKey sos_else{};       // since 0.19b. a channel for the SOS when sos_to is not chosen or is gone; kind 0 = none
  uint8_t tabs[3] = {0, 1, 2};              // since 0.24b. the middle of the bottom bar and the four on top of the menu: numbers in FNS (AppMenu.cpp)
  uint8_t favs[4] = {12, 14, 13, 4};
  uint8_t back_state = 0;   // "I am back": 0 off, 1 it runs, 2 it is late and tells where I am, 3 I am back and it still has to say so
  uint8_t team_on = 0;      // the group: my place goes there and theirs are watched
  uint8_t team_every = 1, team_far = 2, team_quiet = 1;   // see TEAM_* (AppTeam.cpp)
  uint8_t tak = 0;          // the group also goes to ATAK, iTAK, WinTAK in the same Wi-Fi
  uint8_t rooms_off = 0;    // 1 = missed messages of rooms are not fetched by themselves
  ConvKey back_to{}, team{};
  uint32_t back_at = 0;     // UTC
  ConvKey board[6];         // my repeaters, watched while the device is on
  Scope scopes[8];          // channels with a region of their own
  char regions[4][25] = {}; // the ones used last
  uint8_t text = 0;         // since 0.26b. how large the letters are: 0 usual, 1..3 larger, see TEXT_PERCENT
};

struct Person {
  ConvKey key;
  char name[33];
  uint8_t type;             // 1 person, 2 repeater, 3 room, 4 sensor
  uint8_t hops;             // 0 heard directly, 0xFF not known
  uint32_t heard;           // our clock, 0 = never
  bool has_pos;
  float lat, lon;
  bool fav, trusted;        // trusted: may ask us for the battery and the position
};

struct Near {               // a repeater that answered "who hears me"
  char name[33];
  int8_t snr_out4, snr_in4; // dB x 4: how it heard us, how we heard it
};

struct Probe {              // the way to somebody and back, repeater by repeater
  int n;                    // how many heard it, ourselves at the end included
  char name[10][17];
  int8_t snr4[10];          // dB x 4: how each heard the one before
  int8_t out4, back4;       // the weakest hop there and back
};
struct Air {
  float noise;              // dBm, 0 = not known
  uint32_t tx_ms, window_s; // sent within the last hour; how much of that hour we have seen
  uint32_t sent, received, errors;
};
struct Packet { uint32_t at; bool tx; uint8_t type, hops; uint16_t len; int8_t rssi, snr4; };   // at: millis; hops 0xFF = direct route
struct RepStats { uint16_t mv; int16_t noise, rssi, snr4; uint32_t up_s, air_s, rx_air_s, sent, received, errors; };
struct Fix { double lat = 0, lon = 0; float alt = 0; int sats = 0; uint32_t age_s = 0xFFFFFFFF; bool live = false, phone = false; };   // live: the GPS has it now; phone: sent by our Android app
struct Saved { int32_t x, y; char name[40]; };   // a place of ours, in world units; saved as is
struct Health {             // what the check of the hardware shows
  bool card_bad = false, expander = false, touch = false, speaker = false, mic = false, radio = false, card = false, map = false, gps_on = false, gps_talks = false, fix = false;
  int mv = 0, sats = 0, heard = 0; uint32_t card_mb = 0; float noise = 0;
};
struct Versions { char now[24] = {0}, card[24] = {0}, old[24] = {0}; const char* why = nullptr; bool same = false, trial = false, back = false; };   // why: the file on the card cannot be used; back: the one before can be started
struct Crash { uint32_t ts, up_s, pc; uint8_t why, screen; char task[14], version[12]; };   // why: 1 error, 2 stuck, 3 weak battery; saved as is
enum Job : uint8_t { J_UPDATE, J_COPY, J_RESTORE, J_FORMAT, J_ERASE };
// the page for a browser. st: 0 off, 1 it starts, 2 waits, 3 a file comes, 4 a new version of ours is in, -1 failed: the note says it
struct WebState { int st = 0; const char* note = ""; bool own = false, out = false; char net[33] = {0}, pw[12] = {0}, addr[20] = {0}, code[8] = {0}, file[64] = {0}, version[24] = {0}; int part = 0, files = 0; };   // own: the network is the device's; out: the file goes to the browser
struct Hidden { char kind; int slot; char name[33]; };   // kind 'p' a blocked person, 's' a name silenced in the channels

// new firmware for a repeater: where it comes from and what is asked for
enum UpFrom : uint8_t { UF_WIFI, UF_PHONE };
struct UpWant { ConvKey key{}; char name[33] = {0}; UpInfo info; char tag[24] = {0}; bool list = false; };   // tag "" = the newest; list: only which versions there are
struct WifiNet { char name[33]; int8_t rssi; bool known, open, hidden; };   // rssi 0 = remembered, not heard now; hidden: typed by hand, it does not tell its name

class Host {
public:
  virtual ~Host() {}
  virtual uint32_t now() = 0;                     // UTC seconds, 0 = the clock is not set
  virtual void setClock(uint32_t utc) = 0;        // by hand; the next time from the phone or the GPS replaces it
  virtual int32_t tzOffset(uint32_t utc) = 0;     // seconds
  virtual int battery() = 0;                      // percent, -1 = not known
  virtual bool phoneConnected() = 0;
  virtual bool bluetoothOn() = 0;                 // and awake
  virtual void setBluetooth(bool on) = 0;
  virtual int gps() = 0;                          // 0 off, 1 searching, 2 has a position
  virtual void setGps(bool on) = 0;
  virtual bool position(float& lat, float& lon) = 0;
  virtual int people(Person* out, int max) = 0;   // last heard first
  virtual bool send(const ConvKey& to, uint32_t msg_id, const char* text) = 0;   // false = could not start
  virtual int sending(uint32_t msg_id, int& attempt) = 0;        // thousandths left of the wait for its confirmation, -1 = no wait
  virtual size_t maxText(const ConvKey& to) = 0;                 // bytes in one message
  virtual bool canSend(const ConvKey& to) = 0;
  virtual void suggest(const char* prev, const char* word, char out[3][32]) = 0;   // completions, or with word "" what usually follows; "" = none
  virtual void learn(const char* text) = 0;       // words written by hand
  virtual int learned() = 0;
  virtual void forgetWords() = 0;
  virtual bool findNearby() = 0;                                 // asks the repeaters in range; false = cannot send
  virtual int nearby(Near* out, int max) = 0;                    // the answers so far, strongest first
  virtual int heardBy(uint32_t msg_id) = 0;                      // how many repeaters passed on this message of ours to a channel, 0 = none heard
  virtual bool publicKey(const ConvKey& k, char out[65]) = 0;    // kind 0 = ours
  virtual uint32_t blePin() = 0;
  virtual const char* talkStart(const ConvKey& to) = 0;          // null = it starts; else why not (Bulgarian, for L())
  virtual void talkStop() = 0;                                   // the finger is off the button, or enough listening
  virtual int talkLeft() = 0;                                    // seconds of speech still allowed in this hour
  // this device in the mesh
  virtual const char* nodeName() = 0;
  virtual void setNodeName(const char* s) = 0;
  virtual Radio radio() = 0;
  virtual const char* region() = 0;                              // of everything sent through the repeaters, "" = none
  virtual void setRegion(const char* name) = 0;
  virtual int maxPower() = 0;
  virtual const char* setRadio(const Radio& r) = 0;              // null = applied and saved, else why not
  virtual uint8_t startNews() = 0;                               // SpareNews: what the start had to put back, or that the key is lost
  virtual void newKey() = 0;                                     // the person goes on with the new one: only now anything is sent
  virtual bool txOn() = 0;
  virtual void setTx(bool on) = 0;
  virtual bool advert(bool all) = 0;                             // to the neighbours, or through the repeaters
  virtual bool sharePlace() = 0;                                 // the position goes with the advert
  virtual void setSharePlace(bool on) = 0;
  virtual bool autoAdd() = 0;                                    // everyone heard becomes a contact
  virtual void setAutoAdd(bool on) = 0;
  virtual int found(Person* out, int max) = 0;                   // heard, but not contacts
  virtual bool addFound(const ConvKey& k) = 0;
  virtual bool removeContact(const ConvKey& k) = 0;
  virtual void forgetPath(const ConvKey& k) = 0;
  virtual const char* addChannel(const char* name, const char* key, ConvKey& out) = 0;   // "#name" needs no key; key "" = a new one. Null = done, else why not
  virtual bool channelKeyText(const ConvKey& k, char out[65]) = 0;                       // false = no such channel
  virtual bool removeChannel(const ConvKey& k) = 0;
  virtual void setFav(const ConvKey& k, bool on) = 0;
  virtual void setTrusted(const ConvKey& k, bool on) = 0;
  virtual bool block(const ConvKey& k) = 0;
  virtual bool hideName(const char* name) = 0;
  virtual int hidden(Hidden* out, int max) = 0;
  virtual bool unhide(const Hidden& h) = 0;
  virtual bool repeatOn() = 0;                                   // we pass on what others send
  virtual bool setRepeat(bool on) = 0;                           // false = not allowed on this frequency
  virtual void beep(int kind) = 0;                               // 0 a message, 1 good, 2 bad
  // tools; the const char* ones: null = sent, else why not
  virtual const char* probe(const ConvKey& k) = 0;
  virtual int probeResult(Probe& p) = 0;                         // 0 nothing asked, 1 waiting, 2 answered, 3 no answer
  virtual void air(Air& a) = 0;
  virtual uint32_t airtime(int len) = 0;                         // of a packet, ms
  virtual bool rxRefresh() = 0;                                  // the receiver starts anew every five minutes: a strong signal nearby may leave it deaf
  virtual void setRxRefresh(bool on) = 0;
  virtual void airListen(bool on) = 0;                           // the receiver stays on all the time
  virtual int airLevel() = 0;                                    // the strongest signal since the last call, dBm; 0 = nothing read
  virtual int scan(float freq) = 0;                              // the level there, dBm; 0 = nothing read. The mesh misses about 5 ms
  virtual const char* askTelemetry(const ConvKey& k) = 0;        // the answer: App::telemetry()
  // repeaters; the answers come to App::repAnswer()
  virtual bool repKnown(const ConvKey& k) = 0;                   // its password is remembered
  virtual const char* repLogin(const ConvKey& k, const char* password) = 0;   // null = the remembered one
  virtual const char* repStatus(const ConvKey& k) = 0;
  virtual const char* repCommand(const ConvKey& k, const char* cmd) = 0;
  virtual void repForget(const ConvKey& k) = 0;
  // new firmware for a repeater; the const char* ones: null = it began, else why not
  virtual const char* upLook(const ConvKey& k) = 0;              // what it runs; the answer comes to App::upLooked()
  virtual void upKept(std::vector<UpPackage>& out) = 0;          // prepared ones, the newest first
  virtual void upDrop(const UpPackage& p) = 0;
  virtual bool upPhone() = 0;                                    // our app is connected and can bring one
  virtual const char* upFetch(UpFrom from, const UpWant& w) = 0;
  virtual void upFetchStop() = 0;
  virtual int upFetching(const char*& note) = 0;                 // thousandths; 1001 = ready, 1002 = it has the newest, -1 = failed: the note says it
  virtual bool upReady(UpPackage& p) = 0;                        // what the last fetch brought
  virtual void upVersions(std::vector<std::string>& out) = 0;    // after a fetch with list: the newest first
  virtual const char* upStart(const ConvKey& k, const UpPackage& p, bool in_place, int channel, bool automatic, bool fast, bool sack) = 0;
  virtual RepUpdate& upRun() = 0;                                // the one that runs, or the last one
  virtual void wifiScan() = 0;
  virtual bool wifiNets(std::vector<WifiNet>& out) = 0;          // remembered and heard; false = it still looks
  virtual void wifiAdd(const char* name, const char* password, bool hidden) = 0;
  virtual void wifiForget(const char* name) = 0;
  virtual bool upKeepSettings(const ConvKey& k, const std::string& s) = 0;
  virtual bool upSettings(const ConvKey& k, std::string& s) = 0;
  // the map and the ways; tracks are GPX files on the card
  virtual bool cardBad() = 0;                                    // there is a card, but not in FAT32
  virtual MapFile* map() = 0;                                    // null = no card, or no map on it
  virtual size_t spareMemory() = 0;                              // bytes the search for a way may use for its tiles
  virtual GarminMap* garmin() = 0;                               // the other map, null = none is open
  virtual uint32_t cardSeen() = 0;                               // another number for every card put in, 0 = there is none
  virtual void garminFiles(std::vector<std::string>& out) = 0;   // *.img on the card, and *.l2m that are not in use
  virtual void ownMap(const char* name) = 0;                     // this *.l2m from now on
  virtual int garminOpen(const char* name) = 0;                  // GarminMap::Why, -1 = no such file; "" closes it. Takes a few seconds
  virtual bool fix(Fix& f) = 0;                                  // the last place known, false = none
  virtual void gpsStay(int how) = 0;                             // 0 as it is set, 1 without the long pauses the phone may have asked for, 2 every second
  virtual void savePlaces(const void* p, size_t n) = 0;
  virtual int loadPlaces(void* p, size_t max) = 0;               // bytes
  virtual bool trackStart() = 0;                                 // false = there is no card
  virtual bool trackPoint(const Fix& f) = 0;                     // false = the file is lost
  virtual void trackStop() = 0;
  virtual void trackFiles(std::vector<std::string>& out) = 0;    // the newest first
  virtual int trackRead(const char* name, uint32_t ofs, char* to, int max) = 0;
  virtual int batteryMv() = 0;
  virtual bool powered() = 0;                                    // a computer is on the USB; a plain charger is not seen
  virtual void powerOff() = 0;                                   // saves everything; User starts it again
  // the device itself
  virtual uint32_t random() = 0;
  virtual void health(Health& h) = 0;
  virtual const char* satLook() = 0;             // where the satellites are, over Wi-Fi; null = it starts
  virtual void satNews(SatNews& n) = 0;
  virtual const Sky& sky() = 0;                   // the satellites the GPS hears
  virtual void gpsRestart() = 0;                  // from the very beginning, as if it had never known the place
  virtual bool echo(bool on) = 0;                                // 3 s from the microphone, then the same from the speaker
  virtual int echoPhase() = 0;                                   // 0 nothing, 1 it records, 2 it plays, 3 done, 4 it failed
  virtual int level() = 0;                                       // of the sound now, 0..100
  virtual bool bluetoothAsleep() = 0;                            // it is allowed, but sleeps now
  virtual int wifiBusy() = 0;                                    // 0 off, 1 it looks for networks, 2 it brings something
  virtual void wifiStop() = 0;
  // files over Wi-Fi: from a browser, and ready maps from GitHub
  virtual const char* webStart() = 0;                            // null = it starts
  virtual void webStop() = 0;
  virtual void web(WebState& s) = 0;
  virtual const char* webInstall() = 0;                          // the version that came; it restarts
  virtual const char* mapsLook() = 0;                            // which there are
  virtual bool mapsReady(std::vector<ReadyMap>& out) = 0;        // false = not yet
  virtual const char* mapGet(const ReadyMap& m) = 0;             // goes on from where it stopped
  virtual int mapGetting(const char*& note) = 0;                 // 0 no, thousandths, 1001 = it is on the card, -1 failed
  virtual void mapStop() = 0;
  // the card as a disk of a computer; it takes a restart to get it back
  virtual const char* usbDisk() = 0;
  virtual int usbState() = 0;                                    // 0 no, 1 it starts, 2 no computer yet, 3 connected, 4 it restarts
  virtual void usbEnd() = 0;
  virtual int rxSaving() = 0;                                    // 0..3: how much of the time the radio does not listen
  virtual bool setRxSaving(int level) = 0;                       // false = this radio cannot do it
  virtual void versions(Versions& v) = 0;
  virtual const char* oldVersion() = 0;                          // starts the version before; null = it restarts now
  virtual int crashes(Crash* out, int max) = 0;                  // the newest first
  virtual const char* crashesToCard() = 0;                       // and what the check of the hardware found
  virtual void copies(std::vector<std::string>& out) = 0;        // on the card, the newest first
  virtual const char* jobStart(Job j, const char* password, const char* file) = 0;   // null = it runs
  virtual int job(const char*& note) = 0;                        // thousandths done; 1001 = ready, -1 = failed: the note says it (Bulgarian)
  virtual int lastSpeech() = 0;                                  // seconds of the last voice heard, 0 = none
  virtual bool replay(bool on) = 0;
  virtual bool replaying() = 0;
  virtual const BatLog* batLog() = 0;
  // 0.24b
  virtual std::string contactName(const ConvKey& k) = 0;         // "" = there is none
  virtual bool sendWhere(const ConvKey& channel, const uint8_t* d, int n) = 0;
  virtual void takSend(const std::vector<std::string>& events) = 0;   // over Wi-Fi, to everybody in the same network
  virtual void takStop() = 0;
  virtual int takState(const char*& note) = 0;                   // 0 off, 1 it joins the network, 2 it sends, -1 the note says why not
  virtual const char* repSubscribe(const ConvKey& k) = 0;
  virtual int room(const ConvKey& k) = 0;                        // 0 it is not one, 1 no password yet, 2 not let in yet, 3 in
  virtual const char* roomLogin(const ConvKey& k, const char* pw) = 0;     // null = the one it knows
  virtual bool covAppend(const std::string& lines) = 0;          // to today's file
  virtual bool saveFile(const char* name, const void* p, size_t n) = 0;
  virtual int loadFile(const char* name, void* p, size_t max) = 0;         // bytes
  virtual float height(double lat, double lon) = 0;              // of the ground, NO_HEIGHT = no file has this place
  virtual void saveSettings(const Settings& s) = 0;
  virtual void applySettings(const Settings& s) = 0;             // brightness, volume, rotation
  virtual void screen(bool on) = 0;
};

const char* tr(const char* bg, bool en);   // Lang.cpp
extern int missing_texts;          // for the simulator
#ifndef ARDUINO
bool ownText(const char* s);        // one of the texts of the interface, in either language
#endif
extern const char* missing_text;

struct Theme { uint16_t bg, sf, ln, ink, mu, ac, on, ok, me, ct, key, er; };   // ac: the accent; er: something failed
constexpr int TEXTS = 4; constexpr uint8_t TEXT_PERCENT[TEXTS] = {100, 112, 124, 136};   // how much higher rows and buttons get
constexpr int COLORS = 9;
extern const uint32_t SEEDS[COLORS];
extern const char* const COLOR_NAMES[COLORS];
Theme makeTheme(int color, bool dark);
extern const int ZONES;                                                       // time zones, by Settings::tz
int32_t zoneOffset(int zone, uint32_t utc);                                   // seconds after UTC, with summer time
constexpr int OPTIONS = 34;                                                   // settings that A_SET changes
uint16_t heat(float k, bool dark);

enum Screen : uint8_t { S_HOME, S_CHATS, S_PEOPLE, S_MAP, S_MORE, S_CHAT, S_KEYS, S_READY, S_QUICK, S_SETTINGS, S_LOCK, S_BATTERY, S_NEAR, S_TALK,
                        S_GROUP, S_RADIO, S_COLOR, S_CONTACT, S_FOUND, S_ASK,
                        S_MSG, S_HIDDEN, S_ANSWERS, S_RANGE, S_AIR, S_REPS, S_REP, S_REP_SET, S_REP_CLI, S_REP_NEAR,
                        S_FIND, S_PLACES, S_TRACKS, S_WHERE, S_MAPINFO, S_MAPS,
                        S_TEST, S_TEST_SOUND, S_TEST_TOUCH, S_TEST_KEYS, S_VERSION, S_JOB, S_COPY, S_CRASH, S_PIN, S_SHARE, S_SOS, S_CLOCK, S_EMPTY,
                        S_UP, S_UP_GET, S_UP_ASK, S_UP_CHANNEL, S_UP_RUN, S_UP_KEPT, S_UP_VERS, S_UP_CFG, S_WIFI, S_SKY,
                        S_TORCH, S_QR, S_SLOTS, S_WEB, S_GETMAP, S_USB,
                        S_MENU, S_LAYOUT, S_PICKFN, S_REGION, S_TEAM, S_BACKHOME, S_BOARD, S_DIAG, S_COVER, S_MOUNT, S_PROFILE, S_PICKSITE, S_LOST, S_ERASE, S_FIRST, S_CHOICE };
enum RepWait : uint8_t { RW_NONE, RW_LOGIN, RW_STATUS, RW_COMMAND, RW_SUBSCRIBE };
enum TalkPhase : uint8_t { TK_IDLE, TK_CALL, TK_TALK, TK_SENDING, TK_LISTEN };

class App {
public:
  App(MsgStore& store, Host& host) : _st(store), _h(host) {}
  Settings set;

  void begin(uint32_t ms);
  static constexpr int SOS_PRESSES = 5;
  bool tick(uint32_t ms);            // timers; true = draw again
  void draw(Canvas& c);
  bool dirty() const { return _dirty; }
  void touch(uint32_t ms, bool down, int x, int y);
  void userPress(uint32_t ms);       // User button, short
  void wakeDown(uint32_t ms);        // the Wake button: a short press lights the screen or turns it off, held for two seconds it locks or unlocks
  void wakeUp(uint32_t ms);
  void screenKey(uint32_t ms) { wakeDown(ms); wakeUp(ms + 60); }
  void screenOff(uint32_t ms) { _ms = ms; if (_on) lock(); }
  void newMessage(uint32_t ms, int conv, const Msg& m);   // already in the store
  void changed() { _dirty = true; }
  static int options(int i);         // how many values a setting has
  void groupData(uint32_t ms, const ConvKey& ch, const uint8_t* d, int n);              // a place somebody of the group told
  void subscribed(uint32_t ms, bool ok, uint32_t secs);                                 // the answer to Host::repSubscribe(); secs 0 = refused
  void boardPushed(uint32_t ms, const ConvKey& k, int mv, int temp10);                  // a repeater told by itself; 0 and -32768 = not told
  void roomNews(uint32_t ms, const ConvKey& k, bool in);
  const char* channelRegion(const ConvKey& ch) const;     // null = the common one, "" = none
  void forgetTo(const ConvKey& k);                      // a contact or channel that is gone: no SOS and no place to it
  uint32_t fromPhone(const ConvKey& k, const char* name, uint32_t ts, const char* text, uint8_t state);   // written in the app on the phone; the id, 0 = not kept
  void lostMessage(uint32_t ms, int conv);                // it came, but there was no room to keep it
  void delivered(uint32_t msg_id) { _ok_id = msg_id; _ok_at = stamp(); _dirty = true; if (msg_id) for (auto& id : _sos_ids) if (id == msg_id) { id = 0; _sos_got++; } }
  // voice, driven by the device: begin, phase and level while it runs, end
  void userHold(uint32_t ms);        // the User button is held: talk
  void userRelease(uint32_t ms);     // the end of that hold
  void talkBegin(uint32_t ms, const ConvKey& who, TalkPhase p);
  void talkLimit(uint32_t ms) { _tk_max = ms; }   // after talkBegin(): less than VOICE_MAX_MS when little airtime is left
  void talkPhase(uint32_t ms, TalkPhase p);
  void talkLevel(int level);         // 0..100, every 50 ms: the next bar of the wave
  static constexpr int GOOD_HEARD = 80;   // percent of the words: good news from here
  enum Tone : uint8_t { TONE_PLAIN, TONE_GOOD, TONE_BAD };
  void talkEnd(uint32_t ms, const char* note, int percent, int secs, bool out, const char* speaker, Tone tone);   // note: Bulgarian, may hold one %d for percent
  bool voiceOn() const { return _voice; }
  bool working() const { return _scr == S_JOB && _job_on; }
  void say(uint32_t ms, const char* s) { _ms = ms; toast(L(s)); }   // Bulgarian
  bool sosRuns() const { return set.sos; }
  bool telling() const { return set.sos || set.share_until; }
  void missed(uint32_t ms, const ConvKey& who, const char* name);   // someone wanted to talk while the voice was off
  bool talking() const { return _tk != TK_IDLE; }
  void setSpeaker(const char* name) { snprintf(_tk_who, sizeof(_tk_who), "%s", name); }
  void packet(const Packet& p);
  void telemetry(const ConvKey& k, int mv, int temp10, int hum);   // hum -1, temp10 -32768, mv 0 = not told
  void repAnswer(RepWait what, const char* text, const RepStats* st, bool admin);   // text null = no answer in time; for a login "" = let in
  void upLooked(const UpInfo* i, uint8_t refused, int dbm);   // null = no answer (refused 0) or it cannot do this
  void peopleChanged() { if (_scr == S_PEOPLE || _scr == S_HOME) loadPeople(); _dirty = true; }
  void setScratch(uint16_t* px) { _old = px; _new = px ? px + 320 * 240 : nullptr; }   // twice 320 x 240 pixels for the sliding screens; without them they just change
  bool sliding() const { return _slide; }        // a slide lasts a sixth of a second: whatever takes long waits for its end
  int animLevel();                               // 2 all, 1 saving, 0 none
  bool mapBusy() const { return (_scr == S_MAP && _on && _view.busy()) || (_on && _listing) || _router.state() == Router::WORKING; }   // call tick() again soon
  bool navigating() const { return _nav; }
  bool recording() const { return _rec; }
  int mapZoom() const { return _mz; }
  const Way& way() const { return _way; }
  float wayLeft() const { return _left; }
  uint32_t nextFrameIn() const { return _moving ? 0 : _anim ? 20 : 100; }
  bool screenOn() const { return _on; }
  bool locked() const { return _scr == S_LOCK || (_map_lock && _scr == S_MAP); }
  bool dark() const;

  // for the tests
  Screen screen() const { return _scr; }
  void go(Screen s);
  void openChat(int conv, Screen back);
  int scroll() const { return _scroll; }
  void scrollTo(int s) { _scroll = s; _vel = 0; _dirty = true; }
  const char* draft() const { return _text.c_str(); }
  bool tapLabel(uint32_t ms, const char* label);   // taps the button with this label
  void labels(std::vector<std::string>& to) const { to.clear(); for (auto& h : _hits) if (h.label && h.label[0]) to.push_back(h.label); }   // for the tests
  bool has(const char* label) const;               // it is on the screen, whole
  bool tapKey(uint32_t ms, uint32_t cp);           // the key with this letter
  void finishAnim();                               // jumps to the end of every movement
#ifndef ARDUINO
  bool testTicker(Canvas& c, uint32_t ms, const Font& f, int x, const char* s, int w) { _c = &c; _ms = ms; _ticks = false; ticker(f, x, 0, s, 0, w); return _ticks; }
  std::string testSide(const char* s) const { return shortSide(F15, s, 1); }
#endif
  int cuts = 0;                                    // values in the lists that do not fit even on a line of their own
  bool keySpot(uint32_t cp, int& x, int& y, int& w) const { for (auto& h : _hits) if (h.act == A_KEY && (uint32_t)h.arg == cp) { x = h.x; y = h.y + h.h / 2; w = h.w; return true; } return false; }
  bool toasts() const { return _toast[0]; } void say(const char* s) { toast(s); }
  int spotY(const char* l) const { for (auto& h : _hits) if (h.label && !strcmp(h.label, l)) return h.y + h.h / 2; return -1; }
  bool scrolls() const { return _scroll_max > 0; } const char* yesWord() const { return _q_yes; }       // for the simulator
  int smallTargets() const;                        // buttons under 36 px high outside the keyboard and the strip

private:
  static constexpr int OFF_MV = 3300, OFF_SOS_MV = 3100;   // an empty battery; with SOS on it holds on longer
  const char* L(const char* bg) const { return tr(bg, set.lang); }
  enum Act : uint8_t { A_NONE, A_GO, A_CHAT, A_PERSON, A_BACK, A_KEY, A_SPACE, A_BKSP, A_SHIFT, A_LAYER, A_LANG, A_SEND, A_SUGGEST, A_READY, A_UNDO,
                       A_NEW, A_RESEND, A_BT, A_GPS, A_ROTATE, A_THEME, A_LOCK, A_BRIGHT, A_VOL, A_SET, A_WRITE, A_YES, A_HOME_WRITE, A_SEARCH, A_TALK, A_TALK_PICK, A_TALK_STOP,
                       A_GROUP, A_EDIT, A_ROW, A_STEP, A_RADIO_SAVE, A_COLOR, A_INFO, A_ADD_FOUND, A_RANGE, A_GRAPH,
                       A_MSG, A_HIDDEN, A_ANSWER, A_AIR, A_EVERY, A_PROBE, A_REP, A_REP_ITEM,
                       A_MAP, A_ZOOM, A_ME, A_CLOSE, A_WAY, A_NAV, A_PLACE_SEND, A_PLACE_KEEP, A_NEARBY, A_PLACE, A_TRACK, A_FULL, A_DETAIL, A_DETAILS, A_MAPFILE, A_MUTE, A_VOICE,
                       A_DIGIT, A_COPY_FILE, A_REPLAY, A_SPOT, A_SOS_NO, A_ERASE, A_JOB_END, A_WIFI_ON, A_FIELD, A_LATER, A_ALARM, A_EMO, A_EMOJI,
                       A_UP_PACK, A_UP_VERS, A_UP_CH, A_UP_GO, A_UP_PAUSE, A_UP_STOP, A_UP_END, A_WIFI,
                       A_DOWN, A_CURSOR, A_FILTER, A_TORCH, A_REACT, A_SLOT, A_GETMAP, A_WEB_END, A_USB_END,
                       A_FN, A_MENU, A_LAYOUT, A_PICKFN, A_REGION,
                       A_BACKH, A_TEAM, A_BOARD, A_DIAG, A_COVER, A_MOUNT, A_PICKSITE, A_ROOM, A_CHOOSE, A_FIRST, A_REPTAB };
  // what a row of a list or the "yes" of a question does
  enum Do : uint8_t { D_NONE, D_ADV_NEAR, D_ADV_ALL, D_PLACE, D_AUTO_ADD, D_TX, D_WRITE, D_TALK, D_PATH, D_KEY, D_DEL_CHAT, D_DEL_CONTACT, D_DEL_CHANNEL, D_RADIO, D_RADIO_SAVE,
                      D_FAV, D_TRUST, D_BLOCK, D_PROBE, D_TELEM, D_MUTE, D_MSG_REPLY, D_MSG_AGAIN, D_MSG_FORWARD, D_MSG_HIDE, D_REPEAT, D_WORDS, D_BAT,
                      D_REP, D_REP_STATUS, D_REP_NEAR, D_REP_ADVERT, D_REP_CLOCK, D_REP_SET, D_REP_CLI, D_REP_BOOT, D_REP_FORGET, D_REP_SAVE,
                      D_TRACK, D_BACK, D_HIDE_TRACK, D_FOLLOW, D_SEND_ME, D_KEEP_ME, D_MAP_WHO, D_MSG_MAP, D_COLOR, D_COLOR_NIGHT, D_AS_DAY, D_NAV_STOP,
                      D_LOST_CARD, D_LOST_OK, D_ECHO, D_HEARD, D_NOT_HEARD, D_UPDATE, D_OLD, D_COPY, D_RESTORE, D_CRASH_CARD, D_PIN, D_SHARE_TO, D_SHARE, D_SOS_TO, D_SOS, D_FORMAT, D_BAT_OFF, D_SKY,
                      D_UP, D_UP_LOOK, D_UP_ON, D_UP_WIFI, D_UP_PHONE, D_UP_VERS, D_UP_KEPT, D_UP_OLD, D_UP_NETS, D_UP_STOP, D_UP_PLAIN, D_UP_BACK, D_WIFI_SCAN, D_WIFI_FORGET, D_NETS, D_RX_SAVE,
                      D_QR, D_MY_QR, D_QUOTE, D_SLOT_DEL, D_REFRESH, D_CLOCK, D_WEB, D_WEB_INSTALL, D_GETMAP, D_USB, D_SATS, D_SOS_ELSE, D_NET_HIDDEN,
                      D_REGION, D_REGION_CH, D_DIAG, D_BOARD, D_ROOM_OUT, D_SHARE_NOW };
  enum Edit : uint8_t { E_MSG, E_NAME, E_FREQ, E_CHANNEL, E_CHANNEL_KEY, E_READY, E_BAT, E_REP_PW, E_REP_CMD, E_REP_SET, E_FIND, E_PLACE, E_COPY_PW, E_RESTORE_PW, E_WIFI_PW, E_SLOT, E_NET_NAME, E_REGION, E_ROOM_PW };
  struct Row {
    int icon; const char* t; std::string v; Act a; int arg; bool bad, dim;   // dim: the value only tells, it cannot be changed
    Row(int icon, const char* t, const std::string& v, Act a, int arg, bool bad, bool dim = false) : icon(icon), t(t), v(v), a(a), arg(arg), bad(bad), dim(dim) {}
  };
  static uint8_t* option(Settings& s, int i); const char* optionName(int i) const; std::string optionText(int i, int v) const; int optionNow(int i) const;
  void setOption(int i, int v); void choose(int i); void dChoice(); void dFirst(); static bool opens(Act a, int arg); void arrow(int y, uint16_t c); std::string radioName() const;
  void stepButton(int x, int y, int w, int h, bool plus, Act a, int arg); int bottomBar(int h); void tiles(int y, const Row* r, int n);
  int _opt = 0, _opt_scroll = 0, _rx_want = 0, _rtab = 0; Screen _opt_back = S_GROUP, _radio_back = S_SETTINGS;
  std::string since(uint32_t at) const; std::string teamFar(int i) const;
  struct Hit { int16_t x = 0, y = 0, w = 0, h = 0; Act act = A_NONE; int arg = 0; const char* label = nullptr; };
  struct Pending { bool on = false, ask = false; ConvKey to; std::string text; uint32_t at = 0; };

  MsgStore& _st;
  Host& _h;
  Canvas* _c = nullptr;
  Theme T;
  std::vector<Hit> _hits;
  std::vector<Person> _ppl;
  Screen _scr = S_LOCK, _chat_back = S_CHATS;
  ConvKey _conv{};
  std::string _text;
  struct Draft { ConvKey to; std::string text; size_t pre; uint32_t re; };
  std::vector<Draft> _drafts;                // what was begun in the other chats, until a restart
  void stash(); void unstash(); void quoteWith(const std::string& q); std::string draftOf(const ConvKey& k) const;
  bool _picking = false;     // People opened to choose whom to write to
  bool _dirty = true, _on = true, _shift = true, _num = false;
  int _scroll = 0, _scroll_max = 0;
  Hit _p;                    // the button under the finger
  bool _down = false, _drag = false, _past = false, _edge = false;   // _past: the finger only took a toast away; _edge: the likelier of two keys was chosen
  int _toast_h = 0;
  int _x0 = 0, _y0 = 0, _s0 = 0;
  uint32_t _ms = 0, _input = 0, _user_at = 0, _drawn_min = 0, _drawn_at = 0;
  bool _anim = false, _sending = false;      // a timer is running down
  bool _moving = false;                      // something slides: draw as fast as possible
  uint16_t *_old = nullptr, *_new = nullptr; // the screen before and the one that slides in over it, each drawn once
  int _old_w = 0;
  uint8_t _slide = 0, _slide_to = 0;         // 1 from the right, 2 back, 3 down from the top, 4 up and away; 5 both pictures are ready, it goes as _slide_to
  uint32_t _slide_at = 0, _nav_at = 0, _enter_at = 0, _bump_at = 0, _ok_at = 0, _ok_id = 0, _tx_at = 0, _rx_at = 0, _heard_at = 0, _search_at = 0;
  int _nav_x = 0, _nav_w = 0;                // the marked button of the bottom bar, as drawn last
  int _nav_from_x = 0, _nav_from_w = 0; Screen _nav_cur = S_HOME;
  bool _pick_next = false;
  float _drag_vel = 0;
  float _vel = 0, _pos = 0;                  // scrolling on after the finger, px per ms
  uint32_t _fling_at = 0, _move_at = 0; int _move_y = 0;
  ConvKey _hkey{}; int _hw = 0; std::vector<uint8_t> _hs, _hg; uint32_t _hlast = 0, _hfirst = 0; size_t _hold_n = 0;   // line counts of the open chat

  Pending _pend;
  // the menu (AppMenu.cpp)
  uint8_t _menu = 0, _place = 0;             // the open group of the menu; which place of the bar (0..2) or on top (3..6) is being chosen
  Screen _fn_back = S_MORE, _fn_scr = S_LOCK, _rg_back = S_RADIO;   // where a part of the menu was opened from, and its screen
  ConvKey _rg{};                             // the channel whose region is chosen; kind 0 = the common one
  void openFn(int f); const char* fnName(int f, bool brief) const; std::string fnSays(int f); void dMenu(); void dLayout(); void dPickFn(); void dRegion(); bool menuAct(Act a, int arg); void setRegion(const char* name); void regionOpen(const ConvKey& ch);
  std::string regionOf(const ConvKey& ch) const;
  // "I am back" and the group (AppTeam.cpp)
  uint8_t _lost = 0; void dLost();
  bool _back_here = false; int backOn() const { return set.back_state == 3 ? 0 : set.back_state; }
  int _back_min = 120, _back_n = 0; uint32_t _back_told = 0, _back_next = 0;
  void backTick(uint32_t ms); void backEnd(); std::string backText(bool ok) const; void dBack();
  struct Mate { std::string name; double lat = 0, lon = 0; int bat = -1; bool sos = false, far = false, silent = false; uint32_t utc = 0, at = 0; float metres = -1; };
  std::vector<Mate> _mates; uint32_t _team_next = 0, _team_look = 0, _tak_at = 0; int _team_n = 0; bool _tak_on = false; std::string _team_note;
  Mate* mate(const std::string& name); void mateAt(const std::string& name, double lat, double lon, int bat, bool sos, uint32_t utc); void teamText(const ConvKey& ch, const Msg& m); void teamTick(uint32_t ms); void teamMap(); std::string cot(const std::string& name, double lat, double lon, int bat, bool sos, uint32_t age); void dTeam(); bool teamAct(Act a, int arg);
  // my repeaters and the diagnosis of one (AppBoard.cpp)
  struct Watched { uint32_t at = 0, next = 0, renew = 0, up_s = 0; uint8_t step = 0, fails = 0, deaf = 0; bool no_pw = false, plain = false, lost = false, low = false, warm = false; int mv = 0, temp10 = 0, noise = 0; };   // step: 0 to log in, 1 to subscribe, 2 to ask for the state; deaf: how many times it did not answer to 1
  Watched _bd[6]; int _bd_wait = -1; uint32_t _bd_gap = 0; bool _bd_pick = false;
  int boardAt(const ConvKey& k) const; bool boardPut(const ConvKey& k, bool on); std::string personName(const ConvKey& k) const; void boardTick(uint32_t ms); void boardAnswer(RepWait what, bool ok, const RepStats* st, uint32_t secs); void boardHeard(int i); void boardMissed(int i); void boardVolts(int i, int mv); void boardSay(int i, const char* what, int sound); void boardDrop() { if (_bd_wait >= 0) { _bd[_bd_wait].next = _ms + 60000; _bd_wait = -1; _rw = RW_NONE; } }   // whoever manages a repeater goes first
  void dBoard(); bool boardAct(Act a, int arg);
  ConvKey _dg_of{}; std::string _dg_text; bool _dg_on = false; int _dg_page = 0, _dg_pct = 0, _dg_miss = 0; uint32_t _dg_next = 0; const char* _dg_note = "";
  void diagOpen(); void diagStart(bool full); void diagTick(uint32_t ms); void diagAnswer(const char* text); void diagWords(std::vector<Row>& l); void dDiag();
  // coverage and the place for a repeater (AppSurvey.cpp)
  struct CovPoint { Pt p; uint8_t q; }; std::vector<CovPoint> _cov; int _cov_n = 0, _cov_yes = 0; bool _cov_on = false, _cov_any = false, _cov_heard = false, _cov_bad = false; uint32_t _cov_ask = 0, _cov_last = 0, _cov_flush = 0; int _cov_rx = -128, _cov_rx_snr = 0; Pt _cov_at{}, _cov_rx_at{}; Fix _cov_fix; std::string _cov_text;
  void covStart(bool on); void covFlush(); void covLine(const Fix& f, int status, const char* who, int rssi, int snr4); void covTick(uint32_t ms); void covPacket(const Packet& p); void covAgain(); void covDraw(int w, int h); void dCover();
  struct SiteRec { char name[28] = {0}; double lat = 0, lon = 0; uint8_t ant = 3, known = 0, sight = 0, heard = 0; int16_t over = 0; int8_t snr4 = 0; };   // known: 1 the ground, 2 who hears me there; saved as is
  std::vector<SiteRec> _sites; SiteRec _goal_site; bool _sites_read = false, _site_goal = false, _prof_ok = false, _prof_got = false; int _site = 0; uint32_t _site_ask = 0; Profile _prof;
  void sitesLoad(); void sitesSave(); bool siteLook(const SiteRec& a, Profile& p); std::string siteSays(const SiteRec& a, bool brief); void sitesJudge(); void siteTake(int arg); bool siteHere(); static void siteSeen(SiteRec& s, const Profile& p); bool _site_here = false; uint32_t _site_look = 0; void siteTick(uint32_t ms); void dMount(); void dPickSite(); void dProfile(); bool surveyAct(Act a, int arg);
  void savedLoad();
  bool isRoom(const ConvKey& k) const { return k.kind == 'd' && _h.room(k) != 0; }
  bool byName(const ConvKey& k) const { return k.kind == 'c' || isRoom(k); }   // "name: text"
  // the open chat: the first new message has a line above it
  uint32_t _new_id = 0; bool _new_jump = false;
  // typing: how many bytes stand after the cursor, and where the shown part of the text begins
  size_t _after = 0, _ks = 0, _pre = 0; uint32_t _ks_at = 0; uint32_t _re = 0; std::vector<std::pair<size_t, size_t>> _kl; int _ky0 = 0;   // _pre: how much of it was put there for a reply to _re; _kl: the drawn lines
  size_t cur() { if (_after > _text.size()) _after = _text.size(); return _text.size() - _after; }
  void cursorAt(int x, int y); int keysText(int right, int bottom, bool low);
  std::string quote(const Msg& m) const;
  AirDay _day; uint32_t _day_at = 0;
  Screen _torch_back = S_HOME, _qr_back = S_CONTACT; uint32_t _lit_at = 0; std::vector<uint8_t> _qr; int _qr_n = 0; std::string _qr_t; bool _slot_del = false; int _slot = 0;
  void openQr(const ConvKey& k, Screen back); void dTorch(); void dQr(); void dSlots(); void dDay(int top, int bottom);
  static constexpr int BARS = 48;
  TalkPhase _tk = TK_IDLE;
  ConvKey _tk_to{};                          // kind 0 = not chosen yet
  char _tk_who[33] = {0}, _tk_note[128] = {0};
  uint8_t _bars[BARS] = {0};                 // the wave, the newest last
  bool _voice = false;                       // turned on by hand in the menu; off again after a restart
  uint32_t _tk_max = 30000, _tk_at = 0, _tk_back_at = 0;      // the phase began; when to leave after somebody called
  Screen _tk_back = S_MORE;
  bool _tk_touch = false, _tk_pick = false, _tk_auto = false;  // _tk_auto: the screen came up by itself for a call. The button on the screen is held; Chats opened to choose whom to talk to
  void talkOpen(Screen back);
  void talkDown();
  void talkBack();
  char _sug[3][32];
  char _toast[168]; uint32_t _toast_until = 0; int _foot = 0;   // how much stands at the bottom: a toast goes above it
  Tone _tk_tone = TONE_PLAIN;
  void edgeKey(int x); void danger(int x, int y, int w, int h, const char* t, Act a, int arg); bool _q_bad = false;
  void foot(int h) { if (h > _foot) _foot = h; }
  void beep(int kind) { if (!set.mute) _h.beep(kind); }
  static const char* plus(int v) { return v > 0 ? "+" : ""; }

  // the Wake button
  static constexpr uint32_t WAKE_SHORT_MS = 400, WAKE_HOLD_MS = 2000;
  uint32_t _wk_at = 0, _dark_at = 0; bool _wk_lit = false, _wk_done = false;   // it is held since; when the screen went dark without locking
  void dim(); void unlock(); void holdWake(); void dHold(); void userDo();
  uint32_t _gps_tap = 0;                     // the last press of the GPS tile
  bool _map_move = false;                    // the small map follows the finger, after a press of User
  bool _emo = false; int _emo_page = 0;      // the keyboard shows emoji
  bool emoOk() const { return _edit == E_MSG || _edit == E_READY || _edit == E_NAME; }
  uint8_t _grp = 0; bool _grp_map = false;   // the open group of settings; opened from the map
  int8_t _lang_was = -1;                     // the keyboard's language before a key or a password was typed
  Edit _edit = E_MSG; Screen _edit_back = S_SETTINGS;   // the keyboard writes something else than a message
  std::string _new_channel;                  // its name, while the key is typed
  Radio _rs;                                 // radio settings not saved yet
  ConvKey _who{}; Screen _who_back = S_PEOPLE; bool _show_key = false;   // the contact or channel on its own screen
  std::string _q; Do _q_do = D_NONE; Screen _q_back = S_MORE; const char* _q_yes = "";
  std::vector<Person> _found;
  uint32_t _msg = 0;                         // the message on its own screen
  int _ans = 0;                              // the ready answer being changed
  std::string _fwd;                          // a text on its way to somebody else
  std::vector<Hidden> _hid;
  std::string _tel; ConvKey _tel_of{};       // what a contact told about itself
  // the link to somebody, measured again and again
  struct Beat { int8_t out4, back4; bool ok; };
  std::vector<Beat> _beats; Probe _probe{}; bool _pr_on = false, _pr_wait = false; uint8_t _pr_every = 1; uint32_t _pr_next = 0; int _pr_sent = 0, _pr_ok = 0;
  // the air
  static constexpr int LEVELS = 100, FREQS = 32, PACKETS = 40;
  uint8_t _air = 0;                          // 0 signal, 1 frequencies, 2 packets
  int8_t _lev[LEVELS] = {0}, _fq[FREQS] = {0}, _fq_top[FREQS] = {0};
  uint8_t _fq_i = 0; uint32_t _lev_at = 0, _fq_at = 0, _fq_until = 0;
  std::vector<Packet> _pk;                   // the newest last
  // the repeater being managed
  static constexpr int REP_ITEMS = 11;
  enum RepJob : uint8_t { RJ_CLI, RJ_GET, RJ_SET, RJ_NEAR, RJ_DO, RJ_UP_ON, RJ_KEEP, RJ_PUT, RJ_DIAG };
  ConvKey _rk{}; bool _rin = false, _radm = false, _rst_ok = false; RepStats _rst{}; RepWait _rw = RW_NONE; RepJob _rj = RJ_CLI; uint32_t _rw_at = 0; Screen _rk_back = S_REPS;
  std::string _rv[REP_ITEMS]; uint8_t _rvs[REP_ITEMS] = {0}; int _ri = 0; bool _rload = false; std::string _rnew;
  std::vector<std::string> _rlog, _rnear; uint32_t _rnear_at = 0;
  void repOpen(const ConvKey& k, Screen back); void repLogin(const char* pw); bool repSend(const std::string& cmd, RepJob j, int item = 0); void repNext(); void repItem(int i); bool repWait();
  void repEdit(std::string& title, std::string& hint) const; bool repSet(const std::string& s); void repSave();
  // new firmware for it (AppUpdate.cpp)
  enum UpSeen : uint8_t { US_NONE, US_ASKED, US_OK, US_SILENT, US_CANNOT };
  UpInfo _ui; UpSeen _us = US_NONE; ConvKey _us_of{}; int _udbm = 0; UpPackage _up{}; UpWant _uw; UpFrom _ufrom = UF_WIFI; bool _uget = false, _uauto = true; int _uget_now = 0, _uch = 0; const char* _uget_note = "";
  std::vector<UpPackage> _ukept; std::vector<std::string> _uvers, _ulab; std::vector<WifiNet> _nets; bool _nets_ok = false, _net_hidden = false; std::string _net; uint32_t _nets_at = 0; int _wf_was = 0; Screen _nets_back = S_UP; uint8_t _uphase = 0; Screen _upb = S_REP;
  bool _cfg_on = false, _cfg_put = false; int _cfg_i = 0, _cfg_miss = 0, _cfg_good = 0; std::string _cfg; std::vector<std::string> _cfg_l;
  void upOpen(); void upTick(uint32_t ms); void upFetch(UpFrom f, const char* tag, bool list); void upPick(const UpPackage& p); void upGo(); void upBegin(); void upList();
  void cfgStart(bool put); void cfgNext(); void cfgAnswer(const char* text); void cfgEnd(); std::string cfgDate() const;
  bool upAct(Act a, int arg); bool upDo(Do d); bool upBusy(); void bar(int y, int k); std::string channelName(int i) const; std::string minutes(uint32_t s) const; std::string upLink() const;
  void dUp(); void dUpGet(); void dUpAsk(); void dUpChannel(); void dUpRun(); void dUpKept(); void dUpVers(); void dUpCfg(); void dWifi();
  std::string span(uint32_t secs) const;
  const char* answer(int i) const;
  bool quietNow();
  void tools(uint32_t ms);
  void dMsg(); void dHidden(); void dAnswers(); void dRange(); void dAir(); void dReps(); void dRep(); void dRepSet(); void dRepCli(); void dRepNear();
  // the map
  enum MapMode : uint8_t { MM_LOOK, MM_PLACE, MM_WAY, MM_NAV };
  MapView _view; int _holes = 0; uint32_t _holes_at = 0; Router _router; Pt _mc{}, _pan0{}; int _mz = 7, _map_w = 320, _map_h = 192; MapMode _mm = MM_LOOK; bool _map_set = false, _map_tall = false, _follow = false, _panned = false;
  Place _sel, _keep, _goal; const Place& goal() const { return _nav ? _goal : _sel; } std::vector<Saved> _saved; bool _saved_read = false; std::vector<Place> _places; const char* _places_t = ""; Screen _fwd_back = S_CHAT, _info_back = S_TRACKS, _maps_back = S_TRACKS;
  Fix _fix; Pt _me{}, _head_at{}; bool _me_ok = false; int _head = -1; uint32_t _head_ms = 0, _fix_ms = 0;
  Way _way; Mode _mode = M_FOOT; bool _way_ok = false, _nav = false, _back_way = false, _tail = false; Mode _tail_of = M_FOOT;   // _tail: past the end of the roads, straight to the place
  size_t _nav_i = 0, _nav_turn = 0, _told = 0; float _nav_m = 0, _re_off = 0, _off = 0, _left = 0; uint32_t _off_at = 0;
  std::vector<WayPoint> _track, _shown; float _track_m = 0; bool _rec = false, _rec_card = false; uint32_t _track_ms = 0; std::vector<std::string> _files; int _ask_track = 0;
  // the map under the bottom bar is bare; the whole one has buttons that go away by themselves
  bool _full = false, _map_lock = false, _ui_was = false, _ui_tap = false; uint32_t _ui_at = 0;
  bool mapUi() const; void showUi() { _ui_at = stamp(); _dirty = true; }
  uint32_t mapOff() const { return set.map_off[0] | set.map_off[1] << 8 | set.map_off[2] << 16 | (uint32_t)set.map_off[3] << 24; }
  bool left(int bit) const { return mapOff() >> bit & 1; }
  // while navigating: which parts of the way were walked (metres from its beginning), and where we really went; m of a point: 1 = off the way
  std::vector<std::pair<uint32_t, uint32_t>> _done; std::vector<WayPoint> _gone;
  bool _was_off = false; float _nav_seen = 0; void goneStep(bool off, float at); void keepDone(); Pt wayAt(uint32_t m) const; void drawWay();
  // the map made for Garmin: opened when it is first needed, after a word about it was drawn
  std::vector<std::string> _maps; GarminMap* _gm_was = nullptr; uint32_t _gm_card = 0, _gm_seen = 0; uint8_t _gm_open = 0; bool _gm_hand = false, _listing = false;   // _gm_open: 1 to be opened, 2 told so on the screen
  void garminTick(); bool garminUse(const char* name); void wayStart(bool ours); void dMaps(); std::string mapName(const std::string& file) const;
  void mapOpen(); void mapShow(const Place& p, int zoom); void zoom(int d); void panTo(int x, int y); void mapTap(int x, int y); bool fixNow(); void mapTick(uint32_t ms);
  void wayAsk(Mode m); void wayFit(); void wayReady(); void navBegin(); void navEnd(); void navStep(); void navTail(); void navBanner(int y);
  void trackPoint(); void trackStart(); void trackStop(); void wayBack(std::vector<WayPoint> t, bool turn); bool readGpx(const char* name, std::vector<WayPoint>& out);
  void line(const std::vector<WayPoint>& p, uint16_t c, float width, uint16_t edge, size_t from = 0, size_t to = (size_t)-1, const Pt* first = nullptr, const Pt* last = nullptr); void square(int x, int y, Icon ic, Act a, int arg, const char* label, bool on = false, bool lit = false);
  void dFind(); void dPlaces(); void dTracks(); void dWhere(); void dMapInfo(); const char* noMapWhy(); void nearby(int cat); bool findName(const char* s); void savePlaces(); void keepNamed(const std::string& s);
  void mapSend(const Place& p); void mapKeep(const Place& p); bool mapAct(Act a, int arg); bool mapDo(Do d);
  std::string metres(float m) const; std::string toThere(Pt p) const; bool _ticks = false; void ticker(const Font& f, int x, int y, const char* s, uint16_t c, int w); std::string shortSide(const Font& f, std::string s, int w) const; std::string hours(uint32_t s) const;
  uint8_t _range = 0; int _graph_x = -1;     // the battery graph: 24 h, 3 days, 7 days; the finger on it
  Theme _themes[2]; int _theme_color = -1; bool _night = false;   // _night: the colour screen chooses the one for the night
  int nightColor() const { return set.night_color ? set.night_color - 1 : set.color; }
  uint32_t _lev_n = 0;                       // levels read so far
  // AppDevice.cpp: the check of the hardware, versions, copies, the code, where I am and SOS
  static constexpr int SPOTS = 5;
  Health _hw_ok; uint32_t _health_at = 0, _sky_at = 0, _sky_open = 0; Screen _sky_back = S_WHERE; uint8_t _t_sound = 0, _t_touch = 0, _t_keys = 0; int _echo = 0;   // 0 not tried, 1 good, 2 bad; the keys: bits
  uint8_t _spots = 0; int _fx = -1, _fy = -1;     // the touch targets hit; the finger
  Versions _ver; std::vector<std::string> _copies; int _copy = 0; std::vector<Crash> _crash;
  std::string _own_row; WebState _web; uint32_t _web_at = 0; Screen _web_back = S_MAPS, _get_back = S_MAPS;
  std::vector<ReadyMap> _ready; bool _ready_ok = false, _getting = false, _get_new = false; int _get_now = 0; const char* _get_note = ""; std::string _get_name;
  int _usb_st = 0; void dUsb();
  void webTick(uint32_t ms); void openWeb(); void openGetMap(); void dWeb(); void dGetMap();
  bool _job_on = false; Job _job = J_UPDATE; int _job_now = 0; const char* _job_note = "";
  char _ck[13] = {0}; int _ck_at = 0; Screen _clock_back = S_GROUP;   // day, month, year, hour, minute as they are typed
  uint32_t _empty_at = 0, _empty_look = 0, _empty_later = 0; int _empty_n = 0; Screen _job_back = S_COPY;   // _empty_at: it switches itself off soon
  bool _need_pin = false; uint8_t _pin_step = 0; bool _er_chats = true; void dErase(); std::string _pin; Screen _after_pin = S_HOME; uint32_t _pin_until = 0, _pin_wait = 0;   // _pin_step: 0 opens, 1 a new one, 2 turns it off, 3 erases the device
  uint8_t _pick_for = 0;                     // Chats opened to choose: 0 whom to talk to, 1 who sees where I am, 2 who gets the SOS, 3 the channel for it when there is nobody
  // an SOS of somebody else, over everything until it is confirmed
  struct Alarm { ConvKey from; std::string who, text; uint32_t ts, since, at, ring; bool quiet, done, dark; };   // since: rings from then, at: the last message; done: confirmed, kept so that the next messages do not ring anew; dark: it lit the screen itself, perhaps in a pocket
  std::vector<Alarm> _alarms; uint32_t _al_down = 0;
  Alarm* alarm(); bool alarmNew(const ConvKey& from, const std::string& who, const std::string& text, uint32_t ts); void alarmTick(uint32_t ms); void dAlarm(const Alarm& a);
  ConvKey sosTo();                           // the one it goes to now
  uint8_t _presses = 0; uint32_t _press_at = 0; bool _from_test = false; Screen _test_back = S_MENU; uint32_t _sos_at = 0, _sos_next = 0, _sos_last = 0, _share_next = 0; int _sos_n = 0, _sos_got = 0, _share_n = 0; uint32_t _sos_ids[4] = {}, _auto_id = 0; ConvKey _home_to{}; bool _gps_mine = false, _sos_fresh = false;
  std::string _sp_who; uint32_t _sp_ts = 0;  // whose voice was the last one
  void device(uint32_t ms); bool devAct(Act a, int arg); bool devDo(Do d); void devOpen(Screen s); void picked(const ConvKey& k); void pickBack();
  void dTest(); void dTestSound(); void dTestTouch(); void dTestKeys(); void dVersion(); void dJob(); void dCopy(); void dCrash(); void dPin(); void pad(int top); void dClock(); void clockOpen(); void clockDone(); void dEmpty(); void dSky(); void dShare(); void dSos();
  void pinHash(const std::string& s, const uint8_t salt[8], uint8_t out[8]) const; void pinDone(); void pinWait();
  void jobRun(Job j, const char* pw, const char* file); std::string whoIs(const ConvKey& k) const; bool whereText(std::string& out, std::string* old = nullptr); void sosAsk(); bool sosOn() const { return set.sos || _sos_at; } void sosEnd(); void shareStop();
  bool autoSend(const ConvKey& to, const std::string& s); void gpsNeed();
  const Theme& theme(bool dark);
  void rows(int top, const std::vector<Row>& r, int bot = 0);
  void startEdit(Edit e, const char* text, Screen back);
  void endEdit();
  void ask(const std::string& q, const char* yes, Do d);
  void doIt(Do d);
  void openInfo(const ConvKey& k, Screen back);
  size_t limit() const;
  std::string num(const char* f, double v) const;      // with the language's decimal sign
  void dGroup(); void dRadio(); void dColor(); void dContact(); void dFound(); void dAsk();

  bool tall() const { return _c->h() > _c->w(); }
  void hit(int x, int y, int w, int h, Act a, int arg = 0, const char* label = nullptr);
  bool pressed(Act a, int arg) const;
  void act(Act a, int arg);
  void slide(int x);
  void wake();
  void lock();
  void sendText(const ConvKey& to, const std::string& s);
  void ready(const ConvKey& to, const char* s);
  void toast(const char* s);
  void suggest();
  int homeConv() const;
  const Msg& homeMsg(const Conv& c) const;

  int strip();
  void nav(Screen cur);
  int header(const char* title, const char* sub, const char* right = nullptr, Act a = A_NONE, int arg = 0, int pad = 0);
  void contour();
  void button(int x, int y, int w, int h, const char* t, Act a, int arg, bool main, const Font& f = F16B);
  uint32_t stamp() const { return _ms ? _ms : 1; }
  int ease(uint32_t at, uint32_t dur);       // 0..1000, quick at first; 1000 = over
  void loadPeople();
  bool slideScreens();
  bool _late = false;                        // what the open screen shows is still to be read from the card: after the slide
  void readLate();
  void search();
  void dNear(); void dTalk();
  uint32_t offAfter() const;
  void timer(int x, int y, int w, uint32_t left, uint32_t all, uint16_t c, uint16_t track);
  uint8_t _fit_scr = 0xFF, _fit = 0; bool _over = false; int _btop = 0;    // the screen that is too full for the chosen letters, and those with which it is not
  int undoBar(int x, int y, int w, int h = 48);
  void dHome(); void dChats(); void dPeople(); void dMap(); void dMore(); void dChat(); void dKeys(); void dEmoji(int ky, int kh); void dReady(); void dQuick();
  void dSettings(); void dLock(); void dBattery();
  void scrollArea(int top, int bottom, int content);
  std::string when(uint32_t ts, bool with_time) const;
  std::string ago(uint32_t ts) const;
  std::string distance(float lat, float lon, std::string* dir) const;
};

bool findCoords(const char* s, double& lat, double& lon);   // a place written in a message
// sunrise and sunset in minutes UTC of that day; false = polar day or night
struct Ymd { int y, m, d, wd; };
Ymd ymd(uint32_t local);           // local seconds since 1970
bool sunTimes(uint32_t utc, float lat, float lon, int& rise, int& set);
// A quote before an answer: "@[name] > first words\n", to a person without the name. Anybody can read it in any app.
struct Quote { const char *who = nullptr, *text = nullptr; int who_n = 0, text_n = 0; const char* rest = nullptr; };   // rest null = there is none
Quote quoteOf(const char* t);
std::string noQuote(const std::string& t);          // only what was answered; "name: " of a channel stays
void plainReaction(std::string& t, bool channel);   // reactions of MeshCore Open and MeshCore One become a sign people can read

}  // namespace l2
