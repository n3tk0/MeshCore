// Rescue firmware for nRF52 repeaters without QSPI flash (bootloader mcota3, see helpers/nrf52/OtaStage.h).
//
// It lives in the 128 KB before the file system and does one thing: lets the repeater's admin, next to it
// (zero-hop), put a whole new firmware over the broken one with LoRa OTA. Our bootloader starts it when the
// app is not valid, after 3 crashes in a row, or on `rescue`. It answers as the same node (the identity, admin
// password and radio settings the repeater left in its settings page, RescueConfig), sends no adverts, does not
// repeat, and never touches the file system. With no update under way it lets the bootloader try the app
// again (one more crash and it is back here): the first time after 30 minutes, then every 6 hours (the first
// try is remembered by the bootloader, OtaStage.h; an older one: always 6 hours). It watches the battery as
// the repeater's 'off' step does (RescueConfigExt): below the limit the radio is off and it sleeps until the
// battery is back or there is external power.
//
// Console (admin, over LoRa or the USB serial port): ver, ota status, start main

#include <Arduino.h>
#include <Mesh.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/StaticPoolPacketManager.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/RoutingPolicy.h>
#include <helpers/TxtDataHelpers.h>
#include <helpers/OtaIdent.h>
#include <helpers/LoraOta.h>
#include <helpers/nrf52/RescueSlot.h>
#include <helpers/nrf52/BootGuard.h>
#include <helpers/nrf52/Watchdog.h>
#include <helpers/PowerSaver.h>
  // armed before the board, the radio and the static objects start: a new firmware that crashes that early
  // (after an update the old one wrote the deliberate-reset token for its own reset) still counts
  static void __attribute__((constructor(102))) boot_guard_early() { BootGuard::armEarly(); }
#include "target.h"

#ifndef FIRMWARE_BUILD_DATE
  #define FIRMWARE_BUILD_DATE   __DATE__
#endif
#ifndef FIRMWARE_VERSION
  #define FIRMWARE_VERSION      "v1.19.0"
#endif
#ifndef FIRMWARE_COMMIT
  #define FIRMWARE_COMMIT       "local"
#endif

#define RESCUE_BATT_CHECK_MS   30000                // the repeater's PSAVE_CHECK_EVERY
#define RESCUE_BATT_SLEEP_MS   600000               // asleep: is the battery back? (PSAVE_OFF_CHECK_EVERY)
#define RESCUE_BATT_WAKE_MV    150                  // ... this much above the limit (PSAVE_OFF_WAKE_MV)
#define RESCUE_WATCHDOG_SECS   60
#define RESCUE_ADMINS          4
#define OUT_PATH_UNKNOWN       0xFF
#define RESPONSE_DELAY         300
#define CLI_REPLY_DELAY        600
#define FIRMWARE_VER_LEVEL     2
#define REQ_TYPE_GET_STATUS    0x01
#define RESP_SERVER_LOGIN_OK   0
#define OTA_SIDE_RADIO_DELAY   2500                 // the BEGIN reply goes out on the normal radio first
#define OTA_RESTORE_DELAY      1500
#define OTA_COMMIT_DELAY       10000                // the END reply goes out (and is repeated if lost) first
#define OTA_MAX_SIDE_MILLIS    (60 * 60 * 1000UL)
#define RADIO_SWITCH_WAIT_MAX  10000

// the same as the repeater's REQ_TYPE_GET_STATUS answer (examples/simple_repeater/MyMesh.h)
struct RescueStats {
  uint16_t batt_milli_volts;
  uint16_t curr_tx_queue_len;
  int16_t  noise_floor;
  int16_t  last_rssi;
  uint32_t n_packets_recv;
  uint32_t n_packets_sent;
  uint32_t total_air_time_secs;
  uint32_t total_up_time_secs;
  uint32_t n_sent_flood, n_sent_direct;
  uint32_t n_recv_flood, n_recv_direct;
  uint16_t err_events;
  int16_t  last_snr;
  uint16_t n_direct_dups, n_flood_dups;
  uint32_t total_rx_air_time_secs;
  uint32_t n_recv_errors;
};

