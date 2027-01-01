// Part of UITask.cpp, included there in one translation unit: shared state, strings, icons and text helpers.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.

// Block / mute actions and the Blocked list need the companion filter (MyMesh.h defines
// WITH_PACKET_FILTER unless NO_PACKET_FILTER; the simulator has its own stand-in).
#if defined(WITH_PACKET_FILTER) || defined(UI_SIM)
  #define UI_FILTER
#endif

// Input: UI_INPUT_ENCODER (the Faketec: rotary encoder or two buttons on its pins, push = Enter, Back button)
// or UI_INPUT_BUTTONS (UI_ONE_BUTTON, any other board: the buttons the board already has, see the table in
// UITask::loop). Only the Faketec has an encoder.
#if defined(UI_HAS_ROTARY_INPUT) && defined(PIN_ENCODER_BTN) && defined(PIN_USER_BTN)
  #define UI_INPUT_ENCODER
#elif defined(UI_ONE_BUTTON) && (defined(PIN_USER_BTN) || defined(PIN_USER_BTN_ANA))
  #define UI_INPUT_BUTTONS
  #include <helpers/ui/RotaryInput.h>
  // no encoder: the same interface, never turns; the keys come from the buttons in UITask::loop
  class NoRotaryInput : public RotaryInput {
  public:
    bool begin() override { return true; }
    RotaryInputEvent poll() override { return RotaryInputEvent::None; }
    bool isReady() const override { return true; }
    RotaryInputMode mode() const override { return RotaryInputMode::Encoder; }
  };
  static NoRotaryInput rotary_input;
  // A 5-way joystick (Wio Tracker L1, GAT562, Muzi Base) also has up and down, which the stock UI never reads:
  // the buttons are made here, so the stock companion-new builds are not touched.
  #if UI_HAS_JOYSTICK && defined(JOYSTICK_UP) && defined(JOYSTICK_DOWN)
    #define UI_JOY4
    static MomentaryButton joy_up(JOYSTICK_UP, 1000, true, true, false);
    static MomentaryButton joy_down(JOYSTICK_DOWN, 1000, true, true, false);
  #endif
  // The screens ask only for this: an input that delivers KEY_UP / KEY_DOWN / KEY_LEFT / KEY_RIGHT (with hold repeat for
  // up / down). The joystick above is one source; another (e.g. a Faketec 5-way) defines UI_FOUR_WAY and sends the same keys.
  #ifdef UI_JOY4
    #define UI_FOUR_WAY
  #endif
#else
  #error "ui-encoder needs an encoder (UI_HAS_ROTARY_INPUT, PIN_ENCODER_BTN, PIN_USER_BTN) or UI_ONE_BUTTON with PIN_USER_BTN"
#endif

  // a held direction repeats like the Faketec 5-way does: after 400 ms, every 150 ms, every 70 ms after 8 steps
  struct JoyRepeat {
    bool held = false;
    uint8_t n = 0;
    unsigned long next = 0, off_at = 0;
    bool step(bool pressed) {
      unsigned long now = millis();
      if (!pressed) { if (held) { held = false; off_at = now; } return false; }
      if (!held) {
        if (now - off_at < 30) return false;   // contact bounce
        held = true; n = 0; next = now + 400;
        return true;
      }
      if ((long)(now - next) >= 0) {
        if (n < 255) n++;
        next = now + (n >= 8 ? 70 : 150);
        return true;
      }
      return false;
    }
  };

// The screens ask only this: does the input deliver KEY_UP / KEY_DOWN / KEY_LEFT / KEY_RIGHT? A joystick board always
// does; the Faketec only in "5-way" input mode (the encoder pins read as two three-state axes), found out at run time.
#ifdef UI_INPUT_ENCODER
  #define UI_FOUR_WAY
static bool fourWay() { return rotary_input.mode() == RotaryInputMode::FiveWay; }
#elif defined(UI_JOY4)
static bool fourWay() { return true; }
#else
static bool fourWay() { return false; }
#endif

#ifndef ENCODER_STEPS_PER_DETENT
  #define ENCODER_STEPS_PER_DETENT 4
#endif
#ifndef ENCODER_REVERSE
  #define ENCODER_REVERSE false
#endif

#define BOOT_SCREEN_MILLIS   2500     // hold Back while the splash shows -> CLI rescue
#define MARQUEE_PAUSE_MILLIS 1000
#define MARQUEE_STEP_MILLIS  300
#define NEW_MSG_HIGHLIGHT    3000
#define SEND_UNDO_MILLIS     3000     // a message waits this long, Back cancels it
#define VALID_EPOCH          1735689600UL   // 2025-01-01; VolatileRTCClock boots in May 2024, so earlier means "no clock yet"
#define LOW_BATT_PERCENT     10       // warn once below this
#define LOW_BATT_REARM       20       // ... and again after charging above this
#define ANT_REMIND_MILLIS    (5 * 60 * 1000UL)   // unanswered antenna question: a buzz this often

// haptic dictionary (ms): key press, confirmed action, channel msg, direct msg, low battery / power off
#ifndef UI_HAPTIC_CLICK_MS
  #define UI_HAPTIC_CLICK_MS  25
#endif
#ifndef UI_HAPTIC_TICK_MS
  #define UI_HAPTIC_TICK_MS   0     // per encoder detent, off: the encoder has mechanical clicks
#endif
#define UI_HAPTIC_ACK_MS      120
#define UI_HAPTIC_DELIVERED   60
#define UI_HAPTIC_LONG_MS     600
static const uint16_t HAPTIC_CHANNEL[] = { 200 };
static const uint16_t HAPTIC_DIRECT[]  = { 150, 150, 150 };
static const uint16_t HAPTIC_FAILED[]  = { 300, 150, 300 };   // a sent message was not delivered
static const uint16_t HAPTIC_REMIND[]  = { 80, 120, 80 };     // the antenna question still waits

#define COLOR_BLACK  0

#include <helpers/ui/companion-new/icons.h>

using ui::utf8Len;
using ui::utf8Skip;
using ui::utf8Slice;

// millis() wraps after 49.7 days: compare by difference, never by absolute value
static inline bool timeReached(unsigned long t) { return (long)(millis() - t) >= 0; }

