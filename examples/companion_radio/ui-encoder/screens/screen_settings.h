// Part of UITask.cpp, included there in one translation unit: settings and value editors.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- settings

class QuickEditScreen : public ListScreen {
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_QUICK_MSGS)); }
  int count() override { return UI_QUICK_COUNT; }
  void label(int i, char* buf, size_t n) override {
    const char* q = _task->quickReply(i);
    snprintf(buf, n, "%d. %s", i + 1, q[0] ? q : T(S_EMPTY_SLOT));
  }
  bool onEnter(int i) override {
    compose_screen->openEdit(i);
    _task->push(compose_screen);
    return true;
  }
public:
  QuickEditScreen(UITask* task) : ListScreen(task) { }
};

static QuickEditScreen* quick_edit;

static uint8_t encoderSteps(const NodePrefs* p) {
  // only 2 or 4 are valid; anything else (0, corrupt prefs) falls back to the build default
  return (p->ui_enc_steps == 2 || p->ui_enc_steps == 4) ? p->ui_enc_steps : ENCODER_STEPS_PER_DETENT;
}

static bool buttonsFitted() { return rotary_input.mode() == RotaryInputMode::Buttons; }
static bool fiveWay() { return rotary_input.mode() == RotaryInputMode::FiveWay; }

// encoder, two buttons (to GND), or 5-way joystick on the encoder pins: found out on the first
// turn or press after a battery was put in (remembered in ui_input: 1=encoder, 2=buttons, 3=5-way)
static void applyInputMode(const NodePrefs* p) {
  if (coldBoot() || p->ui_input < 1 || p->ui_input > 3) {
    rotary_input.setMode(RotaryInputMode::Detect);
  } else {
    rotary_input.setMode(p->ui_input == 3 ? RotaryInputMode::FiveWay
                       : p->ui_input == 2 ? RotaryInputMode::Buttons
                       : RotaryInputMode::Encoder);
  }
}

// brightness 1..BRIGHT_LEVELS; anything else (unset, corrupt prefs) is full brightness
static int brightLevel(const NodePrefs* p) {
  int l = p->ui_bright_lvl;
  return (l >= 1 && l <= BRIGHT_LEVELS) ? l : BRIGHT_LEVELS;
}

enum SettingId : uint8_t {
  ST_OFF, ST_BRIGHT, ST_DOTS, ST_MENU_SZ, ST_TEXT_SZ,
  ST_VIBE, ST_ENC, ST_STEPS, ST_SKIP, ST_LOCK,
  ST_NOTIFY, ST_WAKE, ST_DELCONF, ST_CSORT, ST_QUICK,
  ST_TX, ST_TXPOW, ST_ANT, ST_PRESET,
  ST_NAME, ST_LANG, ST_TZ, ST_DST, ST_BATT, ST_ABOUT, ST_RESCUE, ST_DFU_USB, ST_DFU_BLE,
  ST_WORDS, ST_HW, ST_REPEAT, ST_TEST_INPUT, ST_TEST_VIBE, ST_TEST_SCREEN,
  ST_QUIET, ST_BLOCKED, ST_SIG, ST_PS1, ST_PS2,
  ST_UD, ST_LR, ST_SWAP,   // 5-way: flip up/down, flip left/right, swap the axes
  ST_HOME_SZ,              // text size of the standby cards
  ST_NOW, ST_CLOCK, ST_SYNC,   // Time: the time and date (live), set by hand, from the phone again
  ST_FLIP_SCR, ST_PATH_HASH, ST_TELEM,
  ST_LOC,                  // location in telemetry, apart from the rest (Petko 2026-12-19)
};

// the EU/UK radio presets of the MeshCore app (api.meshcore.nz/api/v1/config, 2026-10-12):
// "EU/UK (Narrow)" and "EU/UK (Deprecated)"; anything else shows as "custom" and stays
struct RadioPreset { const char* name; float freq, bw; uint8_t sf, cr; };
static const RadioPreset PRESETS[] = {
  { "EU/UK Narrow",     869.618f,  62.5f,  8, 8 },
  { "EU/UK Deprecated", 869.525f, 250.0f, 11, 5 },
};
#define NUM_PRESETS ((int)(sizeof(PRESETS) / sizeof(PRESETS[0])))

static int currentPreset(const NodePrefs* p) {
  for (int i = 0; i < NUM_PRESETS; i++) {
    const RadioPreset& r = PRESETS[i];
    if (fabsf(p->freq - r.freq) < 0.0005f && fabsf(p->bw - r.bw) < 0.05f && p->sf == r.sf && p->cr == r.cr) return i;
  }
  return NUM_PRESETS;   // custom
}

// battery calibration: the editor starts at the voltage measured when it opened, the user turns it
// to what a multimeter shows, and the ADC multiplier is scaled by the ratio
#define BATT_CAL_MIN_MV 3000
#define BATT_CAL_STEPS  151        // 3.00 .. 4.50 V in 10 mV steps
static uint16_t batt_cal_mv = 0;   // measured when the editor opened

#define TZ_MIN  -12
#define TZ_MAX   14
#define TXPOW_MIN -9

