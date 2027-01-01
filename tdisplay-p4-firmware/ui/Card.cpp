// SPDX-License-Identifier: GPL-3.0-only
#include "Card.h"
#include <driver/sdmmc_host.h>
#include <esp_vfs_fat.h>
#include <sd_pwr_ctrl_by_on_chip_ldo.h>
#include <dirent.h>
#include <esp_heap_caps.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <memory>
#include <new>
#include "P4Board.h"
#include "../core/App.h"
extern "C" {
#include <ff.h>
#include <diskio.h>
#include <diskio_impl.h>
}

// slot 0 of the P4: its own pins, fed by the chip's LDO4 (the other slot belongs to the ESP32-C6, so the host is never switched off)
static constexpr int PIN_SD_CLK = 43, PIN_SD_CMD = 44, PIN_SD_D0 = 39, PIN_SD_D1 = 40, PIN_SD_D2 = 41, PIN_SD_D3 = 42;
static constexpr uint32_t LOOK_MS = 2000, WRITE_MS = 20000;
static constexpr const char ROOT[] = "/sdcard", TRACKS[] = "/sdcard/tracks", MAPS[] = "/sdcard/maps", FOOT[] = "</trkseg></trk></gpx>\n";

// this board has no card-detect contact: the card counts as there until a mount says otherwise (loop() tries again now and then)
bool Card::present() { return true; }
bool Card::hold(bool on) {
  std::lock_guard<std::mutex> l(_hold_mx);
  if (on && !_in) return false;
  _held += on ? 1 : -1;
  return true;
}
bool Card::dropFree() {
  std::lock_guard<std::mutex> l(_hold_mx);
  if (_held) return false;
  drop();
  return true;
}

void Card::begin(P4Board* board) {
  _board = board; _ours.card = _other.card = _hills.card = _names.card = _names.laid.card = this;
  _was = present();
  take();                                           // whatever the contact says: it has not been checked on a device yet
}
void Card::loop() {
  uint32_t ms = millis();
  if (_fmt || _lent) return;
  if (_rec && !_points.empty() && ms - _written > WRITE_MS) flush();
  if (_failed > 5 && dropFree()) _was = false;      // tried again in a moment
  if (ms - _look_at < LOOK_MS) return;
  _look_at = ms;
  bool now = present();
  if (now == _was) {
    _changed = 0;
    if (now && !_in && _tries < 5 && ++_tries >= 2) take();     // it was put in slowly, or needs longer to start
    else if (!_in && _tries >= 5 && _ask) { _ask = false; take(); }      // no contact tells when a card goes in: looked for when asked (a try stops the screen for a moment)
    return;
  }
  if (++_changed < 2) return;                      // once may be an error on the bus
  if (!dropFree()) return;                         // a file on its way from Wi-Fi: its next writing fails and lets go
  _changed = 0; _was = now;
  _bad = false; _tries = 0;
  if (now) take();
}

// without power nothing may flow into the card through its wires either: it would not start from the beginning next time
void Card::power(bool on) {
  if (!on) {
    gpio_config_t c = {}; c.mode = GPIO_MODE_INPUT;
    c.pin_bit_mask = 1ULL << PIN_SD_CLK | 1ULL << PIN_SD_CMD | 1ULL << PIN_SD_D0 | 1ULL << PIN_SD_D1 | 1ULL << PIN_SD_D2 | 1ULL << PIN_SD_D3;
    gpio_config(&c);
  }
  _board->expSet(XP_SD_PWR, on);
}
static void pins(sdmmc_slot_config_t& slot, sdmmc_host_t& host) {
  sdmmc_slot_config_t s = SDMMC_SLOT_CONFIG_DEFAULT(); sdmmc_host_t h = SDMMC_HOST_DEFAULT(); slot = s; host = h;
  slot.clk = (gpio_num_t)PIN_SD_CLK; slot.cmd = (gpio_num_t)PIN_SD_CMD; slot.d0 = (gpio_num_t)PIN_SD_D0;
  slot.d1 = (gpio_num_t)PIN_SD_D1; slot.d2 = (gpio_num_t)PIN_SD_D2; slot.d3 = (gpio_num_t)PIN_SD_D3; slot.width = 4;
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  host.slot = SDMMC_HOST_SLOT_0; host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
  static sd_pwr_ctrl_handle_t ldo = nullptr;
  if (!ldo) { sd_pwr_ctrl_ldo_config_t l = {}; l.ldo_chan_id = 4; if (sd_pwr_ctrl_new_on_chip_ldo(&l, &ldo) != ESP_OK) ldo = nullptr; }
  host.pwr_ctrl_handle = ldo;
}

