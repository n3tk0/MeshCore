#include "MyMesh.h"
#include <helpers/FiniteCheck.h>

#include <Arduino.h> // needed for PlatformIO
#ifdef ENABLE_WIFI_INTERFACE
#include <WiFi.h>
#endif
#include <Mesh.h>
#if defined(NRF52_PLATFORM)
#include <helpers/nrf52/BootloaderInfo.h>
#include <helpers/nrf52/OtaTrial.h>
// a new firmware (LoRa OTA from the app, or a BLE/USB DFU our bootloader kept the old one for) is kept once it
// ran this long, or when an app connects; before that our bootloader goes back to the old one after crashes
#define TRIAL_CONFIRM_MILLIS   (10 * 60 * 1000UL)
#endif

#ifdef WITH_COMPANION_OTA
  #include <helpers/OtaIdent.h>
  #include <helpers/nrf52/NRF52OtaTarget.h>
  static NRF52OtaTarget ota_target;
  #ifdef QSPI_STORAGE
    static QspiStorage ota_qspi;
  #endif
  static LoraOta lora_ota(&ota_target);
  // the app on this link owns the update; nothing comes in over the radio
  static const uint8_t OTA_APP_KEY[PUB_KEY_SIZE] = {0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0};
  #define OTA_COMMIT_DELAY     1500                  // the END reply reaches the app first
  #define OTA_MIN_BATT_MV      3600
#endif

#define CMD_APP_START                 1
#define CMD_SEND_TXT_MSG              2
#define CMD_SEND_CHANNEL_TXT_MSG      3
#define CMD_GET_CONTACTS              4 // with optional 'since' (for efficient sync)
#define CMD_GET_DEVICE_TIME           5
#define CMD_SET_DEVICE_TIME           6
#define CMD_SEND_SELF_ADVERT          7
#define CMD_SET_ADVERT_NAME           8
#define CMD_ADD_UPDATE_CONTACT        9
#define CMD_SYNC_NEXT_MESSAGE         10
#define CMD_SET_RADIO_PARAMS          11
#define CMD_SET_RADIO_TX_POWER        12
#define CMD_RESET_PATH                13
#define CMD_SET_ADVERT_LATLON         14
#define CMD_REMOVE_CONTACT            15
#define CMD_SHARE_CONTACT             16
#define CMD_EXPORT_CONTACT            17
#define CMD_IMPORT_CONTACT            18
#define CMD_REBOOT                    19
#define CMD_GET_BATT_AND_STORAGE      20   // was CMD_GET_BATTERY_VOLTAGE
#define CMD_SET_TUNING_PARAMS         21
#define CMD_DEVICE_QUERY              22
#define CMD_EXPORT_PRIVATE_KEY        23
#define CMD_IMPORT_PRIVATE_KEY        24
#define CMD_SEND_RAW_DATA             25
#define CMD_SEND_LOGIN                26
#define CMD_SEND_STATUS_REQ           27
#define CMD_HAS_CONNECTION            28
#define CMD_LOGOUT                    29 // 'Disconnect'
#define CMD_GET_CONTACT_BY_KEY        30
#define CMD_GET_CHANNEL               31
#define CMD_SET_CHANNEL               32
#define CMD_SIGN_START                33
#define CMD_SIGN_DATA                 34
#define CMD_SIGN_FINISH               35
#define CMD_SEND_TRACE_PATH           36
#define CMD_SET_DEVICE_PIN            37
#define CMD_SET_OTHER_PARAMS          38
#define CMD_SEND_TELEMETRY_REQ        39  // can deprecate this
#define CMD_GET_CUSTOM_VARS           40
#define CMD_SET_CUSTOM_VAR            41
#define CMD_GET_ADVERT_PATH           42
#define CMD_GET_TUNING_PARAMS         43
// NOTE: CMD range 44..49 parked, potentially for WiFi operations
#define CMD_SEND_BINARY_REQ           50
#define CMD_FACTORY_RESET             51
#define CMD_SEND_PATH_DISCOVERY_REQ   52
#define CMD_SET_FLOOD_SCOPE_KEY       54   // v8+
#define CMD_SEND_CONTROL_DATA         55   // v8+
#define CMD_GET_STATS                 56   // v8+, second byte is stats type
#define CMD_SEND_ANON_REQ             57
#define CMD_SET_AUTOADD_CONFIG        58
#define CMD_GET_AUTOADD_CONFIG        59
#define CMD_GET_ALLOWED_REPEAT_FREQ   60
#define CMD_SET_PATH_HASH_MODE        61
#define CMD_SEND_CHANNEL_DATA         62
#define CMD_SET_DEFAULT_FLOOD_SCOPE   63
#define CMD_GET_DEFAULT_FLOOD_SCOPE   64
#define CMD_SEND_RAW_PACKET           65
#define CMD_RUN_CLI_COMMAND           66  // v14+
// our fork only (far from upstream's numbers): console replies straight to the app, see onCommandDataRecv
#define CMD_CAPTURE_CLI_REPLIES       120
#define CMD_GET_TELEMETRY_HISTORY     121   // our fork: [ring][field][start 2][max] -> RESP_CODE_TELEMETRY_HISTORY
#define CMD_OTA_REQUEST               122   // our fork: [LoRa OTA request from OTA_REQ_TYPE on] -> RESP_CODE_OTA_REPLY (DATA: none)
#define CMD_SEND_OTA_DATA             124   // our fork: [key prefix 6][LoRa OTA DATA request] -> no reply frame at all
// CMD_SEND_OTA_DATA built in: where LoRa OTA runs (nRF52, ESP32), not on boards with full flash (STM32); without it
// `tempradio caps` has no "data6" and the app sends 136-byte pieces with CMD_SEND_BINARY_REQ
#ifndef OTA_DATA_CMD
  #if !defined(NO_LORA_OTA) && (defined(NRF52_PLATFORM) || defined(ESP32))
    #define OTA_DATA_CMD 1
  #else
    #define OTA_DATA_CMD 0
  #endif
#endif
#define CMD_UI_FRAME                  123   // our fork: [data for the device's own interface] -> RESP_CODE_UI_FRAME

// Stats sub-types for CMD_GET_STATS
#define STATS_TYPE_CORE               0
#define STATS_TYPE_RADIO              1
#define STATS_TYPE_PACKETS             2

#define RESP_CODE_OK                  0
#define RESP_CODE_ERR                 1
#define RESP_CODE_CONTACTS_START      2  // first reply to CMD_GET_CONTACTS
#define RESP_CODE_CONTACT             3  // multiple of these (after CMD_GET_CONTACTS)
#define RESP_CODE_END_OF_CONTACTS     4  // last reply to CMD_GET_CONTACTS
#define RESP_CODE_SELF_INFO           5  // reply to CMD_APP_START
#define RESP_CODE_SENT                6  // reply to CMD_SEND_TXT_MSG
#define RESP_CODE_CONTACT_MSG_RECV    7  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CHANNEL_MSG_RECV    8  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CURR_TIME           9  // a reply to CMD_GET_DEVICE_TIME
#define RESP_CODE_NO_MORE_MESSAGES    10 // a reply to CMD_SYNC_NEXT_MESSAGE
#define RESP_CODE_EXPORT_CONTACT      11
#define RESP_CODE_BATT_AND_STORAGE    12 // a reply to a CMD_GET_BATT_AND_STORAGE
#define RESP_CODE_DEVICE_INFO         13 // a reply to CMD_DEVICE_QUERY
#define RESP_CODE_PRIVATE_KEY         14 // a reply to CMD_EXPORT_PRIVATE_KEY
#define RESP_CODE_DISABLED            15
#define RESP_CODE_CONTACT_MSG_RECV_V3 16 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_MSG_RECV_V3 17 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_INFO        18 // a reply to CMD_GET_CHANNEL
#define RESP_CODE_SIGN_START          19
#define RESP_CODE_SIGNATURE           20
#define RESP_CODE_CUSTOM_VARS         21
#define RESP_CODE_ADVERT_PATH         22
#define RESP_CODE_TUNING_PARAMS       23
#define RESP_CODE_STATS               24   // v8+, second byte is stats type
#define RESP_CODE_AUTOADD_CONFIG      25
#define RESP_ALLOWED_REPEAT_FREQ      26
#define RESP_CODE_CHANNEL_DATA_RECV   27
#define RESP_CODE_DEFAULT_FLOOD_SCOPE 28
#define RESP_CODE_CLI_REPLY           29  // v14+, a reply to CMD_RUN_CLI_COMMAND
#define RESP_CODE_TELEMETRY_HISTORY   0xC1  // our fork: the reply of TelemetryHistory::formatReply()
#define RESP_CODE_OTA_REPLY           0xC2  // our fork: [LoRa OTA reply], to CMD_OTA_REQUEST
#define RESP_CODE_UI_FRAME            0xC3  // our fork: [what the interface answers], to CMD_UI_FRAME

#define MAX_CHANNEL_DATA_LENGTH       (MAX_FRAME_SIZE - 9)

#define SEND_TIMEOUT_BASE_MILLIS        500
#define FLOOD_SEND_TIMEOUT_FACTOR       16.0f
#define DIRECT_SEND_PERHOP_FACTOR       6.0f
#define DIRECT_SEND_PERHOP_EXTRA_MILLIS 250
#define LAZY_CONTACTS_WRITE_DELAY       5000
#ifndef LAZY_ADVERT_WRITE_DELAY
  // a re-advert from a known contact only changes timestamps: rewriting the whole contacts file
  // (tens of KB) for each one wears out the flash, so these wait and are batched
  #define LAZY_ADVERT_WRITE_DELAY       (10 * 60 * 1000UL)
#endif

#define PUBLIC_GROUP_PSK                "izOH6cXN6mrJ5e26oRXNcg=="

// these are _pushed_ to client app at any time
#define PUSH_CODE_ADVERT                0x80
#define PUSH_CODE_PATH_UPDATED          0x81
#define PUSH_CODE_SEND_CONFIRMED        0x82
#define PUSH_CODE_MSG_WAITING           0x83
#define PUSH_CODE_RAW_DATA              0x84
#define PUSH_CODE_LOGIN_SUCCESS         0x85
#define PUSH_CODE_LOGIN_FAIL            0x86
#define PUSH_CODE_STATUS_RESPONSE       0x87
#define PUSH_CODE_LOG_RX_DATA           0x88
#define PUSH_CODE_TRACE_DATA            0x89
#define PUSH_CODE_NEW_ADVERT            0x8A
#define PUSH_CODE_TELEMETRY_RESPONSE    0x8B
#define PUSH_CODE_BINARY_RESPONSE       0x8C
#define PUSH_CODE_PATH_DISCOVERY_RESPONSE 0x8D
#define PUSH_CODE_CONTROL_DATA          0x8E   // v8+
#define PUSH_CODE_CONTACT_DELETED       0x8F // used to notify client app of deleted contact when overwriting oldest
#define PUSH_CODE_CONTACTS_FULL         0x90 // used to notify client app that contacts storage is full
#define PUSH_CODE_CLI_REPLY_CAPTURED    0xC0 // our fork: [code][sender prefix 6][timestamp 4][text]
#define PUSH_CODE_UI_FRAME              0xC4 // our fork: [data of the device's own interface] for the app

#define ERR_CODE_UNSUPPORTED_CMD        1
#define ERR_CODE_NOT_FOUND              2
#define ERR_CODE_TABLE_FULL             3
#define ERR_CODE_BAD_STATE              4
#define ERR_CODE_FILE_IO_ERROR          5
#define ERR_CODE_ILLEGAL_ARG            6

#define MAX_SIGN_DATA_LEN               (8 * 1024) // 8K

// Auto-add config bitmask
// Bit 0: If set, overwrite oldest non-favourite contact when contacts file is full
// Bits 1-4: these indicate which contact types to auto-add when manual_contact_mode = 0x01
#ifdef BACK_ADVERT
  #define BACK_ADVERT_AWAY_MILLIS  (10 * 60000UL)   // no repeater heard this long = away; also the advert limit
  #define BACK_BOOT_DELAY_MILLIS      30000         // the advert after start-up
  #define BACK_MAIL_WINDOW_MILLIS     60000         // a mailbox hands over within this after our advert
  #define BACK_MAIL_GAP_MILLIS        15000         // ... and its messages come this close together
#endif
#ifdef TELEMETRY_HISTORY
  #define HISTORY_FILE            "/tele_hist"
  #define HISTORY_SAVE_MILLIS     3600000UL         // flash wear: once an hour
#endif

#define AUTO_ADD_OVERWRITE_OLDEST (1 << 0)  // 0x01 - overwrite oldest non-favourite when full
#define AUTO_ADD_CHAT             (1 << 1)  // 0x02 - auto-add Chat (Companion) (ADV_TYPE_CHAT)
#define AUTO_ADD_REPEATER         (1 << 2)  // 0x04 - auto-add Repeater (ADV_TYPE_REPEATER)
#define AUTO_ADD_ROOM_SERVER      (1 << 3)  // 0x08 - auto-add Room Server (ADV_TYPE_ROOM)
#define AUTO_ADD_SENSOR           (1 << 4)  // 0x10 - auto-add Sensor (ADV_TYPE_SENSOR)

static int8_t clampRssiInt8(float rssi) {
  if (!(rssi >= -128.0f)) return -128;
  if (rssi > 127.0f) return 127;
  return (int8_t)rssi;
}

void MyMesh::writeOKFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_OK;
  _serial->writeFrame(buf, 1);
}
void MyMesh::writeErrFrame(uint8_t err_code) {
  uint8_t buf[2];
  buf[0] = RESP_CODE_ERR;
  buf[1] = err_code;
  _serial->writeFrame(buf, 2);
}

void MyMesh::writeDisabledFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_DISABLED;
  _serial->writeFrame(buf, 1);
}