struct RescueAdmin {
  mesh::Identity id;
  uint8_t secret[PUB_KEY_SIZE];
  uint32_t last_login, last_req, last_txt;   // their timestamps (replays are dropped)
  uint8_t out_path_len;
  uint8_t out_path[MAX_PATH_SIZE];
  unsigned long used_at;
};

#if defined(RESCUE_FIRMWARE) && !defined(USE_TINYUSB)
RescueNullSerial RescueSerial;   // no USB here (tools/rescue_select.py)
#endif

static NRF52MainSlotTarget main_slot;
static RescueConfig cfg;
static char ota_ident[64];
static unsigned long retry_main_ms = OTA_RESCUE_RETRY_LATER_MS;   // set in setup()
static uint16_t batt_off_mv = 0;                                  // sleep below this (0: no protection)
static PowerSaver batt_saver;                                     // only its 'off' step, with its 3 readings and hysteresis
static unsigned long batt_next_check = 0;

class RescueMesh : public mesh::Mesh {
  RescueAdmin _admins[RESCUE_ADMINS];
  int _num_admins = 0;
  int _match[RESCUE_ADMINS];
  uint8_t _reply[MAX_PACKET_PAYLOAD];
  unsigned long _set_radio_at = 0, _revert_radio_at = 0, _commit_at = 0, _main_at = 0;
  OtaRadioParams _pending;
  bool _on_side = false, _radio_away = false;

  RescueAdmin* findAdmin(const uint8_t* pub_key) {
    for (int i = 0; i < _num_admins; i++) {
      if (memcmp(_admins[i].id.pub_key, pub_key, PUB_KEY_SIZE) == 0) return &_admins[i];
    }
    return NULL;
  }

  RescueAdmin* putAdmin(const mesh::Identity& id) {
    RescueAdmin* a = findAdmin(id.pub_key);
    if (a) return a;
    if (_num_admins < RESCUE_ADMINS) {
      a = &_admins[_num_admins++];
    } else {   // the one heard from least lately goes
      a = &_admins[0];
      for (int i = 1; i < RESCUE_ADMINS; i++) if ((long)(_admins[i].used_at - a->used_at) < 0) a = &_admins[i];
    }
    memset(a, 0, sizeof(*a));
    a->id = id;
    a->out_path_len = OUT_PATH_UNKNOWN;
    return a;
  }

  void sendTo(RescueAdmin* a, mesh::Packet* inbound, const uint8_t* data, size_t len, uint8_t type, uint32_t delay) {
    if (inbound->isRouteFlood()) {   // tell them the path here, with the reply
      mesh::Packet* path = createPathReturn(a->id, a->secret, inbound->path, inbound->path_len, type, data, len);
      if (path) sendFlood(path, delay, inbound->getPathHashSize());
      return;
    }
    mesh::Packet* reply = createDatagram(type, a->id, a->secret, data, len);
    if (reply == NULL) return;
    if (a->out_path_len != OUT_PATH_UNKNOWN) {
      sendDirect(reply, a->out_path, a->out_path_len, delay);
    } else {
      sendFlood(reply, delay, inbound->getPathHashSize());
    }
  }

  int handleCommand(const char* cmd, char* reply) {
    if (strcmp(cmd, "ver") == 0) {
      sprintf(reply, "%s (rescue)", ota_ident);
    } else if (strcmp(cmd, "ota status") == 0) {
      static const char* states[] = { "idle", "receiving", "ready", "failed", "paused" };
      uint8_t st = lora_ota.getState();
      sprintf(reply, "> rescue, %s, %s", st < 5 ? states[st] : "?", ota_ident);
    } else if (strcmp(cmd, "start main") == 0 || strcmp(cmd, "reboot") == 0) {
      if (lora_ota.isActive() || lora_ota.getState() == OTA_STATE_PAUSED || _radio_away) {
        strcpy(reply, "Err - OTA in progress");
      } else {
        _main_at = futureMillis(3000);
        strcpy(reply, "OK - the firmware in 3 s (back here if it crashes)");
      }
    } else {
      strcpy(reply, "Err - rescue firmware: ver, ota status, start main");
    }
    return strlen(reply);
  }

