#include "MyMesh.h"
#include <helpers/OtaIdent.h>
#include <helpers/SmartMppt.h>
#include <algorithm>
#include <helpers/sensors/LPPDataHelpers.h>
#include <helpers/UTF8Helpers.h>
#include <helpers/FsInfo.h>
#if defined(NRF52_PLATFORM)
  #include <flash/flash_cache.h>   // our InternalFS (arch/nrf52/libs/nrf52_internalfs): page write counters
  #include <flash/flash_nrf5x.h>
  #include <InternalFileSystem.h>
  #include <helpers/nrf52/Watchdog.h>
#endif

// the `charger` / `mppt` commands of the CN3791 board (handleCn3791Charger) are built with the BQ25798 ones only
#if defined(SOLAR_MPPT_PWM_PIN) && !(ENV_INCLUDE_BQ25798 && SOLAR_BOARD_AUTO)
#error "SOLAR_MPPT_PWM_PIN (CN3791 board) needs -D ENV_INCLUDE_BQ25798=1 and -D SOLAR_BOARD_AUTO=1: the charger commands are built only then"
#endif

#define RADIO_SWITCH_WAIT_MAX    10000   // a radio settings switch waits this long at most for sending to finish

#ifdef WITH_LORA_OTA
  #if defined(NRF52_PLATFORM)
    #include <helpers/nrf52/NRF52OtaTarget.h>
    static NRF52OtaTarget ota_target;
    #ifdef OTA_RESCUE
      #include <helpers/nrf52/RescueSlot.h>
      static NRF52RescueSlotTarget rescue_slot;   // OTA_BEGIN_RESCUE: the rescue firmware's place
    #endif
    #ifdef QSPI_STORAGE
      static QspiStorage qspi;   // the new image and the mailbox go to the board's external flash
    #endif
  #elif defined(ESP32)
    #include <helpers/esp32/ESP32OtaTarget.h>
    static ESP32OtaTarget ota_target;
    // the Arduino core leaves a new image 'pending verify' instead of keeping it at once (see otaLoop)
    extern "C" bool verifyRollbackLater() { return true; }
  #endif
  // A login or a console command confirms a new image before `selftest` could say so: for an hour after
  // that the self test still shows it was new ("ota=on,fresh"), so the app can tell.
  #define OTA_FRESH_MILLIS  (60 * 60 * 1000UL)
  static unsigned long ota_confirmed_at = 0;   // millis when confirmed in this boot
  static bool ota_confirmed_fresh = false;
  static void confirmOta() {
    if (ota_target.isUnconfirmed()) {
      ota_confirmed_at = millis();
      ota_confirmed_fresh = true;
    }
    ota_target.confirm();
  }
  static bool otaFresh() {
    if (!ota_confirmed_fresh) return false;
    if (millis() - ota_confirmed_at < OTA_FRESH_MILLIS) return true;
    ota_confirmed_fresh = false;
    return false;
  }
  #define OTA_SIDE_RADIO_DELAY   2500                 // the BEGIN reply goes out on the normal radio first
  #define OTA_RESTORE_DELAY      1500                 // the last reply goes out on the side radio first
  #define OTA_COMMIT_DELAY       10000                // the END reply goes out (and is repeated if lost) before the reboot
  #define OTA_MAX_SIDE_MILLIS    (60 * 60 * 1000UL)   // hard limit on the side radio, whatever happens
  #define OTA_CONFIRM_MILLIS     (10 * 60 * 1000UL)   // a new image whose radio sent and heard a packet by now is kept
  #define OTA_ON_FILE            "/ota_on"            // `set ota on`: OTA is off until then
  #ifndef OTA_MIN_BATT_MV
    #define OTA_MIN_BATT_MV      3700                 // below this (on battery) the copy at the end waits
  #endif
  #ifndef OTA_MIN_BATT_MV_LFP
    #define OTA_MIN_BATT_MV_LFP  3250                 // ... for a LiFePO4 cell (`charger chem lifepo4`)
  #endif
#endif

/* ------------------------------ Config -------------------------------- */

#ifndef LORA_FREQ
  #define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
  #define LORA_BW 250
#endif
#ifndef LORA_SF
  #define LORA_SF 10
#endif
#ifndef LORA_CR
  #define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
  #define LORA_TX_POWER 20
#endif

#ifndef ADVERT_NAME
  #define ADVERT_NAME "repeater"
#endif
#ifndef ADVERT_LAT
  #define ADVERT_LAT 0.0
#endif
#ifndef ADVERT_LON
  #define ADVERT_LON 0.0
#endif

#ifndef ADMIN_PASSWORD
  #define ADMIN_PASSWORD "password"
#endif

#ifndef SERVER_RESPONSE_DELAY
  #define SERVER_RESPONSE_DELAY 300
#endif
// On temporary radio settings (the OTA side channel, `tempradio`) only the admin's app is there: no one to
// leave room for, so replies go out at once (the companion is back in rx a few ms after it sent)
#define TEMP_RADIO_REPLY_DELAY  50
#define TEMP_RADIO_REPLY_DELAY_FSK 150   // GFSK: a preamble of a few ms, the companion must be listening again by then
#define TEMP_RADIO_OFF_DELAY    500    // `tempradio off`: then back (the switch also waits for the reply to go out)

#ifndef TXT_ACK_DELAY
  #define TXT_ACK_DELAY 200
#endif

#ifndef SENSOR_READ_INTERVAL_SECS
  #define SENSOR_READ_INTERVAL_SECS  60
#endif

#ifndef TELEM_SUBSCRIBE_MAX_SECS
  #define TELEM_SUBSCRIBE_MAX_SECS  3600
#endif

#define FIRMWARE_VER_LEVEL       2

#define REQ_TYPE_GET_STATUS         0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE         0x02
#define REQ_TYPE_GET_TELEMETRY_DATA 0x03
#define REQ_TYPE_GET_ACCESS_LIST    0x05
#define REQ_TYPE_GET_NEIGHBOURS     0x06
#define REQ_TYPE_GET_OWNER_INFO     0x07     // FIRMWARE_VER_LEVEL >= 2

#define REQ_TYPE_SUBSCRIBE           0x08
#define REQ_TYPE_UNSUBSCRIBE         0x09

#define RESP_SERVER_LOGIN_OK        0 // response to ANON_REQ

#define ANON_REQ_TYPE_REGIONS      0x01
#define ANON_REQ_TYPE_OWNER        0x02
#define ANON_REQ_TYPE_BASIC        0x03   // just remote clock

#define CLI_REPLY_DELAY_MILLIS      600

#define LAZY_CONTACTS_WRITE_DELAY    5000
#ifdef WITH_MAILBOX
  #define MAILBOX_FIRST_DELAY        2000   // after the owner's advert
  #define MAILBOX_SEND_GAP           2500   // between kept messages
  #define MAILBOX_EXPIRE_EVERY     600000
  #define MAILBOX_LEARN_TIME       120000
  #define MAILBOX_ACK_WAIT          10000   // an unproven owner: its ACK for a message handed over, this soon
  #define MAILBOX_RETRY_UNPROVEN    60000   // and not more often than this per owner
#endif
#define PSAVE_FILE               "/psave"
#define PSAVE_CHECK_EVERY        60000   // a battery reading for the power steps
#define PSAVE_OFF_CHECK_EVERY   600000   // in the 'off' step: is the battery back?
#define PSAVE_OFF_WAKE_MV          150   // ... this much above the 'off' limit (or external power)
#define RESCUE_OFF_BELOW_CRIT_MV   150   // the rescue firmware's limit when 'off' is not used: this far under 'critical'
#define BATT_CAP_FILE            "/batt_cap"
#define BATT_EST_FILE            "/batt_est"     // the capacity estimate from rest points: mAh, weight, samples
#define CHARGER_FILE             "/charger"
#define SOLAR_BOARD_FILE         "/board"        // the solar board kept (SOLAR_BOARD_AUTO), one byte
#define MPPT_FILE                "/mppt"         // solar panel set-point (SolarMppt.h): auto / off / fixed volts, ichg limit
#define IBATCAL_FILE             "/ibatcal"      // IBAT calibration curve (IbatCal.h)
#define IBATCAL_TMP              "/ibatcal.tmp"
#define IBUSCAL_FILE             "/ibuscal"      // IBUS (solar input) calibration curve, `charger ina sun`
#define IBUSCAL_TMP              "/ibuscal.tmp"
#ifdef WITH_TELEMETRY_HISTORY
  #define HISTORY_FILE           "/tele_hist"
  #define HISTORY_TMP            "/tele_hist.tmp"
  #define HISTORY_SAVE_EVERY   3600000UL   // flash wear: once an hour
  #define REQ_TYPE_GET_TELEMETRY_HISTORY 0x41   // our own: see TelemetryHistory::formatReply()
#endif
#ifdef WITH_LORA_OTA
  #define OTA_PROBE_MILLIS     (5 * 60 * 1000UL)    // an unconfirmed new firmware sends an advert by now
  #define OTA_GIVEUP_MILLIS    (60 * 60 * 1000UL)   // ... and is rolled back if its radio did not work by now
#endif

static MyMesh* the_instance = NULL;

// a small file written whole: to a temp file first, renamed over the old one when all of it was written
struct FsWriter {
  File& f;
  bool ok = true;
  FsWriter(File& file) : f(file) { }
  void write(const uint8_t* p, int n) { if (f.write(p, n) != (size_t)n) ok = false; }
  int read(uint8_t* p, int n) { return f.read(p, n); }
};

static File openForRead(FILESYSTEM* fs, const char* name) {
#if defined(RP2040_PLATFORM)
  return fs->open(name, "r");
#else
  return fs->open(name);
#endif
}

static File openForWrite(FILESYSTEM* fs, const char* name) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return fs->open(name, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return fs->open(name, "w");
#else
  return fs->open(name, "w", true);
#endif
}

static void recoverSmallFile(FILESYSTEM* fs, const char* name) {
  char tmp[64];
  int n = snprintf(tmp, sizeof(tmp), "%s.tmp", name);
  if (n > 0 && n < (int)sizeof(tmp) && !fs->exists(name) && fs->exists(tmp)) {
    fs->rename(tmp, name);
  }
}

// what the boot check found (selftest `fs=`, `fs`)
#define FS_BOOT_OK        0
#define FS_BOOT_FIXED     1   // damaged: repaired at this start
#define FS_BOOT_DAMAGED   2   // damaged, left as it was (battery too low for the repair)
#define FS_BOOT_RESTORED  3   // whole, but the identity or the settings were missing: put back from the safe copy
#define FS_BOOT_RAM       4   // the flash can be neither mounted nor formatted: a file system in RAM, filled from the
                              // safe copy (nothing survives a restart but what the safe copy takes)
static uint8_t fs_boot_state = FS_BOOT_OK;
static uint8_t fs_boot_files = 0;   // files put back (FIXED: from the safe copy; RESTORED: all)

// the safe copy of the identity and the settings in the external flash: see "the safe copy" in the fs section
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  #define FS_SAFE_COPY
  #include <helpers/nrf52/QspiRing.h>
  #define SAFE_DIR        0xFFFF
  #define SAFE_EVERY_MS   (10 * 60 * 1000UL)
  #define SAFE_SOON_MS    20000UL
  static QspiRing safe_ring(qspi, QSPI_SAFE_ADDR, QSPI_SAFE_SLOT, QSPI_SAFE_SLOTS, 0x31464153);   // "SAF1"
  static unsigned long safe_copy_at = 0;   // millis of the next check, 0: none planned
#endif

// nRF52: true when every write so far is really in the flash. A file's close() does not say when the page
// write behind it failed (our InternalFS keeps that page in RAM and reads keep seeing it), so a write that
// matters is checked with this.
static bool fsFlushed() {
#if defined(NRF52_PLATFORM)
  if (InternalFS.inRam()) return true;   // nothing of it is on its way to the flash
  return flash_nrf5x_flush();
#else
  return true;
#endif
}

// false when littlefs is not mounted (a mount and a format both failed): its buffers are freed then, so not even
// exists() or open() may be called
static bool fsMounted(FILESYSTEM* fs) {
#if defined(NRF52_PLATFORM)
  return fs != &InternalFS || InternalFS.isMounted();
#else
  (void)fs;
  return true;
#endif
}

#if defined(NRF52_PLATFORM)
// a format that fails leaves littlefs unmounted (its buffers freed): mount again, which erases and formats
static bool fsFormatMounted() {
  if (InternalFS.format() && InternalFS.isMounted()) return true;
  return InternalFS.begin() && InternalFS.isMounted();
}
#endif

static void safeCopySoon();   // a setting changed: the safe copy in the external flash follows (fs section)

static bool writeSmallFile(FILESYSTEM* fs, const char* name, const void* data, int len) {
  char tmp[64];
  int n = snprintf(tmp, sizeof(tmp), "%s.tmp", name);
  if (n <= 0 || n >= (int)sizeof(tmp) || len < 0 || !fsMounted(fs)) return false;
  fs->remove(tmp);
  File f = openForWrite(fs, tmp);
  if (!f) return false;
  bool ok = f.write((const uint8_t*)data, len) == (size_t)len;
  f.close();
  if (ok) {
    File check = openForRead(fs, tmp);
    ok = check && check.size() == (size_t)len;
    if (check) check.close();
  }
  if (ok) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM) || defined(RP2040_PLATFORM)
    ok = fs->rename(tmp, name);
#else
    ok = fs->rename(tmp, name);
    if (!ok) {
      fs->remove(name);
      ok = fs->rename(tmp, name);
    }
#endif
  }
  if (ok) ok = fsFlushed();   // close() and rename() do not report a page that did not write
  if (!ok) fs->remove(tmp);
  if (ok) safeCopySoon();
  return ok;
}

// bytes read (0 = no file or unreadable); for files that grew over time
static int readSmallFileLen(FILESYSTEM* fs, const char* name, void* data, int len) {
  if (!fsMounted(fs)) return 0;
  recoverSmallFile(fs, name);
  if (!fs->exists(name)) return 0;
  File f = openForRead(fs, name);
  if (!f) return 0;
  int n = f.read((uint8_t*)data, len);
  f.close();
  return n < 0 ? 0 : n;
}

static bool readSmallFile(FILESYSTEM* fs, const char* name, void* data, int len) {
  if (!fsMounted(fs)) return false;
  recoverSmallFile(fs, name);
  if (!fs->exists(name)) return false;
  File f = openForRead(fs, name);
  if (!f) return false;
  bool ok = f.read((uint8_t*)data, len) == len;
  f.close();
  return ok;
}

#ifdef WITH_LORA_OTA
// The SHA-256 of the running image, kept in a file so it is not hashed again after every restart.
// File: [img_size u32][key length u8][key][sha 32], exactly that long. The key is the commit plus the
// compile date and time of this file, so any rebuild makes an old file useless (only a change in another
// file of an incremental build is not seen, and then the image size usually differs anyway).
#define OTA_SHA_FILE "/ota_sha"
#define OTA_SHA_TMP  "/ota_sha.tmp"
#define OTA_SHA_KEY  FIRMWARE_COMMIT " " __DATE__ " " __TIME__

static bool otaShaLoad(void* ctx, uint32_t img_size, uint8_t* sha) {
  FILESYSTEM* fs = (FILESYSTEM*)ctx;
  const char* key = OTA_SHA_KEY;
  const size_t klen = strlen(key);
  const size_t want = 4 + 1 + klen + 32;
  uint8_t buf[4 + 1 + 64 + 32 + 1];   // a long key never matches: it is refused below
  recoverSmallFile(fs, OTA_SHA_FILE);
  if (klen > 64 || !fs->exists(OTA_SHA_FILE)) return false;
  File f = openForRead(fs, OTA_SHA_FILE);
  if (!f) return false;
  int n = f.read(buf, want + 1);      // one more than expected: a longer file is damaged too
  f.close();
  if (n != (int)want) return false;
  uint32_t size;
  memcpy(&size, buf, 4);
  if (size != img_size || buf[4] != klen || memcmp(&buf[5], key, klen) != 0) return false;
  memcpy(sha, &buf[5 + klen], 32);
  return true;
}

static void otaShaSave(void* ctx, uint32_t img_size, const uint8_t* sha) {
  FILESYSTEM* fs = (FILESYSTEM*)ctx;
  const char* key = OTA_SHA_KEY;
  const size_t klen = strlen(key);
  if (klen > 64) return;
  uint8_t buf[4 + 1 + 64 + 32];
  memcpy(buf, &img_size, 4);
  buf[4] = (uint8_t)klen;
  memcpy(&buf[5], key, klen);
  memcpy(&buf[5 + klen], sha, 32);
  writeSmallFile(fs, OTA_SHA_FILE, buf, 5 + klen + 32);
}

static void otaShaDrop(void* ctx) {
  FILESYSTEM* fs = (FILESYSTEM*)ctx;
  fs->remove(OTA_SHA_TMP);   // first: recoverSmallFile() would bring a stale copy back from it
  fs->remove(OTA_SHA_FILE);
}
#endif

void MyMesh::putNeighbour(const mesh::Identity &id, uint32_t timestamp, float snr, const char* name) {
#if MAX_NEIGHBOURS // check if neighbours enabled
  // find existing neighbour, else use least recently updated
  uint32_t oldest_timestamp = 0xFFFFFFFF;
  NeighbourInfo *neighbour = &neighbours[0];
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    // if neighbour already known, we should update it
    if (id.matches(neighbours[i].id)) {
      neighbour = &neighbours[i];
      break;
    }

    // otherwise we should update the least recently updated neighbour
    if (neighbours[i].heard_timestamp < oldest_timestamp) {
      neighbour = &neighbours[i];
      oldest_timestamp = neighbour->heard_timestamp;
    }
  }

  // update neighbour info
  if (!id.matches(neighbour->id)) {
    NeighbourNames::clearName(neighbour->name);
  }
  neighbour->id = id;
  neighbour->advert_timestamp = timestamp;
  neighbour->heard_timestamp = getRTCClock()->getCurrentTime();
  neighbour->snr = (int8_t)(snr * 4);
  NeighbourNames::setName(neighbour->name, name);
#else
  (void)id; (void)timestamp; (void)snr; (void)name;
#endif
}

// Longest response to 'request' that still fits: in a datagram, and - when the request came by flood -
// in the path return that answers it (createPathReturn() gives NULL for more, so nothing would be sent).
static int replyCap(const mesh::Packet* request) {
  int cap = MAX_PACKET_PAYLOAD - CIPHER_MAC_SIZE - (CIPHER_BLOCK_SIZE - 1);
  if (request && request->isRouteFlood()) {
    int flood_cap = MAX_COMBINED_PATH - 5 - request->getPathByteLen();
    if (flood_cap < cap) cap = flood_cap;
  }
  return cap;
}

uint8_t MyMesh::handleLoginReq(const mesh::Identity& sender, const uint8_t* secret, uint32_t sender_timestamp, const uint8_t* data, bool is_flood) {
  ClientInfo* client = NULL;
  if (data[0] == 0) {   // blank password, just check if sender is in ACL
    client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    if (client == NULL) {
    #if MESH_DEBUG
      MESH_DEBUG_PRINTLN("Login, sender not in ACL");
    #endif
    } else {
      if (sender_timestamp <= client->last_timestamp) {
        MESH_DEBUG_PRINTLN("Possible login replay attack!");
        return 0;
      }
      client->last_timestamp = sender_timestamp;
    }
  }
  if (client == NULL) {
    uint8_t perms;
    if (strcmp((char *)data, _prefs.password) == 0) { // check for valid admin password
      perms = PERM_ACL_ADMIN;
    } else if (_prefs.ro_password[0] && strcmp((char *)data, _prefs.ro_password) == 0) { // check read-only password
      perms = PERM_ACL_READ_ONLY;
    } else if (strcmp((char *)data, _prefs.guest_password) == 0) { // check guest password
      perms = PERM_ACL_GUEST;
    } else {
#if MESH_DEBUG
      MESH_DEBUG_PRINTLN("Invalid password: %s", data);
#endif
      return 0;
    }

    if (sender_timestamp == 0) return 0;   // never newer than a stored one: refused below, so no ACL slot for it
    bool shared_pw = perms != PERM_ACL_ADMIN;
    client = acl.putClient(sender, 0, shared_pw);  // add to contacts (if not already known)
    if (client == NULL) return 0;
    if (sender_timestamp <= client->last_timestamp) {
      MESH_DEBUG_PRINTLN("Possible login replay attack!");
      return 0;  // FATAL: client table is full -OR- replay attack
    }

    MESH_DEBUG_PRINTLN("Login success!");
    client->last_timestamp = sender_timestamp;
    if (!shared_pw || client->permissions == 0 || client->shared_login) {  // shared passwords don't change saved entries
      client->permissions &= ~PERM_ACL_ROLE_MASK;
      client->permissions |= perms;
      client->shared_login = shared_pw;
    }
    memcpy(client->shared_secret, secret, PUB_KEY_SIZE);

    if (!shared_pw) {   // keep number of FS writes to a minimum
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
    }
  }
  client->last_activity = getRTCClock()->getCurrentTime();

  if (is_flood) {
    client->out_path_len = OUT_PATH_UNKNOWN;  // need to rediscover out_path
  }

  uint32_t now = getRTCClock()->getCurrentTimeUnique();
  memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  reply_data[4] = RESP_SERVER_LOGIN_OK;
  reply_data[5] = 0;  // Legacy: was recommended keep-alive interval (secs / 16)
  reply_data[6] = client->isAdmin() ? 1 : 0;
#ifdef WITH_LORA_OTA
  if (client->isAdmin()) confirmOta();   // an admin got in: the new firmware works
#endif
  reply_data[7] = client->permissions;
  getRNG()->random(&reply_data[8], 4);   // random blob to help packet-hash uniqueness
  reply_data[12] = FIRMWARE_VER_LEVEL;  // New field

  return 13;  // reply length
}

uint8_t MyMesh::handleAnonRegionsReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)

    const int max_datagram = MAX_PACKET_PAYLOAD - CIPHER_MAC_SIZE - (CIPHER_BLOCK_SIZE - 1);
    return 8 + region_map.exportNamesTo((char *) &reply_data[8], max_datagram - 8, REGION_DENY_FLOOD);   // reply length
  }
  return 0;
}

uint8_t MyMesh::handleAnonOwnerReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)
    const int max_datagram = MAX_PACKET_PAYLOAD - CIPHER_MAC_SIZE - (CIPHER_BLOCK_SIZE - 1);
    snprintf((char *) &reply_data[8], max_datagram - 8, "%s\n%s", _prefs.node_name, _prefs.owner_info);

    return 8 + strlen((char *) &reply_data[8]);   // reply length
  }
  return 0;
}

uint8_t MyMesh::handleAnonClockReq(const mesh::Identity& sender, uint32_t sender_timestamp, const uint8_t* data) {
  if (anon_limiter.allow(rtc_clock.getCurrentTime())) {
    // request data has: {reply-path-len}{reply-path}
    reply_path_len = *data++;
    if (!mesh::Packet::isValidPathLen(reply_path_len)) return 0;  // reject - bad encoding

    mesh::Packet::writePath(reply_path, data, reply_path_len);
    // data += (uint8_t)reply_path_len * reply_path_hash_size;

    memcpy(reply_data, &sender_timestamp, 4);   // prefix with sender_timestamp, like a tag
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply_data[4], &now, 4);     // include our clock (for easy clock sync, and packet hash uniqueness)
    reply_data[8] = 0;  // features
#ifdef WITH_RS232_BRIDGE
    reply_data[8] |= 0x01;  // is bridge, type UART
#elif WITH_ESPNOW_BRIDGE
    reply_data[8] |= 0x03;  // is bridge, type ESP-NOW
#endif
    if (_prefs.disable_fwd) {   // is this repeater currently disabled
      reply_data[8] |= 0x80;  // is disabled
    }
    // TODO:  add some kind of moving-window utilisation metric, so can query 'how busy' is this repeater
    return 9;   // reply length
  }
  return 0;
}

// the battery: from a sensor that measures it (INA219) when there is one, else the board's own reading.
// With the battery INA226 (or, on a SOLAR_BOARD_AUTO build, a BQ25798) the sensor is the only source: the board has
// no battery connected there (the XIAO's BAT pad is open, its ADC reads noise), so 0 means unknown, and every
// caller treats 0 as "no reading": PowerSaver (under 2500 mV: no change, no battsave step), the OTA power check
// (under 1000 mV: allowed), status.
static uint16_t battMilliVolts() {
  uint16_t mv = sensors.getBatteryMilliVolts();
  if (mv || sensors.batteryOnlyFromSensor()) return mv;
  return board.getBattMilliVolts();
}

// external power: a charger chip that sees its panel (BQ25798) knows; else the board (USB). On
// xiao-solar-lite the XIAO's 5V pin is fed from SYS, so its own USB detection is always on.
static bool extPowered() {
  int e = sensors.externalPower();
  return e >= 0 ? e != 0 : board.isExternalPowered();
}

/* --------------------- Cayenne LPP helpers ----------------------------*/

static float findTelemValue(const uint8_t* buf, uint8_t size, uint8_t channel, uint8_t type, float def_value) {
  uint8_t i = 0;

  while (i + 2 < size) {
    // Get channel #
    uint8_t ch = buf[i];
    // Get data type
    uint8_t t = buf[i + 1];
    uint8_t sz = LPPData::getDataSize(t);
    if (sz == 0 || i + 2 + sz > size) break;

    if (ch == channel && t == type) {
      if (sz > 4) break;
      return LPPData::getFloat(&buf[i + 2], sz, LPPData::getMultiplier(t), LPPData::isSigned(t));
    }
    i += 2 + sz;  // skip
  }
  return def_value;   // not found
}

static uint8_t lppTruncate(const uint8_t* buf, uint8_t len, uint8_t max_len) {
  if (len <= max_len) return len;
  uint8_t i = 0;
  while (i + 2 < len) {
    uint8_t sz = LPPData::getDataSize(buf[i + 1]);
    if (sz == 0 || sz > 9 || i + 2 + sz > len || i + 2 + sz > max_len) break;
    i += 2 + sz;
  }
  return i;
}

/* ------------------ end Cayenne LPP helpers ----------------------*/

// a client with a live telemetry-push subscription (REQ_TYPE_SUBSCRIBE, not expired)
bool MyMesh::hasTelemSubscriber(uint32_t now) {
  for (int i = 0; i < acl.getNumClients(); i++) {
    auto c = acl.getClientByIdx(i);
    if (c->permissions != 0 && c->extra.sensor.scope_region_id != 0 && c->extra.sensor.min_deltas_len != 0
        && now <= c->extra.sensor.expiry_timestamp
        && region_map.findById(c->extra.sensor.scope_region_id) != NULL) return true;   // region not removed since
  }
  return false;
}

bool MyMesh::telemHasChanged(ClientInfo* c) {
  auto buf = telemetry.getBuffer();
  uint8_t size = telemetry.getSize();
  uint8_t i = 0;
  bool changed = false;

  while (i + 2 < c->extra.sensor.min_deltas_len) {
    uint8_t ch = c->extra.sensor.min_deltas[i];    // Get channel #
    uint8_t t = c->extra.sensor.min_deltas[i + 1];     // Get data type
    uint8_t sz = LPPData::getDataSize(t);
    if (sz == 0 || sz > 4 || i + 2 + sz > c->extra.sensor.min_deltas_len
        || i + 2 + sz > sizeof(c->extra.sensor.prev_telem)) break;

    float min_delta = LPPData::getFloat(&c->extra.sensor.min_deltas[i + 2], sz, LPPData::getMultiplier(t), LPPData::isSigned(t));
    float pv = LPPData::getFloat(&c->extra.sensor.prev_telem[i + 2], sz, LPPData::getMultiplier(t), LPPData::isSigned(t));

    float v = findTelemValue(buf, size, ch, t, 0.0f);
    if (abs(v - pv) > min_delta) changed = true;   // Yes, has changed

    i += 2 + sz;  // skip
  }
  if (changed) {
    // take snapshot of all _monitored_ telem values, for next cycle
    i = 0;
    while (i + 2 < c->extra.sensor.min_deltas_len) {
      uint8_t ch = c->extra.sensor.min_deltas[i];    // Get channel #
      uint8_t t = c->extra.sensor.min_deltas[i + 1];     // Get data type
      uint8_t sz = LPPData::getDataSize(t);
      if (sz == 0 || sz > 4 || i + 2 + sz > c->extra.sensor.min_deltas_len
          || i + 2 + sz > sizeof(c->extra.sensor.prev_telem)) break;

      c->extra.sensor.prev_telem[i] = ch;
      c->extra.sensor.prev_telem[i + 1] = t;

      float v = findTelemValue(buf, size, ch, t, 0.0f);
      LPPData::putFloat(&c->extra.sensor.prev_telem[i + 2], v, sz, LPPData::getMultiplier(t), LPPData::isSigned(t));

      i += 2 + sz;  // skip
    }
  }
  return changed;
}

int MyMesh::handleRequest(ClientInfo *sender, uint32_t sender_timestamp, uint8_t *payload, size_t payload_len, int max_reply) {
  if (payload_len == 0) return 0;
  // uint32_t now = getRTCClock()->getCurrentTimeUnique();
  // memcpy(reply_data, &now, 4);   // response packets always prefixed with timestamp
  memcpy(reply_data, &sender_timestamp, 4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

  if (payload[0] == REQ_TYPE_GET_STATUS) {  // guests can also access this now
    RepeaterStats stats;
    stats.batt_milli_volts = battMilliVolts();
    stats.curr_tx_queue_len = _mgr->getOutboundTotal();
    stats.noise_floor = (int16_t)_radio->getNoiseFloor();
    stats.last_rssi = (int16_t)radio_driver.getLastRSSI();
    stats.n_packets_recv = radio_driver.getPacketsRecv();
    stats.n_packets_sent = radio_driver.getPacketsSent();
    stats.total_air_time_secs = getTotalAirTime() / 1000;
    stats.total_up_time_secs = uptime_millis / 1000;
    stats.n_sent_flood = getNumSentFlood();
    stats.n_sent_direct = getNumSentDirect();
    stats.n_recv_flood = getNumRecvFlood();
    stats.n_recv_direct = getNumRecvDirect();
    stats.err_events = _err_flags;
    stats.last_snr = (int16_t)(radio_driver.getLastSNR() * 4);
    stats.n_direct_dups = std::min<uint32_t>(((SimpleMeshTables *)getTables())->getNumDirectDups(), 0xFFFF);
    stats.n_flood_dups = std::min<uint32_t>(((SimpleMeshTables *)getTables())->getNumFloodDups(), 0xFFFF);
    stats.total_rx_air_time_secs = getReceiveAirTime() / 1000;
    stats.n_recv_errors = radio_driver.getPacketsRecvErrors();
    memcpy(&reply_data[4], &stats, sizeof(stats));

    return 4 + sizeof(stats); //  reply_len
  }
  if (payload[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t perm_mask = payload_len >= 2 ? ~(payload[1]) : 0xFF; // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions

    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)battMilliVolts() / 1000.0f);

    // query other sensors -- target specific
    if ((sender->permissions & PERM_ACL_ROLE_MASK) == PERM_ACL_GUEST) {
      perm_mask = 0x00;  // just base telemetry allowed
    }
    sensors.querySensors(perm_mask, telemetry);

	// This default temperature will be overridden by external sensors (if any)
    float temperature = board.getMCUTemperature();
    if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    const uint8_t max_telem = max_reply - 4;
    uint8_t tlen = lppTruncate(telemetry.getBuffer(), telemetry.getSize(), max_telem);
    memcpy(&reply_data[4], telemetry.getBuffer(), tlen);
    return 4 + tlen; // reply_len
  }
#ifdef WITH_TELEMETRY_HISTORY
  if (payload[0] == REQ_TYPE_GET_TELEMETRY_HISTORY && payload_len >= 6
      && (sender->permissions & PERM_ACL_ROLE_MASK) >= PERM_ACL_READ_ONLY) {
    // sensor history like the live sensor data: a guest gets only the base telemetry
    // values of one field for a stretch of the day or week ring (see TelemetryHistory.h)
    int n = history.formatReply(&payload[1], payload_len - 1, &reply_data[4], std::min(140, max_reply - 4));
    return n > 0 ? 4 + n : 0;
  }
#endif
  if (payload[0] == REQ_TYPE_GET_ACCESS_LIST && sender->isAdmin() && payload_len >= 3) {
    uint8_t res1 = payload[1];   // reserved for future  (extra query params)
    uint8_t res2 = payload[2];
    if (res1 == 0 && res2 == 0) {
      uint8_t ofs = 4;
      for (int i = 0; i < acl.getNumClients() && ofs + 7 <= max_reply; i++) {
        auto c = acl.getClientByIdx(i);
        if (c->permissions == 0) continue;  // skip deleted entries
        memcpy(&reply_data[ofs], c->id.pub_key, 6); ofs += 6;  // just 6-byte pub_key prefix
        reply_data[ofs++] = c->permissions;
      }
      return ofs;
    }
  }
  if (payload[0] == REQ_TYPE_GET_NEIGHBOURS && payload_len >= 7) {
    uint8_t request_version = payload[1];
    if (request_version == 0 || request_version == 1) {

      // reply data offset (after response sender_timestamp/tag)
      int reply_offset = 4;

      // get request params
      uint8_t count = payload[2]; // how many neighbours to fetch (0-255)
      uint16_t offset;
      memcpy(&offset, &payload[3], 2); // offset from start of neighbours list (0-65535)
      uint8_t order_by = payload[5]; // how to order neighbours. 0=newest_to_oldest, 1=oldest_to_newest, 2=strongest_to_weakest, 3=weakest_to_strongest
      uint8_t pubkey_prefix_length = payload[6]; // how many bytes of neighbour pub key we want
      // we also send a 4 byte random blob in payload[7...10] to help packet uniqueness

      MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS count=%d, offset=%d, order_by=%d, pubkey_prefix_length=%d", count, offset, order_by, pubkey_prefix_length);

      // clamp pub key prefix length to max pub key length
      if(pubkey_prefix_length > PUB_KEY_SIZE){
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS invalid pubkey_prefix_length=%d clamping to %d", pubkey_prefix_length, PUB_KEY_SIZE);
        pubkey_prefix_length = PUB_KEY_SIZE;
      }

      // create copy of neighbours list, skipping empty entries so we can sort it separately from main list
      int16_t neighbours_count = 0;
#if MAX_NEIGHBOURS
      NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
      for (int i = 0; i < MAX_NEIGHBOURS; i++) {
        auto neighbour = &neighbours[i];
        if (neighbour->heard_timestamp > 0) {
          sorted_neighbours[neighbours_count] = neighbour;
          neighbours_count++;
        }
      }

      // sort neighbours based on order
      if (order_by == 0) {
        // sort by newest to oldest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting newest to oldest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->heard_timestamp > b->heard_timestamp; // desc
        });
      } else if (order_by == 1) {
        // sort by oldest to newest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting oldest to newest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->heard_timestamp < b->heard_timestamp; // asc
        });
      } else if (order_by == 2) {
        // sort by strongest to weakest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting strongest to weakest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->snr > b->snr; // desc
        });
      } else if (order_by == 3) {
        // sort by weakest to strongest
        MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS sorting weakest to strongest");
        std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
          return a->snr < b->snr; // asc
        });
      }
