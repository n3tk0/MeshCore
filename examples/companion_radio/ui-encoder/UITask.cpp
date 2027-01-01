#include "UITask.h"
#include <math.h>
#include <ctype.h>
#include <stdlib.h>
#include <helpers/ui/TextFonts.h>
#include <helpers/TxtDataHelpers.h>
#ifdef UI_SIM
  #include "UISim.h"          // desktop screen simulator (tools/ui-sim): stand-ins for the mesh
#else
  #include "../MyMesh.h"
#endif
#ifndef FIRMWARE_COMMIT
  #define FIRMWARE_COMMIT "local"   // the build's git commit (build.sh passes it); shown on the splash and in About
#endif
#include "WordPredictor.h"
#include "UIHelpers.h"
#include "target.h"
#if defined(NRF52_PLATFORM)
#include <helpers/nrf52/BootloaderInfo.h>
#endif
#include "screens/ui_common.h"
#include "screens/ui_base_screens.h"
#include "screens/screen_compose.h"
#include "screens/screen_chat.h"
#include "screens/screen_contacts.h"
#include "screens/screen_settings.h"
#include "screens/screen_menus.h"
#include "screens/screen_standby.h"
#include "screens/screen_network.h"
#include "screens/screen_hardware.h"
// ---------------------------------------------------------------- UITask

static bool in_rescue = false;

void UITask::begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs) {
  _display = display;
  _sensors = sensors;
  _node_prefs = node_prefs;
  lang_prefs = node_prefs;
  _auto_off = millis() + autoOffMillis();
  in_rescue = false;
  _deep_sleep = false;
  _skip_auto_lock = false;
  rx_count_seen = 0;
  rx_any = false;

#ifdef PIN_USER_BTN
  user_btn.begin();
  // the loop sleeps until an interrupt: a pin change wakes it, and the first edge counts
  user_btn.setDebounce(15, true);
  user_btn.wakeOnChange();
#endif
#ifdef UI_INPUT_ENCODER
  encoder_btn.begin();
  encoder_btn.setDebounce(15, true);
  encoder_btn.wakeOnChange();
#else
  #if !UI_HAS_JOYSTICK && defined(PIN_USER_BTN)
  user_btn.setMultiClick(true);   // one button: double = Back, triple = menu
  #endif
  #ifdef UI_JOY4
  joy_up.begin();
  joy_down.begin();
  #endif
  #if UI_HAS_JOYSTICK
  joystick_left.begin();
  joystick_right.begin();
  back_btn.begin();
  // this UI reads clicks and holds only: no 280 ms wait for a double click (a quick second press was lost)
  user_btn.setMultiClick(false);
  joystick_left.setMultiClick(false);
  joystick_right.setMultiClick(false);
  back_btn.setMultiClick(false);
  // as the user button: the loop sleeps until an interrupt, and contact bounce is not a second press
  joystick_left.setDebounce(15, true);
  joystick_right.setDebounce(15, true);
  back_btn.setDebounce(15, true);
  joystick_left.wakeOnChange();
  joystick_right.wakeOnChange();
  back_btn.wakeOnChange();
  #endif
  #ifdef UI_JOY4
  joy_up.wakeOnChange();
  joy_down.wakeOnChange();
  #endif
  #ifdef PIN_USER_BTN_ANA
  analog_btn.begin();
  #endif
#endif
  rotary_input.begin();
  applyEncoderPrefs();
  // test builds of 2026-12-02 stored 2 for the 5-way joystick, which is now 3 (2 = buttons):
  // a stored 2 from before this format (ui_axes bit 7 unset) is found out again on first use
  if (!(_node_prefs->ui_axes & 0x80)) {
    if (_node_prefs->ui_input == 2) _node_prefs->ui_input = 0;
    _node_prefs->ui_axes |= 0x80;
    the_mesh.savePrefs();
  }
  applyInputMode(_node_prefs);

  if (_display != NULL) {
    ui_width = _display->width();
    ui_height = _display->height();
    _display->turnOn();
    applyContrast();
  }

#ifdef PIN_BUZZER
  buzzer.begin();
  buzzer.quiet(_node_prefs->buzzer_quiet);
  buzzer.startup();
#endif
#ifdef PIN_VIBRATION
  vibration.begin();
#endif

  ui_started_at = millis();
  _alert_expiry = 0;

  _splash = new SplashScreen(this);
  rescue_screen = new RescueScreen(this);
  standby = new StandbyScreen(this, node_prefs);
  main_menu = new MainMenuScreen(this);
  quick_menu = new QuickMenuScreen(this);
  conversations = new ConversationsScreen(this);
  conv_actions = new ConvActionsScreen(this);
  thread_screen = new ThreadScreen(this);
  message_actions = new MessageActionsScreen(this);
  message_info = new MessageInfoScreen(this);
  contacts_screen = new ContactsScreen(this);
  contact_actions = new ContactActionsScreen(this);
  contact_info = new ContactInfoScreen(this);
  channels_screen = new ChannelsScreen(this);
  channel_actions = new ChannelActionsScreen(this);
  settings_screen = new SettingsScreen(this);
#ifdef UI_FILTER
  blocked_screen = new BlockedScreen(this);
#endif
  settings_group = new SettingsGroupScreen(this);
  value_edit = new ValueEditScreen(this);
  datetime_edit = new DateTimeEditScreen(this);
  about_screen = new AboutScreen(this);
  confirm_screen = new ConfirmScreen(this);
  antenna_screen = new AntennaScreen(this);
  compose_screen = new ComposeScreen(this);
  compose_menu = new ComposeMenuScreen(this);
  reply_pick = new ReplyPickScreen(this);
  send_undo = new SendUndoScreen(this);
  quick_edit = new QuickEditScreen(this);
  network_menu = new NetworkMenuScreen(this);
  profile_screen = new ProfileScreen(this);
  nearby_screen = new NearbyScreen(this);
  node_screen = new NodeScreen(this);
  airtime_screen = new AirtimeScreen(this);
  spectrum_screen = new SpectrumScreen(this);
  band_scan_screen = new BandScanScreen(this);
  traffic_screen = new TrafficScreen(this);
  repeater_status = new RepeaterStatusScreen(this);
  repeater_admin = new RepeaterAdminScreen(this);
  trace_screen = new TraceScreen(this);
  applyFlip();
  range_screen = new RangeScreen(this);
  range_graph = new RangeGraphScreen(this);
  target_pick = new TargetPickScreen(this);
  hardware_screen = new HardwareScreen(this);
#ifndef NO_DIAGNOSE
  diag_screen = new DiagnoseScreen(this);
  diag_result = new DiagResultScreen(this);
#endif
  encoder_test = new EncoderTestScreen(this);
  display_test = new DisplayTestScreen();
  range_test.interval_idx = 1;   // 30 s
#ifdef UI_ASK_ANTENNA
  {
    uint8_t mode = _node_prefs->ui_ant % 3;
    bool ask = _display != NULL;   // no OLED found: nobody could answer, keep the radio usable
    bool tx = true;
    if (mode == ANT_NEVER) ask = false;
    if (ask && mode == ANT_POWER_LOSS && !coldBoot() && _node_prefs->ui_tx_last != 0) {
      // a reset or a wake from hibernate, not a new battery: the antenna is as it was answered
      ask = false;
      tx = _node_prefs->ui_tx_last == 1;
    }
    if (!ask) the_mesh.setTxAllowed(tx);
    _ask_antenna = ask;
    _ant_remind = millis() + ANT_REMIND_MILLIS;
  }
#endif
  loadQuickReplies();
  loadMuted();
  loadLearnedWords();
  loadHistory();   // messages from before the last power off or reset
  _depth = 0;   // splash until home()
  _next_refresh = 100;
}

#define QUICK_FILE "/ui_quick"

static char quick_buf[UI_QUICK_COUNT * UI_QUICK_LEN];   // file image; static to keep 640 bytes off the loop stack

void UITask::loadQuickReplies() {
  char* buf = quick_buf;
  int n = the_mesh.loadUIFile(QUICK_FILE, (uint8_t*)buf, sizeof(quick_buf) - 1);
  memset(_quick, 0, sizeof(_quick));
  _quick_custom = n >= 0;
  if (n <= 0) return;
  buf[n] = 0;
  char* p = buf;
  for (int i = 0; i < UI_QUICK_COUNT && p; i++) {   // one reply per line, empty lines are empty slots
    char* nl = strchr(p, '\n');
    if (nl) *nl = 0;
    ui::utf8Copy(_quick[i], p, UI_QUICK_LEN);
    p = nl ? nl + 1 : NULL;
  }
}