  void applyOtaAction() {
    switch (lora_ota.takeAction()) {
    case LoraOta::ACT_SIDE_RADIO:
      _pending = lora_ota.sideRadio();
      _on_side = _radio_away = true;
      _set_radio_at = futureMillis(OTA_SIDE_RADIO_DELAY);
      _revert_radio_at = futureMillis(OTA_SIDE_RADIO_DELAY + OTA_MAX_SIDE_MILLIS);
      break;
    case LoraOta::ACT_RESTORE_RADIO:
      _commit_at = 0;
      if (_on_side) {
        _set_radio_at = 0;
        _revert_radio_at = futureMillis(OTA_RESTORE_DELAY);
        _on_side = false;
      }
      break;
    case LoraOta::ACT_COMMIT:
      _commit_at = futureMillis(OTA_COMMIT_DELAY);
      break;
    default:
      break;
    }
  }

protected:
  float getAirtimeBudgetFactor() const override { return cfg.airtime_factor; }

  void onAnonDataRecv(mesh::Packet* packet, const uint8_t* secret, const mesh::Identity& sender, uint8_t* data,
                      size_t len) override {
    if (packet->getPayloadType() != PAYLOAD_TYPE_ANON_REQ || len < 5) return;
    data[len] = 0;
    size_t pw_len = strnlen(cfg.password, sizeof(cfg.password));
    if (!(data[4] >= ' ') || strlen((const char*) &data[4]) != pw_len || memcmp(&data[4], cfg.password, pw_len) != 0) return;   // the admin only
    uint32_t ts;
    memcpy(&ts, data, 4);
    if (ts == 0) return;   // refused below anyway: not in the place of another admin
    RescueAdmin* a = putAdmin(sender);
    if (ts <= a->last_login) return;   // replay
    a->last_login = ts;
    memcpy(a->secret, secret, PUB_KEY_SIZE);
    a->used_at = millis();
    if (packet->isRouteFlood()) a->out_path_len = OUT_PATH_UNKNOWN;

    uint32_t now = getRTCClock()->getCurrentTimeUnique();
    memcpy(_reply, &now, 4);
    _reply[4] = RESP_SERVER_LOGIN_OK;
    _reply[5] = 0;
    _reply[6] = 1;                     // admin
    _reply[7] = 3;                     // PERM_ACL_ADMIN
    getRNG()->random(&_reply[8], 4);
    _reply[12] = FIRMWARE_VER_LEVEL;
    sendTo(a, packet, _reply, 13, PAYLOAD_TYPE_RESPONSE, RESPONSE_DELAY);
  }

  int searchPeersByHash(const uint8_t* hash) override {
    int n = 0;
    for (int i = 0; i < _num_admins; i++) {
      if (_admins[i].id.isHashMatch(hash)) _match[n++] = i;
    }
    return n;
  }

  void getPeerSharedSecret(uint8_t* dest_secret, int peer_idx) override {
    if (peer_idx >= 0 && peer_idx < RESCUE_ADMINS) memcpy(dest_secret, _admins[_match[peer_idx]].secret, PUB_KEY_SIZE);
  }