// 8x8 icons, MSB first rows (Adafruit drawBitmap format)
static const uint8_t icon_mail[]    = { 0xFF, 0xC3, 0xA5, 0x99, 0x81, 0x81, 0xFF, 0x00 };
static const uint8_t icon_bt[]      = { 0x10, 0x18, 0x54, 0x38, 0x38, 0x54, 0x18, 0x10 };
static const uint8_t icon_hash[]    = { 0x24, 0x24, 0x7E, 0x24, 0x7E, 0x24, 0x24, 0x00 };
static const uint8_t icon_person[]  = { 0x18, 0x3C, 0x3C, 0x18, 0x00, 0x3C, 0x7E, 0x00 };
static const uint8_t icon_unread[]  = { 0x00, 0x00, 0x18, 0x3C, 0x3C, 0x18, 0x00, 0x00 };
static const uint8_t icon_sent[]    = { 0x20, 0x30, 0x38, 0x3C, 0x38, 0x30, 0x20, 0x00 };
static const uint8_t icon_pending[] = { 0x3C, 0x42, 0x91, 0x91, 0x9D, 0x81, 0x42, 0x3C };
static const uint8_t icon_acked[]   = { 0x00, 0x01, 0x03, 0x86, 0xCC, 0x78, 0x30, 0x00 };
static const uint8_t icon_failed[]  = { 0x00, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x00 };
static const uint8_t icon_bolt[]    = { 0x08, 0x10, 0x30, 0x7C, 0x18, 0x10, 0x20, 0x00 };
static const uint8_t icon_radio[]   = { 0x92, 0x54, 0x38, 0x10, 0x10, 0x10, 0x10, 0x00 };
static const uint8_t icon_batt[]    = { 0x18, 0x7E, 0x42, 0x5A, 0x5A, 0x42, 0x7E, 0x00 };
static const uint8_t icon_pin[]     = { 0x38, 0x44, 0x54, 0x44, 0x38, 0x10, 0x10, 0x00 };
static const uint8_t icon_knob[]    = { 0x3C, 0x42, 0x99, 0xBD, 0xBD, 0x99, 0x42, 0x3C };
static const uint8_t icon_back[]    = { 0x10, 0x30, 0x7F, 0xFF, 0x7F, 0x30, 0x10, 0x00 };
static const uint8_t icon_mute[]    = { 0x10, 0x35, 0xF2, 0xF5, 0xF0, 0x30, 0x10, 0x00 };
static const uint8_t icon_up[]     = { 0x10, 0x38, 0x7C, 0xFE, 0x38, 0x38, 0x38, 0x00 };   // they hear us
static const uint8_t icon_down[]   = { 0x38, 0x38, 0x38, 0xFE, 0x7C, 0x38, 0x10, 0x00 };   // we hear them
static const uint8_t icon_range[]  = { 0x00, 0x42, 0x99, 0xA5, 0xA5, 0x99, 0x42, 0x00 };   // range test runs
static const uint8_t icon_tower[]   = { 0x10, 0x38, 0x10, 0x28, 0x28, 0x44, 0x44, 0x00 };
static const uint8_t icon_shift[]   = { 0x10, 0x38, 0x7C, 0xFE, 0x38, 0x38, 0x38, 0x00 };   // keyboard: shift on
static const uint8_t icon_shift_o[] = { 0x10, 0x28, 0x44, 0xEE, 0x28, 0x28, 0x38, 0x00 };   // shift off (outline)
static const uint8_t icon_moon[]    = { 0x38, 0x60, 0xC0, 0xC0, 0xC0, 0x66, 0x3E, 0x00 };   // quiet hours
static const uint8_t icon_at[]      = { 0x7C, 0xC6, 0xBA, 0xA2, 0xAA, 0xA2, 0xBE, 0xC6 };   // a mention: a badge with the @ (the font's 5x7) cut out
static const uint8_t icon_star[]    = { 0x18, 0x18, 0xFF, 0x7E, 0x3C, 0x3C, 0x66, 0x42 };   // favourite contact
static const uint8_t icon_gear[]    = { 0x5A, 0x7E, 0xE7, 0xC3, 0xC3, 0xE7, 0x7E, 0x5A };   // settings (the menu tab strip)
static const uint8_t icon_screen[]  = { 0xFF, 0x81, 0x81, 0x81, 0xFF, 0x18, 0x3C, 0x00 };   // Settings > Display
static const uint8_t icon_traffic[] = { 0x42, 0xE2, 0x42, 0x42, 0x42, 0x47, 0x42, 0x00 };   // Network > Traffic: up / down
static const uint8_t icon_bars[]    = { 0x02, 0x02, 0x0A, 0x0A, 0x2A, 0x2A, 0xAA, 0xAA };   // Network > Range
#include "ui_icons16.h"

static const unsigned long AUTO_OFF_TABLE[] = { 15000, 30000, 60000, 300000 };
// brightness levels 1..13. The first NIGHT_LEVELS also lower the panel drive (DisplayDriver::setDim),
// which goes far below what contrast alone reaches; the rest are SSD1306 contrast with steps that
// grow because the eye barely sees the top ones. Levels 6, 10 and 13 are the old low / medium / high.
struct BrightStep { uint8_t contrast, dim; };
static const BrightStep BRIGHT_TABLE[] = {
  { 0x00, 2 }, { 0x30, 2 }, { 0x00, 1 },                                  // night
  { 0x01, 0 }, { 0x03, 0 }, { 0x08, 0 }, { 0x12, 0 }, { 0x24, 0 },
  { 0x40, 0 }, { 0x60, 0 }, { 0x8C, 0 }, { 0xC0, 0 }, { 0xFF, 0 },
};
#define BRIGHT_LEVELS ((int)(sizeof(BRIGHT_TABLE) / sizeof(BRIGHT_TABLE[0])))
#define NIGHT_LEVELS  3
#define DOTS_BOTTOM 0
#define DOTS_RIGHT  1
#define DOTS_NONE   2

#define NOTIFY_NO_PHONE 0
#define NOTIFY_ALWAYS   1
#define NOTIFY_NEVER    2

#define ANT_POWER_LOSS  0   // ask after a battery was put in (the default)
#define ANT_ALWAYS      1
#define ANT_NEVER       2

#define WAKE_DIRECT     0   // the screen turns on for direct messages and mentions
#define WAKE_ALL        1
#define WAKE_NEVER      2

#define LOCK_HAND       0
#define LOCK_AUTO       1

// ---------------------------------------------------------------- reset reason (antenna question)

// "after power loss": ask about the antenna only on a cold start (battery put in), not when waking
// from hibernate or after a reset. The board reads RESETREAS once at start-up (0 = power-on);
// boards that cannot tell report 0, so they are asked every time.
#ifdef UI_SIM
  static bool coldBoot() { return true; }
#elif defined(ESP32_PLATFORM)
  #include <esp_system.h>
  static bool coldBoot() { return esp_reset_reason() == ESP_RST_POWERON; }
#else
  static bool coldBoot() { return board.getResetReason() == 0; }
#endif

// ---------------------------------------------------------------- UI language (0 = BG, 1 = EN)

#define LANG_COUNT 2
static const char* LANG_NAMES[LANG_COUNT] = { "BG", "EN" };
static NodePrefs* lang_prefs = NULL;

