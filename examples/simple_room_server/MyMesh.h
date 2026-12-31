#pragma once

#include <Arduino.h>   // needed for PlatformIO
#include <Mesh.h>

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  #include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
  #include <LittleFS.h>
#elif defined(ESP32)
  #include <SPIFFS.h>
#endif

#include <helpers/ArduinoHelpers.h>
#include <helpers/StaticPoolPacketManager.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/IdentityStore.h>
#include <helpers/AdvertDataHelpers.h>
#include <helpers/TxtDataHelpers.h>
#include <helpers/CommonCLI.h>
#include <helpers/StatsFormatHelper.h>
#include <helpers/ClientACL.h>
#include <helpers/ReplyEchoGuard.h>
#include <helpers/RegionMap.h>
#include <helpers/RoutingPolicy.h>
#ifndef NO_DIAGNOSE
#include <helpers/DiagnoseHostBase.h>
#endif
#include <RTClib.h>
#include <target.h>

#ifndef NO_PACKET_FILTER
  #define WITH_PACKET_FILTER     // off until `filter on`; see docs/packet_filter.md
  #include <helpers/filter/FilterStore.h>
#endif

/* ------------------------------ Config -------------------------------- */

#ifndef FIRMWARE_BUILD_DATE
  #define FIRMWARE_BUILD_DATE   "3 Dec 2026"
#endif

#ifndef FIRMWARE_VERSION
  #define FIRMWARE_VERSION   "v1.19.0"
#endif

#ifndef LORA_FREQ
  #define LORA_FREQ   915.0
#endif
#ifndef LORA_BW
  #define LORA_BW     250
#endif
#ifndef LORA_SF
  #define LORA_SF     10
#endif
#ifndef LORA_CR
  #define LORA_CR      5
#endif
#ifndef LORA_TX_POWER
  #define LORA_TX_POWER  20
#endif

#ifndef ADVERT_NAME
  #define  ADVERT_NAME   "Test BBS"
#endif
#ifndef ADVERT_LAT
  #define  ADVERT_LAT  0.0
#endif
#ifndef ADVERT_LON
  #define  ADVERT_LON  0.0
#endif

#ifndef ADMIN_PASSWORD
  #define  ADMIN_PASSWORD  "password"
#endif

#ifndef MAX_UNSYNCED_POSTS
  #define MAX_UNSYNCED_POSTS    32
#endif

#ifndef SERVER_RESPONSE_DELAY
  #define SERVER_RESPONSE_DELAY   300
#endif

#ifndef TXT_ACK_DELAY
  #define TXT_ACK_DELAY     200
#endif

#ifndef POST_SYNC_DELAY_SECS
  #define POST_SYNC_DELAY_SECS   6
#endif

#define PACKET_LOG_FILE  "/packet_log"

#define MAX_POST_TEXT_LEN    (160-9)

// room server with a web page on the home Wi-Fi (docs/room_server_web.md): ESP32 only
#if defined(WITH_ROOM_WEB) && defined(ESP32)
  #define ROOM_WEB 1
  #include "RoomPostStore.h"
  #include "RoomMembers.h"
  #include "RoomCombine.h"
  #include "RoomAirtime.h"
  #include <helpers/TextPack.h>
  #include <helpers/RoomMulti.h>
  // one flooded post after a login that left no path to the member (0 = never flood a post). Waits first
  // for the reciprocal PATH the member's firmware sends to a flooded login answer.
  #ifndef ROOM_LOGIN_FLOOD_PUSH
    #define ROOM_LOGIN_FLOOD_PUSH   1
  #endif
  #define ROOM_LOGIN_FLOOD_WAIT_MILLIS   15000
  #define ROOM_ACK_RAW_LEN       12      // an ACK on the air, with a short path
  #define ROOM_PUSH_QUIET_MAX    15000   // ms
  static_assert(ROOM_MULTI_TEXT_MAX == MAX_POST_TEXT_LEN, "multi-post text size");
  static_assert(ROOM_MULTI_MAX_LEN <= MAX_PACKET_PAYLOAD, "multi-post fits reply_data");
  static_assert(ROOM_POST_TEXT_SIZE == MAX_POST_TEXT_LEN + 1, "post record text size");
  static_assert(MAX_CLIENTS >= ROOM_MAX_MEMBERS + 4, "members need ACL entries, admins too");

