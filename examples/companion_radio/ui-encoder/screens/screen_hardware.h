// Part of UITask.cpp, included there in one translation unit: hardware check (Settings > System).
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- hardware check (Settings > System)

static StrId inputLabel() { return fiveWay() ? S_FIVE_WAY : buttonsFitted() ? S_BUTTONS : S_ENCODER; }

class EncoderTestScreen : public UIScreen {
  UITask* _task;
  int32_t _base = 0;
  int _presses = 0, _holds = 0;
public:
  EncoderTestScreen(UITask* task) : _task(task) { }
  void open() { _base = _task->rawDetents(); _presses = _holds = 0; }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::title_txt);
    d.drawTextCentered(d.width() / 2, TEXT_DY, T(inputLabel()));
    d.setColor(UIColor::primary_txt);
    char buf[32];
    if (fourWay()) {   // 5-way: what is held right now (the five switches), Back leaves
      uint8_t dm = rotary_input.directions();
      buf[0] = 0;
      static const uint8_t BITS[4] = { DIR_UP, DIR_DOWN, DIR_LEFT, DIR_RIGHT };
      static const StrId NAMES[4] = { S_DIR_UP, S_DIR_DOWN, S_DIR_LEFT, S_DIR_RIGHT };
      for (int i = 0; i < 4; i++) if (dm & BITS[i]) { if (buf[0]) strncat(buf, " ", sizeof(buf) - strlen(buf) - 1); strncat(buf, T(NAMES[i]), sizeof(buf) - strlen(buf) - 1); }
      if (user_btn.isPressed()) { if (buf[0]) strncat(buf, " ", sizeof(buf) - strlen(buf) - 1); strncat(buf, T(S_DIR_BACK), sizeof(buf) - strlen(buf) - 1); }
      if (!buf[0]) strcpy(buf, "-");
    } else {
      snprintf(buf, sizeof(buf), T(S_TURNS_FMT), (int)(_task->rawDetents() - _base));
    }
    d.setCursor(0, LH + TEXT_DY); d.print(buf);
    snprintf(buf, sizeof(buf), T(S_PRESSES_FMT), _presses);
    d.setCursor(0, 2 * LH + TEXT_DY); d.print(buf);
    snprintf(buf, sizeof(buf), T(S_HOLDS_FMT), _holds);
    d.setCursor(0, 3 * LH + TEXT_DY); d.print(buf);
    return 200;
  }
  bool handleInput(char c) override {
    if (c == KEY_ENTER) _presses++;
    else if (c == KEY_CONTEXT_MENU) _holds++;
    else if (c >= KEY_LEFT && c <= KEY_RIGHT) return true;   // 5-way: shown live above, not acted on
    else if (c == KEY_CANCEL) return false;   // leave
    return true;   // turns are counted raw, without the acceleration
  }
};

// all pixels on, a fine checkerboard, a frame with a cross: turn for the next one, Back leaves
class DisplayTestScreen : public UIScreen {
  int _pattern = 0;
  unsigned long _hint_until = 0;   // "Turn" over the first pattern, so it is clear how to go on
public:
  void open() { _pattern = 0; _hint_until = millis() + 2000; }
  int render(DisplayDriver& d) override {
    d.setColor(UIColor::primary_txt);
    int w = d.width(), h = d.height();
    if (_pattern == 0) {
      d.fillRect(0, 0, w, h);
      if (_hint_until && !timeReached(_hint_until)) {
        big(d);
        d.setColor(COLOR_BLACK);
        d.drawTextCentered(w / 2, (h - LH) / 2 + TEXT_DY, T((fourWay() || buttonsFitted()) ? S_PRESS_HINT : S_TURN_HINT));
        d.setColor(UIColor::primary_txt);
        return 300;
      }
      _hint_until = 0;
    } else if (_pattern == 1) {
      for (int y = 0; y < h; y++) for (int x = (y & 1); x < w; x += 2) d.fillRect(x, y, 1, 1);
    } else {
      d.drawRect(0, 0, w, h);
      for (int i = 0; i < w; i++) { d.fillRect(i, i * h / w, 1, 1); d.fillRect(i, h - 1 - i * h / w, 1, 1); }
    }
    return 5000;
  }
  bool handleInput(char c) override {
    if (c == KEY_UP) c = KEY_PREV; else if (c == KEY_DOWN || c == KEY_RIGHT || c == KEY_ENTER) c = KEY_NEXT; else if (c == KEY_LEFT) c = KEY_CANCEL;
    if (c == KEY_NEXT || c == KEY_PREV) _hint_until = 0;   // Enter too: the hint says "press"
    if (c == KEY_NEXT) _pattern = (_pattern + 1) % 3;
    else if (c == KEY_PREV) _pattern = (_pattern + 2) % 3;
    else if (c == KEY_CANCEL) return false;
    return true;
  }
};

