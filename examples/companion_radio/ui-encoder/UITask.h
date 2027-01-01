#pragma once

// Companion UI for a rotary encoder + Back button, modelled on the Sony Ericsson CMD-Z7 jog dial:
//   turn = move / next status card, press = open / confirm, hold = quick or pop-up menu,
//   Back = one level up (screen off on standby), hold Back = standby from anywhere.
// Fast turns move several steps (acceleration). Writing uses a jog-dial keyboard with word
// prediction: when a word is suggested the cursor sits on it, and a press accepts it.

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/ui/UIScreen.h>
#include <helpers/SensorManager.h>
#include <helpers/MultiSerialInterface.h>
#include <Arduino.h>

#ifdef PIN_BUZZER
  #include <helpers/ui/buzzer.h>
#endif
#ifdef PIN_VIBRATION
  #include <helpers/ui/GenericVibration.h>
#endif

#include <helpers/ui/AbstractUITask.h>
#include <helpers/CompanionNodePrefs.h>

#ifndef UI_MSG_HISTORY
  #define UI_MSG_HISTORY  24
#endif

#define UI_QUICK_COUNT 10   // quick reply slots
#define UI_QUICK_LEN   64   // bytes per quick reply, including the terminator

// direction / delivery state of a history entry
#define MSG_IN           0   // received
#define MSG_OUT_SENT     1   // sent to a channel: no delivery report exists
#define MSG_OUT_PENDING  2   // sent to a contact, waiting for its ACK
#define MSG_OUT_ACKED    3   // the contact confirmed it
#define MSG_OUT_FAILED   4   // no ACK in time

struct UIMsgEntry {
  uint32_t timestamp;
  uint8_t  path_len;
  bool     unread;
  uint8_t  state;       // MSG_IN / MSG_OUT_*
  char     from[32];    // conversation name: the contact or channel (also for sent messages)
  char     text[161];   // MAX_TEXT_LEN + 1
  uint8_t  src;         // MSG_SRC_*: who to answer
  uint8_t  channel_idx;
  uint8_t  pub_prefix[6];
  bool     mention;     // a channel message that names this node (@name)
  int8_t   snr4;        // received: SNR x 4 (in the padding before seq: the file layout is unchanged)
  int16_t  rssi;        // received: RSSI in dBm, 0 = not known (older entries)
  uint32_t seq;         // unique per message, so open screens follow it when the history shifts
  uint32_t sent_ts;     // timestamp the message was sent with: a retry repeats it
  uint8_t  attempt;     // attempt number of the last send of a direct message
  uint8_t  tries_left;  // automatic retries still to go before it counts as not delivered
  uint32_t acks[4];     // expected ACK hash of each recent attempt (a late ACK still counts)
  unsigned long ack_deadline;
};

#ifndef UI_SEND_ATTEMPTS
  #define UI_SEND_ATTEMPTS 3   // sends of a direct message before "not delivered"; the last one floods
#endif

#define MSG_SRC_UNKNOWN  0
#define MSG_SRC_CONTACT  1
#define MSG_SRC_CHANNEL  2

class UITask : public AbstractUITask {
  DisplayDriver* _display;
  SensorManager* _sensors;
  NodePrefs* _node_prefs;
#ifdef PIN_BUZZER
  genericBuzzer buzzer;
#endif
#ifdef PIN_VIBRATION
  GenericVibration vibration;
#endif
  unsigned long _next_refresh, _auto_off, _off_at;
  char _alert[64];
  unsigned long _alert_expiry;
  int _msgcount;
  unsigned long ui_started_at, next_batt_chck;
  bool _low_batt_warned;
  uint16_t _batt_mv;         // smoothed battery voltage, 0 = not measured yet
  uint8_t _low_count;        // checks in a row below the power-off voltage
  bool _locked;              // key lock: turning does nothing, hold Back unlocks
  unsigned long _ant_remind; // next vibration while the antenna question waits
  unsigned long _refused_at = 0;   // last time an app's send woke the antenna question (at most every 30 s)
  bool _refused_seen = false;
  bool _deep_sleep = false;
  bool _skip_auto_lock = false;
  uint32_t _hist_hash;       // message history as last written to flash
  unsigned long _hist_check; // next look for changes to write

  // encoder acceleration
  unsigned long _last_turn;
  int8_t _last_dir;

  // message history (ring buffer, newest at _msg_head)
  UIMsgEntry _msgs[UI_MSG_HISTORY];
  int _msg_head, _msg_count;
  uint32_t _msg_seq;
  unsigned long _last_new_msg;
  uint8_t _next_src, _next_channel, _next_prefix[6];   // from msgSource(), for the next newMsg()
  bool _next_muted;                                    // the next newMsg() is from a muted channel
  bool _next_quiet;                                    // ... arrives in quiet hours (a channel)
  int8_t _next_snr4;                                   // ... and its signal
  int16_t _next_rssi;