#endif

      // build results buffer
      int results_count = 0;
      int results_offset = 0;
      uint8_t results_buffer[130];
      const int results_max = std::min((int)sizeof(results_buffer), max_reply - 8);   // 8: tag + the two counts
      uint32_t now = getRTCClock()->getCurrentTime();
      for(int index = 0; index < count && index + offset < neighbours_count; index++){

#if MAX_NEIGHBOURS
        auto neighbour = sorted_neighbours[index + offset];
        uint32_t heard_seconds_ago = now > neighbour->heard_timestamp ? now - neighbour->heard_timestamp : 0;
        if (request_version == 1) {
          size_t written = NeighbourNames::packV1Entry(
              &results_buffer[results_offset],
              results_max - results_offset,
              neighbour->id.pub_key,
              pubkey_prefix_length,
              heard_seconds_ago,
              neighbour->snr,
              neighbour->name);
          if (written == 0) {
            MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS v1 no more entries can fit in results buffer");
            break;
          }
          results_offset += (int)written;
        } else {
          // stop if we can't fit another entry in results
          int entry_size = pubkey_prefix_length + 4 + 1;
          if(results_offset + entry_size > results_max){
            MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS no more entries can fit in results buffer");
            break;
          }
          memcpy(&results_buffer[results_offset], neighbour->id.pub_key, pubkey_prefix_length); results_offset += pubkey_prefix_length;
          memcpy(&results_buffer[results_offset], &heard_seconds_ago, 4); results_offset += 4;
          memcpy(&results_buffer[results_offset], &neighbour->snr, 1); results_offset += 1;
        }
        results_count++;
#endif

      }

      // build reply
      MESH_DEBUG_PRINTLN("REQ_TYPE_GET_NEIGHBOURS neighbours_count=%d results_count=%d", neighbours_count, results_count);
      memcpy(&reply_data[reply_offset], &neighbours_count, 2); reply_offset += 2;
      memcpy(&reply_data[reply_offset], &results_count, 2); reply_offset += 2;
      memcpy(&reply_data[reply_offset], &results_buffer, results_offset); reply_offset += results_offset;

      return reply_offset;
    }
  } else if (payload[0] == REQ_TYPE_GET_OWNER_INFO) {
    snprintf((char *) &reply_data[4], max_reply - 4, "%s\n%s\n%s", FIRMWARE_VERSION, _prefs.node_name, _prefs.owner_info);
    return 4 + strlen((char *) &reply_data[4]);
  }

  return payload_len > 0 ? handleRequest(sender, sender_timestamp, payload[0], &payload[1], payload_len - 1) : 0;
}

int MyMesh::handleRequest(ClientInfo *from, uint32_t sender_timestamp, uint8_t req_type, uint8_t *payload, size_t payload_len) {
  uint8_t perms = from->isAdmin() ? 0xFF : from->permissions;

  if (req_type == REQ_TYPE_SUBSCRIBE && payload_len >= 8 && (perms & PERM_ACL_ROLE_MASK) >= PERM_ACL_READ_ONLY) {
    memcpy(&from->extra.sensor.push_tag, &payload[0], 4);
    uint16_t timeout_secs;
    memcpy(&timeout_secs, &payload[4], 2);
    uint8_t  reserved = payload[6];
    uint8_t  min_deltas_len = payload[7];
    RegionEntry* r;
    if (recv_pkt_region && !recv_pkt_region->isWildcard()) {   // use request scope
      r = recv_pkt_region;
    } else {   // use default scope
      r = region_map.getDefaultRegion();
    }
    uint8_t reply_len;
    if (r && min_deltas_len >= 3 && min_deltas_len <= sizeof(from->extra.sensor.min_deltas)
        && payload_len >= 8u + min_deltas_len) {   // the deltas must be inside the request
      if (timeout_secs > TELEM_SUBSCRIBE_MAX_SECS) timeout_secs = TELEM_SUBSCRIBE_MAX_SECS;  // impose max
      from->extra.sensor.scope_region_id = r->id;
      from->extra.sensor.expiry_timestamp = getRTCClock()->getCurrentTime() + timeout_secs;
      from->extra.sensor.min_deltas_len = min_deltas_len;
      memcpy(from->extra.sensor.min_deltas, &payload[8], min_deltas_len);
      memset(from->extra.sensor.prev_telem, 0, sizeof(from->extra.sensor.prev_telem));
      // reply with actual expiry seconds (we could modify/impose restriction)
      memcpy(&reply_data[4], &timeout_secs, 2);
      memset(&reply_data[6], 0, 2);  // reserved
      strcpy((char *)&reply_data[8], r ? r->name : "");  // reply with name of scope that will be used
      reply_len = 8 + strlen((char *)&reply_data[8]);
    } else {
      memset(&reply_data[4], 0, 4);  // expiry secs (0 for error)
      reply_len = 8;
    }
    return reply_len;
  }
  if (req_type == REQ_TYPE_UNSUBSCRIBE && (perms & PERM_ACL_ROLE_MASK) >= PERM_ACL_READ_ONLY) {
    from->extra.sensor.scope_region_id = 0;
    from->extra.sensor.push_tag = 0;
    from->extra.sensor.expiry_timestamp = 0;
    from->extra.sensor.min_deltas_len = 0;
    // REVISIT: maybe return some stats, eg total number of telemetry pushes since SUBSCRIBE?
    memset(&reply_data[4], 0, 8);  // success
    getRNG()->random(&reply_data[12], 2);   // just some entropy for better packet-hash uniqueness
    return 12 + 2;
  }
  return 0; // unknown command
}

mesh::Packet *MyMesh::createSelfAdvert() {
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  uint8_t app_data_len = _cli.buildAdvertData(ADV_TYPE_REPEATER, app_data);

  return createAdvert(self_id, app_data, app_data_len);
}

File MyMesh::openAppend(const char *fname) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return _fs->open(fname, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  return _fs->open(fname, "a");
#else
  return _fs->open(fname, "a", true);
#endif
}

static uint8_t max_loop_minimal[] =  { 0, /* 1-byte */  4, /* 2-byte */  2, /* 3-byte */  1 };
static uint8_t max_loop_moderate[] = { 0, /* 1-byte */  2, /* 2-byte */  1, /* 3-byte */  1 };
static uint8_t max_loop_strict[] =   { 0, /* 1-byte */  1, /* 2-byte */  1, /* 3-byte */  1 };

bool MyMesh::isLooped(const mesh::Packet* packet, const uint8_t max_counters[]) {
  uint8_t hash_size = packet->getPathHashSize();
  uint8_t hash_count = packet->getPathHashCount();
  uint8_t n = 0;
  const uint8_t* path = packet->path;
  while (hash_count > 0) {      // count how many times this node is already in the path
    if (self_id.isHashMatch(path, hash_size)) n++;
    hash_count--;
    path += hash_size;
  }
  return n >= max_counters[hash_size];
}

void MyMesh::sendFloodReply(mesh::Packet* packet, unsigned long delay_millis, uint8_t path_hash_size) {
  TransportKey req_scope;
  bool is_wildcard = recv_pkt_region != NULL && recv_pkt_region->isWildcard();
  bool req_scope_known = recv_pkt_region != NULL && !is_wildcard
                      && region_map.getTransportKeysFor(*recv_pkt_region, &req_scope, 1) > 0;

  switch (mesh::chooseReplyScope(req_scope_known, is_wildcard, !default_scope.isNull())) {
    case mesh::REPLY_SCOPE_REQUEST:
      sendFloodScoped(req_scope, packet, delay_millis, path_hash_size);   // reply with same scope as request
      break;
    case mesh::REPLY_SCOPE_DEFAULT:
      // requester's scope is unknown: DIRECT request (no transport codes), or code matched no Region.
      // un-scoped would be dropped at hop 0 by repeaters running flood.max.unscoped=0
      sendFloodScoped(default_scope, packet, delay_millis, path_hash_size);
      break;
    case mesh::REPLY_SCOPE_NONE:
      sendFlood(packet, delay_millis, path_hash_size);  // send un-scoped
      break;
  }
}

bool MyMesh::allowPacketForward(const mesh::Packet *packet) {
  if (_prefs.disable_fwd) return false;
  if (packet->isRouteFlood()
      && mesh::isFloodHopLimitExceeded(packet, _prefs.flood_max, _prefs.flood_max_unscoped, _prefs.flood_max_advert)) {
    return false;
  }
  if (packet->isRouteFlood() && recv_pkt_region == NULL) {
    MESH_DEBUG_PRINTLN("allowPacketForward: unknown transport code, or wildcard not allowed for FLOOD packet");
    return false;
  }
  if (packet->isRouteFlood() && _prefs.loop_detect != LOOP_DETECT_OFF) {
    const uint8_t* maximums;
    if (_prefs.loop_detect == LOOP_DETECT_MINIMAL) {
      maximums = max_loop_minimal;
    } else if (_prefs.loop_detect == LOOP_DETECT_MODERATE) {
      maximums = max_loop_moderate;
    } else {
      maximums = max_loop_strict;
    }
    if (isLooped(packet, maximums)) {
      MESH_DEBUG_PRINTLN("allowPacketForward: FLOOD packet loop detected!");
      return false;
    }
  }
  // battery step 'norelay': other nodes' traffic is held back (the node itself stays reachable); after
  // the hop and loop checks, so only packets that would have been relayed are counted, and before the
  // filter, so a held-back packet spends none of its budgets
  if (psave.stage() >= PSAVE_NORELAY) {
    if (psave_held < 0xFFFFFFFF) psave_held++;
    return false;
  }
#ifdef WITH_PACKET_FILTER
  // the last check: it only judges what the checks above would have repeated
  return filter.allowForward(packet, millis(), getRTCClock()->getCurrentTime());
#else
  return true;
#endif
}

#ifdef WITH_PACKET_FILTER
// a key the node itself knows is never a "new key": its ACL, and the owners of its mailbox
bool MyMesh::filterKnowsKey(void* ctx, const uint8_t* key4) {
  MyMesh* m = (MyMesh*)ctx;
  if (m->acl.getClient(key4, 4) != NULL) return true;
#ifdef WITH_MAILBOX
  if (m->mailbox.findOwner(key4, 4) >= 0) return true;
#endif
  return false;
}

uint32_t MyMesh::filterAirtime(void* ctx, int raw_len) {
  return ((MyMesh*)ctx)->_radio->getEstAirtimeFor(raw_len);
}

// `filter ...`: the command works the same locally and over the mesh as an admin. Settings are
// written only when they changed.
void MyMesh::handleFilterCommand(char* command, char* reply) {
  int saves = filter.handleCommand(command, reply, millis(), getRTCClock()->getCurrentTime());
  if (saves) FilterStore::afterCommand(_fs, filter, saves, millis());
#ifdef WITH_MAILBOX
  syncMailboxBlock();
#endif
}
#endif

const char *MyMesh::getLogDateTime() {
  static char tmp[32];
  uint32_t now = getRTCClock()->getCurrentTime();
  DateTime dt = DateTime(now);
  sprintf(tmp, "%02d:%02d:%02d - %d/%d/%d U", dt.hour(), dt.minute(), dt.second(), dt.day(), dt.month(),
          dt.year());
  return tmp;
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
#if MESH_PACKET_LOGGING
  Serial.print(getLogDateTime());
  Serial.print(" RAW: ");
  mesh::Utils::printHex(Serial, raw, len);
  Serial.println();
#endif
}

void MyMesh::logRx(mesh::Packet *pkt, int len, float score) {
#ifdef WITH_BRIDGE
  if (_prefs.bridge_pkt_src == 1) {
    bridge.sendPacket(pkt);
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": RX, len=%d (type=%d, route=%s, payload_len=%d) SNR=%d RSSI=%d score=%d", len,
               pkt->getPayloadType(), pkt->isRouteDirect() ? "D" : "F", pkt->payload_len,
               (int)_radio->getLastSNR(), (int)_radio->getLastRSSI(), (int)(score * 1000));

      if (pkt->payload_len >= 2 &&
          (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
           pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE || pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG)) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}

void MyMesh::logTx(mesh::Packet *pkt, int len) {
#ifdef WITH_BRIDGE
  if (_prefs.bridge_pkt_src == 0) {
    bridge.sendPacket(pkt);
  }
#endif

  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX, len=%d (type=%d, route=%s, payload_len=%d)", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);

      if (pkt->payload_len >= 2 &&
          (pkt->getPayloadType() == PAYLOAD_TYPE_PATH || pkt->getPayloadType() == PAYLOAD_TYPE_REQ ||
           pkt->getPayloadType() == PAYLOAD_TYPE_RESPONSE || pkt->getPayloadType() == PAYLOAD_TYPE_TXT_MSG)) {
        f.printf(" [%02X -> %02X]\n", (uint32_t)pkt->payload[1], (uint32_t)pkt->payload[0]);
      } else {
        f.printf("\n");
      }
      f.close();
    }
  }
}

void MyMesh::logTxFail(mesh::Packet *pkt, int len) {
  if (_logging) {
    File f = openAppend(PACKET_LOG_FILE);
    if (f) {
      f.print(getLogDateTime());
      f.printf(": TX FAIL!, len=%d (type=%d, route=%s, payload_len=%d)\n", len, pkt->getPayloadType(),
               pkt->isRouteDirect() ? "D" : "F", pkt->payload_len);
      f.close();
    }
  }
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f) return 0;
  return (int)((pow(_prefs.rx_delay_base, 0.85f - score) - 1.0) * air_time);
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}
uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * _prefs.direct_tx_delay_factor);
  return getRNG()->nextInt(0, 5*t + 1);
}

mesh::DispatcherAction MyMesh::onRecvPacket(mesh::Packet* pkt) {
  if (pkt->getRouteType() == ROUTE_TYPE_TRANSPORT_FLOOD) {
    recv_pkt_region = region_map.findMatch(pkt, REGION_DENY_FLOOD);
  } else if (pkt->getRouteType() == ROUTE_TYPE_FLOOD) {
    if (region_map.getWildcard().flags & REGION_DENY_FLOOD) {
      recv_pkt_region = NULL;
    } else {
      recv_pkt_region =  &region_map.getWildcard();
    }
  } else {
    recv_pkt_region = NULL;
  }
#ifdef WITH_MAILBOX
  onMailboxPacket(pkt);
#endif
  return Mesh::onRecvPacket(pkt);
}