static EncoderTestScreen* encoder_test;
static DisplayTestScreen* display_test;

#ifndef NO_DIAGNOSE
// Settings > Hardware > Diagnose: the firmware's `diagnose` (helpers/Diagnose.h). It runs on in the
// background when this screen is left; the result stays until the next run (and over a restart).
class DiagResultScreen : public ListScreen {
  char _lines[10][40];
  int _n = 0;
  // the value of the arm of the agc test that had it on (abA / abB: agc:rx:ce:nf)
  static int agcOn() {
    DiagnoseRunner& dg = the_mesh.diagnose();
    char v[24];
    if (dg.getKey("abA", v, sizeof(v)) && atoi(v) > 0) return atoi(v);
    if (dg.getKey("abB", v, sizeof(v)) && atoi(v) > 0) return atoi(v);
    return 0;
  }
  __attribute__((noinline)) void build() {
    DiagnoseRunner& dg = the_mesh.diagnose();
    static const StrId IDS[] = { S_DG_NOISE, S_DG_POWER, S_DG_TX, S_DG_TXLINK, S_DG_ANTENNA, S_DG_AGC, S_DG_GAIN, S_DG_CLOCK };
    static const char* const FLAGS[] = { "noise", "power", "tx", "txlink", "antenna", "agc", "rxgain", "clock" };
    _n = 0;
    char w[80];
    if (dg.getKey("w", w, sizeof(w)) && w[0] != '-') {
      for (char* p = w; *p && _n < 10;) {
        char* e = strchr(p, ',');
        if (e) *e = 0;
        int f = 0;
        while (f < 8 && strcmp(p, FLAGS[f]) != 0) f++;
        if (f == 5) snprintf(_lines[_n++], 40, T(IDS[f]), agcOn());
        else if (f < 8) snprintf(_lines[_n++], 40, "%s", T(IDS[f]));
        else snprintf(_lines[_n++], 40, T(S_DG_OTHER), p);   // i2c, qspi, batt: no words of their own
        if (!e) break;
        p = e + 1;
      }
    }
    if (_n == 0) snprintf(_lines[_n++], 40, "%s", T(S_DG_OK));
  }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_DIAG)); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
public:
  DiagResultScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override { build(); return ListScreen::render(d); }
  void open() { build(); reset(); }
};

static DiagResultScreen* diag_result;

// quick / full / trace, then the step and the seconds left with a stop row, then the same menu with a result row
static void doDiagFull(UITask* task) {
  if (!the_mesh.diagnose().start(true, false)) task->showAlert(T(S_DIAG_BUSY), 1500);
}

class DiagnoseScreen : public ListScreen {
  // what the rows meant when last drawn: 0 = run under way, 1 = idle with a result, 2 = idle without
  uint8_t _view = 2;
  bool running() { return the_mesh.diagnose().state() == DIAG_RUN; }
  uint8_t liveView() { return running() ? 0 : (the_mesh.diagnose().hasResult() ? 1 : 2); }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_DIAG)); }
  int count() override { return _view == 1 ? 4 : 3; }
  void label(int i, char* buf, size_t n) override {
    DiagnoseRunner& dg = the_mesh.diagnose();
    if (_view == 0) {
      if (i == 0) snprintf(buf, n, T(S_DIAG_STEP_FMT), dg.stepNo(), dg.stepCount(), dg.stepName());
      else if (i == 1) snprintf(buf, n, T(S_DIAG_LEFT_FMT), dg.stepSecsLeft());
      else snprintf(buf, n, "%s", T(S_STOP));
    } else if (i < 3) {
      snprintf(buf, n, "%s", T(i == 0 ? S_DIAG_QUICK : (i == 1 ? S_DIAG_FULL : S_DIAG_TRACE)));
    } else {
      snprintf(buf, n, T(S_DIAG_RESULT_FMT), dg.warnCount());
    }
  }
  bool onEnter(int i) override {
    DiagnoseRunner& dg = the_mesh.diagnose();
    // the rows changed since they were drawn (a run ended): this press meant the old row, drop it
    if (liveView() != _view) return true;
    if (_view == 0) {
      if (i == 2) dg.stop();
    } else if (i == 1) {
      askConfirm(_task, T(S_DIAG_FULL_Q), doDiagFull);   // the A/B arms degrade receive
      return true;
    } else if (i < 3) {
      if (!dg.start(false, i == 2)) _task->showAlert(T(S_DIAG_BUSY), 1500);
    } else {
      diag_result->open();
      _task->push(diag_result);
    }
    _task->haptic(UI_HAPTIC_ACK_MS);
    return true;
  }