// ---------------------------------------------------------------- FAT32 on the card, whatever was on it

struct FormatDisk {                                // the card as FatFs sees it while it is formatted: counts what is written
  static Card* c;
  static DSTATUS fine(BYTE) { return 0; }
  static DRESULT get(BYTE, BYTE* to, uint32_t sector, UINT n) { return sdmmc_read_sectors(c->_sd, to, sector, n) == ESP_OK ? RES_OK : RES_ERROR; }
  static DRESULT put(BYTE, const BYTE* from, uint32_t sector, UINT n) {
    if (sdmmc_write_sectors(c->_sd, from, sector, n) != ESP_OK) return RES_ERROR;
    c->_fmt_done += n;
    c->_fmt = 1 + std::min<uint32_t>(998, (uint64_t)c->_fmt_done * 998 / c->_fmt_sectors);
    return RES_OK;
  }
  static DRESULT ask(BYTE, BYTE cmd, void* to) {
    if (cmd == GET_SECTOR_COUNT) *(DWORD*)to = c->_sd->csd.capacity;
    else if (cmd == GET_SECTOR_SIZE) *(WORD*)to = 512;
    else if (cmd != CTRL_SYNC) return RES_ERROR;
    return RES_OK;
  }
};
Card* FormatDisk::c = nullptr;
bool Card::format() {
  sdmmc_slot_config_t slot; sdmmc_host_t host; pins(slot, host);
  sdmmc_card_t card = {}; BYTE drive = FF_DRV_NOT_USED; bool ok = false;
  static constexpr UINT WORK = 32768;
  uint8_t* work = (uint8_t*)heap_caps_malloc(WORK, MALLOC_CAP_DMA);
  if (work && sdmmc_host_init() == ESP_OK) {      // already on for the C6: then it only counts
    if (sdmmc_host_init_slot(host.slot, &slot) == ESP_OK && sdmmc_card_init(&host, &card) == ESP_OK && ff_diskio_get_drive(&drive) == ESP_OK) {
      uint32_t n = card.csd.capacity; bool big = n > 32u << 21, small = n < 4u << 21;   // over 32 GB clusters of 64 KB: half the table. Under 4 GB it chooses by itself
      _sd = &card; FormatDisk::c = this;
      _fmt_sectors = 2 * (n / (big ? 128 : 64) / 128) + 256; _fmt_done = 0;   // two tables, 4 bytes for each cluster
      static const ff_diskio_impl_t disk = {FormatDisk::fine, FormatDisk::fine, FormatDisk::get, FormatDisk::put, FormatDisk::ask};
      ff_diskio_register(drive, &disk);
      char path[3] = {(char)('0' + drive), ':', 0};
      MKFS_PARM opt = {(BYTE)(small ? FM_ANY : FM_FAT32), 0, 0, 0, (DWORD)(small ? 0 : big ? 65536 : 32768)};
      FRESULT r = f_mkfs(path, &opt, work, WORK);
      ok = r == FR_OK;
      Serial.printf("microSD: format %d, %u of about %u sectors written\n", r, (unsigned)_fmt_done, (unsigned)_fmt_sectors);
      ff_diskio_unregister(drive);
      _sd = nullptr;
    }
    sdmmc_host_deinit_slot(host.slot);
  }
  heap_caps_free(work);
  return ok;
}
bool Card::formatStart() {
  if (_fmt || !dropFree()) return false;
  _fmt = 1;
  power(true);
  delay(20);
  auto task = [](void* self) { Card* c = (Card*)self; c->_fmt = c->format() ? 1001 : -1; vTaskDelete(nullptr); };
  if (xTaskCreatePinnedToCore(task, "format", 6000, this, 1, nullptr, 0) != pdPASS) { _fmt = 0; _bad = true; _tries = 2; power(false); return false; }
  return true;
}
int Card::formatting() {
  int v = _fmt;
  if (v > 0 && v <= 1000) return v;
  _fmt = 0; _bad = false; _tries = 0; _changed = 0;
  power(false); delay(20);      // from the beginning, as when it is put in
  take();
  return v > 0 && _in ? 1001 : -1;
}