static StrId settingName(uint8_t id) {
  static const StrId N[] = {
    S_SET_OFF, S_SET_BRIGHT, S_SET_DOTS, S_SET_MENU_SZ, S_SET_TEXT_SZ,
    S_SET_VIBE, S_SET_ENC, S_SET_STEPS, S_SET_SKIP, S_SET_LOCK,
    S_SET_NOTIFY, S_SET_WAKE, S_SET_DELCONF, S_SET_CSORT, S_QUICK_MSGS,
    S_TX_FMT, S_SET_TXPOW, S_SET_ANT, S_SET_PRESET,
    S_SET_NAME, S_SET_LANG, S_SET_TZ, S_SET_DST, S_SET_BATT, S_ABOUT, S_RESCUE, S_SET_DFU_USB, S_SET_DFU_BLE,
    S_WORDS, S_HARDWARE, S_SET_REPEAT, S_TEST_INPUT, S_TEST_VIBE, S_TEST_SCREEN,
    S_SET_QUIET, S_BLOCKED, S_SET_SIG, S_SET_PS1, S_SET_PS2,
    S_SET_FLIP_UD, S_SET_FLIP_LR, S_SET_SWAP, S_SET_HOME_SZ,
    S_EMPTY, S_SET_CLOCK, S_SYNC,   // ST_NOW shows the time itself (SettingsGroupScreen::label)
    S_SET_FLIP_SCR, S_SET_PATH_HASH, S_SET_TELEM,
    S_SET_LOC,
  };
  return N[id];
}

// number of values; 0 = opens a screen or runs an action
static int optCount(uint8_t id) {
  switch (id) {
    case ST_OFF: return 4;
    case ST_BRIGHT: return BRIGHT_LEVELS;
    case ST_DOTS: case ST_NOTIFY: case ST_ANT: case ST_WAKE: case ST_PATH_HASH: case ST_TELEM: case ST_LOC: return 3;
    case ST_PRESET: return NUM_PRESETS + 1;
    case ST_BATT: return BATT_CAL_STEPS;
    case ST_MENU_SZ: case ST_TEXT_SZ: case ST_HOME_SZ: case ST_SIG: case ST_PS1: case ST_PS2: return 4;
    case ST_VIBE: case ST_ENC: case ST_STEPS: case ST_SKIP: case ST_DELCONF: case ST_CSORT: case ST_LOCK:
    case ST_TX: case ST_LANG: case ST_DST: case ST_REPEAT: case ST_UD: case ST_LR: case ST_SWAP: case ST_FLIP_SCR: return 2;
    case ST_TXPOW: return MAX_LORA_TX_POWER - TXPOW_MIN + 1;
    case ST_TZ: return TZ_MAX - TZ_MIN + 1;
    case ST_QUIET: return QUIET_PRESETS;
    default: return 0;
  }
}

static int getOpt(UITask* task, uint8_t id) {
  NodePrefs* p = task->prefs();
  switch (id) {
    case ST_OFF: return p->ui_off % 4;
    case ST_BRIGHT: return brightLevel(p) - 1;
    case ST_DOTS: return p->ui_dots % 3;
    case ST_MENU_SZ: return p->ui_menu_sz % 4;
    case ST_TEXT_SZ: return p->ui_text_sz % 4;
    case ST_HOME_SZ: return p->ui_home_sz % 4;
    case ST_VIBE: return p->vibe_quiet ? 0 : 1;
    case ST_ENC: return p->ui_enc_rev ? 1 : 0;
    case ST_STEPS: return encoderSteps(p) == 2 ? 0 : 1;
    case ST_UD: case ST_LR: case ST_SWAP: return (p->ui_axes >> (id - ST_UD)) & 1;
    case ST_SKIP: return p->ui_skip ? 0 : 1;
    case ST_NOTIFY: return p->ui_notify % 3;
    case ST_WAKE: return p->ui_wake % 3;
    case ST_LOCK: return p->ui_lock ? 1 : 0;
    case ST_PRESET: return currentPreset(p);
    case ST_BATT: {
      batt_cal_mv = task->getBattMilliVolts();
      int v = ((int)batt_cal_mv - BATT_CAL_MIN_MV + 5) / 10;
      return v < 0 ? 0 : v >= BATT_CAL_STEPS ? BATT_CAL_STEPS - 1 : v;
    }
    case ST_DELCONF: return p->ui_delconf ? 0 : 1;
    case ST_CSORT: return p->ui_csort ? 1 : 0;
    case ST_TX: return the_mesh.isTxAllowed() ? 1 : 0;
    case ST_TXPOW: {
      int n = optCount(id);
      int v = p->tx_power_dbm - TXPOW_MIN;
      return v < 0 ? 0 : v >= n ? n - 1 : v;
    }
    case ST_ANT: return p->ui_ant % 3;
    case ST_LANG: return p->ui_lang % LANG_COUNT;
    case ST_TZ: {
      int n = optCount(id);
      int v = (int)lroundf(p->tz_offset) - TZ_MIN;
      return v < 0 ? 0 : v >= n ? n - 1 : v;
    }
    case ST_DST: return p->ui_dst ? 1 : 0;
    case ST_REPEAT: return p->isRepeatEn() ? 1 : 0;
    case ST_QUIET: return p->ui_quiet < QUIET_PRESETS ? p->ui_quiet : 0;
    case ST_SIG: { static const uint8_t V[] = { 1, 0, 2, 3 }; return V[p->ui_sig % 4]; }
    case ST_PS1: return p->ui_ps1 % 4;   // 1 / 2 / 4 h / off
    case ST_PS2: return p->ui_ps2 % 4;   // 6 / 12 / 24 h / off
    case ST_FLIP_SCR: return p->ui_flip ? 1 : 0;
    case ST_PATH_HASH: return p->path_hash_mode % 3;
    case ST_TELEM: return p->telemetry_mode_base % 3;
    case ST_LOC: return p->telemetry_mode_loc % 3;
    default: return 0;
  }
}

