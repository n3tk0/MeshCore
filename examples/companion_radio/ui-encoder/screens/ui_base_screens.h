// Part of UITask.cpp, included there in one translation unit: base screen classes.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- base screens

class SplashScreen : public UIScreen {
  UITask* _task;
  unsigned long dismiss_after;
  char _version_info[12];
public:
  SplashScreen(UITask* task) : _task(task) {
    const char *ver = FIRMWARE_VERSION;
    const char *dash = strchr(ver, '-');
    int len = dash ? dash - ver : strlen(ver);
    if (len >= (int)sizeof(_version_info)) len = sizeof(_version_info) - 1;
    memcpy(_version_info, ver, len);
    _version_info[len] = 0;
    dismiss_after = millis() + BOOT_SCREEN_MILLIS;
  }
  int render(DisplayDriver& display) override {
    display.setColor(UIColor::corp_blue);
    display.drawXbm((display.width() - 128) / 2, 3, meshcore_logo, 128, 13);
    display.setColor(UIColor::primary_txt);
    big(display);
    display.drawTextCentered(display.width() / 2, 28 + TEXT_DY, _version_info);
    // the build (git commit), so a device can be matched to a release or a test file
    useSize(display, SIZE_TINY);
    char build[24];
    snprintf(build, sizeof(build), T(S_BUILD_FMT), FIRMWARE_COMMIT);
    display.drawTextCentered(display.width() / 2, 54, build);
    return 500;
  }
  void poll() override {
    if (timeReached(dismiss_after)) _task->home();
  }
};

// CLI rescue: the serial CLI runs instead of the app protocol until the device restarts
class RescueScreen : public UIScreen {
  UITask* _task;
public:
  RescueScreen(UITask* task) : _task(task) { }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::warning_txt);
    d.drawTextCentered(d.width() / 2, TEXT_DY, T(S_RESCUE_L1));
    d.setColor(UIColor::primary_txt);
    d.drawTextCentered(d.width() / 2, LH + 8 + TEXT_DY, T(S_RESCUE_L2));
    // Back restarts
    int w = 18 + d.getTextWidth(T(S_RESCUE_L3));
    int x = (d.width() - w) / 2;
    drawIcon2(d, x, 3 * LH, icon_back);
    d.setCursor(x + 18, 3 * LH + TEXT_DY);
    d.print(T(S_RESCUE_L3));
    return 5000;
  }
  bool handleInput(char c) override {
    if (c == KEY_CANCEL) _task->shutdown(true);
    return true;   // nothing else leaves this screen
  }
};

static RescueScreen* rescue_screen;

// Generic scrolling list: title row and 3 to 7 item rows (by the text size), inverted selection, scrollbar,
// marquee on the selected row, optional 16x16 icon on the left and short text on the right of each
// row (only where it fits next to the label). Short lists wrap around, long ones stop at the ends.
class ListScreen : public UIScreen {
protected:
  UITask* _task;
  int _sel = 0, _top = 0;
  unsigned long _sel_since = 0;
  virtual bool isContent() { return false; }   // lists of names or text: Settings > Text, else > Menu
  int level() { return sizeLevel(isContent()); }
  int rows() { return rowsFor(level()); }

  // keeps the selection in view and the window filled; the row count follows the text size
  void clampTop(int n) {
    int rows_n = rows();
    if (_top > _sel) _top = _sel;
    if (_sel >= _top + rows_n) _top = _sel - rows_n + 1;
    if (_top > n - rows_n) _top = n > rows_n ? n - rows_n : 0;
  }

  virtual void title(char* buf, size_t n) = 0;
  virtual int count() = 0;
  virtual void label(int i, char* buf, size_t n) = 0;
  virtual const uint8_t* icon(int i) { return NULL; }
  virtual bool hasIcons() { return false; }                         // reserve the icon column
  virtual void rightText(int i, char* buf, size_t n) { buf[0] = 0; }
  virtual void rightShort(int i, char* buf, size_t n) { buf[0] = 0; }   // tried when rightText() does not fit
  virtual bool rightFirst() { return false; }   // true: the right text (a number) is never dropped
  virtual bool onEnter(int i) { return false; }
  virtual bool onContext(int i) { return false; }
  virtual const char* emptyText() { return T(S_EMPTY); }
  virtual bool renderHeader(DisplayDriver& d) { return false; }   // true = drew its own title row
  virtual bool listFocused() { return true; }                     // false = no selection bar

  void select(int i) {
    int n = count();
    if (n <= 0) { _sel = _top = 0; return; }
    if (i < 0) i = (n <= 8) ? n - 1 : 0;
    if (i >= n) i = (n <= 8) ? 0 : n - 1;
    if (i != _sel) _sel_since = millis();
    _sel = i;
    clampTop(n);
  }

public:
  ListScreen(UITask* task) : _task(task) { }
  void reset() { _sel = 0; _top = 0; _sel_since = millis(); }
  void selectLast() { _sel = 0; _top = 0; select(count() - 1); }