void Card::take() {
  power(true);
  delay(20);
  _failed = 0; _sd = nullptr;
  // as SD_MMC.begin() does it, which does not tell why it did not work
  sdmmc_slot_config_t slot; sdmmc_host_t host; pins(slot, host);
  esp_vfs_fat_mount_config_t how = {}; how.max_files = 5;                      // it never formats anything
  esp_err_t e = esp_vfs_fat_sdmmc_mount(ROOT, &host, &slot, &how, &_sd);
  if (e != ESP_OK) {
    _bad = e == ESP_FAIL; _sd = nullptr;                                       // ESP_FAIL: the card answered, its file system did not. A bad contact can do that too: bad() waits for a second time
    Serial.printf("microSD: %s\n", _bad ? "not FAT32" : esp_err_to_name(e));
    power(false);
    return;
  }
  _in = true; _bad = false; _seen++;
  mkdir(TRACKS, 0777);
  struct stat st;
  _dir = !mkdir(MAPS, 0777) || (!stat(MAPS, &st) && S_ISDIR(st.st_mode)) ? "maps/" : "";      // a full card has no room for a new folder: then the maps are where they were
  tidy();
  look();
}
static bool ends(const std::string& n, const char* end) { return n.size() > 4 && n[0] != '.' && !strcasecmp(n.c_str() + n.size() - 4, end); }
std::string Card::mapPath(const std::string& name) const { return std::string(ROOT) + "/" + _dir + name; }
// Maps copied to the beginning of the card, as it was until 0.17b, go into their folder. Only the names move, so it takes no time.
void Card::tidy() {
  if (_dir.empty()) return;
  std::vector<std::string> l;
  if (DIR* d = opendir(ROOT)) {
    while (dirent* e = readdir(d)) { std::string n = e->d_name; if (e->d_type != DT_DIR && (ends(n, ".l2m") || ends(n, ".img") || ends(n, ".l2i") || ends(n, ".l2h"))) l.push_back(n); }
    closedir(d);
  }
  for (auto& n : l) {
    struct stat st; std::string from = std::string(ROOT) + "/" + n, to = mapPath(n);
    if (!stat(to.c_str(), &st)) {
      if (ends(n, ".l2i")) { unlink(from.c_str()); continue; }        // the names are sorted again when they are needed
      for (int i = 2; i < 100 && !stat(to.c_str(), &st); i++) to = mapPath(n.substr(0, n.size() - 4) + " (" + std::to_string(i) + ")" + n.substr(n.size() - 4));      // both stay, one chooses
    }
    if (rename(from.c_str(), to.c_str())) Serial.printf("%s stays where it is\n", n.c_str());
  }
}
void Card::look() {
  _map.close(); _ours.drop(); _heights.close(); _hills.drop(); _hill_files.clear(); _buf_n = 0;
  std::string found;
  if (DIR* d = opendir((std::string(ROOT) + (_dir.empty() ? "" : "/maps")).c_str())) {
    while (dirent* e = readdir(d)) {
      std::string n = e->d_name;
      if (ends(n, ".l2h") && _hill_files.size() < 20) _hill_files.push_back(n);
      if (!ends(n, ".l2m") || (!_own.empty() && !strcasecmp(found.c_str(), _own.c_str()))) continue;
      if (!strcasecmp(n.c_str(), _own.c_str())) { found = n; continue; }
      if (found.empty() || !strcasecmp(n.c_str(), "bulgaria.l2m")) found = n;
    }
    closedir(d);
  }
  _ours_name = found;
  if (!found.empty() && lay((_dir + found).c_str(), _ours) && !_map.open(&_ours)) Serial.printf("%s is not a map\n", found.c_str());
}
void Card::drop() {
  if (!_in) return;
  if (_track) { fclose(_track); _track = nullptr; }
  _rec = false; _fs = nullptr;
  if (_rd) { fclose(_rd); _rd = nullptr; }
  _points.clear(); _map.close(); _garmin.close(); _names.close(); _heights.close(); _hill_files.clear(); _ours.drop(); _other.drop(); _hills.drop(); _buf_n = 0; _failed = 0; _in = false;
  esp_vfs_fat_sdcard_unmount(ROOT, _sd); _sd = nullptr;
  power(false);
}

