#include <Arduino.h>
#include "DataStore.h"

#if defined(EXTRAFS) || defined(QSPIFLASH)
  #define MAX_BLOBRECS 100
#else
  #define MAX_BLOBRECS 20
#endif

DataStore::DataStore(FILESYSTEM& fs, mesh::RTCClock& clock) : _fs(&fs), _fsExtra(nullptr), _clock(&clock),
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    identity_store(fs, "")
#elif defined(RP2040_PLATFORM)
    identity_store(fs, "/identity")
#else
    identity_store(fs, "/identity")
#endif
{
}

#if defined(EXTRAFS) || defined(QSPIFLASH)
DataStore::DataStore(FILESYSTEM& fs, FILESYSTEM& fsExtra, mesh::RTCClock& clock) : _fs(&fs), _fsExtra(&fsExtra), _clock(&clock),
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    identity_store(fs, "")
#elif defined(RP2040_PLATFORM)
    identity_store(fs, "/identity")
#else
    identity_store(fs, "/identity")
#endif
{
}
#endif

static File openWrite(FILESYSTEM* fs, const char* filename) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  fs->remove(filename);
  return fs->open(filename, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return fs->open(filename, "w");
#else
  return fs->open(filename, "w", true);
#endif
}

static File openReadRaw(FILESYSTEM* fs, const char* filename) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(filename, FILE_O_READ);
#elif defined(RP2040_PLATFORM)
  return fs->open(filename, "r");
#else
  return fs->open(filename, "r", false);
#endif
}

// Rewrite 'filename' so that a reset or brown-out mid-write cannot leave it truncated or
// missing. On nRF52 (LittleFS) the new content goes to '<filename>.tmp' and is renamed over
// the original, which LittleFS does atomically. If there is no room for a second copy (eg. a
// full contacts list on the 100KB ExtraFS), fall back to the old in-place rewrite.
#if defined(NRF52_PLATFORM)
lfs_ssize_t _getLfsUsedBlockCount(FILESYSTEM* fs);

// would a second copy of 'filename' (plus some growth) fit next to the current one?
static bool roomForCopy(FILESYSTEM* fs, const char* filename) {
  File cur = fs->open(filename, FILE_O_READ);
  if (!cur) return true;   // first save: nothing to keep safe, the temp file costs nothing extra
  uint32_t size = cur.size();
  cur.close();
  lfs_t* lfs = fs->_getFS();
  if (!lfs || !lfs->cfg) return true;
  const lfs_config* cfg = lfs->cfg;
  lfs_ssize_t used = _getLfsUsedBlockCount(fs);
  if (used <= 0) return true;   // unknown: just try
  uint32_t need = (size + size / 8) / cfg->block_size + 2;   // +12% growth, partial blocks, metadata
  return (uint32_t)(cfg->block_count - used) >= need;
}
#endif

template <typename Writer>
static bool saveFileSafely(FILESYSTEM* fs, const char* filename, Writer writer) {
  char tmp_name[48];
  snprintf(tmp_name, sizeof(tmp_name), "%s.tmp", filename);
  fs->remove(tmp_name);
#if defined(NRF52_PLATFORM)
  // a temp file that cannot fit would only cost a second full write before the fallback
  File tmp = roomForCopy(fs, filename) ? fs->open(tmp_name, FILE_O_WRITE) : File(*fs);
  if (tmp) {
    bool ok = writer(tmp);
    uint32_t expected = tmp.size();
    tmp.close();   // close() flushes the last block; it can still fail when the FS is full
    if (ok) {
      File check = fs->open(tmp_name, FILE_O_READ);
      ok = check && check.size() == expected;
      if (check) check.close();
    }
    if (ok && fs->rename(tmp_name, filename)) return true;
    fs->remove(tmp_name);
    MESH_DEBUG_PRINTLN("saveFileSafely: no room for %s, rewriting in place", tmp_name);
  }
#else
  File tmp = openWrite(fs, tmp_name);
  if (tmp) {
    bool ok = writer(tmp);
    uint32_t expected = tmp.position();
    tmp.close();
    if (ok) {
      File check = openReadRaw(fs, tmp_name);
      ok = check && check.size() == expected;
      if (check) check.close();
    }
    if (ok) {
  #if defined(STM32_PLATFORM) || defined(RP2040_PLATFORM)
      if (fs->rename(tmp_name, filename)) return true;
  #else
      if (fs->rename(tmp_name, filename)) return true;
      fs->remove(filename);
      if (fs->rename(tmp_name, filename)) return true;
  #endif
    }
    fs->remove(tmp_name);
  }
#endif
  File file = openWrite(fs, filename);
  if (!file) return false;
  bool ok = writer(file);
  uint32_t expected = file.position();
  file.close();
  if (ok) {
    File check = openReadRaw(fs, filename);
    ok = check && check.size() == expected;
    if (check) check.close();
  }
  return ok;
}

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  static uint32_t _ContactsChannelsTotalBlocks = 0;
#endif