void MyMesh::onAnonDataRecv(mesh::Packet *packet, const uint8_t *secret, const mesh::Identity &sender,
                            uint8_t *data, size_t len) {
  if (packet->getPayloadType() == PAYLOAD_TYPE_ANON_REQ) { // received an initial request by a possible admin
                                                           // client (unknown at this stage)
#ifdef WITH_PACKET_FILTER
    if (filter.isBlocked(sender.pub_key)) return;   // a blocked key: no login, no answer
#endif
    if (len < 5) return;   // timestamp + request type at least
    uint32_t timestamp;
    memcpy(&timestamp, data, 4);

    data[len] = 0;  // ensure null terminator
    uint8_t reply_len;

    reply_path_len = 0xFF;
    // the anon requests below carry {reply-path-len}{reply-path}: the path must be inside the packet
    bool path_fits = len >= 6 && len >= 6 + (size_t)(data[5] & 63) * ((data[5] >> 6) + 1);
    if (data[4] == 0 || data[4] >= ' ') {   // is password, ie. a login request
      reply_len = handleLoginReq(sender, secret, timestamp, &data[4], packet->isRouteFlood());
    } else if (data[4] == ANON_REQ_TYPE_REGIONS && packet->isRouteDirect() && path_fits) {
      reply_len = handleAnonRegionsReq(sender, timestamp, &data[5]);
    } else if (data[4] == ANON_REQ_TYPE_OWNER && packet->isRouteDirect() && path_fits) {
      reply_len = handleAnonOwnerReq(sender, timestamp, &data[5]);
    } else if (data[4] == ANON_REQ_TYPE_BASIC && packet->isRouteDirect() && path_fits) {
      reply_len = handleAnonClockReq(sender, timestamp, &data[5]);
    } else {
      reply_len = 0;  // unknown/invalid request type
    }

    if (reply_len == 0) return;   // invalid request

    // a DIRECT login can reply via the stored out_path, as onPeerDataRecv() does for REQ
    ClientInfo* client = acl.getClient(sender.pub_key, PUB_KEY_SIZE);
    bool have_out_path = client != NULL && client->out_path_len != OUT_PATH_UNKNOWN;

    auto route = mesh::chooseReplyRoute(packet->isRouteFlood(), reply_path_len != 0xFF, have_out_path);

    if (route == mesh::REPLY_ROUTE_PATH_RETURN) {
      // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the response
      mesh::Packet* path = createPathReturn(sender, secret, packet->path, packet->path_len,
                                            PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
      if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
      return;
    }

    mesh::Packet* reply = createDatagram(PAYLOAD_TYPE_RESPONSE, sender, secret, reply_data, reply_len);
    if (reply == NULL) return;

    if (route == mesh::REPLY_ROUTE_DIRECT_SUPPLIED) {
      sendDirect(reply, reply_path, reply_path_len, SERVER_RESPONSE_DELAY);
    } else if (route == mesh::REPLY_ROUTE_DIRECT_OUT_PATH) {
      sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
    } else {
      sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
    }
  }
}

int MyMesh::searchPeersByHash(const uint8_t *hash) {
  int n = 0;
  for (int i = 0; i < acl.getNumClients(); i++) {
    if (acl.getClientByIdx(i)->id.isHashMatch(hash)) {
      matching_peer_indexes[n++] = i; // store the INDEXES of matching contacts (for subsequent 'peer' methods)
    }
  }
  return n;
}

void MyMesh::getPeerSharedSecret(uint8_t *dest_secret, int peer_idx) {
  int i = matching_peer_indexes[peer_idx];
  if (i >= 0 && i < acl.getNumClients()) {
    // lookup pre-calculated shared_secret
    memcpy(dest_secret, acl.getClientByIdx(i)->shared_secret, PUB_KEY_SIZE);
  } else {
    MESH_DEBUG_PRINTLN("getPeerSharedSecret: Invalid peer idx: %d", i);
  }
}

static bool isShare(const mesh::Packet *packet) {
  if (packet->hasTransportCodes()) {
    return packet->transport_codes[0] == 0 && packet->transport_codes[1] == 0;  // codes { 0, 0 } means 'send to nowhere'
  }
  return false;
}

void MyMesh::onAdvertRecv(mesh::Packet *packet, const mesh::Identity &id, uint32_t timestamp,
                          const uint8_t *app_data, size_t app_data_len) {
#ifdef WITH_PACKET_FILTER
  if (filter.isBlocked(id.pub_key)) return;   // a blocked key: not a neighbour, not a mailbox owner
#endif
  mesh::Mesh::onAdvertRecv(packet, id, timestamp, app_data, app_data_len); // chain to super impl

#ifndef NO_MESH_CLOCK
  // mesh clock: was this origin heard before this advert? (checked before the table is updated)
#if MAX_NEIGHBOURS
  bool was_neighbour = false;
  for (int i = 0; i < MAX_NEIGHBOURS && !was_neighbour; i++) was_neighbour = id.matches(neighbours[i].id);
#else
  const bool was_neighbour = true;   // no neighbour table in this build: zero-hop adverts only
#endif
#endif

  // if this a zero hop advert (and not via 'Share'), add it to neighbours
  if (packet->getPathHashCount() == 0 && !isShare(packet)) {
    AdvertDataParser parser(app_data, app_data_len);
    if (parser.isValid() && parser.getType() == ADV_TYPE_REPEATER) { // just keep neigbouring Repeaters
      putNeighbour(id, timestamp, packet->getSNR(), parser.getName());
    }
#ifdef WITH_MAILBOX
    if (mailbox_learn_until && parser.isValid() && parser.getType() == ADV_TYPE_CHAT) {
      if (!millisHasNowPassed(mailbox_learn_until) && mailbox.addOwner(id.pub_key)) {
        mailbox.config().enabled = 1;
        saveMailbox();
      }
      mailbox_learn_until = 0;
    }
    // a mailbox owner heard with no hop between: hand over what was kept for it
    int owner = mailbox.isEnabled() ? mailbox.findOwner(id.pub_key, PUB_KEY_SIZE) : -1;
    if (owner >= 0) {
      mailbox.markHeard(owner, getRTCClock()->getCurrentTime());
      startMailboxDelivery(owner, true);   // its signed advert: it is the owner
    }
#endif
  }

#ifndef NO_MESH_CLOCK
  // mesh clock sync: only a verified zero-hop advert (not a shared contact, which may be a stale
  // re-send) from an origin we had already heard as a neighbour is a time sample
  if (mesh_clock.isEnabled() && !isShare(packet)) {
    bool direct = packet->getPathHashCount() == 0;
    if (direct && was_neighbour) {
      if (mesh_clock.addSample(id.pub_key, timestamp, (uint32_t)(uptime_millis / 1000))) checkMeshClock();
    } else {
      mesh_clock.noteSkipped(direct);
    }
  }
#endif
}

void MyMesh::onPeerDataRecv(mesh::Packet *packet, uint8_t type, int sender_idx, const uint8_t *secret,
                            uint8_t *data, size_t len) {
  int i = matching_peer_indexes[sender_idx];
  if (i < 0 || i >= acl.getNumClients()) { // get from our known_clients table (sender SHOULD already be known in this context)
    MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid peer idx: %d", i);
    return;
  }
  ClientInfo* client = acl.getClientByIdx(i);
#ifdef WITH_PACKET_FILTER
  // A blocked key keeps its ACL entry but gets nothing from it: no request, no CLI command (so a blocked
  // old admin cannot run `filter off`), no answer.
  if (filter.isBlocked(client->id.pub_key)) return;
#endif

  if (type == PAYLOAD_TYPE_REQ) { // request (from a Known admin client!)
    uint32_t timestamp;
    memcpy(&timestamp, data, 4);

    if (timestamp > client->last_req_timestamp) { // prevent replay attacks
#ifdef WITH_LORA_OTA
      if (len > 5 && data[4] == OTA_REQ_TYPE) {
        if (!client->isAdmin()) return;
        client->last_req_timestamp = timestamp;
        client->last_activity = getRTCClock()->getCurrentTime();
        // a direct packet has no path left when it gets here, however many hops it took: the
        // route back to this admin (learned at login, with no hop) tells whether it is next to us
        bool zero_hop = packet->isRouteDirect() && packet->getPathHashCount() == 0
                        && client->out_path_len != OUT_PATH_UNKNOWN && (client->out_path_len & 63) == 0;
        memcpy(reply_data, &timestamp, 4);
        otaPrepare();
        int n = lora_ota.handleRequest(client->id.pub_key, zero_hop, &data[4], len - 4, &reply_data[4], millis());
        confirmOta();   // after the reply: INFO still tells the app it was not confirmed before
        applyOtaAction();
        if (ota_on_side && revert_radio_at) revert_radio_at = futureMillis(OTA_MAX_SIDE_MILLIS);   // still busy
        if (n == 0) return;   // DATA: no reply, the admin asks for STATUS now and then
        if (zero_hop) {
          mesh::Packet *reply = createDatagram(PAYLOAD_TYPE_RESPONSE, client->id, secret, reply_data, 4 + n);
          if (reply) sendZeroHop(reply, replyDelay(SERVER_RESPONSE_DELAY));
          return;
        }
        // not direct: say so, by the usual route
        int reply_len = 4 + n;
        if (packet->isRouteFlood()) {
          mesh::Packet *path = createPathReturn(client->id, secret, packet->path, packet->path_len,
                                                PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
          if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
        } else {
          mesh::Packet *reply = createDatagram(PAYLOAD_TYPE_RESPONSE, client->id, secret, reply_data, reply_len);
          if (reply && client->out_path_len != OUT_PATH_UNKNOWN) {
            sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
          } else if (reply) {
            sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
          }
        }
        return;
      }
#endif
      int reply_len = handleRequest(client, timestamp, &data[4], len - 4, replyCap(packet));
      if (reply_len == 0) return; // invalid command

      client->last_req_timestamp = timestamp;
      client->last_activity = getRTCClock()->getCurrentTime();

      if (packet->isRouteFlood()) {
        // let this sender know path TO here, so they can use sendDirect(), and ALSO encode the response
        mesh::Packet *path = createPathReturn(client->id, secret, packet->path, packet->path_len,
                                              PAYLOAD_TYPE_RESPONSE, reply_data, reply_len);
        if (path) sendFloodReply(path, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
      } else {
        mesh::Packet *reply =
            createDatagram(PAYLOAD_TYPE_RESPONSE, client->id, secret, reply_data, reply_len);
        if (reply) {
          if (client->out_path_len != OUT_PATH_UNKNOWN) { // we have an out_path, so send DIRECT
            sendDirect(reply, client->out_path, client->out_path_len, SERVER_RESPONSE_DELAY);
          } else {
            sendFloodReply(reply, SERVER_RESPONSE_DELAY, packet->getPathHashSize());
          }
        }
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  } else if (type == PAYLOAD_TYPE_TXT_MSG && len > 5 && client->isAdmin()) { // a CLI command
#ifdef WITH_LORA_OTA
    confirmOta();   // an admin reaches the console: the new firmware works (also before a 'reboot')
#endif
    uint32_t sender_timestamp;
    memcpy(&sender_timestamp, data, 4); // timestamp (by sender's RTC clock - which could be wrong)
    uint8_t flags = (data[4] >> 2);        // message attempt number, and other flags

    if (!(flags == TXT_TYPE_PLAIN || flags == TXT_TYPE_CLI_DATA || flags == TXT_TYPE_CLI_COMMAND)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: unsupported text type received: flags=%02x", (uint32_t)flags);
    } else if (!mesh::isValidUtf8TextAndPadding(&data[5], len - 5)) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: invalid text payload! (id prefix: %02X:%02X)", client->id.pub_key[0], client->id.pub_key[1]);
      _err_flags |= ERR_EVENT_DIAG1;   // report in next Get Stats
    } else if (_reply_echo.matches(data, 5 + strnlen((const char *)&data[5], len - 5))) {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: text is our own CLI reply");
    } else if (sender_timestamp >= client->last_timestamp) { // prevent replay attacks
      bool is_retry = (sender_timestamp == client->last_timestamp);
      client->last_timestamp = sender_timestamp;
      client->last_activity = getRTCClock()->getCurrentTime();

      // len can be > original length, but 'text' will be padded with zeroes
      data[len] = 0; // need to make a C string again, with null terminator

      if (flags == TXT_TYPE_PLAIN) { // for legacy CLI, send Acks
        uint32_t ack_hash; // calc truncated hash of the message timestamp + text + sender pub_key, to prove
                           // to sender that we got it
        mesh::Utils::sha256((uint8_t *)&ack_hash, 4, data, 5 + strlen((char *)&data[5]), client->id.pub_key,
                            PUB_KEY_SIZE);

        mesh::Packet *ack = createAck(ack_hash);
        if (ack) {
          if (client->out_path_len == OUT_PATH_UNKNOWN) {
            sendFloodReply(ack, TXT_ACK_DELAY, packet->getPathHashSize());
          } else {
            sendDirect(ack, client->out_path, client->out_path_len, TXT_ACK_DELAY);
          }
        }
      }

      // 5-byte datagram header + 3-byte reflected CLI prefix + 160-byte reply text + NUL
      uint8_t temp[169];
      char *command = (char *)&data[5];
      char *reply = (char *)&temp[5];
      if (is_retry) {
        *reply = 0;
      } else {
#ifdef WITH_REPEATER_BLE
        cli_sender = client;   // `start ble` hands this admin's key to the Bluetooth link (OTA owner)
#endif
        handleCommand(sender_timestamp, command, reply);
#ifdef WITH_REPEATER_BLE
        cli_sender = NULL;
#endif
      }
      int text_len = strlen(reply);
      if (text_len > 0) {
        const int max_text_len = MAX_PACKET_PAYLOAD - CIPHER_MAC_SIZE - (CIPHER_BLOCK_SIZE - 1) - 5;
        if (text_len > max_text_len) text_len = max_text_len;
        uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
        if (timestamp == sender_timestamp) {
          // WORKAROUND: the two timestamps need to be different, in the CLI view
          timestamp++;
        }
        memcpy(temp, &timestamp, 4);        // mostly an extra blob to help make packet_hash unique
        temp[4] = (TXT_TYPE_CLI_DATA << 2); // NOTE: legacy was: TXT_TYPE_PLAIN
        _reply_echo.note(temp, 5 + text_len);

        auto reply = createDatagram(PAYLOAD_TYPE_TXT_MSG, client->id, secret, temp, 5 + text_len);
        if (reply) {
          if (client->out_path_len == OUT_PATH_UNKNOWN) {
            sendFloodReply(reply, CLI_REPLY_DELAY_MILLIS, packet->getPathHashSize());
          } else {
            sendDirect(reply, client->out_path, client->out_path_len, replyDelay(CLI_REPLY_DELAY_MILLIS));
          }
        }
      }
    } else {
      MESH_DEBUG_PRINTLN("onPeerDataRecv: possible replay attack detected");
    }
  }
}

bool MyMesh::onPeerPathRecv(mesh::Packet *packet, int sender_idx, const uint8_t *secret, uint8_t *path,
                            uint8_t path_len, uint8_t extra_type, uint8_t *extra, uint8_t extra_len) {
  // TODO: prevent replay attacks
  int i = matching_peer_indexes[sender_idx];

  if (i >= 0 && i < acl.getNumClients()) { // get from our known_clients table (sender SHOULD already be known in this context)
    MESH_DEBUG_PRINTLN("PATH to client, path_len=%d", (uint32_t)path_len);
    auto client = acl.getClientByIdx(i);
#ifdef WITH_PACKET_FILTER
    if (filter.isBlocked(client->id.pub_key)) return false;   // a blocked key: its path is not stored
#endif

    // store a copy of path, for sendDirect()
    client->out_path_len = mesh::Packet::copyPath(client->out_path, path, path_len);
    client->last_activity = getRTCClock()->getCurrentTime();
  } else {
    MESH_DEBUG_PRINTLN("onPeerPathRecv: invalid peer idx: %d", i);
  }

  // NOTE: no reciprocal path send!!
  return false;
}

#define CTL_TYPE_NODE_DISCOVER_REQ   0x80
#define CTL_TYPE_NODE_DISCOVER_RESP  0x90

void MyMesh::onControlDataRecv(mesh::Packet* packet) {
  uint8_t type = packet->payload[0] & 0xF0;    // just test upper 4 bits
  if (type == CTL_TYPE_NODE_DISCOVER_REQ && packet->payload_len >= 6
      && !_prefs.disable_fwd
      && !isHiddenNode()   // this node wishes to NOT be discoverable
  ) {
    int i = 1;
    uint8_t  filter = packet->payload[i++];
    uint32_t tag;
    memcpy(&tag, &packet->payload[i], 4); i += 4;
    uint32_t since;
    if (packet->payload_len >= i+4) {   // optional since field
      memcpy(&since, &packet->payload[i], 4); i += 4;
    } else {
      since = 0;
    }

    if ((filter & (1 << ADV_TYPE_REPEATER)) != 0 && _prefs.discovery_mod_timestamp >= since
        && discover_limiter.allow(rtc_clock.getCurrentTime())) {
      bool prefix_only = packet->payload[0] & 1;
      uint8_t data[6 + PUB_KEY_SIZE];
      data[0] = CTL_TYPE_NODE_DISCOVER_RESP | ADV_TYPE_REPEATER;   // low 4-bits for node type
      data[1] = packet->_snr;   // let sender know the inbound SNR ( x 4)
      memcpy(&data[2], &tag, 4);     // include tag from request, for client to match to
      memcpy(&data[6], self_id.pub_key, PUB_KEY_SIZE);
      auto resp = createControlData(data, prefix_only ? 6 + 8 : 6 + PUB_KEY_SIZE);
      if (resp) {
        sendZeroHop(resp, getRetransmitDelay(resp)*4);  // apply random delay (widened x4), as multiple nodes can respond to this
      }
    }
  } else if (type == CTL_TYPE_NODE_DISCOVER_RESP && packet->payload_len >= 6) {
    uint8_t node_type = packet->payload[0] & 0x0F;
    if (node_type != ADV_TYPE_REPEATER) {
      return;
    }
    if (packet->payload_len < 6 + PUB_KEY_SIZE) {
      MESH_DEBUG_PRINTLN("onControlDataRecv: DISCOVER_RESP pubkey too short: %d", (uint32_t)packet->payload_len);
      return;
    }

    if (pending_discover_tag == 0 || millisHasNowPassed(pending_discover_until)) {
      pending_discover_tag = 0;
      return;
    }
    uint32_t tag;
    memcpy(&tag, &packet->payload[2], 4);
    if (tag != pending_discover_tag) {
      return;
    }

    mesh::Identity id(&packet->payload[6]);
    if (id.matches(self_id)) {
      return;
    }
    putNeighbour(id, rtc_clock.getCurrentTime(), packet->getSNR());
  }
}

void MyMesh::sendNodeDiscoverReq() {
  uint8_t data[10];
  data[0] = CTL_TYPE_NODE_DISCOVER_REQ; // prefix_only=0
  data[1] = (1 << ADV_TYPE_REPEATER);
  getRNG()->random(&data[2], 4); // tag
  memcpy(&pending_discover_tag, &data[2], 4);
  if (pending_discover_tag == 0) {
    pending_discover_tag = 1;
    memcpy(&data[2], &pending_discover_tag, 4);
  }
  pending_discover_until = futureMillis(60000);
  uint32_t since = 0;
  memcpy(&data[6], &since, 4);

  auto pkt = createControlData(data, sizeof(data));
  if (pkt) {
    sendZeroHop(pkt);
  }
}

MyMesh::MyMesh(mesh::MainBoard &board, mesh::Radio &radio, mesh::MillisecondClock &ms, mesh::RNG &rng,
               mesh::RTCClock &rtc, mesh::MeshTables &tables)
    : mesh::Mesh(radio, ms, rng, rtc, *new StaticPoolPacketManager(32), tables),
      region_map(key_store), temp_map(key_store),
      _cli(board, rtc, sensors, region_map, acl, &_prefs, this),
      telemetry(MAX_PACKET_PAYLOAD - 4),
      discover_limiter(4, 120),  // max 4 every 2 minutes
      anon_limiter(4, 180)   // max 4 every 3 minutes
#ifndef NO_MESH_CLOCK
      // advert stamps from before this firmware was built are not plausible
      , mesh_clock(MESH_CLOCK_MIN_EPOCH)
#endif
#if defined(WITH_RS232_BRIDGE)
      , bridge(&_prefs, WITH_RS232_BRIDGE, _mgr, &rtc)
#endif
#ifdef WITH_LORA_OTA
      , lora_ota(&ota_target)
#endif
#if defined(WITH_ESPNOW_BRIDGE)
      , bridge(&_prefs, _mgr, &rtc)
#endif
{
  last_millis = 0;
  uptime_millis = 0;
#ifndef NO_MESH_CLOCK
  next_mesh_clock_check = 0;
#endif
  next_local_advert = next_flood_advert = 0;
  dirty_contacts_expiry = 0;
  last_read_time = 0;
  set_radio_at = revert_radio_at = 0;
  _logging = false;
  region_load_active = false;
  recv_pkt_region = NULL;

#if MAX_NEIGHBOURS
  memset(neighbours, 0, sizeof(neighbours));
#endif

  // defaults
  _prefs.airtime_factor = 1.0;
  _prefs.rx_delay_base = 0.0f;   // turn off by default, was 10.0;
  _prefs.tx_delay_factor = 0.5f; // was 0.25f
  _prefs.direct_tx_delay_factor = 0.3f; // was 0.2
  StrHelper::strncpy(_prefs.node_name, ADVERT_NAME, sizeof(_prefs.node_name));
  _prefs.node_lat = ADVERT_LAT;
  _prefs.node_lon = ADVERT_LON;
  StrHelper::strncpy(_prefs.password, ADMIN_PASSWORD, sizeof(_prefs.password));
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.advert_interval = 1;        // default to 2 minutes for NEW installs
  _prefs.flood_advert_interval = 47; // 47 hours
  _prefs.flood_max = 64;
  _prefs.flood_max_unscoped = 64;
  _prefs.flood_max_advert = 8;
  _prefs.interference_threshold = 0; // disabled
  _prefs.cad_enabled = 0;            // hardware CAD before TX (off by default; 'set cad on')
  _prefs.loop_detect = LOOP_DETECT_MINIMAL;

  // bridge defaults
  _prefs.bridge_enabled = 1;    // enabled
  _prefs.bridge_delay   = 500;  // milliseconds
  _prefs.bridge_pkt_src = 0;    // logTx
  _prefs.bridge_baud = 115200;  // baud rate
  _prefs.bridge_channel = 1;    // channel 1

  StrHelper::strncpy(_prefs.bridge_secret, "LVSITANOS", sizeof(_prefs.bridge_secret));

  // GPS defaults
  _prefs.gps_enabled = 0;
  _prefs.gps_interval = 0;
  _prefs.advert_loc_policy = ADVERT_LOC_PREFS;

  _prefs.adc_multiplier = 0.0f; // 0.0f means use default board multiplier

#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default;
#endif
#elif defined(RX_BOOSTED_GAIN)
  _prefs.rx_boosted_gain = RX_BOOSTED_GAIN ? 1 : 0; // other radios: keep the variant default (upstream PR #3864)
#elif defined(LR2021_RX_BOOSTED_GAIN)
  _prefs.rx_boosted_gain = LR2021_RX_BOOSTED_GAIN ? 1 : 0;
#endif
  _prefs.radio_fem_rxgain = 1;
  _prefs.radio_fem_txgain = 0;

  pending_discover_tag = 0;
  pending_discover_until = 0;

  memset(default_scope.key, 0, sizeof(default_scope.key));
#ifdef WITH_MAILBOX
  mailbox_deliver_owner = -1;
  mailbox_next_send = mailbox_save_at = mailbox_next_expire = mailbox_learn_until = 0;
  mailbox_confirm = false;
  mailbox_wait_until = 0;
  memset(mailbox_try_after, 0, sizeof(mailbox_try_after));
#endif
#ifdef WITH_LORA_OTA
  ota_commit_at = 0;
  ota_on_side = false;
  ota_radio_away = false;
  ota_ident[0] = 0;
  ota_probe_sent = ota_verdict_done = false;
#endif
  psave_next_check = psave_next_wake_check = 0;
  psave_radio_off = false;
  psave_held = 0;
#ifdef WITH_TELEMETRY_HISTORY
  history_next = history_save_at = 0;
  history_rx = history_tx = history_air = 0;
#endif
  the_instance = this;
#ifdef WITH_PACKET_FILTER
  filter.setKnownFn(&MyMesh::filterKnowsKey, this);
  filter.setAirFn(&MyMesh::filterAirtime, this);
#endif
}

void MyMesh::begin(FILESYSTEM *fs) {
#ifdef WITH_REPEATER_BLE
  memset(&ble_client, 0, sizeof(ble_client));
  ble_client.permissions = PERM_ACL_ADMIN;
  memset(ble_client.id.pub_key, 0xB1, PUB_KEY_SIZE);   // no real key: only an owner tag for the OTA
#endif
  mesh::Mesh::begin();
  _fs = fs;
#ifndef NO_DIAGNOSE
  diag_host.setFs(fs);
#endif
  // load persisted prefs
  _cli.loadPrefs(_fs);
#ifndef NO_MESH_CLOCK
  applyMeshClockPrefs();
#endif
  acl.load(_fs, self_id);
#ifdef WITH_PACKET_FILTER
  { uint32_t s; getRNG()->random((uint8_t*)&s, sizeof(s)); filter.seed(s); }   // per-boot advert limiter salt
  FilterStore::begin(_fs, filter, millis(), getRTCClock()->getCurrentTime());
#endif
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  if (qspi.begin()) {
    ota_target.setQspi(&qspi);
  #ifdef FS_SAFE_COPY
    if (!safe_ring.scanned()) safe_ring.scan();   // the flash did not answer in fsCheckAtBoot(), does now
  #endif
  }
#endif
#ifdef WITH_MAILBOX
  loadMailbox();
#endif
  loadPowerSave();
  loadBatteryCapacity();
#if ENV_INCLUDE_BQ25798
  loadCharger();
#endif
#if SOLAR_BOARD_AUTO
  loadSolarBoard();   // before loadMppt(): the PWM tracker exists only on the CN3791 board
#endif
#ifdef SOLAR_MPPT_PWM_PIN
  loadMppt();
#endif
  // the battery's day (today / yesterday in `battery`) ends at local midnight, not at 00:00 UTC
  sensors.setDayClock([]() -> uint32_t { return the_instance->localClock(); });
#ifdef WITH_TELEMETRY_HISTORY
  loadHistory();
  history_next = futureMillis(TH_DAY_MINS * 60000UL);
  history_save_at = futureMillis(HISTORY_SAVE_EVERY);
#endif
#ifdef WITH_LORA_OTA
  // "<version> <date> <commit>|<board>", at most 60 characters (what INFO sends); see helpers/OtaIdent.h
#ifdef FIRMWARE_ENV
  formatOtaIdent(ota_ident, 61, FIRMWARE_VERSION, FIRMWARE_BUILD_DATE, FIRMWARE_COMMIT, FIRMWARE_ENV,
                 board.getManufacturerName());
#else
  formatOtaIdent(ota_ident, 61, FIRMWARE_VERSION, FIRMWARE_BUILD_DATE, FIRMWARE_COMMIT, NULL,
                 board.getManufacturerName());
#endif
  lora_ota.setIdent(ota_ident);
  lora_ota.setShaStore(otaShaLoad, otaShaSave, _fs, otaShaDrop);
  lora_ota.setEnabled(_fs->exists(OTA_ON_FILE));
  lora_ota.setRadioCheck([](void*, const OtaRadioParams& p) {
    return radio_driver.paramsSupported(p.freq, p.bw, p.sf, p.cr);
  }, NULL);
  lora_ota.setFskSupported(radio_driver.fskSupported());   // the side channel can go GFSK (sf 0), see SX126xFsk.h
#ifdef OTA_RESCUE
  if (NRF52RescueSlotTarget::possible()) lora_ota.setSideTarget(&rescue_slot);
  syncRescueConfig();
#endif
  lora_ota.setPowerCheck([](void*) {
    uint16_t mv = battMilliVolts();   // 0 or very low: the board cannot measure it
    if (the_instance->psave.stage() >= PSAVE_CRITICAL) return false;
    uint16_t min_mv = gaugeChemistry() == 1 ? OTA_MIN_BATT_MV_LFP : OTA_MIN_BATT_MV;   // LiFePO4 never rests at 3.7 V
    return extPowered() || mv < 1000 || mv >= min_mv;
  }, NULL);
#endif
  // TODO: key_store.begin();
  region_map.load(_fs);

  // establish default-scope
  {
    RegionEntry* r = region_map.getDefaultRegion();
    if (r) {
      region_map.getTransportKeysFor(*r, &default_scope, 1);
    } else {
#ifdef DEFAULT_FLOOD_SCOPE_NAME
      r = region_map.findByName(DEFAULT_FLOOD_SCOPE_NAME);
      if (r == NULL) {
        r = region_map.putRegion(DEFAULT_FLOOD_SCOPE_NAME, 0);  // auto-create the default scope region
        if (r) { r->flags = 0; }   // Allow-flood
      }
      if (r) {
        region_map.setDefaultRegion(r);
        region_map.getTransportKeysFor(*r, &default_scope, 1);
      }
#endif
    }
  }

#if defined(WITH_BRIDGE)
  if (_prefs.bridge_enabled) {
    bridge.begin();
  }
#endif

  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);

  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);
  radio_driver.setRxPowerSave(_prefs.rx_powersave);   // 0 = off: continuous receive as before
  MESH_DEBUG_PRINTLN("RX Boosted Gain Mode: %s",
                     radio_driver.getRxBoostedGainMode() ? "Enabled" : "Disabled");

  board.attachDynamicPrefs(_prefs.getCustom());

  updateAdvertTimer();
  updateFloodAdvertTimer();

  board.setAdcMultiplier(_prefs.adc_multiplier);

#if ENV_INCLUDE_GPS == 1
  applyGpsPrefs();
#endif
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis, uint8_t path_hash_size) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, path_hash_size);
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, path_hash_size);
  }
}

bool MyMesh::tempRadioSupported(float freq, float bw, uint8_t sf, uint8_t cr) {
#ifdef WITH_LORA_OTA
  if (lora_ota.isActive()) return false;
#endif
  return radio_driver.paramsSupported(freq, bw, sf, cr);
}

void MyMesh::applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) {
#ifdef WITH_LORA_OTA
  if (lora_ota.isActive()) return;
  // as on the OTA side channel: no rx duty cycle (it would miss the app's requests), adverts and mailbox
  // deliveries held (they would go out on the temporary settings), no deep sleep; all undone at the revert
  ota_radio_away = true;
  radio_driver.suspendRxDuty(true);
#endif
  set_radio_at = futureMillis(2000); // give CLI reply some time to be sent back, before applying temp radio params
  pending_freq = freq;
  pending_bw = bw;
  pending_sf = sf;
  pending_cr = cr;

  revert_radio_at = futureMillis(2000 + (uint32_t)timeout_mins * 60000UL); // schedule when to revert radio params
}

bool MyMesh::formatFileSystem() {   // `erase`: a fresh start, so the safe copy goes too (else the next start puts it back)
#ifdef FS_SAFE_COPY
  if (qspi.ok()) safe_ring.clear();
#endif
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  return InternalFS.format();
#elif defined(RP2040_PLATFORM)
  return LittleFS.format();
#elif defined(ESP32)
  return SPIFFS.format();
#else
#error "need to implement file system erase"
  return false;
#endif
}

void MyMesh::sendSelfAdvertisement(int delay_millis, bool flood) {
  mesh::Packet *pkt = createSelfAdvert();
  if (pkt) {
    if (flood) {
      sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);
    } else {
      sendZeroHop(pkt, delay_millis);
    }
  } else {
    MESH_DEBUG_PRINTLN("ERROR: unable to create advertisement packet!");
  }
}

void MyMesh::updateAdvertTimer() {
  if (_prefs.advert_interval > 0) { // schedule local advert timer
    uint32_t factor = psave.stage() >= PSAVE_LOW ? 2 : 1;   // battery low: half as often
    next_local_advert = futureMillis(((uint32_t)_prefs.advert_interval) * 2 * 60 * 1000 * factor);
  } else {
    next_local_advert = 0; // stop the timer
  }
}

void MyMesh::updateFloodAdvertTimer() {
  if (_prefs.flood_advert_interval > 0) { // schedule flood advert timer
    uint32_t factor = psave.stage() >= PSAVE_LOW ? 2 : 1;   // battery low: half as often
    next_flood_advert = futureMillis(((uint32_t)_prefs.flood_advert_interval) * 60 * 60 * 1000 * factor);
  } else {
    next_flood_advert = 0; // stop the timer
  }
}

void MyMesh::dumpLogFile() {
#if defined(RP2040_PLATFORM)
  File f = _fs->open(PACKET_LOG_FILE, "r");
#else
  File f = _fs->open(PACKET_LOG_FILE);
#endif
  if (f) {
    while (f.available()) {
      int c = f.read();
      if (c < 0) break;
      Serial.print((char)c);
    }
    f.close();
  }
}

void MyMesh::setTxPower(int8_t power_dbm) {
  radio_driver.setTxPower(power_dbm);
}

bool MyMesh::setRxBoostedGain(bool enable) {
  return radio_driver.setRxBoostedGainMode(enable);
}

#if defined(USE_LR2021)
bool MyMesh::configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) {
  return radio_driver.configSideDetectors(sideDetSFs, num, bw);
}
#endif

void MyMesh::formatNeighborsReply(char *reply) {
  char *dp = reply;

#if MAX_NEIGHBOURS
  // create copy of neighbours list, skipping empty entries so we can sort it separately from main list
  int16_t neighbours_count = 0;
  NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    auto neighbour = &neighbours[i];
    if (neighbour->heard_timestamp > 0) {
      sorted_neighbours[neighbours_count] = neighbour;
      neighbours_count++;
    }
  }

  // sort neighbours newest to oldest
  std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
    return a->heard_timestamp > b->heard_timestamp; // desc
  });

  // the reply buffer is 160 bytes and may already hold a 3-byte "xx|" tag: 155 + the null at most
  uint32_t now = getRTCClock()->getCurrentTime();
  for (int i = 0; i < neighbours_count; i++) {
    NeighbourInfo *neighbour = sorted_neighbours[i];

    char hex[10];
    // get 4 bytes of neighbour id as hex
    mesh::Utils::toHex(hex, neighbour->id.pub_key, 4);

    // add next neighbour, on a new line if not the first, only when it fits whole
    char entry[40];
    uint32_t secs_ago = now > neighbour->heard_timestamp ? now - neighbour->heard_timestamp : 0;
    int n = snprintf(entry, sizeof(entry), "%s%s:%d:%d", i > 0 ? "\n" : "", hex, (int)secs_ago, neighbour->snr);   // %d as before
    if (n <= 0 || (dp - reply) + n > 155) break;
    memcpy(dp, entry, n + 1);
    dp += n;
  }
#endif
  if (dp == reply) { // no neighbours, need empty response
    strcpy(dp, "-none-");
    dp += 6;
  }
  *dp = 0; // null terminator
}

void MyMesh::formatNeighborsNamesReply(int offset, char *reply) {
#if MAX_NEIGHBOURS
  int16_t neighbours_count = 0;
  NeighbourInfo* sorted_neighbours[MAX_NEIGHBOURS];
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    auto neighbour = &neighbours[i];
    if (neighbour->heard_timestamp > 0) {
      sorted_neighbours[neighbours_count++] = neighbour;
    }
  }
  std::sort(sorted_neighbours, sorted_neighbours + neighbours_count, [](const NeighbourInfo* a, const NeighbourInfo* b) {
    return a->heard_timestamp > b->heard_timestamp; // desc
  });

  NeighbourNames::CliEntry items[MAX_NEIGHBOURS];
  uint32_t now = getRTCClock()->getCurrentTime();
  for (int i = 0; i < neighbours_count; i++) {
    items[i].pub_key = sorted_neighbours[i]->id.pub_key;
    items[i].secs_ago = now > sorted_neighbours[i]->heard_timestamp ? now - sorted_neighbours[i]->heard_timestamp : 0;
    items[i].snr = sorted_neighbours[i]->snr;
    items[i].name = sorted_neighbours[i]->name;
  }
  NeighbourNames::formatCliReply(items, neighbours_count, offset, reply, 155);
#else
  (void)offset;
  strcpy(reply, "-none-");
#endif
}

void MyMesh::removeNeighbor(const uint8_t *pubkey, int key_len) {
#if MAX_NEIGHBOURS
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    NeighbourInfo *neighbour = &neighbours[i];
    if (memcmp(neighbour->id.pub_key, pubkey, key_len) == 0) {
      neighbours[i] = NeighbourInfo(); // clear neighbour entry
    }
  }
#endif
}

void MyMesh::startRegionsLoad() {
  temp_map.resetFrom(region_map);   // rebuild regions in a temp instance
  memset(load_stack, 0, sizeof(load_stack));
  load_stack[0] = &temp_map.getWildcard();
  region_load_active = true;
}

bool MyMesh::saveRegions() {
  return region_map.save(_fs);
}

void MyMesh::onDefaultRegionChanged(const RegionEntry* r) {
  if (r) {
    region_map.getTransportKeysFor(*r, &default_scope, 1);
  } else {
    memset(default_scope.key, 0, sizeof(default_scope.key));
  }
}

void MyMesh::formatStatsReply(char *reply) {
  StatsFormatHelper::formatCoreStats(reply, board, *_ms, _err_flags, _mgr);
}

void MyMesh::formatRadioStatsReply(char *reply) {
  StatsFormatHelper::formatRadioStats(reply, _radio, radio_driver, getTotalAirTime(), getReceiveAirTime());
}

void MyMesh::formatPacketStatsReply(char *reply) {
  StatsFormatHelper::formatPacketStats(reply, radio_driver, getNumSentFlood(), getNumSentDirect(),
                                       getNumRecvFlood(), getNumRecvDirect());
}

void MyMesh::saveIdentity(const mesh::LocalIdentity &new_id) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  IdentityStore store(*_fs, "");
#elif defined(ESP32)
  IdentityStore store(*_fs, "/identity");
#elif defined(RP2040_PLATFORM)
  IdentityStore store(*_fs, "/identity");
#else
#error "need to define saveIdentity()"
#endif
  store.save("_main", new_id);
  safeCopySoon();
}

void MyMesh::clearStats() {
#ifndef NO_DIAGNOSE
  diag.stop();   // the counters of a run would start over
#endif
  radio_driver.resetStats();
#ifdef WITH_TELEMETRY_HISTORY
  history_rx = 0;
  history_tx = 0;
#endif
  resetStats();
  ((SimpleMeshTables *)getTables())->resetStats();
}

static bool isValidHex(const char* s, int len) {
  for (int i = 0; i < len; i++) {
    char c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
  }
  return true;
}

uint32_t MyMesh::replyDelay(uint32_t normal_ms) const {
  if (!revert_radio_at || set_radio_at) return normal_ms;
  return pending_sf == 0 ? TEMP_RADIO_REPLY_DELAY_FSK : TEMP_RADIO_REPLY_DELAY;   // pending_*: the settings now in use
}

#ifdef WITH_LORA_OTA
// The settings an app backup reads (its `get` keys, in its order) and `ota` (on/off). `get all <page>` gives them
// in pages that fit one reply, `get cfghash` only the hash of all of them (plus the firmware and the packet
// filter's settings and lists): an app that kept a backup with the same hash needs to read nothing again.
static const char* const GET_ALL_KEYS[] = {
  "name", "radio", "tx", "af", "lat", "lon", "repeat", "advert.interval", "flood.advert.interval",
  "guest.password", "ro.password", "owner.info", "flood.max", "flood.max.unscoped", "flood.max.advert", "loop.detect",
  "allow.read.only", "int.thresh", "cad", "radio.rxgain", "rxdelay", "txdelay", "direct.txdelay",
  "agc.reset.interval", "path.hash.mode", "multi.acks", "tz.offset", "tz.dst", "ota",
};
#define GET_ALL_COUNT     (sizeof(GET_ALL_KEYS) / sizeof(GET_ALL_KEYS[0]))
#define GET_ALL_PAGE_MAX  132   // items per page; with "> 12/12 hhhhhhhh " and the 3-byte prefix well inside one reply

static void fnv(uint32_t& h, const char* s, size_t n) {
  for (size_t i = 0; i < n; i++) { h ^= (uint8_t)s[i]; h *= 16777619u; }
}

// page 0: "> <hash>"; page >= 1: "> <page>/<pages> <hash> key=value\nkey=value..." (a value's '\' and newline as
// "\\" and "\n"); "key" alone: this firmware has no such setting; "key!": too long for a page, ask `get key`.
void MyMesh::getAll(uint32_t sender_timestamp, int page, char* reply) {
  if (region_load_active) {   // the `get ...` below would be taken for region lines
    strcpy(reply, "Err - region load in progress");
    return;
  }
  static char cmd[32];
  static char val[176];
  static char item[GET_ALL_PAGE_MAX + 1];
  static char out[GET_ALL_PAGE_MAX + 1];
  uint32_t h = 2166136261u;
  fnv(h, ota_ident, strlen(ota_ident));
#ifdef WITH_PACKET_FILTER
  uint32_t fs = filter.prefsSignature();
  fnv(h, (const char*)&fs, sizeof(fs));
#endif
  int cur = 1, used = 0, olen = 0;
  out[0] = 0;
  for (size_t k = 0; k < GET_ALL_COUNT; k++) {
    const char* key = GET_ALL_KEYS[k];
    const char* v = NULL;
    if (strcmp(key, "ota") == 0) {
      v = lora_ota.isEnabled() ? "on" : "off";   // not its state: that changes during an update
    } else {
      snprintf(cmd, sizeof(cmd), "get %s", key);
      val[0] = 0;
      handleCommand(sender_timestamp, cmd, val);
      if (val[0] == '>' && val[1] == ' ') v = &val[2];
    }
    fnv(h, key, strlen(key));
    if (v) { fnv(h, "=", 1); fnv(h, v, strlen(v)); }
    fnv(h, "\n", 1);
    if (page == 0) continue;
    // the item, escaped
    int n = snprintf(item, sizeof(item), "%s%s", key, v ? "=" : "");
    bool fits = n < (int)sizeof(item);
    for (const char* c = v; v && *c && fits; c++) {
      const char* e = *c == '\\' ? "\\\\" : *c == '\n' ? "\\n" : NULL;
      int add = e ? 2 : 1;
      if (n + add > GET_ALL_PAGE_MAX) { fits = false; break; }
      if (e) { item[n++] = e[0]; item[n++] = e[1]; } else item[n++] = *c;
    }
    if (!fits) n = snprintf(item, sizeof(item), "%s!", key);
    item[n] = 0;
    int need = (used ? 1 : 0) + n;
    if (used + need > GET_ALL_PAGE_MAX) { cur++; used = 0; need = n; }
    if (cur == page) {
      if (olen) out[olen++] = '\n';
      memcpy(&out[olen], item, n);
      olen += n;
      out[olen] = 0;
    }
    used += need;
  }
  if (page == 0) {
    sprintf(reply, "> %08lx", (unsigned long)h);
  } else if (page > cur) {
    sprintf(reply, "Err - %d pages", cur);
  } else {
    sprintf(reply, "> %d/%d %08lx %s", page, cur, (unsigned long)h, out);
  }
}
#endif

