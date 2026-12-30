#pragma once

// Desktop screen simulator: what UITask.cpp normally gets from MyMesh.h. A scripted mesh with a few
// contacts and channels; sending records the message and hands out ACK hashes.

#include <MeshCore.h>
#include <helpers/TxtDataHelpers.h>
#include <helpers/TelemetryHistory.h>
#include <Utils.h>
#include <Packet.h>
#include <helpers/filter/CompanionFilter.h>
#include <helpers/CompanionNodePrefs.h>
#include <helpers/ContactInfo.h>
#include <helpers/ChannelDetails.h>
#include <helpers/Diagnose.h>

#define FIRMWARE_VERSION     "v1.9.0-sim"
#define FIRMWARE_BUILD_DATE  "11 Oct 2026"
#define FIRMWARE_COMMIT      "abc1234"
#define TELEM_PERM_BASE         0x01
#define TELEM_PERM_LOCATION     0x02
#define TELEM_PERM_ENVIRONMENT  0x04
#define MAX_TEXT_LEN         (10*CIPHER_BLOCK_SIZE)
#define MSG_SEND_FAILED       0
#define MSG_SEND_SENT_FLOOD   1
#define MSG_SEND_SENT_DIRECT  2
#define MAX_ANON_CONTACTS     8
#define OUT_PATH_UNKNOWN      0xFF
#define MAX_LORA_TX_POWER     22
#define ADV_TYPE_NONE         0
#define ADV_TYPE_CHAT         1
#define ADV_TYPE_REPEATER     2
#define ADV_TYPE_ROOM         3
#define ADV_TYPE_SENSOR       4
#define CTL_TYPE_NODE_DISCOVER_REQ   0x80
#define CTL_TYPE_NODE_DISCOVER_RESP  0x90

inline mesh::Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
inline mesh::LocalIdentity::LocalIdentity() { memset(pub_key, 0, sizeof(pub_key)); }

struct AdvertPath {
  uint8_t pubkey_prefix[7];
  uint8_t path_len;
  char    name[32];
  uint32_t recv_timestamp;
  uint8_t path[MAX_PATH_SIZE];
};

// what UITask gets from MyMesh: the listener interface it implements
class MyMesh {
public:
  class Listener {
  public:
    virtual void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) = 0;
    virtual void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) = 0;
    virtual void onQueueSizeChanged(int msgcount) = 0;
    virtual void onACKRecv(uint32_t ack_crc) { }
    virtual void onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                             const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) { }
    virtual bool onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) { return false; }
    virtual void onControlDataRecv(const mesh::Packet* pkt) { }
    virtual void onMailboxDelivered(int count) { }
    virtual ~Listener() { }
  };
};

class SimMesh : public MyMesh {
public:
  mesh::LocalIdentity self_id;
  ContactInfo contacts[MAX_ANON_CONTACTS + 16];
  int num_contacts = 0;                     // without the anonymous slots
  ChannelDetails channels[MAX_GROUP_CHANNELS];
  AdvertPath recent[8];
  int num_recent = 0;
  bool tx_allowed = false;
  bool clock_approx = false;
  uint32_t ble_pin = 123456;
  uint32_t next_ack = 0x1000;
  uint32_t last_ack = 0;
  NodePrefs* prefs = NULL;
  char last_sent[200];

  ContactInfo* addContact(const char* name, uint8_t type, uint8_t key0, uint32_t lastmod, uint8_t path_len);
  void addChannel(int idx, const char* name);
  void addRecent(const char* name, uint32_t ts);

