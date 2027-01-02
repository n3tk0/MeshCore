// SPDX-License-Identifier: GPL-3.0-only
// The third part of UITask: power, the watchdog and what it caught, the check of the hardware, updates and copies.
#include <target.h>
#include "UITask.h"
#include <SPIFFS.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <dirent.h>
#include <esp_chip_info.h>
#include <esp_core_dump.h>
#include <esp_flash.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_task_wdt.h>
#include <math.h>
#include <mbedtls/pkcs5.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../MyMesh.h"
#include <helpers/esp32/SerialBLEInterface.h>
#include "../core/Backup.h"
#include "Version.h"

extern MyMesh the_mesh;
extern SerialBLEInterface bluetooth_interface;   // of main.cpp
using namespace l2;

fs::FS* messageFs();        // UITask.cpp; null = it did not start
void messageFsDone();       // closes what it keeps open
bool flashWrite(const char* path, const uint8_t* d, size_t n, bool add);   // the same
void spareFinish();         // UISpare.cpp: the spare copy is brought up to date
void spareClear();
bool wipeMark(bool chats); bool wipe(bool chats, void (*step)(void*, int), void* of);
void messageFsEnd();

static constexpr const char* CRASH_FILE = "/l2crash";
static constexpr const char* PLACE_FILE = "/l2gps";
static constexpr const char* ORBITS_FILE = "/l2orbits";
static constexpr const char* SETTINGS_FILE = "/l2ui";
static constexpr const char ROOT[] = "/sdcard/";
static constexpr uint32_t STUCK_S = 30, TRIAL_MS = 60000, SLOW_MHZ = FAST_MHZ / 2;   // the P4 runs only whole parts of its PLL: 360/180/90 or, from revision 3, 400/200/100

namespace l2 {
void backupKey(const char* password, const uint8_t salt[16], uint32_t rounds, uint8_t out[48]) {
  mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const uint8_t*)password, strlen(password), salt, 16, rounds, 48, out);
}
}

// ---------------------------------------------------------------- versions

// In the image right after esp_app_desc_t, so it can be read from a file or from the other slot: 32 bytes of headers + 256.
// The two builds (ESP32-P4 before revision 3, and from it on) carry different marks: PlatformIO leaves the revisions in the image
// header open (0..65535), so the header alone does not tell them apart.
#ifdef CONFIG_ESP32P4_SELECTS_REV_LESS_V3
#define OUR_MARK "TDP4FW"
#else
#define OUR_MARK "TDP4R3"
#endif
struct AppMark { char mark[8]; uint32_t number; char version[24]; };
static constexpr uint32_t MARK_AT = 288;
extern "C" const AppMark l2pro_mark __attribute__((section(".rodata_custom_desc"), used)) = {OUR_MARK, L2PRO_NUMBER, L2PRO_VERSION ", " L2PRO_DATE};

// The new version is confirmed by loopDevice() and not by Arduino before setup(): when it cannot run, the bootloader starts the old one.
extern "C" bool verifyRollbackLater() { return true; }

// An image for an ESP32-P4, and for this revision if the header says one (min/max_chip_rev_full at 15 and 17)
static bool chipFits(const uint8_t* h) {
  esp_chip_info_t c; esp_chip_info(&c);
  uint16_t lo = h[15] | h[16] << 8, hi = h[17] | h[18] << 8;
  return h[0] == 0xE9 && (h[12] | h[13] << 8) == 18 && c.revision >= lo && (!hi || hi == 0xFFFF || c.revision <= hi);   // 0 and FFFF: no upper limit (as the bootloader reads it)
}
static bool goodMark(const AppMark& m) { return !memcmp(m.mark, OUR_MARK "\0", 8) && memchr(m.version, 0, sizeof(m.version)); }
// the first piece of an image that comes over Wi-Fi
bool imageFits(const uint8_t* d, size_t n) {
  AppMark m;
  if (n < MARK_AT + sizeof(m) || !chipFits(d)) return false;
  memcpy(&m, d + MARK_AT, sizeof(m));
  return goodMark(m);
}
bool onTrial() { esp_ota_img_states_t s; return esp_ota_get_state_partition(esp_ota_get_running_partition(), &s) == ESP_OK && s == ESP_OTA_IMG_PENDING_VERIFY; }
static const char* cardMark(FILE* f, AppMark& m) {   // null = a version of ours
  uint8_t h[24];
  if (fread(h, 1, sizeof(h), f) != sizeof(h) || !chipFits(h) || fseek(f, MARK_AT, SEEK_SET) || fread(&m, 1, sizeof(m), f) != sizeof(m) || !goodMark(m)) return "не е за T-Display P4";
  return nullptr;
}
const char* versionIn(const esp_partition_t* p, char version[24]) {
  AppMark m;
  if (!p || esp_partition_read(p, MARK_AT, &m, sizeof(m)) != ESP_OK || !goodMark(m)) return "Не е версия за T-Display P4";
  memcpy(version, m.version, 24);
  return nullptr;
}
void UITask::versions(Versions& v) {
  snprintf(v.now, sizeof(v.now), "%s", l2pro_mark.version);
  v.trial = onTrial();
  AppMark m;
  if (_card.in()) if (FILE* f = fopen("/sdcard/tdisplay-p4.bin", "rb")) {
    v.why = cardMark(f, m);
    fclose(f);
    if (!v.why) { snprintf(v.card, sizeof(v.card), "%s", m.version); v.same = !memcmp(&m, &l2pro_mark, sizeof(m)); }
  }
  const esp_partition_t* p = esp_ota_get_next_update_partition(nullptr);   // there are two: the other one
  esp_app_desc_t d; esp_ota_img_states_t s;
  if (!p || esp_ota_get_partition_description(p, &d) != ESP_OK) return;
  if (esp_ota_get_state_partition(p, &s) == ESP_OK && (s == ESP_OTA_IMG_ABORTED || s == ESP_OTA_IMG_INVALID)) return;   // it did not start last time
  v.back = true;
  if (esp_partition_read(p, MARK_AT, &m, sizeof(m)) == ESP_OK && goodMark(m)) snprintf(v.old, sizeof(v.old), "%s", m.version);
}
const char* UITask::oldVersion() {
  if (onTrial()) return "Изчакай проверката";
  if (esp_ota_set_boot_partition(esp_ota_get_next_update_partition(nullptr)) != ESP_OK) return "Предишната версия я няма";   // it checks the whole of it
  restartSoon();
  return nullptr;
}