#if defined(NRF52_PLATFORM)
// A damaged /adv_blobs can hang LittleFS on every received advert (upstream MeshCore #3962); the watchdog
// then restarts the companion, and the next advert hangs it again. A busy flag in .noinit RAM (kept
// across a watchdog or soft reset, not zeroed at start-up) tells the next boot that the last run died
// inside the blob store: the first time the file is removed and made again, the second time in a row
// (no good write in between) the blob store is left alone until RAM is lost (power off). Only contact
// share/export, which read the stored raw advert, then report not found. From Dutch-MeshCore feeafe94.
#define BLOB_GUARD_MAGIC  0xB10B5AFEUL
struct BlobGuard {
  uint32_t magic;
  uint8_t busy;      // set while /adv_blobs is being accessed
  uint8_t hangs;     // resets that hit while busy, since the last good write
};
static BlobGuard _blob_guard __attribute__((section(".noinit")));
static bool _blob_recreate = false;
static bool _blobs_disabled = false;

static void checkBlobGuard() {
  if (_blob_guard.magic != BLOB_GUARD_MAGIC) {   // power-up: random RAM
    _blob_guard.magic = BLOB_GUARD_MAGIC;
    _blob_guard.busy = 0;
    _blob_guard.hangs = 0;
    return;
  }
  bool hung_now = false;   // this reset hit while busy (not a plain reboot after an earlier one)
  if (_blob_guard.busy) {
    _blob_guard.busy = 0;
    if (_blob_guard.hangs < 0xFF) _blob_guard.hangs++;
    hung_now = true;
  }
  if (_blob_guard.hangs == 1 && hung_now) {   // recreate once, not again on every later reboot
    _blob_recreate = true;
    MESH_DEBUG_PRINTLN("DataStore: reset during /adv_blobs access, recreating it");
  } else if (_blob_guard.hangs >= 2) {
    _blobs_disabled = true;
    MESH_DEBUG_PRINTLN("DataStore: repeated reset during /adv_blobs access, blob store disabled");
  }
}
#define BLOB_BUSY(v)  (_blob_guard.busy = (v))
#else
#define BLOB_BUSY(v)
static const bool _blobs_disabled = false;
static bool _blob_recreate __attribute__((unused)) = false;
#endif

void DataStore::begin() {
#if defined(RP2040_PLATFORM)
  identity_store.begin();
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  FILESYSTEM* ccfs = _getContactsChannelsFS();
  lfs_t* lfs = ccfs ? ccfs->_getFS() : nullptr;
  _ContactsChannelsTotalBlocks = (lfs && lfs->cfg) ? lfs->cfg->block_count : 0;
  #if defined(EXTRAFS) || defined(QSPIFLASH)
  if (_fsExtra != nullptr) {
    migrateToSecondaryFS();   // first: an empty /adv_blobs made there would stop the old one moving over
  }
  #endif
  #if defined(NRF52_PLATFORM)
  checkBlobGuard();
    #ifdef BLOB_GUARD_TEST
  extern const char* g_blob_guard_test;
  // test build only (-D BLOB_GUARD_TEST): does .noinit RAM survive a reset on this board/bootloader?
  // First boot: mark busy and reset. Next boot must report hangs=1 (recreate). Prints on USB serial.
  {
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 5000) delay(10);
    Serial.printf("BLOB GUARD: magic %08lX busy %u hangs %u recreate %u disabled %u at %p\n",
                  (unsigned long)_blob_guard.magic, _blob_guard.busy, _blob_guard.hangs,
                  _blob_recreate, _blobs_disabled, (void*)&_blob_guard);
    File f = _getContactsChannelsFS()->open("/bgtest", FILE_O_READ);
    if (!f) {
      File w = _getContactsChannelsFS()->open("/bgtest", FILE_O_WRITE);
      if (w) { w.write((const uint8_t*)"1", 1); w.close(); }
      Serial.println("BLOB GUARD: simulating a hang during /adv_blobs access, resetting in 3 s");
      g_blob_guard_test = "Hang test: reset";
      Serial.flush();
      delay(3000);
      BLOB_BUSY(1);
      NVIC_SystemReset();
    }
    f.close();
    g_blob_guard_test = _blob_recreate ? "BLOB TEST PASS" : (_blob_guard.hangs ? "BLOB TEST done" : "BLOB TEST FAIL");
    Serial.println(_blob_recreate ? "BLOB GUARD TEST: PASS (counter survived the reset)"
                                  : "BLOB GUARD TEST: done before (or FAIL if this is the boot right after the simulated hang)");
  }
    #endif
  #endif
  if (!_blobs_disabled) {
    BLOB_BUSY(1);
    if (_blob_recreate) {
      _getContactsChannelsFS()->remove("/adv_blobs");
      _blob_recreate = false;
    }
    checkAdvBlobFile();
    BLOB_BUSY(0);
  }