void MyMesh::writeContactRespFrame(uint8_t code, const ContactInfo &contact) {
  int i = 0;
  out_frame[i++] = code;
  memcpy(&out_frame[i], contact.id.pub_key, PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  out_frame[i++] = contact.type;
  out_frame[i++] = contact.flags;
  out_frame[i++] = contact.out_path_len;
  memcpy(&out_frame[i], contact.out_path, MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  StrHelper::strzcpy((char *)&out_frame[i], contact.name, 32);
  i += 32;
  memcpy(&out_frame[i], &contact.last_advert_timestamp, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lat, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lon, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.lastmod, 4);
  i += 4;
  _serial->writeFrame(out_frame, i);
}

void MyMesh::updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len) {
  int i = 0;
  uint8_t code = frame[i++]; // eg. CMD_ADD_UPDATE_CONTACT
  memcpy(contact.id.pub_key, &frame[i], PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  contact.type = frame[i++];
  contact.flags = frame[i++];
  contact.out_path_len = frame[i++];
  if (contact.out_path_len != OUT_PATH_UNKNOWN && !mesh::Packet::isValidPathLen(contact.out_path_len)) {
    contact.out_path_len = OUT_PATH_UNKNOWN;   // bad encoding, fall back to flood
  }
  memcpy(contact.out_path, &frame[i], MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  memcpy(contact.name, &frame[i], 32);
  contact.name[sizeof(contact.name) - 1] = 0;   // the app is not trusted to NUL-terminate
  i += 32;
  memcpy(&contact.last_advert_timestamp, &frame[i], 4);
  i += 4;
  if (len >= i + 8) { // optional fields
    memcpy(&contact.gps_lat, &frame[i], 4);
    i += 4;
    memcpy(&contact.gps_lon, &frame[i], 4);
    i += 4;
    if (len >= i + 4) {
      memcpy(&last_mod, &frame[i], 4);
    }
  }
}

bool MyMesh::Frame::isChannelMsg() const {
  return buf[0] == RESP_CODE_CHANNEL_MSG_RECV || buf[0] == RESP_CODE_CHANNEL_MSG_RECV_V3 ||
         buf[0] == RESP_CODE_CHANNEL_DATA_RECV;
}

void MyMesh::addToOfflineQueue(const uint8_t frame[], int len) {
  if (len <= 0 || len > MAX_FRAME_SIZE) return;
  if (offline_queue_len >= OFFLINE_QUEUE_SIZE) {
    MESH_DEBUG_PRINTLN("WARN: offline_queue is full!");
    int pos = 0;
    while (pos < offline_queue_len) {
      if (offline_queue[pos].isChannelMsg()) {
        for (int i = pos; i < offline_queue_len - 1; i++) { // delete oldest channel msg from queue
          offline_queue[i] = offline_queue[i + 1];
        }
        MESH_DEBUG_PRINTLN("INFO: removed oldest channel message from queue.");
        offline_queue[offline_queue_len - 1].len = len;
        memcpy(offline_queue[offline_queue_len - 1].buf, frame, len);
        logOfflineAdd(pos);
        return;
      }
      pos++;
    }
    MESH_DEBUG_PRINTLN("INFO: no channel messages to remove from queue.");
  } else {
    offline_queue[offline_queue_len].len = len;
    memcpy(offline_queue[offline_queue_len].buf, frame, len);
    offline_queue_len++;
    logOfflineAdd(-1);
  }
}

int MyMesh::getFromOfflineQueue(uint8_t frame[]) {
  if (offline_queue_len > 0) {         // check offline queue
    size_t len = offline_queue[0].len; // take from top of queue
    memcpy(frame, offline_queue[0].buf, len);

    offline_queue_len--;
    for (int i = 0; i < offline_queue_len; i++) { // delete top item from queue
      offline_queue[i] = offline_queue[i + 1];
    }
    logOfflineTake();
    return len;
  }
  return 0; // queue is empty
}

float MyMesh::getAirtimeBudgetFactor() const {
  // on the LoRa OTA side channel (`tempradio`) the app keeps to the band's duty cycle itself (per hour): the
  // packets of an update go back to back instead of waiting as long again after each one
#if OTA_DATA_CMD
  if (temp_radio_until || _ui_side) return 0.0f;   // _ui_side: the device's own update of a repeater, it counts its hour too
#endif
  return _prefs.airtime_factor;
}

int MyMesh::getInterferenceThreshold() const {
  return _prefs.interference_threshold;
}
bool MyMesh::getCADEnabled() const {
  return _prefs.cad_enabled;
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

uint8_t MyMesh::getExtraAckTransmitCount() const {
  return _prefs.multi_acks;
}

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
  if (_serial->isConnected() && len + 3 <= MAX_FRAME_SIZE) {
    int i = 0;
    out_frame[i++] = PUSH_CODE_LOG_RX_DATA;
    out_frame[i++] = (int8_t)(snr * 4);
    out_frame[i++] = (uint8_t)clampRssiInt8(rssi);
    memcpy(&out_frame[i], raw, len);
    i += len;

    _serial->writeFrame(out_frame, i);
  }
}

bool MyMesh::isAutoAddEnabled() const {
  return (_prefs.manual_add_contacts & 1) == 0;
}

bool MyMesh::shouldAutoAddContactType(uint8_t contact_type) const {
  if ((_prefs.manual_add_contacts & 1) == 0) {
    return true;
  }

  uint8_t type_bit = 0;
  switch (contact_type) {
    case ADV_TYPE_CHAT:
      type_bit = AUTO_ADD_CHAT;
      break;
    case ADV_TYPE_REPEATER:
      type_bit = AUTO_ADD_REPEATER;
      break;
    case ADV_TYPE_ROOM:
      type_bit = AUTO_ADD_ROOM_SERVER;
      break;
    case ADV_TYPE_SENSOR:
      type_bit = AUTO_ADD_SENSOR;
      break;
    default:
      return false;  // Unknown type, don't auto-add
  }

  return (_prefs.autoadd_config & type_bit) != 0;
}

bool MyMesh::shouldOverwriteWhenFull() const {
  return (_prefs.autoadd_config & AUTO_ADD_OVERWRITE_OLDEST) != 0;
}

uint8_t MyMesh::getAutoAddMaxHops() const {
  return _prefs.autoadd_max_hops;
}

void MyMesh::onContactOverwrite(const uint8_t* pub_key) {
    _store->deleteBlobByKey(pub_key, PUB_KEY_SIZE); // delete from storage
  if (_serial && _serial->isConnected()) {
    out_frame[0] = PUSH_CODE_CONTACT_DELETED;
    memcpy(&out_frame[1], pub_key, PUB_KEY_SIZE);
    _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
  }
}

void MyMesh::onContactsFull() {
  if (_serial && _serial->isConnected()) {
    out_frame[0] = PUSH_CODE_CONTACTS_FULL;
    _serial->writeFrame(out_frame, 1);
  }
}

void MyMesh::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
  if (_serial->isConnected()) {
    if (is_new) {
      writeContactRespFrame(PUSH_CODE_NEW_ADVERT, contact);
    } else {
      out_frame[0] = PUSH_CODE_ADVERT;
      memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
      _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
    }
  }

  // add inbound-path to mem cache
  if (path && mesh::Packet::isValidPathLen(path_len)) {  // check path is valid
    AdvertPath* p = advert_paths;
    uint32_t oldest = 0xFFFFFFFF;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {   // check if already in table, otherwise evict oldest
      if (memcmp(advert_paths[i].pubkey_prefix, contact.id.pub_key, sizeof(AdvertPath::pubkey_prefix)) == 0) {
        p = &advert_paths[i];   // found
        break;
      }
      if (advert_paths[i].recv_timestamp < oldest) {
        oldest = advert_paths[i].recv_timestamp;
        p = &advert_paths[i];
      }
    }

    memcpy(p->pubkey_prefix, contact.id.pub_key, sizeof(p->pubkey_prefix));
    strcpy(p->name, contact.name);
    p->recv_timestamp = getRTCClock()->getCurrentTime();
    p->path_len = mesh::Packet::copyPath(p->path, path, path_len);
  }

  if (_listener) _listener->onDiscoveredContact(contact, is_new, path_len, path);

  // only schedule lazy write for contacts that are in contacts[]; never postpone a sooner write
  if (!is_new && dirty_contacts_expiry == 0) dirty_contacts_expiry = futureMillis(LAZY_ADVERT_WRITE_DELAY);
}

static int sort_by_recent(const void *a, const void *b) {
  return ((AdvertPath *) b)->recv_timestamp - ((AdvertPath *) a)->recv_timestamp;
}

int MyMesh::getRecentlyHeard(AdvertPath dest[], int max_num) {
  if (max_num > ADVERT_PATH_TABLE_SIZE) max_num = ADVERT_PATH_TABLE_SIZE;
  qsort(advert_paths, ADVERT_PATH_TABLE_SIZE, sizeof(advert_paths[0]), sort_by_recent);

  for (int i = 0; i < max_num; i++) {
    dest[i] = advert_paths[i];
  }
  return max_num;
}

void MyMesh::onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp,
                          const uint8_t* app_data, size_t app_data_len) {
#ifdef WITH_PACKET_FILTER
  // a blocked key: no contact added or updated, nothing for the app (a zero-hop advert did not pass the flood filter)
  if (_cfilter.isBlocked(id.pub_key)) return;
#endif
#ifdef CLOCK_FROM_ADVERT
  // No clock yet (no RTC, no phone since boot): take the time from signed adverts. One node with a
  // wrong clock must not set ours, so two adverts from different nodes have to agree within
  // CLOCK_ADVERT_AGREE seconds (after allowing for the time between them). The result is off by
  // the flood delay at most; the phone's time replaces it on the next sync.
  if (getRTCClock()->getCurrentTime() < CLOCK_VALID_EPOCH && timestamp >= CLOCK_VALID_EPOCH &&
      timestamp < CLOCK_MAX_EPOCH) {
    bool agreed = false;
    if (_clock_cand_ts != 0 && memcmp(_clock_cand_key, id.pub_key, sizeof(_clock_cand_key)) != 0) {
      uint32_t expect = _clock_cand_ts + (uint32_t)((millis() - _clock_cand_at) / 1000);
      uint32_t diff = timestamp > expect ? timestamp - expect : expect - timestamp;
      if (diff <= CLOCK_ADVERT_AGREE) {
        getRTCClock()->setCurrentTime(timestamp > expect ? timestamp : expect);   // both lag a little
        _clock_approx = true;
        _clock_cand_ts = 0;
        agreed = true;
      }
    }
    if (!agreed) {   // keep the newest advert as the one the next must agree with
      _clock_cand_ts = timestamp;
      _clock_cand_at = millis();
      memcpy(_clock_cand_key, id.pub_key, sizeof(_clock_cand_key));
    }
  }
#endif
  if (packet->getPathHashCount() == 0 && app_data_len > 0 && (app_data[0] & 0x0F) == ADV_TYPE_REPEATER) {
    noteNeighbour(id.pub_key[0], packet->_snr);
  }
#ifdef BACK_ADVERT
  // a repeater next to us again after a while (or the first since start-up): we are back in its range,
  // and its mailbox learns it from our advert (zero hop) and hands over what it kept for us
  if (packet->getPathHashCount() == 0 && app_data_len > 0 && (app_data[0] & 0x0F) == ADV_TYPE_REPEATER) {
    noteRepeaterHeard();
  }
#endif
  BaseChatMesh::onAdvertRecv(packet, id, timestamp, app_data, app_data_len);
}

#ifdef BACK_ADVERT
// A repeater next to us was heard: its own advert, or any flood packet it passed on (a hop in the path).
// After 10 minutes of hearing none, that is a return: one advert so its mailbox hands over. A repeater's
// advert alone comes only every hour; its traffic keeps a node that stays near it from saying "back" hourly.
void MyMesh::noteRepeaterHeard() {
  if (_back_repeater_heard == 0 || millis() - _back_repeater_heard > BACK_ADVERT_AWAY_MILLIS) sendBackAdvert();
  _back_repeater_heard = millis() ? millis() : 1;
}


bool MyMesh::sendBackAdvert() {
  if (radioOnSideChannel()) return false;   // OTA / temp radio / device side channel: not on the mesh now, later
  if (_back_advert_at && millis() - _back_advert_at < BACK_ADVERT_AWAY_MILLIS) return false;   // at most every 10 min
  if (!advert(false)) return false;   // transmit off (antenna not confirmed): tried again later
  _back_advert_at = millis() ? millis() : 1;
  _mail_window_until = futureMillis(BACK_MAIL_WINDOW_MILLIS);
  _mail_count = 0;
  return true;
}

void MyMesh::backAdvertLoop() {
  if (_back_boot_advert && millisHasNowPassed(_back_boot_advert)) {
    if (sendBackAdvert() || _back_advert_at) _back_boot_advert = 0;
    else _back_boot_advert = futureMillis(10000);   // waits for the antenna answer
  }
  if (_mail_window_until && millisHasNowPassed(_mail_window_until)) {
    _mail_window_until = 0;
    if (_mail_count > 0 && _listener) _listener->onMailboxDelivered(_mail_count);
    _mail_count = 0;
  }
}
#endif

void MyMesh::resetContactPath(ContactInfo& contact) {
  contact.out_path_len = OUT_PATH_UNKNOWN;
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

// a contact changed on the device (favourite, trusted): the connected app gets the whole contact again,
// as for a new advert, so its copy of the flags is not stale until the next sync
void MyMesh::pushContactToApp(const ContactInfo& contact) {
  if (_serial && _serial->isConnected()) writeContactRespFrame(PUSH_CODE_NEW_ADVERT, contact);
}

void MyMesh::setContactFav(ContactInfo& contact, bool fav) {
  contact.flags = (contact.flags & ~0x01) | (fav ? 0x01 : 0);
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  pushContactToApp(contact);
}

// trusted = all three telemetry bits; whether location goes out at all is the Location setting (default off)
void MyMesh::setContactTelemTrusted(ContactInfo& contact, bool trusted) {
  const uint8_t MASK = (TELEM_PERM_BASE | TELEM_PERM_LOCATION | TELEM_PERM_ENVIRONMENT) << 1;
  contact.flags = (contact.flags & ~MASK) | (trusted ? MASK : 0);
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  pushContactToApp(contact);
}

bool MyMesh::radioOnSideChannel() const {
#ifdef WITH_COMPANION_OTA
  if (lora_ota.isActive() || ota_commit_at) return true;
#endif
  return temp_radio_until != 0 || _ui_side || _deep_sleep;
}

int MyMesh::uiSendZeroHopRequest(const ContactInfo& contact, const uint8_t* data, uint8_t len, uint32_t& tag, uint32_t& est_timeout) {
  if (!_tx_allowed) return MSG_SEND_FAILED;
  ContactInfo c = contact;
  c.out_path_len = 0;
  return sendRequest(c, data, len, tag, est_timeout);
}

bool MyMesh::uiSideChannel(float freq, float bw, uint8_t sf, uint8_t cr) {
  if (temp_radio_until || _deep_sleep || !radio_driver.paramsSupported(freq, bw, sf, cr)) return false;
#ifdef WITH_COMPANION_OTA
  if (lora_ota.isActive() || ota_commit_at) return false;
#endif
  _ui_side = true;
  radio_driver.suspendRxDuty(true);
  radio_driver.setParams(freq, bw, sf, cr);
  if (SIDE_FSK && sf == 0 && !radio_driver.isFsk()) {   // the chip refused GFSK
    uiMeshChannel();
    return false;
  }
  return true;
}

void MyMesh::uiMeshChannel() {
  if (!_ui_side) return;
  _ui_side = false;
  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.suspendRxDuty(false);
}

bool MyMesh::uiPushToApp(const uint8_t* data, size_t len) {
  if (!_serial || !_serial->isConnected() || len + 1 > MAX_FRAME_SIZE) return false;
  uint8_t frame[MAX_FRAME_SIZE];   // not out_frame: onAppFrame() may be writing its answer there
  frame[0] = PUSH_CODE_UI_FRAME;
  memcpy(&frame[1], data, len);
  return _serial->writeFrame(frame, 1 + len) > 0;
}

void MyMesh::uiSetDefaultScope(const char* name) {
  memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));
  memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
  if (name && name[0]) {
    StrHelper::strzcpy(_prefs.default_scope_name, name, sizeof(_prefs.default_scope_name));
    uiScopeKey(_prefs.default_scope_name, _prefs.default_scope_key);   // of the name as it is kept
  }
  savePrefs();
}

void MyMesh::uiScopeKey(const char* name, uint8_t key[16]) {
  char tag[34];
  snprintf(tag, sizeof(tag), "#%s", name);
  TransportKeyStore temp;
  TransportKey k;
  temp.getAutoKeyFor(0, tag, k);
  memcpy(key, k.key, sizeof(k.key));
}

int MyMesh::uiSendRequest(const ContactInfo& contact, const uint8_t* data, uint8_t len, uint32_t& tag, uint32_t& est_timeout) {
  if (!_tx_allowed) return MSG_SEND_FAILED;
  return sendRequest(contact, data, len, tag, est_timeout);
}

int MyMesh::uiSendLogin(const ContactInfo& contact, const char* password, uint32_t& est_timeout) {
  if (!_tx_allowed) return MSG_SEND_FAILED;
  return sendLogin(contact, password, est_timeout);
}

int MyMesh::uiSendStatusReq(const ContactInfo& contact, uint32_t& tag, uint32_t& est_timeout) {
  if (!_tx_allowed) return MSG_SEND_FAILED;
  return sendRequest(contact, REQ_TYPE_GET_STATUS, tag, est_timeout);
}

int MyMesh::uiSendTelemetryReq(const ContactInfo& contact, uint32_t& tag, uint32_t& est_timeout) {
  if (!_tx_allowed) return MSG_SEND_FAILED;
  return sendRequest(contact, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
}

int MyMesh::uiSendCliCmd(const ContactInfo& contact, const char* cmd, uint32_t& est_timeout) {
  if (!_tx_allowed) return MSG_SEND_FAILED;
  return sendCommandData(contact, getRTCClock()->getCurrentTimeUnique(), 0, TXT_TYPE_CLI_DATA, cmd, est_timeout);
}

void MyMesh::expectAck(uint32_t ack, ContactInfo* contact) {
  expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis(); // add to circular table
  expected_ack_table[next_ack_idx].ack = ack;
  if (contact) {
    memcpy(expected_ack_table[next_ack_idx].pub_prefix, contact->id.pub_key, sizeof(expected_ack_table[next_ack_idx].pub_prefix));
    expected_ack_table[next_ack_idx].has_contact = true;
  } else {
    memset(expected_ack_table[next_ack_idx].pub_prefix, 0, sizeof(expected_ack_table[next_ack_idx].pub_prefix));
    expected_ack_table[next_ack_idx].has_contact = false;
  }
  next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
}

bool MyMesh::setRadioParams(float freq, float bw, uint8_t sf, uint8_t cr) {
  if (sf < 5 || sf > 12) return false;   // the normal settings are LoRa (sf 0 = GFSK is only for 'tempradio')
  if (!radio_driver.paramsSupported(freq, bw, sf, cr)) return false;
  // same rule as CMD_SET_RADIO_PARAMS: client repeat only on the frequencies that allow it
  if (_prefs.isRepeatEn() && !isValidClientRepeatFreq((uint32_t)(freq * 1000.0f + 0.5f))) return false;
  _prefs.freq = freq;
  _prefs.bw = bw;
  _prefs.sf = sf;
  _prefs.cr = cr;
  radio_driver.setParams(freq, bw, sf, cr);
  savePrefs();
  return true;
}

bool MyMesh::setRepeat(bool on) {
  if (on && !isValidClientRepeatFreq((uint32_t)(_prefs.freq * 1000.0f + 0.5f))) return false;
  _prefs.setRepeatEn(on);
  savePrefs();
  return true;
}

void MyMesh::setTxPower(int8_t dbm) {
  if (dbm < -9) dbm = -9;
  if (dbm > MAX_LORA_TX_POWER) dbm = MAX_LORA_TX_POWER;
  _prefs.tx_power_dbm = dbm;
  radio_driver.setTxPower(dbm);
  savePrefs();
}

void MyMesh::onContactPathUpdated(const ContactInfo &contact) {
  out_frame[0] = PUSH_CODE_PATH_UPDATED;
  memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
  _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE); // NOTE: app may not be connected

  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

ContactInfo*  MyMesh::processAck(const uint8_t *data) {
  if (_listener) {
    uint32_t ack_crc;
    memcpy(&ack_crc, data, 4);
    _listener->onACKRecv(ack_crc);
  }
  // see if matches any in a table
  for (int i = 0; i < EXPECTED_ACK_TABLE_SIZE; i++) {
    if (expected_ack_table[i].ack != 0 && memcmp(data, &expected_ack_table[i].ack, 4) == 0) { // got an ACK from recipient
      out_frame[0] = PUSH_CODE_SEND_CONFIRMED;
      memcpy(&out_frame[1], data, 4);
      uint32_t trip_time = _ms->getMillis() - expected_ack_table[i].msg_sent;
      memcpy(&out_frame[5], &trip_time, 4);
      _serial->writeFrame(out_frame, 9);

      // NOTE: the same ACK can be received multiple times!
      expected_ack_table[i].ack = 0; // clear expected hash, now that we have received ACK
      return expected_ack_table[i].has_contact
                 ? lookupContactByPubKey(expected_ack_table[i].pub_prefix, sizeof(expected_ack_table[i].pub_prefix))
                 : NULL;
    }
  }
  return checkConnectionsAck(data);
}

void MyMesh::queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt,
                          uint32_t sender_timestamp, const uint8_t *extra, int extra_len, const char *text) {
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV;
  }
  memcpy(&out_frame[i], from.id.pub_key, 6);
  i += 6; // just 6-byte prefix
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = txt_type;
  memcpy(&out_frame[i], &sender_timestamp, 4);
  i += 4;
  if (extra_len > 0) {
    memcpy(&out_frame[i], extra, extra_len);
    i += extra_len;
  }
  int tlen = strlen(text); // TODO: UTF-8 ??
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }

  if (_listener) {
#ifndef COMPANION_BASIC_LISTENER
    if (txt_type == TXT_TYPE_SIGNED_PLAIN && extra_len == 4 && from.type == ADV_TYPE_ROOM) _listener->onRoomPostRecv(pkt, from, extra, sender_timestamp, text);
    else
#endif
    _listener->onMessageRecv(pkt, from, txt_type, sender_timestamp, text);
    _listener->onQueueSizeChanged(offline_queue_len);
  }
}

bool MyMesh::filterRecvFloodPacket(mesh::Packet* packet) {
  // REVISIT: try to determine which Region (from transport_codes[1]) that Sender is indicating for replies/responses
  //    if unknown, fallback to finding Region from transport_codes[0], the 'scope' used by Sender
#ifdef WITH_PACKET_FILTER
  return cfilterFlood(packet);
#else
  return false;
#endif
}

bool MyMesh::allowPacketForward(const mesh::Packet* packet) {
  return _prefs.isRepeatEn() && !_ui_side && !temp_radio_until;   // nobody to repeat for on a side channel
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, _prefs.path_hash_mode + 1);
  }
}

void MyMesh::sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis) {
  // TODO: dynamic send_scope, depending on recipient and current 'home' Region
  if (send_unscoped) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);  // app has explicitly requested un-scoped
  } else {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));

    auto scope = send_scope.isNull() ? &default_scope : &send_scope;
    sendFloodScoped(*scope, pkt, delay_millis);
  }
}
void MyMesh::sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis) {
  TransportKey own = {};
  uint8_t how = 0;
#ifndef COMPANION_BASIC_LISTENER
  if (_listener && !send_unscoped && send_scope.isNull()) how = _listener->channelScope(channel, own.key);
#endif
  if (how == 1) {
    sendFloodScoped(own, pkt, delay_millis);
  } else if (how == 2 || send_unscoped) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);  // app has explicitly requested un-scoped
  } else {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));

    auto scope = send_scope.isNull() ? &default_scope : &send_scope;
    sendFloodScoped(*scope, pkt, delay_millis);
  }
}

bool MyMesh::isRepeatedMsg(const ContactInfo &from, uint32_t sender_timestamp) {
  for (int i = 0; i < RECENT_MSG_TABLE_SIZE; i++) {
    if (recent_msgs[i].timestamp == sender_timestamp && memcmp(recent_msgs[i].key, from.id.pub_key, 4) == 0) return true;
  }
  RecentMsg& r = recent_msgs[next_recent_msg];
  next_recent_msg = (next_recent_msg + 1) % RECENT_MSG_TABLE_SIZE;
  memcpy(r.key, from.id.pub_key, 4);
  r.timestamp = sender_timestamp;
  return false;
}

void MyMesh::onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const char *text) {
#ifdef WITH_PACKET_FILTER
  // a blocked contact: dropped here, the sender still gets its ACK (sent by the caller) so it learns nothing
  if (_cfilter.isBlocked(from.id.pub_key)) return;
#endif
  markConnectionActive(from); // in case this is from a server, and we have a connection
  // shown once; the sender still gets its ACK (sent by the caller)
  if (isRepeatedMsg(from, sender_timestamp)) return;
#ifdef BACK_ADVERT
  // after our advert, a direct message with no hop from someone not next to us is a mailbox handing over
  if (_mail_window_until && !millisHasNowPassed(_mail_window_until) && pkt->isRouteDirect() && pkt->getPathHashCount() == 0) {
    _mail_count++;
    _mail_window_until = futureMillis(BACK_MAIL_GAP_MILLIS);   // the next one comes within seconds
  }
#endif
  queueMessage(from, TXT_TYPE_PLAIN, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp, const char *text) {
#ifdef WITH_PACKET_FILTER
  if (_cfilter.isBlocked(from.id.pub_key)) return;
#endif
  markConnectionActive(from); // in case this is from a server, and we have a connection
  // an app reading a server's settings (a backup) asked for its console replies directly, so the
  // user's unread messages stay in the queue untouched
  if (cli_capture_until && millisHasNowPassed(cli_capture_until)) cli_capture_until = 0;
  if (cli_capture_until && _serial->isConnected()) {
    int tlen = strlen(text);
    if (tlen > MAX_FRAME_SIZE - 11) tlen = MAX_FRAME_SIZE - 11;
    out_frame[0] = PUSH_CODE_CLI_REPLY_CAPTURED;
    memcpy(&out_frame[1], from.id.pub_key, 6);
    memcpy(&out_frame[7], &sender_timestamp, 4);
    memcpy(&out_frame[11], text, tlen);
    _serial->writeFrame(out_frame, 11 + tlen);
    return;
  }
  queueMessage(from, TXT_TYPE_CLI_DATA, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onCLICommandRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                               const char *text, char* reply) {
#ifdef WITH_PACKET_FILTER
  if (_cfilter.isBlocked(from.id.pub_key)) return;   // no command, no reply
#endif
  markConnectionActive(from); // in case this is from a server, and we have a connection
  if (from.isRemoteCLIAllowed()) {
    if (!handleCommand(text, sender_timestamp, reply)) {
      strcat(reply, "Unknown command");   // reply may have cmd prefix from 'text'
    }
  } else {
    queueMessage(from, TXT_TYPE_CLI_COMMAND, pkt, sender_timestamp, NULL, 0, text);
  }
}

void MyMesh::onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                                 const uint8_t *sender_prefix, const char *text) {
#ifdef WITH_PACKET_FILTER
  if (_cfilter.isBlocked(from.id.pub_key)) return;
#endif
  markConnectionActive(from);
  // from.sync_since change needs to be persisted
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
  queueMessage(from, TXT_TYPE_SIGNED_PLAIN, pkt, sender_timestamp, sender_prefix, 4, text);
}

void MyMesh::onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                                  const char *text) {
#ifdef WITH_PACKET_FILTER
  if (cfilterHidden(pkt)) return;   // hidden by the filter: still repeated, not shown
  if (cfilterChannelMsg(channel, pkt, timestamp, text)) return;   // a zero-hop direct one: judged here
#endif
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV;
  }

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;

  out_frame[i++] = TXT_TYPE_PLAIN;
  memcpy(&out_frame[i], &timestamp, 4);
  i += 4;
  int tlen = strlen(text); // TODO: UTF-8 ??
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = MAX_FRAME_SIZE - i;
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
  if (_listener) {
    // Get the channel name from the channel index
    ChannelDetails channel_details;
    if (!getChannel(channel_idx, channel_details)) {
      strcpy(channel_details.name, "Unknown");
    }
    _listener->onChannelMessageRecv(pkt, channel_details, text);
    _listener->onQueueSizeChanged(offline_queue_len);
  }
}