  // channels muted on the device: first 4 bytes of their key (a slot may be reused from the phone)
  uint32_t _muted[16];
  int _num_muted;
  void loadMuted();
  bool saveMuted();

  // radio airtime: total TX milliseconds sampled once a minute, for the last hour
  uint32_t _air_total[61];   // the radio's TX airtime total (ms) ...
  uint32_t _air_at[61];      // ... at this millis()
  uint8_t _air_head, _air_count;
  unsigned long _air_next;
  void sampleAirtime();

  // traffic log: ring buffer of the last packets seen on the air (RX and TX)
public:
  struct TrafficEntry {
    uint32_t at_ms;
    uint8_t  type;
    uint8_t  hops;
    uint8_t  tx;
    int8_t   rssi;
    int8_t   snr4;
    uint8_t  len;
  };
  struct TelemEntry {
    uint8_t  pub_prefix[6];
    uint32_t at_ms;
    uint16_t batt_mv;
    int16_t  temp_c10;
    uint8_t  hum_pct;
    uint8_t  flags;   // bit 0: batt, bit 1: temp, bit 2: hum
  };
private:
  enum { TRAFFIC_MAX = 20, TELEM_MAX = 8 };
  TrafficEntry _trf[TRAFFIC_MAX];
  uint8_t _trf_head, _trf_count;
  TelemEntry _telem[TELEM_MAX];
  uint8_t _telem_count;

  int32_t _raw_detents;      // encoder detents, net, for the hardware test

  // screen stack, [0] is always the standby screen (after the splash)
  UIScreen* _stack[10];
  int _depth;
  UIScreen* _splash;

  // quick replies: built-in defaults (in the UI language) until the user edits one
  char _quick[UI_QUICK_COUNT][UI_QUICK_LEN];
  bool _quick_custom;
  void loadQuickReplies();
  bool _ask_antenna;   // antenna question still unanswered

