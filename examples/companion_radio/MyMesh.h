#pragma once

#include <Arduino.h>
#include <Mesh.h>

/*------------ Frame Protocol --------------*/
#define FIRMWARE_VER_CODE 14

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE "3 Dec 2026"
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "v1.19.0"
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include "DataStore.h"
#include <helpers/CompanionNodePrefs.h>

#include <RTClib.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/BaseSerialInterface.h>
#include <helpers/PhoneLocation.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#ifndef NO_DIAGNOSE
#include <helpers/DiagnoseHostBase.h>
#endif
#include <target.h>

/* ---------------------------------- CONFIGURATION ------------------------------------- */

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
#ifndef MAX_LORA_TX_POWER
#define MAX_LORA_TX_POWER LORA_TX_POWER
#endif

#ifndef MAX_CONTACTS
#define MAX_CONTACTS 100
#endif

#ifndef OFFLINE_QUEUE_SIZE
#define OFFLINE_QUEUE_SIZE 16
#endif

#ifndef BLE_NAME_PREFIX
#define BLE_NAME_PREFIX "MeshCore-"
#endif

#include <helpers/BaseChatMesh.h>
#include <helpers/TransportKeyStore.h>
#ifndef NO_PACKET_FILTER
  #define WITH_PACKET_FILTER     // off until `filter on` or "Block" in the menu; see docs/packet_filter.md
  #include <helpers/filter/CompanionFilter.h>
#endif
#ifdef TELEMETRY_HISTORY
  #include <helpers/TelemetryHistory.h>
#endif
#include <helpers/MeshEventListener.h>
#if defined(COMPANION_OTA) && defined(NRF52_PLATFORM)
  // CMD_OTA_REQUEST: the app's LoRa OTA packets (delta or whole image) over this Bluetooth / USB link, staged
  // and checked as on a repeater: a broken write leaves the running firmware as it was. Off by default (-D
  // COMPANION_OTA builds it in, about 19 KB): the app updates a companion with the Bluetooth DFU, and a full
  // companion build has no room for a second image anyway. Without it the command answers "disabled".
  #define WITH_COMPANION_OTA
  #include <helpers/LoraOta.h>
  #ifndef FIRMWARE_COMMIT
    #define FIRMWARE_COMMIT   "local"
  #endif
#endif

/* -------------------------------------------------------------------------------------- */

#define REQ_TYPE_GET_STATUS             0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE             0x02
#define REQ_TYPE_GET_TELEMETRY_DATA     0x03

#ifndef CLOCK_VALID_EPOCH
  #define CLOCK_VALID_EPOCH  1735689600UL   // 2025-01-01: anything earlier means "no clock yet"
#endif
#define CLOCK_MAX_EPOCH      2082758400UL   // 2036-01-01: an advert claiming later is ignored
#ifndef CLOCK_ADVERT_AGREE
  #define CLOCK_ADVERT_AGREE  600            // seconds two adverts may differ by to set the clock
#endif
// Copied from simple_repeater
#define CTL_TYPE_NODE_DISCOVER_REQ      0x80
#define CTL_TYPE_NODE_DISCOVER_RESP     0x90

struct AdvertPath {
  uint8_t pubkey_prefix[7];
  uint8_t path_len;
  char    name[32];
  uint32_t recv_timestamp;
  uint8_t path[MAX_PATH_SIZE];
};

class MyMesh : public BaseChatMesh, public DataStoreHost {
public:
  using Listener = MeshEventListener;

  MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store);

  void begin();
  void startInterface(BaseSerialInterface &serial);
  void setListener(MeshEventListener* listener) { _listener = listener; }

  const char *getNodeName();
  NodePrefs *getNodePrefs();
  uint32_t getBLEPin();
  void setBLEPin(uint32_t active_pin);

  void loop();
  void handleCmdFrame(size_t len);
  bool advert(bool flood = false);   // false = neighbours only (zero hop)
  int  getRecentlyHeard(AdvertPath dest[], int max_num);

  void enterCLIRescue() override;
  void saveBeforePowerOff() override {
    flushPendingWrites();
    saveOfflineQueue();
#ifdef TELEMETRY_HISTORY
    saveHistoryNow();
#endif
  }
  void savePrefs() override {
#ifndef NO_DIAGNOSE
    diag.onPrefsSave();   // a `diagnose` test value must not be written
#endif
    _prefs.node_lat = sensors.node_lat;
    _prefs.node_lon = sensors.node_lon;
    if (!_store->savePrefs(_prefs) && _listener) _listener->onStorageFull();
    _prefs.clearDirty();
  }