#else
  // init 'blob store' support
  _fs->mkdir("/bl");
#endif
}

#if defined(ESP32)
  #include <SPIFFS.h>
  #include <nvs_flash.h>
#elif defined(RP2040_PLATFORM)
  #include <LittleFS.h>
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #if defined(QSPIFLASH)
    #include <CustomLFS_QSPIFlash.h>
  #elif defined(EXTRAFS)
    #include <CustomLFS.h>
  #else 
    #include <InternalFileSystem.h>
  #endif
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
int _countLfsBlock(void *p, lfs_block_t block){
      if (block >= _ContactsChannelsTotalBlocks) {
        MESH_DEBUG_PRINTLN("ERROR: Block %d exceeds filesystem bounds - CORRUPTION DETECTED!", block);
        return LFS_ERR_CORRUPT;  // return error to abort lfs_traverse() gracefully
    }
  lfs_size_t *size = (lfs_size_t*) p;
  *size += 1;
    return 0;
}

lfs_ssize_t _getLfsUsedBlockCount(FILESYSTEM* fs) {
  if (!fs || !fs->_getFS()) return 0;
  lfs_size_t size = 0;
  int err = lfs_traverse(fs->_getFS(), _countLfsBlock, &size);
  if (err) {
    MESH_DEBUG_PRINTLN("ERROR: lfs_traverse() error: %d", err);
    return 0;
  }
  return size;
}
#endif

uint32_t DataStore::getStorageUsedKb() const {
#if defined(ESP32)
  return SPIFFS.usedBytes() / 1024;
#elif defined(RP2040_PLATFORM)
  FSInfo info;
  info.usedBytes = 0;
  _fs->info(info);
  return info.usedBytes / 1024;
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  FILESYSTEM* ccfs = _getContactsChannelsFS();
  lfs_t* lfs = ccfs ? ccfs->_getFS() : nullptr;
  if (!lfs || !lfs->cfg) return 0;
  const lfs_config* config = lfs->cfg;
  int usedBlockCount = _getLfsUsedBlockCount(ccfs);
  int usedBytes = config->block_size * usedBlockCount;
  return usedBytes / 1024;
#else
  return 0;
#endif
}

uint32_t DataStore::getStorageTotalKb() const {
#if defined(ESP32)
  return SPIFFS.totalBytes() / 1024;
#elif defined(RP2040_PLATFORM)
  FSInfo info;
  info.totalBytes = 0;
  _fs->info(info);
  return info.totalBytes / 1024;
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  FILESYSTEM* ccfs = _getContactsChannelsFS();
  lfs_t* lfs = ccfs ? ccfs->_getFS() : nullptr;
  if (!lfs || !lfs->cfg) return 0;
  const lfs_config* config = lfs->cfg;
  int totalBytes = config->block_size * config->block_count;
  return totalBytes / 1024;
#else
  return 0;
#endif
}

File DataStore::openRead(const char* filename) {
  return openRead(_fs, filename);
}

File DataStore::openRead(FILESYSTEM* fs, const char* filename) {
  // saveFileSafely() writes "<name>.tmp" and renames it; where the rename cannot replace a file (SPIFFS)
  // the old one is removed first, so a power cut right there leaves only the .tmp: take it back
  if (!fs->exists(filename)) {
    char tmp_name[48];
    snprintf(tmp_name, sizeof(tmp_name), "%s.tmp", filename);
    if (fs->exists(tmp_name)) fs->rename(tmp_name, filename);
  }
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(filename, FILE_O_READ);
#elif defined(RP2040_PLATFORM)
  return fs->open(filename, "r");
#else
  return fs->open(filename, "r", false);
#endif
}

int DataStore::loadSmallFile(const char* filename, uint8_t* dest, int max_len) {
  File file = openRead(_fs, filename);
  if (!file) return -1;
  int n = file.read(dest, max_len);
  file.close();
  return n < 0 ? 0 : n;
}