enum StrId {
  S_AGE_S, S_AGE_M, S_AGE_H, S_AGE_D, S_EMPTY, S_YES, S_NO, S_ON, S_OFF,
  // messages
  S_MSGS, S_MSGS_N, S_NO_MSGS, S_ME, S_REPLY, S_RETRY, S_DEL, S_DEL_CONV, S_DEL_ALL, S_MARK_READ,
  S_DEL_Q, S_DEL_CONV_Q, S_DEL_ALL_Q, S_DELETED, S_ALL_DELETED, S_READ, S_NEW_FMT,
  S_NOT_DELIVERED_FMT,
  // writing
  S_WRITE, S_SEND, S_CLEAR, S_DISCARD, S_BACK_CANCEL, S_CANCELLED, S_SENT, S_SEND_FAIL,
  S_NO_TARGET, S_QUICK_MSGS, S_QUICK_N_FMT, S_EMPTY_SLOT, S_SAVE, S_SAVED, S_SAVE_FAIL,
  S_NAME_TITLE,
  // contacts / channels
  S_CONTACTS, S_CHANNELS, S_NO_CONTACTS, S_NO_CHANNELS, S_INFO, S_RESET_PATH, S_PATH_RESET,
  S_TYPE_CHAT, S_TYPE_RPT, S_TYPE_ROOM, S_TYPE_SENSOR, S_HOPS_FMT, S_DIRECT, S_FLOOD,
  S_HEARD_AGO_FMT, S_ID_FMT,
  // menus
  S_MENU, S_QUICK, S_SEND_ADV, S_SEND_ADV_ALL, S_ADV_SENT, S_ADV_FAIL, S_HIBERNATE, S_HIB_Q,
  // standby
  S_PHONE, S_HEARD_FMT, S_NOBODY, S_NOISE_FMT, S_NO_GPS, S_FIX, S_NOFIX, S_SAT_FMT, S_ALT_FMT,
  S_POWER_OFF, S_BATT_EMPTY, S_BATT_LOW, S_BATT_OUT, S_CHARGE, S_WAKE_HINT, S_GPS_ON, S_GPS_OFF,
  S_LOCKED, S_UNLOCKED, S_NAME_SAVED, S_NAME_ADV_Q,
  // antenna / transmit
  S_ANT_Q, S_TX_FMT, S_TX_IS_OFF, S_ANT_NEVER_Q,
  // settings
  S_SETTINGS, S_GRP_DISPLAY, S_GRP_INPUT, S_GRP_MSGS, S_GRP_RADIO, S_GRP_TIME, S_GRP_SYSTEM, S_SET_OFF,
  S_SET_BRIGHT, S_SET_DOTS, S_SET_MENU_SZ, S_SET_TEXT_SZ, S_SET_VIBE, S_SET_ENC, S_SET_STEPS, S_SET_SKIP, S_SET_NOTIFY,
  S_SET_DELCONF, S_SET_CSORT, S_SET_WAKE, S_SET_LOCK, S_SET_TXPOW, S_SET_ANT, S_SET_PRESET, S_SET_BATT, S_SET_NAME, S_SET_LANG, S_SET_TZ, S_SET_DST,
  S_ABOUT, S_RESCUE, S_RESCUE_Q, S_SET_DFU_USB, S_SET_DFU_BLE, S_DFU_USB_Q, S_DFU_BLE_Q, S_DFU_USB_L, S_DFU_BLE_L, S_DFU_FAIL, S_DFU_NO_USB, S_EDIT_HINT, S_OFF_15S, S_OFF_30S, S_OFF_1M, S_OFF_5M, S_NIGHT_FMT,
  S_DOTS_BOTTOM, S_DOTS_RIGHT, S_DOTS_NONE, S_SIZE_LARGE, S_SIZE_MEDIUM, S_SIZE_SMALL, S_SIZE_TINY, S_ENC_NORMAL, S_ENC_REVERSED,
  S_STEPS_FMT, S_NOTIFY_NO_PHONE, S_NOTIFY_ALWAYS, S_NOTIFY_NEVER, S_CSORT_NAME, S_CSORT_RECENT,
  S_ANT_POWER_LOSS, S_ANT_ALWAYS, S_ANT_NEVER, S_WAKE_DIRECT, S_WAKE_ALL, S_WAKE_NEVER, S_LOCK_HAND,
  S_LOCK_AUTO, S_PRESET_CUSTOM, S_DST_EU, S_VERSION_FMT, S_BATT_FMT, S_CONTACTS_FMT,
  S_UPTIME_FMT, S_CLOCK_FMT, S_NO_CLOCK, S_BOOT_FMT, S_BL_OURS, S_BL_OTHER, S_BL_NONE, S_RESCUE_L1, S_RESCUE_L2, S_RESCUE_L3,
  // tools
  S_NETWORK, S_NEARBY, S_AIRTIME, S_RANGE, S_TRACE, S_SEARCHING, S_NO_ANSWER, S_TRACE_NONE, S_TRACE_NO_PATH, S_MS_FMT, S_START, S_STOP, S_EVERY_FMT, S_OK_OF_FMT, S_PICK_TARGET, S_NO_TARGETS, S_AIR_HOUR_FMT, S_RX_FMT, S_TXN_FMT, S_ERR_FMT, S_RSSI_FMT, S_SNR_FMT, S_AIR_TOTAL_FMT, S_ATTEMPT_FMT, S_DELIVERED, S_NOT_DELIVERED, S_WAITING, S_NEW_CHANNEL, S_CH_TITLE, S_CH_ADDED, S_CH_EXISTS, S_CH_FULL, S_CH_BAD, S_MUTE, S_UNMUTE, S_MUTED, S_UNMUTED, S_DEL_X_Q, S_HARDWARE, S_ENCODER, S_TURNS_FMT, S_PRESSES_FMT, S_HOLDS_FMT, S_RAW_FMT, S_ADC_FMT, S_USB_FMT, S_RESET_FMT, S_WORDS, S_WORDS_Q_FMT, S_WORDS_NONE, S_TODAY, S_TURN_HINT, S_TRACE_WAIT_FMT,
  S_LET_GO_1, S_LET_GO_2, S_BUTTONS, S_PRESS_HINT, S_CHOOSE, S_SET_REPEAT, S_REPEAT_Q, S_REPEAT_FREQ, S_TEST_INPUT, S_TEST_VIBE, S_TEST_SCREEN,
  S_SET_QUIET, S_MAIL_FMT, S_LEFT_DH_FMT, S_LEFT_H_FMT, S_HIST_24H, S_NO_HISTORY,
  // block list
  S_BLOCK, S_BLOCK_Q_FMT, S_BLOCKED, S_BLOCKED_DONE, S_MUTE_SENDER, S_MUTE_SENDER_Q_FMT, S_MUTE_CHANNEL, S_MUTE_CHANNEL_Q_FMT,
  S_REMOVE_Q, S_REMOVED, S_LIST_FULL, S_TEST_MODE,
  // radio health (Airtime screen)
  S_TX_FIX_FMT, S_RADIO_ERR_FMT,
  // signal bars
  S_SET_SIG, S_MIN_FMT,
  // power save
  S_SET_PS1, S_SET_PS2, S_HOURS_FMT,
  // 5-way input (Faketec)
  S_FIVE_WAY, S_SET_FLIP_UD, S_SET_FLIP_LR, S_SET_SWAP, S_DIR_UP, S_DIR_DOWN, S_DIR_LEFT, S_DIR_RIGHT, S_DIR_BACK,
  S_SET_HOME_SZ, S_SYNC, S_SET_CLOCK, S_TIME_SET,
  // favourites, range graph, profiles
  S_FAV_YES, S_FAV_NO, S_GRAPH, S_BUZZ_YES, S_BUZZ_NO, S_PROFILE, S_PROF_NORMAL, S_PROF_QUIET, S_PROF_STEALTH, S_PROF_EMERG,
  // Settings > Hardware > Diagnose
  S_DIAG, S_DIAG_QUICK, S_DIAG_FULL, S_DIAG_TRACE, S_DIAG_STEP_FMT, S_DIAG_LEFT_FMT, S_DIAG_RESULT_FMT, S_DIAG_BUSY, S_DIAG_FULL_Q,
  S_DG_OK, S_DG_NOISE, S_DG_POWER, S_DG_TX, S_DG_TXLINK, S_DG_ANTENNA, S_DG_AGC, S_DG_GAIN, S_DG_CLOCK, S_DG_OTHER,
  // Network > Spectrum, About > build
  S_SPECTRUM, S_SPEC_TOP_FMT, S_SPEC_NO_IDLE, S_BUILD_FMT,
  // Band scan, Traffic log
  S_BAND_SCAN, S_BAND_NO_IDLE, S_TRAFFIC, S_NO_TRAFFIC,
  // Display flip, Path hash, Telemetry settings
  S_SET_FLIP_SCR, S_SET_PATH_HASH, S_SET_TELEM, S_TELEM_OFF, S_TELEM_TRUSTED, S_TELEM_ANYONE,
  // GPS extras
  S_GRID_FMT, S_FIX_AGE_FMT, S_POS_SAVED, S_POS_LAST,
  // Contact telemetry & trusted
  S_TELEM, S_TELEM_SENT, S_TRUSTED_YES, S_TRUSTED_NO, S_TEMP_FMT, S_HUM_FMT,
  // Repeater admin
  S_ADMIN, S_LOGIN, S_LOGIN_PWD, S_LOGIN_OK, S_LOGIN_FAIL, S_STATUS, S_CLI_CMD, S_REBOOT, S_REBOOT_Q, S_QUEUE_FMT, S_REPLY_TITLE,
  // Storage full
  S_STORAGE_FULL,
  // review of PR #116 (Petko 2026-12-19)
  S_BAND_STOPPED, S_BAND_SIDE, S_RX_PAUSE, S_SET_LOC, S_TRUSTED_NEEDS,
  // position from the phone (our Android app)
  S_FROM_PHONE_FMT, S_POS_PHONE,
  S_COUNT
};