static void optText(uint8_t id, int v, char* buf, size_t n) {
  switch (id) {
    case ST_OFF: snprintf(buf, n, "%s", T((StrId)(S_OFF_15S + v))); break;
    case ST_BRIGHT:
      if (v < NIGHT_LEVELS) snprintf(buf, n, T(S_NIGHT_FMT), v + 1);
      else snprintf(buf, n, "%d/%d", v + 1 - NIGHT_LEVELS, BRIGHT_LEVELS - NIGHT_LEVELS);
      break;
    case ST_DOTS: snprintf(buf, n, "%s", T((StrId)(S_DOTS_BOTTOM + v))); break;
    case ST_MENU_SZ: case ST_TEXT_SZ: case ST_HOME_SZ: snprintf(buf, n, "%s", T((StrId)(S_SIZE_LARGE + v))); break;
    case ST_ENC: snprintf(buf, n, "%s", T(v ? S_ENC_REVERSED : S_ENC_NORMAL)); break;
    case ST_STEPS: snprintf(buf, n, T(S_STEPS_FMT), v ? 4 : 2); break;
    case ST_NOTIFY: snprintf(buf, n, "%s", T((StrId)(S_NOTIFY_NO_PHONE + v))); break;
    case ST_WAKE: snprintf(buf, n, "%s", T((StrId)(S_WAKE_DIRECT + v))); break;
    case ST_LOCK: snprintf(buf, n, "%s", T(v ? S_LOCK_AUTO : S_LOCK_HAND)); break;
    case ST_PRESET: snprintf(buf, n, "%s", v < NUM_PRESETS ? PRESETS[v].name : T(S_PRESET_CUSTOM)); break;
    case ST_BATT: { int mv = BATT_CAL_MIN_MV + v * 10; snprintf(buf, n, "%d.%02d V", mv / 1000, (mv % 1000) / 10); break; }
    case ST_CSORT: snprintf(buf, n, "%s", T(v ? S_CSORT_RECENT : S_CSORT_NAME)); break;
    case ST_TXPOW: snprintf(buf, n, "%d dBm", v + TXPOW_MIN); break;
    case ST_ANT: snprintf(buf, n, "%s", T((StrId)(S_ANT_POWER_LOSS + v))); break;
    case ST_LANG: snprintf(buf, n, "%s", LANG_NAMES[v % LANG_COUNT]); break;
    case ST_TZ: snprintf(buf, n, "UTC%+d", v + TZ_MIN); break;
    case ST_DST: snprintf(buf, n, "%s", T(v ? S_DST_EU : S_OFF)); break;
    case ST_QUIET:
      if (v == 0) snprintf(buf, n, "%s", T(S_OFF));
      else snprintf(buf, n, "%02d-%02d", ui::QUIET_FROM[v], ui::QUIET_TO[v]);
      break;
    case ST_SIG: {   // 5 / 15 / 30 min / off
      static const uint8_t M[] = { 5, 15, 30 };
      if (v < 3) snprintf(buf, n, T(S_MIN_FMT), M[v]); else snprintf(buf, n, "%s", T(S_OFF));
      break;
    }
    case ST_PS1: case ST_PS2: {   // hours unused
      static const uint8_t H1[] = { 1, 2, 4 }, H2[] = { 6, 12, 24 };
      if (v < 3) snprintf(buf, n, T(S_HOURS_FMT), id == ST_PS1 ? H1[v] : H2[v]); else snprintf(buf, n, "%s", T(S_OFF));
      break;
    }
    case ST_PATH_HASH: snprintf(buf, n, "%dB", v + 1); break;
    case ST_TELEM: case ST_LOC: snprintf(buf, n, "%s", T((StrId)(S_TELEM_OFF + v))); break;
    default: snprintf(buf, n, "%s", T(v ? S_ON : S_OFF)); break;
  }
}

// applies a value; the caller saves the prefs
static void setOpt(UITask* task, uint8_t id, int v) {
  NodePrefs* p = task->prefs();
  switch (id) {
    case ST_OFF: p->ui_off = v; break;
    case ST_BRIGHT: p->ui_bright_lvl = v + 1; task->applyContrast(); break;
    case ST_DOTS: p->ui_dots = v; break;
    case ST_MENU_SZ: p->ui_menu_sz = v; break;
    case ST_TEXT_SZ: p->ui_text_sz = v; break;
    case ST_HOME_SZ: p->ui_home_sz = v; break;
    case ST_VIBE: p->vibe_quiet = v ? 0 : 1;
#ifdef PIN_BUZZER
      p->buzzer_quiet = p->vibe_quiet;
      task->applyBuzzerQuiet();
#endif
      break;
    case ST_ENC: p->ui_enc_rev = v; task->applyEncoderPrefs(); break;
    case ST_STEPS: p->ui_enc_steps = v ? 4 : 2; task->applyEncoderPrefs(); break;
    case ST_UD: case ST_LR: case ST_SWAP:
      p->ui_axes = (p->ui_axes & ~(1 << (id - ST_UD))) | ((v ? 1 : 0) << (id - ST_UD));
      task->applyEncoderPrefs();
      break;
    case ST_SKIP: p->ui_skip = v ? 0 : 1; break;
    case ST_NOTIFY: p->ui_notify = v; break;
    case ST_WAKE: p->ui_wake = v; break;
    case ST_LOCK: p->ui_lock = v; break;
    case ST_BATT: {
      // scale the multiplier by multimeter / shown; the build default when the board has none yet
      float mult = board.getAdcMultiplier();
      int target = BATT_CAL_MIN_MV + v * 10;
      if (mult > 0 && batt_cal_mv > 0 && target != (int)batt_cal_mv) {
        mult = mult * target / batt_cal_mv;
        if (board.setAdcMultiplier(mult)) p->adc_multiplier = mult;
        task->resetBattery();
      }
      break;
    }
    case ST_DELCONF: p->ui_delconf = v ? 0 : 1; break;
    case ST_CSORT: p->ui_csort = v; break;
    case ST_ANT: p->ui_ant = v; break;
    case ST_LANG: p->ui_lang = v; break;
    case ST_TZ: p->tz_offset = v + TZ_MIN; break;
    case ST_DST: p->ui_dst = v; break;
    case ST_QUIET: p->ui_quiet = v; break;
    case ST_SIG: { static const uint8_t V[] = { 1, 0, 2, 3 }; p->ui_sig = V[v % 4]; break; }
    case ST_PS1: p->ui_ps1 = v; break;
    case ST_PS2: p->ui_ps2 = v; break;
    case ST_FLIP_SCR: p->ui_flip = v ? 1 : 0; task->applyFlip(); break;
    case ST_PATH_HASH: p->path_hash_mode = v; break;
    case ST_TELEM: p->telemetry_mode_base = p->telemetry_mode_env = v; break;   // battery and sensors
    case ST_LOC: p->telemetry_mode_loc = v; break;   // apart: "Anyone" here gives the position to anyone
  }
}