bool DataStore::saveSmallFile(const char* filename, const uint8_t* src, int len) {
  return saveFileSafely(_fs, filename, [&](File& file) { return file.write(src, len) == (size_t)len; });
}

File DataStore::openDataAppend(const char* filename) {
  FILESYSTEM* fs = _getContactsChannelsFS();
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(filename, FILE_O_WRITE);   // opens at the end
#elif defined(RP2040_PLATFORM)
  return fs->open(filename, "a");
#else
  return fs->open(filename, "a", true);
#endif
}

File DataStore::openDataWrite(const char* filename) {
  return openWrite(_getContactsChannelsFS(), filename);
}

bool DataStore::removeFile(const char* filename) {
  return _fs->remove(filename);
}

bool DataStore::removeFile(FILESYSTEM* fs, const char* filename) {
  return fs != nullptr && fs->remove(filename);   // no ExtraFS on this board
}

bool DataStore::formatFileSystem() {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  if (_fsExtra == nullptr) {
    return _fs->format();
  } else {
    return _fs->format() && _fsExtra->format();
  }
#elif defined(RP2040_PLATFORM)
  return LittleFS.format();
#elif defined(ESP32)
  bool fs_success = ((fs::SPIFFSFS *)_fs)->format();
  esp_err_t nvs_err = nvs_flash_erase(); // no need to reinit, will be done by reboot
  return fs_success && (nvs_err == ESP_OK);
#else
  #error "need to implement format()"
#endif
}

bool DataStore::loadMainIdentity(mesh::LocalIdentity &identity) {
  return identity_store.load("_main", identity);
}

bool DataStore::saveMainIdentity(const mesh::LocalIdentity &identity) {
  return identity_store.save("_main", identity);
}

void DataStore::loadPrefs(NodePrefs& prefs) {
  // only open what is there; openRead() takes back the .tmp of an interrupted save
  if (_fs->exists("/prefs.json") || _fs->exists("/prefs.json.tmp")) {
    File file = openRead(_fs, "/prefs.json");
    if (file) {
      prefs.loadSerial(file);   // new Serial prefs
      file.close();
      return;
    }
  }
  if (_fs->exists("/new_prefs")) {
    loadPrefsInt("/new_prefs", prefs);
    if (savePrefs(prefs)) {                // save to new format
      //_fs->remove("/new_prefs"); // remove old
    }
  }
}