public:
  DiagnoseScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override {
    _view = liveView();
    int next = ListScreen::render(d);
    return _view == 0 && next > 1000 ? 1000 : next;   // the seconds tick
  }
};

static DiagnoseScreen* diag_screen;
#endif   // NO_DIAGNOSE

// Settings > System > Hardware: diagnose, hardware tests, and live readings
class HardwareScreen : public ListScreen {
  enum {
#ifndef NO_DIAGNOSE
    H_DIAG,
#endif
#ifdef UI_INPUT_ENCODER
    H_TEST_INPUT,
#endif
#ifdef PIN_VIBRATION
    H_TEST_VIBE,
#endif
    H_TEST_SCREEN,
    H_FIRST_INFO
  };
  char _lines[8][40];
  int _n = 0;
  __attribute__((noinline)) void build() {   // else GCC copies it into render() as well (900 bytes)
    _n = 0;
    uint16_t mv = _task->battMilliVolts();
    snprintf(_lines[_n++], 40, T(S_BATT_FMT), mv / 1000, (mv % 1000) / 10, battPercent(mv));
    uint16_t raw = _task->getBattMilliVolts();
    snprintf(_lines[_n++], 40, T(S_RAW_FMT), raw / 1000, (raw % 1000) / 10);
    snprintf(_lines[_n++], 40, T(S_ADC_FMT), board.getAdcMultiplier());
    snprintf(_lines[_n++], 40, T(S_USB_FMT), T(board.isExternalPowered() ? S_YES : S_NO));
    snprintf(_lines[_n++], 40, T(S_RESET_FMT), board.getResetReasonString(board.getResetReason()));
    snprintf(_lines[_n++], 40, T(S_NOISE_FMT), radio_driver.getNoiseFloor());
    char age[12];
    formatAge(age, sizeof(age), millis() / 1000);
    snprintf(_lines[_n++], 40, T(S_UPTIME_FMT), age);
  }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_HARDWARE)); }
  int count() override { return H_FIRST_INFO + _n; }
  void label(int i, char* buf, size_t n) override {
#ifndef NO_DIAGNOSE
    if (i == H_DIAG) { snprintf(buf, n, "%s", T(S_DIAG)); return; }
#endif
#ifdef UI_INPUT_ENCODER
    if (i == H_TEST_INPUT) { snprintf(buf, n, "%s", T(S_TEST_INPUT)); return; }
#endif
#ifdef PIN_VIBRATION
    if (i == H_TEST_VIBE) { snprintf(buf, n, "%s", T(S_TEST_VIBE)); return; }
#endif
    if (i == H_TEST_SCREEN) { snprintf(buf, n, "%s", T(S_TEST_SCREEN)); return; }
    snprintf(buf, n, "%s", _lines[i - H_FIRST_INFO]);
  }
  bool onEnter(int i) override {
#ifndef NO_DIAGNOSE
    if (i == H_DIAG) { diag_screen->reset(); _task->push(diag_screen); return true; }
#endif
#ifdef UI_INPUT_ENCODER
    if (i == H_TEST_INPUT) { encoder_test->open(); _task->push(encoder_test); return true; }
#endif
#ifdef PIN_VIBRATION
    if (i == H_TEST_VIBE) { _task->testVibration(); return true; }
#endif
    if (i == H_TEST_SCREEN) { display_test->open(); _task->push(display_test); return true; }
    return true;   // the rest are readings only
  }
public:
  HardwareScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override { build(); return ListScreen::render(d); }
  void open() { build(); reset(); }
};

static HardwareScreen* hardware_screen;

static void openHardware(UITask* task) {
  hardware_screen->open();
  task->push(hardware_screen);
}

static void openInputTest(UITask* task) {
  encoder_test->open();
  task->push(encoder_test);
}

static void openScreenTest(UITask* task) {
  display_test->open();
  task->push(display_test);
}

void UITask::testVibration() {
#ifdef PIN_VIBRATION
  vibration.playPattern(HAPTIC_DIRECT, sizeof(HAPTIC_DIRECT) / sizeof(HAPTIC_DIRECT[0]));
#endif
}