protected:
  float getAirtimeBudgetFactor() const override;
  int getInterferenceThreshold() const override;
  bool getCADEnabled() const override;
  bool allowTransmit() const override { return _tx_allowed; }
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000;   // milliseconds
  }
  int calcRxDelay(float score, uint32_t air_time) const override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;
  uint8_t getExtraAckTransmitCount() const override;
  bool filterRecvFloodPacket(mesh::Packet* packet) override;
  bool allowPacketForward(const mesh::Packet* packet) override;

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis);
  void sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis=0) override;

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  bool isAutoAddEnabled() const override;
  bool shouldAutoAddContactType(uint8_t type) const override;
  bool shouldOverwriteWhenFull() const override;
  uint8_t getAutoAddMaxHops() const override;
  void onContactsFull() override;
  void onContactOverwrite(const uint8_t* pub_key) override;
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t app_data_len) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onContactPathUpdated(const ContactInfo &contact) override;
  ContactInfo* processAck(const uint8_t *data) override;
  void queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt, uint32_t sender_timestamp,
                    const uint8_t *extra, int extra_len, const char *text);

  void onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                     const char *text) override;
  void onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text) override;
  void onCLICommandRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text, char* reply) override;
  void onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const uint8_t *sender_prefix, const char *text) override;
  void onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                            const char *text) override;
  void onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                         const uint8_t *data, size_t data_len) override;

  uint8_t onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                           uint8_t len, uint8_t *reply) override;
  void onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) override;
  void onControlDataRecv(mesh::Packet *packet) override;
  void onRawDataRecv(mesh::Packet *packet) override;
  void onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;

  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override;
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override;
  void onSendTimeout() override;

  // DataStoreHost methods
  bool onContactLoaded(const ContactInfo& contact) override { return addContact(contact); }
  bool getContactForSave(uint32_t idx, ContactInfo& contact) override { return getContactByIdx(idx, contact); }
  bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) override { return setChannel(channel_idx, ch); }
  bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) override { return getChannel(channel_idx, ch); }

  void clearPendingReqs() {
    pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0;
  }

public:
  // Phone location (our Android app writes it, see src/helpers/PhoneLocation.h): used as our position
  // when we have no GPS fix of our own. true = there is one; age in seconds since the phone took it.
  bool phoneFix(double& lat, double& lon, uint32_t& age_s) const;

#ifdef WITH_PACKET_FILTER
  // The receive filter and block list (see docs/packet_filter.md). The UI edits it through these.
  CompanionFilter& filter() { return _cfilter; }
  bool saveFilter();                                 // written only when it changed
  CBlockResult blockContact(const ContactInfo& contact);   // block list; the contact stays stored but hidden; saved (not when full)
  // A blocked contact is kept (its DMs are still decrypted and acknowledged, then dropped) but never shown:
  // not to the phone app, not in the UI lists. Does not count a hit.
  bool isContactBlocked(const ContactInfo& c) const { return _cfilter.isBlockedQuiet(c.id.pub_key); }
  uint32_t visibleContactCount();                    // getNumContacts() without the blocked ones
  bool unblockSlot(int slot);
  bool muteSender(const char* name);                 // a sender rule on the exact name; saved
  bool hideChannel(int channel_idx);                 // this channel is not shown here, but still repeated; saved
  bool unhideSlot(int slot);
  bool removeSenderSlot(int slot);
  bool isPrefixBlocked(const uint8_t* prefix, size_t len) const { return _cfilter.isPrefixBlocked(prefix, len); }