  void onPeerDataRecv(mesh::Packet* packet, uint8_t type, int sender_idx, const uint8_t* secret, uint8_t* data,
                      size_t len) override {
    if (sender_idx < 0 || sender_idx >= RESCUE_ADMINS || len < 5) return;
    RescueAdmin* a = &_admins[_match[sender_idx]];
    uint32_t ts;
    memcpy(&ts, data, 4);
    a->used_at = millis();

    if (type == PAYLOAD_TYPE_REQ) {
      if (ts <= a->last_req) return;   // replay
      a->last_req = ts;
      memcpy(_reply, &ts, 4);          // the sender's timestamp back, as a tag
      if (data[4] == OTA_REQ_TYPE && len > 5) {
        // as the repeater: direct, no hop left, and the route back to this admin has no hop either
        bool zero_hop = packet->isRouteDirect() && packet->getPathHashCount() == 0
                        && a->out_path_len != OUT_PATH_UNKNOWN && (a->out_path_len & 63) == 0;
        int n = lora_ota.handleRequest(a->id.pub_key, zero_hop, &data[4], len - 4, &_reply[4], millis());
        applyOtaAction();
        if (_on_side && _revert_radio_at) _revert_radio_at = futureMillis(OTA_MAX_SIDE_MILLIS);   // still busy
        if (n == 0) return;
        if (zero_hop) {
          mesh::Packet* reply = createDatagram(PAYLOAD_TYPE_RESPONSE, a->id, a->secret, _reply, 4 + n);
          if (reply) sendZeroHop(reply, RESPONSE_DELAY);
        } else {
          sendTo(a, packet, _reply, 4 + n, PAYLOAD_TYPE_RESPONSE, RESPONSE_DELAY);
        }
      } else if (data[4] == REQ_TYPE_GET_STATUS) {
        RescueStats st;
        memset(&st, 0, sizeof(st));
        st.batt_milli_volts = board.getBattMilliVolts();
        st.curr_tx_queue_len = _mgr->getOutboundTotal();
        st.noise_floor = (int16_t) _radio->getNoiseFloor();
        st.last_rssi = (int16_t) radio_driver.getLastRSSI();
        st.n_packets_recv = radio_driver.getPacketsRecv();
        st.n_packets_sent = radio_driver.getPacketsSent();
        st.total_air_time_secs = getTotalAirTime() / 1000;
        st.total_up_time_secs = millis() / 1000;
        st.last_snr = (int16_t)(radio_driver.getLastSNR() * 4);
        memcpy(&_reply[4], &st, sizeof(st));
        sendTo(a, packet, _reply, 4 + sizeof(st), PAYLOAD_TYPE_RESPONSE, RESPONSE_DELAY);
      }
    } else if (type == PAYLOAD_TYPE_TXT_MSG && len > 5) {   // a console command
      uint8_t flags = data[4] >> 2;
      if (flags != TXT_TYPE_CLI_DATA && flags != TXT_TYPE_PLAIN) return;
      if (ts < a->last_txt) return;
      bool retry = ts == a->last_txt;
      a->last_txt = ts;
      data[len] = 0;
      uint8_t temp[5 + 160];
      char* reply = (char*) &temp[5];
      reply[0] = 0;
      int n = retry ? 0 : handleCommand((const char*) &data[5], reply);
      if (n == 0) return;
      uint32_t now = getRTCClock()->getCurrentTimeUnique();
      if (now == ts) now++;
      memcpy(temp, &now, 4);
      temp[4] = TXT_TYPE_CLI_DATA << 2;
      sendTo(a, packet, temp, 5 + n, PAYLOAD_TYPE_TXT_MSG, CLI_REPLY_DELAY);
    }
  }