// ---------------------------------------------------------------- what broke

// Survives a restart, not a loss of power. Written every second.
struct Crumb { uint32_t magic, up_s, epoch, trying; uint8_t screen, napping, no_nap, bt_nap; char version[12]; };   // bt_nap: the trial setting is in use
static RTC_NOINIT_ATTR Crumb crumb;
static constexpr uint32_t CRUMB = 0x4C325044;

void UITask::beginDevice() {
  memset(_crashes, 0, sizeof(_crashes));
  int n = the_mesh.loadUIFile(CRASH_FILE, (uint8_t*)_crashes, sizeof(_crashes));
  if (n < 0 || n % sizeof(Crash)) memset(_crashes, 0, sizeof(_crashes));
  for (auto& c : _crashes) { c.task[sizeof(c.task) - 1] = 0; c.version[sizeof(c.version) - 1] = 0; }
  if (the_mesh.loadUIFile(PLACE_FILE, (uint8_t*)&_place, sizeof(_place)) != (int)sizeof(_place) || !(fabs(_place.lat) <= 90 && fabs(_place.lon) <= 180)) _place = Place();
  static UITask* self; self = this;
  gps_hint = [](uint8_t* out) { return self->gpsHint(out); };
  _orbits = (Orbits*)heap_caps_malloc(sizeof(Orbits), MALLOC_CAP_SPIRAM);
  if (_orbits && the_mesh.loadUIFile(ORBITS_FILE, (uint8_t*)_orbits, sizeof(Orbits)) != (int)sizeof(Orbits)) new (_orbits) Orbits();
  gps_orbit = [](int& i, uint8_t* out) { return self->_orbits ? self->_orbits->next(i, self->now(), out) : 0; };
  bool known = crumb.magic == CRUMB;
  uint8_t why = 0;
  switch (P4Board::resetReason()) {
    case ESP_RST_PANIC: why = 1; break;
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: why = 2; break;
    case ESP_RST_BROWNOUT: why = 3; break;
    default: break;
  }
  if (why) {
    memmove(_crashes + 1, _crashes, sizeof(_crashes) - sizeof(_crashes[0]));
    Crash& c = _crashes[0]; c = Crash{};
    c.why = why;
    if (known) { c.ts = crumb.epoch; c.up_s = crumb.up_s; c.screen = crumb.screen; memcpy(c.version, crumb.version, sizeof(c.version)); c.version[sizeof(c.version) - 1] = 0; }
    auto* s = why < 3 ? (esp_core_dump_summary_t*)malloc(sizeof(esp_core_dump_summary_t)) : nullptr;
    if (s && esp_core_dump_get_summary(s) == ESP_OK) { c.pc = s->exc_pc; snprintf(c.task, sizeof(c.task), "%.13s", s->exc_task); }
    free(s);
    the_mesh.saveUIFile(CRASH_FILE, (const uint8_t*)_crashes, sizeof(_crashes));
    Serial.printf("restarted by itself: %d, task %s, pc %08x\n", why, c.task, (unsigned)c.pc);
  }
  _say = known && crumb.trying && crumb.trying != L2PRO_NUMBER ? "Новата версия не тръгна, върнах старата" : why == 1 || why == 2 ? "Рестартирах се сам, виж Сривове" : nullptr;
  // The device restarted out of its light sleep: better a bit more current than that again. Until the power goes or a new version comes.
  bool same = known && !strncmp(crumb.version, L2PRO_VERSION, sizeof(crumb.version));
  uint8_t no_nap = same && (crumb.no_nap || (crumb.napping && (why == 1 || why == 2)));
  if (no_nap && !crumb.no_nap) _say = "Спрях дълбокия сън, той ме рестартира";
  _bt_trial_bad = same && crumb.bt_nap && !no_nap && (why == 1 || why == 2);
  memset(&crumb, 0, sizeof(crumb));
  crumb.no_nap = no_nap;
  crumb.magic = CRUMB; strcpy(crumb.version, L2PRO_VERSION);
}
int UITask::crashes(Crash* out, int max) { int n = 0; for (auto& c : _crashes) if (c.why && n < max) out[n++] = c; return n; }
const char* UITask::crashesToCard() {
  static const char* const WHY[] = {"?", "error", "stuck", "weak battery"};
  if (!_card.in()) return "Няма карта";
  FILE* f = fopen("/sdcard/tdisplay-p4-crash.txt", "w");
  if (!f) return "Не стана";
  fprintf(f, "T-Display P4, version %s\n", l2pro_mark.version);
  for (auto& c : _crashes) if (c.why) {
    char t[24] = "no clock"; time_t e = c.ts; struct tm g;
    if (c.ts) { gmtime_r(&e, &g); strftime(t, sizeof(t), "%Y-%m-%d %H:%M UTC", &g); }
    fprintf(f, "%s: %s after %u s, version %s, screen %u, task %s, pc %08x\n", t, WHY[c.why & 3], (unsigned)c.up_s, c.version, c.screen, c.task, (unsigned)c.pc);
  }
  {                                                // what a person far away can send us instead of the USB port
    Health h; health(h); uint32_t up = millis() / 1000;
    fprintf(f, "\nCheck, up %u s, clock %s\n", (unsigned)up, now() ? "set" : "not set");
    fprintf(f, "expander %d, touch %02x, speaker chip %d, microphone chip %s, slowest voice frame %u us\n", h.expander, _disp->touchAddress(), h.speaker, _audio.micName(), (unsigned)_audio.worstFrameUs());
    fprintf(f, "battery %d mV (adjusted %d/1000), noise %.0f dBm, packets %u in, %u out, %u bad\n", h.mv, _app.set.bat_adj, h.noise, (unsigned)radio_driver.getPacketsRecv(), (unsigned)radio_driver.getPacketsSent(), (unsigned)radio_driver.getPacketsRecvErrors());
    fprintf(f, "GPS on %d, talks %d, fix %d, satellites %d; card %u MB, map %d\n", h.gps_on, h.gps_talks, h.fix, h.sats, (unsigned)h.card_mb, h.map);
    fprintf(f, "GPS search %u s, sentences %u good, %u bad, %s; heard %d, strong %d:", (unsigned)((millis() - gps_sky.from()) / 1000), (unsigned)gps_sky.good, (unsigned)gps_sky.bad, gps_sky.antenna[0] ? gps_sky.antenna : "no word of the antenna", gps_sky.heard(millis()), gps_sky.heard(millis(), Sky::STRONG));
    Sat sat[Sky::MAX]; for (int i = 0, n = gps_sky.list(millis(), sat, Sky::MAX); i < n; i++) fprintf(f, " %c%d=%d", sat[i].sys, sat[i].id, sat[i].snr);
    fprintf(f, "\n");
    fprintf(f, "picture: drawn in %u us, sent in %u us at most, rotation %d\n", (unsigned)_slow_draw, (unsigned)_slow_push, _app.set.rotation & 3);
    fprintf(f, "longest pauses (screen=ms):"); for (int i = 0; i < SCREENS; i++) if (_still[i] >= 100) fprintf(f, " %d=%u", i, (unsigned)_still[i]);
    fprintf(f, "\n");
    fprintf(f, "inner memory %u free, %u at least, %u in one piece; PSRAM %u; stack %u left; light sleep %s\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)ESP.getFreePsram(), (unsigned)uxTaskGetStackHighWaterMark(nullptr), crumb.no_nap ? "stopped after a restart" : "allowed");
  }
  bool ok = !fflush(f) && !ferror(f);
  fclose(f);
  size_t at, size;   // the whole core dump too, for esp-coredump and the .elf of that version. It may hold pieces of messages.
  if (ok && esp_core_dump_image_check() == ESP_OK && esp_core_dump_image_get(&at, &size) == ESP_OK && (f = fopen("/sdcard/tdisplay-p4-core.bin", "wb"))) {
    std::vector<uint8_t> b(4096);
    for (size_t i = 0; ok && i < size; i += b.size()) { size_t k = std::min(b.size(), size - i); ok = esp_flash_read(nullptr, b.data(), at + i, k) == ESP_OK && fwrite(b.data(), 1, k, f) == k; }
    ok = !fclose(f) && ok;
  }
  return ok ? nullptr : "Не стана";
}

// ---------------------------------------------------------------- the check, the echo, the last voice

void UITask::health(Health& h) {
  P4Board* b = (P4Board*)_board;
  h = Health();
  h.expander = b->expanderOk() && b->expRead() != 0xFFFF; h.touch = _disp->hasTouch();
  h.speaker = _audio.speaker(); h.mic = _audio.present();
  h.radio = true; h.noise = radio_driver.getNoiseFloor();   // without the radio it does not start at all
  h.card = _card.in(); h.card_bad = _card.bad(); h.card_mb = _card.megabytes(); h.map = _card.map();
  h.mv = b->getBattMilliVolts();
  LocationProvider* l = _sensors->getLocationProvider();
  h.gps_on = l && _prefs->gps_enabled;
  if (h.gps_on) {
    h.gps_talks = gps_sky.talks(millis()); h.heard = gps_sky.heard(millis());
    h.fix = l->isValid(); h.sats = l->satellitesCount();
  }
}
const Sky& UITask::sky() { return gps_sky; }
void UITask::gpsRestart() { if (_prefs->gps_enabled) { _watch = GpsWatch(); _gps_say = nullptr; gpsAgain(true); } }


// Where the satellites are, over Wi-Fi: asked for with a finger, or by itself while the GPS searches with old ones.
static constexpr uint32_t ORBITS_OLD_S = 7200, ORBITS_AGAIN_MS = 1800000;
const char* UITask::satLook() {
  if (_app.set.wifi_off) return "Wi-Fi е изключен";
  const char* why = _job >= 0 ? "Не стана" : _net.satLook(now());
  if (!why) { _sat_st = 1; _sat_at = millis() | 1; }
  return why;
}
void UITask::satNews(SatNews& n) {
  n = SatNews(); n.st = _sat_st; n.note = _sat_note;
  uint32_t t = now();
  if (_orbits && t) { n.count = _orbits->count(t); n.age_s = t > _orbits->got ? t - _orbits->got : 0; }
}
void UITask::loopOrbits(uint32_t ms, bool search) {
  if (_net.on()) _net_at = ms;
  if (_sat_st == 1) {
    const char* note; int s = _net.satState(note);
    if (s == 1) return;
    _sat_st = s < 0 ? -1 : 0; _sat_note = note;
    if (s != 1001 || !_orbits || !_net.satGot()) return;
    *_orbits = *_net.satGot();
    if (!now() && _orbits->got) setClock(_orbits->got);
    the_mesh.saveUIFile(ORBITS_FILE, (const uint8_t*)_orbits, sizeof(Orbits));
    if (search) gpsFeed();
    return;
  }
  uint32_t t = now();
  if (!search || _app.set.sat_hand || _app.set.wifi_off || !_orbits || (t && t - _orbits->got < ORBITS_OLD_S) || (_sat_at && ms - _sat_at < ORBITS_AGAIN_MS)) return;
  Screen s = _app.screen();
  if (_net.busy() || ms - _net_at < 5000 || s == S_WEB || s == S_GETMAP || s == S_WIFI || hasConnection() || bluetooth_interface.hasPeer() || _bt_wake || updating() || _call_in || _talk_to.kind || _job >= 0 || _usb || _restart_at) return;
  if (satLook()) _sat_at = ms | 1;                      // no network is known: later
}

static constexpr uint32_t PLACE_KEEP_MS = 1800000;
// for a start of the module: about where we are and what time it is
int UITask::gpsHint(uint8_t* out) {
  uint32_t t = now(), age = t && _place.at && t >= _place.at ? t - _place.at : 0xFFFFFFFF;
  bool ours = _place.lat || _place.lon, set = _sensors->node_lat || _sensors->node_lon;   // the other one was perhaps set from the phone
  return gpsAid(out, ours || set, ours ? _place.lat : _sensors->node_lat, ours ? _place.lon : _sensors->node_lon, t, age);
}
void UITask::keepPlace() {
  LocationProvider* l = _sensors->getLocationProvider(); LocationProvider::LastFix f;
  if (l) f = l->getLastFix();
  if (!f.valid || f.acquiredAt == _place_at) return;
  _place_at = f.acquiredAt; _place.lat = f.latitude / 1e6; _place.lon = f.longitude / 1e6;
  uint32_t t = now(), age = l->getLastFixAge(); _place.at = t > age ? t - age : 0;
  the_mesh.saveUIFile(PLACE_FILE, (const uint8_t*)&_place, sizeof(_place));
}
void UITask::loopGps(uint32_t ms) {
  LocationProvider* l = _sensors->getLocationProvider();
  if (!l) return;
  LocationProvider::LastFix f = l->getLastFix();
  // between two places the module may be without power: as the phone set it, or on trial with a dark screen
  bool lit = _screen_on || _off_pending;
  uint32_t phone = _prefs->gps_period, want = _gps_how > 0 || (lit && _app.screen() == S_SKY) ? 0 : !_app.set.gps_sleep ? phone : lit ? 0 : std::max(phone, GpsPace::SLEEP_S);
  if (want != l->getGpsPeriod()) { l->setGpsPeriod(want); if (!want && _prefs->gps_enabled && !l->isActive()) l->begin(); }
  bool on = _prefs->gps_enabled && l->isActive();
  if (on && !gps_sky.found_ms && f.valid && (int32_t)(f.acquiredAt - gps_sky.from()) > 0) gps_sky.found_ms = f.acquiredAt - gps_sky.from();
  switch (_watch.step(ms, on, gps_sky.shorted(), gps_sky.heard(ms))) {
    case GpsWatch::RESTART: Serial.printf("gps: starts anew, %d\n", _watch.tries()); gpsAgain(_watch.tries() == GpsWatch::TRIES); break;
    case GpsWatch::TELL_SHORT: _gps_say = "GPS: антената дава късо съединение"; break;
    case GpsWatch::TELL_DEAF: _gps_say = "GPS не чува сателити, излез на открито"; break;
    default: break;
  }
  loopOrbits(ms, on && !(f.valid && l->isValid()));
  gps_sky.tries = _watch.tries(); gps_sky.gave_up = _watch.gaveUp();
  if (!on && !_prefs->gps_enabled) _gps_say = nullptr;
  if (_gps_say && _screen_on && !_app.locked() && !_app.talking() && _app.screen() != S_SKY) { _app.say(ms, _gps_say); _gps_say = nullptr; }
  if (f.valid && f.acquiredAt != _place_at && (!_place_at || ms - _place_at > PLACE_KEEP_MS) && !_app.sliding()) keepPlace();   // the first at once, then twice an hour
}
bool UITask::echo(bool on) {
  if (_echo == 1 || _echo == 2) _audio.stop();
  _echo = 0;
  if (!on) return true;
  if (_call_in || _talk_to.kind || !_audio.startMic(1, 3000, true)) { _echo = 4; return false; }
  _echo = 1;
  return true;
}
uint32_t UITask::random() { return esp_random(); }

// ---------------------------------------------------------------- power

void UITask::speed(uint32_t mhz) { if (mhz != _mhz && setCpuFrequencyMhz(mhz)) _mhz = mhz; }

// Bluetooth away: its memory comes back and light sleep becomes possible. Takes a moment.
void UITask::sleepBluetooth() {
  if (_bt_down || _bt_wake) return;
  if (isBluetoothEnabled()) disableBluetooth();
  bluetooth_interface.powerDown();
  _bt_down = true;
}
// and back, in a task of its own: half a second in which the screen must not stop. loopBluetooth() sees the end.
void UITask::wakeBluetooth() {
  if (!_bt_down || _bt_wake) return;
  _bt_nap = _app.set.bt_nap;
  bluetooth_interface.setModemSleep(_bt_nap);
  _bt_wake = 1;
  auto task = [](void* self) { ((UITask*)self)->_bt_wake = bluetooth_interface.powerUp() ? 2 : 3; vTaskDelete(nullptr); };
  if (xTaskCreatePinnedToCore(task, "bt up", 8000, this, 1, nullptr, 0) != pdPASS) _bt_wake = 3;
}
void UITask::setBluetooth(bool on) {
  _bt_hand = on;
  if (!on) { if (isBluetoothEnabled()) disableBluetooth(); return; }   // the rest of it goes when the screen is dark
  if (!_bt_down) { if (!_bt_wake) enableBluetooth(); } else wakeBluetooth();
}
void UITask::loopBluetooth(uint32_t ms) {
  int w = _bt_wake;
  if (w == 1) return;
  if (w) {
    _bt_wake = 0;
    if (w == 2) { _bt_down = false; if (!_app.set.bt_off) enableBluetooth(); }
    else {
      Serial.printf("bluetooth: did not start, %u bytes of memory\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
      if (_bt_hand) { _app.say(ms, "Рестартирам, за да го включа"); restartSoon(); }
      _bt_again = (ms + 60000) | 1;
    }
    _bt_hand = false;
  }
  if (_restart_at || _restored) return;
  BtSaver::In i;
  i.off = _app.set.bt_off; i.down = _bt_down; i.linked = hasConnection() || bluetooth_interface.hasPeer(); i.screen = _screen_on || _off_pending;
  i.busy = _net.on() || updating() || _job >= 0 || _call_in || _talk_to.kind; i.idle_min = BT_IDLE_MIN[_app.set.bt_idle];
  bool other = !_bt_down && _bt_nap != (bool)_app.set.bt_nap && !i.off && !i.linked && !i.busy;   // the trial setting changed: it starts anew with it
  if (_bt_again && (int32_t)(ms - _bt_again) >= 0) _bt_again = 0;
  switch (_bt.step(ms, i)) {
    case BtSaver::SLEEP: sleepBluetooth(); break;
    case BtSaver::WAKE: if (!_bt_again && !_deep) wakeBluetooth(); break;      // out of MeshCore's deep sleep it turns Bluetooth on itself: not while a task of ours builds it
    default: if (other) { sleepBluetooth(); wakeBluetooth(); }
  }
}

// The end of every loop(): how long may we do nothing? The radio, Bluetooth and the buttons do not need us meanwhile.
void UITask::rest(uint32_t ms) {
  bool work = _app.mapBusy() || !_app.nextFrameIn() || _job >= 0 || _restart_at || _audio.busy() || _net.busy() || _bt_wake || _usb;
  bool host = usbHost(ms), quiet = gpsQuiet(ms);    // each time: they remember what they saw
  speed(work || _off_pending || _screen_on ? FAST_MHZ : SLOW_MHZ);     // not while there is a picture: the clock of the PSRAM's bus changes with it, and the panel is fed from there all the time
  if (work || the_mesh.hasPendingWork() || the_mesh.radioOnSideChannel()) { delay(1); return; }   // the idle task must run too: the watchdog looks at it
  if (_screen_on || _off_pending) { delay(2); return; }
  bool wait = _user_down || _user_raw || _wake_down || _call_in || _rep_wait != RW_NONE || _listening || _tel_tag || updating() || _net.on();
  for (auto& o : _out) wait |= o.waiting;
  (void)host;                                       // the light sleep also with USB and Bluetooth
  if (wait || crumb.no_nap || !quiet || ms < TRIAL_MS || ms - _dark_at < 3000) { delay(hasConnection() ? 4 : 8); return; }
  crumb.napping = 1;
  nap();
  crumb.napping = 0;
}
// nothing to hear from the GPS now: it is off, or the next place is wanted later
bool UITask::gpsQuiet(uint32_t ms) {
  LocationProvider* l = _sensors->getLocationProvider();
  bool on = l && l->isActive();
  LocationProvider::LastFix f; if (on) f = l->getLastFix();
  bool listen = _pace.step(ms, on, !on || _gps_how == 2 || l->getGpsPeriod() ? 1 : GPS_STEP_S[_app.set.gps_step], f.valid, f.acquiredAt);
  return !on || (!listen && !gpsFeeding() && _pace.left(ms) > 1100);      // a nap takes up to a second
}
// Light sleep; a packet (DIO1 is on the expander, whose INT line falls) and BOOT end it at once. Also with Bluetooth
// on and with USB. Bluetooth is the C6's, but what it hands over waits until we wake: so only 100 ms while it is on.
void UITask::nap() {
  // INT low: something changed (a packet's DIO1 among them). Reading the inputs lets the line go, and the expander does not
  // say it again while DIO1 stays high: so no sleep now, loop() asks the radio first.
  if (digitalRead(PIN_EXP_INT) == LOW) { uint16_t v; ((P4Board*)_board)->expRead(v); delay(1); return; }
  if (!radio_driver.isInRecvMode() || digitalRead(PIN_USER_BTN) == LOW) { delay(2); return; }
  ((P4Board*)_board)->lightNap(_bt_down ? 1000 : hasConnection() ? 30 : 100);
}

const char* UITask::webInstall() {
  const esp_partition_t* p = esp_ota_get_next_update_partition(nullptr); AppMark m;
  WebState s; _net.web(s);
  if (s.st != 4 || onTrial() || _restart_at || esp_partition_read(p, MARK_AT, &m, sizeof(m)) != ESP_OK || esp_ota_set_boot_partition(p) != ESP_OK) return "Не стана";
  crumb.trying = m.number;
  restartSoon();
  return nullptr;
}
void UITask::restartSoon() { _restart_at = (millis() + 1500) | 1; }   // the screen still has to say so
void UITask::saveAll() {
  the_mesh.flushPendingWrites();
  saveSettingsNow(millis());
  saveWords();
  keepPlace();
  _card.trackStop();
  spareFinish();
}

void UITask::powerOff() {
  saveAll();
  _audio.stop();
  Serial.printf("off, %u mV\n", _board->getBattMilliVolts());
  // Wi-Fi and Bluetooth end here: the C6 loses its reset line next, and the link to it must not find it gone
  _net.halt();
  for (int i = 0; i < 300 && _net.on(); i++) { esp_task_wdt_reset(); delay(10); }
  for (int i = 0; i < 300 && _bt_wake == 1; i++) { esp_task_wdt_reset(); delay(10); }
  if (_bt_wake != 1) {                             // still coming up after 3 s: not under the feet of that task
    if (_bt_wake == 2) _bt_down = false;           // it came up just now
    _bt_wake = 0;
    sleepBluetooth();
  }
  _tilt.sleep();
  _disp->shutdown();                               // the light and the touch chip have power also without us; the DSI link goes
  _board->powerOff();
}

void UITask::loopDevice(uint32_t ms) {
  if (ms - _crumb_at >= 1000) { _crumb_at = ms; crumb.up_s = ms / 1000; crumb.epoch = now(); crumb.screen = _app.screen(); crumb.bt_nap = _bt_nap && !_bt_down; }
  loopBluetooth(ms);
  loopGps(ms);
  ((P4Board*)_board)->batteryLoop(false);            // true would ask the gauge in every loop()
  if (_usb) loopUsb(ms);
  if (_app.telling() || updating()) the_mesh.noteUserActivity();  // the power save of the mesh would stop it
  if (_say && ms > 3000) { _app.say(ms, _say); _say = nullptr; }
  if (_trial && ms > TRIAL_MS) { _trial = false; crumb.trying = 0; if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) _app.say(ms, "Новата версия остава"); }
  if (_echo == 1 && !_audio.recording()) _echo = _audio.playBack(1) ? 2 : 4;   // what was just recorded
  if (_echo == 2 && !_audio.busy()) _echo = 3;
  if (_restart_at && (int32_t)(ms - _restart_at) >= 0) { if (!_restored) saveAll(); ESP.restart(); }
  if (_job >= 0) loopJob(ms);
}

// ---------------------------------------------------------------- jobs: the update, the copy, its return

struct CardFile : ByteFile {
  FILE* f = nullptr;
  ~CardFile() { close(); }
  bool close() { bool ok = f && !fclose(f); f = nullptr; return ok; }
  bool write(const void* d, int n) override { return f && fwrite(d, 1, n, f) == (size_t)n; }
  int read(void* d, int n) override { return f ? fread(d, 1, n, f) : 0; }
};
struct UITask::Work {
  std::string pw, path, made;
  CardFile file; std::unique_ptr<SealedOut> out; std::unique_ptr<SealedIn> in;
  std::vector<FileHead> files; size_t at = 0;
  uint64_t done = 0, all = 1;
  std::vector<uint8_t> buf;
  FileHead head; uint32_t left = 0; SealedIn::Open opened = SealedIn::OK;
  const esp_partition_t* part = nullptr; esp_ota_handle_t ota = 0; bool ota_on = false;
  int step = 0; uint32_t started = 0;
  // what takes seconds in one piece, in a task of its own: the screen goes on. The job may not end while it runs.
  std::function<bool()> think; std::atomic<int> thought{0};   // 0 nothing, 1 it runs, 2 done, 3 it did not work
  void start(std::function<bool()> f) {
    think = std::move(f); thought = 1;
    auto task = [](void* self) { Work* w = (Work*)self; w->thought = w->think() ? 2 : 3; vTaskDelete(nullptr); };
    if (xTaskCreatePinnedToCore(task, "job", 8000, this, 1, nullptr, 0) != pdPASS) thought = think() ? 2 : 3;
  }
  Work() : buf(8192) {}
  ~Work() { if (ota_on) esp_ota_abort(ota); }
};

void UITask::jobEnd(int result, const char* note) { delete _work; _work = nullptr; _job = -1; _job_now = result; _job_note = note; }

const char* UITask::jobStart(Job j, const char* pw, const char* name) {
  if (_job >= 0 || _restart_at || _usb) return "Не стана";
  if (_up.runs()) return "Първо да свърши обновяването";
  if (_net.busy()) return "Wi-Fi е зает, опитай след минута";
  if (j != J_ERASE && (j == J_FORMAT ? !_card.in() && !_card.bad() : !_card.in())) return "Няма карта";
  if ((j == J_UPDATE || j == J_ERASE) && onTrial()) return "Изчакай проверката";
  _echo = 0; _audio.stop();
  _card.trackStop();
  if (j == J_FORMAT && !_card.formatStart()) return "Не стана";
  _work = new Work(); Work& w = *_work;
  w.pw = pw; w.started = millis();
  w.path = j == J_UPDATE ? std::string(ROOT) + "tdisplay-p4.bin" : std::string(ROOT) + name;
  _job = j; _job_now = 0; _job_note = "";
  return nullptr;
}

void UITask::loopJob(uint32_t ms) {
  Work& w = *_work;
  if (_app.sliding() || (int32_t)(ms - w.started) < 300 || w.thought == 1) return;   // first the screen is there. ms is older than what a finger just started
  if (_job == J_FORMAT) {
    _job_now = _card.formatting();
    if (_job_now < 0) jobEnd(-1, "Не стана, може да е повредена"); else if (_job_now > 1000) jobEnd(1001, "Готова е. Копирай картите (.l2m, .img) в папка maps.");
    return;
  }
  if (_job == J_ERASE) { eraseAll(w.path != ROOT); return; }
  if (!_card.in()) { jobEnd(-1, "Картата не се чете"); return; }
  esp_task_wdt_reset();
  switch (_job) { case J_UPDATE: updateStep(w); break; case J_COPY: copyStep(w); break; default: restoreStep(w); }
}

void UITask::updateStep(Work& w) {
  if (!w.step) {
    AppMark m; struct stat st;
    w.part = esp_ota_get_next_update_partition(nullptr);
    w.file.f = fopen(w.path.c_str(), "rb");
    const char* why = !w.file.f || stat(w.path.c_str(), &st) ? "Картата не се чете" : cardMark(w.file.f, m);
    if (!why && w.part && (uint32_t)st.st_size > w.part->size) why = "Не се побира тук, качи я по кабел";      // the room for the program changes only that way
    if (!why && (!w.part || st.st_size < 100000)) why = "Файлът е повреден, старата версия остава";
    if (why) { jobEnd(-1, why); return; }
    fseek(w.file.f, 0, SEEK_SET);
    w.all = st.st_size; crumb.trying = 0; w.left = m.number;
    if (esp_ota_begin(w.part, OTA_WITH_SEQUENTIAL_WRITES, &w.ota) != ESP_OK) { jobEnd(-1, "Не стана"); return; }
    w.ota_on = true; w.step = 1;
    return;
  }
  int n = w.thought ? 0 : w.file.read(w.buf.data(), 4096);   // one sector of the flash each time
  if (n > 0) {
    if (esp_ota_write(w.ota, w.buf.data(), n) != ESP_OK) { jobEnd(-1, "Файлът е повреден, старата версия остава"); return; }
    w.done += n; _job_now = std::min<int>(999, w.done * 1000 / w.all);
    return;
  }
  w.ota_on = false;                                 // esp_ota_end() frees it whatever it finds
  if (!w.thought) {                                 // it reads the whole of it again, twice
    bool whole = w.done == w.all && !ferror(w.file.f);
    w.start([&w, whole] { return (esp_ota_end(w.ota) == ESP_OK) & whole && esp_ota_set_boot_partition(w.part) == ESP_OK; });
    return;
  }
  if (w.thought == 3) { jobEnd(-1, "Файлът е повреден, старата версия остава"); return; }
  crumb.trying = w.left;
  jobEnd(1001, "Готово, рестартирам");
  restartSoon();
}

// every file of one of our two disks, by its full name
static void walk(fs::FS& fs, uint8_t disk, const char* dir, std::vector<FileHead>& out, int deep = 0) {
  File d = fs.open(dir);
  if (!d || !d.isDirectory()) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    std::string p = f.path();
    if (f.isDirectory()) { f.close(); if (deep < 3 && p != "/l2s") walk(fs, disk, p.c_str(), out, deep + 1); continue; }
    if (p.size() >= sizeof(FileHead::name) || p == CRASH_FILE || (p.size() > 4 && !p.compare(p.size() - 4, 4, ".l2u")) || (p.size() > 4 && !p.compare(p.size() - 4, 4, ".tmp"))) continue;
    FileHead h; h.disk = disk; h.name_len = p.size(); h.size = f.size(); memcpy(h.name, p.c_str(), p.size());
    out.push_back(h);
  }
}
static fs::FS* diskOf(uint8_t d) { return d == 1 ? (fs::FS*)&SPIFFS : d == 2 ? messageFs() : nullptr; }