  // noinline: the screens that call ListScreen::render() from their own render() would each get a 1.4 KB copy
  __attribute__((noinline)) int render(DisplayDriver& d) override {
    char buf[200], right[16];
    int n = count();
    if (_sel >= n) select(n - 1);
    clampTop(n);   // the text size may have changed
    const int ROWS = rows();
    const int LVL = level();
    useSize(d, LVL);
    const int ROW_H = LH, TOP = ROW_TOP, cw = CW, dy = TEXT_DY;
    d.setColor(UIColor::title_txt);
    bool scrolling = false;
    if (!renderHeader(d)) {
      title(buf, sizeof(buf));
      int title_w = d.width();
      if (n > ROWS) {   // index/total counter on the right of long lists (e.g. 3/18)
        char cnt[24];
        snprintf(cnt, sizeof(cnt), "%d/%d", _sel + 1, n);
        int cw_tiny = (int)strlen(cnt) * 6;
        useSize(d, SIZE_TINY);
        d.drawTextRightAlign(d.width(), (TOP - 1 - 8) / 2, cnt);
        useSize(d, LVL);
        title_w -= cw_tiny + 4;
      }
      scrolling = drawMarquee(d, 0, dy, buf, title_w / cw, _sel_since, true);
      drawTitleRule(d);
    }
    d.setColor(UIColor::primary_txt);

    if (n == 0) {
      drawLines(d, TOP, ROWS, emptyText(), ROWS);
      return scrolling ? MARQUEE_STEP_MILLIS : 1000;
    }
    int text_w = (n > ROWS) ? d.width() - 4 : d.width();
    int x0 = hasIcons() ? ICON_W + 2 : 0;
    const int RC = (LVL > SIZE_TINY) ? 6 : cw;   // secondary rightText uses 6x8 font for clear hierarchy
    for (int r = 0; r < ROWS && _top + r < n; r++) {
      int i = _top + r;
      int y = TOP + r * ROW_H;
      label(i, buf, sizeof(buf));
      int avail_px = text_w - x0;
      int max_chars = avail_px / cw;
      int llen = utf8Len(buf);
      rightText(i, right, sizeof(right));
      int rlen = utf8Len(right);
      int rpx = rlen > 0 ? rlen * RC + 4 : 0;
      if (rlen > 0 && llen * cw + rpx > avail_px) {   // too long: the short form, if the screen has one
        char shorter[16];
        rightShort(i, shorter, sizeof(shorter));
        if (shorter[0]) { strcpy(right, shorter); rlen = utf8Len(right); rpx = rlen * RC + 4; }
      }
      if (rlen > 0 && (llen * cw + rpx <= avail_px || (rightFirst() && rpx + 2 * cw <= avail_px))) {
        max_chars = (avail_px - rpx) / cw;
      } else {
        right[0] = 0;   // no room: the label wins
      }
      const uint8_t* ic = icon(i);
      bool selected = i == _sel && listFocused();
      if (selected) {
        d.setColor(UIColor::primary_txt);
        fillPill(d, 0, y, text_w, ROW_H);
        d.setColor(COLOR_BLACK);
      }
      if (ic) drawIcon2(d, 0, y, ic);
      if (drawMarquee(d, x0, y + dy, buf, max_chars, selected ? _sel_since : 0, selected)) scrolling = true;
      if (right[0]) {
        if (LVL > SIZE_TINY) {
          useSize(d, SIZE_TINY);
          d.drawTextRightAlign(text_w - 2, y + (ROW_H - 8) / 2, right);
          useSize(d, LVL);
        } else {
          d.drawTextRightAlign(text_w - 1, y + dy, right);
        }
      }
      d.setColor(UIColor::primary_txt);
    }
    if (n > ROWS) {   // scrollbar
      int track = ROWS * ROW_H;
      int h = track * ROWS / n; if (h < 6) h = 6;
      int y = TOP + (track - h) * _top / (n - ROWS);
      d.fillRect(d.width() - 3, y, 3, h);
    }
    return scrolling ? MARQUEE_STEP_MILLIS : 1000;
  }

  bool wantsAccel() override { return count() > 8; }
  bool handleInput(char c) override {
    if (c == KEY_NEXT) { select(_sel + 1); return true; }
    if (c == KEY_PREV) { select(_sel - 1); return true; }
    if (c == KEY_ENTER) return count() > 0 && onEnter(_sel);
    if (c == KEY_CONTEXT_MENU) return count() > 0 && onContext(_sel);
    return false;
  }
};

// the bottom row of a yes/no screen: both answers side by side, the chosen one inverted (sel < 0: none yet)
static void drawYesNo(DisplayDriver& d, int y, int sel) {
  const char* ans[2] = { T(S_YES), T(S_NO) };
  for (int i = 0; i < 2; i++) {
    int cx = d.width() * (1 + 2 * i) / 4;
    int w = d.getTextWidth(ans[i]) + 8;
    if (i == sel) {
      d.fillRect(cx - w / 2, y, w, LH);
      d.setColor(COLOR_BLACK);
    }
    d.drawTextCentered(cx, y + TEXT_DY, ans[i]);
    d.setColor(UIColor::primary_txt);
  }
}