static void saveOpt(UITask* task, uint8_t id, int v) {
  if (id == ST_REPEAT) {
    if (!the_mesh.setRepeat(v != 0)) { task->showAlert(T(S_REPEAT_FREQ), 1500); return; }
  } else if (id == ST_TXPOW) {
    the_mesh.setTxPower(v + TXPOW_MIN);   // applied and saved
  } else if (id == ST_PRESET) {
    if (v < NUM_PRESETS) {
      const RadioPreset& r = PRESETS[v];
      if (!the_mesh.setRadioParams(r.freq, r.bw, r.sf, r.cr)) {   // repeat on: only its frequencies
        task->showAlert(T(task->prefs()->isRepeatEn() ? S_REPEAT_FREQ : S_SAVE_FAIL), 1500);
        return;
      }
    }
  } else {
    setOpt(task, id, v);
    the_mesh.savePrefs();
  }
  task->haptic(UI_HAPTIC_ACK_MS);
}

// repeat (client repeat): forwards other nodes' packets. Only on the frequencies the build allows,
// and turning it on asks first: it adds traffic to the mesh, meant for emergencies.
static void doRepeatOn(UITask* task) {
  if (the_mesh.setRepeat(true)) task->haptic(UI_HAPTIC_ACK_MS);
  else task->showAlert(T(S_REPEAT_FREQ), 1500);
  task->pop();   // the value editor
}

static void doNeverAskAntenna(UITask* task) {
  saveOpt(task, ST_ANT, ANT_NEVER);
  task->pop();   // the value editor
}

// one value: turn to change, press = save, Back = cancel. Brightness shows while turning.
class ValueEditScreen : public UIScreen {
  UITask* _task;
  uint8_t _id = 0;
  int _val = 0, _orig = 0;
  bool _preview_active = false;
public:
  ValueEditScreen(UITask* task) : _task(task) { }
  bool wantsAccel() override { return optCount(_id) > 10; }
  void cancelPreview() {
    if (!_preview_active) return;
    _preview_active = false;
    if (_id == ST_BRIGHT) {
      _task->prefs()->ui_bright_lvl = _orig + 1;
      _task->applyContrast();
    }
  }
  void open(uint8_t id) {
    cancelPreview();
    _id = id; _val = _orig = getOpt(_task, id);
  }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::title_txt);
    char buf[40];
    snprintf(buf, sizeof(buf), "%s", T(settingName(_id)));
    if (_id == ST_TX) snprintf(buf, sizeof(buf), "TX");
    drawMarquee(d, 0, TEXT_DY, buf, d.width() / CW, 0, false);
    for (int x = 0; x < d.width(); x += 2) d.fillRect(x, LH - 1, 1, 1);
    d.setColor(UIColor::primary_txt);
    char val[24];
    optText(_id, _val, val, sizeof(val));
    if (_id == ST_MENU_SZ || _id == ST_TEXT_SZ || _id == ST_HOME_SZ) {   // the value in its own size
      d.setCursor(0, LH + 8 + TEXT_DY); d.print("<");
      d.drawTextRightAlign(d.width(), LH + 8 + TEXT_DY, ">");
      useSize(d, SIZE_LARGE - _val);
      d.drawTextCentered(d.width() / 2, 32 - LH / 2 + TEXT_DY, val);
      big(d);
    } else if (utf8Len(val) <= 8) {   // one row between arrows
      d.drawTextCentered(d.width() / 2, LH + 8 + TEXT_DY, val);
      d.setCursor(0, LH + 8 + TEXT_DY); d.print("<");
      d.drawTextRightAlign(d.width(), LH + 8 + TEXT_DY, ">");
      if (_id == ST_BRIGHT) {   // level bar: filled up to the level (night ones hollow), a dash for the rest
        const int sw = 7, gap = 2, y = 2 * LH + 10;
        int x = (d.width() - (BRIGHT_LEVELS * (sw + gap) - gap)) / 2;
        for (int i = 0; i < BRIGHT_LEVELS; i++, x += sw + gap) {
          if (i > _val) d.fillRect(x, y + 3, sw, 1);
          else if (i < NIGHT_LEVELS) d.drawRect(x, y, sw, 4);
          else d.fillRect(x, y, sw, 4);
        }
      }
    } else {
      drawLines(d, LH, 2, val, 2);
    }
    drawHint(d, 3 * LH, T(S_EDIT_HINT), NULL);
    return 1000;
  }
  bool handleInput(char c) override {
    int n = optCount(_id);
    // a value runs across: joystick left / right change it, up / down save it like Enter
    if (c == KEY_LEFT) c = KEY_PREV;
    else if (c == KEY_RIGHT) c = KEY_NEXT;
    else if (c == KEY_UP || c == KEY_DOWN) c = KEY_ENTER;
    if ((c == KEY_NEXT || c == KEY_PREV) && n > 0) {
      int v = _val + (c == KEY_NEXT ? 1 : -1);
      if (n <= 4) v = (v + n) % n;            // short lists wrap around
      else if (v < 0 || v >= n) return true;  // ranges stop at the ends
      _val = v;
      if (_id == ST_BRIGHT) { _preview_active = true; _task->prefs()->ui_bright_lvl = _val + 1; _task->applyContrast(); }   // preview
      return true;
    }
    if (c == KEY_ENTER && _id == ST_TX) {
      _task->pop();
      if (_val == 0 && the_mesh.isTxAllowed()) { _task->setTransmit(false); _task->haptic(UI_HAPTIC_ACK_MS); }
      else if (_val == 1 && !the_mesh.isTxAllowed()) turnTransmitOn(_task);
      return true;
    }
    if (c == KEY_ENTER) {
      if (_id == ST_ANT && _val == ANT_NEVER && _orig != ANT_NEVER) {
        askConfirm(_task, T(S_ANT_NEVER_Q), doNeverAskAntenna);
        return true;
      }
      if (_id == ST_REPEAT && _val == 1 && _orig == 0) {
        askConfirm(_task, T(S_REPEAT_Q), doRepeatOn);
        return true;
      }
      _preview_active = false;
      if (!(_id == ST_TZ && _val == _orig)) saveOpt(_task, _id, _val);
      else _task->haptic(UI_HAPTIC_ACK_MS);
      _task->pop();
      return true;
    }
    if (c == KEY_CANCEL) cancelPreview();
    return false;   // Back: the stack pops
  }
};