class SpiffsPostIO : public RoomPostIO {
  File _rd;                 // the segment read last stays open: opening a file is slow on SPIFFS
  uint32_t _rd_seg = 0;
  static void path(uint32_t seg, char* out) { sprintf(out, "/p_%lu", (unsigned long)seg); }
public:
  void close() { if (_rd) _rd.close(); }
  int list(uint32_t* out, int max) override;
  size_t size(uint32_t seg) override;
  bool read(uint32_t seg, size_t offset, void* buf, size_t len) override;
  bool append(uint32_t seg, const void* buf, size_t len) override;
  void remove(uint32_t seg) override;
};
#endif

struct PostInfo {
  mesh::Identity author;
  uint32_t post_timestamp;   // by OUR clock
  char text[MAX_POST_TEXT_LEN+1];
#if ROOM_WEB
  uint8_t multi_len;                   // not 0: `multi` is what to send, several posts (RoomMulti.h)
  uint8_t multi[ROOM_MULTI_MAX_LEN];   // post_timestamp is then the last one's
#endif
};

class MyMesh : public mesh::Mesh, public CommonCLICallbacks {
  FILESYSTEM* _fs;
  uint32_t last_millis;
  uint64_t uptime_millis;
  unsigned long next_local_advert, next_flood_advert;
  bool _logging;
  bool region_load_active;
  NodePrefs _prefs;
  TransportKeyStore key_store;
  RegionMap region_map, temp_map;
  ClientACL acl;
  ReplyEchoGuard _reply_echo;
  CommonCLI _cli;
  unsigned long dirty_contacts_expiry;
  uint8_t reply_data[MAX_PACKET_PAYLOAD];
  unsigned long next_push;
  uint16_t _num_posted, _num_post_pushes;
  int next_client_idx;  // for round-robin polling
  int next_post_idx;
#if ROOM_WEB
  SpiffsPostIO _post_io;
  RoomPostStore _store;      // the posts: in flash, with a RAM index
  RoomMembers _members;
  RoomHeardList _heard;
  unsigned long _next_expire = 0;
  RoomAirtime _push_air;
  bool _clock_synced = false;     // set from the internet, a CLI command or a hardware clock
  bool _push_over_budget = false;
  // after a push the air is left to it and its ACK: sending to the next member meanwhile would drown the ACK
  unsigned long _push_sent_at = 0;
  uint32_t _push_quiet_ms = 0;    // 0 = not waiting

  uint32_t uptimeMinute() const { return (uint32_t)(uptime_millis / 60000); }
  void wakeOnAdvert(const mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp);
  void learnFloodPath(ClientInfo* client, const mesh::Packet* packet);
  void pathChanged(ClientInfo* client);
  void oweFloodPush(ClientInfo* client);
  bool floodPushDue(const ClientInfo* client) const;
  bool roomSetPerm(const char* args, char* reply);