#else
  bool isPrefixBlocked(const uint8_t*, size_t) const { return false; }
  bool isContactBlocked(const ContactInfo&) const { return false; }
  uint32_t visibleContactCount() { return getNumContacts(); }
#endif
  // small UI-owned files (e.g. quick replies) on the primary filesystem
  int loadUIFile(const char* filename, uint8_t* dest, int max_len) { return _store->loadSmallFile(filename, dest, max_len); }
  bool saveUIFile(const char* filename, const uint8_t* src, int len) { return _store->saveSmallFile(filename, src, len); }

  // transmit gate (e.g. until the user confirms an antenna is fitted); receiving is unaffected
  void resetContactPath(ContactInfo& contact);   // next message floods and learns a new path
  void setContactFav(ContactInfo& contact, bool fav);   // flags bit 0, as the app sets it; saved lazily
  // a temporary radio (tempradio / LoRa OTA) or deep sleep: the UI must not retune the radio (band scan)
  bool radioOnSideChannel() const;
  void pushContactToApp(const ContactInfo& contact);   // the app gets the changed contact (flags)
  void setContactTelemTrusted(ContactInfo& contact, bool trusted);   // flags bits 1..3 (base/loc/env telemetry)
  void uiSetDefaultScope(const char* name);   // the region of what we send, without the '#'; "" = none
  static void uiScopeKey(const char* name, uint8_t key[16]);
  int uiSendRequest(const ContactInfo& contact, const uint8_t* data, uint8_t len, uint32_t& tag, uint32_t& est_timeout);   // the answer: onUnhandledResponse()
  int uiSendLogin(const ContactInfo& contact, const char* password, uint32_t& est_timeout);
  int uiSendStatusReq(const ContactInfo& contact, uint32_t& tag, uint32_t& est_timeout);
  int uiSendTelemetryReq(const ContactInfo& contact, uint32_t& tag, uint32_t& est_timeout);
  int uiSendCliCmd(const ContactInfo& contact, const char* cmd, uint32_t& est_timeout);
  // straight to the contact, whatever path is kept for it; the answer comes to onUnhandledResponse()
  int uiSendZeroHopRequest(const ContactInfo& contact, const uint8_t* data, uint8_t len, uint32_t& tag, uint32_t& est_timeout);
  // a temporary radio of the UI's own, until uiMeshChannel(): it does not need the app, and meanwhile the app cannot send
  bool uiSideChannel(float freq, float bw, uint8_t sf, uint8_t cr);
  void uiMeshChannel();
  bool uiPushToApp(const uint8_t* data, size_t len);   // PUSH_CODE_UI_FRAME; false = no app, or its queue is full
  void setTxPower(int8_t dbm);                    // applied at once and saved
  bool setRadioParams(float freq, float bw, uint8_t sf, uint8_t cr);   // checked, applied and saved
  bool setRepeat(bool on);                        // false: not allowed on this frequency
  bool canRepeatHere() const { return isValidClientRepeatFreq((uint32_t)(_prefs.freq * 1000.0f + 0.5f)); }
  // a sent message's ACK: the app gets PUSH_CODE_SEND_CONFIRMED and the ACK is not flooded on
  void expectAck(uint32_t ack, ContactInfo* contact);
  bool isClockApprox() const { return _clock_approx; }   // time taken from an advert, not the phone
  void allowClockResync() { _clock_approx = true; }      // the next time from the phone is taken even if it is earlier
  bool isTxAllowed() const { return _tx_allowed; }
  // the strongest repeater heard directly in the last max_age_ms (its 1-byte hash); false = none
  bool bestNeighbour(uint8_t& hash, unsigned long max_age_ms) const;
  // a trace to it got no answer (not a repeater, or gone): the next best is asked, until it is heard again
  void forgetNeighbour(uint8_t hash);
  void setTxAllowed(bool on) { _tx_allowed = on; }

  // ---- signal bars (every companion UI): a one-hop trace to the strongest repeater heard directly
  // brings the SNR it heard us with (out) and the SNR we heard its answer with (in), x 4.
  // true = a reading younger than 30 min; false = none or too old (the bars show empty)
  bool signalReading(int8_t& out4, int8_t& in4) const override;
  // the bars are shown: a screen is present, the setting is on and transmit is allowed
  bool signalShown() const override;
  // set from main.cpp with the result of display.begin(): false for headless builds and when the screen is not found
  void setHasScreen(bool on) { _has_screen = on; }

  // ---- power save (every companion UI). Activity = a button (the UI calls noteUserActivity()),
  // a connected app, or external power. Step 1 (ui_ps1: 1/2/4 h/off) stops the signal trace;
  // step 2 (ui_ps2: 6/12/24 h/off) is deep sleep: radio and Bluetooth off until a button.
  void noteUserActivity() { _last_activity = millis(); _wake_requested = true; }
  bool powerEconomy() const;           // step 1 reached
  bool deepSleepDue() const;           // step 2 reached and not sleeping yet
  bool inDeepSleep() const { return _deep_sleep; }
  void setDeepSleep(bool on);          // main.cpp turns the radio and Bluetooth off/on around it
  bool wakeRequested() const;          // in deep sleep: a button or external power since it began
  void pollUserActivity();             // also called from main.cpp's deep sleep loop