bool Card::lend(sdmmc_card_t& to) {
  if (!_in || _fmt || !dropFree()) return false;
  power(true); delay(20);
  sdmmc_slot_config_t slot; sdmmc_host_t host; pins(slot, host);
  if (sdmmc_host_init() == ESP_OK) {
    if (sdmmc_host_init_slot(host.slot, &slot) == ESP_OK && sdmmc_card_init(&host, &to) == ESP_OK) return _lent = true;
    sdmmc_host_deinit_slot(host.slot);
  }
  take();
  return false;
}
void Card::own(const char* name) {
  if (_own == name) return;
  _own = name;
  if (_in) { look(); _seen++; }
}
bool Card::room(uint32_t bytes) const {
  FATFS* fs; DWORD n;
  _counts = true; bool ok = _in && f_getfree("0:", &n, &fs) == FR_OK; _counts = false;
  return ok && (uint64_t)n * fs->csize * SECTOR > (uint64_t)bytes + (1 << 20);
}
bool Card::accept(const char* part, const char* name, l2::WebKind kind) {
  if (!_in) return false;
  std::string from = std::string(ROOT) + "/" + part, to = kind == l2::WK_FILE ? std::string(ROOT) + "/" + name : kind == l2::WK_TRACK ? std::string(TRACKS) + "/" + name : mapPath(name);
  if (kind == l2::WK_FILE) {                       // any other: never over one that is there
    struct stat st; size_t dot = to.rfind('.'), slash = to.rfind('/'); if (dot == std::string::npos || dot <= slash + 1) dot = to.size();
    const std::string base = to.substr(0, dot), end = to.substr(dot);
    for (int i = 2; i < 100 && !stat(to.c_str(), &st); i++) to = base + " (" + std::to_string(i) + ")" + end;
    return !rename(from.c_str(), to.c_str());
  }
  if (kind == l2::WK_TRACK) {
    struct stat st; std::string base = to.substr(0, to.size() - 4);     // never over a way recorded here
    for (int i = 2; i < 100 && !stat(to.c_str(), &st); i++) to = base + " (" + std::to_string(i) + ").gpx";
    return !rename(from.c_str(), to.c_str());
  }
  _garmin.close(); _names.close(); _heights.close(); _hills.drop(); _other.drop(); _map.close(); _ours.drop(); _buf_n = 0;      // they may lie in the file that goes
  if (kind == l2::WK_MAP && (!lay(part, _ours) || !_map.open(&_ours))) { look(); return false; }     // not a map: the one there stays
  if (kind == l2::WK_HEIGHTS && (!lay(part, _hills) || !_heights.open(&_hills))) { look(); return false; }
  _heights.close(); _hills.drop();
  _map.close(); _ours.drop(); _buf_n = 0;
  if (kind == l2::WK_GARMIN) unlink((to.substr(0, to.size() - 4) + ".l2i").c_str());
  unlink(to.c_str());
  bool ok = !rename(from.c_str(), to.c_str());
  if (ok && kind == l2::WK_MAP) _own = name;
  look(); _seen++;
  return ok && (kind != l2::WK_MAP || _map.ok());
}