  void roomBegin();
  void roomLoop();
  void saveMembers();
  void reconcileMembers();
  void addMemberClient(const uint8_t* key);
  void removeMemberClient(const uint8_t* key);
  uint32_t backlogFloor() const;
  bool roomAllows(const ClientInfo* client) const;
  bool nextUnsynced(ClientInfo* client, uint32_t now, PostInfo& post);
  const char* authorName(const uint8_t* key) const;   // "" when not known
  void appendPost(char* out, size_t& len, const RoomPostRec& r, bool& fits) const;
  void noteTextCap(ClientInfo* client, const uint8_t* data, size_t len, bool lower_only);
  int textCap(const ClientInfo* client) const;   // TEXT_CAP_*
  void noteHeard(const uint8_t* key, const char* name, uint8_t type, bool tried);
  bool handleRoomCommand(uint32_t sender_timestamp, char* command, char* reply);
  static const RoomMembers* _saved_members;   // for saveFilter()
#else
  PostInfo posts[MAX_UNSYNCED_POSTS];   // cyclic queue
#endif
  CayenneLPP telemetry;
  RegionEntry* load_stack[8];
  RegionEntry* recv_pkt_region;
  TransportKey default_scope;
  unsigned long set_radio_at, revert_radio_at;
  float pending_freq;
  float pending_bw;
  uint8_t pending_sf;
  uint8_t pending_cr;
  int  matching_peer_indexes[MAX_CLIENTS];
#ifdef WITH_PACKET_FILTER
  PacketFilter filter;
  void handleFilterCommand(char* command, char* reply);
  static bool filterKnowsKey(void* ctx, const uint8_t* key4);
  static uint32_t filterAirtime(void* ctx, int raw_len);
#endif

#ifndef NO_DIAGNOSE
  // `diagnose`: the engine is shared (helpers/Diagnose.h); these are the parts only this node knows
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
    uint32_t uptimeS() override;
  };
  DiagHost diag_host{*this};
  DiagnoseRunner diag{diag_host};
  // repeaters heard with no hop between (their advert), for `diagnose`: 1-byte hash, SNR x 4, millis heard (0 = empty)
  struct DiagNbr { uint8_t hash; int8_t snr4; unsigned long heard; };
  DiagNbr diag_nbr[8];
#endif

  bool addPost(ClientInfo* client, const char* postData);
  bool storePost(const mesh::Identity& author, const char* postData);   // false: not stored (flash)
  bool pushPostToClient(ClientInfo* client, PostInfo& post);   // false: not sent
  uint8_t getUnsyncedCount(ClientInfo* client);
  bool processAck(const uint8_t *data);
  mesh::Packet* createSelfAdvert();
  File openAppend(const char* fname);
  int handleRequest(ClientInfo* sender, uint32_t sender_timestamp, uint8_t* payload, size_t payload_len);

protected:
  float getAirtimeBudgetFactor() const override {
    return _prefs.airtime_factor;
  }

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;
  void logRx(mesh::Packet* pkt, int len, float score) override;
  void logTx(mesh::Packet* pkt, int len) override;
  void logTxFail(mesh::Packet* pkt, int len) override;

  int calcRxDelay(float score, uint32_t air_time) const override;
  const char* getLogDateTime() override;
  uint32_t getRetransmitDelay(const mesh::Packet* packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet* packet) override;

  int getInterferenceThreshold() const override {
    return _prefs.interference_threshold;
  }
  bool getCADEnabled() const override {
    return _prefs.cad_enabled;
  }
  int getAGCResetInterval() const override {
    return ((int)_prefs.agc_reset_interval) * 4000;   // milliseconds
  }
  uint8_t getExtraAckTransmitCount() const override {
    return _prefs.multi_acks;
  }

  mesh::DispatcherAction onRecvPacket(mesh::Packet* pkt) override;
#if !defined(NO_DIAGNOSE) || ROOM_WEB
  void onAdvertRecv(mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp, const uint8_t* app_data, size_t app_data_len) override;
#endif
#ifndef NO_DIAGNOSE
  void onTraceRecv(mesh::Packet* packet, uint32_t tag, uint32_t auth_code, uint8_t flags, const uint8_t* path_snrs, const uint8_t* path_hashes, uint8_t path_len) override;