// Copy rules: the UI uses the 2x font, so a row holds 10 characters (8 next to an icon). Menu
// items and questions are written to fit that; longer content (names, messages) scrolls when selected.
static const char* const STRINGS[S_COUNT][2] = {
  { "%luс", "%lus" },
  { "%luм", "%lum" },
  { "%luч", "%luh" },
  { "%luд", "%lud" },
  { "Празно", "Empty" },
  { "Да", "Yes" },
  { "Не", "No" },
  { "вкл", "on" },
  { "изкл", "off" },
  // messages
  { "Съобщения", "Messages" },
  { "%d нови", "%d new" },
  { "Няма съобщения", "No messages" },
  { "Аз", "Me" },
  { "Отговори", "Reply" },
  { "Повтори", "Resend" },
  { "Изтрий", "Delete" },
  { "Изтрий чат", "Clear chat" },
  { "Изчисти", "Clear all" },
  { "Всички прочетени", "Mark all read" },
  { "Изтрий това?", "Delete this?" },
  { "Изтрий чата с %s?", "Clear chat with %s?" },
  { "Изтрий всичко?", "Delete all?" },
  { "Изтрито", "Deleted" },
  { "Всичко изтрито", "All deleted" },
  { "Прочетени", "Marked read" },
  { "Ново: %s", "New: %s" },
  { "Не е доставено: %s", "Not delivered: %s" },
  // writing
  { "Напиши...", "Write..." },
  { "Изпрати", "Send" },
  { "Изчисти", "Clear" },
  { "Откажи", "Discard" },
  { "Отказ", "Cancel" },
  { "Отказано", "Cancelled" },
  { "Изпратено", "Sent" },
  { "Не е изпратено", "Send failed" },
  { "Няма такъв получател", "Unknown recipient" },
  { "Шаблони", "Templates" },
  { "Шаблон %d", "Quick %d" },
  { "(празно)", "(empty)" },
  { "Запази", "Save" },
  { "Запазено", "Saved" },
  { "Не е запазено", "Save failed" },
  { "Име", "Name" },
  // contacts / channels
  { "Контакти", "Contacts" },
  { "Канали", "Channels" },
  { "Няма контакти", "No contacts" },
  { "Няма канали", "No channels" },
  { "Инфо", "Details" },
  { "Нов път", "Reset path" },
  { "Пътят е нулиран", "Path reset" },
  { "чат", "chat" },
  { "репийтър", "repeater" },
  { "стая", "room" },
  { "сензор", "sensor" },
  { "%d хопа", "%d hops" },
  { "Директно", "Direct" },
  { "Flood", "Flood" },
  { "Чут %s", "Heard %s" },
  { "#%s", "#%s" },
  // menus
  { "Меню", "Menu" },
  { "Бързо меню", "Quick menu" },
  { "Адв. близо", "Adv. near" },   // 10 characters: fits the large font
  { "Адв. мрежа", "Adv. all" },
  { "Advert изпратен", "Advert sent" },
  { "Advert не е изпратен", "Advert failed" },
  { "Изключи", "Power off" },
  { "Изключи?", "Power off?" },
  // standby
  { "Телефон", "Phone" },
  { "%s %s", "%s %s" },
  { "Никой не е чут", "Nobody heard" },
  { "Шум %d", "Noise %d" },
  { "Няма GPS", "No GPS" },
  { "fix", "fix" },
  { "без fix", "no fix" },
  { "%d сат.", "%d sat" },
  { "%d м", "%d m" },
  { "Изключване", "Power off" },
  { "Батерията е изтощена", "Battery empty" },
  { "Батерия под 10%", "Battery below 10%" },
  { "Батерията може да се извади", "Battery can be removed" },
  { "Зареди батерията", "Charge the battery" },
  { "+ Back", "+ Back" },
  { "GPS: вкл", "GPS: on" },
  { "GPS: изкл", "GPS: off" },
#if defined(UI_INPUT_ENCODER) || UI_HAS_JOYSTICK   // joystick: hold Back unlocks too
  { "Заключено. Задръж Back", "Locked. Hold Back" },
#else
  { "Заключено. Задръж бутона", "Locked. Hold the button" },
#endif
  { "Отключено", "Unlocked" },
  { "Записано. BT име след рестарт", "Saved. BT name after restart" },
  { "Прати advert с новото име?", "Send an advert with the new name?" },
  // antenna / transmit
  { "Има ли антена?", "Antenna fitted?" },
  { "TX: %s", "TX: %s" },
  { "TX е изключен", "TX is off" },
  { "Без антена PA изгаря! Не питай?", "No antenna burns PA! Never ask?" },
  // settings
  { "Настройки", "Settings" },
  { "Екран", "Display" },
  { "Управление", "Controls" },   // the input settings (Petko 2026-12-19); the tests and readings are System > Hardware
  { "Съобщения", "Messages" },
  { "Радио", "Radio" },
  { "Време", "Time" },
  { "Система", "System" },
  { "Изгасване", "Screen off" },
  { "Яркост", "Brightness" },
  { "Точки", "Page dots" },
  { "Шрифт меню", "Menu font" },
  { "Шрифт текст", "Text font" },
  { "Вибрация", "Vibration" },
  { "Посока", "Direction" },
  { "Стъпки", "Steps" },
  { "Скок букви", "Auto jump" },
  { "Известия", "Alerts" },
  { "Потвърди", "Confirm" },
  { "Подредба", "Sort" },
  { "Събуждане", "Wake for" },
  { "Заключване", "Key lock" },
  { "Мощност", "TX power" },
  { "Антена", "Antenna" },
  { "Пресет", "Preset" },
  { "Батерия", "Battery" },
  { "Име", "Name" },
  { "Език", "Language" },
  { "Час. пояс", "Time zone" },
  { "Лятно", "Summer" },
  { "Инфо", "About" },
  { "CLI rescue", "CLI rescue" },
  { "Rescue? Без app до рестарт", "Rescue? No app until restart" },
  { "Ъпдейт USB", "Update USB" },
  { "Ъпдейт BLE", "Update BLE" },
  { "USB ъпдейт?", "USB update?" },
  { "BLE ъпдейт?", "BLE update?" },
  { "USB ъпдейт: копирай UF2 файла", "USB update: copy the UF2 file" },
  { "BLE ъпдейт: DFU от телефона", "BLE update: DFU from the phone" },
  { "Не се поддържа", "Not supported" },
  { "Свържи USB към компютър", "Connect USB to a computer" },
  { "Запази", "Save" },
  { "15 с", "15 s" },
  { "30 с", "30 s" },
  { "1 мин", "1 min" },
  { "5 мин", "5 min" },
  { "нощ %d", "night %d" },
  { "отдолу", "bottom" },
  { "вдясно", "right" },
  { "скрити", "hidden" },
  { "голям", "large" },
  { "среден", "medium" },
  { "малък", "small" },
  { "мини", "tiny" },
  { "нормална", "normal" },
  { "обърната", "reversed" },
  { "%d стъпки", "%d steps" },
  { "без телефон", "no phone" },
  { "винаги", "always" },
  { "никога", "never" },
  { "по име", "by name" },
  { "последни", "recent" },
  { "нова батерия", "new battery" },
  { "винаги", "always" },
  { "никога", "never" },
  { "лични", "direct" },
  { "всички", "all" },
  { "никога", "never" },
  { "ръчно", "by hand" },
  { "автоматично", "automatic" },
  { "свой", "custom" },
  { "ЕС", "EU" },
  { "%s", "%s" },
  { "%d.%02dV %d%%", "%d.%02dV %d%%" },
  { "%d контакта", "%d contacts" },
  { "Работи %s", "Up %s" },
  { "Час %02lu:%02lu%s", "Now %02lu:%02lu%s" },
  { "Няма час", "No clock" },
  { "Зареждач %s%s%s", "Bootloader %s%s%s" },
  { "наш", "ours" },
  { "друг", "other" },
  { "няма", "none" },
  { "CLI rescue", "CLI rescue" },
  { "USB порт", "USB port" },
  { "Рестарт", "Restart" },
  // tools
  { "Мрежа", "Network" },
  { "Наоколо", "Nearby" },
  { "Ефир", "Airtime" },
  { "Обхват", "Range test" },
  { "Проследи", "Trace" },
  { "Търся...", "Searching..." },
  { "Никой не отговори", "Nobody answered" },
  { "Няма отговор", "No answer" },
  { "Няма ретранслатор по пътя", "No repeater on the path" },
  { "Време %lu.%luс", "Time %lu.%lus" },
  { "Старт", "Start" },
  { "Стоп", "Stop" },
  { "През %d с", "Every %d s" },
  { "Успех %d/%d", "OK %d/%d" },
  { "Избери цел", "Pick target" },
  { "Няма цели. Виж Наоколо", "No targets. See Nearby" },
  { "1ч %d.%d/10%%", "1h %d.%d/10%%" },
  { "RX %lu", "RX %lu" },
  { "TX %lu", "TX %lu" },
  { "Грешки %lu", "Errors %lu" },
  { "RSSI %d", "RSSI %d" },
  { "SNR %.1f", "SNR %.1f" },
  { "TX общо %s", "TX total %s" },
  { "Опит %d", "Try %d" },
  { "Стигна", "Delivered" },
  { "Не стигна", "Failed" },
  { "Чака", "Waiting" },
  { "+ Добави", "+ Add" },
  { "#канал", "#channel" },
  { "Каналът е добавен", "Channel added" },
  { "Вече го има", "Already there" },
  { "Няма свободно място", "No free slot" },
  { "Само a-z 0-9 и -", "Only a-z 0-9 and -" },
  { "Заглуши", "Mute" },
  { "Звук", "Unmute" },
  { "Заглушен", "Muted" },
  { "Със звук", "Sound on" },
  { "Изтрий %s?", "Delete %s?" },
  { "Хардуер", "Hardware" },   // System > Hardware: diagnose, tests, readings
  { "Енкодер", "Encoder" },
  { "Стъпки %+d", "Steps %+d" },
  { "Натиск %d", "Presses %d" },
  { "Задърж. %d", "Holds %d" },
  { "Сурово %d.%02dV", "Raw %d.%02dV" },
  { "ADC x%.3f", "ADC x%.3f" },
  { "USB: %s", "USB: %s" },
  { "Рестарт: %s", "Reset: %s" },
  { "Думи", "Words" },
  { "Изтрий %d научени думи?", "Delete %d learned words?" },
  { "Няма научени думи", "No learned words" },
  { "Днес", "Today" },
  { "Завърти", "Turn" },
  { "Чакам %luс", "Waiting %lus" },
  { "Пусни за", "Let go to" },
  { "отказ", "cancel" },
  { "Бутони", "Buttons" },
  { "Натисни", "Press" },
  { "Избери", "Choose" },
  { "Репийтър", "Repeater" },
  { "Само при авария! Включи?", "Emergency only! Turn on?" },
  { "Не на тази честота", "Not on this frequency" },
  { "Тест вход", "Input test" },
  { "Тест вибро", "Vibe test" },
  { "Тест екран", "OLED test" },
  { "Тишина", "Quiet" },
  { "Поща: %d писма", "Mailbox: %d msgs" },
  { "~%dд%dч", "~%dd%dh" },
  { "~%dч", "~%dh" },
  { "24ч", "24h" },
  { "Няма данни", "No data yet" },
  // block list
  { "Блокирай", "Block" },
  { "Блокирай %s?", "Block %s?" },
  { "Блокирани", "Blocked" },
  { "Блокиран", "Blocked" },
  { "Заглуши подател", "Mute sender" },
  { "Заглуши %s?", "Mute %s?" },
  { "Заглуши канал", "Mute channel" },
  { "Заглуши канал %s?", "Mute chan. %s?" },
  { "Махни?", "Remove?" },
  { "Махнато", "Removed" },
  { "Списъкът е пълен", "List is full" },
  { "Тест режим: само брои", "Dry-run: only counts" },
  { "TX фикс %lu", "TX fix %lu" },
  { "Радио %03X", "Radio %03X" },
  { "Сигнал", "Signal" },
  { "%d мин", "%d min" },
  { "Икономия", "Economy" },
  { "Дълбок сън", "Deep sleep" },
  { "%d ч", "%d h" },
  // 5-way input: setting names are at most 10 characters
  { "5 посоки", "5-way" },
  { "Обърни ↕", "Flip ↕" },
  { "Обърни ↔", "Flip ↔" },
  { "Смени оси", "Swap axes" },
  { "Горе", "Up" },
  { "Долу", "Down" },
  { "Ляво", "Left" },
  { "Дясно", "Right" },
  { "Назад", "Back" },
  // standby cards text size
  { "Шрифт начален", "Home font" },
  // quick menu: the clock from the phone again
  { "Синхронизация", "Sync" },
  // Settings > Time
  { "Ръчно въвеждане", "Set by hand" },
  { "Часът е сменен", "Time set" },
  // favourite contact (Contact actions), range test: graph and buzz per answer
  { "Любим: да", "Fav: yes" },
  { "Любим: не", "Fav: no" },
  { "Графика", "Graph" },
  { "Вибро: да", "Buzz: yes" },
  { "Вибро: не", "Buzz: no" },
  // Quick menu: profiles ("SOS" fits the 8 characters next to the check mark)
  { "Профил", "Profile" },
  { "Нормален", "Normal" },
  { "Тих", "Quiet" },
  { "Невидим", "Stealth" },
  { "Авариен", "SOS" },
  // Settings > Hardware > Diagnose: the run, then one line per finding in plain words
  { "Диагностика", "Diagnose" },
  { "Бърза ~1 мин", "Quick ~1 min" },
  { "Пълна ~15 мин", "Full ~15 min" },
  { "Trace ~2 мин", "Trace ~2 min" },
  { "Стъпка %d/%d %s", "Step %d/%d %s" },
  { "%d%%, още %d с", "%d%%, %d s left" },
  { "Резултат: %d", "Result: %d" },
  { "Не сега", "Not now" },
  { "Пълна проверка? Приемът е лош ~6 мин", "Full run? Receive is poor ~6 min" },
  { "Всичко е наред", "All good" },
  { "Шум висок", "High noise" },
  { "Слаба батерия при TX", "Weak battery at TX" },
  { "Проблем при TX", "TX problem" },
  { "Слаб сигнал навън", "Weak signal out" },
  { "Провери антената", "Check antenna" },
  { "AGC помага: agc %d s", "AGC helps: agc %d s" },
  { "RX gain помага", "RX gain helps" },
  { "Часът не е сверен", "Clock not set" },
  { "Внимание: %s", "Warning: %s" },
  // Network > Spectrum (the top line is the 6x8 font: 21 characters, even with three 4-character values)
  { "Спектър", "Spectrum" },
  { "Ш%s СЕГ%s ПИК%s", "NF%s now%s PK%s" },
  { "Пестене на RX: само пакети", "RX power save: packets only" },
  { "Build %s", "Build %s" },
  // Band scan, Traffic log
  { "Скан лента", "Band scan" },
  { "Пестене на RX: няма скан", "RX power save: no scan" },
  { "Трафик", "Traffic" },
  { "Няма пакети", "No packets" },
  // Display flip, Path hash, Telemetry settings
  { "Обърни 180", "Flip 180" },   // no "°": the fonts have no such glyph (it drew a block)
  { "Хеш път", "Path hash" },
  { "Телеметрия", "Telemetry" },
  { "Изкл.", "Off" },
  { "Доверени", "Trusted" },
  { "Всеки", "Anyone" },
  // GPS extras
  { "Грид %s", "Grid %s" },
  { "Fix %s", "Fix %s" },
  { "(ЗАП)", "(SAVED)" },
  { "(ПОСЛ)", "(LAST)" },
  // Contact telemetry & trusted
  { "Телеметрия", "Telemetry" },
  { "Заявена", "Requested" },
  { "Доверен: да", "Trusted: yes" },
  { "Доверен: не", "Trusted: no" },
  { "Темп %sC", "Temp %sC" },
  { "Влага %u%%", "Hum %u%%" },
  // Repeater admin
  { "Админ", "Admin" },
  { "Вход", "Login" },
  { "Парола", "Password" },
  { "Влязъл", "Logged in" },
  { "Грешен вход", "Login failed" },
  { "Статус", "Status" },
  { "CLI команда", "CLI command" },
  { "Рестарт", "Reboot" },
  { "Рестарт на възела?", "Reboot node?" },
  { "Опашка %u", "Queue %u" },
  { "Отговор", "Reply" },
  // Storage full
  { "Не е записано: пълно", "Not saved: storage full" },
  // review of PR #116 (Petko 2026-12-19)
  { "Скан спрян (2 мин)", "Scan stopped (2 min)" },
  { "Страничен канал: няма скан", "Side channel: no scan" },
  { "RX пауза", "RX paused" },
  { "Локация", "Location" },
  { "иска Телеметрия: Доверени", "needs Telemetry: Trusted" },
  // position from the phone
  { "от тел. %s", "phone %s" },
  { "(ТЕЛ)", "(PHONE)" },
};