void DataStore::loadPrefsInt(const char *filename, NodePrefs& _prefs) {
  File file = openRead(_fs, filename);
  if (file) {
    uint8_t pad[8];

    bool ok = (file.read((uint8_t *)&_prefs.airtime_factor, sizeof(float)) == sizeof(float));             // 0
    if (ok) {
      int n = file.read((uint8_t *)_prefs.node_name, sizeof(_prefs.node_name));                          // 4
      _prefs.node_name[sizeof(_prefs.node_name) - 1] = 0;
      if (n != (int)sizeof(_prefs.node_name)) {
        if (n > 0) _prefs.node_name[n] = 0;   // nothing read: keep the default
        ok = false;
      }
    }
    ok = ok && (file.read(pad, 4) == 4);                                                                 // 36
    ok = ok && (file.read((uint8_t *)&_prefs.node_lat, sizeof(_prefs.node_lat)) == sizeof(_prefs.node_lat)); // 40
    ok = ok && (file.read((uint8_t *)&_prefs.node_lon, sizeof(_prefs.node_lon)) == sizeof(_prefs.node_lon)); // 48
    ok = ok && (file.read((uint8_t *)&_prefs.freq, sizeof(_prefs.freq)) == sizeof(_prefs.freq));         // 56
    ok = ok && (file.read((uint8_t *)&_prefs.sf, sizeof(_prefs.sf)) == sizeof(_prefs.sf));               // 60
    ok = ok && (file.read((uint8_t *)&_prefs.cr, sizeof(_prefs.cr)) == sizeof(_prefs.cr));               // 61
    ok = ok && (file.read((uint8_t *)&_prefs._client_repeat, sizeof(_prefs._client_repeat)) == sizeof(_prefs._client_repeat)); // 62
    ok = ok && (file.read((uint8_t *)&_prefs.manual_add_contacts, sizeof(_prefs.manual_add_contacts)) == sizeof(_prefs.manual_add_contacts)); // 63
    ok = ok && (file.read((uint8_t *)&_prefs.bw, sizeof(_prefs.bw)) == sizeof(_prefs.bw));               // 64
    ok = ok && (file.read((uint8_t *)&_prefs.tx_power_dbm, sizeof(_prefs.tx_power_dbm)) == sizeof(_prefs.tx_power_dbm)); // 68
    ok = ok && (file.read((uint8_t *)&_prefs.telemetry_mode_base, sizeof(_prefs.telemetry_mode_base)) == sizeof(_prefs.telemetry_mode_base)); // 69
    ok = ok && (file.read((uint8_t *)&_prefs.telemetry_mode_loc, sizeof(_prefs.telemetry_mode_loc)) == sizeof(_prefs.telemetry_mode_loc)); // 70
    ok = ok && (file.read((uint8_t *)&_prefs.telemetry_mode_env, sizeof(_prefs.telemetry_mode_env)) == sizeof(_prefs.telemetry_mode_env)); // 71
    ok = ok && (file.read((uint8_t *)&_prefs.rx_delay_base, sizeof(_prefs.rx_delay_base)) == sizeof(_prefs.rx_delay_base)); // 72
    ok = ok && (file.read((uint8_t *)&_prefs.advert_loc_policy, sizeof(_prefs.advert_loc_policy)) == sizeof(_prefs.advert_loc_policy)); // 76
    ok = ok && (file.read((uint8_t *)&_prefs.multi_acks, sizeof(_prefs.multi_acks)) == sizeof(_prefs.multi_acks)); // 77
    ok = ok && (file.read((uint8_t *)&_prefs.path_hash_mode, sizeof(_prefs.path_hash_mode)) == sizeof(_prefs.path_hash_mode)); // 78
    ok = ok && (file.read(pad, 1) == 1);                                                                 // 79
    ok = ok && (file.read((uint8_t *)&_prefs.ble_pin, sizeof(_prefs.ble_pin)) == sizeof(_prefs.ble_pin)); // 80
    ok = ok && (file.read((uint8_t *)&_prefs.buzzer_quiet, sizeof(_prefs.buzzer_quiet)) == sizeof(_prefs.buzzer_quiet)); // 84
    ok = ok && (file.read((uint8_t *)&_prefs.gps_enabled, sizeof(_prefs.gps_enabled)) == sizeof(_prefs.gps_enabled)); // 85
    ok = ok && (file.read((uint8_t *)&_prefs.gps_interval, sizeof(_prefs.gps_interval)) == sizeof(_prefs.gps_interval)); // 86
    ok = ok && (file.read((uint8_t *)&_prefs.autoadd_config, sizeof(_prefs.autoadd_config)) == sizeof(_prefs.autoadd_config)); // 87
    ok = ok && (file.read((uint8_t *)&_prefs.autoadd_max_hops, sizeof(_prefs.autoadd_max_hops)) == sizeof(_prefs.autoadd_max_hops)); // 88
    ok = ok && (file.read((uint8_t *)&_prefs.rx_boosted_gain, sizeof(_prefs.rx_boosted_gain)) == sizeof(_prefs.rx_boosted_gain)); // 89
    if (ok) {
      int n = file.read((uint8_t *)_prefs.default_scope_name, sizeof(_prefs.default_scope_name));        // 90
      _prefs.default_scope_name[sizeof(_prefs.default_scope_name) - 1] = 0;
      if (n != (int)sizeof(_prefs.default_scope_name)) {
        if (n > 0) _prefs.default_scope_name[n] = 0;   // nothing read: keep the default
        ok = false;
      }
    }
    ok = ok && (file.read((uint8_t *)_prefs.default_scope_key, sizeof(_prefs.default_scope_key)) == sizeof(_prefs.default_scope_key)); // 121

    // migrate old fields
    _prefs.setRepeatEn(_prefs._client_repeat != 0);

    file.close();
  }
}

bool DataStore::savePrefs(NodePrefs& _prefs) {
  return saveFileSafely(_fs, "/prefs.json", [&](File& file) { return _prefs.saveSerial(file); });
}