void MyMesh::handleCommand(uint32_t sender_timestamp, char *command, char *reply) {
  char *reply0 = reply;
  // optional prefix (for companion radio CLI). Strip it before the 'region load' check, otherwise the
  // terminating blank line arrives as "XX|" and could never end the load. (len 3 only counts while loading)
  if (!region_load_active) { while (*command == ' ') command++; }   // (indent is significant while loading)
  if (command[0] && command[1] && command[2] == '|' && (strlen(command) > 4 || region_load_active)) {
    memcpy(reply, command, 3);                    // reflect the prefix back
    reply += 3;
    command += 3;
  }
  if (region_load_active) {
    if (StrHelper::isBlank(command)) {  // empty/blank line, signal to terminate 'load' operation
      region_map = temp_map;  // copy over the temp instance as new current map
      region_load_active = false;
      onDefaultRegionChanged(region_map.getDefaultRegion());

      sprintf(reply, "OK - loaded %d regions", region_map.getCount());
    } else {
      char *np = command;
      while (*np == ' ') np++;   // skip indent
      int indent = np - command;

      char *ep = np;
      while (RegionMap::is_name_char(*ep)) ep++;
      if (*ep) { *ep++ = 0; }  // set null terminator for end of name

      while (*ep && *ep != 'F') ep++;  // look for (optional) flags

      if (indent > 0 && indent < 8 && strlen(np) > 0) {
        auto parent = load_stack[indent - 1];
        if (parent) {
          auto old = region_map.findByName(np);
          auto nw = temp_map.putRegion(np, parent->id, old ? old->id : 0);  // carry-over the current ID (if name already exists)
          if (nw) {
            nw->flags = old ? old->flags : (*ep == 'F' ? 0 : REGION_DENY_FLOOD);   // carry-over flags from curr

            load_stack[indent] = nw;  // keep pointers to parent regions, to resolve parent_id's
          }
        }
      }
      reply0[0] = 0;   // no reply per line (nor the reflected prefix)
    }
    return;
  }

  while (*command == ' ') command++; // skip leading spaces

#ifndef NO_DIAGNOSE
  if (diag.handleCli(command, reply)) return;   // `diagnose ...`; any `set ...` or `tempradio` first stops a run
#endif

  // handle ACL related commands
  if (memcmp(command, "setperm ", 8) == 0) {   // format:  setperm {pubkey-hex} {permissions-int8}
    char* hex = &command[8];
    char* sp = strchr(hex, ' ');   // look for separator char
    if (sp == NULL) {
      strcpy(reply, "Err - bad params");
    } else {
      *sp++ = 0;   // replace space with null terminator

      uint8_t pubkey[PUB_KEY_SIZE];
      int hex_len = min((int)strlen(hex), PUB_KEY_SIZE * 2);
      if (hex_len < 2 || (hex_len & 1) || !isValidHex(hex, hex_len)) {   // an empty prefix would match (and delete) the first ACL entry
        strcpy(reply, "Err - bad pubkey");
      } else if (mesh::Utils::fromHex(pubkey, hex_len / 2, hex)) {
        // strict: atoi() takes text as 0, and 0 deletes the client
        char* end = sp;
        long perms = strtol(sp, &end, 10);
        bool number = end != sp;
        while (*end == ' ') end++;
        if (!number || *end != 0 || perms < 0 || perms > 255) {
          strcpy(reply, "Err - bad perm");
        } else if (acl.applyPermissions(self_id, pubkey, hex_len / 2, (uint8_t)perms)) {
          dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);   // trigger acl.save()
          strcpy(reply, "OK");
        } else {
          strcpy(reply, "Err - invalid params");
        }
      } else {
        strcpy(reply, "Err - bad pubkey");
      }
    }
  } else if (sender_timestamp == 0 && strcmp(command, "get acl") == 0) {
    Serial.println("ACL:");
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->permissions == 0) continue;  // skip deleted (or guest) entries

      Serial.printf("%02X ", c->permissions);
      mesh::Utils::printHex(Serial, c->id.pub_key, PUB_KEY_SIZE);
      Serial.printf("\n");
    }
    reply0[0] = 0;
  } else if (strcmp(command, "selftest") == 0) {
    formatSelfTest(reply);
  } else if (memcmp(command, "fs", 2) == 0 && (command[2] == 0 || command[2] == ' ')) {
    handleFsCommand(&command[2], reply);
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  } else if (strcmp(command, "qspi") == 0) {
    // diagnostics only: the external flash probed again ("ok:856015", "init:5", "id:000000" + the pins
    // by hand); what the mailbox and OTA use stays as found at boot
    if (lora_ota.isActive()) strcpy(reply, "Err - OTA in progress");
    else {
      char d[100];
      qspi.diagnose(d, sizeof(d));
      snprintf(reply, 155, "qspi %s", d);
    }
#endif
  } else if (memcmp(command, "battsave", 8) == 0 && (command[8] == 0 || command[8] == ' ')) {
    // not upstream's `powersaving` (MCU sleep between packets): steps by battery voltage
    handlePowerSaveCommand(&command[8], reply);
  } else if (memcmp(command, "battery", 7) == 0 && (command[7] == 0 || command[7] == ' ')) {
    handleBatteryCommand(&command[7], reply);
#if ENV_INCLUDE_BQ25798 || ENV_INCLUDE_INA260
  } else if (memcmp(command, "charger", 7) == 0 && (command[7] == 0 || command[7] == ' ')) {
    handleChargerCommand(&command[7], reply);
#endif
#if defined(SOLAR_MPPT_PWM_PIN) || ENV_INCLUDE_BQ25798 || ENV_INCLUDE_INA260
  } else if (memcmp(command, "mppt", 4) == 0 && (command[4] == 0 || command[4] == ' ')) {
    handleMpptCommand(&command[4], reply);
#endif
#if SOLAR_BOARD_AUTO
  } else if (memcmp(command, "solar", 5) == 0 && (command[5] == 0 || command[5] == ' ')) {
    handleSolarBoardCommand(&command[5], reply);
#endif
#if ENV_INCLUDE_INA260
  } else if (memcmp(command, "smppt", 5) == 0 && (command[5] == 0 || command[5] == ' ')) {
    // solar-smart-mppt board (an INA260 on 0x41 to the sensors, its own registers on 0x42)
#if ENV_PIN_SDA && ENV_PIN_SCL
    smpptCommand(Wire1, &command[5], reply, 155);
#else
    smpptCommand(Wire, &command[5], reply, 155);
#endif
#endif
#ifdef WITH_PACKET_FILTER
  } else if (memcmp(command, "filter", 6) == 0 && (command[6] == 0 || command[6] == ' ')) {
    handleFilterCommand(command, reply);
#endif
#ifdef WITH_MAILBOX
  } else if (memcmp(command, "mailbox", 7) == 0 && (command[7] == 0 || command[7] == ' ')) {
    handleMailboxCommand(&command[7], reply);
#endif
#ifdef WITH_LORA_OTA
  } else if (strcmp(command, "ota status") == 0) {
    static const char* states[] = { "idle", "receiving", "ready", "failed", "paused" };
    uint8_t st = lora_ota.getState();
    const char* back = "";
#ifdef NRF52_PLATFORM
    static const char* backs[] = { "", ", rolled back (trial)", ", rolled back after crashes", ", rolled back by hand" };
    int rb = ota_target.rolledBack();
    back = rb >= 0 && rb < 4 ? backs[rb] : "";
#endif
    snprintf(reply, 157, "> %s, %s%s%s, %s", lora_ota.isEnabled() ? "on" : "off", st < 5 ? states[st] : "?",
             ota_target.isUnconfirmed() ? ", new firmware not confirmed yet" : "", back, ota_ident);
  } else if (strcmp(command, "ota sha") == 0) {
    // 2 + 64 hex + " 1234567 bytes" is 80 characters, well inside the 160 of the reply buffer
    uint8_t sha[32];
    uint32_t size;
    if (lora_ota.isActive()) {   // hashing takes seconds: not during an update
      strcpy(reply, "Err - not now");
    } else if (!lora_ota.getImageSha(sha, &size)) {
      strcpy(reply, "Err - image hash failed");
    } else {
      char* p = reply;
      *p++ = '>'; *p++ = ' ';
      for (int i = 0; i < 32; i++) p += sprintf(p, "%02x", sha[i]);
      sprintf(p, " %lu bytes", (unsigned long)size);
    }
  } else if (strcmp(command, "set ota on") == 0 || strcmp(command, "set ota off") == 0) {
    bool on = command[9] == 'n';
    if (on) {
      _fs->remove(OTA_ON_FILE);
      File f = openForWrite(_fs, OTA_ON_FILE);
      if (f) {
        f.write((const uint8_t*)"1", 1);
        f.close();
      }
    } else {
      _fs->remove(OTA_ON_FILE);
    }
    lora_ota.setEnabled(_fs->exists(OTA_ON_FILE) && psave.stage() < PSAVE_CRITICAL);   // off also stops an update under way
    applyOtaAction();
    if (on && psave.stage() >= PSAVE_CRITICAL) {
      strcpy(reply, _fs->exists(OTA_ON_FILE) ? "OK - saved (paused: battery low)" : "Err - could not save");
    } else {
      strcpy(reply, lora_ota.isEnabled() == on ? "OK" : "Err - could not save");
    }
  } else if (strcmp(command, "ota rollback") == 0) {   // nRF52: needs our bootloader and the QSPI flash
    if (lora_ota.isActive()) {
      strcpy(reply, "Err - no previous firmware");
    } else {
      if (dirty_contacts_expiry) { dirty_contacts_expiry = 0; acl.save(_fs); }
#ifdef WITH_MAILBOX
      if (mailbox_save_at) { mailbox_save_at = 0; saveMailbox(); }
#endif
      if (!ota_target.rollback()) strcpy(reply, "Err - no previous firmware");
    }
  } else if (memcmp(command, "tempradio ", 10) == 0 && lora_ota.isActive()) {
    strcpy(reply, "Err - OTA in progress");
  } else if (strcmp(command, "tempradio off") == 0) {   // back to the normal settings now (the app read what it needed)
    // a switch still to come is dropped; the normal settings again in 500 ms (this reply goes out first). Also when it
    // had not switched yet: a second `tempradio` may be waiting while the radio is on the first one's settings
    set_radio_at = 0;
    if (revert_radio_at) revert_radio_at = futureMillis(TEMP_RADIO_OFF_DELAY);
    strcpy(reply, "OK");
#if SIDE_FSK
  } else if (strcmp(command, "get gfsk") == 0) {   // the last time on the GFSK side channel: sent, heard, noise
    radio_driver.formatFskStats(reply, 150);
#endif
  } else if (strcmp(command, "get cfghash") == 0) {
    getAll(sender_timestamp, 0, reply);
  } else if (strcmp(command, "get all") == 0 || memcmp(command, "get all ", 8) == 0) {
    int page = command[7] ? atoi(&command[8]) : 1;
    getAll(sender_timestamp, page < 1 ? 1 : page, reply);
#endif
#ifdef OTA_RESCUE
  } else if (strcmp(command, "rescue info") == 0) {
    const ota_rescue_info_t* ri = ota_rescue_info();
    if (!NRF52RescueSlotTarget::possible()) {
      strcpy(reply, "> not possible here (needs bootloader mcota3 or newer)");
    } else if (ri == NULL) {
      strcpy(reply, "> not installed");
    } else {
      sprintf(reply, "> installed, %lu bytes, crc %08lx, %s, config %s", (unsigned long)ri->size, (unsigned long)ri->crc,
              lora_ota.isActive() ? "not checked now" : rescueIntact(true) ? "intact" : "DAMAGED",   // checked again here
              rescueConfig() ? "ok" : "missing");
    }
  } else if (strcmp(command, "rescue") == 0) {   // start the rescue firmware (it tries this one again after 30 min, then every 6 h)
    if (lora_ota.isActive()) {
      strcpy(reply, "Err - OTA in progress");
    } else if (!NRF52RescueSlotTarget::installed() || !rescueConfig()) {
      strcpy(reply, "Err - no rescue firmware");
    } else if (!rescueIntact()) {   // the CRC from the start of this firmware (`rescue info` checks again)
      strcpy(reply, "Err - rescue firmware damaged (see rescue info)");
    } else {
      rescue_go_at = futureMillis(3000);   // the reply goes out first
      strcpy(reply, "OK - rescue firmware in 3 s");
    }
#endif
  } else if (memcmp(command, "discover.neighbors", 18) == 0 && (command[18] == 0 || command[18] == ' ')) {
    const char* sub = command + 18;
    while (*sub == ' ') sub++;
    if (*sub != 0) {
      strcpy(reply, "Err - discover.neighbors has no options");
    } else {
      sendNodeDiscoverReq();
      strcpy(reply, "OK - Discover sent");
    }
  } else if (memcmp(command, "neighbors.names", 15) == 0 && (command[15] == 0 || command[15] == ' ')) {
    const char* arg = command + 15;
    while (*arg == ' ') arg++;
    int offset = 0;
    if (*arg != 0) {
      char* end = NULL;
      long parsed = strtol(arg, &end, 10);
      while (end && *end == ' ') end++;
      if (!end || *end != 0 || parsed < 0 || parsed > 1000) {
        strcpy(reply, "Err - usage: neighbors.names [offset]");
        offset = -1;
      } else {
        offset = (int)parsed;
      }
    }
    if (offset >= 0) formatNeighborsNamesReply(offset, reply);
#ifdef WITH_REPEATER_BLE
  } else if (strcmp(command, "start ble") == 0 || strcmp(command, "start ota") == 0) {
    // a new one-time code each time, in the reply only (encrypted to the admin over LoRa)
    uint8_t code[RBLE_CODE_LEN / 2];
    getRNG()->random(code, sizeof(code));
    // the update over Bluetooth belongs to the admin who opened it, so one paused over LoRa goes on
    // over Bluetooth and back (the serial console has no key: a tag of its own)
    if (cli_sender == &ble_client) { /* from the link itself: the key it has stays */ }
    else if (cli_sender) memcpy(ble_client.id.pub_key, cli_sender->id.pub_key, PUB_KEY_SIZE);
    else memset(ble_client.id.pub_key, 0xB1, PUB_KEY_SIZE);
    repeater_ble.open(board.otaName(), code, command[6] == 'o', reply);
    memset(code, 0, sizeof(code));
  } else if (strcmp(command, "stop ble") == 0) {
    repeater_ble.close();
    strcpy(reply, "OK");
#endif
#ifndef NO_MESH_CLOCK
  } else if (memcmp(command, "clock mesh", 10) == 0 && (command[10] == 0 || command[10] == ' ')) {
    handleMeshClockCommand(&command[10], reply);
  } else{
    // an admin (or the app at login) setting the clock takes it over from mesh clock sync
    bool is_time = memcmp(command, "time ", 5) == 0;
    bool sets_clock = is_time || memcmp(command, "clock sync", 10) == 0;
    uint32_t curr = getRTCClock()->getCurrentTime();
    // the clock was set by mesh clock (adverts can be forged): an admin may set it back, which the
    // common `time` / `clock sync` refuse
    uint32_t target = is_time ? (uint32_t)atol(&command[5]) : sender_timestamp;
    if (sets_clock && mesh_clock.ownsClock() && target >= mesh_clock.getMinEpoch() && target < curr) {
      getRTCClock()->setCurrentTime(is_time ? target : target + 1);
      CommonGpsPrefs::onClockSetManually(sensors);
      strcpy(reply, "OK - clock set back from mesh time");
      mesh_clock.markExternal(MeshClock::SRC_ADMIN);
    } else {
      _cli.handleCommand(sender_timestamp, command, reply);  // common CLI commands
      if (sets_clock && memcmp(reply, "OK", 2) == 0) mesh_clock.markExternal(MeshClock::SRC_ADMIN);
    }
    saveMeshClockOwn();
  }
#else
  } else{
    _cli.handleCommand(sender_timestamp, command, reply);  // common CLI commands
  }
#endif
}

#ifndef NO_MESH_CLOCK
void MyMesh::applyMeshClockPrefs() {
  // out-of-range stored values fall back to the defaults
  if (!mesh_clock.setQuorum(_prefs.clock_mesh_quorum)) _prefs.clock_mesh_quorum = mesh_clock.getQuorum();
  if (!mesh_clock.setWindow(_prefs.clock_mesh_window)) _prefs.clock_mesh_window = mesh_clock.getWindow();
  if (!mesh_clock.setTimeout(_prefs.clock_mesh_timeout)) _prefs.clock_mesh_timeout = mesh_clock.getTimeout();
  mesh_clock.setEnabled(_prefs.clock_mesh != 0);
  // the last sync was ours and the RTC survived the reboot: go on re-syncing, not "clock already set"
  if (_prefs.clock_mesh_own) mesh_clock.resume(getRTCClock()->getCurrentTime(), (uint32_t)(uptime_millis / 1000));
}

// keep prefs.json's "own" in step with mesh clock (written only when it changes: first sync, admin/GPS takeover)
void MyMesh::saveMeshClockOwn() {
  uint8_t own = mesh_clock.ownsClock() ? 1 : 0;
  if (own != _prefs.clock_mesh_own) {
    _prefs.clock_mesh_own = own;
    savePrefs();
  }
}

void MyMesh::checkMeshClock() {
#if ENV_INCLUDE_GPS == 1
  // GPS owns the clock once it has a fix: mesh time never competes with it
  LocationProvider* loc = sensors.getLocationProvider();
  if (_prefs.gps_enabled && loc != NULL && loc->hasValidFix()) mesh_clock.markExternal(MeshClock::SRC_GPS);
#endif
  uint32_t new_time;
  uint32_t now = getRTCClock()->getCurrentTime();
  if (mesh_clock.poll(now, (uint32_t)(uptime_millis / 1000), &new_time)) {
    getRTCClock()->setCurrentTime(new_time);
    MESH_DEBUG_PRINTLN("mesh clock: set to %lu (was %lu)", (unsigned long)new_time, (unsigned long)now);
  }
  saveMeshClockOwn();
}

static bool parseClockArg(const char* s, uint32_t* out) {
  if (*s == 0) return false;
  uint32_t v = 0;
  for (; *s; s++) {
    if (*s < '0' || *s > '9' || v > 100000) return false;
    v = v * 10 + (*s - '0');
  }
  *out = v;
  return true;
}

static void formatClockTime(uint32_t t, char* out, size_t out_size) {
  DateTime dt = DateTime(t);
  snprintf(out, out_size, "%02d:%02d %d/%d/%d", dt.hour(), dt.minute(), dt.day(), dt.month(), dt.year());
}

#define CLOCK_NOT_SAVED "Err - set until a restart, not saved (flash full? see `fs`)"
// clock mesh                          state, sources, last sync
// clock mesh on|off
// clock mesh quorum <n> | window <secs> | timeout <mins>
void MyMesh::handleMeshClockCommand(const char* args, char* reply) {
  while (*args == ' ') args++;
  uint32_t v;
  if (*args == 0) {
    char now_s[24], last_s[24], step_s[16];
    formatClockTime(getRTCClock()->getCurrentTime(), now_s, sizeof(now_s));
    MeshClock::State st = mesh_clock.getState();
    if (st == MeshClock::OFF) {
      sprintf(reply, "> off, now %s UTC", now_s);
    } else if (st == MeshClock::STANDBY) {
      sprintf(reply, "> on, standby (%s), now %s UTC", MeshClock::sourceName(mesh_clock.getSource()), now_s);
    } else {
      if (mesh_clock.getSyncCount() > 0) {
        formatClockTime(mesh_clock.getLastSyncTime(), last_s, sizeof(last_s));
        MeshClock::formatStep(mesh_clock.getLastStep(), step_s, sizeof(step_s));
      } else {
        strcpy(last_s, "never");
        step_s[0] = 0;
      }
      sprintf(reply, "> on, %s, src %d/%d w%us t%um, last %s%s%s, now %s UTC",
              MeshClock::stateName(st), mesh_clock.getSourceCount(), (int)mesh_clock.getQuorum(),
              (unsigned)mesh_clock.getWindow(), (unsigned)mesh_clock.getTimeout(),
              last_s, step_s[0] ? " " : "", step_s, now_s);
      // why adverts were not used: bad stamp / heard over a hop / direct but not yet a known neighbour
      uint32_t rj = mesh_clock.getRejectedCount(), nd = mesh_clock.getNotDirectCount(), nk = mesh_clock.getNotKnownCount();
      if (rj | nd | nk) {
        size_t n = strlen(reply);
        if (n < 157) snprintf(reply + n, 157 - n, ", skip stamp %lu hop %lu new %lu", (unsigned long)rj, (unsigned long)nd, (unsigned long)nk);
      }
    }
  } else if (strcmp(args, "on") == 0 || strcmp(args, "off") == 0) {
    _prefs.clock_mesh = args[1] == 'n' ? 1 : 0;
    mesh_clock.setEnabled(_prefs.clock_mesh != 0);
    if (!_prefs.clock_mesh) _prefs.clock_mesh_own = 0;
    bool saved = savePrefsChecked();
    if (_prefs.clock_mesh) checkMeshClock();   // decide ownership right away
    strcpy(reply, saved ? "OK" : CLOCK_NOT_SAVED);
  } else if (memcmp(args, "quorum ", 7) == 0) {
    if (parseClockArg(&args[7], &v) && mesh_clock.setQuorum(v)) {
      _prefs.clock_mesh_quorum = (uint8_t)v;
      strcpy(reply, savePrefsChecked() ? "OK" : CLOCK_NOT_SAVED);
    } else {
      sprintf(reply, "Err - quorum %d-%d", (int)MeshClock::QUORUM_MIN, (int)MeshClock::QUORUM_MAX);
    }
  } else if (memcmp(args, "window ", 7) == 0) {
    if (parseClockArg(&args[7], &v) && mesh_clock.setWindow(v)) {
      _prefs.clock_mesh_window = (uint16_t)v;
      strcpy(reply, savePrefsChecked() ? "OK" : CLOCK_NOT_SAVED);
    } else {
      sprintf(reply, "Err - window %u-%u secs", (unsigned)MeshClock::WINDOW_MIN, (unsigned)MeshClock::WINDOW_MAX);
    }
  } else if (memcmp(args, "timeout ", 8) == 0) {
    if (parseClockArg(&args[8], &v) && mesh_clock.setTimeout(v)) {
      _prefs.clock_mesh_timeout = (uint16_t)v;
      strcpy(reply, savePrefsChecked() ? "OK" : CLOCK_NOT_SAVED);
    } else {
      sprintf(reply, "Err - timeout %u-%u mins", (unsigned)MeshClock::TIMEOUT_MIN, (unsigned)MeshClock::TIMEOUT_MAX);
    }
  } else {
    strcpy(reply, "Err - clock mesh [on|off|quorum N|window secs|timeout mins]");
  }
}
#endif   // NO_MESH_CLOCK

#ifdef WITH_REPEATER_BLE
void MyMesh::bleCli(char* command, char* reply) {
#ifdef WITH_LORA_OTA
  confirmOta();   // an admin reaches the console: the new firmware works
#endif
  cli_sender = &ble_client;   // a `start ble` from here keeps the owner key it has
  handleCommand(0, command, reply);   // no sender time, as on the serial console
  cli_sender = NULL;
}

int MyMesh::bleRequest(const uint8_t* req, size_t len, uint8_t* out, size_t max) {
  if (len == 0 || len > sizeof(reply_data) - 4) return 0;
  uint8_t payload[MAX_PACKET_PAYLOAD];
  memset(payload, 0, sizeof(payload));   // short requests read zeros, not old stack bytes
  memcpy(payload, req, len);
  uint32_t ts = getRTCClock()->getCurrentTime();
  int n = handleRequest(&ble_client, ts, payload, len, replyCap(NULL));   // reply_data: [timestamp][reply]
  if (n <= 4) return 0;
  n -= 4;
  if ((size_t)n > max) n = max;
  memcpy(out, &reply_data[4], n);
  return n;
}

int MyMesh::bleOta(const uint8_t* req, size_t len, uint8_t* out, size_t max) {
#ifdef WITH_LORA_OTA
  if (max < 128) return 0;
  // next to us by definition; the BLE key owns the update (a LoRa admin cannot take it over)
  otaPrepare();
  int n = lora_ota.handleRequest(ble_client.id.pub_key, true, req, len, out, millis());
  confirmOta();
  applyOtaAction();
  return n;
#else
  (void)req; (void)len; (void)out; (void)max;
  return 0;
#endif
}
#endif

void MyMesh::loop() {
#ifdef WITH_BRIDGE
  bridge.loop();
#endif
#ifdef OTA_RESCUE
  if (!rescue_checked && !lora_ota.isActive()) rescueIntact();   // once, right after start (~80 ms of CRC), cached
#endif

  mesh::Mesh::loop();

#ifdef WITH_PACKET_FILTER
  filter.tick(millis());   // the advert limiter's uptime clock must see every millis() wrap
  FilterStore::loop(_fs, filter, millis(), psave.stage() == PSAVE_NORMAL);   // the first-seen table, at most hourly
#endif
#if ENV_INCLUDE_BQ25798
  saveChargerCalIfDue();
  if (sensors.takeChargerAttached()) { loadCharger(); loadBatteryCapacity(); }   // missing at boot, answers now: its settings from /charger
#endif

#ifdef WITH_LORA_OTA
  bool hold_adverts = ota_radio_away;   // they would go out on the OTA side channel; sent once back
#else
  bool hold_adverts = false;
#endif
  if (hold_adverts) {
    // later
  } else if (next_flood_advert && millisHasNowPassed(next_flood_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    uint32_t delay_millis = 0;
    if (pkt) sendFloodScoped(default_scope, pkt, delay_millis, _prefs.path_hash_mode + 1);

    updateFloodAdvertTimer(); // schedule next flood advert
    updateAdvertTimer();      // also schedule local advert (so they don't overlap)
  } else if (next_local_advert && millisHasNowPassed(next_local_advert)) {
    mesh::Packet *pkt = createSelfAdvert();
    if (pkt) sendZeroHop(pkt);

    updateAdvertTimer(); // schedule next local advert
  }

  // a radio switch waits for what is being sent (e.g. the reply that announced it), up to a limit
  bool radio_idle = !isSending() && _mgr->getOutboundTotal() == 0;
  if (set_radio_at && millisHasNowPassed(set_radio_at) && !radio_idle && !millisHasNowPassed(set_radio_at + RADIO_SWITCH_WAIT_MAX)) {
    // not yet
  } else if (set_radio_at && millisHasNowPassed(set_radio_at)) { // apply pending (temporary) radio params
    set_radio_at = 0;                                     // clear timer
    radio_driver.setParams(pending_freq, pending_bw, pending_sf, pending_cr);
    MESH_DEBUG_PRINTLN("Temp radio params");
  }

  if (revert_radio_at && millisHasNowPassed(revert_radio_at) && !radio_idle
      && !millisHasNowPassed(revert_radio_at + RADIO_SWITCH_WAIT_MAX)) {
    // not yet
  } else if (revert_radio_at && millisHasNowPassed(revert_radio_at)) { // revert radio params to orig
    revert_radio_at = 0;                                        // clear timer
    radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    MESH_DEBUG_PRINTLN("Radio params restored");
#ifdef WITH_LORA_OTA
    ota_radio_away = false;
    radio_driver.suspendRxDuty(false);
#endif
  }

#ifdef WITH_LORA_OTA
  otaLoop();
  #ifdef QSPI_STORAGE
  qspi.loop();
  #endif
#endif
#ifdef WITH_MAILBOX
  mailboxLoop();
#endif
#ifndef NO_DIAGNOSE
  diag.loop();
#endif
  powerSaveLoop();
#ifdef WITH_TELEMETRY_HISTORY
  historyLoop();
#endif
  safeCopyLoop();
  if (BatteryGauge* g = sensors.getBatteryGauge()) {
    if (g->takeCapacityChanged()) {   // learnt from a full charge down to empty
      uint16_t cap[2] = { g->capacity(), 1 };
      writeSmallFile(_fs, BATT_CAP_FILE, cap, sizeof(cap));
    }
#if GAUGE_ESTIMATE
    if (g->takeEstimateChanged()) {   // a new sample from rest points (one or two a day), or cleared
      if (g->estimateSamples() == 0) {
        _fs->remove(BATT_EST_FILE);
      } else {
        uint16_t est[3] = { g->estimate(), g->estimateWeight(), g->estimateSamples() };
        writeSmallFile(_fs, BATT_EST_FILE, est, sizeof(est));
      }
    }
#endif
  }

  uint32_t curr = getRTCClock()->getCurrentTime();
  bool read_due = curr < last_read_time || curr - last_read_time >= SENSOR_READ_INTERVAL_SECS;   // clock set back: read now
  if (read_due) last_read_time = curr;
  if (read_due && hasTelemSubscriber(curr)) {   // our own: no sensor reads (I2C, power) without a subscriber
    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)battMilliVolts() / 1000.0f);
    // query other sensors -- target specific
    sensors.querySensors(0xFF, telemetry);  // allow all telemetry permissions
  	// This MCU temperature will be overridden by external sensors (if any)
    float temperature = board.getMCUTemperature();
    if (!isnan(temperature)) {   // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature);    // Built-in MCU Temperature
    }

    // compare with previous telemetry, check if any deltas are greater than subscriber minimums
    for (int i = 0; i < acl.getNumClients(); i++) {
      auto c = acl.getClientByIdx(i);
      if (c->permissions == 0 || c->extra.sensor.scope_region_id == 0 || c->extra.sensor.min_deltas_len == 0) continue;  // skip deleted entries, or Not subscribed to deltas
      RegionEntry* r = region_map.findById(c->extra.sensor.scope_region_id);
      if (r == NULL) continue;   // unknown region scope
      if (curr > c->extra.sensor.expiry_timestamp) continue;  // subscription now expired
      if (telemHasChanged(c)) {
        TransportKey scope;
        if (region_map.getTransportKeysFor(*r, &scope, 1) > 0) {
          const uint8_t max_telem = MAX_PACKET_PAYLOAD - CIPHER_MAC_SIZE - (CIPHER_BLOCK_SIZE - 1) - 8;
          uint8_t tlen = lppTruncate(telemetry.getBuffer(), telemetry.getSize(), max_telem);
          memcpy(reply_data, &c->extra.sensor.push_tag, 4);
          uint32_t timestamp = getRTCClock()->getCurrentTimeUnique();
          memcpy(&reply_data[4], &timestamp, 4);
          memcpy(&reply_data[8], telemetry.getBuffer(), tlen);

          mesh::Packet* reply = createDatagram(PAYLOAD_TYPE_RESPONSE, c->id, c->shared_secret, reply_data, 8 + tlen);
          if (reply) {
            if (c->out_path_len != OUT_PATH_UNKNOWN) {  // we have an out_path, so send DIRECT
              sendDirect(reply, c->out_path, c->out_path_len, 0);
            } else {
              sendFloodScoped(scope, reply, 0, _prefs.path_hash_mode + 1);
            }
          }
        }
      }
    }
  }

  // is pending dirty contacts write needed?
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
    acl.save(_fs);
    dirty_contacts_expiry = 0;
  }

#ifndef NO_MESH_CLOCK
  // mesh clock sync: notice a clock set elsewhere, re-sync for drift
  if (mesh_clock.isEnabled() && millisHasNowPassed(next_mesh_clock_check)) {
    checkMeshClock();
    next_mesh_clock_check = futureMillis(60000);
  }
#endif

  // update uptime
  uint32_t now = millis();
  uptime_millis += now - last_millis;
  last_millis = now;
}

#ifdef WITH_MAILBOX
#define MAILBOX_FILE  "/mailbox"
#define MAILBOX_TMP   "/mailbox.tmp"

struct MailboxFile {
  File& f;
  bool ok = true;
  MailboxFile(File& file) : f(file) { }
  void write(const uint8_t* p, int n) { if (f.write(p, n) != (size_t)n) ok = false; }
  int read(uint8_t* p, int n) { return f.read(p, n); }
};

#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
// the mailbox in the external flash: a ring of slots, [magic][seq][len][crc] then the data; the header
// is written last, so a save cut short is not seen and the slot before stays the newest
#define MAILBOX_QSPI_MAGIC  0x3158424D   // "MBX1"
#define MAILBOX_QSPI_HDR    16
static uint32_t mailbox_qspi_seq = 0, mailbox_qspi_slot = QSPI_MAILBOX_SLOTS - 1;

static uint32_t crc32Update(uint32_t crc, const uint8_t* p, int n) {
  crc = ~crc;
  while (n-- > 0) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)));
  }
  return ~crc;
}

struct MailboxQspiWriter {
  uint32_t base, pos = 0, erased = 0, crc = 0;
  bool ok = true;
  MailboxQspiWriter(uint32_t b) : base(b) { }
  void write(const uint8_t* p, int n) {
    if (!ok) return;
    uint32_t at = MAILBOX_QSPI_HDR + pos;
    if (at + n > QSPI_MAILBOX_SLOT) { ok = false; return; }
    while (erased < at + n) {
      if (!qspi.erase(base + erased)) { ok = false; return; }
      erased += QSPI_SECTOR;
    }
    if (!qspi.write(base + at, p, n)) ok = false;
    crc = crc32Update(crc, p, n);
    pos += n;
  }
};

struct MailboxQspiReader {
  uint32_t base, pos = 0, len;
  MailboxQspiReader(uint32_t b, uint32_t l) : base(b), len(l) { }
  int read(uint8_t* p, int n) {
    if (pos + n > len) n = len - pos;
    if (n <= 0 || !qspi.read(base + MAILBOX_QSPI_HDR + pos, p, n)) return 0;
    pos += n;
    return n;
  }
};

static bool mailboxSlotValid(uint32_t slot, uint32_t* seq, uint32_t* len) {
  uint32_t base = QSPI_MAILBOX_ADDR + slot * QSPI_MAILBOX_SLOT;
  uint32_t h[4];
  if (!qspi.read(base, (uint8_t*)h, sizeof(h)) || h[0] != MAILBOX_QSPI_MAGIC) return false;
  if (h[2] > QSPI_MAILBOX_SLOT - MAILBOX_QSPI_HDR) return false;
  uint32_t crc = 0;
  uint8_t buf[256];
  for (uint32_t off = 0; off < h[2]; off += sizeof(buf)) {
    uint32_t n = h[2] - off < sizeof(buf) ? h[2] - off : sizeof(buf);
    if (!qspi.read(base + MAILBOX_QSPI_HDR + off, buf, n)) return false;
    crc = crc32Update(crc, buf, n);
  }
  if (crc != h[3]) return false;
  *seq = h[1];
  *len = h[2];
  return true;
}

// true when the external flash holds a mailbox (then it is loaded)
static bool loadMailboxQspi(MailboxStore& mailbox) {
  bool found = false;
  uint32_t best_len = 0;
  for (uint32_t i = 0; i < QSPI_MAILBOX_SLOTS_OLD; i++) {   // the last 4 only until the first save here
    uint32_t seq, len;
    if (mailboxSlotValid(i, &seq, &len) && (!found || (int32_t)(seq - mailbox_qspi_seq) > 0)) {
      found = true;
      mailbox_qspi_seq = seq;
      mailbox_qspi_slot = i;
      best_len = len;
    }
  }
  if (!found) return false;
  MailboxQspiReader r(QSPI_MAILBOX_ADDR + mailbox_qspi_slot * QSPI_MAILBOX_SLOT, best_len);
  if (!mailbox.load(r)) MESH_DEBUG_PRINTLN("loadMailbox: damaged slot, mailbox reset");
  return true;
}