// By FatFs itself: it tells the size with the name, the usual way would look for each file from the beginning.
bool Card::list(const std::string& dir, std::vector<l2::WebFile>& out, bool& more) {
  static constexpr size_t MOST = 500;
  out.clear(); more = false;
  std::unique_ptr<FF_DIR> d(new (std::nothrow) FF_DIR()); std::unique_ptr<FILINFO> i(new (std::nothrow) FILINFO());
  if (!_in || !d || !i || f_opendir(d.get(), ("0:/" + dir).c_str()) != FR_OK) return false;
  while (f_readdir(d.get(), i.get()) == FR_OK && i->fname[0]) {
    if (i->fattrib & (AM_HID | AM_SYS) || l2::webHides(i->fname)) continue;
    if (out.size() >= MOST) { more = true; break; }
    l2::WebFile w; w.name = i->fname; w.size = i->fsize; w.dir = i->fattrib & AM_DIR; out.push_back(w);
  }
  f_closedir(d.get());
  return true;
}
// a line may go on in the next file, and a file has no data beyond the border although its rectangle goes further
float Card::height(double lat, double lon) {
  if (!_in) return l2::NO_HEIGHT;
  float h = _heights.ok() ? _heights.at(lat, lon) : l2::NO_HEIGHT;
  if (h > l2::NO_HEIGHT) return h;
  for (auto& n : _hill_files) {
    _heights.close();
    if (lay((_dir + n).c_str(), _hills) && _heights.open(&_hills) && (h = _heights.at(lat, lon)) > l2::NO_HEIGHT) return h;
  }
  _heights.close(); _hills.drop();
  return l2::NO_HEIGHT;
}
bool Card::append(const char* dir, const char* name, const char* head, const std::string& lines) {
  if (!_in) return false;
  std::string d = std::string(ROOT) + "/" + dir, path = d + "/" + name; struct stat st;
  mkdir(d.c_str(), 0777);
  bool fresh = stat(path.c_str(), &st) || !st.st_size;
  FILE* f = fopen(path.c_str(), "a"); if (!f) return false;
  bool ok = (!fresh || fputs(head, f) >= 0) && fwrite(lines.data(), 1, lines.size(), f) == lines.size();
  return !fclose(f) && ok;
}

uint32_t Card::megabytes() const { return _in ? (uint32_t)((uint64_t)_sd->csd.capacity * _sd->csd.sector_size >> 20) : 0; }

void Card::garminFiles(std::vector<std::string>& out) {
  out.clear();
  if (!_in) return;
  if (DIR* d = opendir((std::string(ROOT) + (_dir.empty() ? "" : "/maps")).c_str())) {
    while (dirent* e = readdir(d)) {
      std::string n = e->d_name; if (n.size() < 5 || n.size() >= sizeof(l2::Settings::map_file) || n[0] == '.' || out.size() >= 30) continue;
      const char* end = n.c_str() + n.size() - 4;
      if (!strcasecmp(end, ".img") || (!strcasecmp(end, ".l2m") && n != _ours_name)) out.push_back(n);
    }
    closedir(d);
  }
  std::sort(out.begin(), out.end());
}
int Card::garminOpen(const char* name) {
  _garmin.close(); _names.close(); _other.drop();
  if (!name[0]) return 0;
  if (!_in) return -1;
  struct stat st;
  if (stat(mapPath(name).c_str(), &st)) return -1;
  if (!lay((_dir + name).c_str(), _other)) return l2::GarminMap::UNREADABLE;
  uint32_t ms = millis();
  auto why = _garmin.open(&_other, _other.size);
  Serial.printf("map %s: %d, %u ms\n", name, why, (unsigned)(millis() - ms));
  if (why) { _other.drop(); return why; }
  _names.path = _dir + std::string(name, strlen(name) - 4) + ".l2i";
  _garmin.list(&_names);
  return 0;
}
bool Card::Names::open(bool anew) {
  close();
  if (!card->_in) return false;
  if (!anew) return card->lay(path.c_str(), laid);
  f = fopen((std::string(ROOT) + "/" + path).c_str(), "wb");
  return f;
}
bool Card::Names::get(uint32_t ofs, void* to, uint32_t n) {
  if (f) { fclose(f); f = nullptr; if (!card->lay(path.c_str(), laid)) return false; }      // it is written whole before anything is read
  return ofs < laid.size && n <= laid.size - ofs && laid.read(ofs, to, n);
}
bool Card::Names::put(uint32_t ofs, const void* from, uint32_t n) { return f && !fseek(f, ofs, SEEK_SET) && fwrite(from, 1, n, f) == n; }
bool Card::Names::flush() { return f && !fflush(f) && !fsync(fileno(f)); }