static ValueEditScreen* value_edit;

// the clock from the phone again, even when it is behind ours (the companion takes only a later time otherwise):
// marked unsure, and a connected phone is dropped for a moment so the app reconnects and sends its time at once;
// without a phone the next connection does it
static void doClockSync(UITask* task) {
  the_mesh.allowClockResync();
  if (task->hasConnection() && task->isBluetoothEnabled()) {
    task->disableBluetooth();
    task->enableBluetooth();
  }
  task->notify(UIEventType::ack);
  task->showAlert(T(S_SYNC), 1000);
}

static int daysInMonth(int32_t y, uint32_t m) {
  return ui::daysFromCivil(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - ui::daysFromCivil(y, m, 1);
}

// Settings > Time > Set by hand: the local date and time, one field at a time (day, month, year, hour, minute).
// Turning or up / down change the marked field, Enter or right go to the next one (Enter on the minutes sets
// the clock), left goes back a field, Back leaves without a change. Like the phone's time it stays marked
// unsure, so the next phone connection replaces it even when it is earlier.
class DateTimeEditScreen : public UIScreen {
  UITask* _task;
  int _f = 0;
  int _v[5];   // day, month, year, hour, minute
public:
  DateTimeEditScreen(UITask* task) : _task(task) { }
  void open() {
    NodePrefs* p = _task->prefs();
    uint32_t now = rtc_clock.getCurrentTime();
    if (now < VALID_EPOCH) now = VALID_EPOCH + 335 * 86400UL + 12 * 3600UL;   // no clock yet: 2025-12-02 12:00
    uint32_t local = ui::localTime(now, p->tz_offset, p->ui_dst);
    int32_t y; uint32_t m, d;
    ui::civilFromDays((int32_t)(local / 86400UL), y, m, d);
    _v[0] = d; _v[1] = m; _v[2] = y; _v[3] = (local / 3600) % 24; _v[4] = (local / 60) % 60;
    _f = 0;
  }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::title_txt);
    drawMarquee(d, 0, TEXT_DY, T(S_SET_CLOCK), d.width() / CW, 0, false);
    drawTitleRule(d);
    d.setColor(UIColor::primary_txt);
    // "DD.MM.YYYY" on the first row, "HH:MM" on the second; each field drawn on its own, the marked one inverted
    static const uint8_t COL[5] = { 0, 3, 6, 0, 3 }, LEN[5] = { 2, 2, 4, 2, 2 };
    for (int row = 0; row < 2; row++) {
      int chars = row == 0 ? 10 : 5;
      int x0 = (d.width() - chars * CW) / 2, y = ROW_TOP + 4 + row * (LH + 6);
      d.setCursor(x0 + 2 * CW, y + TEXT_DY); d.print(row == 0 ? "." : ":");
      if (row == 0) { d.setCursor(x0 + 5 * CW, y + TEXT_DY); d.print("."); }
      for (int f = row == 0 ? 0 : 3; f < (row == 0 ? 3 : 5); f++) {
        char buf[6];
        snprintf(buf, sizeof(buf), LEN[f] == 4 ? "%04d" : "%02d", _v[f]);
        int x = x0 + COL[f] * CW;
        if (f == _f) {
          d.fillRect(x - 1, y, LEN[f] * CW + 2, LH);
          d.setColor(COLOR_BLACK);
        }
        d.setCursor(x, y + TEXT_DY); d.print(buf);
        d.setColor(UIColor::primary_txt);
      }
    }
    return 1000;
  }
  bool handleInput(char c) override {
    static const int LO[5] = { 1, 1, 2025, 0, 0 }, HI[5] = { 31, 12, 2099, 23, 59 };
    int step = (c == KEY_NEXT || c == KEY_UP) ? 1 : (c == KEY_PREV || c == KEY_DOWN) ? -1 : 0;
    if (step) {
      int hi = _f == 0 ? daysInMonth(_v[2], _v[1]) : HI[_f];
      int v = _v[_f] + step;
      _v[_f] = v > hi ? LO[_f] : v < LO[_f] ? hi : v;   // wraps around
      int dim = daysInMonth(_v[2], _v[1]);
      if (_v[0] > dim) _v[0] = dim;   // 31 -> 30 when the month or the year changes
      return true;
    }
    if (c == KEY_LEFT) { if (_f > 0) _f--; return true; }
    if (c == KEY_RIGHT || (c == KEY_ENTER && _f < 4)) { if (_f < 4) _f++; return true; }
    if (c == KEY_ENTER) {
      NodePrefs* p = _task->prefs();
      // 64 bits in between: the years go to 2099, past the int32 end in 2038 (uint32 lasts to 2106)
      int64_t local = (int64_t)ui::daysFromCivil(_v[2], _v[1], _v[0]) * 86400 + _v[3] * 3600L + _v[4] * 60L;
      int64_t utc = local - lroundf(p->tz_offset * 3600.0f);
      if (p->ui_dst && ui::euSummerTime((uint32_t)(utc - 3600))) utc -= 3600;
      rtc_clock.setCurrentTime((uint32_t)utc);
      the_mesh.allowClockResync();   // the phone's time still wins on its next connection
      _task->pop();
      _task->notify(UIEventType::ack);
      _task->showAlert(T(S_TIME_SET), 1000);
      return true;
    }
    return false;   // Back: no change (the stack pops)
  }
};