void DataStore::loadContacts(DataStoreHost* host) {
File file = openRead(_getContactsChannelsFS(), "/contacts3");
    if (file) {
      bool full = false;
      while (!full) {
        ContactInfo c;
        uint8_t pub_key[32];
        uint8_t unused;

        bool success = (file.read(pub_key, 32) == 32);
        success = success && (file.read((uint8_t *)&c.name, 32) == 32);
        success = success && (file.read(&c.type, 1) == 1);
        success = success && (file.read(&c.flags, 1) == 1);
        success = success && (file.read(&unused, 1) == 1);
        success = success && (file.read((uint8_t *)&c.sync_since, 4) == 4); // was 'reserved'
        success = success && (file.read((uint8_t *)&c.out_path_len, 1) == 1);
        success = success && (file.read((uint8_t *)&c.last_advert_timestamp, 4) == 4);
        success = success && (file.read(c.out_path, 64) == 64);
        success = success && (file.read((uint8_t *)&c.lastmod, 4) == 4);
        success = success && (file.read((uint8_t *)&c.gps_lat, 4) == 4);
        success = success && (file.read((uint8_t *)&c.gps_lon, 4) == 4);

        if (!success) break; // EOF

        c.name[sizeof(c.name) - 1] = 0;   // corrupt entry must not leave an unterminated name
        if (c.out_path_len != OUT_PATH_UNKNOWN && !mesh::Packet::isValidPathLen(c.out_path_len)) {
          c.out_path_len = OUT_PATH_UNKNOWN;   // corrupt entry, fall back to flood
        }
        c.id = mesh::Identity(pub_key);
        if (!host->onContactLoaded(c)) full = true;
      }
      file.close();
    }
}

bool DataStore::saveContacts(DataStoreHost* host, bool (*filter)(const ContactInfo& c)) {
  return saveFileSafely(_getContactsChannelsFS(), "/contacts3", [&](File& file) {
    uint32_t idx = 0;
    ContactInfo c;
    uint8_t unused = 0;

    while (host->getContactForSave(idx, c)) {
      if (filter && !filter(c)) {
        idx++;  // advance to next contact
        continue;
      }
      bool success = (file.write(c.id.pub_key, 32) == 32);
      success = success && (file.write((uint8_t *)&c.name, 32) == 32);
      success = success && (file.write(&c.type, 1) == 1);
      success = success && (file.write(&c.flags, 1) == 1);
      success = success && (file.write(&unused, 1) == 1);
      success = success && (file.write((uint8_t *)&c.sync_since, 4) == 4);
      success = success && (file.write((uint8_t *)&c.out_path_len, 1) == 1);
      success = success && (file.write((uint8_t *)&c.last_advert_timestamp, 4) == 4);
      success = success && (file.write(c.out_path, 64) == 64);
      success = success && (file.write((uint8_t *)&c.lastmod, 4) == 4);
      success = success && (file.write((uint8_t *)&c.gps_lat, 4) == 4);
      success = success && (file.write((uint8_t *)&c.gps_lon, 4) == 4);

      if (!success) return false; // write failed, keep the previous file

      idx++;  // advance to next contact
    }
    return true;
  });
}

void DataStore::loadChannels(DataStoreHost* host) {
    File file = openRead(_getContactsChannelsFS(), "/channels2");
    if (file) {
      bool full = false;
      uint8_t channel_idx = 0;
      while (!full) {
        ChannelDetails ch;
        uint8_t unused[4];

        bool success = (file.read(unused, 4) == 4);
        success = success && (file.read((uint8_t *)ch.name, 32) == 32);
        success = success && (file.read((uint8_t *)ch.channel.secret, 32) == 32);

        if (!success) break; // EOF

        ch.name[sizeof(ch.name) - 1] = 0;
        if (host->onChannelLoaded(channel_idx, ch)) {
          channel_idx++;
        } else {
          full = true;
        }
      }
      file.close();
    }
}

bool DataStore::saveChannels(DataStoreHost* host) {
  return saveFileSafely(_getContactsChannelsFS(), "/channels2", [&](File& file) {
    uint8_t channel_idx = 0;
    ChannelDetails ch;
    uint8_t unused[4];
    memset(unused, 0, 4);

    while (host->getChannelForSave(channel_idx, ch)) {
      bool success = (file.write(unused, 4) == 4);
      success = success && (file.write((uint8_t *)ch.name, 32) == 32);
      success = success && (file.write((uint8_t *)ch.channel.secret, 32) == 32);

      if (!success) return false; // write failed, keep the previous file
      channel_idx++;
    }
    return true;
  });
}

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)

#define MAX_ADVERT_PKT_LEN   (2 + 32 + PUB_KEY_SIZE + 4 + SIGNATURE_SIZE + MAX_ADVERT_DATA_SIZE)

struct BlobRec {
  uint32_t timestamp;
  uint8_t  key[7];
  uint8_t  len;
  uint8_t  data[MAX_ADVERT_PKT_LEN];
};