  char checkDisplayOn(char c);
  void wakeDisplay();   // turn on: back to the open screen after a short pause, else to standby
  void renderAlert();
  UIMsgEntry* addHistory();
  void checkAckTimeouts();
  bool sendAttempt(UIMsgEntry* m);   // (re)sends a direct message from the history
  void checkBattery();
  uint32_t historyHash() const;
  void saveHistory();   // when it changed since the last write
  void loadHistory();
  bool isMention(const char* text) const;

public:
  bool displayOn() const { return _display != NULL && _display->isOn(); }   // Spectrum samples only while seen
  UITask(mesh::MainBoard* board, DisplayDriver* display = NULL)
      : AbstractUITask(board), _display(display), _sensors(NULL), _node_prefs(NULL), _splash(NULL) {
    _alert[0] = 0;
    next_batt_chck = _next_refresh = 0;
    _auto_off = _off_at = 0;
    ui_started_at = 0;
    _low_batt_warned = false;
    _batt_mv = 0;
    _low_count = 0;
    _locked = false;
    _ant_remind = 0;
    _hist_hash = 0;
    _hist_check = 0;
    _last_turn = 0;
    _last_dir = 0;
    _depth = 0;
    _msg_head = -1;
    _msg_count = 0;
    _msg_seq = 0;
    _last_new_msg = 0;
    _msgcount = 0;
    _alert_expiry = 0;
    _quick_custom = false;
    _ask_antenna = false;
    _next_src = MSG_SRC_UNKNOWN;
    _next_muted = false;
    _next_quiet = false;
    _next_snr4 = 0;
    _next_rssi = 0;
    _num_muted = 0;
    _air_head = _air_count = 0;
    _air_next = 0;
    _trf_head = _trf_count = 0;
    _telem_count = 0;
    _raw_detents = 0;
  }
  UITask(mesh::MainBoard* board, MultiSerialInterface* serial) : UITask(board, (DisplayDriver*)NULL) {
    _interfaceManager = serial;
  }
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs);
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs, MultiSerialInterface* serial,
             void* /*mesh*/, uint32_t /*ble_pin*/, const char* /*ver*/, const char* /*build_date*/) {
    _interfaceManager = serial;
    begin(display, sensors, node_prefs);
  }

  // navigation
  void push(UIScreen* s);
  void pop();
  void home();
  UIScreen* current() const { return _depth > 0 ? _stack[_depth - 1] : _splash; }
  void refresh() { _next_refresh = 0; }

  void showAlert(const char* text, int duration_millis);
  bool alertShowing() const { return _alert_expiry && (long)(millis() - _alert_expiry) < 0; }
  void haptic(uint16_t millis_on);
  void hapticPattern(const uint16_t* pattern, int n, bool even_if_quiet = false);
  bool hapticBusy();   // a pattern or pulse is running (a message alert must not be cut short)
  unsigned long autoOffMillis() const;
  void applyContrast();
  void applyBuzzerQuiet() {   // the driver's own flag: set at boot only, it kept a quiet start silent
#ifdef PIN_BUZZER
    buzzer.quiet(_node_prefs->buzzer_quiet);
#endif
  }
  void drawPowerOffCountdown(unsigned long held);

  // state used by screens
  NodePrefs* prefs() { return _node_prefs; }
  SensorManager* sensors() { return _sensors; }
  int getMsgCount() const { return _msgcount; }
  int unreadCount() const;
  int historyCount() const { return _msg_count; }
  UIMsgEntry* historyAt(int i);          // 0 = newest
  int historyIndexOf(uint32_t seq);      // -1 once the message is gone
  void deleteHistory(int i);
  void clearHistory();
  void markAllRead();
  unsigned long lastNewMsgAt() const { return _last_new_msg; }
  // a message sent from the device: kept in the history; ack != 0 waits for the delivery report
  UIMsgEntry* addSent(const char* conv_name, uint8_t src, uint8_t channel_idx, const uint8_t* pub_prefix,
                      const char* text, uint32_t sent_ts, uint32_t ack, uint32_t timeout_millis);
  bool resend(uint32_t seq);   // a not delivered message: a new round of attempts, same timestamp
  const char* quickReply(int i) const;           // "" for an empty slot
  bool setQuickReply(int i, const char* text);   // saved to flash

  bool getGPSState();
  void toggleGPS();
  void hibernate(bool low_battery = false);
  void answerAntenna(bool fitted);   // true = transmit allowed
  void setTransmit(bool on);         // Quick menu / Settings: on or off, remembered over resets
  void enterBootloader(bool usb);   // Settings > System > Update USB / BLE
  bool usbHostConnected() const { return _board->usbHostConnected(); }
  uint16_t battMilliVolts();         // smoothed, for display
  void resetBattery() { _batt_mv = 0; }
  void lock();                       // key lock on, screen off
  bool isLocked() const { return _locked; }
  void applyEncoderPrefs();   // turn direction and steps per detent from NodePrefs
  void enterRescue();         // CLI rescue on the USB serial port, until restart

  // channels
  bool isChannelMuted(int idx);
  bool setChannelMuted(int idx, bool muted);   // saved to flash

  // Network / Hardware tools
  int32_t rawDetents() const { return _raw_detents; }
  void testVibration();                  // the direct message pattern, also with vibration off
  uint32_t txAirtimeLastHour();           // milliseconds of transmitting in the last hour (or since start)
  uint32_t airtimeWindowSecs();           // ... the window it covers
  void applyFlip() { if (_display && _node_prefs) _display->setFlipped(_node_prefs->ui_flip != 0); }
  int trafficCount() const { return _trf_count; }
  const TrafficEntry* trafficAt(int i) const {   // 0 = newest
    if (i < 0 || i >= _trf_count) return NULL;
    return &_trf[(_trf_head + TRAFFIC_MAX - i) % TRAFFIC_MAX];
  }
  const TelemEntry* telemFor(const uint8_t* pub_prefix) const;
  void storeTelem(const uint8_t* pub_prefix, uint16_t batt_mv, int16_t temp_c10, uint8_t hum_pct, uint8_t flags);

  void msgRead(int msgcount);
  void newMsg(uint8_t path_len, const char* from_name, const char* text, int msgcount);
  void msgSource(bool is_channel, uint8_t channel_idx, const uint8_t* pub_key);
  void notifyMsg(UIEventType t, bool connected);
  void ackReceived(const uint8_t* ack);

  // from AbstractUITask / MyMesh::Listener
  void notify(UIEventType t = UIEventType::none) override;
  void loop() override;
  void onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) override;
  void onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) override;
  void onQueueSizeChanged(int msgcount) override { msgRead(msgcount); }
  void onACKRecv(uint32_t ack_crc) override { ackReceived((const uint8_t*)&ack_crc); }
  void onTraceRecv(mesh::Packet *pkt, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;
  void onControlDataRecv(const mesh::Packet* pkt) override;
  void onMailboxDelivered(int count) override;
  void onDeepSleep(bool sleeping) override;
  void onTransmitSet(bool on) override { answerAntenna(on); }
  void onTransmitRefused() override;
  bool onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) override;
  void onPacketLogged(const mesh::Packet* pkt, bool tx, int8_t rssi, int8_t snr4) override;
  void onStorageFull() override;
  bool isQuietNow() const;   // quiet hours, by the local clock (off without a clock)

  void shutdown(bool restart = false);
};