void UITask::copyStep(Work& w) {
  static const char* const LOST = "Копието не се записа, има ли място на картата?";
  auto fail = [&] { w.file.close(); unlink(w.path.c_str()); jobEnd(-1, LOST); };
  if (w.step == 0) {
    saveAll(); messageFsDone();
    walk(SPIFFS, 1, "/", w.files);
    if (messageFs()) walk(*messageFs(), 2, "/", w.files);
    w.all = 1; for (auto& h : w.files) w.all += h.size + 200;
    w.all *= 2;                                     // written, then read back
    char day[24] = ""; if (time_t t = now()) { t += tzOffset(t); struct tm g; gmtime_r(&t, &g); strftime(day, sizeof(day), " %Y-%m-%d", &g); }
    struct stat st; w.made = std::string("l2pro") + day + ".l2b";
    for (int i = 2; i < 100 && !stat((ROOT + w.made).c_str(), &st); i++) w.made = std::string("l2pro") + day + " (" + std::to_string(i) + ").l2b";
    w.path = std::string(ROOT) + "l2pro.tmp";
    w.file.f = fopen(w.path.c_str(), "wb");
    uint8_t salt[16]; esp_fill_random(salt, sizeof(salt));
    w.out.reset(new SealedOut(w.file));
    if (!w.file.f) { fail(); return; }
    std::string key((const char*)salt, sizeof(salt));
    w.start([&w, key] { return w.out->begin(w.pw.c_str(), (const uint8_t*)key.data()); });   // making the key takes a second or two
    w.step = 1;
  } else if (w.thought == 3) { fail(); return; }
  else if (w.step == 1) {                           // one file each time, whole: nobody changes it in between, only the screen goes on
    if (w.at < w.files.size()) {
      FileHead h = w.files[w.at++]; std::string name(h.name, h.name_len);
      File f = diskOf(h.disk)->open(name.c_str(), "r");
      if (!f) return;                               // removed meanwhile
      h.size = f.size();
      bool ok = putHead(*w.out, h);
      for (uint32_t left = h.size; ok && left; ) { int n = f.read(w.buf.data(), std::min<uint32_t>(left, w.buf.size())); ok = n > 0 && w.out->put(w.buf.data(), n); left -= n > 0 ? n : 0; w.done += n > 0 ? n : 0; _job_now = std::min<int>(999, w.done * 1000 / w.all); if (left && millis() - _face_at >= 25) face(millis()); }
      f.close();
      if (!ok) { fail(); return; }
      w.done += 200;
    } else {
      bool ok = putHead(*w.out, FileHead()) && w.out->end() && !fflush(w.file.f) && !fsync(fileno(w.file.f));
      ok = w.file.close() && ok;
      w.file.f = ok ? fopen(w.path.c_str(), "rb") : nullptr;
      w.in.reset(new SealedIn(w.file));
      if (!w.file.f) { fail(); return; }
      w.start([&w] { return w.in->begin(w.pw.c_str()) == SealedIn::OK; });
      w.left = 0; w.step = 2;
    }
  } else {
    int r = checkPart(w);
    if (r < 0) { fail(); return; }
    if (r > 0) {
      w.file.close();
      if (rename(w.path.c_str(), (ROOT + w.made).c_str())) { fail(); return; }
      jobEnd(1001, "Копието е готово и проверено");
      return;
    }
  }
  _job_now = std::min<int>(999, w.done * 1000 / w.all);
}
// reads on through a copy without keeping anything: 1 = all of it is good, 0 = there is more, -1 = damaged
int UITask::checkPart(Work& w) {
  for (int i = 0; i < 4; i++) {
    if (!w.left) {
      if (!getHead(*w.in, w.head)) return -1;
      if (!w.head.disk) return w.in->finished() ? 1 : -1;
      w.left = w.head.size; w.done += 200;
      continue;
    }
    uint32_t n = std::min<uint32_t>(w.left, w.buf.size());
    if (!w.in->get(w.buf.data(), n)) return -1;
    w.left -= n; w.done += n;
  }
  return 0;
}