void MyMesh::onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                               const uint8_t *data, size_t data_len) {
  if (data_len > MAX_CHANNEL_DATA_LENGTH) {
    MESH_DEBUG_PRINTLN("onChannelDataRecv: dropping payload_len=%d exceeds frame limit=%d",
                       (uint32_t)data_len, (uint32_t)MAX_CHANNEL_DATA_LENGTH);
    return;
  }

#ifdef WITH_PACKET_FILTER
  if (cfilterChannelData(channel)) return;   // a hidden channel: nothing for the app
#endif
  int i = 0;
  out_frame[i++] = RESP_CODE_CHANNEL_DATA_RECV;
  out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
  out_frame[i++] = 0; // reserved1
  out_frame[i++] = 0; // reserved2

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = (uint8_t)(data_type & 0xFF);
  out_frame[i++] = (uint8_t)(data_type >> 8);
  out_frame[i++] = (uint8_t)data_len;

  int copy_len = (int)data_len;
  if (copy_len > 0) {
    memcpy(&out_frame[i], data, copy_len);
    i += copy_len;
  }
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
  if (_listener) {
    _listener->onChannelDataRecv(pkt, channel, data_type, data, data_len);
    _listener->onQueueSizeChanged(offline_queue_len);
  }
}

uint8_t MyMesh::onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                                 uint8_t len, uint8_t *reply) {
#ifdef WITH_PACKET_FILTER
  if (_cfilter.isBlocked(contact.id.pub_key)) return 0;   // a blocked contact: no telemetry, no answer
#endif
  if (len < 1) return 0;
  if (data[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    uint8_t permissions = 0;
    uint8_t cp = contact.flags >> 1; // LSB used as 'favourite' bit (so only use upper bits)

    if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_ALL) {
      permissions = TELEM_PERM_BASE;
    } else if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_FLAGS) {
      permissions = cp & TELEM_PERM_BASE;
    }

    if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_LOCATION;
    } else if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_LOCATION;
    }

    if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_ENVIRONMENT;
    } else if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_ENVIRONMENT;
    }

    uint8_t perm_mask = len >= 2 ? ~(data[1]) : 0xFF;    // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions
    permissions &= perm_mask;

    if (permissions & TELEM_PERM_BASE) { // only respond if base permission bit is set
      telemetry.reset();
      telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      // query other sensors -- target specific
      sensors.querySensors(permissions, telemetry);

      float temperature = board.getMCUTemperature();
      if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
        telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
      }

      memcpy(reply, &sender_timestamp,
             4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

      uint8_t tlen = telemetry.getSize();
      memcpy(&reply[4], telemetry.getBuffer(), tlen);
      return 4 + tlen;
    }
  } else if (_listener) {
    return _listener->onUnhandledRequest(contact, sender_timestamp, data, len, reply);
  }
  return 0; // unknown
}

void MyMesh::onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) {
  // largest header below is 8 bytes (status response) + (len - 4) payload bytes; a max-size
  // decrypted response (176 bytes, incl. zero padding) would otherwise run past out_frame
  if (len > MAX_FRAME_SIZE - 4) len = MAX_FRAME_SIZE - 4;
  if (len < 4) return;   // not even a tag
  uint32_t tag;
  memcpy(&tag, data, 4);

  if (pending_login && memcmp(&pending_login, contact.id.pub_key, 4) == 0) { // check for login response
    // yes, is response to pending sendLogin()
    pending_login = 0;

    int i = 0;
    if (len >= 6 && memcmp(&data[4], "OK", 2) == 0) { // legacy Repeater login OK response
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = 0; // legacy: is_admin = false
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6;                                     // pub_key_prefix
    } else if (len >= 13 && data[4] == RESP_SERVER_LOGIN_OK) { // new login response (to FIRMWARE_VER_LEVEL)
      uint16_t keep_alive_secs = ((uint16_t)data[5]) * 16;
      if (keep_alive_secs > 0) {
        startConnection(contact, keep_alive_secs);
      }
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = data[6]; // permissions (eg. is_admin)
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
      memcpy(&out_frame[i], &tag, 4);
      i += 4; // NEW: include server timestamp
      out_frame[i++] = data[7]; // NEW (v7): ACL permissions
      out_frame[i++] = data[12]; // FIRMWARE_VER_LEVEL
    } else {
      out_frame[i++] = PUSH_CODE_LOGIN_FAIL;
      out_frame[i++] = 0; // reserved
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
    }
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && // check for status response
             pending_status &&
             memcmp(&pending_status, contact.id.pub_key, 4) == 0 // legacy matching scheme
                                                                 // FUTURE: tag == pending_status
  ) {
    pending_status = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_STATUS_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && pending_telemetry != 0 && tag == pending_telemetry) {  // check for matching response tag
    pending_telemetry = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && pending_req != 0 && tag == pending_req) {  // check for matching response tag
    pending_req = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], &tag, 4);   // app needs to match this to RESP_CODE_SENT.tag
    i += 4;
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else {
    bool handled;
    if (_listener && len > 4) {
      handled = _listener->onUnhandledResponse(contact, tag, &data[4], len - 4);
    } else {
      handled = false;
    }
    if (!handled) {   // let the app know about unknown/unhandled responses (eg. push telemetry packets)
      int i = 0;
      out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
      out_frame[i++] = 0; // reserved
      memcpy(&out_frame[i], data, len);
      i += len;
      _serial->writeFrame(out_frame, i);
    }
  }
}

bool MyMesh::onContactPathRecv(ContactInfo& contact, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) {
  if (extra_type == PAYLOAD_TYPE_RESPONSE && extra_len > 4) {
    uint32_t tag;
    memcpy(&tag, extra, 4);

    if (pending_discovery != 0 && tag == pending_discovery) {  // check for matching response tag)
      pending_discovery = 0;

      if (!mesh::Packet::isValidPathLen(in_path_len) || !mesh::Packet::isValidPathLen(out_path_len)) {
        MESH_DEBUG_PRINTLN("onContactPathRecv, invalid path sizes: %d, %d", in_path_len, out_path_len);
      } else {
        int i = 0;
        out_frame[i++] = PUSH_CODE_PATH_DISCOVERY_RESPONSE;
        out_frame[i++] = 0; // reserved
        memcpy(&out_frame[i], contact.id.pub_key, 6);
        i += 6; // pub_key_prefix
        out_frame[i++] = out_path_len;
        i += mesh::Packet::writePath(&out_frame[i], out_path, out_path_len);
        out_frame[i++] = in_path_len;
        i += mesh::Packet::writePath(&out_frame[i], in_path, in_path_len);
        // NOTE: telemetry data in 'extra' is discarded at present

        _serial->writeFrame(out_frame, i);
      }
      return false;  // DON'T send reciprocal path!
    }
  }
  // let base class handle received path and data
  return BaseChatMesh::onContactPathRecv(contact, in_path, in_path_len, out_path, out_path_len, extra_type, extra, extra_len);
}

void MyMesh::onControlDataRecv(mesh::Packet *packet) {
#ifdef WITH_PACKET_FILTER
  // a discovery answer of a blocked node: neither the app nor the UI hears of it
  if (packet->payload_len >= 14 && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP &&
      _cfilter.isPrefixBlocked(&packet->payload[6], 8)) return;
#endif
  if (packet->payload_len + 4 > MAX_FRAME_SIZE) {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_CONTROL_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (uint8_t)clampRssiInt8(_radio->getLastRSSI());
  out_frame[i++] = packet->path_len;
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), data received while app offline");
  }

  if (_listener) _listener->onControlDataRecv(packet);
}

void MyMesh::onRawDataRecv(mesh::Packet *packet) {
  if (packet->payload_len + 4 > MAX_FRAME_SIZE) {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_RAW_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (uint8_t)clampRssiInt8(_radio->getLastRSSI());
  out_frame[i++] = 0xFF; // reserved (possibly path_len in future)
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), data received while app offline");
  }
  if (_listener) {
    _listener->onRawDataRecv(packet);
  }
}

void MyMesh::onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                         const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) {
  uint8_t path_sz = flags & 0x03;  // NEW v1.11+
  if (12 + path_len + (path_len >> path_sz) + 1 > MAX_FRAME_SIZE) {
    MESH_DEBUG_PRINTLN("onTraceRecv(), path_len is too long: %d", (uint32_t)path_len);
    return;
  }
  // the answer to a trace `diagnose full` sent: for it, not for the app
#ifndef NO_DIAGNOSE
  if (path_len == 1 && path_sz == 0 && diag.onTraceResult(tag, (int8_t)path_snrs[0], (int8_t)(packet->getSNR() * 4))) return;
#endif
  // a trace to a repeater next to us (ours, the UI's or the app's): a signal reading. A longer one that
  // comes back the way it went (the app's out + repeater + reversed path) measures the first hop too:
  // that node heard us at the first SNR, and we heard it at the final one.
  int hops = path_len >> path_sz, hsz = 1 << path_sz;
  bool via_first = hops >= 3 && (hops & 1) && memcmp(path_hashes, &path_hashes[(hops - 1) * hsz], hsz) == 0;
  // only an answer to a trace this node sent: another companion's trace to the same repeater ends
  // with an empty path too, and every node in range hears it (its first SNR is how THEY were heard)
  if ((hops == 1 || via_first) && isOwnTrace(tag)) {
    _sig_out4 = (int8_t)path_snrs[0];
    _sig_in4 = (int8_t)(packet->getSNR() * 4);
    _sig_known = true;
    _sig_at = millis() ? millis() : 1;
    _sig_sent_at = _sig_at;   // a reading just came: the next own trace waits a full interval
    _sig_retry_at = 0;
    _sig_fails = 0;
    noteNeighbour(path_hashes[0], _sig_in4);   // e.g. a repeater the app logged in to, heard only direct
  }
  if (_sig_waiting && tag == _sig_tag) {   // our own: not for the app
    _sig_waiting = false;
    if (_listener) _listener->onTraceRecv(packet, tag, auth_code, flags, path_snrs, path_hashes, path_len);  // redraw the bars
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_TRACE_DATA;
  out_frame[i++] = 0; // reserved
  out_frame[i++] = path_len;
  out_frame[i++] = flags;
  memcpy(&out_frame[i], &tag, 4);
  i += 4;
  memcpy(&out_frame[i], &auth_code, 4);
  i += 4;
  memcpy(&out_frame[i], path_hashes, path_len);
  i += path_len;

  memcpy(&out_frame[i], path_snrs, path_len >> path_sz);
  i += path_len >> path_sz;
  out_frame[i++] = (int8_t)(packet->getSNR() * 4); // extra/final SNR (to this node)

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onTraceRecv(), data received while app offline");
  }
  if (_listener) {
    _listener->onTraceRecv(packet, tag, auth_code, flags, path_snrs, path_hashes, path_len);
  }
}

uint32_t MyMesh::calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const {
  return SEND_TIMEOUT_BASE_MILLIS + (FLOOD_SEND_TIMEOUT_FACTOR * pkt_airtime_millis);
}
uint32_t MyMesh::calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const {
  uint8_t path_hash_count = path_len & 63;
  return SEND_TIMEOUT_BASE_MILLIS +
         ((pkt_airtime_millis * DIRECT_SEND_PERHOP_FACTOR + DIRECT_SEND_PERHOP_EXTRA_MILLIS) *
          (path_hash_count + 1));
}

void MyMesh::onSendTimeout() {}

bool MyMesh::setChannelAndSave(int idx, const ChannelDetails& ch) {
  if (!setChannel(idx, ch)) return false;
  saveChannels();
  return true;
}

void MyMesh::logRx(mesh::Packet* packet, int len, float score) {
  if (_listener) _listener->onPacketLogged(packet, false, clampRssiInt8(_radio->getLastRSSI()), packet->_snr);
  if (packet->isRouteFlood() && packet->getPathHashCount() > 0) {
    // the last hop of a flood packet is the repeater that passed it on to us
    noteNeighbour(packet->path[(packet->getPathHashCount() - 1) * packet->getPathHashSize()], packet->_snr);
#ifdef BACK_ADVERT
    noteRepeaterHeard();
#endif
  }
}

void MyMesh::logTx(mesh::Packet* packet, int len) {
  if (_listener) _listener->onPacketLogged(packet, true, 0, 0);
}

void MyMesh::noteNeighbour(uint8_t hash, int8_t snr4) {
  int slot = 0;
  for (int i = 0; i < NEIGHBOURS_MAX; i++) {
    if (_nbr[i].heard && _nbr[i].hash == hash) { slot = i; break; }
    if (_nbr[slot].heard && (!_nbr[i].heard || millis() - _nbr[i].heard > millis() - _nbr[slot].heard)) slot = i;   // empty, else oldest
  }
  _nbr[slot].hash = hash;
  _nbr[slot].snr4 = snr4;
  _nbr[slot].heard = millis() ? millis() : 1;
}

bool MyMesh::bestNeighbour(uint8_t& hash, unsigned long max_age_ms) const {
  int best = -1;
  for (int i = 0; i < NEIGHBOURS_MAX; i++) {
    if (!_nbr[i].heard || millis() - _nbr[i].heard > max_age_ms) continue;
    if (best < 0 || _nbr[i].snr4 > _nbr[best].snr4) best = i;
  }
  if (best < 0) return false;
  hash = _nbr[best].hash;
  return true;
}

#define SIG_STALE_MILLIS     (30 * 60 * 1000UL)   // older: the bars show empty
#define SIG_NEIGHBOUR_MILLIS (30 * 60 * 1000UL)   // a repeater heard directly in this time can be asked
#define SIG_FIRST_MILLIS     60000UL              // the first trace, a minute after start-up
#define SIG_RETRY_MILLIS     (2 * 60000UL)        // after a trace without an answer
#define SIG_MIN_WAIT_MILLIS  4000UL
static const uint8_t SIG_MINUTES[] = { 15, 5, 30, 0 };   // prefs ui_sig: 0 (default) = 15 min, 3 = off
static const uint8_t PS1_HOURS[] = { 1, 2, 4, 0 };       // prefs ui_ps1: 0 (default) = 1 h, 3 = off
static const uint8_t PS2_HOURS[] = { 6, 12, 24, 0 };     // prefs ui_ps2: 0 = 6 h, 3 = off (default)

bool MyMesh::signalReading(int8_t& out4, int8_t& in4) const {
  out4 = _sig_out4;
  in4 = _sig_in4;
  return _sig_known && millis() - _sig_at < SIG_STALE_MILLIS;
}

bool MyMesh::signalShown() const {
#ifdef DISPLAY_CLASS   // only devices with a screen show (and measure) it
  return _has_screen && SIG_MINUTES[_prefs.ui_sig % 4] != 0 && _tx_allowed;
#else
  return false;
#endif
}

// every few minutes (ui_sig) one trace; none in power save, with transmit off, or with no repeater
// heard directly. No answer: that repeater is forgotten and the next one is asked after 2 min; two
// misses in a row drop the reading.
void MyMesh::signalLoop() {
  unsigned long every = SIG_MINUTES[_prefs.ui_sig % 4] * 60000UL;
  if (_sig_waiting && millisHasNowPassed(_sig_deadline)) {
    _sig_waiting = false;
    if (radioOnSideChannel()) return;   // no answer because the radio left the mesh: the neighbour is not gone
    if (++_sig_fails >= 2) _sig_known = false;
    forgetNeighbour(_sig_hash);
  }
  if (_sig_waiting || !signalShown() || powerEconomy() || radioOnSideChannel()) return;   // _deep_sleep is in it
  if (_sig_retry_at) {
    if (!millisHasNowPassed(_sig_retry_at)) return;
  } else {
    unsigned long gap = _sig_sent_at == 0 ? SIG_FIRST_MILLIS : (_sig_fails == 1 ? SIG_RETRY_MILLIS : every);
    if (millis() - _sig_sent_at < gap) return;
  }
  uint8_t hash;
  if (!bestNeighbour(hash, SIG_NEIGHBOUR_MILLIS)) return;   // checked again on the next loop
  uint32_t timeout = 0;
  _sig_hash = hash;
  if (!sendTrace(&hash, 1, _sig_tag, timeout)) {   // no packet free now: again in a minute, not a full interval
    _sig_retry_at = futureMillis(SIG_FIRST_MILLIS);
    return;
  }
  _sig_retry_at = 0;
  _sig_sent_at = millis() ? millis() : 1;
  _sig_deadline = futureMillis((timeout < SIG_MIN_WAIT_MILLIS ? SIG_MIN_WAIT_MILLIS : timeout) + 2000);
  _sig_waiting = true;
}

static bool idleFor(unsigned long last, uint8_t hours) {
  return hours != 0 && millis() - last >= hours * 3600000UL;
}

bool MyMesh::powerEconomy() const {
  return idleFor(_last_activity, PS1_HOURS[_prefs.ui_ps1 % 4]);
}

bool MyMesh::deepSleepDue() const {
  return !radioOnSideChannel() && idleFor(_last_activity, PS2_HOURS[_prefs.ui_ps2 % 4]);
}

void MyMesh::setDeepSleep(bool on) {
#ifndef NO_DIAGNOSE
  if (on) diag.stop();   // the radio is off: no test is under way when it comes back
#endif
  _deep_sleep = on;
  _wake_requested = false;
  if (!on) {
    noteUserActivity();
    _sig_waiting = false;
    _sig_sent_at = _sig_retry_at = 0;   // a fresh reading as soon as a repeater is heard again
  }
}

// a button (the UI's last input), a connected app or external power counts as use
void MyMesh::pollUserActivity() {
  unsigned long t = _listener ? _listener->lastUserInput() : 0;
  if (t != _seen_input) { _seen_input = t; noteUserActivity(); }
  if (!_deep_sleep && ((_serial && _serial->isConnected()) || board.isExternalPowered())) noteUserActivity();
}

bool MyMesh::wakeRequested() const {
  return _deep_sleep && (_wake_requested || board.isExternalPowered());
}

bool MyMesh::isOwnTrace(uint32_t tag) const {
  if (tag == 0) return false;   // empty slots
  for (int i = 0; i < 4; i++) if (_own_tags[i] == tag) return true;
  return false;
}

void MyMesh::forgetNeighbour(uint8_t hash) {
  for (int i = 0; i < NEIGHBOURS_MAX; i++) if (_nbr[i].hash == hash) _nbr[i].heard = 0;
}

bool MyMesh::sendTrace(const uint8_t* hashes, uint8_t n, uint32_t& tag, uint32_t& est_timeout) {
  if (!_tx_allowed || n == 0 || n > MAX_PATH_SIZE) return false;
  getRNG()->random((uint8_t*)&tag, sizeof(tag));
  auto pkt = createTrace(tag, 0, 0);   // flags 0: 1-byte path hashes
  if (pkt == NULL) return false;
  noteOwnTrace(tag);
  sendDirect(pkt, hashes, n);
  uint32_t t = _radio->getEstAirtimeFor(pkt->payload_len + 2);
  est_timeout = calcDirectTimeoutMillisFor(t, n > 63 ? 63 : n);
  return true;
}

bool MyMesh::sendNodeDiscover(uint32_t& tag) {
  if (!_tx_allowed) return false;
  getRNG()->random((uint8_t*)&tag, sizeof(tag));
  uint8_t data[6];
  data[0] = CTL_TYPE_NODE_DISCOVER_REQ | 1;   // answers carry an 8-byte key prefix
  data[1] = 1 << ADV_TYPE_REPEATER;
  memcpy(&data[2], &tag, 4);
  auto pkt = createControlData(data, sizeof(data));
  if (pkt == NULL) return false;
  sendZeroHop(pkt);
  return true;
}

MyMesh::MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store)
    : BaseChatMesh(radio, *new ArduinoMillis(), rng, rtc, *new StaticPoolPacketManager(16), tables),
      _serial(NULL), telemetry(MAX_PACKET_PAYLOAD - 4), _store(&store), _listener(NULL), _iter(0) {
  _iter_started = false;
  _cli_rescue = false;
  _clock_approx = false;
#ifndef NO_PHONE_LOCATION
  _phone_valid = false;
  _phone_lat = _phone_lon = 0;
  _phone_at = 0;
  _phone_state = PHONE_LOC_NONE;
  _phone_writes = 0;
  _phone_saved_at = 0;
  _phone_status_at = 0;
#endif
  _clock_cand_ts = 0;
  _clock_cand_at = 0;
  _offline_taken = 0;
  _offline_flush_at = 0;
  memset(_clock_cand_key, 0, sizeof(_clock_cand_key));
#ifdef UI_ASK_ANTENNA
  _tx_allowed = false;   // the UI asks whether an antenna is fitted before the first transmit
#else
  _tx_allowed = true;
#endif
  cli_command[0] = 0;
  offline_queue_len = 0;
  memset(recent_msgs, 0, sizeof(recent_msgs));
  next_recent_msg = 0;
  app_target_ver = 0;
  cli_capture_until = 0;
  clearPendingReqs();
  memset(expected_ack_table, 0, sizeof(expected_ack_table));
  next_ack_idx = 0;
  sign_data = NULL;
  sign_data_len = 0;
  dirty_contacts_expiry = 0;
  temp_radio_until = 0;
#ifdef WITH_COMPANION_OTA
  ota_commit_at = 0;
  ota_ident[0] = 0;
#endif
  memset(advert_paths, 0, sizeof(advert_paths));
  memset(send_scope.key, 0, sizeof(send_scope.key));
  send_unscoped = false;
  memset(_nbr, 0, sizeof(_nbr));
  _sig_out4 = _sig_in4 = 0;
  _sig_known = _sig_waiting = false;
  _sig_at = _sig_sent_at = _sig_deadline = _sig_retry_at = 0;
  _sig_tag = 0;
  memset(_own_tags, 0, sizeof(_own_tags));
  _own_tag_i = 0;
  _sig_hash = _sig_fails = 0;
  _last_activity = _seen_input = 0;
  _deep_sleep = _wake_requested = false;
#ifdef BACK_ADVERT
  _back_repeater_heard = _back_advert_at = _mail_window_until = 0;
  _back_boot_advert = BACK_BOOT_DELAY_MILLIS;   // millis() is about 0 here
  _mail_count = 0;
#endif
#ifdef TELEMETRY_HISTORY
  _history_next = _history_save_at = 0;
  _history_rx = _history_tx = _history_air = 0;
#endif

  // defaults
  _prefs.airtime_factor = 1.0;
  _prefs.tx_delay_factor = 0.5f;
  _prefs.direct_tx_delay_factor = 0.2f;
  strcpy(_prefs.node_name, "NONAME");
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.gps_enabled = 0;       // GPS disabled by default
  _prefs.gps_interval = 0;      // No automatic GPS updates by default
  _prefs.radio_fem_rxgain = 1;
#ifdef RADIO_FEM_TXGAIN
  _prefs.radio_fem_txgain = RADIO_FEM_TXGAIN;   // board-specific default for PA
#else
  _prefs.radio_fem_txgain = 0;
#endif
  //_prefs.rx_delay_base = 10.0f;  enable once new algo fixed
  _prefs.setRepeatEn(false);
#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default
#endif
#elif defined(RX_BOOSTED_GAIN)
  _prefs.rx_boosted_gain = RX_BOOSTED_GAIN ? 1 : 0; // other radios: keep the variant default (upstream PR #3864)
#elif defined(LR2021_RX_BOOSTED_GAIN)
  _prefs.rx_boosted_gain = LR2021_RX_BOOSTED_GAIN ? 1 : 0;
#endif
}

