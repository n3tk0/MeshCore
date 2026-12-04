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

// Settings > Hardware > Readings: live readings (the tests are rows of the Hardware group)
class HardwareScreen : public ListScreen {
  enum { H_FIRST_INFO };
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
    snprintf(buf, n, "%s", _lines[i - H_FIRST_INFO]);
  }
  bool onEnter(int i) override {
    return true;   // readings only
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