#endif

  bool allowPacketForward(const mesh::Packet* packet) override;
  void onAnonDataRecv(mesh::Packet* packet, const uint8_t* secret, const mesh::Identity& sender, uint8_t* data, size_t len) override;
  int searchPeersByHash(const uint8_t* hash) override ;
  void getPeerSharedSecret(uint8_t* dest_secret, int peer_idx) override;
  void onPeerDataRecv(mesh::Packet* packet, uint8_t type, int sender_idx, const uint8_t* secret, uint8_t* data, size_t len) override;
  bool onPeerPathRecv(mesh::Packet* packet, int sender_idx, const uint8_t* secret, uint8_t* path, uint8_t path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onAckRecv(mesh::Packet* packet, uint32_t ack_crc) override;

#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    if (sensors.getSettingByKey("gps_interval") != nullptr) {
      // gps_interval was introduced only for EnvironmentSensorManager
      // and has little interest ... kept only as a legacy
      char interval[11];
      snprintf(interval, sizeof(interval), "%lu", (unsigned long)_prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval);
    }
    _prefs.getGpsPrefs()->apply(sensors);
  }
#endif

  void sendFloodReply(mesh::Packet* packet, unsigned long delay_millis, uint8_t path_hash_size);

public:
  MyMesh(mesh::MainBoard& board, mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng, mesh::RTCClock& rtc, mesh::MeshTables& tables);

  void begin(FILESYSTEM* fs);
  void addSystemPost(const char* postData);

  const char* getFirmwareVer() override { return FIRMWARE_VERSION; }
  const char* getBuildDate() override { return FIRMWARE_BUILD_DATE; }
  const char* getRole() override { return "room_server"; }
  const char* getNodeName() { return _prefs.node_name; }
  NodePrefs* getNodePrefs() {
    return &_prefs;
  }

  void savePrefs() override {
#ifndef NO_DIAGNOSE
    diag.onPrefsSave();   // a `diagnose` test value must not be written
#endif
    _cli.savePrefs(_fs);
  }

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis, uint8_t path_hash_size);

  // CommonCLICallbacks
  void applyTempRadioParams(float freq, float bw, uint8_t sf, uint8_t cr, int timeout_mins) override;
  bool tempRadioSupported(float freq, float bw, uint8_t sf, uint8_t cr) override;
  bool formatFileSystem() override;
  void sendSelfAdvertisement(int delay_millis, bool flood) override;
  void updateAdvertTimer() override;
  void updateFloodAdvertTimer() override;

  void setLoggingOn(bool enable) override { _logging = enable; }

  void eraseLogFile() override {
    _fs->remove(PACKET_LOG_FILE);
  }

  void dumpLogFile() override;
  void setTxPower(int8_t power_dbm) override;
  bool setRxBoostedGain(bool enable) override;

  void formatNeighborsReply(char *reply) override {
    strcpy(reply, "not supported");
  }
  void formatStatsReply(char *reply) override;
  void formatRadioStatsReply(char *reply) override;
  void formatPacketStatsReply(char *reply) override;
  void startRegionsLoad() override;
  bool saveRegions() override;
  void onDefaultRegionChanged(const RegionEntry* r) override;

  mesh::LocalIdentity& getSelfId() override { return self_id; }

  static bool saveFilter(ClientInfo* client);

  void saveIdentity(const mesh::LocalIdentity& new_id) override;
  void clearStats() override;
  void handleCommand(uint32_t sender_timestamp, char* command, char* reply);
  void loop();

#if ROOM_WEB
  // for the web page: only ever called from loop() (RoomWeb runs its requests there)
  void webPosts(String& out, uint32_t since, uint32_t before);
  void webMembers(String& out);
  void webStatus(String& out);
  void webFlush();                                                                       // before a restart
  void clockSynced();                                                                    // the clock was just set
  const char* webPost(const char* name, const char* text);                               // NULL = ok, else why not
  const char* webMember(const char* action, const char* key_hex, const char* name);      // NULL = ok, else why not
  const char* webSetInvite(bool on);
#endif
};