bool Card::lay(const char* name, Laid& to) {
  to.pieces.clear(); _buf_n = 0; to.size = 0;
  if (!_buf) _buf = (uint8_t*)heap_caps_malloc(BUFFER * SECTOR, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  FIL* f = (FIL*)heap_caps_calloc(1, sizeof(FIL), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);     // it holds a buffer of a sector
  if (!_buf || !f) { free(f); return false; }
  std::string path = std::string("0:/") + name;
  bool ok = f_open(f, path.c_str(), FA_READ) == FR_OK;
  if (ok) {
    FATFS* fs = f->obj.fs;
    _drive = fs->pdrv; _fs = fs; to.size = f_size(f);
    uint32_t per = fs->csize, bytes = per * SECTOR, all = ((uint64_t)to.size + bytes - 1) / bytes;
    for (uint32_t k = 0; ok && k < all; k++) {
      // standing at the end of a cluster, FatFs has the number of that cluster at hand
      ok = f_lseek(f, std::min<uint64_t>((uint64_t)(k + 1) * bytes, to.size)) == FR_OK && f->clust >= 2;
      uint32_t at = fs->database + (f->clust - 2) * per;
      if (!to.pieces.empty() && to.pieces.back().disk + to.pieces.back().n == at) to.pieces.back().n += per;
      else to.pieces.push_back({k * per, at, per});
      if (to.pieces.size() > 20000) ok = false;       // hopelessly scattered
    }
    f_close(f);
  }
  free(f);
  if (!ok) { to.pieces.clear(); to.size = 0; }
  return ok;
}

// Around FatFs, but never while it is in the middle of a writing of its own: Wi-Fi puts files on the card from another task.
extern std::atomic<int> card_writing;   // NetFiles.cpp
extern "C" int ff_mutex_take(int vol); extern "C" void ff_mutex_give(int vol);   // FatFs ffsystem.c
bool Card::sectors(uint32_t from, int n) {
  FATFS* fs = (FATFS*)_fs;
  _writes = false;
  for (int i = 0; fs && i < 3; i++) {
    if (i) delay(3 * i);
    // FatFs R0.15 has no lock in its FATFS any more; its volume lock is ff_mutex_take() (it waits up to 10 s). Counting the
    // free clusters holds it for seconds, but only reads: then the screen does not wait. A reading in the middle of a
    // writing (CMD25 ... CMD12, Wi-Fi from another task) would fail.
    if (!_counts && card_writing > 0) { _writes = true; return false; }     // tried again later, as on the L2 Pro after 400 ms
    bool ours = !_counts && ff_mutex_take(_drive);
    if (!ours && !_counts) { _writes = true; return false; }
    bool ok = disk_read(_drive, _buf, from, n) == RES_OK;
    if (ours) ff_mutex_give(_drive);
    if (ok) return true;
  }
  return false;
}
bool Card::read(const Laid& l, uint32_t ofs, void* to, uint32_t n) {
  if (!_in || l.pieces.empty() || ofs >= l.size) return false;
  uint8_t* out = (uint8_t*)to;
  if (n > l.size - ofs) { memset(out + (l.size - ofs), 0, n - (l.size - ofs)); n = l.size - ofs; }        // the last names are read with a little more
  while (n) {
    uint32_t s = ofs / SECTOR;
    if (!_buf_n || _buf_of != &l || s < _buf_at || s >= _buf_at + _buf_n) {
      auto p = std::upper_bound(l.pieces.begin(), l.pieces.end(), s, [](uint32_t v, const Piece& q) { return v < q.file; }) - 1;
      uint32_t in = s - p->file, want = (ofs % SECTOR + n + SECTOR - 1) / SECTOR;
      int k = std::min<uint32_t>(std::min<uint32_t>(want, BUFFER), p->n - in);
      _buf_n = 0;
      if (!sectors(p->disk + in, k)) { _failed += !_writes; return false; }
      _failed = 0; _buf_of = &l; _buf_at = s; _buf_n = k;
    }
    uint32_t from = ofs - _buf_at * SECTOR, k = std::min<uint32_t>(n, _buf_n * SECTOR - from);
    memcpy(out, _buf + from, k);
    out += k; ofs += k; n -= k;
  }
  return true;
}

// ---------------------------------------------------------------- recorded ways

bool Card::trackStart(const char* name) {
  trackStop();
  if (!_in) return false;
  std::string path = std::string(TRACKS) + "/" + name + ".gpx";
  struct stat st;
  for (int i = 2; i < 100 && !stat(path.c_str(), &st); i++) path = std::string(TRACKS) + "/" + name + " (" + std::to_string(i) + ").gpx";
  _track = fopen(path.c_str(), "w+");
  if (!_track) return false;
  _rec = true; _track_path = path;
  char head[400];
  snprintf(head, sizeof(head), "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"T-Display P4\" xmlns=\"http://www.topografix.com/GPX/1/1\"><trk><name>%s</name><trkseg>\n", name);
  _track_end = 0; _points = head;
  flush();
  return _rec;
}
bool Card::trackPoint(double lat, double lon, float ele, uint32_t utc) {
  if (!_rec) return false;
  char b[160];
  int n = snprintf(b, sizeof(b), "<trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.0f</ele>", lat, lon, ele);
  if (utc) { time_t t = utc; struct tm g; gmtime_r(&t, &g); n += strftime(b + n, sizeof(b) - n, "<time>%Y-%m-%dT%H:%M:%SZ</time>", &g); }
  _points += b;
  _points += "</trkpt>\n";
  return true;
}
// the points and the end of the file, which the next points write over: the file is whole after every write
void Card::flush() {
  if (!_rec) return;
  _written = millis();
  bool ok = false;
  for (int i = 0; i < 2 && !ok; i++) {
    if (!_track && !(_track = fopen(_track_path.c_str(), "r+"))) break;
    ok = !fseek(_track, _track_end, SEEK_SET) && fwrite(_points.data(), 1, _points.size(), _track) == _points.size() && fputs(FOOT, _track) >= 0 && !fflush(_track) && !fsync(fileno(_track));
    if (!ok) { fclose(_track); _track = nullptr; }      // FatFs never forgets an error of an open file: a new one starts clean
  }
  if (ok) { _track_end += _points.size(); _points.clear(); }
  else if (_points.size() > 40000 || !_in) { _rec = false; _points.clear(); }
}
void Card::trackStop() {
  if (!_rec) return;
  flush();
  if (_track) fclose(_track);
  _track = nullptr; _rec = false; _points.clear();
}
void Card::trackFiles(std::vector<std::string>& out) {
  out.clear();
  if (!_in) return;
  if (DIR* d = opendir(TRACKS)) {
    while (dirent* e = readdir(d)) {
      std::string n = e->d_name;
      if (n.size() > 4 && n.size() < 80 && n[0] != '.' && !strcasecmp(n.c_str() + n.size() - 4, ".gpx") && out.size() < 500) out.push_back(n);
    }
    closedir(d);
  }
  std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return a > b; });
  if (out.size() > 40) out.resize(40);
}
int Card::trackRead(const char* name, uint32_t ofs, char* to, int max) {
  FILE*& f = _rd; std::string& open = _rd_name; uint32_t& at = _rd_at;      // read from its beginning to its end, piece after piece
  if (!ofs || !f || open != name || at != ofs) {
    if (f) fclose(f);
    f = nullptr;
    if (!_in || !(f = fopen((std::string(TRACKS) + "/" + name).c_str(), "r")) || fseek(f, ofs, SEEK_SET)) { if (f) fclose(f); f = nullptr; return 0; }
    open = name; at = ofs;
  }
  int n = fread(to, 1, max, f);
  if (n <= 0) { fclose(f); f = nullptr; return 0; }
  at += n;
  return n;
}