// built-in quick replies, used until the user edits one in Settings
static const char* const QUICK_DEFAULTS[UI_QUICK_COUNT][2] = {
  { "Добре", "OK" },
  { "Идвам", "On my way" },
  { "Къде си?", "Where are you?" },
  { "Обади се", "Call me" },
  { "Всичко е наред", "All good" },
  { "Чакам те", "Waiting for you" },
  { "Да", "Yes" },
  { "Не", "No" },
  { "Благодаря", "Thanks" },
  { "Ще закъснея", "Running late" },
};

static const char* T(StrId id) {
  uint8_t lang = lang_prefs ? lang_prefs->ui_lang % LANG_COUNT : 0;
  return STRINGS[id][lang];
}

// failure alert, or why nothing could be sent
static const char* failText(StrId id) { return the_mesh.isTxAllowed() ? T(id) : T(S_TX_IS_OFF); }

// ---------------------------------------------------------------- text helpers

static void formatAge(char* buf, size_t n, uint32_t secs) {
  if (secs < 60) snprintf(buf, n, T(S_AGE_S), (unsigned long)secs);
  else if (secs < 3600) snprintf(buf, n, T(S_AGE_M), (unsigned long)(secs / 60));
  else if (secs < 86400) snprintf(buf, n, T(S_AGE_H), (unsigned long)(secs / 3600));
  else snprintf(buf, n, T(S_AGE_D), (unsigned long)(secs / 86400));
}