void DataStore::checkAdvBlobFile() {
  if (!_getContactsChannelsFS()->exists("/adv_blobs")) {
    File file = openWrite(_getContactsChannelsFS(), "/adv_blobs");
    if (file) {
      BlobRec zeroes;
      memset(&zeroes, 0, sizeof(zeroes));
      for (int i = 0; i < MAX_BLOBRECS; i++) {     // pre-allocate to fixed size
        file.write((uint8_t *) &zeroes, sizeof(zeroes));
      }
      file.close();
    }
  }
}

void DataStore::migrateToSecondaryFS() {
  if (_fsExtra == nullptr) return;

  // migrate old adv_blobs, contacts3 and channels2 files to secondary FS if they don't already exist
  if (!_fsExtra->exists("/adv_blobs") && _fs->exists("/adv_blobs")) {
    File oldAdvBlobs = openRead(_fs, "/adv_blobs");
    if (oldAdvBlobs) {
      uint32_t src_size = oldAdvBlobs.size();
      File newAdvBlobs = openWrite(_fsExtra, "/adv_blobs");
      bool write_ok = false;
      if (newAdvBlobs) {
        write_ok = true;
        BlobRec rec;
        size_t count = 0;

        // Copy BlobRecs from old to new
        while (count < MAX_BLOBRECS && oldAdvBlobs.read((uint8_t *)&rec, sizeof(rec)) == sizeof(rec)) {
          newAdvBlobs.seek(count * sizeof(BlobRec));
          if (newAdvBlobs.write((uint8_t *)&rec, sizeof(rec)) != sizeof(rec)) {
            write_ok = false;
            break;
          }
          count++;
        }
        newAdvBlobs.close();
      }
      oldAdvBlobs.close();

      bool verified = false;
      if (write_ok && _fsExtra->exists("/adv_blobs")) {
        File check = openReadRaw(_fsExtra, "/adv_blobs");
        if (check) {
          verified = (check.size() == src_size);
          check.close();
        }
      }
      if (verified) {
        _fs->remove("/adv_blobs");
      } else {
        _fsExtra->remove("/adv_blobs");
      }
    }
  }

  auto copyToSecondary = [&](const char* name) {
    if (!_fsExtra->exists(name) && _fs->exists(name)) {
      File oldFile = openRead(_fs, name);
      if (!oldFile) return;
      uint32_t src_size = oldFile.size();
      File newFile = openWrite(_fsExtra, name);
      bool write_ok = false;
      if (newFile) {
        write_ok = true;
        uint8_t buf[64];
        int n;
        while ((n = oldFile.read(buf, sizeof(buf))) > 0) {
          if (newFile.write(buf, n) != (size_t)n) {
            write_ok = false;
            break;
          }
        }
        if (n < 0) write_ok = false;
        newFile.close();
      }
      oldFile.close();

      bool verified = false;
      if (write_ok && _fsExtra->exists(name)) {
        File check = openReadRaw(_fsExtra, name);
        if (check) {
          verified = (check.size() == src_size);
          check.close();
        }
      }
      if (verified) {
        _fs->remove(name);
      } else {
        _fsExtra->remove(name);
      }
    }
  };

  copyToSecondary("/contacts3");
  copyToSecondary("/channels2");

  // cleanup nodes which have been testing the extra fs, copy _main.id and new_prefs back to primary
  auto copyBackToPrimary = [&](const char* name) {
    if (_fsExtra->exists(name)) {
      File oldFile = openRead(_fsExtra, name);
      if (!oldFile) return;
      uint32_t src_size = oldFile.size();
      char tmp_name[32];
      snprintf(tmp_name, sizeof(tmp_name), "%s.tmp", name);
      File tmpFile = openWrite(_fs, tmp_name);
      bool write_ok = false;
      if (tmpFile) {
        write_ok = true;
        uint8_t buf[64];
        int n;
        while ((n = oldFile.read(buf, sizeof(buf))) > 0) {
          if (tmpFile.write(buf, n) != (size_t)n) {
            write_ok = false;
            break;
          }
        }
        if (n < 0) write_ok = false;
        tmpFile.close();
      }
      oldFile.close();

      bool verified = false;
      if (write_ok && _fs->exists(tmp_name)) {
        File check = openReadRaw(_fs, tmp_name);
        if (check) {
          verified = (check.size() == src_size);
          check.close();
        }
      }
      // LittleFS rename atomically replaces the destination
      if (verified && _fs->rename(tmp_name, name)) {
        _fsExtra->remove(name);
      } else {
        _fs->remove(tmp_name);
      }
    }
  };

  copyBackToPrimary("/_main.id");
  copyBackToPrimary("/new_prefs");

  // remove files from primary only if the secondary copy is already present
  if (_fsExtra->exists("/adv_blobs") && _fs->exists("/adv_blobs")) {
    _fs->remove("/adv_blobs");
  }
  if (_fsExtra->exists("/contacts3") && _fs->exists("/contacts3")) {
    _fs->remove("/contacts3");
  }
  if (_fsExtra->exists("/channels2") && _fs->exists("/channels2")) {
    _fs->remove("/channels2");
  }
}