static DateTimeEditScreen* datetime_edit;

// read-only device facts
class AboutScreen : public ListScreen {
  char _lines[10][40];
  int _n = 0;
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_ABOUT)); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
public:
  AboutScreen(UITask* task) : ListScreen(task) { }
  void open() {
    _n = 0;
    snprintf(_lines[_n++], 40, "%s", _task->prefs()->node_name);
    snprintf(_lines[_n++], 40, T(S_VERSION_FMT), FIRMWARE_VERSION);
    snprintf(_lines[_n++], 40, "%s", FIRMWARE_BUILD_DATE);
    snprintf(_lines[_n++], 40, T(S_BUILD_FMT), FIRMWARE_COMMIT);
    const uint8_t* k = the_mesh.self_id.pub_key;
    char hex[16];
    snprintf(hex, sizeof(hex), "%02X%02X%02X%02X", k[0], k[1], k[2], k[3]);
    snprintf(_lines[_n++], 40, T(S_ID_FMT), hex);
    uint16_t mv = _task->battMilliVolts();
    snprintf(_lines[_n++], 40, T(S_BATT_FMT), mv / 1000, (mv % 1000) / 10, battPercent(mv));
    snprintf(_lines[_n++], 40, T(S_CONTACTS_FMT), the_mesh.getNumContacts(), MAX_CONTACTS);
    char age[12];
    formatAge(age, sizeof(age), millis() / 1000);
    snprintf(_lines[_n++], 40, T(S_UPTIME_FMT), age);
    uint32_t now = rtc_clock.getCurrentTime();
    if (now >= VALID_EPOCH) {
      uint32_t local = ui::localTime(now, _task->prefs()->tz_offset, _task->prefs()->ui_dst);
      snprintf(_lines[_n++], 40, T(S_CLOCK_FMT), (unsigned long)((local / 3600) % 24),
               (unsigned long)((local / 60) % 60), the_mesh.isClockApprox() ? " ~" : "");
    } else {
      snprintf(_lines[_n++], 40, "%s", T(S_NO_CLOCK));
    }
#if defined(NRF52_PLATFORM)
    // what INFO_UF2.TXT says: "Зареждач наш 0.9.2" (the version up to the first '-')
    BootloaderInfo bi;
    readBootloaderInfo(bi);
    char *dash = strchr(bi.version, '-');
    if (dash) *dash = 0;
    const char *kind = bi.kind == BL_OURS ? T(S_BL_OURS) : bi.kind == BL_OTHER ? T(S_BL_OTHER)
                     : bi.kind == BL_NONE ? T(S_BL_NONE) : bootloaderKindName(bi.kind);   // otafix, adafruit
    snprintf(_lines[_n++], 40, T(S_BOOT_FMT), kind, bi.version[0] ? " " : "", bi.version);
#endif
    reset();
  }
};

static AboutScreen* about_screen;

static void doRescue(UITask* task) { task->enterRescue(); }
static void doClearWords(UITask* task) {
  compose_screen->predictor().clearUser();
  if (saveLearnedWords()) { task->haptic(UI_HAPTIC_ACK_MS); task->showAlert(T(S_DELETED), 800); }
  else task->showAlert(T(S_SAVE_FAIL), 1500);
}
static void openHardware(UITask* task);
static void openInputTest(UITask* task);
static void openScreenTest(UITask* task);
static void doDfuUsb(UITask* task) { task->enterBootloader(true); }
static void doDfuBle(UITask* task) { task->enterBootloader(false); }