  bool onPeerPathRecv(mesh::Packet* packet, int sender_idx, const uint8_t* secret, uint8_t* path, uint8_t path_len,
                      uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override {
    if (sender_idx >= 0 && sender_idx < RESCUE_ADMINS) {
      RescueAdmin* a = &_admins[_match[sender_idx]];
      a->out_path_len = mesh::Packet::copyPath(a->out_path, path, path_len);
      a->used_at = millis();
    }
    return false;
  }

public:
  LoraOta lora_ota;

  RescueMesh(mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng, mesh::RTCClock& rtc,
             mesh::MeshTables& tables)
    : mesh::Mesh(radio, ms, rng, rtc, *new StaticPoolPacketManager(16), tables), lora_ota(&main_slot) {
    memset(_admins, 0, sizeof(_admins));
    memset(&_pending, 0, sizeof(_pending));
  }

  void begin() {
    mesh::Mesh::begin();
    lora_ota.setIdent(ota_ident);
    lora_ota.setEnabled(true);                 // that is what it is for
    lora_ota.setInfoFlags(OTA_FLAG_RESCUE);    // INFO: img_size 0, deltas from nothing
    lora_ota.setRadioCheck([](void*, const OtaRadioParams& p) {
      return radio_driver.paramsSupported(p.freq, p.bw, p.sf, p.cr);
    }, NULL);
    lora_ota.setFskSupported(radio_driver.fskSupported());   // the faster side channel can go GFSK too
  }

  void handleSerialCommand(const char* cmd, char* reply) { handleCommand(cmd, reply); }

  void loop() {
    mesh::Mesh::loop();

    bool radio_idle = !isSending() && _mgr->getOutboundTotal() == 0;
    if (_set_radio_at && millisHasNowPassed(_set_radio_at) && !radio_idle
        && !millisHasNowPassed(_set_radio_at + RADIO_SWITCH_WAIT_MAX)) {
      // the reply that announced it goes out first
    } else if (_set_radio_at && millisHasNowPassed(_set_radio_at)) {
      _set_radio_at = 0;
      radio_driver.setParams(_pending.freq, _pending.bw, _pending.sf, _pending.cr);
    }
    if (_revert_radio_at && millisHasNowPassed(_revert_radio_at) && !radio_idle
        && !millisHasNowPassed(_revert_radio_at + RADIO_SWITCH_WAIT_MAX)) {
      // later
    } else if (_revert_radio_at && millisHasNowPassed(_revert_radio_at)) {
      _revert_radio_at = 0;
      radio_driver.setParams(cfg.freq, cfg.bw, cfg.sf, cfg.cr);
      _radio_away = false;
    }

    if (lora_ota.checkTimeout(millis())) applyOtaAction();
    if (_commit_at && millisHasNowPassed(_commit_at)) {
      _commit_at = 0;
      lora_ota.commit();   // resets into the new firmware; returns only when that failed
      applyOtaAction();
    }

    // now and then the firmware gets another chance, unless an update is under way or kept
    bool busy = lora_ota.isActive() || lora_ota.getState() == OTA_STATE_PAUSED || _radio_away;
    if ((!busy && millis() > retry_main_ms) || (_main_at && millisHasNowPassed(_main_at) && !busy)) {
      BootGuard::tryMain();
      NVIC_SystemReset();
    }
  }
};

// Like the repeater's 'off' step: the radio off, the MCU idle between battery checks (the watchdog is fed), and a
// reset when the battery is back or there is external power (the bootloader counts it as a crash: still here).
// An update under way is not waited for: it would be lost to an empty battery anyway.
static void batterySleep() {
  Serial.println("Battery low: radio off, sleeping");
  Serial.flush();
  radio_driver.powerOff();
  for (;;) {
    for (unsigned long waited = 0; waited < RESCUE_BATT_SLEEP_MS; waited += 5000) {
      NrfWatchdog::feed();
      delay(5000);
    }
    uint16_t mv = board.getBattMilliVolts();
    if (board.isExternalPowered() || (mv > 2500 && mv >= batt_off_mv + RESCUE_BATT_WAKE_MV)) {
      NVIC_SystemReset();
    }
  }
}

static void batteryLoop() {
  if (batt_off_mv == 0 || (batt_next_check && (long)(millis() - batt_next_check) < 0)) return;
  batt_next_check = millis() + RESCUE_BATT_CHECK_MS;
  if (batt_saver.update(board.getBattMilliVolts(), board.isExternalPowered()) == PSAVE_OFF) batterySleep();
}

StdRNG fast_rng;
SimpleMeshTables tables;
RescueMesh the_mesh(radio_driver, *new ArduinoMillis(), fast_rng, rtc_clock, tables);

static char command[160];

void setup() {
  board.begin();
  BootGuard::arm();   // a crash here is counted too: it stays the rescue firmware
  Serial.begin(115200);

  const RescueConfig* c = rescueConfig();
  if (c != NULL) {
    memcpy(&cfg, c, sizeof(cfg));
  } else {   // the repeater never wrote its settings: nobody can log in; try the firmware again later
    memset(&cfg, 0, sizeof(cfg));
    cfg.freq = LORA_FREQ;
    cfg.bw = LORA_BW;
    cfg.sf = LORA_SF;
    cfg.cr = 5;
    cfg.tx_power = LORA_TX_POWER;
  }
  formatOtaIdent(ota_ident, 61, "rescue-" FIRMWARE_VERSION, FIRMWARE_BUILD_DATE, FIRMWARE_COMMIT,
#ifdef FIRMWARE_ENV
                 FIRMWARE_ENV,
#else
                 NULL,
#endif
                 board.getManufacturerName());

  if (!radio_init()) {
    for (int i = 0; i < 600; i++) { rescueFeedWatchdog(); delay(100); }
    BootGuard::tryMain();
    NVIC_SystemReset();
  }
  // when to try the app: 30 minutes the first time (a bootloader that remembers it), else every 6 hours
  retry_main_ms = rescueBootloaderSticky() && !ota_rescue_want_has(OTA_RESCUE_RETRY) ? OTA_RESCUE_RETRY_FIRST_MS
                                                                                 : OTA_RESCUE_RETRY_LATER_MS;
  const RescueConfigExt* ext = rescueConfig() != NULL ? rescueConfigExt() : NULL;
  if (ext != NULL && ext->off_mv > 2500) {   // the repeater's battery limit; none written: no protection
    batt_off_mv = ext->off_mv;
    PowerSaverConfig& ps = batt_saver.config();
    ps.enabled = 1;
    ps.low_mv = ps.crit_mv = ps.norelay_mv = 0;
    ps.off_mv = batt_off_mv;
    if (ext->adc_mult > 0.0f && ext->adc_mult < 10.0f) board.setAdcMultiplier(ext->adc_mult);
  }
  fast_rng.begin(radio_driver.getRngSeed());
  if (c != NULL) {   // from hex: LocalIdentity::readFrom() would link the key derivation (30 KB of tables)
    char prv_hex[PRV_KEY_SIZE * 2 + 1], pub_hex[PUB_KEY_SIZE * 2 + 1];
    mesh::Utils::toHex(prv_hex, cfg.prv_key, PRV_KEY_SIZE);
    mesh::Utils::toHex(pub_hex, cfg.pub_key, PUB_KEY_SIZE);
    the_mesh.self_id = mesh::LocalIdentity(prv_hex, pub_hex);
    memset(prv_hex, 0, sizeof(prv_hex));
  }   // else: no identity (all zero), nobody can log in; it tries the firmware again later
  radio_driver.setParams(cfg.freq, cfg.bw, cfg.sf, cfg.cr);
  radio_driver.setTxPower(cfg.tx_power);
  the_mesh.begin();

  Serial.print("Rescue firmware, ID: ");
  mesh::Utils::printHex(Serial, the_mesh.self_id.pub_key, PUB_KEY_SIZE);
  Serial.println();

  command[0] = 0;
  NrfWatchdog::start(RESCUE_WATCHDOG_SECS);
}

void loop() {
  NrfWatchdog::feed();

  int len = strlen(command);
  while (Serial.available() && len < (int) sizeof(command) - 1) {
    char c = Serial.read();
    if (c == '\n') continue;
    command[len++] = c;
    command[len] = 0;
    Serial.print(c);
    if (c == '\r') break;
  }
  if (len == (int) sizeof(command) - 1) command[len - 1] = '\r';
  if (len > 0 && command[len - 1] == '\r') {
    Serial.print('\n');
    command[len - 1] = 0;
    char reply[160];
    reply[0] = 0;
    the_mesh.handleSerialCommand(command, reply);
    if (reply[0]) {
      Serial.print("  -> ");
      Serial.println(reply);
    }
    command[0] = 0;
  }

  board.loop();
  batteryLoop();
  the_mesh.loop();
  rtc_clock.tick();
}