#ifdef TELEMETRY_HISTORY
  const TelemetryHistory& getHistory() const { return _history; }
  void saveHistoryNow();
#endif

  // UI data kept over a power off (e.g. message history), on the contacts filesystem
  bool saveUIData(const char* filename, const uint8_t* head, int head_len, const uint8_t* body, int body_len);
  int loadUIData(const char* filename, uint8_t* dest, int max_len, int offset = 0);   // -1 = missing
  void removeUIData(const char* filename);
  // messages the app has not fetched yet: kept over a power off, restored at start-up
  bool saveOfflineQueue();   // before a power off
  void loadOfflineQueue();
  int getOfflineQueueLen() const { return offline_queue_len; }

  // encoder UI tools
  bool setChannelAndSave(int idx, const ChannelDetails& ch);   // a channel added or removed on the device
  // TRACE along 1-byte repeater hashes (direct route); the result comes to Listener::onTraceRecv
  bool sendTrace(const uint8_t* hashes, uint8_t n, uint32_t& tag, uint32_t& est_timeout);
  // zero-hop request: repeaters in range answer (Listener::onControlDataRecv) with how well they heard it
  bool sendNodeDiscover(uint32_t& tag);
#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    if (_prefs.gps_interval > 0 &&
        sensors.getSettingByKey("gps_interval") != nullptr) {
      char interval[11];
      snprintf(interval, sizeof(interval), "%lu", (unsigned long)_prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval);
    }
    _prefs.getGpsPrefs()->apply(sensors);
  }
#endif

  // `diagnose` (CLI, and the UI's Hardware menu): what the engine needs from this node
#ifndef NO_DIAGNOSE
  DiagnoseRunner& diagnose() { return diag; }
#endif

  // To check if there is pending work
  bool hasPendingWork() const;
  // write contact changes still waiting for the lazy save (before reboot or power off)
  void flushPendingWrites() {
    if (dirty_contacts_expiry) {
      saveContacts();
      dirty_contacts_expiry = 0;
    }
  }

private:
#ifndef NO_DIAGNOSE
  class DiagHost : public DiagnoseHostBase {
    MyMesh& m;
  public:
    DiagHost(MyMesh& mesh);
    uint16_t battMv() override;
    bool sendZeroHopAdvert() override;
    int neighbours(DiagNeighbour* out, int max, uint32_t max_age_s) override;
    bool sendTrace1(uint8_t hash, uint32_t& tag) override;
    void extraStatus(char* out, int max) override { out[0] = 0; }
    bool busyForDiag() override;
    int fsFreeKb() override;
    void saveResult(const char* text) override;
    bool loadResult(char* out, int max) override;
  };
  DiagHost diag_host{*this};
  DiagnoseRunner diag{diag_host};