void MyMesh::begin() {
  BaseChatMesh::begin();
#ifdef OFFLINE_QUEUE_PSRAM
  if (!offline_queue) offline_queue = (Frame*)ps_calloc(OFFLINE_QUEUE_SIZE, sizeof(Frame));
  if (!offline_queue) offline_queue = (Frame*)calloc(OFFLINE_QUEUE_SIZE, sizeof(Frame));
#endif

  if (!_store->loadMainIdentity(self_id)) {
    self_id = radio_new_identity(); // create new random identity
    int count = 0;
    while (count < 10 && (self_id.pub_key[0] == 0x00 || self_id.pub_key[0] == 0xFF)) { // reserved id hashes
      self_id = radio_new_identity();
      count++;
    }
    _store->saveMainIdentity(self_id);
  }

// if name is provided as a build flag, use that as default node name instead
#ifdef ADVERT_NAME
  StrHelper::strzcpy(_prefs.node_name, ADVERT_NAME, sizeof(_prefs.node_name));
#else
  // use hex of first 4 bytes of identity public key as default node name
  char pub_key_hex[10];
  mesh::Utils::toHex(pub_key_hex, self_id.pub_key, 4);
  strcpy(_prefs.node_name, pub_key_hex);
#endif

  // if build provides default-scope, init with that
#ifdef DEFAULT_FLOOD_SCOPE_NAME
  StrHelper::strzcpy(_prefs.default_scope_name, DEFAULT_FLOOD_SCOPE_NAME, sizeof(_prefs.default_scope_name));
  {
    TransportKeyStore temp;
    TransportKey key;
    temp.getAutoKeyFor(0, "#" DEFAULT_FLOOD_SCOPE_NAME, key);
    memcpy(_prefs.default_scope_key, key.key, sizeof(key.key));
  }
#endif

  // load persisted prefs
  _store->loadPrefs(_prefs);
#ifdef WITH_COMPANION_OTA
  otaInit();
#endif
  sensors.node_lat = _prefs.node_lat;
  sensors.node_lon = _prefs.node_lon;

  // sanitise bad pref values (replace NaN before constrain, since constrain passes NaN through)
  if (!isFiniteFloat(_prefs.rx_delay_base)) _prefs.rx_delay_base = 0.0f;
  if (!isFiniteFloat(_prefs.tx_delay_factor)) _prefs.tx_delay_factor = 0.5f;
  if (!isFiniteFloat(_prefs.direct_tx_delay_factor)) _prefs.direct_tx_delay_factor = 0.2f;
  if (!isFiniteFloat(_prefs.airtime_factor)) _prefs.airtime_factor = 1.0f;
  if (!isFiniteFloat(_prefs.freq)) _prefs.freq = LORA_FREQ;
  if (!isFiniteFloat(_prefs.bw)) _prefs.bw = LORA_BW;
  if (!isFiniteFloat(_prefs.adc_multiplier)) _prefs.adc_multiplier = 0.0f;
  if (!isFiniteFloat(_prefs.tz_offset)) _prefs.tz_offset = 0.0f;
  _prefs.rx_delay_base = constrain(_prefs.rx_delay_base, 0, 20.0f);
  _prefs.tx_delay_factor = constrain(_prefs.tx_delay_factor, 0, 2.0f);
  _prefs.direct_tx_delay_factor = constrain(_prefs.direct_tx_delay_factor, 0, 2.0f);
  _prefs.airtime_factor = constrain(_prefs.airtime_factor, 0, 99.0f);
  _prefs.freq = constrain(_prefs.freq, 150.0f, 2500.0f);
  _prefs.bw = constrain(_prefs.bw, 7.8f, 500.0f);
  _prefs.sf = constrain(_prefs.sf, 5, 12);
  _prefs.cr = constrain(_prefs.cr, 5, 8);
  _prefs.tx_power_dbm = constrain(_prefs.tx_power_dbm, -9, MAX_LORA_TX_POWER);
  _prefs.gps_enabled = constrain(_prefs.gps_enabled, 0, 1);  // Ensure boolean 0 or 1
  _prefs.gps_interval = constrain(_prefs.gps_interval, 0, 86400);  // Max 24 hours
  if (_prefs.path_hash_mode > 2) _prefs.path_hash_mode = 0;   // sendFlood() accepts hash sizes 1..3
  if (_prefs.tz_offset == 0 && _prefs.ui_tz != 0) { _prefs.tz_offset = _prefs.ui_tz; _prefs.ui_tz = 0; }   // older encoder UI setting
  if (_prefs.ui_bright_lvl == 0 || _prefs.ui_bright_lvl > 13) {   // older 3-step encoder UI brightness: high/medium/low
    static const uint8_t OLD_BRIGHT[] = { 13, 10, 6 };
    _prefs.ui_bright_lvl = OLD_BRIGHT[_prefs.ui_bright % 3];
  }
  _prefs.adc_multiplier = constrain(_prefs.adc_multiplier, 0.0f, 10.0f);
  if (!board.setAdcMultiplier(_prefs.adc_multiplier)) _prefs.adc_multiplier = 0.0f;

  if (_prefs.ble_pin != 0 && (_prefs.ble_pin < 100000 || _prefs.ble_pin > 999999)) _prefs.ble_pin = 0;   // unusable stored PIN
  _active_ble_pin = _prefs.ble_pin;

  resetContacts();
  _store->loadContacts(this);
  bootstrapRTCfromContacts();
  addChannel("Public", PUBLIC_GROUP_PSK); // pre-configure public channel
  _store->loadChannels(this);
  loadOfflineQueue();   // messages the app had not fetched before the last power off or reset
#ifdef WITH_PACKET_FILTER
  loadCFilter();
#endif
#ifdef TELEMETRY_HISTORY
  loadHistory();
  _history_next = futureMillis(TH_DAY_MINS * 60000UL);
  _history_save_at = futureMillis(HISTORY_SAVE_MILLIS);
#endif

  if (!radio_driver.paramsSupported(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr)) {
    // stored settings this chip cannot use: start on the build defaults rather than half-applied ones
    _prefs.freq = LORA_FREQ;
    _prefs.bw = LORA_BW;
    _prefs.sf = LORA_SF;
    _prefs.cr = LORA_CR;
  }
  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);
  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);
  if (_prefs.rx_powersave > RXPS_LEVEL_MAX || !radio_driver.setRxPowerSave(_prefs.rx_powersave)) {
    _prefs.rx_powersave = 0;   // a level this radio cannot do (e.g. prefs carried over to another board): off
  }

  board.attachDynamicPrefs(_prefs.getCustom());

  MESH_DEBUG_PRINTLN("RX Boosted Gain Mode: %s",
                     radio_driver.getRxBoostedGainMode() ? "Enabled" : "Disabled");
}

const char *MyMesh::getNodeName() {
  return _prefs.node_name;
}
NodePrefs *MyMesh::getNodePrefs() {
  return &_prefs;
}
uint32_t MyMesh::getBLEPin() {
  return _active_ble_pin;
}
void MyMesh::setBLEPin(uint32_t active_pin) {
  _active_ble_pin = active_pin;
}

struct FreqRange {
  uint32_t lower_freq, upper_freq;
};

static FreqRange repeat_freq_ranges[] = {
  #ifdef ALLOWED_REPEAT_FREQ_RANGE
  ALLOWED_REPEAT_FREQ_RANGE
  #else
  { 433000, 433000 },
  { 869495, 869495 },
  { 918000, 918000 }
  #endif
};

bool MyMesh::isValidClientRepeatFreq(uint32_t f) const {
  for (int i = 0; i < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]); i++) {
    auto r = &repeat_freq_ranges[i];
    if (f >= r->lower_freq && f <= r->upper_freq) return true;
  }
  return false;
}

void MyMesh::startInterface(BaseSerialInterface &serial) {
  _serial = &serial;
  serial.enable();
}

// commands that put a packet on the air
static bool isTransmitCmd(uint8_t cmd) {
  switch (cmd) {
    case CMD_SEND_TXT_MSG: case CMD_SEND_CHANNEL_TXT_MSG: case CMD_SEND_SELF_ADVERT: case CMD_SEND_RAW_DATA:
    case CMD_SEND_LOGIN: case CMD_SEND_STATUS_REQ: case CMD_SEND_TRACE_PATH: case CMD_SEND_TELEMETRY_REQ:
    case CMD_SEND_BINARY_REQ: case CMD_SEND_PATH_DISCOVERY_REQ: case CMD_SEND_CONTROL_DATA:
    case CMD_SEND_ANON_REQ: case CMD_SEND_CHANNEL_DATA: case CMD_SEND_RAW_PACKET:
      return true;
    default:
      return false;
  }
}