// age of a timestamp taken by our own clock; "" while the clock is not set or it is in the future
static void ageOf(char* buf, size_t n, uint32_t ts) {
  uint32_t now = rtc_clock.getCurrentTime();
  if (ts < VALID_EPOCH || now < ts) { buf[0] = 0; return; }
  formatAge(buf, n, now - ts);
}

// Draws text clipped to max_chars; if it is longer and 'scroll' is set, it scrolls (marquee)
// instead of being cut. Returns true while scrolling, so the caller re-renders soon.
static bool drawMarquee(DisplayDriver& d, int x, int y, const char* text, int max_chars, unsigned long since, bool scroll) {
  char filtered[200];
  d.translateUTF8ToBlocks(filtered, text, sizeof(filtered));
  int len = utf8Len(filtered);
  int offset = 0;
  bool active = false;
  if (max_chars < 1) return false;
  if (len > max_chars && scroll) {
    int extra = len - max_chars;
    unsigned long cycle = 2 * MARQUEE_PAUSE_MILLIS + (unsigned long)extra * MARQUEE_STEP_MILLIS;
    unsigned long t = (millis() - since) % cycle;
    if (t >= MARQUEE_PAUSE_MILLIS) {
      offset = (t - MARQUEE_PAUSE_MILLIS) / MARQUEE_STEP_MILLIS;
      if (offset > extra) offset = extra;
    }
    active = true;
  }
  char part[200];
  utf8Slice(part, sizeof(part), filtered, offset, max_chars);
  d.setCursor(x, y);
  d.print(part);
  return active;
}

