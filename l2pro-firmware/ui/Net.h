// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Wi-Fi: only while it looks for networks or brings something. A task of its own does the work, so that the screen and
// the mesh go on. What it brings: the firmware a repeater runs and the new one from our releases on GitHub, made here into
// the small difference that goes over LoRa.
#include <Arduino.h>
#include <WiFiClient.h>
#include <atomic>
#include <esp_http_client.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <mutex>
#include <string>
#include <vector>
#include "../core/App.h"
#include "../core/Orbits.h"
#include "../core/UpSource.h"

class Card;
bool onTrial();                                          // UIDevice.cpp: the version that runs is not confirmed yet
const char* versionIn(const esp_partition_t* p, char version[24]);   // null = one of ours

class Net {
  struct Known { char name[33]; char pw[64]; };         // in the device's own flash
  static constexpr int KNOWN_MAX = 8;
  enum Job : uint8_t { J_NONE, J_SCAN, J_FETCH, J_SERVE, J_MAPS, J_MAP, J_SATS, J_TAK };
  Known _known[KNOWN_MAX]; uint8_t _veil[KNOWN_MAX] = {};                 // 1 = it hides its name: it is called by name when some hidden one is near
  // the task works with its own copies; the results are read after _runs is false again
  uint8_t _tv[KNOWN_MAX] = {}; bool _veiled = false;                       // the task's copy; a network without a name was heard
  Known _tk[KNOWN_MAX];
  l2::UpWant _want, _next_want;
  Job _job = J_NONE, _next = J_NONE;
  std::atomic<bool> _runs{false}, _stop{false};
  std::atomic<int> _now{0};
  std::atomic<const char*> _note{""};
  std::vector<l2::WifiNet> _heard; bool _looked = false;
  std::vector<std::string> _tags;
  uint8_t* _file = nullptr; size_t _file_size = 0;
  int _st = 0;

  static void task(void* self);
  void scan();
  bool join();
  void fetch();
  bool get(const char* url, uint8_t*& to, uint32_t& size, uint32_t max, int from, int until);
  bool image(const std::string& tag, const l2::ReleaseFile& f, uint8_t*& to, int from, int until);
  void end(int st, const char* note) { _note = note; _now = st; }
  void begin(Job j);
  int follow(esp_http_client_handle_t h, int64_t& len);

  // NetFiles.cpp
  static constexpr const char* NO_INTERNET = "Няма интернет в тази мрежа";
  Card* _card = nullptr;
  std::mutex _mx; l2::WebState _ws; l2::WebGate _gate; bool _en = false;
  std::string _done_part, _ota_part; esp_ota_handle_t _ota = 0; bool _ota_on = false; uint32_t _ota_have = 0;
  std::vector<l2::ReadyMap> _ready; l2::ReadyMap _want_map; int _mst = 0; bool _whole = false;
  std::atomic<int> _hand{0}; std::string _hand_part, _hand_name; l2::WebKind _hand_kind = l2::WK_NONE;     // 1 = a whole file waits for loop(), 4 = loop() works on it, 2 = it is in its place, 3 = it is not
  const char* busyWith() const;
  void serve();
  bool answer(WiFiClient& c);
  struct Ticket { std::string id, path; }; Ticket _tickets[8]; int _ticket = 0;      // a file on its way out: whoever had the code asked for it
  bool give(WiFiClient& c, const l2::WebAsk& q);
  void tell(int st, const char* note = "");
  void listMaps();
  void bring();
  bool pull(const char* url, int f, uint32_t& got, uint32_t size, mbedtls_sha256_context& sha, uint8_t* buf);
  bool handOver(const std::string& part, const std::string& name, l2::WebKind kind);
  void save();

  // where the satellites are
  l2::Orbits* _orb = nullptr; uint32_t _orb_utc = 0, _date = 0; int _ost = 0;      // _date: what time it is there
  void satellites();
  // events for TAK: the only one that runs for long, so it gives way to all the others
  std::vector<std::string> _cots; bool _cots_new = false; std::atomic<int> _tst{0}; std::atomic<const char*> _tnote{""}; uint32_t _free_at = 0, _tak_again = 0;
  void tak();

  static esp_err_t heard(esp_http_client_event_t* e);

public:
  void load(Card* card);
  bool brings() const { return (_next > J_SCAN && _next != J_TAK) || (_runs && _job > J_SCAN && _job != J_TAK); }
  const char* webStart(bool english);
  void webStop();
  void web(l2::WebState& s);
  const char* mapsLook();
  bool mapsReady(std::vector<l2::ReadyMap>& out);
  const char* mapGet(const l2::ReadyMap& m);
  int mapGetting(const char*& note);
  void mapStop();
  bool handed(std::string& part, std::string& name, l2::WebKind& kind);
  const char* satLook(uint32_t utc);                    // utc: our clock, 0 = not set
  int satState(const char*& note);                      // as mapGetting(); 1001 once
  const l2::Orbits* satGot() const { return _orb; }     // then: until the next satLook(); its .got is the time from there
  void taken(bool ok) { _hand = ok ? 2 : 3; }
  void loop();
  bool busy() const { return (_runs && _job != J_TAK) || (_next != J_NONE && _next != J_TAK); }
  bool on() const { return _runs || _next != J_NONE; }       // TAK too
  void takSend(const std::vector<std::string>& events);
  void takStop();
  int takState(const char*& note) const { note = _tnote; return _tst; }
  bool waits() const { return !_runs && _next != J_NONE; }
  void halt() { _next = J_NONE; if (_runs) _stop = true; }   // whatever it does
  void look();                                          // for networks
  bool nets(std::vector<l2::WifiNet>& out) const;       // false = it still looks
  void add(const char* name, const char* pw, bool hidden);
  void forget(const char* name);
  const char* start(const l2::UpWant& w);
  void stop();
  int state(const char*& note) const;                   // as Host::upFetching(), only that 1001 comes with something to take()
  uint8_t* take(size_t& size);                          // the package; for heap_caps_free()
  const std::vector<std::string>& tags() const { return _tags; }
};