static bool saveMailboxQspi(const MailboxStore& mailbox) {
  uint32_t slot = (mailbox_qspi_slot + 1) % QSPI_MAILBOX_SLOTS;
  uint32_t base = QSPI_MAILBOX_ADDR + slot * QSPI_MAILBOX_SLOT;
  MailboxQspiWriter w(base);
  mailbox.save(w);
  if (!w.ok) return false;
  uint32_t h[4] = { MAILBOX_QSPI_MAGIC, mailbox_qspi_seq + 1, w.pos, w.crc };
  if (!qspi.write(base, (const uint8_t*)h, sizeof(h))) return false;
  mailbox_qspi_seq++;
  mailbox_qspi_slot = slot;
  return true;
}
#endif

void MyMesh::loadMailbox() {
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  if (qspi.ok()) {
    if (loadMailboxQspi(mailbox)) {
      mailbox.expire(getRTCClock()->getCurrentTime());
      // in one of the slots that are now the history's and the safe copy's: into the ring before they are written
      if (mailbox_qspi_slot >= QSPI_MAILBOX_SLOTS) saveMailboxQspi(mailbox);
      return;
    }
    // none there yet: the one in the internal flash (moved over with the next save)
  }
#endif
  if (!_fs->exists(MAILBOX_FILE) && _fs->exists(MAILBOX_TMP)) _fs->rename(MAILBOX_TMP, MAILBOX_FILE);
  if (!_fs->exists(MAILBOX_FILE)) return;
#if defined(RP2040_PLATFORM)
  File f = _fs->open(MAILBOX_FILE, "r");
#else
  File f = _fs->open(MAILBOX_FILE);
#endif
  if (!f) return;
  MailboxFile mf(f);
  if (!mailbox.load(mf)) {
    MESH_DEBUG_PRINTLN("loadMailbox: damaged file, mailbox reset");
  }
  f.close();
  mailbox.expire(getRTCClock()->getCurrentTime());   // the clock may have started over
}

void MyMesh::saveMailbox() {
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  if (qspi.ok()) {
    if (saveMailboxQspi(mailbox)) {
      if (_fs->exists(MAILBOX_FILE)) _fs->remove(MAILBOX_FILE);
      return;
    }
    MESH_DEBUG_PRINTLN("saveMailbox: external flash failed, internal file instead");
  }
#endif
  // write a temp file and rename it over the old one, so a reset mid-write keeps the old mailbox
  _fs->remove(MAILBOX_TMP);
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  File f = _fs->open(MAILBOX_TMP, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
  File f = _fs->open(MAILBOX_TMP, "w");
#else
  File f = _fs->open(MAILBOX_TMP, "w", true);
#endif
  if (!f) return;
  MailboxFile mf(f);
  mailbox.save(mf);
  f.close();
  if (mf.ok) {
    _fs->remove(MAILBOX_FILE);
    _fs->rename(MAILBOX_TMP, MAILBOX_FILE);
  } else {
    _fs->remove(MAILBOX_TMP);   // flash full: do not leave a partial file taking room
  }
}

// owners on the packet filter's block list: nothing is kept for them and nothing is handed over
void MyMesh::syncMailboxBlock() {
#ifdef WITH_PACKET_FILTER
  for (int i = 0; i < mailbox.config().num_owners; i++) {
    bool blocked = filter.isBlocked(mailbox.config().owners[i], false);
    mailbox.setBlocked(i, blocked);
    if (blocked && mailbox_deliver_owner == i) { mailbox_deliver_owner = -1; mailbox_wait_until = 0; }
  }
#endif
}

void MyMesh::onMailboxPacket(mesh::Packet* pkt) {
  if (!mailbox.isEnabled() || pkt->payload_len < 2) return;
  syncMailboxBlock();
  uint32_t now = getRTCClock()->getCurrentTime();
  uint8_t type = pkt->getPayloadType();

  // an owner's own flood packet with no hop yet: what was kept for it is handed over now. Only the
  // first byte of its key is in the packet (another node next to us may share it), so each message is
  // kept until the owner's ACK is heard, and only that ACK marks the owner as here (a neighbour with the
  // same byte must not stop new messages from being kept for an owner who is away).
  if (pkt->isRouteFlood() && pkt->getPathHashCount() == 0
      && (type == PAYLOAD_TYPE_TXT_MSG || type == PAYLOAD_TYPE_REQ || type == PAYLOAD_TYPE_RESPONSE || type == PAYLOAD_TYPE_PATH)) {
    for (int i = 0; i < mailbox.config().num_owners; i++) {
      if (mailbox.config().owners[i][0] == pkt->payload[1]) startMailboxDelivery(i, false);
    }
  }

  // the owner's ACK (or PATH with the ACK in it) for the message just handed over. An ACK names no
  // sender, so only one sent next to us counts: a flood with no hop yet, or a direct packet with no
  // hop left or routed through us; a PATH also carries its sender's hash. Any other ACK nearby
  // would drop a message that was never delivered.
  bool owner_ack = false;
  if (mailbox_wait_until && mailbox_deliver_owner >= 0
      && (type == PAYLOAD_TYPE_ACK || type == PAYLOAD_TYPE_PATH || type == PAYLOAD_TYPE_MULTIPART)) {
    owner_ack = pkt->isRouteFlood() ? pkt->getPathHashCount() == 0
        : pkt->getPathHashCount() == 0 || self_id.isHashMatch(pkt->path, pkt->getPathHashSize());
    if (type == PAYLOAD_TYPE_PATH) {
      owner_ack = owner_ack && pkt->payload_len >= 2 && pkt->payload[1] == mailbox.config().owners[mailbox_deliver_owner][0];
    }
  }
  if (owner_ack) {
    mailbox.markHeard(mailbox_deliver_owner, now);   // the ACK proves it is the owner, and next to us
    for (int i = 0; i < mailbox.count(); i++) {
      if (memcmp(mailbox.at(i).hash, mailbox_wait_hash, MAX_HASH_SIZE) == 0) {
        mailbox.remove(i);
        mailbox_save_at = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
        break;
      }
    }
    mailbox_wait_until = 0;
    mailbox_next_send = futureMillis(MAILBOX_SEND_GAP);   // it is here: the next one
  }
  if (psave.stage() >= PSAVE_CRITICAL) return;   // battery low: no new messages kept

  bool changed = false;
  if (type == PAYLOAD_TYPE_TXT_MSG && pkt->isRouteDirect() && pkt->getPathHashCount() == 0) {
    // no hop: from a neighbour of the owner, or another mailbox handing over; keeping it would
    // pass copies back and forth between mailboxes
  } else if (type == PAYLOAD_TYPE_TXT_MSG && getTables()->peekSeen(pkt)) {
    // heard before (a late copy from another repeater): kept then, or already handed over and gone; again
    // it would go to the owner a second time
  } else if (type == PAYLOAD_TYPE_TXT_MSG) {
    uint8_t hash[MAX_HASH_SIZE];
    pkt->calculatePacketHash(hash);
    changed = mailbox.onPacket(type, pkt->payload, pkt->payload_len, hash, now);
  } else if (type == PAYLOAD_TYPE_PATH) {
    changed = mailbox.onPathReply(pkt->payload, pkt->payload_len, now);
  }
  if (changed) mailbox_save_at = futureMillis(LAZY_CONTACTS_WRITE_DELAY);   // a sender's retries come in a burst
}

// Hand over what was kept for an owner heard with no hop between. 'proven': its signed advert, every
// message goes out and is removed. Else (only its 1-byte hash was seen) one message at a time stays
// kept until the owner's ACK is heard; no ACK in time = not the owner (or gone): the rest waits.
void MyMesh::startMailboxDelivery(int owner, bool proven) {
  if (proven && owner >= 0 && mailbox_deliver_owner == owner && mailbox_confirm) {
    // its signed advert came while one message waited for its ACK: the rest goes without waiting
    // (the waited one is still kept and goes again)
    mailbox_confirm = false;
    mailbox_wait_until = 0;
    mailbox_next_send = futureMillis(MAILBOX_SEND_GAP);
    return;
  }
  if (owner < 0 || mailbox_deliver_owner >= 0 || mailbox.countFor(owner) == 0) return;
  if (mailbox.isBlocked(owner)) return;
  if (psave.stage() >= PSAVE_CRITICAL) return;
  if (!proven && mailbox_try_after[owner] && !millisHasNowPassed(mailbox_try_after[owner])) return;
  if (!proven) mailbox_try_after[owner] = futureMillis(MAILBOX_RETRY_UNPROVEN);
  mailbox_deliver_owner = owner;
  mailbox_confirm = !proven;
  mailbox_wait_until = 0;
  mailbox_next_send = futureMillis(MAILBOX_FIRST_DELAY);
}

void MyMesh::mailboxLoop() {
  bool on_side_radio = false;
#ifdef WITH_LORA_OTA
  on_side_radio = ota_radio_away;   // the owner would not hear it there
#endif
  if (mailbox_wait_until && millisHasNowPassed(mailbox_wait_until)) {
    mailbox_wait_until = 0;          // no ACK: keep the message and the rest for the owner's advert
    mailbox_deliver_owner = -1;
  }
  if (mailbox_deliver_owner >= 0 && !mailbox_wait_until && !on_side_radio && millisHasNowPassed(mailbox_next_send)) {
    int i = mailbox.nextFor(mailbox_deliver_owner);
    mesh::Packet* pkt = i >= 0 ? obtainNewPacket() : NULL;
    if (i < 0) {
      mailbox_deliver_owner = -1;   // all handed over
    } else if (pkt) {
      const MailboxEntry& e = mailbox.at(i);
      pkt->header = (PAYLOAD_TYPE_TXT_MSG << PH_TYPE_SHIFT);   // ver 1, route set by sendZeroHop()
      pkt->payload_len = e.len;
      memcpy(pkt->payload, e.payload, e.len);
      sendZeroHop(pkt);             // no hop: only the owner next to us hears it, nobody repeats it
      if (mailbox_confirm) {
        memcpy(mailbox_wait_hash, e.hash, MAX_HASH_SIZE);
        mailbox_wait_until = futureMillis(MAILBOX_ACK_WAIT);
      } else {
        mailbox.remove(i);
        mailbox_save_at = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      }
      mailbox_next_send = futureMillis(MAILBOX_SEND_GAP);
    } else {
      mailbox_next_send = futureMillis(MAILBOX_SEND_GAP);   // no free packet, try again later
    }
  }

  if (millisHasNowPassed(mailbox_next_expire)) {
    mailbox_next_expire = futureMillis(MAILBOX_EXPIRE_EVERY);
    if (mailbox.expire(getRTCClock()->getCurrentTime())) mailbox_save_at = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  }

  // battery low: the mailbox stays in RAM (saved when the battery is back, or before the radio goes off)
  if (mailbox_save_at && millisHasNowPassed(mailbox_save_at) && psave.stage() == PSAVE_NORMAL) {
    mailbox_save_at = 0;
    saveMailbox();
  }
}

// mailbox                    state
// mailbox on|off
// mailbox add <pubkey-hex>   owner, the full 64-hex public key
// mailbox learn              the next companion advert heard with no hop (in 2 minutes) becomes an owner
// mailbox del <hex prefix>   owner and its messages
// mailbox list               owners: key prefix, kept messages, heard with no hop
// mailbox ttl <hours>        keep messages this long (1..720)
// mailbox away <minutes>     owner heard this recently = present, nothing kept (0..1440)
// mailbox clear              drop all kept messages
void MyMesh::handleMailboxCommand(char* args, char* reply) {
  while (*args == ' ') args++;
  MailboxConfig& c = mailbox.config();
  uint32_t now = getRTCClock()->getCurrentTime();
  bool save = true;

  if (*args == 0) {
    sprintf(reply, "%s, owners %d, kept %d/%d, ttl %dh, away %dmin", c.enabled ? "on" : "off",
            c.num_owners, mailbox.count(), MAILBOX_MAX, c.ttl_hours, c.away_mins);
    save = false;
  } else if (strcmp(args, "on") == 0 || strcmp(args, "off") == 0) {
    c.enabled = args[1] == 'n';
    if (!c.enabled) {
      mailbox_deliver_owner = -1;
      mailbox_wait_until = 0;
    }
    strcpy(reply, c.enabled && c.num_owners == 0 ? "OK - add an owner too" : "OK");
  } else if (memcmp(args, "add ", 4) == 0) {
    char* hex = &args[4];
    uint8_t key[PUB_KEY_SIZE];
    if (strlen(hex) != PUB_KEY_SIZE * 2 || !isValidHex(hex, PUB_KEY_SIZE * 2) || !mesh::Utils::fromHex(key, PUB_KEY_SIZE, hex)) {
      strcpy(reply, "Err - need the full 64-hex public key");
      save = false;
#ifdef WITH_PACKET_FILTER
    } else if (filter.isBlocked(key, false)) {
      strcpy(reply, "Err - that key is blocked (filter block)");
      save = false;
#endif
    } else if (!mailbox.addOwner(key)) {
      sprintf(reply, "Err - max %d owners", MAILBOX_MAX_OWNERS);
      save = false;
    } else {
      strcpy(reply, "OK");
    }
  } else if (strcmp(args, "learn") == 0) {
    if (c.num_owners >= MAILBOX_MAX_OWNERS) {
      sprintf(reply, "Err - max %d owners", MAILBOX_MAX_OWNERS);
    } else {
      mailbox_learn_until = futureMillis(MAILBOX_LEARN_TIME);
      strcpy(reply, "OK - send an advert (no hop) from the companion within 2 min");
    }
    save = false;
  } else if (memcmp(args, "del ", 4) == 0) {
    char* hex = &args[4];
    uint8_t key[PUB_KEY_SIZE];
    int hex_len = strlen(hex);
    int n = hex_len / 2;
    if (n < 1 || n > PUB_KEY_SIZE || (hex_len & 1) || !isValidHex(hex, hex_len) || !mesh::Utils::fromHex(key, n, hex)) {
      strcpy(reply, "Err - bad key");
      save = false;
    } else {
      int owner = mailbox.findOwner(key, n);
      if (owner >= 0 && mailbox.removeOwner(owner)) {
        for (int k = owner; k < c.num_owners; k++) {
          mailbox_try_after[k] = mailbox_try_after[k + 1];
        }
        mailbox_try_after[c.num_owners] = 0;
        mailbox_deliver_owner = -1;
        mailbox_wait_until = 0;
        strcpy(reply, "OK");
      } else {
        strcpy(reply, "Err - not an owner");
        save = false;
      }
    }
  } else if (strcmp(args, "list") == 0) {
    char* dp = reply;
    *dp = 0;
    for (int i = 0; i < c.num_owners; i++) {
      char hex[9];
      mesh::Utils::toHex(hex, c.owners[i], 4);
      dp += sprintf(dp, "%s%s: %d%s", i ? ", " : "", hex, mailbox.countFor(i), mailbox.isPresent(i, now) ? " here" : "");
    }
    if (c.num_owners == 0) strcpy(reply, "no owners");
    save = false;
  } else if (memcmp(args, "ttl ", 4) == 0) {
    const char* p = &args[4];
    while (*p == ' ') p++;
    char* end = NULL;
    long h = strtol(p, &end, 10);
    while (end && *end == ' ') end++;
    if (*p == 0 || !end || *end != 0 || h < 1 || h > 720) { strcpy(reply, "Err - 1..720 hours"); save = false; }
    else { c.ttl_hours = (uint16_t)h; strcpy(reply, "OK"); }
  } else if (memcmp(args, "away ", 5) == 0) {
    const char* p = &args[5];
    while (*p == ' ') p++;
    char* end = NULL;
    long m = strtol(p, &end, 10);
    while (end && *end == ' ') end++;
    if (*p == 0 || !end || *end != 0 || m < 0 || m > 1440) { strcpy(reply, "Err - 0..1440 minutes"); save = false; }
    else { c.away_mins = (uint16_t)m; strcpy(reply, "OK"); }
  } else if (strcmp(args, "clear") == 0) {
    mailbox.clear();
    mailbox_deliver_owner = -1;
    mailbox_wait_until = 0;
    strcpy(reply, "OK");
  } else {
    strcpy(reply, "Err - mailbox [on|off|learn|add|del|list|ttl|away|clear]");
    save = false;
  }
  if (save) saveMailbox();
}
#endif

// To check if there is pending work
bool MyMesh::hasPendingWork() const {
#if defined(WITH_BRIDGE)
  if (bridge.isRunning()) return true;  // bridge needs WiFi radio, can't sleep
#endif
#ifdef WITH_MAILBOX
  if (mailbox_deliver_owner >= 0 || (mailbox_save_at && psave.stage() == PSAVE_NORMAL)) return true;
#endif
#ifdef WITH_LORA_OTA
  if (lora_ota.isActive()) return true;
#endif
#ifndef NO_DIAGNOSE
  if (diag.state() == DIAG_RUN) return true;
#endif
  // short timers a 30 s sleep would hold up: tempradio start, ACL save, and a radio revert that is due soon
  if (set_radio_at || dirty_contacts_expiry) return true;
  if (revert_radio_at && (long)(revert_radio_at - millis()) < 30000) return true;
  return _mgr->getOutboundTotal() > 0;
}

#ifdef WITH_LORA_OTA
void MyMesh::otaPrepare() {
#ifdef OTA_RESCUE
  uint8_t f = 0;
  if (NRF52RescueSlotTarget::possible()) {
    f |= OTA_FLAG_RESCUE_CAN;
    if (NRF52RescueSlotTarget::installed() && rescueConfig() && rescueIntact()) f |= OTA_FLAG_RESCUE_OK;
  }
  lora_ota.setInfoFlags(f);
#endif
}
#endif

#ifdef OTA_RESCUE
// the rescue firmware is whole: its CRC-32 is read once (a CRC of 115 KB takes ~80 ms), not at every INFO
bool MyMesh::rescueIntact(bool recheck) {
  if (!rescue_checked || recheck) {
    rescue_intact = NRF52RescueSlotTarget::installed() && NRF52RescueSlotTarget::intact();
    rescue_checked = true;
  }
  return rescue_intact;
}

void MyMesh::syncRescueConfig() {
  if (!NRF52RescueSlotTarget::possible()) return;
  RescueConfig c;
  memset(&c, 0, sizeof(c));
  uint8_t keys[PRV_KEY_SIZE + PUB_KEY_SIZE];
  if (self_id.writeTo(keys, sizeof(keys)) != sizeof(keys)) return;
  memcpy(c.prv_key, keys, sizeof(c.prv_key));
  memcpy(c.pub_key, &keys[PRV_KEY_SIZE], sizeof(c.pub_key));
  memset(keys, 0, sizeof(keys));
  StrHelper::strncpy(c.password, _prefs.password, sizeof(c.password));
  StrHelper::strncpy(c.name, _prefs.node_name, sizeof(c.name));
  c.freq = _prefs.freq;
  c.bw = _prefs.bw;
  c.sf = _prefs.sf;
  c.cr = _prefs.cr;
  c.tx_power = _prefs.tx_power_dbm;
  c.airtime_factor = _prefs.airtime_factor;
  // the battery: the rescue firmware keeps its radio on all the time, so it sleeps at the 'off' step's voltage
  // (battsave); with no such step (the default) a little under 'critical' (or 'low'), the node's own limits.
  // The board must be able to measure it (not an INA226 / BQ25798 only battery). 0 = no protection.
  RescueConfigExt e;
  memset(&e, 0, sizeof(e));
  const PowerSaverConfig& ps = psave.config();
  if (ps.enabled && !sensors.batteryOnlyFromSensor()) {
    if (ps.off_mv) e.off_mv = ps.off_mv;
    else if (ps.crit_mv > RESCUE_OFF_BELOW_CRIT_MV + 2500) e.off_mv = ps.crit_mv - RESCUE_OFF_BELOW_CRIT_MV;
    else if (ps.low_mv > 2800) e.off_mv = ps.low_mv - 300;
  }
  e.adc_mult = _prefs.adc_multiplier;
  if (!rescueConfigSave(c, e)) MESH_DEBUG_PRINTLN("rescue: could not save its settings");
  memset(&c, 0, sizeof(c));
}
#endif

#ifdef WITH_LORA_OTA
void MyMesh::applyOtaAction() {
  switch (lora_ota.takeAction()) {
  case LoraOta::ACT_SIDE_RADIO: {
    const OtaRadioParams& side = lora_ota.sideRadio();
    ota_on_side = true;
    ota_radio_away = true;
    radio_driver.suspendRxDuty(true);   // no rx duty cycle while on the side channel
    pending_freq = side.freq;
    pending_bw = side.bw;
    pending_sf = side.sf;
    pending_cr = side.cr;
    set_radio_at = futureMillis(OTA_SIDE_RADIO_DELAY);
    revert_radio_at = futureMillis(OTA_SIDE_RADIO_DELAY + OTA_MAX_SIDE_MILLIS);
    break;
  }
  case LoraOta::ACT_RESTORE_RADIO:
    ota_commit_at = 0;   // an ABORT after END: no reboot
    if (ota_on_side) {
      set_radio_at = 0;
      revert_radio_at = futureMillis(OTA_RESTORE_DELAY);
      ota_on_side = false;
    }
    break;
  case LoraOta::ACT_COMMIT:
    ota_commit_at = futureMillis(OTA_COMMIT_DELAY);
    break;
  default:
    break;
  }
}

// A new firmware is kept when its radio works: after 10 min it has sent a packet and heard one.
// A quiet place may have nothing to hear for long: after an hour a sane noise floor will do (the
// radio answers and listens). Not even that: back to the firmware before, where there is one.
// An admin who logs in confirms it at once (see above).
void MyMesh::otaLoop() {
  if (!ota_verdict_done && ota_target.isUnconfirmed()) {
    if (!ota_probe_sent && millis() > OTA_PROBE_MILLIS && radio_driver.getPacketsSent() == 0) {
      mesh::Packet* pkt = createSelfAdvert();   // nothing went out yet: test the transmitter
      if (pkt) sendZeroHop(pkt);
      ota_probe_sent = true;
    }
    bool sent = radio_driver.getPacketsSent() > 0;
    int nf = _radio->getNoiseFloor();
    bool listens = nf < -60 && nf > -140;
    if (millis() > OTA_CONFIRM_MILLIS && sent && radio_driver.getPacketsRecv() > 0) {
      confirmOta();
      ota_verdict_done = true;
    } else if (millis() > OTA_GIVEUP_MILLIS) {
      ota_verdict_done = true;
      if (sent && listens) {
        confirmOta();
      } else {
        MESH_DEBUG_PRINTLN("LoRa OTA: the radio of the new firmware does not work, rolling back");
        dirty_contacts_expiry = 0;
        acl.save(_fs);
  #ifdef WITH_MAILBOX
        if (mailbox_save_at) { mailbox_save_at = 0; saveMailbox(); }
  #endif
        ota_target.rollback();   // does not return when there is a firmware to go back to
      }
    }
  }
  if (lora_ota.checkTimeout(millis())) {
    MESH_DEBUG_PRINTLN("LoRa OTA: session timed out");
    applyOtaAction();
  }
  if (ota_commit_at && millisHasNowPassed(ota_commit_at)) {
    ota_commit_at = 0;
    dirty_contacts_expiry = 0;
    acl.save(_fs);   // nothing is lost by the reboot, also the route back to the admin (not always marked dirty)
  #ifdef WITH_MAILBOX
    if (mailbox_save_at) { mailbox_save_at = 0; saveMailbox(); }
  #endif
    lora_ota.commit();   // does not return when it works (the rescue firmware: returns, in place now)
    if (lora_ota.getState() != OTA_STATE_IDLE) MESH_DEBUG_PRINTLN("LoRa OTA: could not boot the new image");
  #ifdef OTA_RESCUE
    rescue_checked = false;   // a rescue firmware may have been installed: checked again in the next pass
  #endif
    applyOtaAction();
  }
#ifdef OTA_RESCUE
  if (rescue_go_at && millisHasNowPassed(rescue_go_at)) {
    rescue_go_at = 0;
    dirty_contacts_expiry = 0;
    acl.save(_fs);
  #ifdef WITH_MAILBOX
    if (mailbox_save_at) { mailbox_save_at = 0; saveMailbox(); }
  #endif
    BootGuard::rescueNow();
    NVIC_SystemReset();
  }
#endif
}
#endif

#if SOLAR_BOARD_AUTO
/* ------------------------- Solar board (one firmware for the XIAO solar boards) ------------------------- */

// /board: one byte, SOLAR_BOARD_*. Written the first time a board is found; after that a different find does
// not take over by itself (`solar auto` does): on a BQ25798 board whose charger did not answer at a boot,
// two INA226 must not start PWM on D0 (its ~CE there).
void MyMesh::loadSolarBoard() {
  uint8_t stored = SOLAR_BOARD_NONE;
  if (!readSmallFile(_fs, SOLAR_BOARD_FILE, &stored, 1) || stored > SOLAR_BOARD_MSPM0) stored = SOLAR_BOARD_NONE;
  uint8_t found = sensors.solarBoardDetected();
  if (stored == SOLAR_BOARD_NONE && found != SOLAR_BOARD_NONE && writeSmallFile(_fs, SOLAR_BOARD_FILE, &found, 1)) stored = found;
  _solar_board_kept = stored;
  sensors.solarBoardLock(stored);
}

// solar        "solar cn3791 (mppt on)" / "solar bq25798" / "solar none" / with a mismatch:
//              "solar bq25798, kept cn3791: check, then `solar auto`"
// solar auto   keep what was found now (none: forget the kept board)
void MyMesh::handleSolarBoardCommand(char* args, char* reply) {
  while (*args == ' ') args++;
  uint8_t found = sensors.solarBoardDetected();
  const char* note = "";
  if (strcmp(args, "auto") == 0) {
    if (found == SOLAR_BOARD_NONE) _fs->remove(SOLAR_BOARD_FILE ".tmp");   // or recoverSmallFile() brings the old board back
    bool ok = found == SOLAR_BOARD_NONE ? (!_fs->exists(SOLAR_BOARD_FILE) || _fs->remove(SOLAR_BOARD_FILE))
                                        : writeSmallFile(_fs, SOLAR_BOARD_FILE, &found, 1);
    if (!ok) {
      note = " (not saved, unchanged)";   // the lock follows the file only: a reboot must not undo it
    } else {
      _solar_board_kept = found;
      sensors.solarBoardLock(found);
    #ifdef SOLAR_MPPT_PWM_PIN
      if (found == SOLAR_BOARD_CN3791) loadMppt();   // the tracker's saved mode
    #endif
    }
  } else if (*args) {
    strcpy(reply, "Err - solar [auto]");
    return;
  }
  int n = sprintf(reply, "solar %s", solarBoardName(found));
  if (_solar_board_kept != SOLAR_BOARD_NONE && _solar_board_kept != found) {
    n += sprintf(reply + n, ", kept %s: check, then `solar auto`", solarBoardName(_solar_board_kept));
  }
  if (found == SOLAR_BOARD_CN3791) {
  #ifdef SOLAR_MPPT_PWM_PIN
    SolarMppt* m = sensors.getSolarMppt();
    n += sprintf(reply + n, " (mppt %s)", m ? SolarMppt::stateName(m->state()) : "held: kept board differs");
  #endif
  }
  sprintf(reply + n, "%s", note);
}
#endif

#ifdef SOLAR_MPPT_PWM_PIN
/* ------------------------- Solar panel set-point (mppt) ------------------------- */

void MyMesh::loadMppt() {
  SolarMppt* m = sensors.getSolarMppt();
  uint8_t raw[SolarMppt::FILE_LEN] = {0};
  int len = m ? readSmallFileLen(_fs, MPPT_FILE, raw, sizeof(raw)) : 0;   // the old file: 3 bytes, no limit
  if (len > 0) m->fromFile(raw, len);   // else: auto, no limit
}

bool MyMesh::saveMppt(SolarMppt* m) {
  uint8_t raw[SolarMppt::FILE_LEN];
  m->toFile(raw);
  return writeSmallFile(_fs, MPPT_FILE, raw, sizeof(raw));
}
#endif

#if defined(SOLAR_MPPT_PWM_PIN) || ENV_INCLUDE_BQ25798 || ENV_INCLUDE_INA260
// mppt                  CN3791: mode, duty, set-point, panel, limit; BQ25798 / MSPM0 boards: the charger's state
// mppt <x>              the same as `charger vin <x>`: auto|mppt, off (CN3791), <mV> or <volts> ("5.5")
void MyMesh::handleMpptCommand(char* args, char* reply) {
  while (*args == ' ') args++;
#ifdef SOLAR_MPPT_PWM_PIN
  SolarMppt* m = sensors.getSolarMppt();
  if (*args == 0 && m != NULL) {
    // integers only: no float printf on the small libc
    #define MPPT_X100(v) ((int)lroundf((v) * 100.0f) / 100), ((int)lroundf((v) * 100.0f) % 100)
    SolarMppt::State st = m->state();
    int n = sprintf(reply, "%s", SolarMppt::stateName(st));
    if (st == SolarMppt::ST_RELEASED && m->releaseReason()[0]) n += sprintf(reply + n, " (%s)", m->releaseReason());
    if (st == SolarMppt::ST_FIXED) n += sprintf(reply + n, " %d.%02dV", MPPT_X100(m->fixedVolts()));
    if (m->scanning()) n += sprintf(reply + n, " (scan)");
    if (m->driven()) n += sprintf(reply + n, ", duty %d%%", (int)lroundf(m->duty() * 100.0f));
    else n += sprintf(reply + n, ", pin low");
    n += sprintf(reply + n, ", set %d.%02dV", MPPT_X100(m->setpoint()));
    if (m->hasPanel()) n += sprintf(reply + n, ", panel %d.%02dV %dmA %d.%02dW", MPPT_X100(m->panelV()), (int)lroundf(m->panelA() * 1000.0f), MPPT_X100(m->panelW()));
    else n += sprintf(reply + n, ", panel n/a");
    if (m->limitSet()) sprintf(reply + n, ", ichg %u%s", m->ichg(), m->limitStuck() ? " (stuck)" : m->limiting() ? " (limiting)" : "");
    #undef MPPT_X100
    return;
  }
#endif
#if ENV_INCLUDE_BQ25798 || ENV_INCLUDE_INA260
  char cmd[32];
  if (*args == 0) {
    cmd[0] = 0;   // the charger's state
  } else if (strcmp(args, "auto") == 0 || strcmp(args, "mppt") == 0) {
    strcpy(cmd, "vin mppt");
  } else if (strchr(args, '.') != NULL || (args[0] >= '0' && args[0] <= '9' && atol(args) < 100)) {
    char* end = NULL;   // volts, as the old `mppt 5.5`
    float v = strtof(args, &end);
    if (end == args || *end != 0 || !(v > 0 && v < 100)) { strcpy(reply, "Err - mppt [auto|off|<mV>|<volts>]"); return; }
    sprintf(cmd, "vin %ld", lroundf(v * 1000.0f));
  } else if (strlen(args) < sizeof(cmd) - 5) {
    sprintf(cmd, "vin %s", args);
  } else {
    strcpy(reply, "Err - mppt [auto|off|<mV>|<volts>]");
    return;
  }
  handleChargerCommand(cmd, reply);
#else
  strcpy(reply, "Err - no mppt");
#endif
}
#endif

/* ------------------------- Power steps (battery) ------------------------- */

void MyMesh::loadPowerSave() {
  PowerSaverConfig c;
  memset(&c, 0, sizeof(c));
  // a file from before the 'norelay' step is shorter: that step then stays unused
  int n = readSmallFileLen(_fs, PSAVE_FILE, &c, sizeof(c));
  if (n == (int)sizeof(c) || n == (int)PSAVE_CONFIG_V1_SIZE) {
    if (n == (int)PSAVE_CONFIG_V1_SIZE) c.norelay_mv = 0;
    PowerSaverConfig saved = psave.config();
    psave.config() = c;
    if (!psave.valid()) psave.config() = saved;   // a damaged file: the defaults
  }
}

bool MyMesh::savePowerSave() {
  bool ok = writeSmallFile(_fs, PSAVE_FILE, &psave.config(), sizeof(PowerSaverConfig));
#ifdef OTA_RESCUE
  if (ok) syncRescueConfig();   // the rescue firmware's battery limit follows
#endif
  return ok;
}

void MyMesh::powerSaveLoop() {
  if (psave_next_check && !millisHasNowPassed(psave_next_check)) return;
  psave_next_check = futureMillis(PSAVE_CHECK_EVERY);
  uint8_t old_stage = psave.stage();
  psave.update(battMilliVolts(), extPowered());
  if (psave.stage() != old_stage) applyPowerStage(old_stage);
}

void MyMesh::applyPowerStage(uint8_t old_stage) {
  uint8_t st = psave.stage();
  MESH_DEBUG_PRINTLN("Power step: %s -> %s", PowerSaver::name(old_stage), PowerSaver::name(st));
  updateAdvertTimer();        // half as often from 'low' on
  updateFloodAdvertTimer();
#ifdef WITH_LORA_OTA
  if (st >= PSAVE_CRITICAL && old_stage < PSAVE_CRITICAL) {
    lora_ota.setEnabled(false);   // stops an update under way too; the file (`set ota on`) stays
    applyOtaAction();
  } else if (st < PSAVE_CRITICAL && old_stage >= PSAVE_CRITICAL) {
    lora_ota.setEnabled(_fs->exists(OTA_ON_FILE));
  }
#endif
#ifdef WITH_MAILBOX
  if (st >= PSAVE_CRITICAL) {
    mailbox_deliver_owner = -1;
    mailbox_wait_until = 0;
  }
  if (st == PSAVE_NORMAL && mailbox_save_at) mailbox_save_at = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
#endif
  if (st == PSAVE_OFF) {
#ifndef NO_DIAGNOSE
    diag.stop();   // the radio goes off: no test value may stay in the settings
#endif
    // nothing must be lost while the radio is off
    acl.save(_fs);
#ifdef WITH_MAILBOX
    if (mailbox_save_at) { mailbox_save_at = 0; saveMailbox(); }
#endif
#ifdef WITH_TELEMETRY_HISTORY
    if (history.takeDirty() && !saveHistory()) history.markDirty();
#endif
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
    qspi.off();
#endif
#ifdef WITH_REPEATER_BLE
    repeater_ble.close();   // its loop stops running in this step: no Bluetooth left on
#endif
    radio_driver.powerOff();
    psave_radio_off = true;
    psave_next_wake_check = futureMillis(PSAVE_OFF_CHECK_EVERY);
  }
}

#if defined(ESP32)
RTC_DATA_ATTR static uint16_t psave_sleep_off_mv = 0;   // kept over the deep sleep of the 'off' step: its limit
RTC_DATA_ATTR static uint8_t psave_sleep_sensor = 0;    // ... and whether a sensor (INA219) gave the battery
RTC_DATA_ATTR static float psave_sleep_adc_mult = 0;    // ... and the calibrated ADC multiplier (prefs load later)

// A wake from the 'off' step's sleep with the battery still under off + 150 mV (and no external power)
// goes back to sleep at once, so an empty cell is not pulled down every 30 min by a full boot, 3 battery
// checks and an advert. Called twice: right after board.begin() (the board's own reading, before the
// radio starts) and right after sensors.begin() (an INA219's reading; the radio is put back to sleep).
// Any other boot (power on, reset, a reading that cannot be made) goes on as usual.
void MyMesh::powerOffAtBoot(bool sensors_ready) {
  uint16_t off = psave_sleep_off_mv;
  if (off == 0 || (psave_sleep_sensor != 0) != sensors_ready) return;
  psave_sleep_off_mv = 0;
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER) return;
  if (!sensors_ready) board.setAdcMultiplier(psave_sleep_adc_mult);   // 0 = board default, as in begin()
  uint16_t mv = sensors_ready ? sensors.getBatteryMilliVolts() : board.getBattMilliVolts();
  bool ext = (sensors_ready && sensors.externalPower() >= 0) ? sensors.externalPower() > 0 : board.isExternalPowered();
  if (ext || mv < 2500 || mv > 4600 || mv >= off + PSAVE_OFF_WAKE_MV) return;
  if (sensors_ready) radio_driver.powerOff();
  psave_sleep_off_mv = off;
  esp_sleep_enable_timer_wakeup((uint64_t)PSAVE_OFF_CHECK_EVERY * 3 * 1000ULL);
  esp_deep_sleep_start();
}
#else
void MyMesh::powerOffAtBoot(bool) { }   // nRF52 stays in powerOffLoop() and never restarts while low
#endif