#ifdef UI_FILTER
// Settings > Messages > Blocked: blocked keys (first 4 bytes), muted senders and muted channels in
// one list. Press asks "Remove?"; the entry goes when answered yes.
class BlockedScreen : public ListScreen {
  enum { K_KEY, K_SENDER, K_CHANNEL };
  struct Row { uint8_t kind; uint8_t slot; char text[24]; };
  Row _rows[FILTER_BLOCK_COUNT + FILTER_RULE_COUNT + CFILTER_HIDDEN_COUNT];
  int _n = 0;
  static BlockedScreen* _self;

  void build() {
    CompanionFilter& f = the_mesh.filter();
    _n = 0;
    for (int i = 0; i < FILTER_BLOCK_COUNT; i++) {
      if (f.c.block[i].len == 0) continue;
      Row& r = _rows[_n++];
      r.kind = K_KEY; r.slot = (uint8_t)i;
      FilterBlock::format(r.text, sizeof(r.text), f.c.block[i], 4);
    }
    for (int i = 0; i < FILTER_RULE_COUNT; i++) {
      if (f.c.sender_rules[i].name[0] == '\0') continue;
      Row& r = _rows[_n++];
      r.kind = K_SENDER; r.slot = (uint8_t)i;
      snprintf(r.text, sizeof(r.text), "@%s", f.c.sender_rules[i].name);
    }
    for (int i = 0; i < CFILTER_HIDDEN_COUNT; i++) {
      if (f.hidden[i].key == 0) continue;
      Row& r = _rows[_n++];
      r.kind = K_CHANNEL; r.slot = (uint8_t)i;
      // channel names already start with '#' (addHashtagChannel)
      snprintf(r.text, sizeof(r.text), f.hidden[i].name[0] == '#' ? "%s" : "#%s", f.hidden[i].name);
    }
  }
  static void doRemove(UITask* task) {
    BlockedScreen* me = _self;
    if (me == NULL || confirm_slot < 0 || confirm_slot >= me->_n) return;
    const Row& r = me->_rows[confirm_slot];
    bool ok = r.kind == K_KEY ? the_mesh.unblockSlot(r.slot)
            : r.kind == K_SENDER ? the_mesh.removeSenderSlot(r.slot)
            : the_mesh.unhideSlot(r.slot);
    task->showAlert(T(ok ? S_REMOVED : S_SAVE_FAIL), 800);
    me->build();
    me->select(me->_sel);
  }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_BLOCKED)); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _rows[i].text); }
  bool onEnter(int i) override {
    if (i < 0 || i >= _n) return false;
    confirm_slot = i;
    _self = this;
    askConfirm(_task, T(S_REMOVE_Q), doRemove);
    return true;
  }
public:
  BlockedScreen(UITask* task) : ListScreen(task) { }
  void open() { build(); reset(); }
};
BlockedScreen* BlockedScreen::_self = NULL;
static BlockedScreen* blocked_screen;
#endif

class SettingsGroupScreen : public ListScreen {
  const uint8_t* _items = NULL;
  int _n = 0;
  StrId _title = S_SETTINGS;
  // in 5-way input the encoder settings mean nothing (axis settings replace them); with two buttons Steps means nothing
  uint8_t _mode_seen = 0;
  static bool hidden(uint8_t id, uint8_t m) {
    bool five = m == (uint8_t)RotaryInputMode::FiveWay;
    bool btns = m == (uint8_t)RotaryInputMode::Buttons;
    if (id == ST_ENC) return five;
    if (id == ST_STEPS) return five || btns;
#ifndef UI_JOY4
    if (id == ST_UD || id == ST_LR || id == ST_SWAP) return !five;
#endif
    return false;
  }
  uint8_t item(int i, uint8_t m) const {
    for (int k = 0; k < _n; k++) {
      if (hidden(_items[k], m)) continue;
      if (i-- == 0) return _items[k];
    }
    return _items[_n - 1];
  }
  uint8_t item(int i) const { return item(i, (uint8_t)rotary_input.mode()); }
  // the input switched over by itself (Steps or the axis settings came or went): keep the same setting selected
  void followInput() {
    uint8_t m = (uint8_t)rotary_input.mode();
    if (m == _mode_seen) return;
    uint8_t id = item(_sel, _mode_seen);
    _mode_seen = m;
    for (int i = 0; i < count(); i++) if (item(i) == id) { _sel = i; break; }
    if (_sel >= count()) _sel = count() - 1;
  }
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(_title)); }
  int count() override {
    int c = 0;
    uint8_t m = (uint8_t)rotary_input.mode();
    for (int k = 0; k < _n; k++) if (!hidden(_items[k], m)) c++;
    return c;
  }
  // names only (a value does not fit beside them at this font size); press opens the value
  void label(int i, char* buf, size_t n) override {
    uint8_t id = item(i);
    if (id == ST_NOW) {   // the time and date themselves, local
      uint32_t now = rtc_clock.getCurrentTime();
      if (now < VALID_EPOCH) { snprintf(buf, n, "--:--"); return; }
      NodePrefs* p = _task->prefs();
      uint32_t local = ui::localTime(now, p->tz_offset, p->ui_dst);
      int32_t y; uint32_t m, d;
      ui::civilFromDays((int32_t)(local / 86400UL), y, m, d);
      snprintf(buf, n, "%02lu:%02lu %02lu.%02lu.%02ld", (unsigned long)((local / 3600) % 24), (unsigned long)((local / 60) % 60),
               (unsigned long)d, (unsigned long)m, (long)(y % 100));
      return;
    }
    snprintf(buf, n, "%s", id == ST_TX ? "TX" : T(settingName(id)));
  }
  bool onEnter(int i) override {
    uint8_t id = item(i);
    int n = optCount(id);
    if (n >= 2) {
      value_edit->open(id);
      _task->push(value_edit);
    } else if (id == ST_NOW || id == ST_CLOCK) {
      datetime_edit->open();
      _task->push(datetime_edit);
    } else if (id == ST_SYNC) {
      doClockSync(_task);
    } else if (id == ST_QUICK) {
      quick_edit->reset();
      _task->push(quick_edit);
    } else if (id == ST_NAME) {
      compose_screen->openName();
      _task->push(compose_screen);
    } else if (id == ST_ABOUT) {
      about_screen->open();
      _task->push(about_screen);
    } else if (id == ST_WORDS) {
      int n = compose_screen->predictor().userCount();
      if (n == 0) { _task->showAlert(T(S_WORDS_NONE), 1200); return true; }
      char q[64];
      snprintf(q, sizeof(q), T(S_WORDS_Q_FMT), n);
      askConfirm(_task, q, doClearWords);
#ifdef UI_FILTER
    } else if (id == ST_BLOCKED) {
      blocked_screen->open();
      _task->push(blocked_screen);
#endif
    } else if (id == ST_HW) {
      openHardware(_task);
    } else if (id == ST_RESCUE) {
      askConfirm(_task, T(S_RESCUE_Q), doRescue);
    } else if (id == ST_DFU_USB) {
      if (!_task->usbHostConnected()) _task->showAlert(T(S_DFU_NO_USB), 2500);   // before the question
      else askConfirm(_task, T(S_DFU_USB_Q), doDfuUsb);
    } else if (id == ST_DFU_BLE) {
      askConfirm(_task, T(S_DFU_BLE_Q), doDfuBle);
    }
    return true;
  }