uint8_t DataStore::getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) {
  if (_blobs_disabled) return 0;
  BLOB_BUSY(1);
  File file = openRead(_getContactsChannelsFS(), "/adv_blobs");
  uint8_t len = 0;  // 0 = not found
  if (file) {
    BlobRec tmp;
    while (file.read((uint8_t *) &tmp, sizeof(tmp)) == sizeof(tmp)) {
      if (memcmp(key, tmp.key, sizeof(tmp.key)) == 0) {  // only match by 7 byte prefix
        len = tmp.len <= sizeof(tmp.data) ? tmp.len : 0;   // corrupt record: treat as not found
        memcpy(dest_buf, tmp.data, len);
        break;
      }
    }
    file.close();
  }
  BLOB_BUSY(0);
  return len;
}

bool DataStore::putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], uint8_t len) {
  if (len < PUB_KEY_SIZE+4+SIGNATURE_SIZE || len > MAX_ADVERT_PKT_LEN) return false;
  if (_blobs_disabled) return false;
  BLOB_BUSY(1);
  checkAdvBlobFile();
  File file = _getContactsChannelsFS()->open("/adv_blobs", FILE_O_WRITE);
  if (file) {
    uint32_t pos = 0, found_pos = 0;
    uint32_t min_timestamp = 0xFFFFFFFF;

    // search for matching key OR evict by oldest timestamp
    BlobRec tmp;
    file.seek(0);
    while (file.read((uint8_t *) &tmp, sizeof(tmp)) == sizeof(tmp)) {
      if (memcmp(key, tmp.key, sizeof(tmp.key)) == 0) {  // only match by 7 byte prefix
        found_pos = pos;
        break;
      }
      if (tmp.timestamp < min_timestamp) {
        min_timestamp = tmp.timestamp;
        found_pos = pos;
      }

      pos += sizeof(tmp);
    }

    memcpy(tmp.key, key, sizeof(tmp.key));  // just record 7 byte prefix of key
    memcpy(tmp.data, src_buf, len);
    tmp.len = len;
    tmp.timestamp = _clock->getCurrentTime();

    file.seek(found_pos);
    file.write((uint8_t *) &tmp, sizeof(tmp));

    file.close();
    BLOB_BUSY(0);
#if defined(NRF52_PLATFORM)
    _blob_guard.hangs = 0;   // a good write: the store works again
#endif
    return true;
  }
  BLOB_BUSY(0);
  return false; // error
}
bool DataStore::deleteBlobByKey(const uint8_t key[], int key_len) {
  return true; // this is just a stub on NRF52/STM32 platforms
}
#else
inline bool makeBlobPath(const uint8_t key[], int key_len, char* path, size_t path_size) {
  if (key_len <= 0 || path_size == 0) {
    if (path_size > 0) path[0] = '\0';
    return false;
  }
  char fname[18];
  if (key_len > 8) key_len = 8; // just use first 8 bytes (prefix)
  mesh::Utils::toHex(fname, key, key_len);
  snprintf(path, path_size, "/bl/%s", fname);
  return true;
}

uint8_t DataStore::getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) {
  char path[64];
  if (!makeBlobPath(key, key_len, path, sizeof(path))) return 0;

  if (_fs->exists(path)) {
    File f = openRead(_fs, path);
    if (f) {
      int len = f.read(dest_buf, 255); // MAX 255 byte blob len supported; caller dest_buf must be >= 255 bytes
      f.close();
      if (len < 0) len = 0;
      return len;
    }
  }
  return 0; // not found
}

bool DataStore::putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], uint8_t len) {
  char path[64];
  if (!makeBlobPath(key, key_len, path, sizeof(path))) return false;

  File f = openWrite(_fs, path);
  if (f) {
    int n = f.write(src_buf, len);
    f.close();
    if (n == len) return true; // success!

    _fs->remove(path); // blob was only partially written!
  }
  return false; // error
}

bool DataStore::deleteBlobByKey(const uint8_t key[], int key_len) {
  char path[64];
  if (!makeBlobPath(key, key_len, path, sizeof(path))) return false;

  _fs->remove(path);
  
  return true; // return true even if file did not exist
}
#endif