// The 'off' step: the radio sleeps and so does the MCU, between battery checks. A battery that came
// back (sun, a charger) restarts the node. On ESP32 a deep sleep with a timer does the same.
void MyMesh::powerOffLoop() {
#if defined(ESP32)
  // the boot after the timer looks at the battery first and sleeps again when it is still low (see
  // powerOffAtBoot): with the board's reading before the radio starts, with an INA219's after the sensors
  psave_sleep_sensor = sensors.getBatteryMilliVolts() != 0;
  psave_sleep_off_mv = psave.config().enabled ? psave.config().off_mv : 0;
  psave_sleep_adc_mult = _prefs.adc_multiplier;
  esp_sleep_enable_timer_wakeup((uint64_t)PSAVE_OFF_CHECK_EVERY * 3 * 1000ULL);   // 30 min, then a boot
  esp_deep_sleep_start();
#else
  sensors.loop();   // a charger chip (BQ25798) keeps measuring and sees the sun come back
  if (millisHasNowPassed(psave_next_wake_check)) {
    psave_next_wake_check = futureMillis(PSAVE_OFF_CHECK_EVERY);
    uint16_t mv = battMilliVolts();
    if (extPowered() || !psave.config().enabled
        || (mv > 2500 && mv >= psave.config().off_mv + PSAVE_OFF_WAKE_MV)) {
      MESH_DEBUG_PRINTLN("Power step: battery back (%u mV), restarting", mv);
      board.reboot();
    }
  }
  delay(5000);   // FreeRTOS idles the MCU in a delay; the watchdog (60 s) is fed between
#endif
}

// battsave                        state and limits
// battsave on|off
// battsave <low> <crit> <off>     mV, 0 = that step is not used
// battsave norelay <mV>|0         the step that stops relaying other nodes' traffic (0 = not used)
void MyMesh::handlePowerSaveCommand(char* args, char* reply) {
  while (*args == ' ') args++;
  PowerSaverConfig& c = psave.config();
  if (*args == 0) {
    uint16_t mv = battMilliVolts();
    // the app (Health.kt) reads the start of this up to 'off N'; later fields only go after it
#ifndef NO_PSAVE_NORELAY
    sprintf(reply, "%s, step %s, %u mV%s; low %u crit %u off %u norelay %u held %lu", c.enabled ? "on" : "off",
            PowerSaver::name(psave.stage()), mv, extPowered() ? " ext" : "",
            c.low_mv, c.crit_mv, c.off_mv, c.norelay_mv, (unsigned long)psave_held);
#else
    sprintf(reply, "%s, step %s, %u mV%s; low %u crit %u off %u", c.enabled ? "on" : "off",
            PowerSaver::name(psave.stage()), mv, extPowered() ? " ext" : "", c.low_mv, c.crit_mv, c.off_mv);
#endif
    return;
  }
#ifndef NO_PSAVE_NORELAY   // 256 KB STM32: no room; the step stays unused (0)
  if (memcmp(args, "norelay", 7) == 0 && (args[7] == 0 || args[7] == ' ')) {
    const char* v = &args[7];
    while (*v == ' ') v++;
    if (*v == 0) {
      sprintf(reply, "> norelay %u mV (0 = not used), held %lu", c.norelay_mv, (unsigned long)psave_held);
      return;
    }
    char* end;
    unsigned long mv = strtoul(v, &end, 10);
    if (*end != 0 || (mv != 0 && (mv < 3000 || mv > 4500))) {
      strcpy(reply, "Err - battsave norelay 0|3000..4500 (mV)");
      return;
    }
    uint16_t old = c.norelay_mv;
    c.norelay_mv = (uint16_t)mv;
    if (!psave.valid()) {
      c.norelay_mv = old;
      strcpy(reply, "Err - need low > crit > norelay > off");
      return;
    }
    strcpy(reply, savePowerSave() ? "OK" : "Err - could not save");
    psave_next_check = 0;   // apply at once
    return;
  }
#endif
  if (strcmp(args, "on") == 0 || strcmp(args, "off") == 0) {
    uint8_t old_stage = psave.stage();
    c.enabled = args[1] == 'n';
    if (!c.enabled) psave.setStage(PSAVE_NORMAL);
    if (psave.stage() != old_stage) applyPowerStage(old_stage);
    strcpy(reply, savePowerSave() ? "OK" : "Err - could not save");
    return;
  }
  unsigned int lo, cr, of;
  if (sscanf(args, "%u %u %u", &lo, &cr, &of) == 3 && lo <= 4500 && cr <= 4500 && of <= 4500) {
    PowerSaverConfig old = c;
    c.low_mv = lo; c.crit_mv = cr; c.off_mv = of;
    if (!psave.valid() || (of && of < 3000)) {
      c = old;
#ifndef NO_PSAVE_NORELAY
      strcpy(reply, "Err - need low > crit > norelay > off, off 0 or >= 3000");
#else
      strcpy(reply, "Err - need low > crit > off, off 0 or >= 3000");
#endif
      return;
    }
    strcpy(reply, savePowerSave() ? "OK" : "Err - could not save");
    psave_next_check = 0;   // apply at once
    return;
  }
#ifndef NO_PSAVE_NORELAY
  strcpy(reply, "Err - battsave [on|off|<low> <crit> <off>|norelay <mV>]");
#else
  strcpy(reply, "Err - battsave [on|off|<low> <crit> <off>]");
#endif
}

void MyMesh::loadBatteryCapacity() {
  uint16_t cap[2];   // mAh, learnt
  BatteryGauge* g = sensors.getBatteryGauge();
  if (g && readSmallFile(_fs, BATT_CAP_FILE, cap, sizeof(cap))) g->setCapacity(cap[0], cap[1] != 0);
#if GAUGE_ESTIMATE
  uint16_t est[3];   // mAh, weight, samples
  if (g && readSmallFile(_fs, BATT_EST_FILE, est, sizeof(est))) g->setEstimate(est[0], est[1], (uint8_t)(est[2] > 255 ? 255 : est[2]));
  if (g) g->takeEstimateChanged();   // just loaded: nothing to save
#endif
}

// battery                     voltage, %, hours left, today's and yesterday's mAh in/out (INA219)
// battery capacity <mAh>      the cell's capacity (0 = learn it from a full charge down to empty, estimate meanwhile)
// the reply goes out with a 3-byte tag in front over BLE: keep it to 155 like the self test
#define BATT_REPLY_MAX 155
#define BATT_ADD(...) do { if (n < BATT_REPLY_MAX) { int k = snprintf(reply + n, BATT_REPLY_MAX - n, __VA_ARGS__); if (k > 0) n += k; } } while (0)
// battery estimate            the capacity estimate from rest points at night, its first point, night current
// battery estimate reset      forget the estimate (other cells)
// battery test start|stop      measure the capacity: charging held off until a 20 % drop, then full again (BatteryTest.h)
// battery test                 how far it is / the last result
void MyMesh::handleBatteryCommand(char* args, char* reply) {
  while (*args == ' ') args++;
  BatteryGauge* g = sensors.getBatteryGauge();
#if GAUGE_ESTIMATE
  if (memcmp(args, "estimate", 8) == 0 && (args[8] == 0 || args[8] == ' ')) {
    const char* a = &args[8];
    while (*a == ' ') a++;
    if (g == NULL) {
      strcpy(reply, "Err - no current sensor on the battery");
    } else if (strcmp(a, "reset") == 0) {
      g->clearEstimate();
      g->takeEstimateChanged();   // the file goes now, not in loop()
      bool gone = !fsMounted(_fs) || !_fs->exists(BATT_EST_FILE) || (_fs->remove(BATT_EST_FILE) && fsFlushed());
      if (gone) safeCopySoon();   // the old one must not come back from the safe copy
      strcpy(reply, gone ? "OK - estimate cleared" : "Err - could not remove /batt_est");
    } else if (*a) {
      strcpy(reply, "Err - battery estimate [reset]");
    } else {
      int n;
      if (g->estimateSamples() > 0) {
        n = snprintf(reply, BATT_REPLY_MAX, "est %u mAh from %u (w %u%%)", g->estimate(), g->estimateSamples(), g->estimateWeight());
      } else {
        n = snprintf(reply, BATT_REPLY_MAX, "est none yet");
      }
      int last = g->lastEstimateSample();
      if (last > 0) BATT_ADD(", last %d", last);
      else if (last < 0) BATT_ADD(last == -2 ? ", last left out (temperature)" : ", last left out");
      uint16_t amv; uint32_t age;
      if (g->anchor(&amv, &age)) BATT_ADD(", from %umV/%d%% %luh ago", amv, gaugeVoltagePercent(amv), (unsigned long)(age / 3600000UL));
      BATT_ADD(g->resting() ? ", rest" : ", not at rest");
      int nm10 = (int)(g->nightMilliAmps() * 10.0f + 0.5f);
      if (g->nightMilliAmps() >= 0) BATT_ADD(", night %d.%d mA", nm10 / 10, nm10 % 10);
      float d = g->daysWithoutSun();
      int d10 = (int)(d * 10.0f + 0.5f);
      if (d >= 0) BATT_ADD(", no sun %d.%dd", d10 / 10, d10 % 10);
    }
    return;
  }
#endif
#if GAUGE_ESTIMATE
  if (memcmp(args, "test", 4) == 0 && (args[4] == 0 || args[4] == ' ')) {
    const char* a = &args[4];
    while (*a == ' ') a++;
    BatteryTest* t = sensors.getBatteryTest();
    if (t == NULL) {
      strcpy(reply, "Err - needs a BQ25798 charger");
    } else if (strcmp(a, "start") == 0) {
      if (t->running()) strcpy(reply, "Err - already running");
      else if (t->start()) strcpy(reply, "OK - waits for full, then charging is off until -20% (max 7 days) and comes back by itself");
      else strcpy(reply, "Err - not with LiFePO4");
    } else if (strcmp(a, "stop") == 0) {
      bool was = t->running();
      t->stop();   // charging is on again within 20 s
      strcpy(reply, was ? "OK - stopped, charging as usual" : "OK - was not running");
    } else if (*a) {
      strcpy(reply, "Err - battery test [start|stop]");
    } else {
      t->format(reply, BATT_REPLY_MAX, millis());
    }
    return;
  }
#endif
  if (memcmp(args, "capacity", 8) == 0 && (args[8] == 0 || args[8] == ' ')) {
    unsigned int mah;
    if (g == NULL) {
      strcpy(reply, "Err - no current sensor (INA219) on the battery");
    } else if (sscanf(&args[8], "%u", &mah) == 1 && mah <= 60000) {
      g->setCapacity(mah, false);   // the estimate stays (shown next to it; `battery estimate reset` for other cells)
      uint16_t cap[2] = { (uint16_t)mah, 0 };
      strcpy(reply, writeSmallFile(_fs, BATT_CAP_FILE, cap, sizeof(cap)) ? "OK" : "Err - could not save");
    } else {
#if GAUGE_ESTIMATE
      if (g->capacity() == 0 && g->estimate() > 0) sprintf(reply, "> 0 mAh (estimate %u from %u)", g->estimate(), g->estimateSamples());
      else
#endif
      sprintf(reply, "> %u mAh%s", g->capacity(), g->capacity() == 0 ? " (not known yet)" : g->capacityLearnt() ? " (learnt)" : "");
    }
    return;
  }
  uint16_t mv = battMilliVolts();
  int n = sprintf(reply, "%u mV%s", mv, extPowered() ? " ext" : "");
  if (g && g->hasReading()) {
    int h = g->hoursLeft();
    n += sprintf(reply + n, ", %d%%%s", g->percent(), g->fromCount() ? "" : " (by voltage)");
    if (h == -2) n += sprintf(reply + n, ", charging");
    else if (h >= 0) n += sprintf(reply + n, ", left %dh", h);
    n += sprintf(reply + n, ", now %d mA, today +%d/-%d mAh, yesterday +%d/-%d",
                 (int)g->lastMilliAmps(), g->inToday(), g->outToday(), g->inYesterday(), g->outYesterday());
    if (g->capacity() > 0) {
      n += sprintf(reply + n, ", cap %u%s", g->capacity(), g->capacityLearnt() ? " learnt" : "");
#if GAUGE_ESTIMATE
      if (g->estimateSamples() > 0) {
        bool low = (g->estimateSamples() >= 2 || g->estimateWeight() >= GAUGE_EST_W_MAX / 2) && g->estimate() * 10UL < g->capacity() * 7UL;   // under 70 %
        BATT_ADD(", est %u%s", g->estimate(), low ? " CHECK CELLS" : "");
      }
    } else if (g->estimateSamples() > 0) {
      n += sprintf(reply + n, ", cap ~%u est", g->estimate());
#endif
    } else {
      n += sprintf(reply + n, ", cap 0");
    }
#if GAUGE_ESTIMATE
    float d = g->daysWithoutSun();
    int d10 = (int)(d * 10.0f + 0.5f);
    if (d >= 0) BATT_ADD(", no sun %d.%dd", d10 / 10, d10 % 10);
#endif
  } else if (mv >= 2000) {
    sprintf(reply + n, ", ~%d%% (by voltage)", gaugeVoltagePercent(mv));
  }
}

/* ------------------------- Charger (BQ25798, xiao-solar-lite) ------------------------- */

#if ENV_INCLUDE_BQ25798
#include <helpers/sensors/BQ25798.h>

// the steps of `battsave` for each chemistry (a LiFePO4 cell sits at 3.2-3.3 V for most of its charge)
static const PowerSaverConfig PSAVE_LFP = { 1, 3200, 3100, 0 };   // Li-ion: PowerSaver's defaults

// a whole number of mV / mA, nothing else ("3.1V", "", "x" -> -1: not 0, which means 'off' / 'mppt')
static int parseMilli(const char* s) {
  if (*s < '0' || *s > '9') return -1;
  long v = 0;
  for (; *s >= '0' && *s <= '9'; s++) if ((v = v * 10 + (*s - '0')) > 100000) return -1;
  return *s == 0 ? (int)v : -1;
}

static bool samePsave(const PowerSaverConfig& a, const PowerSaverConfig& b) {
  return a.enabled == b.enabled && a.low_mv == b.low_mv && a.crit_mv == b.crit_mv && a.off_mv == b.off_mv;
}

// the IBAT calibration curve to /ibatcal: a temp file renamed over the old one, a reset mid-write keeps the old curve
static bool writeIbatCal(FILESYSTEM* fs, BQ25798* c) {
  uint8_t buf[IBAT_FILE_LEN];
  int n = c->ibatCurveToFile(buf);
  if (!writeSmallFile(fs, IBATCAL_TMP, buf, n)) { fs->remove(IBATCAL_TMP); return false; }
  fs->remove(IBATCAL_FILE);
  if (!fs->rename(IBATCAL_TMP, IBATCAL_FILE)) return false;
  c->ibatCalSaved(millis());
  return true;
}

// the same for the IBUS curve: /ibuscal
static bool writeIbusCal(FILESYSTEM* fs, BQ25798* c) {
  uint8_t buf[IBAT_FILE_LEN];
  int n = c->ibusCurveToFile(buf);
  if (!writeSmallFile(fs, IBUSCAL_TMP, buf, n)) { fs->remove(IBUSCAL_TMP); return false; }
  fs->remove(IBUSCAL_FILE);
  if (!fs->rename(IBUSCAL_TMP, IBUSCAL_FILE)) return false;
  c->ibusCalSaved(millis());
  return true;
}

// A cal file for loading: the main file, or - when it is missing / damaged and the temp file of an interrupted
// write (power cut between remove and rename) is complete (CRC ok) - the temp file, renamed into place. Returns the length read (0 when neither is valid).
static int readCalFile(FILESYSTEM* fs, const char* file, const char* tmp, uint8_t* buf, size_t sz, const char* magic) {
  IbatCurve probe;
  int len = readSmallFileLen(fs, file, buf, sz);
  if (IbatCal::fromFile(buf, len, probe, magic)) return len;
  int tl = readSmallFileLen(fs, tmp, buf, sz);
  if (IbatCal::fromFile(buf, tl, probe, magic)) {
    fs->remove(file);
    fs->rename(tmp, file);   // if rename fails, keep the valid backup in tmp for next boot
    return tl;
  }
  return 0;   // neither is valid: the loader sees no file (= no curve)
}

// a calibration point of the IBAT / IBUS ADC learnt from the INA219 (a new one, or one that moved a lot): at most hourly
void MyMesh::saveChargerCalIfDue() {
  BQ25798* c = sensors.getCharger();
  if (c == NULL) return;
  if (c->ibatCalSaveDue(millis()) && !writeIbatCal(_fs, c)) c->ibatCalSaveFailed(millis());   // stays unsaved; the next try is an hour away (flash wear)
  if (c->ibusCalSaveDue(millis()) && !writeIbusCal(_fs, c)) c->ibusCalSaveFailed(millis());
}

// Boot, before the sensors and the battery check (powerOffAtBoot): only where the INA219 is, from /charger, so
// an INA219 on the solar input is not read as the battery. loadCharger() applies the whole file later.
void MyMesh::loadChargerEarly(FILESYSTEM* fs) {
  BQ25798Settings s{};
  uint8_t raw[sizeof(s)] = {0};
  int len = readSmallFileLen(fs, CHARGER_FILE, raw, sizeof(raw));
  if (BQ25798::fromFile(raw, len, s)) {
    if (BQ25798* c = sensors.getCharger()) c->setInaPos(s.ina_pos);
  }
}

// The settings from flash (or the defaults: Li-ion 4.2 V, 1 A, MPPT, no NTC, ship FET fitted).
// Charging stays as the CE jumper has it until they are written (a LiFePO4 board holds CE high).
void MyMesh::loadCharger() {
  BQ25798* c = sensors.getCharger();
  if (c == NULL) return;
  BQ25798Settings s{};
  uint8_t raw[sizeof(s)] = {0};
  int len = readSmallFileLen(_fs, CHARGER_FILE, raw, sizeof(raw));
  if (!BQ25798::fromFile(raw, len, s)) BQ25798::defaults(s);   // an old 10-byte file: voc_pct 81
  gaugeChemistry() = s.chem;
  c->apply(s);
  // the curve: /ibatcal; without a valid one the calibration of build 934d2da from /charger (saved at the next write)
  uint8_t cb[IBAT_FILE_LEN + 1] = {0};
  int cl = readCalFile(_fs, IBATCAL_FILE, IBATCAL_TMP, cb, sizeof(cb), "IBC");
  if (!c->ibatCurveLoad(cb, cl)) {
    c->ibatCurveImportLegacy(s.cal);
    // into /ibatcal at once: the next write of /charger drops the old calibration from that file
    if (c->ibatCalDirty() && !writeIbatCal(_fs, c)) c->ibatCalSaveFailed(millis());
  }
  int bl = readCalFile(_fs, IBUSCAL_FILE, IBUSCAL_TMP, cb, sizeof(cb), IBUS_FILE_MAGIC);
  c->ibusCurveLoad(cb, bl);   // no / a damaged file: no IBUS calibration (the build default curve counts)
}

#endif   // ENV_INCLUDE_BQ25798

#if ENV_INCLUDE_BQ25798 || ENV_INCLUDE_INA260
#if ENV_PIN_SDA && ENV_PIN_SCL
#define CHARGER_WIRE Wire1
#else
#define CHARGER_WIRE Wire
#endif

// One command for every board with a BQ25798: on the node's own bus (xiao-solar-lite, xiao-solar v0.4)
// it talks to the chip, behind an MSPM0 (solar-smart-mppt, xiao-solar v0.5) to the MSPM0 on 0x42.
// charger                       the charger's state and settings
// charger chem liion|lifepo4    the cell (VREG 4.20 V / 3.60 V; the cut-off and battsave follow)
//                               (MSPM0 boards also: lto, auto = by the jumper)
// charger ichg <mA>             charge current, 100..2000
// charger vin mppt|<mV>         MPPT (default) or a fixed input voltage limit for the panel
// charger vin mppt auto|<pct>   MPPT share: auto = a scan (hourly, in fast charge) picks 63|69|75|81|88
// charger scan [last]           MPPT scan now (~30 s) / its last result
// charger ntc on|off            an NTC on J3 (TS used) or not (TS_IGNORE)
// charger cold <mA>|off         with ntc on: a cold cell (under +5 C, 0..-10 C for the chip) charges at this
//                               current (50..250, default 100) instead of not at all; under -10 C none
// charger shipfet on|off        Q2 fitted, or JP3 closed (no ship / shutdown mode then)
// charger cutoff <mV>|off       no sun and the battery under this for 5 min: shutdown until the sun is back
// charger ship                  disconnect the battery for transport/storage (sun or TP2 to GND wakes it)
// charger ibat                  battery current: raw BQ25798 IBAT, corrected, the INA219's; the calibration
// charger ibat cal <mA>         this raw reading is really <mA> (+ charge, - discharge): a curve point, kept in /ibatcal
// charger ibat curve [chg|dis] [2]  the points of a direction (default dis; 2 = the second half)
// charger ibat export chg|dis [2]  the curve as a line for platformio.ini (2 = the second part, _CURVE2)
// charger ibat clear [auto]     no calibration (auto: only the learnt points; learning starts again with an INA219)
// charger ina [bat|sun]         where the INA219 is: in the battery line (default; IBAT learns from it) or on the solar
//                               input (IBUS learns from it; IBAT paused, the battery is the BQ's own reading)
// charger ibus                  panel current: raw BQ25798 IBUS, corrected, the INA219's (sun); the calibration
// charger ibus cal <mA>         this raw reading is really <mA>: a curve point, kept in /ibuscal
// charger ibus curve [2]        the points (5..2000 mA; 2 = the second half)
// charger ibus export [2]       the curve as a line for platformio.ini (BQ25798_IBUS_CURVE, 2 = _CURVE2)
// charger ibus clear [auto]     no calibration (auto: only the learnt points)
// charger reg 0xNN [value]      read / write one BQ25798 register (direct: the managed bits come back
//                               within 10 s; MSPM0 boards: kept as an expert setting, `auto` drops it)
void MyMesh::handleChargerCommand(char* args, char* reply) {
  while (*args == ' ') args++;
  char* val = strchr(args, ' ');
  if (val) { *val++ = 0; while (*val == ' ') val++; } else val = (char*)"";
#if ENV_INCLUDE_BQ25798
  BQ25798* c = sensors.getCharger();
  bool direct = c != NULL && c->found();
#else
  bool direct = false;
#endif
#if ENV_INCLUDE_INA260
  if (!direct && smpptPresent(CHARGER_WIRE)) {
    smpptCharger(CHARGER_WIRE, args, val, reply, 155);   // 155: room for a 3-byte "xx|" tag
    return;
  }
#endif
#if !ENV_INCLUDE_BQ25798
  (void)direct;
  strcpy(reply, "Err - no charger found (BQ25798 or solar-smart-mppt)");
}
#else
#if SOLAR_BOARD_AUTO && defined(SOLAR_MPPT_PWM_PIN)
  if (!direct && sensors.solarBoardDetected() == SOLAR_BOARD_CN3791) {
    handleCn3791Charger(args, val, reply);
    return;
  }