public:
  SettingsGroupScreen(UITask* task) : ListScreen(task) { }
  void open(StrId title, const uint8_t* items, int n) { _title = title; _items = items; _n = n; _mode_seen = (uint8_t)rotary_input.mode(); reset(); }
  int render(DisplayDriver& d) override { followInput(); return ListScreen::render(d); }
  bool handleInput(char c) override {
    followInput();
    return ListScreen::handleInput(c);
  }
};

static SettingsGroupScreen* settings_group;

static const uint8_t GROUP_DISPLAY[] = { ST_MENU_SZ, ST_TEXT_SZ, ST_HOME_SZ, ST_OFF, ST_BRIGHT, ST_DOTS, ST_FLIP_SCR };
static const uint8_t GROUP_INPUT[]   = {
#ifdef UI_INPUT_ENCODER
  ST_ENC, ST_STEPS, ST_UD, ST_LR, ST_SWAP,
#elif defined(UI_JOY4)
  ST_UD, ST_LR, ST_SWAP,
#endif
#if defined(PIN_VIBRATION) || defined(PIN_BUZZER)
  ST_VIBE,   // vibration, and the buzzer where there is one
#endif
  ST_SKIP, ST_LOCK };
static const uint8_t GROUP_MSGS[]    = { ST_NOTIFY, ST_WAKE, ST_QUIET, ST_DELCONF, ST_CSORT, ST_QUICK, ST_WORDS
#ifdef UI_FILTER
  , ST_BLOCKED
#endif
};
static const uint8_t GROUP_RADIO[]   = { ST_TX, ST_TXPOW, ST_ANT, ST_SIG, ST_PRESET, ST_PATH_HASH, ST_TELEM, ST_LOC, ST_REPEAT };
static const uint8_t GROUP_TIME[]    = { ST_NOW, ST_CLOCK, ST_SYNC, ST_TZ, ST_DST };
static const uint8_t GROUP_SYSTEM[]  = { ST_NAME, ST_LANG,
#if defined(FAKETEC_V5) || defined(UI_SIM)
  ST_BATT,   // calibration of the Faketec's battery divider
#endif
  ST_PS1, ST_PS2, ST_HW, ST_ABOUT, ST_RESCUE,
#if defined(NRF52_PLATFORM) || defined(UI_SIM)
  ST_DFU_USB, ST_DFU_BLE   // the nRF52 bootloaders
#endif
};

class SettingsScreen : public ListScreen {
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_SETTINGS)); }
  int count() override { return 6; }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override {
    static const uint8_t* const ICONS[6] = { icon_screen, icon_knob, icon_mail, icon_radio, icon_pending, icon_gear };
    return ICONS[i];
  }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", T((StrId)(S_GRP_DISPLAY + i))); }
  bool onEnter(int i) override {
    switch (i) {
      case 0: settings_group->open(S_GRP_DISPLAY, GROUP_DISPLAY, sizeof(GROUP_DISPLAY)); break;
      case 1: settings_group->open(S_GRP_INPUT, GROUP_INPUT, sizeof(GROUP_INPUT)); break;
      case 2: settings_group->open(S_GRP_MSGS, GROUP_MSGS, sizeof(GROUP_MSGS)); break;
      case 3: settings_group->open(S_GRP_RADIO, GROUP_RADIO, sizeof(GROUP_RADIO)); break;
      case 4: settings_group->open(S_GRP_TIME, GROUP_TIME, sizeof(GROUP_TIME)); break;
      default: settings_group->open(S_GRP_SYSTEM, GROUP_SYSTEM, sizeof(GROUP_SYSTEM)); break;
    }
    _task->push(settings_group);
    return true;
  }
public:
  SettingsScreen(UITask* task) : ListScreen(task) { }
};

static SettingsScreen* settings_screen;