#endif

  // the same message again (a sender's retry, or a copy a repeater kept for us): sender key + timestamp
  #define RECENT_MSG_TABLE_SIZE  32
  struct RecentMsg { uint8_t key[4]; uint32_t timestamp; };
  RecentMsg recent_msgs[RECENT_MSG_TABLE_SIZE];
  int next_recent_msg;
  bool isRepeatedMsg(const ContactInfo &from, uint32_t sender_timestamp);

  void writeOKFrame();
  void writeErrFrame(uint8_t err_code);
  void writeDisabledFrame();
  void writeContactRespFrame(uint8_t code, const ContactInfo &contact);
  void updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len);
  void addToOfflineQueue(const uint8_t frame[], int len);
  int getFromOfflineQueue(uint8_t frame[]);
  int getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) override { 
    return _store->getBlobByKey(key, key_len, dest_buf);
  }
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], int len) override {
    return _store->putBlobByKey(key, key_len, src_buf, len);
  }

  void checkCLIRescueCmd();
  bool handleCommand(const char* text, uint32_t sender_timestamp, char* reply);
  void checkSerialInterface();
  bool isValidClientRepeatFreq(uint32_t f) const;

  // helpers, short-cuts
  void saveChannels() { if (!_store->saveChannels(this) && _listener) _listener->onStorageFull(); }
  void saveContacts();

#ifdef WITH_PACKET_FILTER
  CompanionFilter _cfilter;
  uint8_t _cfilter_hidden[MAX_HASH_SIZE];   // hash of the message let through only so it could be repeated
  bool _cfilter_hidden_set = false;
  bool cfilterFlood(mesh::Packet* packet);
  bool cfilterHidden(const mesh::Packet* packet);
  bool cfilterChannelMsg(const mesh::GroupChannel& channel, const mesh::Packet* pkt, uint32_t timestamp, const char* text);
  bool cfilterChannelData(const mesh::GroupChannel& channel);
  void loadCFilter();
#endif

  DataStore* _store;
  NodePrefs _prefs;
  uint32_t pending_login;
  uint32_t pending_status;
  uint32_t pending_telemetry, pending_discovery;   // pending _TELEMETRY_REQ
  uint32_t pending_req;   // pending _BINARY_REQ
  BaseSerialInterface *_serial;
  MeshEventListener* _listener;

  ContactsIterator _iter;
  uint32_t _iter_filter_since;
  uint32_t _most_recent_lastmod;
  uint32_t _active_ble_pin;
  bool _iter_started;
  bool _cli_rescue;
  bool _clock_approx;
#ifndef NO_PHONE_LOCATION
  // phone location: the newest accepted fix (RAM) and what was last written to flash
  bool _phone_valid;
  int32_t _phone_lat, _phone_lon;
  unsigned long _phone_at;            // millis() when the phone took it
  uint8_t _phone_state;               // PHONE_LOC_*
  uint8_t _phone_writes;              // writes handled, in the status for the app
  unsigned long _phone_saved_at;
  unsigned long _phone_status_at;
  void phoneLocationLoop();
  bool ownGpsFix() const;
  void publishPhoneStatus();