#endif
  if (c == NULL) {
    strcpy(reply, "Err - no BQ25798 charger found");
    return;
  }
  // without the chip only the status and the INA219's position: a setting would go to /charger and move the
  // battery chemistry (battsave thresholds) of a board that has no BQ25798
  if (!direct && *args != 0 && strcmp(args, "ina") != 0) {
    strcpy(reply, "Err - no BQ25798 charger found");
    return;
  }
  if (*args == 0) {
    c->formatStatus(reply, 155);   // the reply may already hold a 3-byte "xx|" tag (see SELFTEST_MAX)
    return;
  }
  if (strcmp(args, "scan") == 0) {   // MPPT scan: start one (any MPPT mode), or `scan last`: the result
    if (strcmp(val, "last") == 0 || c->scanning()) { c->formatScan(reply, 155); return; }
    if (*val) { strcpy(reply, "Err - charger scan [last]"); return; }
    int r = c->scanStart();
    strcpy(reply, r == 0 ? "OK - scan started, ~30 s; `charger scan last` for the result"
                : r == -1 ? "Err - scan needs MPPT mode (charger vin mppt)"
                : "Err - scan needs the panel on: sun, PG, no HIZ, not weak (charger hybrid)");
    return;
  }
  if (strcmp(args, "hybrid") == 0) {   // test: weak sun = fixed 4.4 V without MPPT (as a BQ25606), MPPT in strong sun; RAM only
    if (strcmp(val, "on") == 0) c->setHybrid(true);
    else if (strcmp(val, "off") == 0) c->setHybrid(false);
    else if (*val) { strcpy(reply, "Err - charger hybrid [on|off]"); return; }
    sprintf(reply, "hybrid %s%s, falls %u", c->hybrid() ? "on" : "off", c->weak() ? " (weak 4.4V)" : "", (unsigned)c->weakFalls());
    return;
  }
  if (strcmp(args, "reg") == 0) {
    char* v2 = strchr(val, ' ');
    if (v2) { *v2++ = 0; while (*v2 == ' ') v2++; }
    char* end;
    long reg = strtol(val, &end, 0);
    if (*val == 0 || *end || reg < 0 || reg > 0x48) { strcpy(reply, "Err - charger reg 0x00..0x48 [value]"); return; }
    uint8_t b;
    if (v2 && *v2) {
      long v = strtol(v2, &end, 0);
      if (*end || v < 0 || v > 0xFF) { strcpy(reply, "Err - charger reg 0xNN 0..255"); return; }
      if (!c->regWrite((uint8_t)reg, (uint8_t)v)) { strcpy(reply, "Err - I2C (or no BQ25798)"); return; }
    }
    if (!c->regRead((uint8_t)reg, &b)) { strcpy(reply, "Err - I2C (or no BQ25798)"); return; }
    sprintf(reply, "> REG%02lX = 0x%02X%s", reg, b, v2 && *v2 ? " (managed bits come back within 10 s)" : "");
    return;
  }
  if (strcmp(args, "ibat") == 0) {   // IBAT ADC calibration (the curve is in /ibatcal)
    if (*val == 0) { c->formatIbat(reply, 155); return; }
    if (strncmp(val, "curve", 5) == 0 || strncmp(val, "export", 6) == 0) {
      bool ex = val[0] == 'e';
      const char* p = val + (ex ? 6 : 5);
      int dir = IBAT_DIS, page = 1;
      bool got_dir = false;
      while (*p) {
        while (*p == ' ') p++;
        if (strncmp(p, "chg", 3) == 0) { dir = IBAT_CHG; got_dir = true; p += 3; }
        else if (strncmp(p, "dis", 3) == 0) { dir = IBAT_DIS; got_dir = true; p += 3; }
        else if (*p == '2') { page = 2; p++; }
        else if (*p) { strcpy(reply, ex ? "Err - charger ibat export chg|dis [2]" : "Err - charger ibat curve [chg|dis] [2]"); return; }
      }
      if (ex && !got_dir) { strcpy(reply, "Err - charger ibat export chg|dis [2]"); return; }
      if (ex) { if (c->formatIbatExport(reply, 155, dir, page) < 0) strcpy(reply, "Err - too long for one reply: see charger ibat curve"); }
      else c->formatIbatCurve(reply, 155, dir, page);
      return;
    }
    if (strncmp(val, "clear", 5) == 0 && (val[5] == 0 || strcmp(val + 5, " auto") == 0)) {
      c->ibatCalClear(val[5] != 0);
    } else if (strncmp(val, "cal", 3) == 0 && (val[3] == ' ' || val[3] == 0)) {
      const char* p = val + 3;
      while (*p == ' ') p++;
      char* end;
      long ma = strtol(p, &end, 10);
      if (*p == 0 || *end || ma < -IBAT_CAL_MAX_MA || ma > IBAT_CAL_MAX_MA) {
        sprintf(reply, "Err - charger ibat cal <mA> (+charge, -discharge, +-%d)", IBAT_CAL_MAX_MA);
        return;
      }
      int r = c->ibatCalManual((int)ma);
      if (r != IBAT_SET_OK) {
        strcpy(reply, r == -1 ? "Err - no IBAT reading yet, try in 10 s"
                    : r == IBAT_SET_ZERO ? "Err - raw IBAT or the value is 0 (no direction), or over 3000 mA"
                    : r == IBAT_SET_DIRECTION ? "Err - raw IBAT has the other sign: check the direction"
                    : "Err - not taken: offset over max(50 mA, 15%), ratio outside 0.5..1.5, or out of order with another manual point");
        return;
      }
    } else {
      strcpy(reply, "Err - charger ibat [cal <mA>|clear [auto]|curve|export]");
      return;
    }
    if (!writeIbatCal(_fs, c)) {
      strcpy(reply, "Err - could not save");
      return;
    }
    strcpy(reply, "OK - ");
    c->formatIbat(reply + 5, 150);
    return;
  }
  if (strcmp(args, "ibus") == 0) {   // IBUS ADC calibration: /ibuscal
    if (*val == 0) { c->formatIbus(reply, 155); return; }
    if (strncmp(val, "curve", 5) == 0 || strncmp(val, "export", 6) == 0) {
      bool ex = val[0] == 'e';
      const char* p = val + (ex ? 6 : 5);
      while (*p == ' ') p++;
      if (*p && !(p[0] == '2' && p[1] == 0)) { strcpy(reply, ex ? "Err - charger ibus export [2]" : "Err - charger ibus curve [2]"); return; }
      int page = *p == '2' ? 2 : 1;
      if (ex) { if (c->formatIbusExport(reply, 155, page) < 0) strcpy(reply, "Err - too long for one reply: see charger ibus curve"); }
      else c->formatIbusCurve(reply, 155, page);
      return;
    }
    if (strncmp(val, "clear", 5) == 0 && (val[5] == 0 || strcmp(val + 5, " auto") == 0)) {
      c->ibusCalClear(val[5] != 0);
    } else if (strncmp(val, "cal", 3) == 0 && (val[3] == ' ' || val[3] == 0)) {
      const char* p = val + 3;
      while (*p == ' ') p++;
      char* end;
      long ma = strtol(p, &end, 10);
      if (*p == 0 || *end || ma < 1 || ma > IBAT_CAL_MAX_MA) {
        sprintf(reply, "Err - charger ibus cal <mA> (1..%d)", IBAT_CAL_MAX_MA);
        return;
      }
      int r = c->ibusCalManual((int)ma);
      if (r != IBAT_SET_OK) {
        strcpy(reply, r == -1 ? "Err - no IBUS reading yet, try in 10 s"
                    : r == IBAT_SET_ZERO ? "Err - raw IBUS or the value is 0 or less, or the raw IBUS is over 3000 mA"
                    : "Err - not taken: offset over max(50 mA, 15%), ratio outside 0.5..1.5, or out of order with another manual point");
        return;
      }
    } else {
      strcpy(reply, "Err - charger ibus [cal <mA>|clear [auto]|curve|export]");
      return;
    }
    if (!writeIbusCal(_fs, c)) {
      strcpy(reply, "Err - could not save");
      return;
    }
    strcpy(reply, "OK - ");
    c->formatIbus(reply + 5, 150);
    return;
  }
  BQ25798Settings s = c->settings();
  const char* note = "";
  bool to_psave = false;
  PowerSaverConfig new_psave;
  if (strcmp(args, "ship") == 0) {
    int r = c->shipMode();
    strcpy(reply, r == 0 ? "OK - battery off in 10 s; sun or TP2 to GND wakes it"
                : r == -1 ? "Err - sun on the panel: the charger will not go to ship mode"
                : r == -2 ? "Err - no ship FET (charger shipfet off)" : "Err - I2C");
    return;
  } else if (strcmp(args, "chem") == 0) {
    uint8_t chem;
    if (strcmp(val, "liion") == 0) chem = BQ_CHEM_LIION;
    else if (strcmp(val, "lifepo4") == 0) chem = BQ_CHEM_LIFEPO4;
    else { strcpy(reply, "Err - charger chem liion|lifepo4"); return; }
    if (chem != s.chem) {
      s.chem = chem;
      s.cutoff_mv = BQ25798::defaultCutoff(chem);
      // battsave still at the other cell's defaults: this cell's (saved after the charger settings)
      PowerSaver liion;
      const PowerSaverConfig& from = chem == BQ_CHEM_LIFEPO4 ? liion.config() : PSAVE_LFP;
      new_psave = chem == BQ_CHEM_LIFEPO4 ? PSAVE_LFP : liion.config();
      to_psave = samePsave(psave.config(), from);
    }
  } else if (strcmp(args, "ichg") == 0) {
    int ma = parseMilli(val);
    if (ma < BQ_ICHG_MIN || ma > BQ_ICHG_MAX) { strcpy(reply, "Err - charger ichg 100..2000 (mA)"); return; }
    s.ichg_ma = (uint16_t)(ma / 10 * 10);
  } else if (strcmp(args, "vin") == 0) {
    if (strncmp(val, "mppt", 4) == 0 && (val[4] == 0 || val[4] == ' ')) {
      const char* p = val + 4;
      while (*p == ' ') p++;
      if (strcmp(p, "auto") == 0) {   // charger vin mppt auto: always starts from the default share, the scan moves it
        s.mppt_auto = 1;
        s.voc_pct = BQ_VOC_PCT_DEFAULT;   // applied to REG15 below like any other vin setting
        note = ", mppt auto from 81%";
      } else if (*p) {   // charger vin mppt <pct>: VOC_PCT 63|69|75|81|88 (62.5 / 68.75 / 75 / 81.25 / 87.5 %)
        char* end;
        long pct = strtol(p, &end, 10);
        bool none = end == p;
        if (*end == '%') end++;
        if (none || *end || BQ25798::vocCode((int)pct) < 0) { strcpy(reply, "Err - charger vin mppt [auto|63|69|75|81|88] (VOC_PCT %)"); return; }
        s.voc_pct = (uint8_t)pct;
        s.mppt_auto = 0;
      }
      else s.mppt_auto = 0;   // bare `vin mppt` leaves auto and keeps the current share
      s.vindpm_mv = 0;
    } else {
      int mv = parseMilli(val);
      if (mv < BQ_VINDPM_MIN || mv > BQ_VINDPM_MAX) { strcpy(reply, "Err - charger vin mppt [auto|63|69|75|81|88]|3600..22000 (mV)"); return; }
      s.vindpm_mv = (uint16_t)(mv / 100 * 100);
      s.mppt_auto = 0;
    }
  } else if (strcmp(args, "ina") == 0) {   // where the INA219 is: persisted in /charger
    if (*val == 0) { c->formatIna(reply, 155); return; }
    bool bq = c->found();   // the position is kept (and used for the battery reading) with no BQ25798 too
    if (strcmp(val, "bat") == 0) { s.ina_pos = BQ_INA_BAT; note = bq ? ", ina on the battery: IBAT learns" : ", ina on the battery; no BQ25798 at 0x6B"; }
    else if (strcmp(val, "sun") == 0) { s.ina_pos = BQ_INA_SUN; note = bq ? ", ina on the solar input: IBUS learns, IBAT paused" : ", ina on the solar input; no BQ25798 at 0x6B"; }
    else { strcpy(reply, "Err - charger ina bat|sun"); return; }
  } else if (strcmp(args, "ntc") == 0 || strcmp(args, "shipfet") == 0) {
    if (strcmp(val, "on") != 0 && strcmp(val, "off") != 0) { sprintf(reply, "Err - charger %s on|off", args); return; }
    uint8_t on = strcmp(val, "on") == 0;
    if (args[0] == 'n') s.ntc = on; else s.shipfet = on;
  } else if (strcmp(args, "cold") == 0) {   // charging a cold cell (0 .. -10 °C) at a low current, `ntc on` only
    if (*val == 0) {
      int t = c->reading().tcell_dc;
      int n = c->coldMa() ? sprintf(reply, "> cold %umA (0..-10C)", c->coldMa()) : sprintf(reply, "> cold off");
      n += sprintf(reply + n, c->cold() ? ", charging cold" : c->coldStop() ? ", stopped (under -10C)" : "");
      if (!s.ntc) sprintf(reply + n, ", needs ntc on");
      else if (t != BQ_TCELL_NONE) sprintf(reply + n, ", cell %dC", t / 10);
      return;
    }
    if (strcmp(val, "off") == 0) {
      s.cold_10ma = BQ_COLD_OFF;
    } else {
      int ma = parseMilli(val);
      if (ma < BQ_COLD_MA_MIN || ma > BQ_COLD_MA_MAX) {
        sprintf(reply, "Err - charger cold off|%u..%u (mA)", BQ_COLD_MA_MIN, BQ_COLD_MA_MAX);
        return;
      }
      s.cold_10ma = (uint8_t)(ma / 10);
    }
    if (!s.ntc) note = ", needs ntc on";
  } else if (strcmp(args, "cutoff") == 0) {
    int mv = strcmp(val, "off") == 0 ? 0 : parseMilli(val);
    if (mv != 0 && (mv < BQ_CUTOFF_MIN || mv > BQ25798::cutoffMax(s.chem))) {
      sprintf(reply, "Err - charger cutoff off|%u..%u (mV)", BQ_CUTOFF_MIN, BQ25798::cutoffMax(s.chem));
      return;
    }
    s.cutoff_mv = (uint16_t)mv;
  } else {
    strcpy(reply, "Err - charger [chem|ichg|vin|scan|hybrid|ntc|cold|shipfet|cutoff|ship|ibat|ibus|ina|reg]");
    return;
  }
  if (!writeSmallFile(_fs, CHARGER_FILE, &s, sizeof(s))) {
    strcpy(reply, "Err - could not save");
    return;
  }
  gaugeChemistry() = s.chem;
  c->apply(s);
  if (to_psave) {
    uint16_t norelay = psave.config().norelay_mv;   // set by hand: kept where it still fits the new steps
    psave.config() = new_psave;
    psave.config().norelay_mv = norelay;
    if (!psave.valid()) psave.config().norelay_mv = 0;
    psave_next_check = 0;
    note = savePowerSave() ? ", battsave too" : ", battsave not saved";
  }
  sprintf(reply, "OK%s", note);
}

#if SOLAR_BOARD_AUTO && defined(SOLAR_MPPT_PWM_PIN)
// `charger` on the CN3791 board (xiao-solar-lite v0.6): the same words as on the BQ25798, done with the panel
// set-point (SolarMppt: the PWM on D0) and the battery steps; the charge voltage (4.20 V) and the most current
// (SOLAR_MPPT_ICHG_HW_MA) are set by the parts.
// charger                       "sun 5.62V 210mA, batt 3.950V +180mA charging, vin mppt 5.40V tracking, ichg 400/600mA limiting, 4.20V liion, cutoff 3000mV"
// charger vin mppt|off|<mV>     P&O on the panel power / the pin low (the lowest point, 4.82 V) / a fixed point 4850..6600
// charger ichg <mA>             100..600: under 600 the set-point goes up while the battery takes more (~10 s, +-20 mA)
// charger scan [last]           the set-point from 6.6 V down to 4.85 V (~22 s), the power at each; P&O from the best.
//                               In `vin mppt` it also runs by itself: at the first sun, then hourly (SolarMppt.h)
// charger chem liion            the only cell it charges (4.20 V)
// charger cutoff <mV>|off       the `battsave` off step (System OFF; there is no ship FET)
void MyMesh::handleCn3791Charger(const char* args, const char* val, char* reply) {
  #define X100(v) ((int)lroundf((v) * 100.0f) / 100), ((int)lroundf((v) * 100.0f) % 100)
  SolarMppt* m = sensors.getSolarMppt();
  PowerSaverConfig& ps = psave.config();
  if (*args == 0) {
    // bounded like BQ25798::formatStatus(reply, 155): the 160-byte reply may already hold a 3-byte "xx|" tag
    const int MAX = 155;
    int n = 0;
    #define ADD(...) do { if (n < MAX) { int k = snprintf(reply + n, MAX - n, __VA_ARGS__); if (k > 0) n += k; if (n > MAX - 1) n = MAX - 1; } } while (0)
    if (m && m->hasPanel()) ADD("sun %d.%02dV %dmA", X100(m->panelV()), (int)lroundf(m->panelA() * 1000.0f));
    else ADD("sun ?");
    uint16_t mv; int ma;
    if (sensors.inaBatteryNow(&mv, &ma)) {
      ADD(", batt %u.%03uV %+dmA %s", mv / 1000, mv % 1000, ma, ma > 5 ? "charging" : ma < -5 ? "discharging" : "idle");
    } else {
      ADD(", batt ?");
    }
    if (m) {
      const char* mode = m->mode() == SOLAR_MPPT_MODE_AUTO ? "mppt" : m->mode() == SOLAR_MPPT_MODE_OFF ? "off" : "fixed";
      SolarMppt::State st = m->state();
      ADD(", vin %s %d.%02dV%s%s", mode, X100(m->setpoint()),
          m->scanning() ? " scan" : st == SolarMppt::ST_TRACKING ? " tracking" : st == SolarMppt::ST_RELEASED || st == SolarMppt::ST_NO_SENSOR ? " released" : "",
          st == SolarMppt::ST_NO_SENSOR ? " (no panel INA226)" : "");
      ADD(", ichg %u/%umA%s", m->ichg(), (unsigned)SOLAR_MPPT_ICHG_HW_MA,
          m->limitStuck() ? " stuck" : m->limiting() ? " limiting" : m->limitSet() && m->mode() != SOLAR_MPPT_MODE_AUTO ? " (mppt only)" : "");
    } else {
      ADD(", vin held (solar), ichg %umA", (unsigned)SOLAR_MPPT_ICHG_HW_MA);
    }
    ADD(", 4.20V liion");
    if (ps.enabled && ps.off_mv) ADD(", cutoff %umV", ps.off_mv);
    else ADD(", cutoff off");
    #undef ADD
    return;
  }
  if (strcmp(args, "chem") == 0) {
    if (strcmp(val, "liion") == 0) strcpy(reply, "OK - liion (CN3791: 4.20V)");
    else if (strcmp(val, "lifepo4") == 0 || strcmp(val, "lto") == 0 || strcmp(val, "auto") == 0) strcpy(reply, "Err - CN3791 charges to 4.20V: Li-ion/LiPo only");
    else strcpy(reply, "Err - charger chem liion");
    return;
  }
  if (strcmp(args, "cutoff") == 0) {
    if (*val == 0) {
      if (ps.enabled && ps.off_mv) sprintf(reply, "> cutoff %umV (battsave off step)", ps.off_mv);
      else strcpy(reply, ps.enabled ? "> cutoff off" : "> cutoff off (battsave off)");
      return;
    }
    int mv = strcmp(val, "off") == 0 ? 0 : parseMilli(val);
    PowerSaverConfig old = ps;
    if (mv != 0) {
      ps.off_mv = (uint16_t)mv;
      if (mv < 3000 || mv > 4500 || !psave.valid()) {
        ps = old;
        // the step over it: norelay, else crit, else low (psave.valid() wants off under all); none: 4500
        uint16_t above = ps.norelay_mv ? ps.norelay_mv : ps.crit_mv ? ps.crit_mv : ps.low_mv;
        const char* which = ps.norelay_mv ? "norelay" : ps.crit_mv ? "crit" : "low";
        unsigned top = above && above - 1 < 4500 ? above - 1 : 4500;
        if (above && top < 3000) sprintf(reply, "Err - charger cutoff off (battsave %s %u is <= 3000)", which, above);
        else if (above) sprintf(reply, "Err - charger cutoff off|3000..%u (mV, under battsave %s %u)", top, which, above);
        else strcpy(reply, "Err - charger cutoff off|3000..4500 (mV)");
        return;
      }
    } else {
      ps.off_mv = 0;
    }
    if (!savePowerSave()) { ps = old; strcpy(reply, "Err - could not save"); return; }
    psave_next_check = 0;   // apply at once
    strcpy(reply, ps.enabled ? "OK - battsave off step" : "OK - battsave off step; battsave is off: `battsave on`");
    return;
  }
  if (strcmp(args, "hybrid") == 0 || strcmp(args, "ntc") == 0 || strcmp(args, "cold") == 0 || strcmp(args, "shipfet") == 0 || strcmp(args, "ship") == 0 ||
      strcmp(args, "ibat") == 0 || strcmp(args, "ibus") == 0 || strcmp(args, "ina") == 0 || strcmp(args, "reg") == 0) {
    sprintf(reply, "Err - charger %s: n/a on CN3791", args);
    return;
  }
  if (strcmp(args, "vin") != 0 && strcmp(args, "ichg") != 0 && strcmp(args, "scan") != 0) {
    strcpy(reply, "Err - charger [vin|ichg|scan|chem|cutoff] (CN3791)");
    return;
  }
  if (m == NULL) { strcpy(reply, "Err - held: the kept board differs (see `solar`)"); return; }
  if (strcmp(args, "scan") == 0) {
    if (strcmp(val, "last") == 0 || m->scanning()) { m->formatScan(reply, 155, millis()); return; }
    if (*val) { strcpy(reply, "Err - charger scan [last]"); return; }
    if (!m->scanStart(millis())) {
      strcpy(reply, m->mode() != SOLAR_MPPT_MODE_AUTO ? "Err - scan needs vin mppt" : "Err - scan needs sun: mppt tracking (see `mppt`)");
      return;
    }
    sprintf(reply, "OK - scan started, ~%d s; `charger scan last` for the result",
            (int)((SOLAR_MPPT_SCAN_POINTS + 1) * SOLAR_MPPT_SCAN_MS / 1000));
    return;
  }
  const char* note = "";
  if (strcmp(args, "ichg") == 0) {
    int ma = parseMilli(val);
    if (ma < SOLAR_MPPT_ICHG_MIN_MA || ma > SOLAR_MPPT_ICHG_HW_MA) {
      sprintf(reply, "Err - charger ichg %u..%u (mA; %u = the CN3791's own)", (unsigned)SOLAR_MPPT_ICHG_MIN_MA,
              (unsigned)SOLAR_MPPT_ICHG_HW_MA, (unsigned)SOLAR_MPPT_ICHG_HW_MA);
      return;
    }
    m->setIchg(ma);
    if (m->limitSet() && m->mode() != SOLAR_MPPT_MODE_AUTO) note = ", works with vin mppt only";
  } else {   // vin
    if (strcmp(val, "mppt") == 0) {
      m->setAuto();
    } else if (strcmp(val, "off") == 0) {
      m->setOff();
      note = ", pin low (4.82V)";
    } else if (strncmp(val, "mppt ", 5) == 0) {
      strcpy(reply, "Err - charger vin mppt: no share on CN3791 (P&O on the panel power)");
      return;
    } else {
      int mv = parseMilli(val);
      int lo = (int)lroundf(SOLAR_MPPT_V_MIN * 1000.0f), hi = (int)lroundf(SOLAR_MPPT_V_MAX * 1000.0f);
      if (mv < lo || mv > hi) { sprintf(reply, "Err - charger vin mppt|off|%d..%d (mV)", lo, hi); return; }
      m->setFixed(mv / 1000.0f);
    }
  }
  if (!saveMppt(m)) { strcpy(reply, "Err - could not save (set until a restart)"); return; }
  sprintf(reply, "OK%s", note);
  #undef X100
}
#endif
#endif   // ENV_INCLUDE_BQ25798
#endif   // ENV_INCLUDE_BQ25798 || ENV_INCLUDE_INA260

// One line for the app's Health page and for a person: what does not work comes first. At most
// SELFTEST_MAX bytes: the reply buffer (160 on serial, 161 over the air) may already hold a 3-byte "xx|" tag.
#define SELFTEST_MAX 155
#define ST_ADD(...) do { if (n < SELFTEST_MAX) { int k = snprintf(reply + n, SELFTEST_MAX - n, __VA_ARGS__); if (k > 0) n += k; } \
                         if (n > SELFTEST_MAX) n = SELFTEST_MAX; } while (0)
// e.g. "ok radio=ok rx=120 tx=40 nf=-112 i2c=ok qspi=ok fs=16K ota=on ps=normal up=3d04h batt=3987mV/72% left=41h day=+420/-310 mail=3"
void MyMesh::formatSelfTest(char* reply) {
  char warn[40] = "";
  int nf = _radio->getNoiseFloor();
  bool radio_ok = nf < -60 && nf > -140;
  uint32_t rx = radio_driver.getPacketsRecv(), tx = radio_driver.getPacketsSent();
  if (!radio_ok) strcat(warn, "radio,");
  bool busy_bad = radio_driver.busyLine() == 0;
  if (busy_bad) strcat(warn, "busy,");
  int i2c_off = i2cOffCount();
  bool i2c_stuck = i2cAnyBusStuck();
  if (i2c_off || i2c_stuck) strcat(warn, "i2c,");
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  bool qspi_ok = qspi.ok();
  if (!qspi_ok) strcat(warn, "qspi,");
#endif
  // the internal flash: "fs=17K" free, "fs=bad" when littlefs cannot walk it (every save fails); ",fixed" repaired
  // at this start, ",err" a page write failed since the start
  uint32_t fs_total = 0, fs_free = 0;
  bool fs_whole = FsInfo::space(_fs, &fs_total, &fs_free);
  uint32_t fs_fail = 0;
#if defined(NRF52_PLATFORM)
  fs_fail = flash_cache_stats.failures;
#endif
  if (!fs_whole || fs_fail || fs_free < 3 * 1024 || fs_boot_state == FS_BOOT_RAM) strcat(warn, "fs,");
  if (psave.stage() != PSAVE_NORMAL) strcat(warn, "batt,");
  int len = strlen(warn);
  if (len) warn[len - 1] = 0;

  int n = 0;
  ST_ADD("%s%s radio=%s rx=%lu tx=%lu nf=%d", warn[0] ? "WARN " : "ok", warn,
         radio_ok ? "ok" : "bad", (unsigned long)rx, (unsigned long)tx, nf);
  if (busy_bad) ST_ADD(" busy=bad");
  if (i2c_stuck) ST_ADD(" i2c=stuck");
  else if (i2c_off) ST_ADD(" i2c=off:%d", i2c_off);
  else ST_ADD(" i2c=ok");
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  ST_ADD(" qspi=%s", qspi_ok ? "ok" : "bad");
  if (!qspi_ok) { char d[16]; qspi.describe(d, sizeof(d)); ST_ADD(" qe=%s", d); }
#endif
  if (fs_boot_state == FS_BOOT_RAM) ST_ADD(" fs=ram");
  else if (fs_whole) ST_ADD(" fs=%luK", (unsigned long)(fs_free / 1024));
  else ST_ADD(" fs=bad");
  if (fs_boot_state == FS_BOOT_FIXED) ST_ADD(",fixed");
  if (fs_fail) ST_ADD(",err");
  // the power step, OTA state and uptime before the battery details: a long WARN line is cut at the end
#ifdef WITH_LORA_OTA
  ST_ADD(" ota=%s%s", lora_ota.isEnabled() ? "on" : "off", ota_target.isUnconfirmed() ? ",new" : otaFresh() ? ",fresh" : "");
#endif
  uint32_t up = uptime_millis / 1000;
  ST_ADD(" ps=%s up=%lud%02luh", PowerSaver::name(psave.stage()),
         (unsigned long)(up / 86400), (unsigned long)(up % 86400 / 3600));
  uint16_t mv = battMilliVolts();
  BatteryGauge* g = sensors.getBatteryGauge();
  int pct = g && g->hasReading() ? g->percent() : mv >= 2000 ? gaugeVoltagePercent(mv) : -1;
  if (pct >= 0) ST_ADD(" batt=%umV/%d%%", mv, pct);
  else ST_ADD(" batt=%umV", mv);
  if (g && g->hasReading()) {
    int h = g->hoursLeft();
    if (h == -2) ST_ADD(" left=chg");
    else if (h >= 0) ST_ADD(" left=%dh", h);
    ST_ADD(" day=+%d/-%d", g->inToday(), g->outToday());
#if GAUGE_ESTIMATE
    float d = g->daysWithoutSun();
    int d10 = (int)(d * 10.0f + 0.5f);
    if (d >= 0) ST_ADD(" nosun=%d.%dd", d10 / 10, d10 % 10);
    BatteryTest* bt = sensors.getBatteryTest();
    if (bt && bt->running()) ST_ADD(" btest=%s", bt->phaseName());
#endif
  }
#ifdef WITH_MAILBOX
  if (mailbox.isEnabled()) ST_ADD(" mail=%d", mailbox.count());
  else ST_ADD(" mail=off");
#endif
}

/* ------------------------------- fs ------------------------------- */

// fs          "fs 2.6/28.0 KB free; tele_hist 6240, s_contacts 2112, prefs.json 812, ..." (biggest first, cut to fit)
// fs clean    removes what is safe to lose: a leftover .tmp copy whose file is there, the packet log (`log start`)
//             and the last `diagnose` result; "OK - 3 removed, 4.1 KB free"
#define FS_LIST_MAX  40
struct FsEntry { char name[24]; uint32_t size; };

// Every entry under "/" down to max_depth folders, folders before what is in them. Open folders are never nested:
// a File is ~300 B on nRF52 (its 256-byte name) and openNextFile() needs ~1 KB more, on a 4 KB loop() stack
// that may already hold a command that came over the air. Folders found are queued by path and opened one at a
// time; each entry is closed before the next is opened (File has no destructor: one left open leaks).
// visit() returns false to stop the walk.
typedef bool (*FsVisit)(void* ctx, const char* path, int depth, File& f);
#define FS_WALK_QUEUE  12   // folders waiting (bonds use 3); more are left out
#define FS_PATH_MAX    40

static void fsWalk(FILESYSTEM* fs, int max_depth, FsVisit visit, void* ctx) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM) || defined(ESP32)
  if (!fsMounted(fs)) return;
  static char queue[FS_WALK_QUEUE][FS_PATH_MAX];   // not on the stack
  static uint8_t qdepth[FS_WALK_QUEUE];
  int head = 0, tail = 0;
  strcpy(queue[tail], "/");
  qdepth[tail++] = 0;
  bool go = true;
  while (go && head < tail) {
    char dir[FS_PATH_MAX];
    strcpy(dir, queue[head]);
    int depth = qdepth[head++];
    File d = openForRead(fs, dir);
    if (!d) continue;
    while (go) {
      File f = d.openNextFile();
      if (!f) break;
      const char* nm = f.name();
      const char* slash = strrchr(nm, '/');   // ESP32 cores before 2.0 give the whole path
      if (slash) nm = slash + 1;
      char path[FS_PATH_MAX];
      int l = snprintf(path, sizeof(path), "%s/%s", strcmp(dir, "/") == 0 ? "" : dir, nm);
      if (l > 1 && l < (int)sizeof(path)) {
        bool is_dir = f.isDirectory();
        go = visit(ctx, path, depth, f);
        if (go && is_dir && depth < max_depth && tail < FS_WALK_QUEUE) {
          strcpy(queue[tail], path);
          qdepth[tail++] = depth + 1;
        }
      }
      f.close();
#if defined(NRF52_PLATFORM)
      NrfWatchdog::feed();   // a failing flash makes each read slow: the walk must not run into the watchdog
#endif
    }
    d.close();
  }
#else
  (void)fs; (void)max_depth; (void)visit; (void)ctx;
#endif
}

struct FsListCtx { FsEntry* out; int max, n; };

static bool fsListVisit(void* p, const char* path, int depth, File& f) {
  FsListCtx* c = (FsListCtx*)p;
  const char* top = path + 1;
  size_t tl = strcspn(top, "/");
  if (depth == 0) {
    if (c->n >= c->max) return true;   // listed full: keep walking for nothing, but no more entries
    FsEntry& e = c->out[c->n++];
    size_t l = tl < sizeof(e.name) - 2 ? tl : sizeof(e.name) - 2;
    memcpy(e.name, top, l);
    e.name[l] = 0;
    if (f.isDirectory()) { e.name[l] = '/'; e.name[l + 1] = 0; }   // folders summed (Bluetooth bonds live in one)
    e.size = f.isDirectory() ? 0 : f.size();
    return true;
  }
  if (f.isDirectory()) return true;
  for (int i = 0; i < c->n; i++) {   // into its top folder's entry
    size_t el = strlen(c->out[i].name);
    if (el == tl + 1 && memcmp(c->out[i].name, top, tl) == 0) { c->out[i].size += f.size(); break; }
  }
  return true;
}

static int fsListRoot(FILESYSTEM* fs, FsEntry* out, int max) {
  FsListCtx c = { out, max, 0 };
  fsWalk(fs, 2, fsListVisit, &c);
  return c.n;
}

// fs repair [confirm]: a damaged file system (`fs` shows "free ?", saves fail) made whole again without a visit.
// Every file that still reads is copied to RAM, the file system is formatted, then the identity and the
// settings are written from what this running firmware holds (not from the old files), then the copies.
// What did not read at this boot was lost already (the firmware runs on defaults for it). A power cut in the
// ~2 s between the format and the identity write would give a new identity and default settings at the next
// start: only with a good battery or sun, and never during an OTA.
#define FS_REPAIR_MAX_FILES  32
#define FS_REPAIR_MAX_BYTES  (24 * 1024)
struct FsRepairFile { char path[40]; uint32_t size; const uint8_t* data; bool dir; };
#if defined(NRF52_PLATFORM)
static FsRepairFile fs_repair_files[FS_REPAIR_MAX_FILES];   // not on the stack: ~1.6 KB
#endif

// files not worth keeping through a repair, nor in the safe copy (the safe copy: only the small settings)
static bool fsSkipFile(const char* path, bool for_safe) {
  size_t pl = strlen(path);
  if (pl > 4 && strcmp(path + pl - 4, ".tmp") == 0) return true;
  if (strcmp(path, PACKET_LOG_FILE) == 0) return true;
#ifndef NO_DIAGNOSE
  if (strcmp(path, DIAG_FILE) == 0) return true;
#endif
  return for_safe && (strcmp(path, "/tele_hist") == 0 || strcmp(path, "/mailbox") == 0);
}

static bool isMainFile(const char* path) { return strcmp(path, "/_main.id") == 0 || strcmp(path, "/prefs.json") == 0; }

struct FsCollectCtx { bool skip_main; FsRepairFile* out; int* n; uint8_t* buf; uint32_t* used; };

static bool fsCollectVisit(void* p, const char* path, int depth, File& f) {
  (void)depth;
  FsCollectCtx* c = (FsCollectCtx*)p;
  if (*c->n >= FS_REPAIR_MAX_FILES) return false;
  bool have = false;   // already in the list (the identity and the settings are collected first)
  for (int i = 0; i < *c->n && !have; i++) have = strcmp(c->out[i].path, path) == 0;
  if (have || strlen(path) >= sizeof(c->out[0].path)) return true;
  if (f.isDirectory()) {
    FsRepairFile& e = c->out[(*c->n)++];
    strcpy(e.path, path);
    e.size = 0; e.data = NULL; e.dir = true;
    return true;
  }
  if (fsSkipFile(path, false) || (c->skip_main && isMainFile(path))) return true;   // skip_main: written from RAM
  if (isMainFile(path) && f.size() == 0) return true;   // empty: as good as lost (the safe copy may have it)
  uint32_t sz = f.size();
  if (*c->used + sz <= FS_REPAIR_MAX_BYTES) {
    uint8_t* d = c->buf + *c->used;
    if (sz == 0 || f.read(d, sz) == (int)sz) {
      FsRepairFile& e = c->out[(*c->n)++];
      strcpy(e.path, path);
      e.size = sz; e.data = d; e.dir = false;
      *c->used += (sz + 3) & ~3u;
    }
  }
  return true;
}

static void fsRepairCollect(FILESYSTEM* fs, bool skip_main, FsRepairFile* out, int* n, uint8_t* buf, uint32_t* used) {
#if defined(NRF52_PLATFORM)   // not STM32: its 224 KB flash has no room
  FsCollectCtx c = { skip_main, out, n, buf, used };
  fsWalk(fs, 2, fsCollectVisit, &c);
#else
  (void)fs; (void)skip_main; (void)out; (void)n; (void)buf; (void)used;
#endif
}