const char* UITask::quickReply(int i) const {
  if (i < 0 || i >= UI_QUICK_COUNT) return "";
  if (!_quick_custom) return QUICK_DEFAULTS[i][_node_prefs ? _node_prefs->ui_lang % LANG_COUNT : 0];
  return _quick[i];
}

bool UITask::setQuickReply(int i, const char* text) {
  if (i < 0 || i >= UI_QUICK_COUNT) return false;
  bool was_custom = _quick_custom;
  char old[UI_QUICK_LEN];
  StrHelper::strncpy(old, _quick[i], sizeof(old));
  if (!_quick_custom) {   // first edit: the defaults of the current language become the user's list
    for (int k = 0; k < UI_QUICK_COUNT; k++) StrHelper::strncpy(_quick[k], quickReply(k), UI_QUICK_LEN);
    _quick_custom = true;
  }
  ui::utf8Copy(_quick[i], text, UI_QUICK_LEN);
  for (char* c = _quick[i]; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
  char* buf = quick_buf;
  int len = 0;
  for (int k = 0; k < UI_QUICK_COUNT; k++) {
    int l = strlen(_quick[k]);
    memcpy(&buf[len], _quick[k], l);
    len += l;
    if (k < UI_QUICK_COUNT - 1) buf[len++] = '\n';
  }
  if (the_mesh.saveUIFile(QUICK_FILE, (uint8_t*)buf, len)) return true;
  StrHelper::strncpy(_quick[i], old, UI_QUICK_LEN);   // not saved: show what is on flash
  _quick_custom = was_custom;
  return false;
}

// ---- muted channels: the first 4 bytes of each one's key, in /ui_mute

#define MUTE_FILE "/ui_mute"

static uint32_t channelKey(int idx) {
#ifdef MAX_GROUP_CHANNELS
  ChannelDetails ch;
  if (idx < 0 || !the_mesh.getChannel(idx, ch) || !ch.name[0]) return 0;
  uint32_t k;
  memcpy(&k, ch.channel.secret, sizeof(k));
  return k;
#else
  return 0;
#endif
}

void UITask::loadMuted() {
  int n = the_mesh.loadUIFile(MUTE_FILE, (uint8_t*)_muted, sizeof(_muted));
  _num_muted = n > 0 ? n / (int)sizeof(_muted[0]) : 0;
}

bool UITask::saveMuted() {
  if (_num_muted == 0) return the_mesh.saveUIFile(MUTE_FILE, (const uint8_t*)_muted, 0);
  return the_mesh.saveUIFile(MUTE_FILE, (const uint8_t*)_muted, _num_muted * sizeof(_muted[0]));
}

bool UITask::isChannelMuted(int idx) {
  uint32_t k = channelKey(idx);
  if (k == 0) return false;
  for (int i = 0; i < _num_muted; i++) if (_muted[i] == k) return true;
  return false;
}

bool UITask::setChannelMuted(int idx, bool muted) {
  uint32_t k = channelKey(idx);
  if (k == 0 || isChannelMuted(idx) == muted) return true;
  if (muted) {
    // keys of channels deleted or replaced from the phone stay behind: drop them first
    for (int i = 0; i < _num_muted; ) {
      bool used = false;
#ifdef MAX_GROUP_CHANNELS
      for (int c = 0; c < MAX_GROUP_CHANNELS && !used; c++) used = channelKey(c) == _muted[i];
#endif
      if (used) i++;
      else _muted[i] = _muted[--_num_muted];
    }
    if (_num_muted >= (int)(sizeof(_muted) / sizeof(_muted[0]))) return false;
    _muted[_num_muted++] = k;
  } else {
    for (int i = 0; i < _num_muted; i++) {
      if (_muted[i] == k) { _muted[i] = _muted[--_num_muted]; break; }
    }
  }
  return saveMuted();
}

void UITask::applyEncoderPrefs() {
  rotary_input.setReverse((bool)ENCODER_REVERSE != (_node_prefs->ui_enc_rev != 0));
  rotary_input.setStepsPerDetent(encoderSteps(_node_prefs));
  rotary_input.setAxes(_node_prefs->ui_axes & 1, _node_prefs->ui_axes & 2, _node_prefs->ui_axes & 4);
}

void UITask::applyContrast() {
  if (_display == NULL) return;
  const BrightStep& s = BRIGHT_TABLE[brightLevel(_node_prefs) - 1];
  _display->setDim(s.dim);
  _display->setContrast(s.contrast);
}

unsigned long UITask::autoOffMillis() const {
  return AUTO_OFF_TABLE[_node_prefs ? _node_prefs->ui_off % 4 : 0];
}

void UITask::push(UIScreen* s) {
  if (_depth < (int)(sizeof(_stack) / sizeof(_stack[0]))) _stack[_depth++] = s;
  else if (_depth > 0) _stack[_depth - 1] = s;
  _next_refresh = 0;
}

void UITask::pop() {
  if (_depth > 1) _depth--;
  _next_refresh = 0;
}

void UITask::home() {
  if (in_rescue) return;   // stays until restart
  if (value_edit) value_edit->cancelPreview();
  _stack[0] = standby;
  _depth = 1;
  standby->showSummary();
  if (_ask_antenna) _stack[_depth++] = antenna_screen;   // until answered, also after screen off
  _next_refresh = 0;
}

void UITask::enterRescue() {
  the_mesh.enterCLIRescue();
  in_rescue = true;
  _stack[0] = rescue_screen;
  _depth = 1;
  _next_refresh = 0;
}

// firmware update without the buttons at reset: save what hibernate saves, leave how-to on the
// screen (the bootloader does not touch the OLED) and restart into the bootloader
void UITask::enterBootloader(bool usb) {
  if (usb && !_board->usbHostConnected()) {   // the bootloader would give up after 3 s anyway
    showAlert(T(S_DFU_NO_USB), 2500);
    return;
  }
  the_mesh.flushPendingWrites();
  saveHistory();
  the_mesh.saveOfflineQueue();
#ifdef TELEMETRY_HISTORY
  the_mesh.saveHistoryNow();
#endif
  if (_display != NULL) {
    _display->turnOn();
    _display->startFrame();
    big(*_display);
    _display->setColor(UIColor::primary_txt);
    drawLines(*_display, 0, 4, T(usb ? S_DFU_USB_L : S_DFU_BLE_L), 4);
    _display->endFrame();
  }
#ifdef PIN_VIBRATION
  vibration.stop();
#endif
  delay(200);
  _board->rebootToBootloader(usb);
  // still here: the board has no bootloader update mode; the saved files are read at the next start
  showAlert(T(S_DFU_FAIL), 1500);
}

void UITask::setTransmit(bool on) {
  the_mesh.setTxAllowed(on);
  uint8_t last = on ? 1 : 2;
  if (_node_prefs->ui_tx_last != last) {   // remembered for a restart that is not a battery change
    _node_prefs->ui_tx_last = last;
    the_mesh.savePrefs();
  }
}

void UITask::lock() {
  _locked = true;
  _skip_auto_lock = false;
  home();
  if (_display != NULL) { _display->turnOff(); _off_at = millis(); }
}

#ifndef UI_BATT_MIN_PLAUSIBLE_MV
  #define UI_BATT_MIN_PLAUSIBLE_MV  2500
#endif

uint16_t UITask::battMilliVolts() {
  if (_batt_mv == 0) {
    uint16_t mv = getBattMilliVolts();
    if (mv >= UI_BATT_MIN_PLAUSIBLE_MV) _batt_mv = mv;
    return mv;
  }
  return _batt_mv;
}

void UITask::answerAntenna(bool fitted) {
  _ask_antenna = false;
  setTransmit(fitted);
  if (antenna_screen) antenna_screen->clear();
  if (current() == antenna_screen) pop();
  notify(UIEventType::ack);
  snprintf(_alert, sizeof(_alert), T(S_TX_FMT), fitted ? T(S_ON) : T(S_OFF));
  _alert_expiry = millis() + 1200;
  _next_refresh = 0;
  // a profile switch that needs TX waited for this answer: "no" keeps SOS from being set (no
  // repeat without TX); the other profiles still apply, with TX left off
  int8_t prof = prof_pending;
  if (prof >= 0 && (fitted || prof != ui::PROF_EMERGENCY)) profApply(this, prof);
  prof_pending = -1;
}

// a phone app tried to send while the antenna question waits (TX off, the app got error 4): the screen
// comes on with the question, and one buzz, so the reason is in sight (also with apps that only say 'error 4')
void UITask::onTransmitRefused() {
  if (!_ask_antenna || _display == NULL) return;
  if (_refused_seen && millis() - _refused_at < 30000UL) return;
  _refused_at = millis();
  _refused_seen = true;
  if (!_display->isOn()) wakeDisplay();
  else { _auto_off = millis() + autoOffMillis(); _skip_auto_lock = false; }
  if (!_locked && current() != antenna_screen) home();   // home() puts the question on top
  _next_refresh = 0;
#ifdef PIN_VIBRATION
  if (!_node_prefs->vibe_quiet) vibration.playPattern(HAPTIC_REMIND, sizeof(HAPTIC_REMIND) / sizeof(HAPTIC_REMIND[0]));
#endif
}

void UITask::onStorageFull() {
  showAlert(T(S_STORAGE_FULL), 2500);
}

void UITask::onPacketLogged(const mesh::Packet* pkt, bool tx, int8_t rssi, int8_t snr4) {
  if (!pkt) return;
  _trf_head = (_trf_head + 1) % TRAFFIC_MAX;
  TrafficEntry& e = _trf[_trf_head];
  e.at_ms = millis();
  e.type = pkt->getPayloadType();
  e.hops = pkt->getPathHashCount();
  e.tx = tx ? 1 : 0;
  e.rssi = rssi;
  e.snr4 = snr4;
  e.len = pkt->payload_len;
  if (_trf_count < TRAFFIC_MAX) _trf_count++;
  if (current() == traffic_screen) _next_refresh = 0;
}

const UITask::TelemEntry* UITask::telemFor(const uint8_t* pub_prefix) const {
  for (int i = 0; i < _telem_count; i++) {
    if (memcmp(_telem[i].pub_prefix, pub_prefix, 6) == 0) return &_telem[i];
  }
  return NULL;
}

void UITask::storeTelem(const uint8_t* pub_prefix, uint16_t batt_mv, int16_t temp_c10, uint8_t hum_pct, uint8_t flags) {
  int slot = -1;
  for (int i = 0; i < _telem_count; i++) {
    if (memcmp(_telem[i].pub_prefix, pub_prefix, 6) == 0) { slot = i; break; }
  }
  if (slot < 0) {
    if (_telem_count < TELEM_MAX) slot = _telem_count++;
    else {
      slot = 0;
      for (int i = 1; i < TELEM_MAX; i++) {
        if ((int32_t)(_telem[i].at_ms - _telem[slot].at_ms) < 0) slot = i;
      }
    }
  }
  TelemEntry& t = _telem[slot];
  memcpy(t.pub_prefix, pub_prefix, 6);
  t.at_ms = millis();
  t.batt_mv = batt_mv;
  t.temp_c10 = temp_c10;
  t.hum_pct = hum_pct;
  t.flags = flags;
}

bool UITask::onUnhandledResponse(const ContactInfo &from, uint32_t tag, const uint8_t* data, uint8_t len) {
  // Repeater / room server login response
  // (not the answer to a status or telemetry request of ours: taken for a failed login it would forget the password)
  bool other_tag = (ui_admin_status_tag != 0 && tag == ui_admin_status_tag) || (ui_telem_tag != 0 && tag == ui_telem_tag);
  if (ui_admin_login_pending && !other_tag && memcmp(from.id.pub_key, ui_admin_key, 6) == 0) {
    ui_admin_login_pending = false;
    bool ok = (len >= 2 && memcmp(data, "OK", 2) == 0) || (len >= 9 && data[0] == 0x00);
    adminLoginDone(ok);
    haptic(UI_HAPTIC_ACK_MS);
    showAlert(T(ok ? S_LOGIN_OK : S_LOGIN_FAIL), 1800);
    return true;
  }
  // Repeater status response
  if (ui_admin_status_tag != 0 && tag == ui_admin_status_tag) {
    ui_admin_status_tag = 0;
    repeater_status->openStatus(from.name, data, len);
    if (!_locked && !in_rescue && current() != send_undo && current() != repeater_status) push(repeater_status);
    haptic(UI_HAPTIC_ACK_MS);
    _next_refresh = 0;
    return true;
  }
  // Contact telemetry response (explicit UI request or push from a sensor)
  if ((ui_telem_tag != 0 && tag == ui_telem_tag) || from.type == ADV_TYPE_SENSOR) {
    uint16_t mv = 0; int16_t t10 = 0; uint8_t hum = 0;
    bool hb = false, ht = false, hh = false;
    if (ui::parseLppTelemetry(data, len, mv, t10, hum, hb, ht, hh)) {
      uint8_t fl = (hb ? 1 : 0) | (ht ? 2 : 0) | (hh ? 4 : 0);
      storeTelem(from.id.pub_key, mv, t10, hum, fl);
      bool matched = (ui_telem_tag != 0 && tag == ui_telem_tag);
      if (matched) ui_telem_tag = 0;
      if (current() == contact_info && memcmp(contact_info->prefix(), from.id.pub_key, 6) == 0) {
        contact_info->open(from.id.pub_key);
        _next_refresh = 0;
      } else if (matched) {
        contact_info->open(from.id.pub_key);
        if (!_locked && !in_rescue && current() != send_undo && current() != contact_info) push(contact_info);
        _next_refresh = 0;
      }
      if (matched) haptic(UI_HAPTIC_ACK_MS);
      return matched;
    }
  }
  return false;
}

void UITask::showAlert(const char* text, int duration_millis) {
  ui::utf8Copy(_alert, text, sizeof(_alert));
  _alert_expiry = millis() + duration_millis;
  _next_refresh = 0;
}

void UITask::haptic(uint16_t millis_on) {
#ifdef PIN_VIBRATION
  if (millis_on > 0 && !_node_prefs->vibe_quiet) vibration.pulse(millis_on);
#endif
}

bool UITask::hapticBusy() {
#ifdef PIN_VIBRATION
  return vibration.isBusy();
#else
  return false;
#endif
}

void UITask::hapticPattern(const uint16_t* pattern, int n, bool even_if_quiet) {
#ifdef PIN_VIBRATION
  if (even_if_quiet || !_node_prefs->vibe_quiet) vibration.playPattern(pattern, n);
#endif
}

void UITask::notify(UIEventType t) {
#if defined(PIN_BUZZER)
  if (!_node_prefs->buzzer_quiet) switch (t) {
    case UIEventType::contactMessage: buzzer.play("MsgRcv3:d=4,o=6,b=200:32e,32g,32b,16c7"); break;
    case UIEventType::channelMessage: buzzer.play("kerplop:d=16,o=6,b=120:32g#,32c#"); break;
    case UIEventType::ack: buzzer.play("ack:d=32,o=8,b=120:c"); break;
    default: break;
  }
#endif
#ifdef PIN_VIBRATION
  if (_node_prefs->vibe_quiet) return;
  switch (t) {
    case UIEventType::contactMessage:
    case UIEventType::roomMessage:
      vibration.playPattern(HAPTIC_DIRECT, sizeof(HAPTIC_DIRECT) / sizeof(HAPTIC_DIRECT[0]));
      break;
    case UIEventType::channelMessage:
      vibration.playPattern(HAPTIC_CHANNEL, 1);
      break;
    case UIEventType::newContactMessage:
    case UIEventType::ack:
      vibration.pulse(UI_HAPTIC_ACK_MS);
      break;
    default:
      break;
  }
#endif
}

// message alerts by Settings > Messages > Alerts: only without a phone (default), always, never.
// The screen itself wakes only when no phone is connected (newMsg).
void UITask::notifyMsg(UIEventType t, bool connected) {
  uint8_t mode = _node_prefs->ui_notify % 3;
  if (mode == NOTIFY_NEVER) return;
  if (mode == NOTIFY_NO_PHONE && connected) return;
  notify(t);
}

void UITask::ackReceived(const uint8_t* data) {
  uint32_t ack;
  memcpy(&ack, data, sizeof(ack));
  for (int i = 0; i < _msg_count; i++) {
    UIMsgEntry* m = historyAt(i);
    if (m->state != MSG_OUT_PENDING && m->state != MSG_OUT_FAILED) continue;
    bool match = false;
    for (int k = 0; k < 4; k++) if (m->acks[k] != 0 && m->acks[k] == ack) match = true;   // any attempt
    if (match) {
      m->state = MSG_OUT_ACKED;   // a late ACK still counts
      haptic(UI_HAPTIC_DELIVERED);
      _next_refresh = 0;
      return;
    }
  }
}

void UITask::checkAckTimeouts() {
  for (int i = 0; i < _msg_count; i++) {
    UIMsgEntry* m = historyAt(i);
    if (m->state == MSG_OUT_PENDING && timeReached(m->ack_deadline)) {
      if (m->tries_left > 0) {   // try again with the same timestamp, the last time by flood
        m->tries_left--;
        if (sendAttempt(m)) continue;
      }
      m->state = MSG_OUT_FAILED;
#ifdef PIN_VIBRATION
      if (!_node_prefs->vibe_quiet) vibration.playPattern(HAPTIC_FAILED, sizeof(HAPTIC_FAILED) / sizeof(HAPTIC_FAILED[0]));
#endif
      if (_display != NULL && _display->isOn()) {
        char alert[64];
        snprintf(alert, sizeof(alert), T(S_NOT_DELIVERED_FMT), m->from);
        showAlert(alert, 2000);
      }
      _next_refresh = 0;
    }
  }
}

int UITask::unreadCount() const {
  int n = 0;
  for (int i = 0; i < _msg_count; i++) {
    int k = (_msg_head - i + UI_MSG_HISTORY) % UI_MSG_HISTORY;
    if (_msgs[k].unread) n++;
  }
  return n;
}

UIMsgEntry* UITask::historyAt(int i) {
  if (i < 0 || i >= _msg_count) return NULL;
  return &_msgs[(_msg_head - i + UI_MSG_HISTORY) % UI_MSG_HISTORY];
}

int UITask::historyIndexOf(uint32_t seq) {
  for (int i = 0; i < _msg_count; i++) {
    if (historyAt(i)->seq == seq) return i;
  }
  return -1;
}

void UITask::deleteHistory(int i) {
  if (i < 0 || i >= _msg_count) return;
  // shift older entries one step towards the newer end
  for (int j = i; j < _msg_count - 1; j++) *historyAt(j) = *historyAt(j + 1);
  _msg_count--;
}

void UITask::clearHistory() {
  _msg_count = 0;
}

void UITask::markAllRead() {
  for (int i = 0; i < _msg_count; i++) historyAt(i)->unread = false;
}

void UITask::onMessageRecv(mesh::Packet *pkt, const ContactInfo &from, uint8_t txt_type, uint32_t sender_timestamp, const char* text) {
  if (txt_type == TXT_TYPE_CLI_DATA && ui_admin_cli_pending && memcmp(from.id.pub_key, ui_admin_key, 6) == 0) {
    ui_admin_cli_pending = false;
    repeater_status->openText(T(S_REPLY_TITLE), text);
    if (!_locked && !in_rescue && current() != send_undo && current() != repeater_status) push(repeater_status);
    haptic(UI_HAPTIC_ACK_MS);
    _next_refresh = 0;
    return;
  }
  if (txt_type != TXT_TYPE_PLAIN && txt_type != TXT_TYPE_SIGNED_PLAIN) return;   // not CLI data
  msgSource(false, 0, from.id.pub_key);
  _next_snr4 = pkt->_snr;
  _next_rssi = (int16_t)radio_driver.getLastRSSI();
  newMsg(pkt->isRouteFlood() ? pkt->path_len : 0xFF, from.name, text, _msgcount);
  notifyMsg(UIEventType::contactMessage, hasConnection());
}

void UITask::onChannelMessageRecv(mesh::Packet *pkt, ChannelDetails& channel_details, const char* text) {
  int idx = the_mesh.findChannelIdx(channel_details.channel);
  bool muted = idx >= 0 && isChannelMuted(idx);
  msgSource(true, idx < 0 ? 0 : idx, NULL);
  _next_muted = muted;
  _next_snr4 = pkt->_snr;
  _next_rssi = (int16_t)radio_driver.getLastRSSI();
  bool mention = isMention(text);   // newMsg() gives a mention the direct message buzz: keep it
  _next_quiet = !mention && isQuietNow();   // quiet hours: a channel neither wakes the screen nor buzzes
  newMsg(pkt->isRouteFlood() ? pkt->path_len : 0xFF, channel_details.name, text, _msgcount);
  if (!muted && !mention && !_next_quiet) notifyMsg(UIEventType::channelMessage, hasConnection());
  _next_quiet = false;
}

void UITask::msgRead(int msgcount) {
  _msgcount = msgcount;
  if (msgcount == 0) markAllRead();   // the phone has fetched everything
  _next_refresh = 0;
}

void UITask::msgSource(bool is_channel, uint8_t channel_idx, const uint8_t* pub_key) {
  _next_src = is_channel ? MSG_SRC_CHANNEL : MSG_SRC_CONTACT;
  _next_channel = channel_idx;
  memset(_next_prefix, 0, sizeof(_next_prefix));
  if (pub_key) memcpy(_next_prefix, pub_key, sizeof(_next_prefix));
}

UIMsgEntry* UITask::addHistory() {
  _msg_head = (_msg_head + 1) % UI_MSG_HISTORY;
  if (_msg_count < UI_MSG_HISTORY) _msg_count++;
  UIMsgEntry* m = &_msgs[_msg_head];
  memset(m, 0, sizeof(*m));
  m->timestamp = rtc_clock.getCurrentTime();
  m->seq = ++_msg_seq;
  return m;
}

UIMsgEntry* UITask::addSent(const char* conv_name, uint8_t src, uint8_t channel_idx, const uint8_t* pub_prefix,
                            const char* text, uint32_t sent_ts, uint32_t ack, uint32_t timeout_millis) {
  UIMsgEntry* m = addHistory();
  m->state = ack ? MSG_OUT_PENDING : MSG_OUT_SENT;
  m->sent_ts = sent_ts;
  m->attempt = 0;
  m->tries_left = ack ? UI_SEND_ATTEMPTS - 1 : 0;
  m->acks[0] = ack;
  ui::utf8Copy(m->from, conv_name, sizeof(m->from));
  ui::utf8Copy(m->text, text, sizeof(m->text));
  m->src = src;
  m->channel_idx = channel_idx;
  if (pub_prefix) memcpy(m->pub_prefix, pub_prefix, sizeof(m->pub_prefix));
  m->ack_deadline = millis() + timeout_millis + 2000;   // the estimate plus a margin for the way back
  _next_refresh = 0;
  return m;
}

// one more send of a direct message in the history: same timestamp, next attempt number, so the
// recipient's app sees a repeat and not a new message. The last automatic one floods (path reset).
bool UITask::sendAttempt(UIMsgEntry* m) {
  if (m->src != MSG_SRC_CONTACT || !the_mesh.isTxAllowed()) return false;
  ContactInfo* c = the_mesh.lookupContactByPubKey(m->pub_prefix, sizeof(m->pub_prefix));
  if (!c) return false;
  if (m->tries_left == 0 && c->out_path_len != OUT_PATH_UNKNOWN) the_mesh.resetContactPath(*c);
  uint8_t attempt = m->attempt + 1;
  uint32_t ack = 0, timeout = 0;
  if (the_mesh.sendMessage(*c, m->sent_ts, attempt, m->text, ack, timeout) == MSG_SEND_FAILED) return false;
  if (ack) the_mesh.expectAck(ack, c);
  m->attempt = attempt;
  m->acks[attempt & 3] = ack;
  m->state = MSG_OUT_PENDING;
  m->ack_deadline = millis() + timeout + 2000;
  _next_refresh = 0;
  return true;
}

bool UITask::resend(uint32_t seq) {
  UIMsgEntry* m = historyAt(historyIndexOf(seq));
  if (!m || m->state == MSG_IN || m->src != MSG_SRC_CONTACT) return false;
  m->tries_left = UI_SEND_ATTEMPTS - 1;   // a new round, the first send on the known path
  return sendAttempt(m);
}

void UITask::newMsg(uint8_t path_len, const char* from_name, const char* text, int msgcount) {
  _msgcount = msgcount;
  UIMsgEntry* m = addHistory();
  m->path_len = path_len;
  m->unread = true;
  m->state = MSG_IN;
  ui::utf8Copy(m->from, from_name, sizeof(m->from));
  ui::utf8Copy(m->text, text, sizeof(m->text));
  m->src = _next_src;
  m->channel_idx = _next_channel;
  memcpy(m->pub_prefix, _next_prefix, sizeof(m->pub_prefix));
  _next_src = MSG_SRC_UNKNOWN;
  m->snr4 = _next_snr4;
  m->rssi = _next_rssi;
  bool muted = _next_muted;
  _next_muted = false;
  _next_snr4 = 0;
  _next_rssi = 0;
  _last_new_msg = millis();

  // a channel message that names this node counts as a direct one: its buzz and waking the screen
  if (m->src == MSG_SRC_CHANNEL && isMention(text)) {
    m->mention = true;
    notifyMsg(UIEventType::contactMessage, hasConnection());   // replaces the channel buzz
  }
  bool direct = m->src != MSG_SRC_CHANNEL || m->mention;
  if (muted && !m->mention) direct = false;
  if (_next_quiet) muted = true;   // quiet hours: only counts, like a muted channel

  if (_display != NULL) {
    // Settings > Messages > Wake for: direct messages (default), all, never; never with a phone
    uint8_t wake = _node_prefs->ui_wake % 3;
    if (!_display->isOn() && !hasConnection() && (wake == WAKE_ALL || (wake == WAKE_DIRECT && direct)) &&
        !(muted && !m->mention)) {   // a muted channel only counts, unless it names this node
      wakeDisplay();
    }
    if (_display->isOn() && current() != standby) {
      char alert[64];
      snprintf(alert, sizeof(alert), T(S_NEW_FMT), from_name);
      showAlert(alert, 1500);
    }
    if (_display->isOn()) { _auto_off = millis() + autoOffMillis(); _skip_auto_lock = false; }
    _next_refresh = 0;
  }
}

bool UITask::isQuietNow() const {
  uint32_t now = rtc_clock.getCurrentTime();
  if (_node_prefs->ui_quiet == 0 || now < VALID_EPOCH) return false;   // no clock: never quiet
  return ui::quietNow(ui::localTime(now, _node_prefs->tz_offset, _node_prefs->ui_dst), _node_prefs->ui_quiet);
}

// a repeater's mailbox handed over messages kept while we were away (after our "I'm back" advert)
// power save step 2: radio and Bluetooth are off; back to standby with the screen off. The first
// press shows the screen as usual (and wakes the radio); the key lock stays as it was
void UITask::onDeepSleep(bool sleeping) {
  _deep_sleep = sleeping;
  if (sleeping) {
    home();
    if (_display != NULL && _display->isOn()) { _display->turnOff(); _off_at = millis(); }
  }
  _next_refresh = 0;
}

void UITask::onMailboxDelivered(int count) {
  if (_display == NULL || !_display->isOn()) return;   // the messages themselves woke it, or not
  char alert[40];
  snprintf(alert, sizeof(alert), T(S_MAIL_FMT), count);
  showAlert(alert, 2500);
}

// "@name" or "@[name]" (the app's mention format) in the text, ASCII letters in any case, whole name only
bool UITask::isMention(const char* text) const {
  const char* name = _node_prefs->node_name;
  int nl = strlen(name);
  if (nl == 0) return false;
  for (const char* p = strchr(text, '@'); p; p = strchr(p + 1, '@')) {
    const char* q = p + 1;
    bool bracket = *q == '[';
    if (bracket) q++;
    int i = 0;
    while (i < nl && q[i] && tolower((unsigned char)q[i]) == tolower((unsigned char)name[i])) i++;
    if (i < nl) continue;
    // the whole name: "@Pet" must not match a node called "Petko", nor "@Petko" one called "Pet"
    char after = q[nl];
    if (bracket ? after == ']' : !(isalnum((unsigned char)after) || after == '_' || (after & 0x80))) return true;
  }
  return false;
}

bool UITask::getGPSState() {
  if (_sensors != NULL) {
    int num = _sensors->getNumSettings();
    for (int i = 0; i < num; i++) {
      if (strcmp(_sensors->getSettingName(i), "gps") == 0) return !strcmp(_sensors->getSettingValue(i), "1");
    }
  }
  return false;
}

void UITask::toggleGPS() {
  if (_sensors == NULL) return;
  int num = _sensors->getNumSettings();
  for (int i = 0; i < num; i++) {
    if (strcmp(_sensors->getSettingName(i), "gps") == 0) {
      bool on = strcmp(_sensors->getSettingValue(i), "1") != 0;
      _sensors->setSettingValue("gps", on ? "1" : "0");
      _node_prefs->gps_enabled = on;
      the_mesh.savePrefs();
      notify(UIEventType::ack);
      showAlert(on ? T(S_GPS_ON) : T(S_GPS_OFF), 800);
      break;
    }
  }
}

void UITask::hibernate(bool low_battery) {
  // keep what would otherwise be lost: contacts waiting for their lazy save, the message history
  // and the messages the phone has not fetched yet (restored at the next start)
  the_mesh.flushPendingWrites();
  saveHistory();
  the_mesh.saveOfflineQueue();
#ifdef TELEMETRY_HISTORY
  the_mesh.saveHistoryNow();
#endif
#if defined(FAKETEC_V5) && !defined(UI_SIM)
  FaketecBoard::setQuietPowerHaptics(_node_prefs->vibe_quiet);   // also for the buzz at the next wake
#endif

  if (low_battery) {
    if (_display != NULL) {
      _display->turnOn();
      _display->startFrame();
      big(*_display);
      _display->setColor(UIColor::primary_txt);
      drawLines(*_display, 0, 3, T(S_CHARGE), 3);
#ifdef UI_INPUT_ENCODER
      // how to switch on again: hold Back + encoder push ~1.5s (120ms buzz confirms); Faketec only
      drawHint(*_display, 3 * LH, T(S_WAKE_HINT), NULL);
#endif
      _display->endFrame();
    }
    unsigned long shown = millis();
#ifdef PIN_VIBRATION
    if (!_node_prefs->vibe_quiet) {
      vibration.pulse(UI_HAPTIC_LONG_MS);
      unsigned long t = millis();
      while (millis() - t < UI_HAPTIC_LONG_MS + 50) vibration.loop();
    }
#endif
    while (millis() - shown < 3000) delay(10);   // long enough to read warning
    if (_display != NULL) _display->turnOff();
  } else if (_display != NULL) {
    // "Power off" stays up while the board buzzes, then the board turns the display off
    _display->turnOn();
    _display->startFrame();
    big(*_display);
    _display->setColor(UIColor::primary_txt);
    _display->drawTextCentered(_display->width() / 2, (_display->height() - LH) / 2 + TEXT_DY, T(S_POWER_OFF));
    _display->endFrame();
  }
  shutdown();
}

// ---- history kept over a power off or reset: written when it changed (at most every
// UI_HIST_SAVE_MILLIS, to spare the flash), at hibernate and before a firmware update; read at start

#ifndef UI_HIST_SAVE_MILLIS
  #define UI_HIST_SAVE_MILLIS  (10 * 60 * 1000UL)
#endif

#define HISTORY_FILE  "/ui_hist"
#define HISTORY_MAGIC 0x31484955UL   // "UIH1"

struct HistoryHeader {
  uint32_t magic;
  uint16_t entry_size;   // a build with another layout ignores the file
  uint8_t slots, count;
  int16_t head;
};
// the file is the header plus the ring buffer as it is in RAM (no copy, no extra buffer)

uint32_t UITask::historyHash() const {
  uint32_t h = 2166136261UL;   // FNV-1a over the count, the head and the ring
  const uint8_t* p = (const uint8_t*)_msgs;
  for (size_t i = 0; i < sizeof(_msgs); i++) h = (h ^ p[i]) * 16777619UL;
  return (h ^ (uint32_t)_msg_count ^ ((uint32_t)(uint16_t)_msg_head << 8)) * 16777619UL;
}

void UITask::saveHistory() {
  saveLearnedWords();   // only when a new word was learned
  uint32_t hash = historyHash();
  if (hash == _hist_hash) return;   // as on flash already
  if (_msg_count == 0) {
    the_mesh.removeUIData(HISTORY_FILE);
  } else {
    HistoryHeader h = { HISTORY_MAGIC, (uint16_t)sizeof(UIMsgEntry), UI_MSG_HISTORY, (uint8_t)_msg_count, (int16_t)_msg_head };
    if (!the_mesh.saveUIData(HISTORY_FILE, (const uint8_t*)&h, sizeof(h), (const uint8_t*)_msgs, sizeof(_msgs))) return;
  }
  _hist_hash = hash;
}

void UITask::loadHistory() {
  HistoryHeader h;
  int n = the_mesh.loadUIData(HISTORY_FILE, (uint8_t*)&h, sizeof(h));
  if (n < 0) return;
  bool ok = n == (int)sizeof(h) && h.magic == HISTORY_MAGIC && h.entry_size == sizeof(UIMsgEntry) &&
            h.slots == UI_MSG_HISTORY && h.count <= UI_MSG_HISTORY && h.head >= 0 && h.head < UI_MSG_HISTORY &&
            the_mesh.loadUIData(HISTORY_FILE, (uint8_t*)_msgs, sizeof(_msgs), sizeof(h)) == (int)sizeof(_msgs);
  if (!ok) {
    memset(_msgs, 0, sizeof(_msgs)); _msg_count = 0; _msg_head = -1;
    the_mesh.removeUIData(HISTORY_FILE);   // another layout: of no use
    _hist_hash = historyHash();
    return;
  }
  _msg_count = h.count;
  _msg_head = h.head;
  for (int i = _msg_count - 1; i >= 0; i--) {   // oldest first: fresh ids in this session
    UIMsgEntry* m = historyAt(i);
    m->seq = ++_msg_seq;
    m->from[sizeof(m->from) - 1] = 0;
    m->text[sizeof(m->text) - 1] = 0;
    if (m->state == MSG_OUT_PENDING) m->state = MSG_OUT_FAILED;   // its timer did not survive
    m->tries_left = 0;
  }
  // the file differs only in what every load makes again (ids, pending -> failed): no write until a real change
  _hist_hash = historyHash();
}

void UITask::shutdown(bool restart) {
#ifdef PIN_BUZZER
  buzzer.shutdown();
  uint32_t buzzer_timer = millis();
  while (buzzer.isPlaying() && (millis() - buzzer_timer) < 2500) buzzer.loop();
#endif
#ifdef PIN_VIBRATION
  vibration.stop();
#endif
  the_mesh.flushPendingWrites();   // contacts/paths learned in the last moments
  saveLearnedWords();
  if (restart) _board->reboot();
  else _board->powerOff();
}

#ifndef UI_BATT_LOW_CHECKS
  #define UI_BATT_LOW_CHECKS  3   // battery checks (8 s apart) below the limit before powering off
#endif

#ifndef UI_RESUME_MILLIS
  #define UI_RESUME_MILLIS  (5 * 60 * 1000UL)   // screen off for less than this: wake where you left off
#endif

void UITask::wakeDisplay() {
  _display->turnOn();
  applyContrast();
  // writing or reading something when the screen timed out: keep it, otherwise standby
  if (_locked || _depth <= 1 || current() == _splash || millis() - _off_at > UI_RESUME_MILLIS) home();
  _auto_off = millis() + autoOffMillis();
  _skip_auto_lock = false;
  _next_refresh = 0;
}

char UITask::checkDisplayOn(char c) {
  noteInput();   // power save: in use
  if (_display != NULL) {
    if (!_display->isOn()) {
      wakeDisplay();   // wake only, consume the key
      // turns made while the screen was off must not act on the woken screen
      while (rotary_input.poll() != RotaryInputEvent::None) { }
      c = 0;
    }
    _auto_off = millis() + autoOffMillis();
    _skip_auto_lock = false;
    _next_refresh = 0;
  }
  return c;
}

// box over the screen, up to three lines, with a 2 px dark halo so it separates cleanly from bright rows underneath
void UITask::renderAlert() {
  big(*_display);
  uint8_t starts[3], lens[3];
  int n = ui::wrapLines(_alert, _display->width() / CW, starts, lens, 3);
  if (n < 1) n = 1;
  int h = n * LH + 6, y = (_display->height() - h) / 2;
  _display->setColor(UIColor::popup_bkg);
  _display->fillRect(0, y - 2, _display->width(), h + 4);
  _display->setColor(UIColor::popup_txt);
  _display->drawRect(2, y, _display->width() - 4, h);
  drawLines(*_display, y + 3, n, _alert, 3);
}

// low battery: one warning below 10% (again after charging above 20%), power off below the limit
void UITask::checkBattery() {
  uint16_t raw = getBattMilliVolts();
  // below ~2.5 V no LiPo-powered nRF52 is still running: such a reading is a broken divider or
  // ADC, and acting on it would switch the device off right after every boot
  if (raw < UI_BATT_MIN_PLAUSIBLE_MV) return;
  // the shown value moves slowly (a transmit pulls the cell down for a moment)
  _batt_mv = _batt_mv == 0 ? raw : (uint16_t)((3UL * _batt_mv + raw) / 4);
  uint16_t mv = _batt_mv;
  bool external = board.isExternalPowered();
  int pct = battPercent(mv);
  if (external || pct >= LOW_BATT_REARM) _low_batt_warned = false;
  if (!external && pct < LOW_BATT_PERCENT && !_low_batt_warned) {
    _low_batt_warned = true;
    haptic(UI_HAPTIC_LONG_MS);
    if (_display != NULL && _display->isOn()) showAlert(T(S_BATT_LOW), 3000);
  }
#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  // power off only after UI_BATT_LOW_CHECKS low readings in a row (raw ones: the average lags)
  if (raw < AUTO_SHUTDOWN_MILLIVOLTS && !external) _low_count++;
  else _low_count = 0;
  if (_low_count >= UI_BATT_LOW_CHECKS) {
    if (_display != NULL) {
      _display->turnOn();
      _display->startFrame();
      big(*_display);
      _display->setColor(UIColor::warning_txt);
      drawLines(*_display, 0, 2, T(S_BATT_EMPTY), 2);
      _display->drawTextCentered(_display->width() / 2, 3 * LH + TEXT_DY, T(S_POWER_OFF));
      _display->endFrame();
      delay(2000);
    }
    hibernate(true);
  }
#endif
}

#ifndef UI_COMBO_OFF_MILLIS
  #define UI_COMBO_OFF_MILLIS   2500
#endif
#ifndef UI_COMBO_SHOW_MILLIS
  #define UI_COMBO_SHOW_MILLIS  500
#endif

// "Power off" + a bar filling up to the power off + "Let go to cancel"
void UITask::drawPowerOffCountdown(unsigned long held) {
  DisplayDriver& d = *_display;
  d.startFrame();
  big(d);
  d.setColor(UIColor::primary_txt);
  d.drawTextCentered(d.width() / 2, TEXT_DY, T(S_POWER_OFF));
  unsigned long span = UI_COMBO_OFF_MILLIS - UI_COMBO_SHOW_MILLIS;
  unsigned long el = held > UI_COMBO_SHOW_MILLIS ? held - UI_COMBO_SHOW_MILLIS : 0;
  if (el > span) el = span;
  int full = d.width() - 8;
  d.drawRect(4, LH + 4, full, 8);
  d.fillRect(6, LH + 6, (int)(el * (unsigned long)(full - 4) / span), 4);
  d.drawTextCentered(d.width() / 2, 2 * LH + TEXT_DY, T(S_LET_GO_1));
  d.drawTextCentered(d.width() / 2, 3 * LH + TEXT_DY, T(S_LET_GO_2));
  d.endFrame();
}

void UITask::loop() {
  uiRequestsTick(this);   // repeater admin / telemetry requests that got no answer
#if defined(UI_HAS_ROTARY_INPUT) && defined(PIN_ENCODER_BTN) && defined(PIN_USER_BTN)
  // Back + push held together: power off after UI_COMBO_OFF_MILLIS; from UI_COMBO_SHOW_MILLIS the
  // screen shows the countdown, letting go before the end cancels
  static unsigned long combo_sleep_at = 0;
  static bool combo_shown = false, combo_was_off = false;
  if (encoder_btn.isPressed() && user_btn.isPressed()) {
    if (_locked) {
      combo_sleep_at = 0;   // keys locked: the combo does nothing (no power off, no unlock)
    } else if (combo_sleep_at == 0) {
      combo_sleep_at = millis();
    } else if (millis() - combo_sleep_at >= UI_COMBO_OFF_MILLIS) {
      combo_sleep_at = 0;
      combo_shown = false;
      encoder_btn.cancelClick();
      user_btn.cancelClick();
      hibernate(false);
      return;
    } else if (_display != NULL && millis() - combo_sleep_at >= UI_COMBO_SHOW_MILLIS) {
      if (!combo_shown) {
        combo_shown = true;
        combo_was_off = !_display->isOn();
        if (combo_was_off) { _display->turnOn(); applyContrast(); }
      }
      drawPowerOffCountdown(millis() - combo_sleep_at);
    }
    // While both buttons are held together, consume and suppress individual events
    encoder_btn.check();
    user_btn.check();
    encoder_btn.cancelClick();
    user_btn.cancelClick();
#ifdef PIN_VIBRATION
    vibration.loop();   // a buzz that was on when the combo started still ends on time
#endif
#ifdef PIN_BUZZER
    if (buzzer.isPlaying()) buzzer.loop();
#endif
    return;
  } else if (combo_sleep_at != 0) {
    // Both were held but released before the end: cancelled; no clicks from an uneven release
    encoder_btn.cancelClick();
    user_btn.cancelClick();
    combo_sleep_at = 0;
    if (combo_shown) {
      combo_shown = false;
      showAlert(T(S_CANCELLED), 800);
      _next_refresh = 0;
      // the screen was off before: back off once "Cancelled" has been read without locking
      _auto_off = millis() + (combo_was_off ? 900 : autoOffMillis());
      _skip_auto_lock = combo_was_off;
    }
  }
#endif

  char c = 0;
  int repeat = 1;

#ifdef UI_INPUT_BUTTONS
  // The board's own buttons, the way companion-new reads them; only Next/Prev differ from an encoder:
  //   one button (user_btn / analog_btn):  click = Next (down), double click = Back, hold = Enter,
  //                                        triple click = menu (what holding the encoder push does)
  //   joystick (UI_HAS_JOYSTICK):          right = Next, left = Prev, centre press (user_btn) = Enter,
  //                                        hold = menu, back_btn: click = Back, hold = standby / rescue
  //   joystick with up and down (UI_JOY4): up / down = Prev / Next, held they repeat; right = open, left = Back,
  //                                        and the screens that use the four ways (see KEY_UP.. below)
  //   an analog button next to user_btn (PIN_USER_BTN_ANA) does what user_btn does
  // Locked: any button shows how to unlock, hold Enter (joystick: hold Back) unlocks.
  {
    int ev_main = BUTTON_EVENT_NONE, ev_ana = BUTTON_EVENT_NONE, ev_back = BUTTON_EVENT_NONE;
    int ev_l = BUTTON_EVENT_NONE, ev_r = BUTTON_EVENT_NONE, ev_u = BUTTON_EVENT_NONE, ev_d = BUTTON_EVENT_NONE;
#ifdef PIN_USER_BTN
    ev_main = user_btn.check();
#endif
#if UI_HAS_JOYSTICK
    // left / right repeat while held, like up / down (Petko 2026-12-04); check() only keeps their debounce state.
    // Lock onto the first pressed direction until released so a slight diagonal does not jump axes.
    static JoyRepeat joy_rep[4];   // 0=UP, 1=DOWN, 2=LEFT, 3=RIGHT
    static int8_t joy_active = -1;
    joystick_left.check();
    joystick_right.check();
    bool jp[4] = { false, false, joystick_left.isPressed(), joystick_right.isPressed() };
#ifdef UI_JOY4
    jp[0] = joy_up.isPressed();
    jp[1] = joy_down.isPressed();
#endif
    if (joy_active >= 0 && !jp[joy_active]) joy_active = -1;
    if (joy_active < 0) {
      for (int i = 0; i < 4; i++) if (jp[i]) { joy_active = i; break; }
    }
    int8_t joy_dir = -1;
    int joy_steps = 1;
    for (int i = 0; i < 4; i++) {
      if (joy_rep[i].step(i == joy_active && jp[i])) {
        joy_dir = i;
        UIScreen* cs = current();
        joy_steps = (cs && cs->wantsAccel()) ? ui::joyRepeatStep(joy_rep[i].n) : 1;
      }
    }
    if (joy_dir == 0) ev_u = BUTTON_EVENT_CLICK;
    else if (joy_dir == 1) ev_d = BUTTON_EVENT_CLICK;
    else if (joy_dir == 2) ev_l = BUTTON_EVENT_CLICK;
    else if (joy_dir == 3) ev_r = BUTTON_EVENT_CLICK;
    ev_back = back_btn.check();
#endif
#ifdef PIN_USER_BTN_ANA
    static unsigned long ana_read = 0;
    if (millis() - ana_read > 10) { ev_ana = analog_btn.check(); ana_read = millis(); }
#endif
    bool any = ev_main || ev_ana || ev_back || ev_l || ev_r || ev_u || ev_d;
    if (any && current() == _splash && (ev_main == BUTTON_EVENT_LONG_PRESS || ev_back == BUTTON_EVENT_LONG_PRESS)) {
      enterRescue();   // held while the splash shows
      any = false;
    }
    if (any && _locked && !in_rescue) {
#if UI_HAS_JOYSTICK
      bool unlock = ev_back == BUTTON_EVENT_LONG_PRESS;
#else
      bool unlock = ev_main == BUTTON_EVENT_LONG_PRESS || ev_ana == BUTTON_EVENT_LONG_PRESS;
#endif
      noteInput();
      if (_display != NULL && !_display->isOn()) wakeDisplay();
      if (unlock) {
        _locked = false;
        haptic(UI_HAPTIC_CLICK_MS);
        showAlert(T(S_UNLOCKED), 800);
      } else {
        showAlert(T(S_LOCKED), 1500);
      }
      if (_display != NULL) _auto_off = millis() + autoOffMillis();
    } else if (any) {
      char k = 0;
#if UI_HAS_JOYSTICK
      if (ev_main == BUTTON_EVENT_CLICK) k = KEY_ENTER;
      else if (ev_main == BUTTON_EVENT_LONG_PRESS) k = KEY_CONTEXT_MENU;
      else if (joy_dir >= 0) {
        static const char JKEYS[4] = { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT };
#ifdef UI_JOY4
        uint8_t d = ui::remapDirIdx((uint8_t)joy_dir, _node_prefs->ui_axes, _node_prefs->ui_flip != 0);
        k = JKEYS[d];
#else
        uint8_t d = ui::remapDirIdx((uint8_t)joy_dir, 0, _node_prefs->ui_flip != 0);
        k = (d == 3) ? KEY_NEXT : KEY_PREV;
#endif
        repeat = joy_steps;
      }
      else if (ev_back == BUTTON_EVENT_CLICK) k = KEY_CANCEL;
      else if (ev_back == BUTTON_EVENT_LONG_PRESS) k = KEY_HOME;
#else
      int ev = ev_main ? ev_main : ev_ana;
      if (ev == BUTTON_EVENT_CLICK) k = KEY_NEXT;
      else if (ev == BUTTON_EVENT_DOUBLE_CLICK) k = KEY_CANCEL;
      else if (ev == BUTTON_EVENT_LONG_PRESS) k = KEY_ENTER;
      else if (ev == BUTTON_EVENT_TRIPLE_CLICK) k = KEY_CONTEXT_MENU;
#endif
      // the first press only wakes the screen (checkDisplayOn consumes it)
      if (k != 0) c = checkDisplayOn(k);
      else if (_display != NULL && !_display->isOn()) checkDisplayOn(0);
      if (c != 0) haptic(UI_HAPTIC_CLICK_MS);
    }
  }
#else
  // key lock: turning does nothing (not even waking the screen), a press only shows how to unlock,
  // hold Back unlocks
  if (_locked && !in_rescue) {
    while (rotary_input.poll() != RotaryInputEvent::None) { }
    int e1 = encoder_btn.check(), e2 = user_btn.check();
    if (e2 == BUTTON_EVENT_LONG_PRESS) {
      noteInput();   // power save step 2: radio and Bluetooth wake with the screen
      _locked = false;
      if (_display != NULL && !_display->isOn()) wakeDisplay();
      haptic(UI_HAPTIC_CLICK_MS);
      showAlert(T(S_UNLOCKED), 800);
      if (_display != NULL) _auto_off = millis() + autoOffMillis();
    } else if (e1 != BUTTON_EVENT_NONE || e2 != BUTTON_EVENT_NONE) {
      noteInput();
      if (_display != NULL) {
        if (!_display->isOn()) wakeDisplay();
        _auto_off = millis() + autoOffMillis();
      }
      showAlert(T(S_LOCKED), 1500);
    }
  }

  // encoder push: click = Enter, hold = context / quick menu
  int ev = _locked ? BUTTON_EVENT_NONE : encoder_btn.check();
  if (ev == BUTTON_EVENT_CLICK) c = checkDisplayOn(KEY_ENTER);
  else if (ev == BUTTON_EVENT_LONG_PRESS) c = checkDisplayOn(KEY_CONTEXT_MENU);

  // Back: click = up one level, hold = standby; held while the splash shows = CLI rescue
  if (c == 0 && !_locked) {
    ev = user_btn.check();
    if (ev == BUTTON_EVENT_CLICK) {
      c = checkDisplayOn(KEY_CANCEL);
    } else if (ev == BUTTON_EVENT_LONG_PRESS) {
      if (current() == _splash) enterRescue();
      else c = checkDisplayOn(KEY_HOME);
    }
  }

  // rotation: all detents queued since the last loop, faster turns move further
  if (c == 0) {
    int net = 0;
    for (int guard = 0; guard < 16 && !_locked; guard++) {   // locked: drained above, turning does nothing
      RotaryInputEvent r = rotary_input.poll();
      if (r == RotaryInputEvent::None) break;
      net += (r == RotaryInputEvent::Next) ? 1 : -1;
    }
    _raw_detents += net;
    if (net != 0) {   // after a battery change the first turn or press shows what is fitted: keep it
      RotaryInputMode m = rotary_input.mode();
      uint8_t v = m == RotaryInputMode::Buttons ? 2 : m == RotaryInputMode::Encoder ? 1 : 0;
      if (v != 0 && _node_prefs->ui_input != v) {
        _node_prefs->ui_input = v;
        the_mesh.savePrefs();
      }
      int8_t dir = net > 0 ? 1 : -1;
      int n = net > 0 ? net : -net;
      unsigned long now = millis();
      unsigned long per_detent = (now - _last_turn) / n;
      // buttons repeat at their own pace while held; only a turning encoder speeds up, and only where useful
      UIScreen* cs = current();
      int steps = (buttonsFitted() || !cs || !cs->wantsAccel()) ? 1 : ui::accelSteps(per_detent, dir == _last_dir);
      _last_turn = now;
      _last_dir = dir;
      c = checkDisplayOn(dir > 0 ? KEY_NEXT : KEY_PREV);
      repeat = n * steps;
      if (c != 0) haptic(UI_HAPTIC_TICK_MS);
    }
  } else {
    haptic(UI_HAPTIC_CLICK_MS);
  }

  // 5-way input (the encoder pins as two three-state axes): remembered as soon as it is found, then the four
  // directions as KEY_UP/DOWN/LEFT/RIGHT with hold repeat, active-axis lock, and Flip 180 support
  if (fiveWay()) {
    if (_node_prefs->ui_input != 3) {
      _node_prefs->ui_input = 3;
      the_mesh.savePrefs();
    }
    uint8_t dm = _locked ? 0 : rotary_input.directions();
    static JoyRepeat fw_rep[4];
    static int8_t fw_active = -1;
    static const uint8_t BITS[4] = { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };
    static const char KEYS[4] = { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT };
    if (fw_active >= 0 && !(dm & BITS[fw_active])) fw_active = -1;
    if (fw_active < 0) {
      for (int i = 0; i < 4; i++) if (dm & BITS[i]) { fw_active = i; break; }
    }
    char k = 0;
    int fw_steps = 1;
    for (int i = 0; i < 4; i++) {
      if (fw_rep[i].step(i == fw_active && (dm & BITS[i])) && k == 0) {
        uint8_t d = ui::remapDirIdx((uint8_t)i, 0, _node_prefs->ui_flip != 0);   // ui_axes already applied in rotary_input
        k = KEYS[d];
        UIScreen* cs = current();
        fw_steps = (cs && cs->wantsAccel()) ? ui::joyRepeatStep(fw_rep[i].n) : 1;
      }
    }
    if (_locked && rotary_input.directions() != 0) {   // locked: only shows how to unlock
      static unsigned long lock_hint = 0;
      if (millis() - lock_hint > 1500) {
        lock_hint = millis();
        noteInput();
        if (_display != NULL) { if (!_display->isOn()) wakeDisplay(); _auto_off = millis() + autoOffMillis(); }
        showAlert(T(S_LOCKED), 1500);
      }
    }
    if (c == 0 && k != 0) {
      c = checkDisplayOn(k);
      if (c != 0) { repeat = fw_steps; haptic(UI_HAPTIC_TICK_MS); }
    }
  }
#endif

  if (c != 0) {
    if (_alert_expiry != 0) _alert_expiry = 0;   // next user action clears any toast alert
    if (c == KEY_HOME && keyboardLeave(this)) {
      // left the keyboard (or asked)
    } else if (c == KEY_HOME) {
      if (current() == standby && _depth == 1 && !in_rescue) {
        lock();   // hold Back on standby: key lock, screen off
      } else {
        if (current() == send_undo) send_undo->handleInput(KEY_CANCEL);   // the message does not go
        home();
      }
    } else {
      for (int k = 0; k < repeat; k++) {
        UIScreen* s = current();
        bool handled = s && s->handleInput(c);
        char key = c;
        if (!handled && c >= KEY_LEFT && c <= KEY_RIGHT) {   // a way the screen has no use for
          key = c == KEY_UP ? KEY_PREV : c == KEY_DOWN ? KEY_NEXT : c == KEY_RIGHT ? KEY_ENTER : KEY_CANCEL;
          handled = s && s->handleInput(key);
        }
        if (!handled && key == KEY_CANCEL) {
          if (_depth > 1) pop();
          else if (_depth > 0 && _display != NULL && !in_rescue) {   // Back on standby = screen off (_depth == 0 is splash)
            _display->turnOff();
            _off_at = millis();
            if (_node_prefs->ui_lock % 2 == LOCK_AUTO) _locked = true;
          }
        }
        if (current() != s) break;   // a step opened or closed a screen: the rest is not for it
      }
    }
    if (_display != NULL && _display->isOn()) { _auto_off = millis() + autoOffMillis(); _skip_auto_lock = false; }
    _next_refresh = 0;
  }

#ifdef PIN_BUZZER
  if (buzzer.isPlaying()) buzzer.loop();
#endif

  if (trackReception() && current() == standby) _next_refresh = 0;   // the activity dot in the status row
  checkAckTimeouts();
  if (!_deep_sleep) rangePoll(this);
  tracePoll(this);
  if (_air_next == 0 || timeReached(_air_next)) {   // the airtime of the last hour, a sample a minute
    _air_next = millis() + 60000UL;
    sampleAirtime();
  }

  // the antenna question is still open (receive only): a short reminder now and then
  if (!_deep_sleep && _ask_antenna && timeReached(_ant_remind)) {
    _ant_remind = millis() + ANT_REMIND_MILLIS;
#ifdef PIN_VIBRATION
    if (!_node_prefs->vibe_quiet) vibration.playPattern(HAPTIC_REMIND, sizeof(HAPTIC_REMIND) / sizeof(HAPTIC_REMIND[0]));
#endif
  }

  UIScreen* s = current();
  if (s) s->poll();

  if (_display != NULL && _display->isOn()) {
    if (_alert_expiry != 0 && timeReached(_alert_expiry)) _alert_expiry = 0;   // expired: forget it
    if ((_next_refresh == 0 || timeReached(_next_refresh)) && current()) {
      _display->startFrame();
      int delay_millis = current()->render(*_display);
      if (_alert_expiry != 0 && !timeReached(_alert_expiry)) {
        renderAlert();
        long rem = (long)(_alert_expiry - millis());   // signed: it may have expired while rendering
        unsigned long alert_left = rem > 0 ? (unsigned long)rem : 0;
        if ((unsigned long)delay_millis > alert_left) delay_millis = alert_left;
      }
      _next_refresh = millis() + delay_millis;
      _display->endFrame();
    }
    if (timeReached(_auto_off) && !in_rescue) {
      _display->turnOff();
      _off_at = millis();
      if (_node_prefs->ui_lock % 2 == LOCK_AUTO && !_skip_auto_lock) _locked = true;
      _skip_auto_lock = false;
    }
  }

#ifdef PIN_VIBRATION
  vibration.loop();
#endif

  if (next_batt_chck == 0 || timeReached(next_batt_chck)) {
    checkBattery();
    next_batt_chck = millis() + 8000;
  }

  // history changed since it was last written: keep it over a reset as well
  if (_hist_check == 0) _hist_check = millis() + UI_HIST_SAVE_MILLIS;
  if (timeReached(_hist_check)) {
    _hist_check = millis() + UI_HIST_SAVE_MILLIS;
    saveHistory();
  }
}