void MyMesh::handleCmdFrame(size_t len) {
#if OTA_DATA_CMD
  if (len >= 1 && cmd_frame[0] == CMD_SEND_OTA_DATA) {
    // A LoRa OTA DATA piece (the app sends many in a row, as writes without response): to the contact with this
    // key prefix, only while on the side channel. No reply frame, not even an error: a stray one would be taken for
    // the reply to the app's next command. What got there the app learns from the repeater's STATUS.
    // 6 bytes of key leave room for the biggest piece LoRa carries (176 byte frame: 1 + 6 + 4 + 160 + ...).
    if (len > 1 + 6 + 4 && _tx_allowed && !_ui_side && temp_radio_until) {
      ContactInfo* recipient = lookupContactByPubKey(&cmd_frame[1], 6);
      if (recipient) {
        uint32_t tag, est_timeout;
        sendRequest(*recipient, &cmd_frame[7], len - 7, tag, est_timeout);
      }
    }
    return;
  }
#endif
  if (len >= 1 && !_tx_allowed && isTransmitCmd(cmd_frame[0])) {
    // transmit is off on the device (no antenna confirmed): say so instead of dropping it silently
    writeErrFrame(ERR_CODE_BAD_STATE);
    if (_listener) _listener->onTransmitRefused();   // the screen shows the antenna question
    return;
  }
  if (len >= 1 && _ui_side && (isTransmitCmd(cmd_frame[0]) || cmd_frame[0] == CMD_SET_RADIO_PARAMS)) {
    writeErrFrame(ERR_CODE_BAD_STATE);   // the device's own interface has the radio on another channel
    return;
  }
  if (cmd_frame[0] == CMD_DEVICE_QUERY && len >= 2) { // sent when app establishes connection
    app_target_ver = cmd_frame[1];                    // which version of protocol does app understand
    cli_capture_until = 0;                            // a new app: replies to the queue again

    int i = 0;
    out_frame[i++] = RESP_CODE_DEVICE_INFO;
    out_frame[i++] = FIRMWARE_VER_CODE;
    out_frame[i++] = MAX_CONTACTS / 2;   // v3+
    out_frame[i++] = MAX_GROUP_CHANNELS; // v3+
    memcpy(&out_frame[i], &_prefs.ble_pin, 4);
    i += 4;
    StrHelper::strzcpy((char *)&out_frame[i], FIRMWARE_BUILD_DATE, 12);
    i += 12;
    StrHelper::strzcpy((char *)&out_frame[i], board.getManufacturerName(), 40);
    i += 40;
    StrHelper::strzcpy((char *)&out_frame[i], FIRMWARE_VERSION, 20);
    i += 20;
    out_frame[i++] = _prefs.isRepeatEn() ? 1 : 0;   // v9+
    out_frame[i++] = _prefs.path_hash_mode;  // v10+
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_APP_START &&
             len >= 8) { // sent when app establishes connection, respond with node ID
    //  cmd_frame[1..7]  reserved future
    char *app_name = (char *)&cmd_frame[8];
    cmd_frame[len] = 0; // make app_name null terminated
    MESH_DEBUG_PRINTLN("App %s connected", app_name);

    _iter_started = false; // stop any left-over ContactsIterator
    cli_capture_until = 0;  // another app (or the same one again): console replies to the queue
    if (sign_data) {
      free(sign_data);
      sign_data = NULL;
      sign_data_len = 0;
    }
#ifdef WITH_COMPANION_OTA
    ota_target.confirm();  // first: it keeps a cached trial flag for the OTA INFO
#endif
#if defined(NRF52_PLATFORM)
    OtaTrial::confirm();   // an app got in over the link: a new firmware works
#endif
    int i = 0;
    out_frame[i++] = RESP_CODE_SELF_INFO;
    out_frame[i++] = ADV_TYPE_CHAT; // what this node Advert identifies as (maybe node's pronouns too?? :-)
    out_frame[i++] = _prefs.tx_power_dbm;
    out_frame[i++] = MAX_LORA_TX_POWER;
    memcpy(&out_frame[i], self_id.pub_key, PUB_KEY_SIZE);
    i += PUB_KEY_SIZE;

    int32_t lat, lon;
    lat = (sensors.node_lat * 1000000.0);
    lon = (sensors.node_lon * 1000000.0);
    memcpy(&out_frame[i], &lat, 4);
    i += 4;
    memcpy(&out_frame[i], &lon, 4);
    i += 4;
    out_frame[i++] = _prefs.multi_acks; // new v7+
    out_frame[i++] = _prefs.advert_loc_policy;
    out_frame[i++] = (_prefs.telemetry_mode_env << 4) | (_prefs.telemetry_mode_loc << 2) |
                     (_prefs.telemetry_mode_base); // v5+
    out_frame[i++] = _prefs.manual_add_contacts;

    uint32_t freq = _prefs.freq * 1000 + 0.5f;   // rounded: 869.618 is 869.61798 as a float
    memcpy(&out_frame[i], &freq, 4);
    i += 4;
    uint32_t bw = _prefs.bw * 1000 + 0.5f;
    memcpy(&out_frame[i], &bw, 4);
    i += 4;
    out_frame[i++] = _prefs.sf;
    out_frame[i++] = _prefs.cr;

    int tlen = strlen(_prefs.node_name); // revisit: UTF_8 ??
    memcpy(&out_frame[i], _prefs.node_name, tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_GET_TELEMETRY_HISTORY && len >= 6) {
#ifdef TELEMETRY_HISTORY
    out_frame[0] = RESP_CODE_TELEMETRY_HISTORY;
    int n = _history.formatReply(&cmd_frame[1], len - 1, &out_frame[1], MAX_FRAME_SIZE - 1);
    if (n > 0) _serial->writeFrame(out_frame, 1 + n);
    else writeErrFrame(ERR_CODE_ILLEGAL_ARG);
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_OTA_REQUEST && len >= 3) {
#ifdef WITH_COMPANION_OTA
    out_frame[0] = RESP_CODE_OTA_REPLY;
    int n = lora_ota.handleRequest(OTA_APP_KEY, true, &cmd_frame[1], len - 1, &out_frame[1], millis());
    if (n > 0) _serial->writeFrame(out_frame, 1 + n);
    otaAction();
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_UI_FRAME && len >= 2) {
    out_frame[0] = RESP_CODE_UI_FRAME;
    int n = _listener ? _listener->onAppFrame(&cmd_frame[1], len - 1, &out_frame[1]) : 0;
    if (n > 0 && n < MAX_FRAME_SIZE) {
      _serial->writeFrame(out_frame, 1 + n);
    } else {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    }
  } else if (cmd_frame[0] == CMD_CAPTURE_CLI_REPLIES && len >= 2) {
    // [secs]: console replies come as PUSH_CODE_CLI_REPLY_CAPTURED for that long (at most 2 min); 0 = off
    uint8_t secs = cmd_frame[1] > 120 ? 120 : cmd_frame[1];
    cli_capture_until = secs ? futureMillis(secs * 1000UL) : 0;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_RUN_CLI_COMMAND && len >= 3) { // V14+
    int i = 1;
    char *text = (char *)&cmd_frame[i];
    int tlen = len - i;
    text[tlen] = 0; // ensure null

    reply_buf[0] = 0;
    _cli_from_app = true;
    bool known = handleCommand(text, 0, reply_buf);
    _cli_from_app = false;
    if (!known) {
      strcat(reply_buf, "Unknown command");   // reply_buf may have cmd prefix from 'text'
    }
    out_frame[0] = RESP_CODE_CLI_REPLY;
    int rlen = strlen(reply_buf);
    memcpy(&out_frame[1], reply_buf, rlen);
    _serial->writeFrame(out_frame, 1 + rlen);
  } else if (cmd_frame[0] == CMD_SEND_TXT_MSG && len >= 14) {
    int i = 1;
    uint8_t txt_type = cmd_frame[i++];
    uint8_t attempt = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    uint8_t *pub_key_prefix = &cmd_frame[i];
    i += 6;
    ContactInfo *recipient = lookupContactByPubKey(pub_key_prefix, 6);
    if (recipient && (txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_CLI_DATA || txt_type == TXT_TYPE_CLI_COMMAND)) {
      char *text = (char *)&cmd_frame[i];
      int tlen = len - i;
      uint32_t est_timeout;
      text[tlen] = 0; // ensure null
      int result;
      uint32_t expected_ack;
      if (txt_type == TXT_TYPE_CLI_DATA || txt_type == TXT_TYPE_CLI_COMMAND) {
        msg_timestamp = getRTCClock()->getCurrentTimeUnique(); // Use node's RTC instead of app timestamp to avoid tripping replay protection
        result = sendCommandData(*recipient, msg_timestamp, attempt, txt_type, text, est_timeout);
        expected_ack = 0; // no Ack expected
      } else {
        result = sendMessage(*recipient, msg_timestamp, attempt, text, expected_ack, est_timeout);
      }
      // TODO: add expected ACK to table
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        if (expected_ack) expectAck(expected_ack, recipient);
#ifndef COMPANION_BASIC_LISTENER
        if (_listener && txt_type == TXT_TYPE_PLAIN) _listener->onAppMessageSent(*recipient, msg_timestamp, text, expected_ack);
#endif

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &expected_ack, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(recipient == NULL
                        ? ERR_CODE_NOT_FOUND
                        : ERR_CODE_UNSUPPORTED_CMD); // unknown recipient, or unsupported TXT_TYPE_*
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_TXT_MSG && len >= 7) { // send GroupChannel text msg
    // 7 = code, txt_type, channel_idx and the 4 byte timestamp; the text may be empty.
    // Without this the text length below is computed as len - 7 and turns negative.
    int i = 1;
    uint8_t txt_type = cmd_frame[i++]; // should be TXT_TYPE_PLAIN
    uint8_t channel_idx = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    const char *text = (char *)&cmd_frame[i];

    if (txt_type != TXT_TYPE_PLAIN) {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    } else {
      ChannelDetails channel;
      bool success = getChannel(channel_idx, channel);
      if (success && sendGroupMessage(msg_timestamp, channel.channel, _prefs.node_name, text, len - i)) {
#ifndef COMPANION_BASIC_LISTENER
        if (_listener) _listener->onAppChannelMessageSent(channel.channel, msg_timestamp, text, len - i);
#endif
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
      }
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_DATA) { // send GroupChannel datagram
    if (len < 4) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }
    int i = 1;
    uint8_t channel_idx = cmd_frame[i++];
    uint8_t path_len = cmd_frame[i++];

    // validate path len, allowing 0xFF for flood
    if (!mesh::Packet::isValidPathLen(path_len) && path_len != OUT_PATH_UNKNOWN) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA invalid path size: %d", path_len);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }

    // parse provided path if not flood
    uint8_t path[MAX_PATH_SIZE];
    if (path_len != OUT_PATH_UNKNOWN) {
      int path_byte_len = (path_len & 63) * ((path_len >> 6) + 1);
      if (i + path_byte_len + 2 > (int)len) {   // path and data_type must be inside the frame
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
        return;
      }
      i += mesh::Packet::writePath(path, &cmd_frame[i], path_len);
    } else if (i + 2 > (int)len) {   // data_type must be inside the frame
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }

    uint16_t data_type = ((uint16_t)cmd_frame[i]) | (((uint16_t)cmd_frame[i + 1]) << 8);
    i += 2;
    const uint8_t *payload = &cmd_frame[i];
    int payload_len = (len > (size_t)i) ? (int)(len - i) : 0;

    ChannelDetails channel;
    if (!getChannel(channel_idx, channel)) {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    } else if (data_type == DATA_TYPE_RESERVED) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (payload_len > MAX_GROUP_DATA_LENGTH) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA payload too long: %d > %d", payload_len, MAX_GROUP_DATA_LENGTH);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (sendGroupData(channel.channel, path, path_len, data_type, payload, payload_len)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACTS) { // get Contact list
    // a new request starts the list over: an app that asks again (a reconnect, a refresh) gave up on the
    // old one, which would otherwise answer BAD_STATE (4) until it ran out or the app sent APP_START
    {
      if (len >= 5) { // has optional 'since' param
        memcpy(&_iter_filter_since, &cmd_frame[1], 4);
      } else {
        _iter_filter_since = 0;
      }

      uint8_t reply[5];
      reply[0] = RESP_CODE_CONTACTS_START;
      uint32_t count = visibleContactCount(); // total (blocked contacts are hidden), NOT filtered count
      memcpy(&reply[1], &count, 4);
      _serial->writeFrame(reply, 5);

      // start iterator
      _iter = startContactsIterator();
      _iter_started = true;
      _most_recent_lastmod = 0;
    }
  } else if (cmd_frame[0] == CMD_SET_ADVERT_NAME && len >= 2) {
    int nlen = len - 1;
    if (nlen > sizeof(_prefs.node_name) - 1) nlen = sizeof(_prefs.node_name) - 1; // max len
    memcpy(_prefs.node_name, &cmd_frame[1], nlen);
    _prefs.node_name[nlen] = 0; // null terminator
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_ADVERT_LATLON && len >= 9) {
    int32_t lat, lon, alt = 0;
    memcpy(&lat, &cmd_frame[1], 4);
    memcpy(&lon, &cmd_frame[5], 4);
    if (len >= 13) {
      memcpy(&alt, &cmd_frame[9], 4); // for FUTURE support
    }
    if (lat <= 90 * 1E6 && lat >= -90 * 1E6 && lon <= 180 * 1E6 && lon >= -180 * 1E6) {
      sensors.node_lat = ((double)lat) / 1000000.0;
      sensors.node_lon = ((double)lon) / 1000000.0;
#ifndef NO_PHONE_LOCATION
      _phone_valid = false;   // set by hand: the UI must show this place, not the phone's last one
#endif
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid geo coordinate
    }
  } else if (cmd_frame[0] == CMD_GET_DEVICE_TIME) {
    uint8_t reply[5];
    reply[0] = RESP_CODE_CURR_TIME;
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply[1], &now, 4);
    _serial->writeFrame(reply, 5);
  } else if (cmd_frame[0] == CMD_SET_DEVICE_TIME && len >= 5) {
    uint32_t secs;
    memcpy(&secs, &cmd_frame[1], 4);
    uint32_t curr = getRTCClock()->getCurrentTime();
    if (secs >= curr || _clock_approx) {   // a clock taken from an advert may run ahead
      getRTCClock()->setCurrentTime(secs);
      _clock_approx = false;
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SEND_SELF_ADVERT) {
    mesh::Packet* pkt;
    if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
      pkt = createSelfAdvert(_prefs.node_name);
    } else {
      pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
    }
    if (pkt) {
      if (len >= 2 && cmd_frame[1] == 1) { // optional param (1 = flood, 0 = zero hop)
        unsigned long delay_millis = 0;
        TransportKey default_scope;
        memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));
        sendFloodScoped(default_scope, pkt, delay_millis);
      } else {
        sendZeroHop(pkt);
      }
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_RESET_PATH && len >= 1 + 32) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      // recipient->lastmod = ??   shouldn't be needed, app already has this version of contact
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // unknown contact
    }
  } else if (cmd_frame[0] == CMD_ADD_UPDATE_CONTACT && len >= 1 + PUB_KEY_SIZE + 3 + MAX_PATH_SIZE + 32 + 4) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    uint32_t last_mod = getRTCClock()->getCurrentTime();  // fallback value if not present in cmd_frame
    if (recipient && recipient->type == ADV_TYPE_NONE && cmd_frame[1 + PUB_KEY_SIZE] != ADV_TYPE_NONE) {
      // the key sits in a temporary slot (an anon request to a node outside the contacts): updating it
      // there would keep a real contact in the hidden anon slots, left out of CMD_GET_CONTACTS until a
      // restart; free the slot and add the contact as new instead
      memset(recipient, 0, sizeof(*recipient));
      recipient = NULL;
    }
    if (recipient) {
      if (recipient->type != ADV_TYPE_NONE && cmd_frame[1 + PUB_KEY_SIZE] == ADV_TYPE_NONE) {
        // transient anon frame (ADV_TYPE_NONE) must not overwrite a real contact's type/name/gps; update only the path
        uint8_t path_len = cmd_frame[1 + PUB_KEY_SIZE + 2];
        recipient->out_path_len = (path_len != OUT_PATH_UNKNOWN && !mesh::Packet::isValidPathLen(path_len))
                                      ? OUT_PATH_UNKNOWN
                                      : path_len;
        memcpy(recipient->out_path, &cmd_frame[1 + PUB_KEY_SIZE + 3], MAX_PATH_SIZE);
      } else {
        updateContactFromFrame(*recipient, last_mod, cmd_frame, len);
      }
      recipient->lastmod = last_mod;
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      writeOKFrame();
    } else {
      ContactInfo contact;
      memset(&contact, 0, sizeof(contact));   // the frame's optional gps fields may be left out
      updateContactFromFrame(contact, last_mod, cmd_frame, len);
      contact.lastmod = last_mod;
      contact.sync_since = 0;
      if (addContact(contact)) {
        dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_REMOVE_CONTACT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient && removeContact(*recipient)) {
      _store->deleteBlobByKey(pub_key, PUB_KEY_SIZE);
      dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found, or unable to remove
    }
  } else if (cmd_frame[0] == CMD_SHARE_CONTACT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient && !isContactBlocked(*recipient)) {
      if (shareContactZeroHop(*recipient)) {
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // unable to send
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACT_BY_KEY && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *contact = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (contact && !isContactBlocked(*contact)) {
      writeContactRespFrame(RESP_CODE_CONTACT, *contact);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found
    }
  } else if (cmd_frame[0] == CMD_EXPORT_CONTACT) {
    if (len < 1 + PUB_KEY_SIZE) {
      // export SELF
      mesh::Packet* pkt;
      if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = createSelfAdvert(_prefs.node_name);
      } else {
        pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        pkt->header |= ROUTE_TYPE_FLOOD; // would normally be sent in this mode

        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        uint8_t out_len = pkt->writeTo(&out_frame[1]);
        releasePacket(pkt); // undo the obtainNewPacket()
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // Error
      }
    } else {
      uint8_t *pub_key = &cmd_frame[1];
      ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
      if (recipient && !isContactBlocked(*recipient)) {
        uint8_t buf[MAX_TRANS_UNIT];
        uint8_t out_len = exportContact(*recipient, buf);
        if (out_len == 0) {
          writeErrFrame(ERR_CODE_NOT_FOUND); // not found
        } else if (out_len + 1 > MAX_FRAME_SIZE) {
          writeErrFrame(ERR_CODE_ILLEGAL_ARG);
        } else {
          out_frame[0] = RESP_CODE_EXPORT_CONTACT;
          memcpy(&out_frame[1], buf, out_len);
          _serial->writeFrame(out_frame, out_len + 1);
        }
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // not found
      }
    }
  } else if (cmd_frame[0] == CMD_IMPORT_CONTACT && len > 2 + 32 + 64) {
    if (importContact(&cmd_frame[1], len - 1)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SYNC_NEXT_MESSAGE) {
    int out_len;
    if ((out_len = getFromOfflineQueue(out_frame)) > 0) {
      _serial->writeFrame(out_frame, out_len);
      if (_listener) _listener->onQueueSizeChanged(offline_queue_len);
    } else {
      out_frame[0] = RESP_CODE_NO_MORE_MESSAGES;
      _serial->writeFrame(out_frame, 1);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_PARAMS && len >= 11) {
    int i = 1;
    uint32_t freq;
    memcpy(&freq, &cmd_frame[i], 4);
    i += 4;
    uint32_t bw;
    memcpy(&bw, &cmd_frame[i], 4);
    i += 4;
    uint8_t sf = cmd_frame[i++];
    uint8_t cr = cmd_frame[i++];
    uint8_t repeat = 0;  // default - false
    if (len > i) {
      repeat = cmd_frame[i++];   // FIRMWARE_VER_CODE  9+
    }

    if (repeat && !isValidClientRepeatFreq(freq)) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (freq >= 150000 && freq <= 2500000 && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7800 &&
        bw <= 500000 && radio_driver.paramsSupported((float)freq / 1000.0, (float)bw / 1000.0, sf, cr)) {
      _prefs.sf = sf;
      _prefs.cr = cr;
      _prefs.freq = (float)freq / 1000.0;
      _prefs.bw = (float)bw / 1000.0;
      _prefs.setRepeatEn(repeat != 0);
      savePrefs();

      radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
      MESH_DEBUG_PRINTLN("OK: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);

      writeOKFrame();
    } else {
      MESH_DEBUG_PRINTLN("Error: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_TX_POWER && len >= 2) {
    int8_t power = (int8_t)cmd_frame[1];
    if (power < -9 || power > MAX_LORA_TX_POWER) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.tx_power_dbm = power;
      savePrefs();
      radio_driver.setTxPower(_prefs.tx_power_dbm);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SET_TUNING_PARAMS && len >= 9) {
    int i = 1;
    uint32_t rx, af;
    memcpy(&rx, &cmd_frame[i], 4);
    i += 4;
    memcpy(&af, &cmd_frame[i], 4);
    i += 4;
    // same limits as applied at boot: larger values would mute sending until the next reboot
    _prefs.rx_delay_base = constrain(((float)rx) / 1000.0f, 0, 20.0f);
    _prefs.airtime_factor = constrain(((float)af) / 1000.0f, 0, 9.0f);
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_TUNING_PARAMS) {
    uint32_t rx = _prefs.rx_delay_base * 1000, af = _prefs.airtime_factor * 1000;
    int i = 0;
    out_frame[i++] = RESP_CODE_TUNING_PARAMS;
    memcpy(&out_frame[i], &rx, 4); i += 4;
    memcpy(&out_frame[i], &af, 4); i += 4;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SET_OTHER_PARAMS && len >= 2) {
    _prefs.manual_add_contacts = cmd_frame[1];
    if (len >= 3) {
      _prefs.telemetry_mode_base = cmd_frame[2] & 0x03; // v5+
      _prefs.telemetry_mode_loc = (cmd_frame[2] >> 2) & 0x03;
      _prefs.telemetry_mode_env = (cmd_frame[2] >> 4) & 0x03;

      if (len >= 4) {
        _prefs.advert_loc_policy = cmd_frame[3];
        if (len >= 5) {
          _prefs.multi_acks = cmd_frame[4];
        }
      }
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_PATH_HASH_MODE && len >= 3 && cmd_frame[1] == 0) {
    if (cmd_frame[2] >= 3) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.path_hash_mode = cmd_frame[2];
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_REBOOT && len >= 7 && memcmp(&cmd_frame[1], "reboot", 6) == 0) {
    saveBeforePowerOff();
    board.reboot();
  } else if (cmd_frame[0] == CMD_GET_BATT_AND_STORAGE) {
    uint8_t reply[11];
    int i = 0;
    reply[i++] = RESP_CODE_BATT_AND_STORAGE;
    uint16_t battery_millivolts = board.getBattMilliVolts();
    uint32_t used = _store->getStorageUsedKb();
    uint32_t total = _store->getStorageTotalKb();
    memcpy(&reply[i], &battery_millivolts, 2); i += 2;
    memcpy(&reply[i], &used, 4); i += 4;
    memcpy(&reply[i], &total, 4); i += 4;
    _serial->writeFrame(reply, i);
  } else if (cmd_frame[0] == CMD_EXPORT_PRIVATE_KEY) {
#if ENABLE_PRIVATE_KEY_EXPORT
    uint8_t reply[65];
    reply[0] = RESP_CODE_PRIVATE_KEY;
    self_id.writeTo(&reply[1], 64);
    _serial->writeFrame(reply, 65);
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_IMPORT_PRIVATE_KEY && len >= 65) {
#if ENABLE_PRIVATE_KEY_IMPORT
    if (!mesh::LocalIdentity::validatePrivateKey(&cmd_frame[1])) {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid key
    } else {
        mesh::LocalIdentity identity;
        identity.readFrom(&cmd_frame[1], 64);
        if (_store->saveMainIdentity(identity)) {
          self_id = identity;
          writeOKFrame();
          // re-load contacts, to invalidate ecdh shared_secrets (first save changes still waiting to be written)
          flushPendingWrites();
          resetContacts();
          _store->loadContacts(this);
        } else {
          writeErrFrame(ERR_CODE_FILE_IO_ERROR);
        }
    }
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_SEND_RAW_DATA && len >= 6) {
    int i = 1;
    uint8_t path_len = cmd_frame[i++];
    if (mesh::Packet::isValidPathLen(path_len)) {
      int path_byte_len = (path_len & 63) * ((path_len >> 6) + 1);
      if (i + path_byte_len + 4 > (int)len) {  // path and min payload 4 bytes
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      } else {
        uint8_t path[MAX_PATH_SIZE];
        i += mesh::Packet::writePath(path, &cmd_frame[i], path_len);
        auto pkt = createRawData(&cmd_frame[i], len - i);
        if (pkt) {
          sendDirect(pkt, path, path_len);
          writeOKFrame();
        } else {
          writeErrFrame(ERR_CODE_TABLE_FULL);
        }
      }
    } else {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // flood, not supported (yet)
    }
  } else if (cmd_frame[0] == CMD_SEND_LOGIN && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    char *password = (char *)&cmd_frame[1 + PUB_KEY_SIZE];
    cmd_frame[len] = 0; // ensure null terminator in password
    if (recipient) {
      uint32_t est_timeout;
      int result = sendLogin(*recipient, password, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        memcpy(&pending_login, recipient->id.pub_key, 4); // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &pending_login, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_ANON_REQ && len > 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    ContactInfo anon;
    if (recipient == NULL) { // FIRMWARE_VER_CODE 13+,  allow non-contact requests
      memset(&anon, 0, sizeof(anon));
      memcpy(anon.id.pub_key, pub_key, PUB_KEY_SIZE);
      anon.out_path_len = 0;   // default to zero-hop direct
      anon.type = ADV_TYPE_NONE;  // unknown
      anon.lastmod = getRTCClock()->getCurrentTime();

      if (addContact(anon)) recipient = &anon;
    }
    uint8_t *data = &cmd_frame[1 + PUB_KEY_SIZE];
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendAnonReq(*recipient, data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL); // contacts full
    }
  } else if (cmd_frame[0] == CMD_SEND_STATUS_REQ && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_STATUS, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        // FUTURE:  pending_status = tag;  // match this in onContactResponse()
        memcpy(&pending_status, recipient->id.pub_key, 4); // legacy matching scheme
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_PATH_DISCOVERY_REQ && len >= 2 + PUB_KEY_SIZE && cmd_frame[1] == 0) {
    uint8_t *pub_key = &cmd_frame[2];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      // 'Path Discovery' is just a special case of flood + Telemetry req
      uint8_t req_data[9];
      req_data[0] = REQ_TYPE_GET_TELEMETRY_DATA;
      req_data[1] = ~(TELEM_PERM_BASE);  // NEW: inverse permissions mask (ie. we only want BASE telemetry)
      memset(&req_data[2], 0, 3);  // reserved
      getRNG()->random(&req_data[5], 4);   // random blob to help make packet-hash unique
      auto save = recipient->out_path_len;    // temporarily force sendRequest() to flood
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      int result = sendRequest(*recipient, req_data, sizeof(req_data), tag, est_timeout);
      recipient->out_path_len = save;
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_discovery = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len >= 4 + PUB_KEY_SIZE) {  // can deprecate, in favour of CMD_SEND_BINARY_REQ
    uint8_t *pub_key = &cmd_frame[4];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_telemetry = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len == 4) {  // 'self' telemetry request
    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
    float temperature = board.getMCUTemperature();
    if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    // query other sensors -- target specific
    sensors.querySensors(0xFF, telemetry);

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], self_id.pub_key, 6);
    i += 6; // pub_key_prefix
    uint8_t tlen = telemetry.getSize();
    if (i + tlen > MAX_FRAME_SIZE) tlen = MAX_FRAME_SIZE - i;
    memcpy(&out_frame[i], telemetry.getBuffer(), tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_BINARY_REQ && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint8_t *req_data = &cmd_frame[1 + PUB_KEY_SIZE];
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, req_data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_HAS_CONNECTION && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    if (hasConnectionTo(pub_key)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_LOGOUT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    stopConnection(pub_key);
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_CHANNEL && len >= 2) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    if (getChannel(channel_idx, channel)) {
      int i = 0;
      out_frame[i++] = RESP_CODE_CHANNEL_INFO;
      out_frame[i++] = channel_idx;
      memset(&out_frame[i], 0, 32);   // zero-pad: don't leak stale out_frame bytes
      StrHelper::strncpy((char *)&out_frame[i], channel.name, 32);
      i += 32;
      memcpy(&out_frame[i], channel.channel.secret, 16);
      i += 16; // NOTE: only 128-bit supported
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 32) {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // not supported (yet)
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 16) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    StrHelper::strncpy(channel.name, (char *)&cmd_frame[2], 32);
    memset(channel.channel.secret, 0, sizeof(channel.channel.secret));
    memcpy(channel.channel.secret, &cmd_frame[2 + 32], 16); // NOTE: only 128-bit supported
    if (setChannel(channel_idx, channel)) {
      saveChannels();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    }
  } else if (cmd_frame[0] == CMD_SIGN_START) {
    if (sign_data) {
      free(sign_data);
    }
    sign_data = (uint8_t *)malloc(MAX_SIGN_DATA_LEN);
    sign_data_len = 0;
    if (sign_data == NULL) {
      writeErrFrame(ERR_CODE_BAD_STATE);   // out of memory: don't claim success
    } else {
      out_frame[0] = RESP_CODE_SIGN_START;
      out_frame[1] = 0; // reserved
      uint32_t len = MAX_SIGN_DATA_LEN;
      memcpy(&out_frame[2], &len, 4);
      _serial->writeFrame(out_frame, 6);
    }
  } else if (cmd_frame[0] == CMD_SIGN_DATA && len > 1) {
    if (sign_data == NULL || sign_data_len + (len - 1) > MAX_SIGN_DATA_LEN) {
      writeErrFrame(sign_data == NULL ? ERR_CODE_BAD_STATE : ERR_CODE_TABLE_FULL); // error: too long
    } else {
      memcpy(&sign_data[sign_data_len], &cmd_frame[1], len - 1);
      sign_data_len += (len - 1);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SIGN_FINISH) {
    if (sign_data) {
      self_id.sign(&out_frame[1], sign_data, sign_data_len);

      free(sign_data); // don't need sign_data now
      sign_data = NULL;

      out_frame[0] = RESP_CODE_SIGNATURE;
      _serial->writeFrame(out_frame, 1 + SIGNATURE_SIZE);
    } else {
      writeErrFrame(ERR_CODE_BAD_STATE);
    }
  } else if (cmd_frame[0] == CMD_SEND_TRACE_PATH && len > 10 && len - 10 <= MAX_PACKET_PAYLOAD - 9) {
    uint8_t path_len = len - 10;
    uint8_t flags = cmd_frame[9];
    uint8_t path_sz = flags & 0x03;  // NEW v1.11+
    if ((path_len >> path_sz) > MAX_PATH_SIZE || (path_len % (1 << path_sz)) != 0) { // make sure is multiple of path_sz
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      uint32_t tag, auth;
      memcpy(&tag, &cmd_frame[1], 4);
      memcpy(&auth, &cmd_frame[5], 4);
      auto pkt = createTrace(tag, auth, flags);
      if (pkt) {
        noteOwnTrace(tag);
        sendDirect(pkt, &cmd_frame[10], path_len);

        uint32_t t = _radio->getEstAirtimeFor(pkt->payload_len + pkt->path_len + 2);
        uint8_t hops = path_len >> path_sz;
        uint32_t est_timeout = calcDirectTimeoutMillisFor(t, hops > 63 ? 63 : hops);

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_SET_DEVICE_PIN && len >= 5) {

    // get pin from command frame
    uint32_t pin;
    memcpy(&pin, &cmd_frame[1], 4);

    // ensure pin is zero, or a valid 6 digit pin
    if (pin == 0 || (pin >= 100000 && pin <= 999999)) {
      _prefs.ble_pin = pin;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_CUSTOM_VARS) {
    out_frame[0] = RESP_CODE_CUSTOM_VARS;
    char *dp = (char *)&out_frame[1];
    for (int i = 0; i < sensors.getNumSettings() && dp - (char *)&out_frame[1] < 140; i++) {
      const char *name = sensors.getSettingName(i);
      const char *val = sensors.getSettingValue(i);
      if (!name || !val) continue;
      int sep = (dp > (char *)&out_frame[1]) ? 1 : 0;
      if ((dp - (char *)out_frame) + sep + (int)strlen(name) + 1 + (int)strlen(val) > MAX_FRAME_SIZE) {
        break;
      }
      if (sep) {
        *dp++ = ',';
      }
      strcpy(dp, name);
      dp = strchr(dp, 0);
      *dp++ = ':';
      strcpy(dp, val);
      dp = strchr(dp, 0);
    }
    _serial->writeFrame(out_frame, dp - (char *)out_frame);
  } else if (cmd_frame[0] == CMD_SET_CUSTOM_VAR && len >= 4) {
    cmd_frame[len] = 0;
    char *sp = (char *)&cmd_frame[1];
    char *np = strchr(sp, ':'); // look for separator char
    if (np) {
      *np++ = 0; // modify 'cmd_frame', replace ':' with null
      #if ENV_INCLUDE_GPS == 1
      if (strcmp(sp, "gps_interval") == 0 && atoi(np) < 0) {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
        return;
      }
      #endif
      bool success = sensors.setSettingValue(sp, np);
      if (success) {
        #if ENV_INCLUDE_GPS == 1
        // Update node preferences for GPS settings
        if (strcmp(sp, "gps") == 0) {
          _prefs.gps_enabled = (np[0] == '1') ? 1 : 0;
          savePrefs();
        } else if (strcmp(sp, "gps_interval") == 0) {
          int interval_seconds = atoi(np);
          _prefs.gps_interval = (uint32_t)constrain(interval_seconds, 0, 86400);
          savePrefs();
        }
        #endif
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_ADVERT_PATH && len >= PUB_KEY_SIZE+2) {
    // FUTURE use:  uint8_t reserved = cmd_frame[1];
    uint8_t *pub_key = &cmd_frame[2];
    AdvertPath* found = NULL;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
      auto p = &advert_paths[i];
      if (memcmp(p->pubkey_prefix, pub_key, sizeof(p->pubkey_prefix)) == 0) {
        found = p;
        break;
      }
    }
    if (found) {
      int i = 0;
      out_frame[i++] = RESP_CODE_ADVERT_PATH;
      memcpy(&out_frame[i], &found->recv_timestamp, 4); i += 4;
      out_frame[i++] = found->path_len;
      i += mesh::Packet::writePath(&out_frame[i], found->path, found->path_len);
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_STATS && len >= 2) {
    uint8_t stats_type = cmd_frame[1];
    if (stats_type == STATS_TYPE_CORE) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_CORE;
      uint16_t battery_mv = board.getBattMilliVolts();
      uint32_t uptime_secs = _ms->getMillis() / 1000;
      uint8_t queue_len = (uint8_t)_mgr->getOutboundTotal();
      memcpy(&out_frame[i], &battery_mv, 2); i += 2;
      memcpy(&out_frame[i], &uptime_secs, 4); i += 4;
      memcpy(&out_frame[i], &_err_flags, 2); i += 2;
      out_frame[i++] = queue_len;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_RADIO) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_RADIO;
      int16_t noise_floor = (int16_t)_radio->getNoiseFloor();
      int8_t last_rssi = clampRssiInt8(radio_driver.getLastRSSI());
      int8_t last_snr = (int8_t)(radio_driver.getLastSNR() * 4); // scaled by 4 for 0.25 dB precision
      uint32_t tx_air_secs = getTotalAirTime() / 1000;
      uint32_t rx_air_secs = getReceiveAirTime() / 1000;
      memcpy(&out_frame[i], &noise_floor, 2); i += 2;
      out_frame[i++] = last_rssi;
      out_frame[i++] = last_snr;
      memcpy(&out_frame[i], &tx_air_secs, 4); i += 4;
      memcpy(&out_frame[i], &rx_air_secs, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_PACKETS) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_PACKETS;
      uint32_t recv = radio_driver.getPacketsRecv();
      uint32_t sent = radio_driver.getPacketsSent();
      uint32_t n_sent_flood = getNumSentFlood();
      uint32_t n_sent_direct = getNumSentDirect();
      uint32_t n_recv_flood = getNumRecvFlood();
      uint32_t n_recv_direct = getNumRecvDirect();
      uint32_t n_recv_errors = radio_driver.getPacketsRecvErrors();
      memcpy(&out_frame[i], &recv, 4); i += 4;
      memcpy(&out_frame[i], &sent, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_errors, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid stats sub-type
    }
  } else if (cmd_frame[0] == CMD_FACTORY_RESET && len >= 6 && memcmp(&cmd_frame[1], "reset", 5) == 0) {
    if (_serial) {
      MESH_DEBUG_PRINTLN("Factory reset: disabling serial interface to prevent reconnects (BLE/WiFi)");
      _serial->disable(); // Phone app disconnects before we can send OK frame so it's safe here
    }
    bool success = _store->formatFileSystem();
    if (success) {
      writeOKFrame();
      delay(1000);
      board.reboot();  // doesn't return
    } else {
      writeErrFrame(ERR_CODE_FILE_IO_ERROR);
    }
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 0) {
    if (len >= 2 + 16) {
      memcpy(send_scope.key, &cmd_frame[2], sizeof(send_scope.key));  // set scope override TransportKey
    } else {
      memset(send_scope.key, 0, sizeof(send_scope.key));  // reset scope override
    }
    send_unscoped = false;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 1) {  // ver 12+
    send_unscoped = true;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_DEFAULT_FLOOD_SCOPE && len >= 1) {
    if (len >= 1+31+16) {
      int n = strnlen((char *) &cmd_frame[1], 31);
      if (n > 0 && n < 31) {
        memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));
        StrHelper::strzcpy(_prefs.default_scope_name, (char *) &cmd_frame[1], sizeof(_prefs.default_scope_name));
        memcpy(_prefs.default_scope_key, &cmd_frame[1+31], 16);
        savePrefs();
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));  // set default scope to null
      memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_GET_DEFAULT_FLOOD_SCOPE) {
    out_frame[0] = RESP_CODE_DEFAULT_FLOOD_SCOPE;
    if (strlen(_prefs.default_scope_name) > 0) {
      memcpy(&out_frame[1], _prefs.default_scope_name, 31);
      memcpy(&out_frame[1+31], _prefs.default_scope_key, 16);
      _serial->writeFrame(out_frame, 1+31+16);
    } else {
      _serial->writeFrame(out_frame, 1);   // no name or key means null
    }
  } else if (cmd_frame[0] == CMD_SEND_CONTROL_DATA && len >= 2 && (cmd_frame[1] & 0x80) != 0) {
    auto resp = createControlData(&cmd_frame[1], len - 1);
    if (resp) {
      sendZeroHop(resp);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_SET_AUTOADD_CONFIG && len >= 2) {
    _prefs.autoadd_config = cmd_frame[1];
    if (len >= 3) {
      _prefs.autoadd_max_hops = min(cmd_frame[2], (uint8_t)64);
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_AUTOADD_CONFIG) {
    int i = 0;
    out_frame[i++] = RESP_CODE_AUTOADD_CONFIG;
    out_frame[i++] = _prefs.autoadd_config;
    out_frame[i++] = _prefs.autoadd_max_hops;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_GET_ALLOWED_REPEAT_FREQ) {
    int i = 0;
    out_frame[i++] = RESP_ALLOWED_REPEAT_FREQ;
    for (int k = 0; k < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]) && i + 8 < sizeof(out_frame); k++) {
      auto r = &repeat_freq_ranges[k];
      memcpy(&out_frame[i], &r->lower_freq, 4); i += 4;
      memcpy(&out_frame[i], &r->upper_freq, 4); i += 4;
    }
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_RAW_PACKET && len >= 4) {
    auto pkt = obtainNewPacket();
    if (pkt) {
      uint8_t priority = cmd_frame[1];
      if (tryParsePacket(pkt, &cmd_frame[2], len - 2)) {
        sendPacket(pkt, priority, 0);
        writeOKFrame();
      } else {
        releasePacket(pkt);
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    MESH_DEBUG_PRINTLN("ERROR: unknown command: %02X", cmd_frame[0]);
  }
}

static bool save_filter(const ContactInfo& c) {
  return c.type != ADV_TYPE_NONE;   // don't save the transient/anon entries
}

void MyMesh::saveContacts() {
  if (!_store->saveContacts(this, save_filter) && _listener) _listener->onStorageFull();
}

void MyMesh::enterCLIRescue() {
  _cli_rescue = true;
  cli_command[0] = 0;
  Serial.println("========= CLI Rescue =========");
}

#ifdef DISPLAY_CLASS
static bool isExactCmd(const char* cmd, const char* name) {
  size_t n = strlen(name);
  if (strncmp(cmd, name, n) != 0) return false;
  const char* p = cmd + n;
  while (*p == ' ') p++;
  return *p == '\0';
}
#endif

bool MyMesh::handleCommand(const char* command, uint32_t sender_timestamp, char* reply) {
  while (*command == ' ') command++; // skip leading spaces

  // trailing spaces / line ends are dropped, as CommonCLI does: the GPS and radio commands match exactly
  char trimmed[MAX_FRAME_SIZE + 1];
  size_t cmd_len = strlen(command), len = cmd_len;
  while (len > 0 && (command[len - 1] == ' ' || command[len - 1] == '\r' || command[len - 1] == '\n')) len--;
  if (len != cmd_len && len < sizeof(trimmed)) {
    memcpy(trimmed, command, len);
    trimmed[len] = 0;
    command = trimmed;
  }

  if (strlen(command) > 4 && command[2] == '|') { // optional prefix (for companion radio CLI)
    memcpy(reply, command, 3);                    // reflect the prefix back
    reply += 3;
    *reply = 0;
    command += 3;
  }

#ifndef NO_DIAGNOSE
  if (diag.handleCli(command, reply)) return true;   // `diagnose ...`; any `set ...` or `tempradio` first stops a run
#endif

#ifdef WITH_PACKET_FILTER
  if (CompanionFilter::isCommand(command)) {
    if (_cfilter.handleCommand(command, reply, getRTCClock()->getCurrentTime())) saveFilter();
    return true;
  }
#endif

  if (_prefs.getRadioPrefs()->handleCommand(command, sender_timestamp, reply)) {  // is radio CLI command?
    if (_prefs.getRadioPrefs()->isDirty()) { savePrefs(); }
    return true;
  }

  if (_prefs.getGpsPrefs()->handleCommand(command, sensors, reply)) {
    if (_prefs.getGpsPrefs()->isDirty()) { savePrefs(); }
    return true;
  }

  // hook for variant-specific CLI processing
  if (board.handleCommand(command, sender_timestamp, reply)) {
    if (_prefs.isDirty()) { savePrefs(); }
    return true;
  }

  if (strcmp(command, "reboot") == 0) {
    board.reboot(); // doesn't return
    return true;
  }

  if (strcmp(command, "poweroff") == 0 || strcmp(command, "shutdown") == 0) {
    board.powerOff(); // doesn't return
    return true;
  }

  if (memcmp(command, "set name ", 9) == 0) {
    if (AdvertDataParser::isValidName(&command[9])) {
      StrHelper::strncpy(_prefs.node_name, &command[9], sizeof(_prefs.node_name));
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, bad chars");
    }
    return true;
  }
  if (strcmp(command, "get name") == 0) {
    sprintf(reply, "> %s", _prefs.node_name);
    return true;
  }

  // transmit on / off ('tx' shows it): a companion with a screen starts receive-only until 'Antenna fitted?' is
  // answered; the phone app can answer it. Only from the app over BLE/USB (sender_timestamp 0), not over the mesh.
  if (strcmp(command, "tx") == 0) {
    strcpy(reply, _tx_allowed ? "> on" : "> off");
    return true;
  }
  if (strcmp(command, "tx on") == 0 || strcmp(command, "tx off") == 0) {
    if (!_cli_from_app) {   // not the mesh's remote CLI: its sender_timestamp comes from the packet and can be 0
      strcpy(reply, "Error: only from the app");
      return true;
    }
    bool on = command[4] == 'n';
    _tx_allowed = on;
    if (_listener) _listener->onTransmitSet(on);   // the UI saves it and drops its antenna question
    strcpy(reply, "OK");
    return true;
  }

#if defined(NRF52_PLATFORM)
  // the firmware before the last update (LoRa OTA from the app, or a BLE/USB DFU our bootloader kept a copy for):
  // 'ota status' says if there is one, 'ota rollback' (app only) restarts into it
  if (strcmp(command, "ota status") == 0) {
    static const char* backs[] = { "", ", rolled back (trial)", ", rolled back after crashes", ", rolled back by hand" };
    int rb = OtaTrial::rolledBack();
    sprintf(reply, "> %s%s%s", OtaTrial::unconfirmed() ? "new firmware not confirmed yet" : "running",
            OtaTrial::hasPrevious() ? ", previous kept" : ", no previous", rb >= 0 && rb < 4 ? backs[rb] : "");
    return true;
  }
  if (strcmp(command, "ota rollback") == 0) {
    bool busy = false;
#ifdef WITH_COMPANION_OTA
    busy = lora_ota.isActive();
#endif
    if (!_cli_from_app) {
      strcpy(reply, "Error: only from the app");
    } else if (busy || !OtaTrial::hasPrevious()) {
      strcpy(reply, "Err - no previous firmware");
    } else {
      flushPendingWrites();
      OtaTrial::rollback();   // does not return when it works
      strcpy(reply, "Err - no previous firmware");
    }
    return true;
  }
#endif

  // the LoRa OTA side channel: 'tempradio <freq>,<bw>,<sf>,<cr>,<mins>' (as on repeaters; spaces work too), back by itself
  // after mins or when the app disconnects, or 'tempradio off'. sf 0 is GFSK with bw the bit rate in kbps
  // ('tempradio 869.525,100,0,0,10'); 'tempradio caps' says what this radio can do ("OK lora fsk").
  if (strcmp(command, "tempradio caps") == 0) {
    // "data6": takes CMD_SEND_OTA_DATA (bigger OTA pieces, no reply frame per piece)
    strcpy(reply, radio_driver.fskSupported() ? (OTA_DATA_CMD ? "OK lora fsk data6" : "OK lora fsk")
                                              : (OTA_DATA_CMD ? "OK lora data6" : "OK lora"));
    return true;
  }
#if SIDE_FSK && OTA_DATA_CMD
  if (strcmp(command, "get gfsk") == 0) {   // the last time on the GFSK side channel: sent, heard, noise
    radio_driver.formatFskStats(reply, 150);
    return true;
  }
#if SIDE_FSK_TEST
  if (strcmp(command, "gfsk test") == 0) {   // does the radio finish a GFSK packet: no repeater needed, normal settings after it
    if (temp_radio_until || _ui_side || _deep_sleep) {
      strcpy(reply, "Error, the radio is in use");
    } else if (!_tx_allowed || isSending()) {
      strcpy(reply, _tx_allowed ? "Error, sending, try again" : "Error, sending is off");
    } else {
      radio_driver.fskSelfTest(reply, 150);
      radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    }
    return true;
  }
#endif
#endif
  if (_ui_side && memcmp(command, "tempradio ", 10) == 0) {
    strcpy(reply, "Error, the radio is in use by the device");
    return true;
  }
  if (strcmp(command, "tempradio off") == 0) {
    temp_radio_until = 0;
    radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    radio_driver.suspendRxDuty(false);
    strcpy(reply, "OK");
    return true;
  }
  if (memcmp(command, "tempradio ", 10) == 0) {
    char tmp[48];
    StrHelper::strncpy(tmp, &command[10], sizeof(tmp));
    const char *parts[5];
    // comma separated like upstream's repeater command; app builds before 2026-11-20 sent spaces
    int num = mesh::Utils::parseTextParts(tmp, parts, 5, strchr(tmp, ',') ? ',' : ' ');
    float freq = num > 0 ? strtof(parts[0], nullptr) : 0.0f;
    float bw = num > 1 ? strtof(parts[1], nullptr) : 0.0f;
    int sf = num > 2 ? atoi(parts[2]) : -1;
    int cr = num > 3 ? atoi(parts[3]) : -1;
    int mins = num > 4 ? atoi(parts[4]) : 0;
    if (!_cli_from_app || !_serial->isConnected()) {
      strcpy(reply, "Error, only from the connected app");   // it goes back when the app is gone
    } else if (freq >= 150.0f && freq <= 2500.0f
        && ((sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7.0f && bw <= 500.0f) || (sf == 0 && cr >= 0 && cr <= 8 && bw >= 4.8f && bw <= 250.0f))
        && mins > 0 && mins <= 60 && radio_driver.paramsSupported(freq, bw, (uint8_t)sf, (uint8_t)cr)) {
      radio_driver.suspendRxDuty(true);   // no rx duty cycle while on the side channel (as on repeaters)
      radio_driver.setParams(freq, bw, (uint8_t)sf, (uint8_t)cr);
      if (SIDE_FSK && sf == 0 && !radio_driver.isFsk()) {   // the chip refused GFSK: it is on LoRa again, say so
        temp_radio_until = 0;
        radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
        radio_driver.suspendRxDuty(false);
        strcpy(reply, "Error, the radio refused GFSK");
        return true;
      }
      temp_radio_until = futureMillis(mins * 60000UL);
      sprintf(reply, "OK - temp params for %d mins", mins);
    } else {
      strcpy(reply, "Error, invalid params");
    }
    return true;
  }
#ifdef PIN_BUZZER
  if (strcmp(command, "get buzzer") == 0) {
    sprintf(reply, "> %s", _prefs.buzzer_quiet ? "off" : "on");
    return true;
  }
  if (memcmp(command, "set buzzer ", 11) == 0) {
    if (strcmp(&command[11], "on") == 0 || strcmp(&command[11], "off") == 0) {
      _prefs.buzzer_quiet = strcmp(&command[11], "off") == 0;
      savePrefs();
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: state must be on or off");
    }
    return true;
  }
#endif

  if (memcmp(command, "set pin ", 8) == 0) {
    // as CMD_SET_DEVICE_PIN: 0 (default/random) or exactly 6 digits without a leading zero. The BLE stack
    // needs a 6-character PIN; "012345" would become 12345 and lock every phone out until a USB reset.
    const char* arg = &command[8];
    bool all_digits = (*arg != 0);
    for (const char* p = arg; *p; p++) {
      if (*p < '0' || *p > '9') { all_digits = false; break; }
    }
    if (!all_digits) {
      strcpy(reply, "Error: pin must be 0 or 100000..999999");
      return true;
    }
    long pin = atol(arg);
    if (strcmp(arg, "0") == 0 || (strlen(arg) == 6 && pin >= 100000 && pin <= 999999)) {
      _prefs.ble_pin = (uint32_t)pin;
      savePrefs();
      sprintf(reply, "> pin is now %06lu", (unsigned long)_prefs.ble_pin);
    } else {
      strcpy(reply, "Error: pin must be 0 or 100000..999999");
    }
    return true;
  }
  if (strcmp(command, "set ble.name") == 0) {
    _prefs.ble_name[0] = 0;
    savePrefs();
    sprintf(reply, "> BLE name reset to %s%s (reboot to apply)", BLE_NAME_PREFIX, _prefs.node_name);
    return true;
  }
  if (memcmp(command, "set ble.name ", 13) == 0) {
    if (AdvertDataParser::isValidName(&command[13])) {
      StrHelper::strncpy(_prefs.ble_name, &command[13], sizeof(_prefs.ble_name));
      savePrefs();
      sprintf(reply, "> BLE name is now %s (reboot to apply)", _prefs.ble_name);
    } else {
      strcpy(reply, "Error, bad chars");
    }
    return true;
  }
  if (strcmp(command, "get ble.name") == 0) {
    if (_prefs.ble_name[0]) {
      sprintf(reply, "> %s", _prefs.ble_name);
    } else {
      sprintf(reply, "> %s%s", BLE_NAME_PREFIX, _prefs.node_name);
    }
    return true;
  }

#ifdef ENABLE_WIFI_INTERFACE
  if (memcmp(command, "set wifi.ssid ", 14) == 0) {
    StrHelper::strncpy(_prefs.wifi_ssid, &command[14], sizeof(_prefs.wifi_ssid));
    savePrefs();
    sprintf(reply, "> wifi.ssid is now %s (set wifi.pwd too, then reboot)", _prefs.wifi_ssid);
    return true;
  }
  if (memcmp(command, "set wifi.pwd ", 13) == 0) {
    StrHelper::strncpy(_prefs.wifi_pwd, &command[13], sizeof(_prefs.wifi_pwd));
    savePrefs();
    strcpy(reply, "> wifi.pwd updated (reboot to apply)");
    return true;
  }
  if (strcmp(command, "get wifi.pwd") == 0) {
    sprintf(reply, "> %s", _prefs.wifi_pwd);
    return true;
  }
  if (strcmp(command, "set wifi.clear") == 0) {
    _prefs.wifi_ssid[0] = 0;
    _prefs.wifi_pwd[0] = 0;
    savePrefs();
    strcpy(reply, "> wifi config cleared (reboot to apply)");
    return true;
  }
  if (strcmp(command, "get wifi.ssid") == 0) {
    sprintf(reply, "> %s", _prefs.getWifiSSID()[0] ? _prefs.getWifiSSID() : "(not set)");
    return true;
  }
  if (memcmp(command, "set wifi.enabled ", 17) == 0) {
    _prefs.wifi_enabled = atoi(&command[17]) ? 1 : 0;
    savePrefs();
    sprintf(reply, "> wifi.enabled is now %d (reboot to apply)", _prefs.wifi_enabled);
    return true;
  }
  if (strcmp(command, "get wifi.enabled") == 0) {
    sprintf(reply, "> %d", _prefs.wifi_enabled);
    return true;
  }
  if (strcmp(command, "get wifi.status") == 0) {
    strcpy(reply, WiFi.status() == WL_CONNECTED ? "> connected" : "> disconnected");
    return true;
  }
  if (strcmp(command, "get wifi.ip") == 0) {
    if (WiFi.status() == WL_CONNECTED) {
      sprintf(reply, "> %s", WiFi.localIP().toString().c_str());
    } else {
      strcpy(reply, "> (not connected)");
    }
    return true;
  }
#endif

  if (strcmp(command, "board") == 0) {
    strcpy(reply, board.getManufacturerName());
    return true;
  }

  if (strcmp(command, "bootloader") == 0) {   // as in CommonCLI: what INFO_UF2.TXT says
#if defined(NRF52_PLATFORM)
    formatBootloaderInfo(reply, 155);
#else
    strcpy(reply, "n/a (no UF2 bootloader)");
#endif
    return true;
  }

  if (strcmp(command, "ver") == 0) {
    sprintf(reply, "%s (Build: %s)", FIRMWARE_VERSION, FIRMWARE_BUILD_DATE);
    return true;
  }

  if (memcmp(command, "set adc.multiplier ", 19) == 0) {   // same as CommonCLI
    const char* arg = &command[19];
    while (*arg == ' ') arg++;
    if (!((*arg >= '0' && *arg <= '9') || *arg == '.')) {
      strcpy(reply, "Error, must be from 0 to 10");
      return true;
    }
    float mult = atof(arg);
    if (!(mult >= 0.0f && mult <= 10.0f)) {
      strcpy(reply, "Error, must be from 0 to 10");
    } else if (board.setAdcMultiplier(mult)) {
      _prefs.adc_multiplier = mult;
      savePrefs();
      if (mult == 0.0f) {
        strcpy(reply, "OK - using default board multiplier");
      } else {
        sprintf(reply, "OK - multiplier set to %.3f", mult);
      }
    } else {
      strcpy(reply, "Error: unsupported");
    }
    return true;
  }
  if (strcmp(command, "get adc.multiplier") == 0) {
    float mult = board.getAdcMultiplier();
    if (mult == 0.0f) {
      strcpy(reply, "Error: unsupported");
    } else {
      sprintf(reply, "> %.3f", mult);
    }
    return true;
  }

  if (strcmp(command, "get tz.offset") == 0) {
    float q = _prefs.tz_offset * 4;
    sprintf(reply, (q == (int)q && ((int)q & 1)) ? "> %.2f" : "> %.1f", _prefs.tz_offset);
    return true;
  }
  if (memcmp(command, "set tz.offset ", 14) == 0) {
    float tz = atof(&command[14]);
    if (!(tz >= -12 && tz <= 14)) {   // also catches nan
      strcpy(reply, "Error, must be from -12 to +14");
    } else {
      _prefs.tz_offset = tz;
      savePrefs();
      strcpy(reply, "OK");
    }
    return true;
  }
#ifdef DISPLAY_CLASS
#ifndef STM32_PLATFORM   // no UI that reads these prefs is built for STM32, and its flash is full
  auto parseUiInt = [](const char* arg, int& out) -> bool {
    char* end = nullptr;
    long v = strtol(arg, &end, 10);   // skips leading spaces
    if (end == arg) return false;
    while (*end == ' ') end++;
    if (*end != 0) return false;
    out = (int)v;
    return true;
  };
  if (memcmp(command, "set ui.show_clock ", 18) == 0) {
    int v;
    if (!parseUiInt(&command[18], v) || v < 0 || v > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      _prefs.ui_show_clock = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> now %d", _prefs.ui_show_clock);
    }
    return true;
  }
  if (memcmp(command, "set ui.auto_off_delay ", 22) == 0) {
    int v;
    if (!parseUiInt(&command[22], v) || v < 0) {
      strcpy(reply, "Error, must be >= 0");
    } else {
      _prefs.ui_auto_off_delay = (uint32_t)v;
      savePrefs();
      sprintf(reply, "> now %lu seconds", (unsigned long)_prefs.ui_auto_off_delay);
    }
    return true;
  }
  if (memcmp(command, "set ui.backlight_delay ", 23) == 0) {
    int v;
    if (!parseUiInt(&command[23], v)) {
      strcpy(reply, "Error, missing value");
    } else {
      _prefs.ui_backlight_delay = v;
      savePrefs();
      if (_prefs.ui_backlight_delay >= 0)
        sprintf(reply, "> now %ld seconds", (long)_prefs.ui_backlight_delay);
      else if (_prefs.ui_backlight_delay == -1)
        sprintf(reply, "> now always on (-1)");
      else
        sprintf(reply, "> now disabled (<-1)");
    }
    return true;
  }
  if (memcmp(command, "set ui.backlight_on_keys ", 25) == 0) {
    int v;
    if (!parseUiInt(&command[25], v) || v < 0 || v > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      _prefs.ui_backlight_on_keys = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> now %d", _prefs.ui_backlight_on_keys);
    }
    return true;
  }
  if (memcmp(command, "set ui.backlight_on_msgs ", 25) == 0) {
    int v;
    if (!parseUiInt(&command[25], v) || v < 0 || v > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      _prefs.ui_backlight_on_msgs = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> now %d", _prefs.ui_backlight_on_msgs);
    }
    return true;
  }
  if (memcmp(command, "set ui.auto_off_blank ", 22) == 0) {
    int v;
    if (!parseUiInt(&command[22], v) || v < 0 || v > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      _prefs.ui_auto_off_blank = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> now %d", _prefs.ui_auto_off_blank);
    }
    return true;
  }
  if (memcmp(command, "set ui.auto_off_keep_msgs ", 26) == 0) {
    int v;
    if (!parseUiInt(&command[26], v) || v < 0 || v > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      _prefs.ui_auto_off_keep_msgs = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> now %d", _prefs.ui_auto_off_keep_msgs);
    }
    return true;
  }
  if (memcmp(command, "set ui.max_partial ", 19) == 0) {
    int v;
    if (!parseUiInt(&command[19], v) || v < 0 || v > 255) {
      strcpy(reply, "Error, must be 0..255");
    } else {
      _prefs.ui_max_partial = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> now %d (applied at next screen wakeup)", _prefs.ui_max_partial);
    }
    return true;
  }
  if (memcmp(command, "set ui.nd_name ", 15) == 0) {
    int v;
    if (!parseUiInt(&command[15], v) || v < 0 || v > 1) {
      strcpy(reply, "Error, must be 0 or 1");
    } else {
      _prefs.ui_nd_name = (uint8_t)v;
      savePrefs();
      sprintf(reply, "> ui.nd_name is now %d", _prefs.ui_nd_name);
    }
    return true;
  }
  if (memcmp(command, "set ui.gps_action ", 18) == 0) {
    const char* v = &command[18];
    while (*v == ' ') v++;
    if (*v == 0) {
      strcpy(reply, "Error, missing value");
      return true;
    }
    _prefs.ui_gps_action = (memcmp(v, "once", 4) == 0 || memcmp(v, "trigger", 7) == 0 || *v == '1') ? 1 : 0;   // anything else: toggle
    savePrefs();
    sprintf(reply, "> now %s", _prefs.ui_gps_action ? "once" : "toggle");
    return true;
  }
  if (isExactCmd(command, "get ui.gps_action")) {
    sprintf(reply, "> %s", _prefs.ui_gps_action ? "once" : "toggle");
    return true;
  }
  if (isExactCmd(command, "get ui.show_clock")) {
    sprintf(reply, "> %d", _prefs.ui_show_clock);
    return true;
  }
  if (isExactCmd(command, "get ui.auto_off_delay")) {
    sprintf(reply, "> %lu seconds", (unsigned long)_prefs.ui_auto_off_delay);
    return true;
  }
  if (isExactCmd(command, "get ui.backlight_delay")) {
    if (_prefs.ui_backlight_delay >= 0)
      sprintf(reply, "> %ld seconds", (long)_prefs.ui_backlight_delay);
    else if (_prefs.ui_backlight_delay == -1)
      sprintf(reply, "> always on (-1)");
    else
      sprintf(reply, "> disabled (<-1)");
    return true;
  }
  if (isExactCmd(command, "get ui.backlight_on_keys")) {
    sprintf(reply, "> %d", _prefs.ui_backlight_on_keys);
    return true;
  }
  if (isExactCmd(command, "get ui.backlight_on_msgs")) {
    sprintf(reply, "> %d", _prefs.ui_backlight_on_msgs);
    return true;
  }
  if (isExactCmd(command, "get ui.auto_off_blank")) {
    sprintf(reply, "> %d", _prefs.ui_auto_off_blank);
    return true;
  }
  if (isExactCmd(command, "get ui.auto_off_keep_msgs")) {
    sprintf(reply, "> %d", _prefs.ui_auto_off_keep_msgs);
    return true;
  }
  if (isExactCmd(command, "get ui.max_partial")) {
    sprintf(reply, "> %d", _prefs.ui_max_partial);
    return true;
  }
  if (isExactCmd(command, "get ui.nd_name")) {
    sprintf(reply, "> %d", _prefs.ui_nd_name);
    return true;
  }
#endif   // STM32_PLATFORM
#endif

  return false;  // not handled
}

void MyMesh::checkCLIRescueCmd() {
  int len = strlen(cli_command);
  // `cli_command` must stay NUL-terminated within its bounds. If it ever isn't,
  // strlen() above can return >= sizeof(cli_command) and the loop below would
  // then index past the buffer, so clamp defensively.
  if (len >= (int)sizeof(cli_command)) {
    cli_command[0] = 0;
    len = 0;
  }
  while (Serial.available() && len < sizeof(cli_command)-1) {
    char c = Serial.read();
    if (c != '\n') {
      cli_command[len++] = c;
      cli_command[len] = 0;
    }
    Serial.print(c);  // echo
  }
  if (len == sizeof(cli_command)-1) {  // buffer full: treat as a completed line
    cli_command[sizeof(cli_command)-2] = '\r';  // place end-of-line marker inside the buffer
    cli_command[sizeof(cli_command)-1] = 0;     // keep the buffer NUL-terminated
  }

  if (len > 0 && cli_command[len - 1] == '\r') {  // received complete line
    cli_command[len - 1] = 0;  // replace newline with C string null terminator

    reply_buf[0] = 0;
    if (handleCommand(cli_command, 0, reply_buf)) {
      // command was handled, print reply output
      Serial.print("  "); Serial.print(reply_buf); Serial.println();
    } else if (strcmp(cli_command, "rebuild") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        _store->saveMainIdentity(self_id);
        savePrefs();
        saveContacts();
        saveChannels();
        Serial.println("  > erase and rebuild done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (strcmp(cli_command, "erase") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        Serial.println("  > erase done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (strcmp(cli_command, "ls") == 0 || memcmp(cli_command, "ls ", 3) == 0) {

      // get path from command e.g: "ls /adafruit"; plain "ls" lists the root
      const char *path = cli_command[2] ? &cli_command[3] : "/";
      while (*path == ' ') path++;
      if (*path == 0) path = "/";

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }
      Serial.printf("Listing files in %s\n", path);

      // log each file and directory
      if (!is_fs2) {
        File root = _store->openRead(path);
        if (root) {
          File file = root.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  UserData%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] UserData%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root.openNextFile();
          }
          root.close();
        }
      }

      if (is_fs2 || strlen(path) == 0 || strcmp(path, "/") == 0) {
        if (_store->getSecondaryFS() != nullptr) {
          File root2 = _store->openRead(_store->getSecondaryFS(), path);
          if (root2) {
            File file = root2.openNextFile();
            while (file) {
              if (file.isDirectory()) {
                Serial.printf("[dir]  ExtraFS%s/%s\n", path, file.name());
              } else {
                Serial.printf("[file] ExtraFS%s/%s (%d bytes)\n", path, file.name(), file.size());
              }
              // move to next file
              file = root2.openNextFile();
            }
            root2.close();
          }
        }
      }
    } else if (memcmp(cli_command, "cat ", 4) == 0) {

      // get path from command e.g: "cat /contacts3"
      const char *path = &cli_command[4];

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0 && _store->getSecondaryFS() != nullptr) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      } else {
        Serial.println("Invalid path provided, must start with UserData/ or ExtraFS/ (when there is one)");
        cli_command[0] = 0;
        return;
      }

      // log file content as hex
      File file = is_fs2 ? _store->openRead(_store->getSecondaryFS(), path) : _store->openRead(path);
      if (file) {

        // print the content as hex in small pieces: a stack buffer the size of the file
        // (eg. 50KB of contacts) would overflow the stack
        uint8_t buffer[64];
        int n;
        while ((n = file.read(buffer, sizeof(buffer))) > 0) {
          mesh::Utils::printHex(Serial, buffer, n);
        }
        Serial.print("\n");

        file.close();

      }

    } else if (memcmp(cli_command, "rm ", 3) == 0) {
      // get path from command e.g: "rm /adv_blobs"
      const char *path = &cli_command[3];
      MESH_DEBUG_PRINTLN("Removing file: %s", path);
      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }
      // ensure path is not empty, or root dir
      if (strlen(path) == 0 || strcmp(path, "/") == 0) {
        Serial.println("Invalid path provided");
      } else {

        // remove file
        bool removed;
        if (is_fs2) {
          MESH_DEBUG_PRINTLN("Removing file from ExtraFS: %s", path);
          removed = _store->removeFile(_store->getSecondaryFS(), path);
        } else {
          MESH_DEBUG_PRINTLN("Removing file from UserData: %s", path);
          removed = _store->removeFile(path);
        }
        if(removed){
          Serial.println("File removed");
        } else {
          Serial.println("Failed to remove file");
        }

      }

    } else if (strcmp(cli_command, "reboot") == 0) {
      board.reboot();  // doesn't return
    } else {
      Serial.println("  Error: unknown command");
    }

    cli_command[0] = 0;  // reset command buffer
  }
}

void MyMesh::checkSerialInterface() {
  size_t len = _serial->checkRecvFrame(cmd_frame);
  if (len > 0) {
    handleCmdFrame(len);
  } else if (_iter_started              // check if our ContactsIterator is 'running'
             && !_serial->isWriteBusy() // don't spam the Serial Interface too quickly!
  ) {
    ContactInfo contact;
    if (_iter.hasNext(this, contact)) {
      if (contact.lastmod > _iter_filter_since && !isContactBlocked(contact)) { // apply the 'since' filter; blocked contacts are hidden
        writeContactRespFrame(RESP_CODE_CONTACT, contact);
        if (contact.lastmod > _most_recent_lastmod) {
          _most_recent_lastmod = contact.lastmod; // save for the RESP_CODE_END_OF_CONTACTS frame
        }
      }
    } else { // EOF
      out_frame[0] = RESP_CODE_END_OF_CONTACTS;
      memcpy(&out_frame[1], &_most_recent_lastmod,
             4); // include the most recent lastmod, so app can update their 'since'
      _serial->writeFrame(out_frame, 5);
      _iter_started = false;
    }
  //} else if (!_serial->isWriteBusy()) {
  //  checkConnections();    // TODO - deprecate the 'Connections' stuff
  }
}

void MyMesh::loop() {
  BaseChatMesh::loop();

  pollUserActivity();
  signalLoop();
#ifndef NO_DIAGNOSE
  diag.loop();
#endif

  if (_cli_rescue) {
    checkCLIRescueCmd();
  } else {
    checkSerialInterface();
#ifndef NO_PHONE_LOCATION
    phoneLocationLoop();
#endif
#if defined(ENABLE_WIFI_INTERFACE) && defined(RP2040_PLATFORM) && !defined(ENABLE_USB_INTERFACE)
    // RP2040 WiFi builds are headless and have no way into the rescue CLI (that needs a
    // display + long-press), so serve config commands on the otherwise unused USB serial
    checkCLIRescueCmd();
#endif
  }

#ifdef OFFLINE_QUEUE_PERSIST
  if (_offline_flush_at && millisHasNowPassed(_offline_flush_at)) flushOfflineTakes();
#endif
#ifdef BACK_ADVERT
  backAdvertLoop();
#endif
#ifdef TELEMETRY_HISTORY
  historyLoop();
#endif

  // is there are pending dirty contacts write needed?
  if (dirty_contacts_expiry && millisHasNowPassed(dirty_contacts_expiry)) {
    saveContacts();
    dirty_contacts_expiry = 0;
  }

  if (temp_radio_until && (millisHasNowPassed(temp_radio_until) || !_serial->isConnected())) {   // ran out, or app gone
    temp_radio_until = 0;
    radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
    radio_driver.suspendRxDuty(false);
  }
  if (sign_data && _serial && !_serial->isConnected()) {
    free(sign_data);
    sign_data = NULL;
    sign_data_len = 0;
  }
#if defined(NRF52_PLATFORM)
  static bool trial_done = false;
  if (!trial_done && millis() > TRIAL_CONFIRM_MILLIS) {   // ran this long without a crash: kept
    trial_done = true;
#ifdef WITH_COMPANION_OTA
    ota_target.confirm();   // first: it keeps a cached trial flag for the OTA INFO
#endif
    OtaTrial::confirm();
  }
#endif
#ifdef WITH_COMPANION_OTA
  otaLoop();
#endif
}

#ifdef WITH_COMPANION_OTA
void MyMesh::otaInit() {
#ifdef FIRMWARE_ENV
  formatOtaIdent(ota_ident, sizeof(ota_ident), FIRMWARE_VERSION, FIRMWARE_BUILD_DATE, FIRMWARE_COMMIT, FIRMWARE_ENV,
                 board.getManufacturerName());
#else
  formatOtaIdent(ota_ident, sizeof(ota_ident), FIRMWARE_VERSION, FIRMWARE_BUILD_DATE, FIRMWARE_COMMIT, NULL,
                 board.getManufacturerName());
#endif
#ifdef QSPI_STORAGE
  if (ota_qspi.begin()) ota_target.setQspi(&ota_qspi);
#endif
  lora_ota.setIdent(ota_ident);
  lora_ota.setEnabled(true);   // only the app on this link can reach it (the phone is paired, or on USB)
  // no side radio: nothing goes over LoRa
  lora_ota.setRadioCheck([](void*, const OtaRadioParams& p) { (void)p; return false; }, NULL);
  lora_ota.setPowerCheck([](void*) {
    uint16_t mv = board.getBattMilliVolts();   // 0 or very low: the board cannot measure it
    return mv < 1000 || mv >= OTA_MIN_BATT_MV;
  }, NULL);
}

void MyMesh::otaAction() {
  switch (lora_ota.takeAction()) {
  case LoraOta::ACT_COMMIT:
    ota_commit_at = futureMillis(OTA_COMMIT_DELAY);
    break;
  case LoraOta::ACT_RESTORE_RADIO:
    ota_commit_at = 0;   // an ABORT after END: no reboot
    break;
  default:
    break;
  }
}

void MyMesh::otaLoop() {
  if (lora_ota.checkTimeout(millis())) otaAction();
  if (ota_commit_at && millisHasNowPassed(ota_commit_at)) {
    ota_commit_at = 0;
    flushPendingWrites();
#ifdef OFFLINE_QUEUE_PERSIST
    if (_offline_flush_at) flushOfflineTakes();
#endif
    lora_ota.commit();   // does not return when it works
    MESH_DEBUG_PRINTLN("Companion OTA: could not boot the new image");
    otaAction();
  }
}
#endif

#define OFFLINE_QUEUE_FILE  "/offline_q"

static bool writeUIFile(DataStore* store, const char* filename, const uint8_t* head, int head_len,
                        const uint8_t* body, int body_len) {
  File f = store->openDataWrite(filename);
  if (!f) return false;
  bool ok = f.write(head, head_len) == (size_t)head_len && (body_len == 0 || f.write(body, body_len) == (size_t)body_len);
  f.close();
  if (ok) {
    uint32_t expected = (uint32_t)head_len + (uint32_t)body_len;
    File check = store->openRead(store->getDataFS(), filename);
    ok = check && check.size() == expected;
    if (check) check.close();
  }
  return ok;
}

// through a temp file, so a reset while writing keeps the previous version
bool MyMesh::saveUIData(const char* filename, const uint8_t* head, int head_len, const uint8_t* body, int body_len) {
  FILESYSTEM* fs = _store->getDataFS();
  char tmp[48];
  snprintf(tmp, sizeof(tmp), "%s.tmp", filename);
  if (writeUIFile(_store, tmp, head, head_len, body, body_len)) {
    fs->remove(filename);
    if (fs->rename(tmp, filename)) return true;
  }
  fs->remove(tmp);
  if (writeUIFile(_store, filename, head, head_len, body, body_len)) return true;   // no room for a copy
  removeUIData(filename);
  return false;
}

int MyMesh::loadUIData(const char* filename, uint8_t* dest, int max_len, int offset) {
  FILESYSTEM* fs = _store->getDataFS();
  char tmp[48];
  snprintf(tmp, sizeof(tmp), "%s.tmp", filename);
  if (!fs->exists(filename) && fs->exists(tmp)) fs->rename(tmp, filename);   // a reset between remove and rename
  File f = _store->openRead(_store->getDataFS(), filename);
  if (!f) return -1;
  int n = (offset == 0 || f.seek(offset)) ? f.read(dest, max_len) : 0;
  f.close();
  return n < 0 ? 0 : n;
}

void MyMesh::removeUIData(const char* filename) {
  _store->removeFile(_store->getDataFS(), filename);
}

// Messages the app has not fetched yet. The queue lives in RAM; its file keeps it over a power
// off. With OFFLINE_QUEUE_PERSIST the file is a log written as the queue changes (one small append
// per message, the fetches in batches), so not even a reset, a crash or a flat battery loses a
// message before the app has it; the file goes once the app has fetched everything. Without the
// flag it is a snapshot written at hibernate.
// Format: magic, then records: ADD len bytes | TAKE n (from the head) | DROP pos (overflow).
#define OFFLINE_LOG_MAGIC  0x324C514FUL   // "OQL2"
#define OQ_ADD   1
#define OQ_TAKE  2
#define OQ_DROP  3
#ifndef OFFLINE_TAKE_FLUSH_MILLIS
  #define OFFLINE_TAKE_FLUSH_MILLIS  3000   // fetches are written this long after the last one
#endif

bool MyMesh::appendOfflineLog(const uint8_t* rec, int len, const uint8_t* body, int body_len) {
  FILESYSTEM* fs = _store->getDataFS();
  bool fresh = !fs->exists(OFFLINE_QUEUE_FILE);
  File f = _store->openDataAppend(OFFLINE_QUEUE_FILE);
  if (!f) return false;
  uint32_t magic = OFFLINE_LOG_MAGIC;
  bool ok = (!fresh || f.write((uint8_t*)&magic, 4) == 4) && f.write(rec, len) == (size_t)len &&
            (body_len == 0 || f.write(body, body_len) == (size_t)body_len);
  f.close();
  // a cut-off record would end the replay there: write the queue as it is in RAM instead
  if (!ok) ok = writeOfflineSnapshot();
  return ok;
}

bool MyMesh::writeOfflineQueueTo(const char* filename) {
  File f = _store->openDataWrite(filename);
  if (!f) return false;
  uint32_t magic = OFFLINE_LOG_MAGIC;
  bool ok = f.write((uint8_t*)&magic, 4) == 4;
  uint32_t expected = 4;
  for (int i = 0; ok && i < offline_queue_len; i++) {
    uint8_t rec[2] = { OQ_ADD, offline_queue[i].len };
    ok = f.write(rec, 2) == 2 && f.write(offline_queue[i].buf, rec[1]) == rec[1];
    expected += 2 + rec[1];
  }
  f.close();
  if (ok) {
    File check = _store->openRead(_store->getDataFS(), filename);
    ok = check && check.size() == expected;
    if (check) check.close();
  }
  return ok;
}

// the whole queue as ADD records, through a temp file so a reset never leaves half a queue; with
// no room for the copy (the filesystem also holds the contacts) it is rewritten in place
bool MyMesh::writeOfflineSnapshot() {
  FILESYSTEM* fs = _store->getDataFS();
  if (offline_queue_len == 0) { fs->remove(OFFLINE_QUEUE_FILE); return true; }
  const char* tmp = OFFLINE_QUEUE_FILE ".tmp";
  if (writeOfflineQueueTo(tmp)) {
    fs->remove(OFFLINE_QUEUE_FILE);
    if (fs->rename(tmp, OFFLINE_QUEUE_FILE)) return true;
  }
  fs->remove(tmp);
  return writeOfflineQueueTo(OFFLINE_QUEUE_FILE);
}

void MyMesh::logOfflineAdd(int dropped_pos) {
#ifdef OFFLINE_QUEUE_PERSIST
  if (flushOfflineTakes()) return;   // snapshot already wrote the current RAM queue (drop + add included)
  if (dropped_pos >= 0) {
    uint8_t rec[3] = { OQ_DROP, (uint8_t)(dropped_pos & 0xFF), (uint8_t)(dropped_pos >> 8) };
    FILESYSTEM* fs = _store->getDataFS();
    bool fresh = !fs->exists(OFFLINE_QUEUE_FILE);
    File f = _store->openDataAppend(OFFLINE_QUEUE_FILE);
    bool ok = false;
    if (f) {
      uint32_t magic = OFFLINE_LOG_MAGIC;
      ok = (!fresh || f.write((uint8_t*)&magic, 4) == 4) && f.write(rec, 3) == 3;
      f.close();
    }
    if (!ok) {
      writeOfflineSnapshot();
      return;   // snapshot already includes the new frame
    }
  }
  Frame& fr = offline_queue[offline_queue_len - 1];
  uint8_t rec[2] = { OQ_ADD, fr.len };
  appendOfflineLog(rec, 2, fr.buf, fr.len);
#endif
}

void MyMesh::logOfflineTake() {
#ifdef OFFLINE_QUEUE_PERSIST
  _offline_taken++;
  if (offline_queue_len == 0) {   // all fetched: nothing left to keep
    _store->getDataFS()->remove(OFFLINE_QUEUE_FILE);
    _offline_taken = 0;
    _offline_flush_at = 0;
  } else {
    _offline_flush_at = futureMillis(OFFLINE_TAKE_FLUSH_MILLIS);
  }
#endif
}

bool MyMesh::flushOfflineTakes() {
#ifdef OFFLINE_QUEUE_PERSIST
  _offline_flush_at = 0;
  if (_offline_taken == 0) return false;
  uint8_t rec[3] = { OQ_TAKE, (uint8_t)(_offline_taken & 0xFF), (uint8_t)(_offline_taken >> 8) };
  _offline_taken = 0;
  File f = _store->openRead(_store->getDataFS(), OFFLINE_QUEUE_FILE);
  uint32_t log_size = f ? f.size() : 0;
  if (f) f.close();
  // the log grows with every message; rewrite it as the queue alone once fetched ones take 8 KB
  uint32_t live = 4;
  for (int i = 0; i < offline_queue_len; i++) live += 2 + offline_queue[i].len;
  if (log_size > live + 8192) {
    writeOfflineSnapshot();
    return true;
  }
  FILESYSTEM* fs = _store->getDataFS();
  bool fresh = !fs->exists(OFFLINE_QUEUE_FILE);
  File af = _store->openDataAppend(OFFLINE_QUEUE_FILE);
  bool ok = false;
  if (af) {
    uint32_t magic = OFFLINE_LOG_MAGIC;
    ok = (!fresh || af.write((uint8_t*)&magic, 4) == 4) && af.write(rec, 3) == 3;
    af.close();
  }
  if (!ok) {
    writeOfflineSnapshot();
    return true;
  }
  return false;
#else
  return false;
#endif
}

// before a power off (hibernate, firmware update)
bool MyMesh::saveOfflineQueue() {
#ifdef OFFLINE_QUEUE_PERSIST
  flushOfflineTakes();   // the adds are on file already
  return true;
#else
  return writeOfflineSnapshot();
#endif
}

void MyMesh::loadOfflineQueue() {
  FILESYSTEM* fs = _store->getDataFS();
  const char* tmp = OFFLINE_QUEUE_FILE ".tmp";
  if (!fs->exists(OFFLINE_QUEUE_FILE) && fs->exists(tmp)) fs->rename(tmp, OFFLINE_QUEUE_FILE);   // a reset between remove and rename
  File f = _store->openRead(fs, OFFLINE_QUEUE_FILE);
  if (!f) return;
  uint32_t magic = 0;
  if (f.read((uint8_t*)&magic, 4) == 4 && magic == OFFLINE_LOG_MAGIC) {
    uint8_t rec[3];
    while (f.read(rec, 1) == 1) {   // a cut-off record (reset while writing) ends the replay
      if (rec[0] == OQ_ADD) {
        uint8_t len;
        if (f.read(&len, 1) != 1 || len == 0 || len > MAX_FRAME_SIZE) break;
        if (offline_queue_len >= OFFLINE_QUEUE_SIZE) {   // cannot happen with a matching build
          if (!f.seek(f.position() + len)) break;
          continue;
        }
        Frame& fr = offline_queue[offline_queue_len];
        if (f.read(fr.buf, len) != len) break;
        fr.len = len;
        offline_queue_len++;
      } else if (rec[0] == OQ_TAKE || rec[0] == OQ_DROP) {
        if (f.read(&rec[1], 2) != 2) break;
        int v = rec[1] | (rec[2] << 8);
        if (rec[0] == OQ_TAKE) {
          int n = v < offline_queue_len ? v : offline_queue_len;
          for (int i = 0; i + n < offline_queue_len; i++) offline_queue[i] = offline_queue[i + n];
          offline_queue_len -= n;
        } else if (v < offline_queue_len) {
          for (int i = v; i < offline_queue_len - 1; i++) offline_queue[i] = offline_queue[i + 1];
          offline_queue_len--;
        }
      } else {
        break;   // unknown record
      }
    }
  }
  f.close();
#ifdef OFFLINE_QUEUE_PERSIST
  writeOfflineSnapshot();   // start this session from a compact file (or none)
#else
  fs->remove(OFFLINE_QUEUE_FILE);   // once only: a later crash must not bring them back again
#endif
}

/* ------------------------------- diagnose ------------------------------- */

#ifndef NO_DIAGNOSE

MyMesh::DiagHost::DiagHost(MyMesh& mesh)
  : DiagnoseHostBase(&mesh, (SimpleMeshTables*)mesh.getTables(), mesh.getRTCClock(), &mesh._prefs.agc_reset_interval,
                     &mesh._prefs.rx_boosted_gain, &mesh._prefs.interference_threshold, &mesh._prefs.tx_power_dbm),
    m(mesh) { }

uint16_t MyMesh::DiagHost::battMv() { return board.getBattMilliVolts(); }

bool MyMesh::DiagHost::sendZeroHopAdvert() { return m.advert(false); }

int MyMesh::DiagHost::neighbours(DiagNeighbour* out, int max, uint32_t max_age_s) {
  int kept = 0, total = 0;
  for (int i = 0; i < NEIGHBOURS_MAX; i++) {
    const Neighbour& n = m._nbr[i];
    if (!n.heard) continue;
    uint32_t age = (millis() - n.heard) / 1000;
    if (age > max_age_s) continue;
    DiagNeighbour e = { n.hash, n.snr4, age };
    total++;
    diagOfferNeighbour(out, kept, max, e);
  }
  return total;
}

bool MyMesh::DiagHost::sendTrace1(uint8_t hash, uint32_t& tag) {
  uint32_t timeout;
  return m.sendTrace(&hash, 1, tag, timeout);
}

// a temporary radio (the OTA side channel), an update under way, or the radio asleep
bool MyMesh::DiagHost::busyForDiag() {
#ifdef WITH_COMPANION_OTA
  if (lora_ota.isActive() || m.ota_commit_at) return true;
#endif
  return m.temp_radio_until || m._ui_side || m._deep_sleep;
}

int MyMesh::DiagHost::fsFreeKb() {
  uint32_t total = m._store->getStorageTotalKb(), used = m._store->getStorageUsedKb();
  return total > 0 && total >= used ? (int)(total - used) : -1;
}

// the data store writes through a temporary file on nRF52 (saveFileSafely)
void MyMesh::DiagHost::saveResult(const char* text) {
  m._store->saveSmallFile(DIAG_FILE, (const uint8_t*)text, strlen(text));
}

bool MyMesh::DiagHost::loadResult(char* out, int max) {
  int n = m._store->loadSmallFile(DIAG_FILE, (uint8_t*)out, max - 1);
  if (n <= 0) return false;
  out[n] = 0;
  return true;
}
#endif   // NO_DIAGNOSE

bool MyMesh::advert(bool flood) {
  if (!_tx_allowed) return false;
  mesh::Packet* pkt;
  if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = createSelfAdvert(_prefs.node_name);
  } else {
    pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
  }
  if (!pkt) return false;
  if (flood) {   // as the app's "flood advert": the whole mesh learns about this node
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));
    sendFloodScoped(default_scope, pkt, 0);
  } else {
    sendZeroHop(pkt);
  }
  return true;
}

// To check if there is pending work
bool MyMesh::hasPendingWork() const {
  // a contacts write that is not due yet must not keep the CPU from sleeping until then
#ifdef WITH_COMPANION_OTA
  if (lora_ota.isActive() || ota_commit_at) return true;
#endif
  return _mgr->getOutboundTotal() > 0 || (dirty_contacts_expiry != 0 && millisHasNowPassed(dirty_contacts_expiry));
}

#ifdef TELEMETRY_HISTORY
#include <helpers/LppScan.h>

struct HistoryBuf {   // TelemetryHistory streams into a RAM buffer, written with one small-file save
  uint8_t* p;
  int len, max, pos;
  void write(const uint8_t* d, int n) { if (len + n <= max) { memcpy(p + len, d, n); } len += n; }
  int read(uint8_t* d, int n) { int k = pos + n <= len ? n : len - pos; if (k < 0) k = 0; memcpy(d, p + pos, k); pos += k; return k; }
};
#define HISTORY_FILE_MAX (int)(sizeof(TelemetryHistory) + 16)

void MyMesh::loadHistory() {
  uint8_t* buf = (uint8_t*)malloc(HISTORY_FILE_MAX);
  if (!buf) return;
  int n = _store->loadSmallFile(HISTORY_FILE, buf, HISTORY_FILE_MAX);
  if (n > 0) {
    HistoryBuf r = { buf, n, HISTORY_FILE_MAX, 0 };
    _history.load(r);
  }
  free(buf);
}

bool MyMesh::saveHistory() {
  uint8_t* buf = (uint8_t*)malloc(HISTORY_FILE_MAX);
  if (!buf) return false;
  HistoryBuf w = { buf, 0, HISTORY_FILE_MAX, 0 };
  _history.save(w);
  bool ok = w.len <= HISTORY_FILE_MAX && _store->saveSmallFile(HISTORY_FILE, buf, w.len);
  free(buf);
  return ok;
}

// every 10 minutes: battery, temperature (a sensor's, else the MCU's), noise, packets and airtime
void MyMesh::historyLoop() {
  if (millisHasNowPassed(_history_next)) {
    _history_next = futureMillis(TH_DAY_MINS * 60000UL);
    TelemetrySample s;
    TelemetryHistory::emptySample(s);
    uint16_t mv = board.getBattMilliVolts();
    if (mv >= 1000) s.v[TH_F_BATT_MV] = mv;
    if (mv >= 2000) s.v[TH_F_BATT_PCT] = gaugeVoltagePercent(mv);
    CayenneLPP lpp(64);
    sensors.querySensors(TELEM_PERM_ENVIRONMENT, lpp);
    int32_t raw;
    if (lppScanFirst(lpp.getBuffer(), lpp.getSize(), LPP_SCAN_TEMPERATURE, &raw)) {
      s.v[TH_F_TEMP_DC] = (int16_t)raw;
    } else {
      float t = board.getMCUTemperature();
      if (!isnan(t)) s.v[TH_F_TEMP_DC] = (int16_t)(t * 10);
    }
    if (lppScanFirst(lpp.getBuffer(), lpp.getSize(), LPP_SCAN_HUMIDITY, &raw)) s.v[TH_F_HUMIDITY] = (int16_t)(raw / 2);
    if (lppScanFirst(lpp.getBuffer(), lpp.getSize(), LPP_SCAN_BAROMETER, &raw)) s.v[TH_F_PRESSURE] = (int16_t)((uint16_t)raw - 9000);
    s.v[TH_F_NOISE_DBM] = (int16_t)_radio->getNoiseFloor();
    uint32_t rx = radio_driver.getPacketsRecv(), tx = radio_driver.getPacketsSent();
    uint32_t air = getTotalAirTime() / 1000;
    s.v[TH_F_RX] = (int16_t)(rx - _history_rx > 32767 ? 32767 : rx - _history_rx);
    s.v[TH_F_TX] = (int16_t)(tx - _history_tx > 32767 ? 32767 : tx - _history_tx);
    s.v[TH_F_AIR_TX_S] = (int16_t)(air - _history_air > 32767 ? 32767 : air - _history_air);
    _history_rx = rx; _history_tx = tx; _history_air = air;
    _history.add(s, getRTCClock()->getCurrentTime());
  }
  if (millisHasNowPassed(_history_save_at)) {
    _history_save_at = futureMillis(HISTORY_SAVE_MILLIS);
    bool d = _history.takeDirty();
    if (d && !saveHistory()) {
      _history.markDirty();
      _history_save_at = futureMillis(HISTORY_SAVE_MILLIS / 6);
    }
  }
}

// before a power off (hibernate, battery empty): the samples since the last hourly save
void MyMesh::saveHistoryNow() {
  saveHistory();
}
#endif

// ---------------------------------------------------------------- phone location
// Our Android app writes the phone's fix to a BLE characteristic of its own (src/helpers/PhoneLocation.h).
// It becomes our position (adverts, self info, the UI's distances) while we have no GPS fix of
// our own. Flash is written only when we moved more than 100 m, or 30 min after the last write when we
// moved at all (Petko 2026-12-31): a phone that sends every few minutes must not wear the flash.
// No advert is sent for it: the next normal advert carries it.

#ifdef NO_PHONE_LOCATION
// boards whose flash is full (e.g. Wio Tracker L1, which has its own GPS) and transports without it
bool MyMesh::phoneFix(double&, double&, uint32_t&) const { return false; }
#else
#ifndef PHONE_LOC_SAVE_METRES
#define PHONE_LOC_SAVE_METRES   100
#endif
#ifndef PHONE_LOC_SAVE_MINS
#define PHONE_LOC_SAVE_MINS     30
#endif
#define PHONE_LOC_MOVED_METRES  10      // below this the 30 min write is skipped (same place)

static float approxMetres(double lat1, double lon1, double lat2, double lon2) {
  // equirectangular: plenty for "more than 100 m"
  const double k = 0.017453292519943295;   // double: cos/sqrt are linked already (float ones would add code)
  double x = (lon2 - lon1) * k * cos((lat1 + lat2) * 0.5 * k);
  double y = (lat2 - lat1) * k;
  return (float)(sqrt(x * x + y * y) * 6371000.0);
}

bool MyMesh::ownGpsFix() const {
#if ENV_INCLUDE_GPS == 1
  LocationProvider* gps = sensors.getLocationProvider();
  return gps != NULL && gps->isGpsOn() && gps->isValid();
#else
  return false;
#endif
}

bool MyMesh::phoneFix(double& lat, double& lon, uint32_t& age_s) const {
  if (!_phone_valid) return false;
  lat = _phone_lat / 1000000.0;
  lon = _phone_lon / 1000000.0;
  age_s = (millis() - _phone_at) / 1000;
  return true;
}

void MyMesh::publishPhoneStatus() {
  uint8_t st[PHONE_LOC_STATUS_LEN] = { 1, _phone_state, 0xFF, 0xFF, _phone_writes, 0, 0, 0 };
  if (_phone_valid) {
    uint32_t age = (millis() - _phone_at) / 1000;
    if (age > 0xFFFE) age = 0xFFFE;
    st[2] = age & 0xFF;
    st[3] = age >> 8;
  }
  _serial->setPhoneLocationStatus(st, sizeof(st));
  _phone_status_at = millis();
}

void MyMesh::phoneLocationLoop() {
  uint8_t b[PHONE_LOC_WRITE_LEN];
  size_t n = _serial->takePhoneLocation(b, sizeof(b));
  if (n == 0) {
    if (_phone_valid && millis() - _phone_status_at >= 60000) publishPhoneStatus();   // keep the age current
    return;
  }
  _phone_writes++;
  int32_t lat, lon;
  uint16_t age = 0;
  if (n < 9 || b[0] != 1) {
    _phone_state = PHONE_LOC_REJECTED;
    publishPhoneStatus();
    return;
  }
  memcpy(&lat, &b[1], 4);
  memcpy(&lon, &b[5], 4);
  if (n >= 15) memcpy(&age, &b[13], 2);
  if (lat > 90000000 || lat < -90000000 || lon > 180000000 || lon < -180000000 || (lat == 0 && lon == 0) || age > 3600) {
    _phone_state = PHONE_LOC_REJECTED;
    publishPhoneStatus();
    return;
  }
  _phone_valid = true;
  _phone_lat = lat;
  _phone_lon = lon;
  _phone_at = millis() - (unsigned long)age * 1000UL;

  if (ownGpsFix()) {   // our own GPS has a fix: it wins (it writes sensors.node_lat itself)
    _phone_state = PHONE_LOC_OWN_GPS;
    publishPhoneStatus();
    return;
  }
  _phone_state = PHONE_LOC_USED;
  double dlat = lat / 1000000.0, dlon = lon / 1000000.0;
  sensors.node_lat = dlat;
  sensors.node_lon = dlon;
  if (n >= 11) {
    int16_t alt;
    memcpy(&alt, &b[9], 2);
    sensors.node_altitude = alt;
  }

  bool never = _prefs.node_lat == 0 && _prefs.node_lon == 0;
  float moved = never ? 1e9f : approxMetres(_prefs.node_lat, _prefs.node_lon, dlat, dlon);
  bool due = _phone_saved_at == 0 || millis() - _phone_saved_at >= (unsigned long)PHONE_LOC_SAVE_MINS * 60000UL;
  if (moved >= PHONE_LOC_SAVE_METRES || (due && moved >= PHONE_LOC_MOVED_METRES)) {
    savePrefs();   // takes sensors.node_lat/lon
    _phone_saved_at = millis();
  }
  publishPhoneStatus();
}
#endif