// A choice side by side, so the joystick works across: left / right (or turning, or up / down on the
// buttons) move between the answers, Enter or joystick up / down answers with the chosen one.
static bool isAcross(char c) { return c == KEY_LEFT || c == KEY_RIGHT || c == KEY_PREV || c == KEY_NEXT; }
static bool isAnswer(char c) { return c == KEY_ENTER || c == KEY_UP || c == KEY_DOWN; }
// the answer a move across picks: left / Prev = yes, right / Next = no. One button sends only Next (a click), so
// there a click flips between the two (from none yet: no first).
static int pickAcross(char c, int sel) {
#if defined(UI_INPUT_BUTTONS) && !UI_HAS_JOYSTICK
  if (c == KEY_NEXT) return sel == 1 ? 0 : 1;
#endif
  return (c == KEY_LEFT || c == KEY_PREV) ? 0 : 1;
}

// Yes/no dialog: the marker starts on no; Enter (joystick up / down) answers with the marked one, Back = no.
// The question names its object ("Delete conversation with Ivan?") and wraps over two lines.
class ConfirmScreen : public UIScreen {
  UITask* _task;
  char _question[96];
  void (*_action)(UITask*);
  int _sel = 1;   // 0 = yes, 1 = no: starts on no, the safe answer
  unsigned long _opened = 0;
public:
  ConfirmScreen(UITask* task) : _task(task), _action(NULL) { _question[0] = 0; }
  void setup(const char* question, void (*action)(UITask*)) {
    StrHelper::strncpy(_question, question, sizeof(_question));
    _action = action;
    _sel = 1;
    _opened = millis();
  }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::primary_txt);
    drawLines(d, 0, 3, _question, 3);
    drawYesNo(d, 3 * LH, _sel);
    return 1000;
  }
  bool handleInput(char c) override {
    if (isAcross(c)) {
      _sel = pickAcross(c, _sel);
      _opened = 0;   // moved on purpose: up / down answer at once from now on
      return true;
    }
    if (isAnswer(c)) {
      // a joystick up / down still held from the screen before (it repeats) does not answer
      if (c != KEY_ENTER && _opened && millis() - _opened < 600) return true;
      _task->pop();
      if (_sel == 0 && _action) _action(_task);
      return true;
    }
    return false;   // Back: no (the stack pops)
  }
};

static ConfirmScreen* confirm_screen;

static void askConfirm(UITask* task, const char* question, void (*action)(UITask*)) {
  confirm_screen->setup(question, action);
  task->push(confirm_screen);
}

// Asked before the first transmit (UI_ASK_ANTENNA): sending into a missing antenna can damage the
// SX1262 PA, and the chip cannot detect it. Turn, press up/down (buttons) or left/right (joystick) to pick
// yes or no; Enter (joystick: also up / down) answers; Back = no (receive only).
class AntennaScreen : public UIScreen {
  UITask* _task;
  int _sel = -1;                    // nothing chosen yet: 0 = yes, 1 = no
  unsigned long _nudge_until = 0;   // Enter before a choice: "Choose" in place of the answers
public:
  AntennaScreen(UITask* task) : _task(task) { }
  void clear() { _sel = -1; _nudge_until = 0; }   // answered elsewhere (the app's 'tx on'): no half-made choice left
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::warning_txt);
    drawLines(d, 0, 3, T(S_ANT_Q), 3);
    d.setColor(UIColor::primary_txt);
    if (_nudge_until && !timeReached(_nudge_until)) {
      d.drawTextCentered(d.width() / 2, 3 * LH + TEXT_DY, T(S_CHOOSE));
      return 300;
    }
    _nudge_until = 0;
    // no answer is preselected: the first turn or button press picks one, and it also shows
    // whether an encoder or two buttons are fitted
    drawYesNo(d, 3 * LH, _sel);
    return 1000;
  }
  bool handleInput(char c) override {
    if (isAcross(c)) {   // joystick: left / right pick, up / down answer
      _sel = pickAcross(c, _sel);
      _nudge_until = 0;
      return true;
    }
    if (isAnswer(c) && _sel < 0) {
      _nudge_until = millis() + 1500;
      return true;
    }
    if (!isAnswer(c) && c != KEY_CANCEL) return false;
    bool fitted = (c != KEY_CANCEL && _sel == 0);   // Back: no, receive only
    _sel = -1;
    _task->answerAntenna(fitted);
    return true;
  }
};

static AntennaScreen* antenna_screen;

// a profile that turns TX on waits for the antenna answer (UITask::answerAntenna applies it then)
static int8_t prof_pending = -1;

static void turnTransmitOn(UITask* task, bool from_profile = false) {
  if (!from_profile) prof_pending = -1;
  if (task->prefs()->ui_ant % 3 == ANT_NEVER) task->answerAntenna(true);
  else {
    antenna_screen->clear();
    task->push(antenna_screen);   // turning it on asks about the antenna again
  }
}