#endif
  uint32_t _clock_cand_ts;            // CLOCK_FROM_ADVERT: an advert's time waiting for a second one
  unsigned long _clock_cand_at;
  uint8_t _clock_cand_key[4];
  uint16_t _offline_taken;            // fetched by the app, not yet written to the queue file
  unsigned long _offline_flush_at;
  bool appendOfflineLog(const uint8_t* rec, int len, const uint8_t* body, int body_len);
  bool writeOfflineQueueTo(const char* filename);
  bool writeOfflineSnapshot();
  void logOfflineAdd(int dropped_pos);
  void logOfflineTake();
  bool flushOfflineTakes();
  bool _tx_allowed;
  bool _cli_from_app = false;   // handleCommand() runs for the app's CMD_RUN_CLI_COMMAND (not the mesh)
  // repeaters heard directly (their zero-hop advert, or the last hop of a flood packet), for the
  // signal bars' trace: 1-byte hash, SNR x 4, millis heard (0 = empty slot)
  // signal trace state (see signalReading())
  int8_t _sig_out4, _sig_in4;
  bool _has_screen = false;
  bool _sig_known, _sig_waiting;
  unsigned long _sig_at, _sig_sent_at, _sig_deadline, _sig_retry_at;
  uint32_t _sig_tag;
  uint32_t _own_tags[4];   // tags of the last traces this node sent (UI, signal bars, app)
  uint8_t _own_tag_i;
  void noteOwnTrace(uint32_t tag) { _own_tags[_own_tag_i++ & 3] = tag; }
  bool isOwnTrace(uint32_t tag) const;
  uint8_t _sig_hash, _sig_fails;
  void signalLoop();
  // power save
  unsigned long _last_activity, _seen_input;
  bool _deep_sleep, _wake_requested;
  struct Neighbour { uint8_t hash; int8_t snr4; unsigned long heard; };
  #define NEIGHBOURS_MAX 8
  Neighbour _nbr[NEIGHBOURS_MAX];
  void noteNeighbour(uint8_t hash, int8_t snr4);
  void logRx(mesh::Packet* packet, int len, float score) override;
  void logTx(mesh::Packet* packet, int len) override;
#ifdef BACK_ADVERT
  unsigned long _back_repeater_heard;   // millis a repeater next to us was last heard (advert or traffic), 0 = not yet
  unsigned long _back_advert_at;        // millis of the last "I'm back" advert, 0 = none yet
  unsigned long _back_boot_advert;      // millis: the advert after start-up is due, 0 = sent
  unsigned long _mail_window_until;     // millis: direct messages with no hop now come from a mailbox
  int _mail_count;
  void noteRepeaterHeard();
  bool sendBackAdvert();
  void backAdvertLoop();
#endif
#ifdef TELEMETRY_HISTORY
  TelemetryHistory _history;
  unsigned long _history_next, _history_save_at;   // millis
  uint32_t _history_rx, _history_tx, _history_air;
  void historyLoop();
  void loadHistory();
  bool saveHistory();
#endif
  bool send_unscoped;   // force un-scoped flood (instead of using send_scope)
  char cli_command[80];
  char reply_buf[166];
  uint8_t app_target_ver;
  unsigned long cli_capture_until;   // millis, 0 = console replies go to the queue (CMD_CAPTURE_CLI_REPLIES)
  uint8_t *sign_data;
  uint32_t sign_data_len;
  unsigned long dirty_contacts_expiry;
  unsigned long temp_radio_until;   // millis, 0 = normal radio settings (see 'tempradio')
  bool _ui_side = false;            // uiSideChannel()
#ifdef WITH_COMPANION_OTA
  unsigned long ota_commit_at;      // millis, 0 = none: boot the new image then (after the END reply went out)
  char ota_ident[61];
  void otaInit();
  void otaLoop();
  void otaAction();
#endif

  TransportKey send_scope;

  uint8_t cmd_frame[MAX_FRAME_SIZE + 1];
  uint8_t out_frame[MAX_FRAME_SIZE + 1];
  CayenneLPP telemetry;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];

    bool isChannelMsg() const;
  };
  int offline_queue_len;
#ifdef OFFLINE_QUEUE_PSRAM
  Frame* offline_queue = nullptr;    // taken in begin(): the external memory does not work before setup()
#else
  Frame offline_queue[OFFLINE_QUEUE_SIZE];
#endif

  struct AckTableEntry {
    unsigned long msg_sent;
    uint32_t ack;
    uint8_t pub_prefix[6];
    bool has_contact;
  };
  #define EXPECTED_ACK_TABLE_SIZE 8
  AckTableEntry expected_ack_table[EXPECTED_ACK_TABLE_SIZE]; // circular table
  int next_ack_idx;

  #define ADVERT_PATH_TABLE_SIZE   16
  AdvertPath advert_paths[ADVERT_PATH_TABLE_SIZE]; // circular table
};

extern MyMesh the_mesh;