// Layout: four text sizes, each a grid of fixed character cells on the 128x64 screen. Icons are
// the 8x8 bitmaps, drawn at 2x next to the larger fonts. Dialogs, standby and the keyboard always
// use the large size; menus and content (lists of names or text, messages) follow Settings.
struct UISize {
  uint8_t cw, lh;           // character cell width, row height
  uint8_t dy;               // glyph offset from the top of its row
  uint8_t top;              // y of the first row below the title
  int8_t rule;              // y of the dotted rule under the title (clear of its descenders)
  uint8_t icon_scale;
  uint8_t gfx_size;         // built-in 5x8 font at this scale, when font is NULL
  const TextFont* font;
  int8_t sep;               // pixel row of the dotted line between two chat messages, from the top of the next one
};
enum { SIZE_TINY, SIZE_SMALL, SIZE_MEDIUM, SIZE_LARGE };
static const UISize UI_SIZES[4] = {
  {  6,  8, 0,  9,  8, 1, 1, NULL,      ui::sepRow(0, 0) },   // 21 chars, title + 6 rows, built-in font
  {  6, 12, 0, 13, 12, 1, 0, &font_6x12, ui::sepRow(0, 1) },  // 21 chars, title + 4 rows
  {  8, 16, 1, 16, 15, 2, 0, &font_8x14, ui::sepRow(1, 1) },  // 16 chars, title + 3 rows
  { 12, 16, 1, 16, 15, 2, 2, NULL,      ui::sepRow(1, 0) },   // 10 chars, title + 3 rows, built-in font at 2x
};
static const UISize* ui_sz = &UI_SIZES[SIZE_LARGE];   // size of the screen being drawn
static int ui_width = 128, ui_height = 64;
#define CW      (ui_sz->cw)
#define LH      (ui_sz->lh)
#define TEXT_DY (ui_sz->dy)
#define ICON_W  (8 * ui_sz->icon_scale)
#define ROW_TOP (ui_sz->top)

static int rowsFor(int level) { return (ui_height - UI_SIZES[level].top) / UI_SIZES[level].lh; }   // below the title
static int colsFor(int level) { return ui_width / UI_SIZES[level].cw; }

static void drawTitleRule(DisplayDriver& d) {
  for (int x = 0; x < d.width(); x += 2) d.fillRect(x, ui_sz->rule, 1, 1);
}

// filled rectangle with 1 px chamfered corners (cleaner selection bar & icon box on 128x64 OLED)
static void fillPill(DisplayDriver& d, int x, int y, int w, int h) {
  if (w < 3 || h < 3) { d.fillRect(x, y, w, h); return; }
  d.fillRect(x + 1, y, w - 2, 1);
  d.fillRect(x, y + 1, w, h - 2);
  d.fillRect(x + 1, y + h - 1, w - 2, 1);
}

static void useSize(DisplayDriver& d, int level) {
  ui_sz = &UI_SIZES[level];
  if (ui_sz->font) d.setTextFont(ui_sz->font);
  else d.setTextSize(ui_sz->gfx_size);
}
static void big(DisplayDriver& d) { useSize(d, SIZE_LARGE); }