  bool isTxAllowed() const { return tx_allowed; }
  bool phoneFix(double&, double&, uint32_t&) const { return false; }   // no phone position in the simulator
  void setTxAllowed(bool on) { tx_allowed = on; }
  bool isClockApprox() const { return clock_approx; }
  void allowClockResync() { clock_approx = true; }
  bool getChannel(int idx, ChannelDetails& dest);
  int findChannelIdx(const mesh::GroupChannel& ch) {
    for (int i = 0; i < MAX_GROUP_CHANNELS; i++) if (memcmp(channels[i].channel.secret, ch.secret, sizeof(ch.secret)) == 0) return i;
    return -1;
  }
  ContactInfo* lookupContactByPubKey(const uint8_t* key, int prefix_len);
  bool getContactByIdx(uint32_t idx, ContactInfo& c);
  int getNumContacts() const { return num_contacts; }
  bool sendGroupMessage(uint32_t ts, mesh::GroupChannel& ch, const char* sender, const char* text, int len);
  int sendMessage(const ContactInfo& c, uint32_t ts, uint8_t attempt, const char* text, uint32_t& ack, uint32_t& timeout);
  int getRecentlyHeard(AdvertPath dest[], int max_num);
  bool advert(bool flood = false) { return tx_allowed; }
  void expectAck(uint32_t ack, ContactInfo* c) { }
  bool setRadioParams(float f, float bw, uint8_t sf, uint8_t cr) {
    if (prefs) { prefs->freq = f; prefs->bw = bw; prefs->sf = sf; prefs->cr = cr; }
    return true;
  }
  void savePrefs() { }
  int loadUIFile(const char*, uint8_t*, int) { return -1; }
  bool saveUIFile(const char*, const uint8_t*, int) { return true; }
  uint32_t getBLEPin() { return ble_pin; }
  void flushPendingWrites() { }
  bool saveUIData(const char*, const uint8_t*, int, const uint8_t*, int) { return true; }
  int loadUIData(const char*, uint8_t*, int, int = 0) { return -1; }
  void removeUIData(const char*) { }
  bool saveOfflineQueue() { return true; }
  TelemetryHistory history;
  const TelemetryHistory& getHistory() const { return history; }
  void saveHistoryNow() { }
  void enterCLIRescue() { }
  DiagnoseRunner& diagnose();   // fixed readings (sim_main.cpp): the Hardware > Diagnose screens
  void resetContactPath(ContactInfo& c) { c.out_path_len = OUT_PATH_UNKNOWN; }
  void setContactFav(ContactInfo& c, bool fav) { c.flags = (c.flags & ~0x01) | (fav ? 1 : 0); }
  // block list: the real filter class, kept in RAM only
  CompanionFilter cfilter;
  CompanionFilter& filter() { return cfilter; }
  CBlockResult blockContact(const ContactInfo& c) {   // as the firmware: the contact stays, hidden
    return cfilter.blockKey(c.id.pub_key);
  }
  bool isContactBlocked(const ContactInfo& c) const { return cfilter.isBlockedQuiet(c.id.pub_key); }
  bool unblockSlot(int slot) { return cfilter.c.removeBlockSlot(slot); }
  bool muteSender(const char* name) { if (!cfilter.c.addSenderName(name)) return false; cfilter.enabled = true; return true; }
  bool removeSenderSlot(int slot) {
    if (slot < 0 || slot >= FILTER_RULE_COUNT) return false;
    memset(&cfilter.c.sender_rules[slot], 0, sizeof(SenderRule));
    return true;
  }
  bool hideChannel(int idx) {
    if (idx < 0 || idx >= MAX_GROUP_CHANNELS || !channels[idx].name[0]) return false;
    uint32_t k;
    memcpy(&k, channels[idx].channel.secret, sizeof(k));
    return cfilter.hideChannel(k, channels[idx].name);
  }
  bool unhideSlot(int slot) { return cfilter.unhideSlot(slot); }
  bool isPrefixBlocked(const uint8_t* p, size_t n) const { return cfilter.isPrefixBlocked(p, n); }
  void setTxPower(int8_t dbm) { if (prefs) prefs->tx_power_dbm = dbm; }
  bool canRepeatHere() const {   // the Faketec build allows 869.495 and 869.618 MHz
    return !prefs || fabsf(prefs->freq - 869.495f) < 0.0005f || fabsf(prefs->freq - 869.618f) < 0.0005f;
  }
  bool setRepeat(bool on) {
    if (on && !canRepeatHere()) return false;
    if (prefs) prefs->setRepeatEn(on);
    return true;
  }
  // tools: the scenario answers traces and discover requests by hand
  uint32_t air_total = 0, last_tag = 0;
  uint32_t next_tag = 0x5000;
  unsigned long getTotalAirTime() const { return air_total; }
  bool sendTrace(const uint8_t*, uint8_t n, uint32_t& tag, uint32_t& timeout) {
    if (!tx_allowed || n == 0) return false;
    tag = last_tag = next_tag++;
    timeout = 3000;
    return true;
  }
  // signal bars (the scenario sets the reading)
  bool sig_known = false;
  int8_t sig_out4 = 0, sig_in4 = 0;
  bool signalShown() const { return tx_allowed; }
  bool signalReading(int8_t& o, int8_t& i) const { o = sig_out4; i = sig_in4; return sig_known; }
  bool sendNodeDiscover(uint32_t& tag) {
    if (!tx_allowed) return false;
    tag = last_tag = next_tag++;
    return true;
  }
  bool setChannelAndSave(int idx, const ChannelDetails& ch) {
    if (idx < 0 || idx >= MAX_GROUP_CHANNELS) return false;
    channels[idx] = ch;
    return true;
  }
  bool side_channel = false;   // a scene can pretend tempradio / LoRa OTA is on
  bool radioOnSideChannel() { return side_channel; }
  void setContactTelemTrusted(ContactInfo& c, bool trusted) {
    const uint8_t MASK = (TELEM_PERM_BASE | TELEM_PERM_LOCATION | TELEM_PERM_ENVIRONMENT) << 1;
    c.flags = (c.flags & ~MASK) | (trusted ? MASK : 0);
  }
  int uiSendLogin(const ContactInfo&, const char*, uint32_t& est) {
    if (!tx_allowed) return MSG_SEND_FAILED;
    est = 3000;
    return MSG_SEND_SENT_DIRECT;
  }
  int uiSendStatusReq(const ContactInfo&, uint32_t& tag, uint32_t& est) {
    if (!tx_allowed) return MSG_SEND_FAILED;
    tag = last_tag = next_tag++; est = 3000;
    return MSG_SEND_SENT_DIRECT;
  }
  int uiSendTelemetryReq(const ContactInfo&, uint32_t& tag, uint32_t& est) {
    if (!tx_allowed) return MSG_SEND_FAILED;
    tag = last_tag = next_tag++; est = 3000;
    return MSG_SEND_SENT_DIRECT;
  }
  int uiSendCliCmd(const ContactInfo&, const char*, uint32_t& est) {
    if (!tx_allowed) return MSG_SEND_FAILED;
    est = 3000;
    return MSG_SEND_SENT_DIRECT;
  }
};

extern SimMesh the_mesh;