// /_main.id or /prefs.json, first and outside the limits of the walk: false when it does not read (or is empty)
static bool fsRepairCollectMain(FILESYSTEM* fs, const char* path, FsRepairFile* out, int* n, uint8_t* buf, uint32_t* used) {
#if defined(NRF52_PLATFORM)
  if (!fsMounted(fs)) return false;
  File f = fs->open(path);
  if (!f) return false;
  uint32_t sz = f.isDirectory() ? 0 : f.size();
  bool ok = sz > 0 && *used + sz <= FS_REPAIR_MAX_BYTES && *n < FS_REPAIR_MAX_FILES && f.read(buf + *used, sz) == (int)sz;
  f.close();
  if (!ok) return false;
  FsRepairFile& e = out[(*n)++];
  strcpy(e.path, path);
  e.size = sz; e.data = buf + *used; e.dir = false;
  *used += (sz + 3) & ~3u;
  return true;
#else
  (void)fs; (void)path; (void)out; (void)n; (void)buf; (void)used;
  return false;
#endif
}

static bool fsMainMissing(FILESYSTEM* fs, const char* path) {   // not there, or empty (as good as lost)
  if (!fsMounted(fs)) return true;
  if (!fs->exists(path)) return true;
  File f = openForRead(fs, path);
  bool empty = !f || f.isDirectory() || f.size() == 0;
  if (f) f.close();
  return empty;
}

// the copies back, after the format (folders first: they come before their files in the list)
static int fsRepairWriteBack(FILESYSTEM* fs, const FsRepairFile* files, int n) {
  int back = 0;
#if defined(NRF52_PLATFORM)
  for (int i = 0; i < n; i++) {
    if (files[i].dir) { if (fs->exists(files[i].path) || fs->mkdir(files[i].path)) back++; continue; }
    fs->remove(files[i].path);
    File f = fs->open(files[i].path, FILE_O_WRITE);
    if (!f) continue;
    bool w = files[i].size == 0 || f.write(files[i].data, files[i].size) == files[i].size;
    f.close();
    if (w) back++;
    NrfWatchdog::feed();   // a failing page takes seconds per write
  }
#else
  (void)fs; (void)files; (void)n;
#endif
  return back;
}

/* ----- the safe copy: the identity and the settings files in the external flash (QSPI boards) ----- */
// One record (QspiRing, 2 slots): entries [path length][path][u16 size, 0xFFFF = folder][data], the identity
// and prefs.json first. Written when it differs from the last one: checked a minute after the start, every
// 10 minutes and ~20 s after a setting was saved; never from a damaged file system (it would keep the loss).
// (FS_SAFE_COPY, safe_ring: at the top of the file)

static void safeCopySoon() {
#ifdef FS_SAFE_COPY
  safe_copy_at = (millis() + SAFE_SOON_MS) | 1;
#endif
}

#ifdef FS_SAFE_COPY
static bool safeAppend(uint8_t* buf, uint32_t cap, uint32_t* len, const char* path, File* f) {
  uint32_t pl = strlen(path);
  uint32_t sz = f ? f->size() : 0;
  if (pl == 0 || pl > 60 || sz >= SAFE_DIR || *len + 3 + pl + sz > cap) return false;
  uint8_t* p = buf + *len;
  p[0] = (uint8_t)pl;
  memcpy(p + 1, path, pl);
  uint16_t s16 = f ? (uint16_t)sz : SAFE_DIR;
  memcpy(p + 1 + pl, &s16, 2);
  if (f && sz && f->read(p + 3 + pl, sz) != (int)sz) return false;
  *len += 3 + pl + sz;
  return true;
}

struct SafeCtx { uint8_t* buf; uint32_t cap; uint32_t* len; };

static bool safeVisit(void* p, const char* path, int depth, File& f) {
  (void)depth;
  SafeCtx* c = (SafeCtx*)p;
  if (strlen(path) >= sizeof(((FsRepairFile*)0)->path)) return true;   // no longer than a repair can put back
  if (isMainFile(path) || fsSkipFile(path, true)) return true;
  safeAppend(c->buf, c->cap, c->len, path, f.isDirectory() ? NULL : &f);   // one that does not fit is left out
  return true;
}

static void safeWalk(FILESYSTEM* fs, uint8_t* buf, uint32_t cap, uint32_t* len) {
  SafeCtx c = { buf, cap, len };
  fsWalk(fs, 2, safeVisit, &c);
}

// the record for the file system as it is now; -1: not whole (no identity or settings), nothing to keep
static int safeBuild(FILESYSTEM* fs, uint8_t* buf, uint32_t cap) {
  uint32_t len = 0;
  const char* mains[2] = { "/_main.id", "/prefs.json" };
  for (int i = 0; i < 2; i++) {
    File f = fs->open(mains[i]);
    bool ok = f && !f.isDirectory() && f.size() > 0 && safeAppend(buf, cap, &len, mains[i], &f);
    if (f) f.close();
    if (!ok) return -1;
  }
  safeWalk(fs, buf, cap, &len);
  return (int)len;
}

// the next entry of a record: false at the end (or a broken one); *size -1: a folder
static bool safeNext(const uint8_t* buf, uint32_t len, uint32_t* pos, char* path, const uint8_t** data, int* size) {
  if (*pos + 1 > len) return false;
  uint32_t pl = buf[*pos];
  if (pl == 0 || pl > 60 || *pos + 3 + pl > len) return false;
  memcpy(path, buf + *pos + 1, pl);
  path[pl] = 0;
  uint16_t s16;
  memcpy(&s16, buf + *pos + 1 + pl, 2);
  uint32_t sz = s16 == SAFE_DIR ? 0 : s16;
  if (*pos + 3 + pl + sz > len) return false;
  *data = buf + *pos + 3 + pl;
  *size = s16 == SAFE_DIR ? -1 : (int)sz;
  *pos += 3 + pl + sz;
  return true;
}

// the newest record into a new buffer (free() it): NULL when there is none
static uint8_t* safeLoad(uint32_t* len) {
  if (!qspi.ok() || !safe_ring.found()) return NULL;
  *len = safe_ring.length();
  uint8_t* buf = (uint8_t*)malloc(*len ? *len : 1);
  if (buf && *len && !safe_ring.read(0, buf, *len)) { free(buf); return NULL; }
  return buf;
}

static void safeCopyUpdate(FILESYSTEM* fs) {
  uint32_t total, free_b;
  if (!qspi.ok() || fs_boot_state == FS_BOOT_DAMAGED || !FsInfo::space(fs, &total, &free_b)) return;
  uint8_t* buf = (uint8_t*)malloc(safe_ring.capacity());
  if (buf == NULL) return;
  int len = safeBuild(fs, buf, safe_ring.capacity());
  if (len > 0) {
    uint32_t crc = qspiRingCrc(0, buf, len);
    if (!safe_ring.found() || safe_ring.length() != (uint32_t)len || safe_ring.crc() != crc) {
      QspiRing::Writer w(safe_ring);
      w.write(buf, len);
      safe_ring.commit(w);
    }
  }
  free(buf);
}
#endif   // FS_SAFE_COPY

// the safe copy's files that the repair did not find (or all with !skip_main): into the list, pointing into
// the record (keep it until the files are written)
// only_main: only /_main.id and /prefs.json (before the walk, so a full list can never leave them out)
static int fsRepairAddSafe(const uint8_t* rec, uint32_t len, bool skip_main, FsRepairFile* files, int* n, bool only_main = false) {
  int added = 0;
#ifdef FS_SAFE_COPY
  uint32_t pos = 0;
  char path[64];
  const uint8_t* data;
  int size;
  while (*n < FS_REPAIR_MAX_FILES && safeNext(rec, len, &pos, path, &data, &size)) {
    if (strlen(path) >= sizeof(files[0].path) || (skip_main && isMainFile(path)) || (only_main && !isMainFile(path))) continue;
    bool have = false;
    for (int i = 0; i < *n && !have; i++) have = strcmp(files[i].path, path) == 0;
    if (have) continue;
    FsRepairFile& e = files[(*n)++];
    strcpy(e.path, path);
    e.dir = size < 0;
    e.size = size < 0 ? 0 : size;
    e.data = data;
    if (!e.dir) added++;
  }
#else
  (void)rec; (void)len; (void)skip_main; (void)files; (void)n;
#endif
  return added;
}

// From main.cpp right after the mount, before anything is read from the flash. A damaged file system
// (`fs` would show "free ?": littlefs cannot walk it, every write fails) is repaired: what still reads plus
// the safe copy for what does not, then a format and all of it back. A whole one that lacks the identity or the
// settings (formatted: after a failed mount, or a flash erased by hand) gets the safe copy's files back.
// With no safe copy and a weak battery a damaged one is left: a power cut mid-repair would lose the identity.
static void qspiOffAfterBoot() {   // MyMesh::begin() turns it on again; it draws current while on
#ifdef FS_SAFE_COPY
  qspi.off();
#endif
}

void MyMesh::fsCheckAtBoot(FILESYSTEM* fs, uint16_t batt_mv) {
#if defined(NRF52_PLATFORM)
  const uint8_t* rec = NULL;
  uint32_t rec_len = 0;
#ifdef FS_SAFE_COPY
  if (qspi.begin()) safe_ring.scan();
  rec = safeLoad(&rec_len);
  safe_copy_at = (millis() + 60000UL) | 1;
#endif
  uint32_t total, free_b;
  bool in_ram = false;
  if (!fsMounted(fs) && !fsFormatMounted()) {
    // no file system in the flash at all (main.cpp's format failed too): one in RAM, so the repeater still runs
    // with its identity and settings from the safe copy (Petko's choice 3б, 2026-12-30)
    if (!InternalFS.beginInRam()) {
      fs_boot_state = FS_BOOT_DAMAGED;
      free((void*)rec);
      qspiOffAfterBoot();
      return;
    }
    in_ram = true;
  }
  if (FsInfo::space(fs, &total, &free_b)) {
#ifdef FS_SAFE_COPY
    if (rec && (fsMainMissing(fs, "/_main.id") || fsMainMissing(fs, "/prefs.json"))) {
      uint32_t pos = 0;
      char path[64];
      const uint8_t* data;
      int size;
      int put = 0;
      while (safeNext(rec, rec_len, &pos, path, &data, &size)) {
        if (isMainFile(path) ? !fsMainMissing(fs, path) : fs->exists(path)) continue;
        if (size < 0) { fs->mkdir(path); continue; }
        fs->remove(path);   // an empty /_main.id or /prefs.json
        File f = fs->open(path, FILE_O_WRITE);
        if (!f) continue;
        if (size == 0 || f.write(data, size) == (size_t)size) put++;
        f.close();
      }
      if (!fsFlushed()) put = 0;
      fs_boot_state = FS_BOOT_RESTORED;
      fs_boot_files = put;
    }
#endif
    if (in_ram) fs_boot_state = FS_BOOT_RAM;
    free((void*)rec);
    qspiOffAfterBoot();
    return;
  }
  if (rec == NULL && batt_mv >= 1000 && batt_mv < 3300) { fs_boot_state = FS_BOOT_DAMAGED; qspiOffAfterBoot(); return; }
  FsRepairFile* files = fs_repair_files;
  uint8_t* buf = (uint8_t*)malloc(FS_REPAIR_MAX_BYTES);
  if (buf == NULL) { fs_boot_state = FS_BOOT_DAMAGED; free((void*)rec); qspiOffAfterBoot(); return; }
  int n = 0;
  uint32_t used = 0;
  // the identity and the settings first: the walk's limits (32 entries, 24 KB) must never leave them out
  bool have_id = fsRepairCollectMain(fs, "/_main.id", files, &n, buf, &used);
  fsRepairCollectMain(fs, "/prefs.json", files, &n, buf, &used);
  int from_safe = rec ? fsRepairAddSafe(rec, rec_len, false, files, &n, true) : 0;   // what of those did not read
  fsRepairCollect(fs, true, files, &n, buf, &used);
  if (rec) from_safe += fsRepairAddSafe(rec, rec_len, false, files, &n);
  if (!have_id && rec == NULL) {
    // no identity to put back: a format would make a new one, while it may still read after a restart
    free(buf);
    fs_boot_state = FS_BOOT_DAMAGED;
    qspiOffAfterBoot();
    return;
  }
  bool ok = fsFormatMounted();
  if (!ok) ok = in_ram = InternalFS.beginInRam();   // the flash takes no format: littlefs is unmounted, any use of it would crash
  if (ok) fsRepairWriteBack(fs, files, n);
  ok = ok && fsFlushed();   // close() does not report it: a page still in RAM only would be lost at a restart
  free(buf);
  free((void*)rec);
  fs_boot_state = !ok || !FsInfo::space(fs, &total, &free_b) ? FS_BOOT_DAMAGED : in_ram ? FS_BOOT_RAM : FS_BOOT_FIXED;
  fs_boot_files = from_safe;
  qspiOffAfterBoot();
#else
  (void)fs; (void)batt_mv;
#endif
}

void MyMesh::fsRepair(bool confirmed, char* reply) {
#if defined(NRF52_PLATFORM)   // not STM32: its 224 KB flash has no room
#ifdef WITH_LORA_OTA
  if (lora_ota.isActive()) { strcpy(reply, "Err - OTA in progress"); return; }
#endif
  // the file system in RAM would be formatted and "repaired", the flash not touched
  if (InternalFS.inRam()) { strcpy(reply, "Err - the flash is dead, files are in RAM. `reboot` tries the flash again"); return; }
  uint16_t mv = battMilliVolts();
  if (!extPowered() && mv >= 1000 && mv < 3500) { sprintf(reply, "Err - battery %umV: needs 3500 mV or sun", mv); return; }
  FsRepairFile* files = fs_repair_files;
  uint8_t* buf = (uint8_t*)malloc(FS_REPAIR_MAX_BYTES);
  if (buf == NULL) { strcpy(reply, "Err - no RAM"); return; }
  int n = 0;
  uint32_t used = 0;
  fsRepairCollect(_fs, true, files, &n, buf, &used);
  uint8_t* rec = NULL;
  uint32_t rec_len = 0;
#ifdef FS_SAFE_COPY
  rec = safeLoad(&rec_len);
#endif
  int from_safe = rec ? fsRepairAddSafe(rec, rec_len, true, files, &n) : 0;   // what did not read: from the safe copy
  if (!confirmed) {
    sprintf(reply, "Warn - formats the flash; identity + settings from RAM, %d entries (%lu B, %d from safe copy) back; ~2 s. `fs repair confirm`",
            n, (unsigned long)used, from_safe);
    free(buf);
    free(rec);
    return;
  }
  bool ok = fsFormatMounted();   // not formatFileSystem(): that one clears the safe copy as well
  bool in_ram = false;
  if (!ok) ok = in_ram = InternalFS.beginInRam();   // as at boot: unmounted, the next save would crash
  if (!ok) {
    // no 28 KB in one piece next to the files: those go (the safe copy has them), the identity, the settings and the
    // clients are in RAM anyway
    free(buf); buf = NULL;
    free(rec); rec = NULL;
    n = from_safe = 0;
    ok = in_ram = InternalFS.beginInRam();
  }
  if (ok) {
    saveIdentity(self_id);
    ok = savePrefsChecked() && _fs->exists("/_main.id");   // savePrefsChecked: a diagnose test value is not kept
  }
  int back = 0;
  if (ok) {
    back = fsRepairWriteBack(_fs, files, n);
    acl.save(_fs);   // the clients as they are now (also those that logged in since the boot)
  }
  // close() does not report a failed flash write and reads then come from the page still in RAM: only a
  // flush that worked means it is all in the flash
  if (ok && !fsFlushed()) {
    free(buf);
    free(rec);
    strcpy(reply, "Err - written but the flash did not take it: do NOT restart, try again");
    return;
  }
  free(buf);
  free(rec);
  uint32_t total = 0, free_b = 0;
  bool sp = FsInfo::space(_fs, &total, &free_b);
  if (!ok) {
    strcpy(reply, InternalFS.isMounted() ? "Err - format or identity/settings write failed: do NOT restart, try again"
                                         : "Err - flash could not be formatted or mounted: do NOT restart");
  } else if (in_ram) {
    fs_boot_state = FS_BOOT_RAM;
    safeCopySoon();
#ifdef FS_SAFE_COPY
    sprintf(reply, "Err - the flash took no format: %d/%d files now in RAM + safe copy", back, n);
#else
    sprintf(reply, "Err - the flash took no format: %d/%d files now in RAM, lost at a restart", back, n);
#endif
  } else {
    if (fs_boot_state == FS_BOOT_DAMAGED && sp) fs_boot_state = FS_BOOT_FIXED;
    int k = sprintf(reply, "OK - repaired, %d/%d back", back, n);
    if (from_safe) k += sprintf(reply + k, " (%d from safe copy)", from_safe);
    if (sp) sprintf(reply + k, ", %u.%u KB free", (unsigned)(free_b / 1024), (unsigned)(free_b % 1024 * 10 / 1024));
    else strcpy(reply + k, ", free ? (still damaged)");
    safeCopySoon();
  }
#else
  (void)confirmed;
  strcpy(reply, "Err - not on this board");
#endif
}

void MyMesh::safeCopyLoopSoon() { safeCopySoon(); }
bool MyMesh::prefsFlushed() { return fsFlushed(); }

void MyMesh::safeCopyLoop() {
#ifdef FS_SAFE_COPY
  if (safe_copy_at == 0 || (long)(millis() - safe_copy_at) < 0) return;
#ifdef WITH_LORA_OTA
  if (lora_ota.isActive()) { safe_copy_at = (millis() + SAFE_EVERY_MS) | 1; return; }   // the OTA has the flash
#endif
  safe_copy_at = (millis() + SAFE_EVERY_MS) | 1;
  safeCopyUpdate(_fs);
#endif
}

void MyMesh::handleFsCommand(char* args, char* reply) {
  while (*args == ' ') args++;
  static FsEntry list[FS_LIST_MAX];   // not on the stack: ~1 KB
  uint32_t total = 0, free_b = 0;
  if (!fsMounted(_fs) && strncmp(args, "repair", 6) != 0) { strcpy(reply, "Err - not mounted: `fs repair confirm`"); return; }
  if (strcmp(args, "clean") == 0) {
    int n = fsListRoot(_fs, list, FS_LIST_MAX), removed = 0;
    char path[32];
    for (int i = 0; i < n; i++) {
      size_t l = strlen(list[i].name);
      if (l <= 4 || strcmp(list[i].name + l - 4, ".tmp") != 0) continue;
      // the file itself is there: the copy is left over from a write that failed (else it is the only copy,
      // which recoverSmallFile() puts back at the next read)
      snprintf(path, sizeof(path), "/%.*s", (int)(l - 4), list[i].name);
      if (!_fs->exists(path)) continue;
      snprintf(path, sizeof(path), "/%s", list[i].name);
      if (_fs->remove(path)) removed++;
    }
    _logging = false;   // the log would start again with the next packet
    if (_fs->exists(PACKET_LOG_FILE) && _fs->remove(PACKET_LOG_FILE)) removed++;
#ifndef NO_DIAGNOSE
    if (_fs->exists(DIAG_FILE) && _fs->remove(DIAG_FILE)) removed++;
#endif
    int n2 = sprintf(reply, "OK - %d removed", removed);
    if (FsInfo::space(_fs, &total, &free_b)) sprintf(reply + n2, ", %u.%u KB free", (unsigned)(free_b / 1024), (unsigned)(free_b % 1024 * 10 / 1024));
    return;
  }
  if (strncmp(args, "repair", 6) == 0 && (args[6] == 0 || strcmp(args + 6, " confirm") == 0)) {
    fsRepair(args[6] != 0, reply);
    return;
  }
  if (*args) { strcpy(reply, "Err - fs [clean|repair]"); return; }
  int n = 0;
  if (FsInfo::space(_fs, &total, &free_b)) {
    n = sprintf(reply, "fs %u.%u/%u.%u KB free", (unsigned)(free_b / 1024), (unsigned)(free_b % 1024 * 10 / 1024),
                (unsigned)(total / 1024), (unsigned)(total % 1024 * 10 / 1024));
  } else {
    n = sprintf(reply, "fs free ?");
  }
  // the start's check, the safe copy in the external flash, page writes that failed since the start
  if (fs_boot_state == FS_BOOT_FIXED) n += sprintf(reply + n, ", fixed at start (%u from safe)", fs_boot_files);
  else if (fs_boot_state == FS_BOOT_DAMAGED) n += sprintf(reply + n, ", damaged (low batt: `fs repair`)");
  else if (fs_boot_state == FS_BOOT_RESTORED) n += sprintf(reply + n, ", %u put back from safe", fs_boot_files);
  else if (fs_boot_state == FS_BOOT_RAM) n += sprintf(reply + n, ", IN RAM: flash dead, lost at restart");
#ifdef FS_SAFE_COPY
  if (safe_ring.found()) n += sprintf(reply + n, ", safe %lu B", (unsigned long)safe_ring.length());
  else if (qspi.ok()) n += sprintf(reply + n, ", safe none");
#endif
#if defined(NRF52_PLATFORM)
  if (flash_cache_stats.failures) n += sprintf(reply + n, ", %lu writes failed", (unsigned long)flash_cache_stats.failures);
  else if (flash_cache_stats.retries) n += sprintf(reply + n, ", %lu retried", (unsigned long)flash_cache_stats.retries);
#endif
  int count = fsListRoot(_fs, list, FS_LIST_MAX);
  std::sort(list, list + count, [](const FsEntry& a, const FsEntry& b) { return a.size > b.size; });
  const int cap = 155;
  for (int i = 0; i < count; i++) {
    char item[40];
    int l = snprintf(item, sizeof(item), "%s%s %lu", i ? ", " : "; ", list[i].name, (unsigned long)list[i].size);
    if (n + l > cap - 4) { strcpy(reply + n, ", .."); return; }
    memcpy(reply + n, item, l + 1);
    n += l;
  }
}

/* ------------------------------- diagnose ------------------------------- */

#ifndef NO_DIAGNOSE

MyMesh::DiagHost::DiagHost(MyMesh& mesh)
  : DiagnoseHostBase(&mesh, (SimpleMeshTables*)mesh.getTables(), mesh.getRTCClock(), &mesh._prefs.agc_reset_interval,
                     &mesh._prefs.rx_boosted_gain, &mesh._prefs.interference_threshold, &mesh._prefs.tx_power_dbm),
    m(mesh) { }

uint16_t MyMesh::DiagHost::battMv() { return battMilliVolts(); }

uint32_t MyMesh::DiagHost::uptimeS() { return (uint32_t)(m.uptime_millis / 1000); }   // millis() wraps after 49 days

bool MyMesh::DiagHost::sendZeroHopAdvert() {
  mesh::Packet* pkt = m.createSelfAdvert();
  if (!pkt) return false;
  m.sendZeroHop(pkt);
  return true;
}

int MyMesh::DiagHost::neighbours(DiagNeighbour* out, int max, uint32_t max_age_s) {
#if MAX_NEIGHBOURS
  uint32_t now = m.getRTCClock()->getCurrentTime();
  int kept = 0, total = 0;
  for (int i = 0; i < MAX_NEIGHBOURS; i++) {
    const NeighbourInfo& n = m.neighbours[i];
    if (n.heard_timestamp == 0) continue;   // empty slot
    uint32_t age = now > n.heard_timestamp ? now - n.heard_timestamp : 0;
    if (age > max_age_s) continue;
    DiagNeighbour e = { n.id.pub_key[0], n.snr, age };
    total++;
    diagOfferNeighbour(out, kept, max, e);
  }
  return total;
#else
  (void)out; (void)max; (void)max_age_s;
  return 0;
#endif
}

bool MyMesh::DiagHost::sendTrace1(uint8_t hash, uint32_t& tag) {
  m.getRNG()->random((uint8_t*)&tag, sizeof(tag));
  mesh::Packet* pkt = m.createTrace(tag, 0, 0);   // flags 0: 1-byte path hashes
  if (!pkt) return false;
  m.sendDirect(pkt, &hash, 1);
  return true;
}

// the answer to a trace this node sent (`diagnose full`): the one hop's SNR out, and how we hear it back
void MyMesh::onTraceRecv(mesh::Packet* packet, uint32_t tag, uint32_t auth_code, uint8_t flags, const uint8_t* path_snrs,
                         const uint8_t* path_hashes, uint8_t path_len) {
  if (path_len == 1 && (flags & 3) == 0) diag.onTraceResult(tag, (int8_t)path_snrs[0], (int8_t)(packet->getSNR() * 4));
}

// OTA, a temporary radio, or a radio that is off: the test values would be in the way
bool MyMesh::DiagHost::busyForDiag() {
  if (m.set_radio_at || m.revert_radio_at || m.psave_radio_off || m.isPowerOff()) return true;
#ifdef WITH_LORA_OTA
  if (m.lora_ota.isActive() || m.ota_radio_away) return true;
#endif
  return false;
}

// "i2c:ok,qspi:ok,mail:3,ota:on,ps:normal": what the self test checks, without the numbers
void MyMesh::DiagHost::extraStatus(char* out, int max) {
  int n = 0;
#define DX(...) do { if (n < max) n += snprintf(out + n, max - n, __VA_ARGS__); if (n >= max) n = max - 1; } while (0)
  int i2c_off = i2cOffCount();
  if (i2cAnyBusStuck()) DX("i2c:stuck");
  else if (i2c_off) DX("i2c:off%d", i2c_off);
  else DX("i2c:ok");
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  DX(",qspi:%s", qspi.ok() ? "ok" : "bad");
#endif
#ifdef WITH_MAILBOX
  if (m.mailbox.isEnabled()) DX(",mail:%d", m.mailbox.count());
  else DX(",mail:off");
#endif
#ifdef WITH_LORA_OTA
  DX(",ota:%s", m.lora_ota.isEnabled() ? "on" : "off");
#endif
  DX(",ps:%s", PowerSaver::name(m.psave.stage()));
#undef DX
}
#endif   // NO_DIAGNOSE

/* ------------------------- Telemetry history ------------------------- */

#ifdef WITH_TELEMETRY_HISTORY
#include <helpers/LppScan.h>

#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
#include <helpers/nrf52/QspiRing.h>
// the history in the external flash: the hourly save no longer wears (and risks) the internal one
static QspiRing history_ring(qspi, QSPI_HISTORY_ADDR, QSPI_HISTORY_SLOT, QSPI_HISTORY_SLOTS, 0x31545348);   // "HST1"
#endif

// the file (or a .tmp left by a save cut short): true when it loaded whole
bool MyMesh::loadHistoryFile() {
  if (!fsMounted(_fs)) return false;
  if (!_fs->exists(HISTORY_FILE) && _fs->exists(HISTORY_TMP)) _fs->rename(HISTORY_TMP, HISTORY_FILE);
  if (!_fs->exists(HISTORY_FILE)) return false;
  File f = openForRead(_fs, HISTORY_FILE);
  if (!f) return false;
  FsWriter r(f);
  bool ok = history.load(r);
  f.close();
  if (!ok) MESH_DEBUG_PRINTLN("loadHistory: damaged file, history reset");
  return ok;
}

void MyMesh::loadHistory() {
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  if (qspi.ok()) history_ring.scan();
  // a file is newer than the ring: a save to the ring removes it, so it is there only from before the ring or
  // from a save the external flash refused. A damaged one: the ring.
  if (loadHistoryFile()) return;
  if (qspi.ok() && history_ring.found()) {
    QspiRing::Reader r(history_ring);
    if (!history.load(r)) MESH_DEBUG_PRINTLN("loadHistory: damaged record, history reset");
  }
#else
  loadHistoryFile();
#endif
}

bool MyMesh::saveHistory() {
#if defined(WITH_LORA_OTA) && defined(QSPI_STORAGE)
  if (qspi.ok()) {
    QspiRing::Writer w(history_ring);
    history.save(w);
    if (history_ring.commit(w)) {
      if (!fsMounted(_fs)) return true;
      if (_fs->exists(HISTORY_FILE)) _fs->remove(HISTORY_FILE);
      if (_fs->exists(HISTORY_TMP)) _fs->remove(HISTORY_TMP);
      return true;
    }
    MESH_DEBUG_PRINTLN("saveHistory: external flash failed, internal file instead");
  }
#endif
  if (!fsMounted(_fs)) return false;
  _fs->remove(HISTORY_TMP);
  File f = openForWrite(_fs, HISTORY_TMP);
  if (!f) return false;
  FsWriter w(f);
  history.save(w);
  f.close();
  bool ok = w.ok;
  if (ok) {
    File check = openForRead(_fs, HISTORY_TMP);
    ok = check && check.size() > 0;
    if (check) check.close();
  }
  if (ok) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM) || defined(RP2040_PLATFORM)
    ok = _fs->rename(HISTORY_TMP, HISTORY_FILE);
#else
    ok = _fs->rename(HISTORY_TMP, HISTORY_FILE);
    if (!ok) {
      _fs->remove(HISTORY_FILE);
      ok = _fs->rename(HISTORY_TMP, HISTORY_FILE);
    }
#endif
  }
  if (ok) ok = fsFlushed();
  if (!ok) _fs->remove(HISTORY_TMP);   // flash full: do not leave a partial file taking room
  return ok;
}

void MyMesh::historyLoop() {
  if (millisHasNowPassed(history_next)) {
    history_next = futureMillis(TH_DAY_MINS * 60000UL);
    TelemetrySample s;
    TelemetryHistory::emptySample(s);
    uint16_t mv = battMilliVolts();
    BatteryGauge* g = sensors.getBatteryGauge();
#if GAUGE_ESTIMATE
    if (g) g->setTemperature(board.getMCUTemperature());   // always this one: a climate sensor may drop out, and may sit outside
#endif
    if (mv >= 1000) s.v[TH_F_BATT_MV] = mv;
    if (g && g->hasReading()) {
      s.v[TH_F_BATT_PCT] = g->percent();
      s.v[TH_F_CURRENT_MA] = (int16_t)g->lastMilliAmps();
    } else if (mv >= 2000) {
      s.v[TH_F_BATT_PCT] = gaugeVoltagePercent(mv);
    }
    // a climate sensor's values, else the MCU's temperature
    telemetry.reset();
    sensors.querySensors(TELEM_PERM_ENVIRONMENT, telemetry);
    int32_t raw;
    if (lppScanFirst(telemetry.getBuffer(), telemetry.getSize(), LPP_SCAN_TEMPERATURE, &raw)) {
      s.v[TH_F_TEMP_DC] = (int16_t)raw;
    } else {
      float t = board.getMCUTemperature();
      if (!isnan(t)) s.v[TH_F_TEMP_DC] = (int16_t)(t * 10);
    }
    if (lppScanFirst(telemetry.getBuffer(), telemetry.getSize(), LPP_SCAN_HUMIDITY, &raw)) s.v[TH_F_HUMIDITY] = (int16_t)(raw / 2);
    if (lppScanFirst(telemetry.getBuffer(), telemetry.getSize(), LPP_SCAN_BAROMETER, &raw)) {
      s.v[TH_F_PRESSURE] = (int16_t)((uint16_t)raw - 9000);   // 0.1 hPa above 900 hPa
    }
    telemetry.reset();
    s.v[TH_F_NOISE_DBM] = (int16_t)_radio->getNoiseFloor();
    uint32_t rx = radio_driver.getPacketsRecv(), tx = radio_driver.getPacketsSent();
    uint32_t air = getTotalAirTime() / 1000;
    s.v[TH_F_RX] = (int16_t)(rx - history_rx > 32767 ? 32767 : rx - history_rx);
    s.v[TH_F_TX] = (int16_t)(tx - history_tx > 32767 ? 32767 : tx - history_tx);
    s.v[TH_F_AIR_TX_S] = (int16_t)(air - history_air > 32767 ? 32767 : air - history_air);
    history_rx = rx; history_tx = tx; history_air = air;
    history.add(s, getRTCClock()->getCurrentTime());
  }
#ifdef WITH_LORA_OTA
  if (lora_ota.isActive()) return;   // erasing its sectors stops loop() while the pieces come in; saved after it
#endif
  if (millisHasNowPassed(history_save_at)) {
    history_save_at = futureMillis(HISTORY_SAVE_EVERY);
    if (history.takeDirty() && !saveHistory()) history.markDirty();
  }
}
#endif