void UITask::restoreStep(Work& w) {
  static const char* const BAD = "Грешна парола или повреден файл";
  if (w.step == 0) {
    struct stat st;
    w.file.f = fopen(w.path.c_str(), "rb");
    if (!w.file.f || stat(w.path.c_str(), &st)) { jobEnd(-1, "Картата не се чете"); return; }
    w.all = 2 * (uint64_t)st.st_size + 1;
    w.in.reset(new SealedIn(w.file));
    w.start([&w] { w.opened = w.in->begin(w.pw.c_str()); return w.opened == SealedIn::OK; });
    w.step = 1;
  } else if (w.step == 2) { if (w.thought == 3) jobEnd(-1, BAD); else restoreAll(w); return; }
  else if (w.thought == 3) { jobEnd(-1, w.opened == SealedIn::WRONG ? BAD : "Това не е копие от устройството"); return; }
  else {                                          // first all of it is checked, nothing is touched before that
    int r = checkPart(w);
    if (r < 0) { jobEnd(-1, BAD); return; }
    if (r > 0) { w.step = 2; w.start([&w] { return !fseek(w.file.f, 0, SEEK_SET) && w.in->begin(w.pw.c_str()) == SealedIn::OK; }); return; }
  }
  _job_now = std::min<int>(500, w.done * 1000 / w.all);
}
// The person's data goes and the device starts as a new one. The mark is written first: when the power goes in the middle, the next start finishes it.
void UITask::eraseAll(bool chats) {
  if (!wipeMark(chats)) { jobEnd(-1, "Не стана"); return; }
  _restored = true;                                 // nothing of what is in memory may be written again
  _app.set.sos = 0; _app.set.share_until = 0; _app.set.sos_keys = 1;
  setBluetooth(false);
  messageFsEnd(); SPIFFS.end();
  wipe(chats, [](void* t, int part) { UITask* u = (UITask*)t; u->_job_now = std::min(999, part); u->face(millis()); }, this);
  ESP.restart();
}
// From here on everything in memory is old: nothing of it may be written again, so the mesh does not run until the restart.
void UITask::restoreAll(Work& w) {
  _app.set.sos = 0; _app.set.share_until = 0; _app.set.sos_keys = 1;   // face() must not send while this goes on
  messageFsDone();
  bool ok = true;                                   // the copy is open again, at its beginning
  if (fs::FS* m = messageFs()) { std::vector<FileHead> old; walk(*m, 2, "/", old); for (auto& h : old) m->remove(std::string(h.name, h.name_len).c_str()); }   // chats that are not in the copy
  FileHead h;
  w.done = w.all / 2;
  while (ok && (ok = getHead(*w.in, h)) && h.disk) {
    fs::FS* d = diskOf(h.disk); std::string name(h.name, h.name_len), tmp = "/l2back.tmp";
    if (!d || name[0] != '/' || name.find("..") != std::string::npos) { ok = false; break; }
    std::string root = h.disk == 1 ? "/spiffs" : "/msgs";
    d->remove(tmp.c_str());
    ok = flashWrite((root + tmp).c_str(), nullptr, 0, false);
    for (uint32_t left = h.size; ok && left; ) {
      uint32_t n = std::min<uint32_t>(left, w.buf.size());
      ok = w.in->get(w.buf.data(), n) && flashWrite((root + tmp).c_str(), w.buf.data(), n, true);
      left -= n; w.done += n;
      _job_now = std::min<int>(999, w.done * 1000 / w.all);
      face(millis());
    }
    size_t slash = name.rfind('/');
    if (ok && slash > 0) d->mkdir(name.substr(0, slash).c_str());
    if (ok) { d->remove(name.c_str()); ok = d->rename(tmp.c_str(), name.c_str()); }
    w.done += 200;
    face(millis());
  }
  ok = ok && w.in->finished();
  Settings s;                                       // an SOS that was running when the copy was made does not go on
  if (loadSettings(s)) { s.sos = 0; s.share_until = 0; the_mesh.saveUIFile(SETTINGS_FILE, (const uint8_t*)&s, sizeof(s)); }
  _restored = true;
  if (ok) { spareClear(); newKey(); }               // of the data before; without all of it the next start still puts back the most important
  jobEnd(ok ? 1001 : -1, ok ? "Готово, рестартирам" : "Не се записа всичко, опитай пак");
  uint32_t t = millis();
  while (millis() - t < (ok ? 1500 : 6000)) { face(millis()); delay(5); }
  ESP.restart();                                    // also after a failure: the memory and the files no longer agree
}

void UITask::copies(std::vector<std::string>& out) {
  out.clear();
  if (!_card.in()) return;
  if (DIR* d = opendir("/sdcard")) {
    while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n.size() > 4 && n.size() < 60 && n[0] != '.' && !strcasecmp(n.c_str() + n.size() - 4, ".l2b")) out.push_back(n); }
    closedir(d);
  }
  std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return a > b; });
  if (out.size() > 20) out.resize(20);
}