// size of a list or of the message view. The prefs store 0 = large, so zeroed prefs keep today's look.
static int sizeLevel(bool content) {
  uint8_t v = lang_prefs ? (content ? lang_prefs->ui_text_sz : lang_prefs->ui_menu_sz) % 4 : 0;
  return SIZE_LARGE - v;
}

static void drawIcon2(DisplayDriver& d, int x, int y, const uint8_t* bits) {
  int s = ui_sz->icon_scale;
  y += (LH - 8 * s) / 2;   // centered in its row
  if (s == 2) {   // the hand-drawn 16x16 twin
    static const IconTwin TWINS[] = { ICON_TWINS };
    for (const IconTwin& t : TWINS) if (t.i8 == bits) { d.drawXbm(x, y, t.i16, 16, 16); return; }
  }
  for (int r = 0; r < 8; r++) {
    for (int c = 0; c < 8; c++) if (bits[r] & (0x80 >> c)) d.fillRect(x + c * s, y + r * s, s, s);
  }
}

#include "ui_bigdigits.h"

enum { BIG_LEFT, BIG_CENTER, BIG_RIGHT };

// The big digit font (14x26) for "0123456789:%-+. "; other characters are skipped. x is the left edge, the
// middle or the right edge of the text, by 'align'; y is the top of the digits.
static void drawBigNumber(DisplayDriver& d, int x, int y, const char* text, int align) {
  int w = -BIGDIG_GAP;
  for (const char* p = text; *p; p++) if (strchr(BIGDIG_CHARS, *p)) w += BIGDIG_W[strchr(BIGDIG_CHARS, *p) - BIGDIG_CHARS] + BIGDIG_GAP;
  if (align == BIG_CENTER) x -= w / 2;
  else if (align == BIG_RIGHT) x -= w;
  for (const char* p = text; *p; p++) {
    const char* c = strchr(BIGDIG_CHARS, *p);
    if (!c || !*p) continue;
    int i = c - BIGDIG_CHARS;
    if (BIGDIG_NR[i]) d.drawXbm(x, y + BIGDIG_Y0[i], BIGDIG_BITS + BIGDIG_OFF[i], BIGDIG_W[i], BIGDIG_NR[i]);
    x += BIGDIG_W[i] + BIGDIG_GAP;
  }
}

// the home clock and battery percent: the digits centered between the status row and the bottom text row
static void drawHomeBig(DisplayDriver& d, int cx, int top, int bottom, const char* text) {
  drawBigNumber(d, cx, top + (bottom - top - BIGDIG_H) / 2, text, BIG_CENTER);
}

// up to max_lines centered lines broken at spaces, vertically centered in rows [y, y + rows * LH)
static void drawLines(DisplayDriver& d, int y, int rows, const char* text, int max_lines) {
  uint8_t starts[4], lens[4];
  if (max_lines > 4) max_lines = 4;
  int n = ui::wrapLines(text, d.width() / CW, starts, lens, max_lines);
  char line[100], filtered[100];
  int top = y + (rows - n) * LH / 2;
  for (int i = 0; i < n; i++) {
    utf8Slice(line, sizeof(line), text + starts[i], 0, lens[i]);
    d.translateUTF8ToBlocks(filtered, line, sizeof(filtered));
    d.drawTextCentered(d.width() / 2, top + i * LH + TEXT_DY, filtered);
  }
}

// bottom row of a dialog: [knob] yes  [back] no   (no == NULL: only the first)
static void drawHint(DisplayDriver& d, int y, const char* yes, const char* no) {
  int wy = 18 + d.getTextWidth(yes);
  int wn = no ? 12 + 18 + d.getTextWidth(no) : 0;
  int x = (d.width() - wy - wn) / 2;
  drawIcon2(d, x, y, icon_knob);
  d.setCursor(x + 18, y + TEXT_DY);
  d.print(yes);
  if (no) {
    x += wy + 12;
    drawIcon2(d, x, y, icon_back);
    d.setCursor(x + 18, y + TEXT_DY);
    d.print(no);
  }
}

static void drawBattery(DisplayDriver& d, int x, int y, int pct) {   // 24x12
  d.drawRect(x, y, 21, 12);
  d.drawRect(x + 1, y + 1, 19, 10);
  d.fillRect(x + 21, y + 3, 3, 6);
  d.fillRect(x + 3, y + 3, (pct * 15) / 100, 6);
}

// a 3 px wide arrow from y + 2 to y + 14: up = how a repeater hears us, down = how we hear it
static void drawArrow(DisplayDriver& d, int x, int y, bool up) {
  d.fillRect(x + 1, up ? y + 2 : y + 14, 1, 1);
  d.fillRect(x, up ? y + 3 : y + 13, 3, 1);
  d.fillRect(x + 1, up ? y + 4 : y + 2, 1, 11);
}

// the arrow and 5 bars, 18 px wide; not known (or too old): the arrow with the bars' empty bases
#define LINK_W 18
static void drawLink(DisplayDriver& d, int x, int y, bool up, bool known, int8_t snr4) {
  drawArrow(d, x, y, up);
  int bars = known ? ui::linkBars(snr4) : 0;
  for (int i = 0; i < 5; i++) {
    int h = 4 + i * 2, bx = x + 4 + i * 3;
    if (i < bars) d.fillRect(bx, y + 15 - h, 2, h);
    else d.fillRect(bx, y + 13, 2, 2);
  }
}

// "+6.5", or "-13" from 10 dB on: 4 characters at most, so both directions fit one row
static void fmtSnr(char* buf, size_t n, int8_t snr4) {
  float v = snr4 / 4.0f;
  snprintf(buf, n, (v >= 10 || v <= -10) ? "%+.0f" : "%+.1f", v);
}

static int battPercent(uint16_t mv) { return ui::lipoPercent(mv); }

static const uint8_t* stateIcon(const UIMsgEntry* m) {
  switch (m->state) {
    case MSG_OUT_SENT: return icon_sent;
    case MSG_OUT_PENDING: return icon_pending;
    case MSG_OUT_ACKED: return icon_acked;
    case MSG_OUT_FAILED: return icon_failed;
    default: return m->unread ? icon_unread : NULL;
  }
}

// same conversation: the same channel, the same contact, or (unknown source) the same name
static bool sameConversation(const UIMsgEntry* a, const UIMsgEntry* b) {
  if (a->src != b->src) return false;
  if (a->src == MSG_SRC_CHANNEL) return a->channel_idx == b->channel_idx && strcmp(a->from, b->from) == 0;
  if (a->src == MSG_SRC_CONTACT) return memcmp(a->pub_prefix, b->pub_prefix, sizeof(a->pub_prefix)) == 0;
  return strcmp(a->from, b->from) == 0;
}

