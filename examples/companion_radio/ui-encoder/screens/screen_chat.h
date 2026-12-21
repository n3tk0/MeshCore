// Part of UITask.cpp, included there in one translation unit: conversations, thread, message actions and info.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- messages: conversations

// pending context for confirm callbacks (dialogs are modal, one at a time)
static uint32_t confirm_seq = 0;

static void deleteConversationOf(UITask* task, uint32_t seq) {
  int idx = task->historyIndexOf(seq);
  if (idx < 0) return;
  UIMsgEntry key = *task->historyAt(idx);
  for (int i = task->historyCount() - 1; i >= 0; i--) {
    if (sameConversation(task->historyAt(i), &key)) task->deleteHistory(i);
  }
}

class ThreadScreen;
static ThreadScreen* thread_screen;

// one row per conversation, newest first: icon (# channel, person, envelope = unread, @ = unread mention), name,
// unread count or age
class ConversationsScreen : public ListScreen {
  uint32_t _conv[UI_MSG_HISTORY];   // seq of the newest message of each conversation
  int _n = 0;

  void rebuild() {
    _n = 0;
    for (int i = 0; i < _task->historyCount(); i++) {
      UIMsgEntry* m = _task->historyAt(i);
      bool seen = false;
      for (int k = 0; k < _n && !seen; k++) {
        UIMsgEntry* o = _task->historyAt(_task->historyIndexOf(_conv[k]));
        if (o && sameConversation(o, m)) seen = true;
      }
      if (!seen) _conv[_n++] = m->seq;
    }
  }
  UIMsgEntry* entry(int i) { return (i >= 0 && i < _n) ? _task->historyAt(_task->historyIndexOf(_conv[i])) : NULL; }
  int unreadIn(const UIMsgEntry* key, bool* mention = NULL) {
    int u = 0;
    if (mention) *mention = false;
    for (int i = 0; i < _task->historyCount(); i++) {
      UIMsgEntry* m = _task->historyAt(i);
      if (m->unread && sameConversation(m, key)) { u++; if (mention && m->mention) *mention = true; }
    }
    return u;
  }
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override {
    int u = _task->unreadCount();
    if (u > 0) snprintf(buf, n, T(S_MSGS_N), u);
    else snprintf(buf, n, "%s", T(S_MSGS));
  }
  int count() override { rebuild(); return _n; }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override {
    UIMsgEntry* m = entry(i);
    if (!m) return NULL;
    bool mention;
    if (unreadIn(m, &mention) > 0) return mention ? icon_at : icon_mail;   // @ = someone named us
    return m->src == MSG_SRC_CHANNEL ? icon_hash : icon_person;
  }
  void label(int i, char* buf, size_t n) override {
    UIMsgEntry* m = entry(i);
    if (m) snprintf(buf, n, "%s", m->from);
    else buf[0] = 0;
  }
  void rightText(int i, char* buf, size_t n) override {
    UIMsgEntry* m = entry(i);
    if (!m) { buf[0] = 0; return; }
    int u = unreadIn(m);
    if (u > 0) snprintf(buf, n, "%d", u);
    else ageOf(buf, n, m->timestamp);
  }
  const char* emptyText() override { return T(S_NO_MSGS); }
  bool onEnter(int i) override;
  bool onContext(int i) override;
public:
  ConversationsScreen(UITask* task) : ListScreen(task) { }
  uint32_t selectedSeq() { UIMsgEntry* m = entry(_sel); return m ? m->seq : 0; }
};

static ConversationsScreen* conversations;

// pop-up on the conversation list
class ConvActionsScreen : public ListScreen {
  uint32_t _seq = 0;
protected:
  void title(char* buf, size_t n) override {
    UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(_seq));
    snprintf(buf, n, "%s", m ? m->from : T(S_MSGS));
  }
  int count() override { return 3; }
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_DEL_CONV, S_DEL_ALL, S_MARK_READ };
    snprintf(buf, n, "%s", T(L[i]));
  }
  bool onEnter(int i) override;
public:
  ConvActionsScreen(UITask* task) : ListScreen(task) { }
  void open(uint32_t seq) { _seq = seq; reset(); }
};

static ConvActionsScreen* conv_actions;

static void doDeleteConv(UITask* task) {
  deleteConversationOf(task, confirm_seq);
  task->haptic(UI_HAPTIC_ACK_MS);
  task->showAlert(T(S_DELETED), 800);
}

static void doDeleteAll(UITask* task) {
  task->clearHistory();
  task->haptic(UI_HAPTIC_ACK_MS);
  task->showAlert(T(S_ALL_DELETED), 800);
}

static void askDeleteConv(UITask* task, uint32_t seq) {
  UIMsgEntry* m = task->historyAt(task->historyIndexOf(seq));
  if (!m) return;
  confirm_seq = seq;
  char q[96];
  snprintf(q, sizeof(q), T(S_DEL_CONV_Q), m->from);
  askConfirm(task, q, doDeleteConv);
}

bool ConvActionsScreen::onEnter(int i) {
  _task->pop();   // close this pop-up
  if (i == 0) askDeleteConv(_task, _seq);
  else if (i == 1) askConfirm(_task, T(S_DEL_ALL_Q), doDeleteAll);
  else {
    _task->markAllRead();
    _task->haptic(UI_HAPTIC_ACK_MS);
    _task->showAlert(T(S_READ), 800);
  }
  return true;
}

bool ConversationsScreen::onContext(int i) {
  uint32_t seq = selectedSeq();
  if (seq == 0) return true;
  conv_actions->open(seq);
  _task->push(conv_actions);
  return true;
}

// ---- one conversation as a chat, oldest first, opened at the newest message. Every message is
// shown in full, wrapped. Turning moves from message to message; one taller than the screen
// scrolls line by line first. The selected message has a bar on its left; my own messages carry
// their delivery icon at the right of their first line. Press = reply, hold = actions.

class MessageActionsScreen;
static MessageActionsScreen* message_actions;
static void openMessageActions(UITask* task, uint32_t seq);

class ThreadScreen : public UIScreen {
  UITask* _task;
  UIMsgEntry _key;                  // copy of a message of the conversation (its identity fields)
  uint32_t _items[UI_MSG_HISTORY];  // seqs, oldest first
  int _n = 0;
  uint32_t _sel_seq = 0;            // selected message
  int _sel = 0;                     // ... its index in _items
  int _first = 0;                   // first line on screen
  unsigned long _opened = 0;

  static const int GUTTER = 4;      // selection bar on the left
  static const int MAX_MSG_LINES = 24;
  struct Line { uint8_t msg, start, len; };
  Line _lines[UI_MSG_HISTORY * MAX_MSG_LINES];
  int _num_lines = 0;
  int _msg_first[UI_MSG_HISTORY], _msg_last[UI_MSG_HISTORY];

  static int level() { return sizeLevel(true); }
  static int rows() { return rowsFor(level()); }
  UIMsgEntry* entry(int i) { return (i >= 0 && i < _n) ? _task->historyAt(_task->historyIndexOf(_items[i])) : NULL; }

  // the conversation's messages and their lines at the current text size
  void rebuild() {
    _n = 0;
    for (int i = _task->historyCount() - 1; i >= 0; i--) {
      UIMsgEntry* m = _task->historyAt(i);
      if (sameConversation(m, &_key)) _items[_n++] = m->seq;
    }
    bool found = false;
    _sel = _n - 1;
    for (int i = 0; i < _n; i++) if (_items[i] == _sel_seq) { _sel = i; found = true; break; }
    if (_sel >= 0) _sel_seq = _items[_sel];
    const UISize& z = UI_SIZES[level()];
    int cols = (ui_width - GUTTER - 4) / z.cw;
    int icon_cols = (8 * z.icon_scale + 2 + z.cw - 1) / z.cw;
    _num_lines = 0;
    for (int i = 0; i < _n; i++) {
      UIMsgEntry* m = entry(i);
      uint8_t starts[MAX_MSG_LINES], lens[MAX_MSG_LINES];
      int w = (m && m->state != MSG_IN) ? cols - icon_cols : cols;   // room for the delivery icon
      int k = m ? ui::wrapLines(m->text, w, starts, lens, MAX_MSG_LINES) : 0;
      if (k == 0) { starts[0] = 0; lens[0] = 0; k = 1; }   // an empty message still takes a row
      _msg_first[i] = _num_lines;
      for (int j = 0; j < k; j++) _lines[_num_lines++] = { (uint8_t)i, starts[j], lens[j] };
      _msg_last[i] = _num_lines - 1;
    }
    clampFirst();
    if (!found && _sel >= 0) reveal(true);
  }
  void clampFirst() {
    int max_first = _num_lines - rows();
    if (_first > max_first) _first = max_first;
    if (_first < 0) _first = 0;
  }
  // after the selection moved: show the whole message if it fits, else its start (down) or end (up)
  void reveal(bool down) {
    if (_sel < 0) return;
    int a = _msg_first[_sel], b = _msg_last[_sel], r = rows();
    if (b - a + 1 > r) _first = down ? a : b - r + 1;
    else if (a < _first) _first = a;
    else if (b >= _first + r) _first = b - r + 1;
    clampFirst();
  }

public:
  ThreadScreen(UITask* task) : _task(task) { memset(&_key, 0, sizeof(_key)); }
  // open the conversation of message 'seq', with 'seq' selected and in view
  // (noinline: GCC copied these 1.4 KB into ConversationsScreen::onEnter as well, which the flash of the L1 cannot spare)
  __attribute__((noinline)) void open(uint32_t seq) {
    UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(seq));
    if (!m) return;
    _key = *m;
    _sel_seq = seq;
    _opened = millis();
    _first = 1 << 14;   // bottom first, then the selected message moves into view
    rebuild();
    reveal(true);
  }
  uint32_t selectedSeq() const { return _sel_seq; }
  bool showing(const UIMsgEntry* m) const { return sameConversation(m, &_key); }

  int render(DisplayDriver& d) override {
    rebuild();
    if (_n == 0) { _task->pop(); return 100; }   // the whole conversation was deleted
    const int ROWS = rows();
    useSize(d, level());

    // title: the conversation, and the age of the selected message on the right
    UIMsgEntry* sel = entry(_sel);
    char buf[200], age[12];
    age[0] = 0;
    if (sel) ageOf(age, sizeof(age), sel->timestamp);
    d.setColor(UIColor::title_txt);
    int right_x = d.width();
    if (age[0]) { d.drawTextRightAlign(right_x, TEXT_DY, age); right_x -= d.getTextWidth(age) + CW; }
    snprintf(buf, sizeof(buf), "%s%s", _key.src == MSG_SRC_CHANNEL ? "#" : "", _key.from);
    bool scrolling = drawMarquee(d, 0, TEXT_DY, buf, right_x / CW, _opened, true);
    drawTitleRule(d);
    d.setColor(UIColor::primary_txt);

    char line[100], filtered[100];
    for (int r = 0; r < ROWS && _first + r < _num_lines; r++) {
      const Line& L = _lines[_first + r];
      UIMsgEntry* m = entry(L.msg);
      if (!m) continue;
      if (m->state == MSG_IN) m->unread = false;   // what is on screen counts as read
      int y = ROW_TOP + r * LH;
      if (L.msg == _sel) d.fillRect(0, y, 2, LH);
      else if (m->state != MSG_IN) {   // mine: a dotted line, 1 px in 2
        for (int yy = y; yy < y + LH; yy++) if (!(yy & 1)) d.fillRect(1, yy, 1, 1);
      }
      if (r > 0 && _first + r == _msg_first[L.msg]) {   // between two messages: a dotted line in a blank pixel row
        int sy = y + UI_SIZES[level()].sep;
        for (int sx = GUTTER; sx < d.width() - 4; sx += 2) d.fillRect(sx, sy, 1, 1);
      }
      utf8Slice(line, sizeof(line), m->text + L.start, 0, L.len);
      d.translateUTF8ToBlocks(filtered, line, sizeof(filtered));
      d.setCursor(GUTTER, y + TEXT_DY);
      d.print(filtered);
      const uint8_t* st = m->state != MSG_IN ? stateIcon(m) : NULL;
      if (st && _first + r == _msg_first[L.msg]) drawIcon2(d, d.width() - 4 - ICON_W, y, st);
    }
    if (_num_lines > ROWS) {   // scrollbar
      int track = ROWS * LH;
      int h = track * ROWS / _num_lines; if (h < 6) h = 6;
      int y = ROW_TOP + (track - h) * _first / (_num_lines - ROWS);
      d.fillRect(d.width() - 3, y, 3, h);
    }
    return scrolling ? MARQUEE_STEP_MILLIS : 1000;
  }

  bool handleInput(char c) override {
    rebuild();
    if (_n == 0) return false;
    if (c == KEY_NEXT) {
      if (_msg_last[_sel] >= _first + rows()) _first++;   // the rest of a long message first
      else if (_sel < _n - 1) { _sel_seq = _items[++_sel]; reveal(true); }
      clampFirst();
      return true;
    }
    if (c == KEY_PREV) {
      if (_msg_first[_sel] < _first) _first--;
      else if (_sel > 0) { _sel_seq = _items[--_sel]; reveal(false); }
      clampFirst();
      return true;
    }
    // joystick: left / right turn the pages of a long message; a short one falls back to Back / reply
    if (c == KEY_RIGHT && _msg_last[_sel] >= _first + rows()) { _first += rows(); clampFirst(); return true; }
    if (c == KEY_LEFT && _msg_first[_sel] < _first) { _first -= rows(); if (_first < 0) _first = 0; clampFirst(); return true; }
    UIMsgEntry* m = entry(_sel);
    if (!m) return false;
    if (c == KEY_ENTER) { replyTo(_task, m); return true; }
    if (c == KEY_CONTEXT_MENU) { openMessageActions(_task, m->seq); return true; }
    return false;
  }
};

// a message sent from inside a conversation: select it, so its delivery icon is in view
static void showSentInThread(UITask* task, uint32_t seq) {
  UIMsgEntry* m = task->historyAt(task->historyIndexOf(seq));
  if (m && task->current() == thread_screen && thread_screen->showing(m)) thread_screen->open(seq);
}

bool ConversationsScreen::onEnter(int i) {
  UIMsgEntry* m = entry(i);
  if (!m) return false;
  thread_screen->open(m->seq);
  _task->push(thread_screen);
  return true;
}

// day and time of a timestamp in the local zone, as two rows for the 10 columns of the large font:
// "Today" or "11.10", and "12:20"; both "" without a clock
static void formatDateTime(char* day, char* hm, size_t n, uint32_t ts, const NodePrefs* p) {
  day[0] = hm[0] = 0;
  if (ts < VALID_EPOCH) return;
  uint32_t local = ui::localTime(ts, p->tz_offset, p->ui_dst);
  snprintf(hm, n, "%02lu:%02lu", (unsigned long)((local / 3600) % 24), (unsigned long)((local / 60) % 60));
  uint32_t now = rtc_clock.getCurrentTime();
  if (now >= VALID_EPOCH && ui::localTime(now, p->tz_offset, p->ui_dst) / 86400 == local / 86400) {
    snprintf(day, n, "%s", T(S_TODAY));
    return;
  }
  int32_t y; uint32_t mo, d;
  ui::civilFromDays((int32_t)(local / 86400), y, mo, d);
  snprintf(day, n, "%02lu.%02lu", (unsigned long)d, (unsigned long)mo);
}

// how a received message travelled: direct route, or flooded over N hops
static void formatRoute(char* buf, size_t n, uint8_t path_len) {
  if (path_len == 0xFF) snprintf(buf, n, "%s", T(S_DIRECT));
  else if ((path_len & 63) == 0) snprintf(buf, n, "%s", T(S_FLOOD));
  else snprintf(buf, n, T(S_HOPS_FMT), path_len & 63);
}

// read-only facts of one message: when, how it came (route, signal) or how its sending went
class MessageInfoScreen : public ListScreen {
  uint32_t _seq = 0;
  char _lines[6][40];
  int _n = 0;
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override {   // whose message: the contact or channel
    UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(_seq));
    snprintf(buf, n, "%s", m ? m->from : T(S_INFO));
  }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
  int render(DisplayDriver& d) override { build(); return ListScreen::render(d); }   // a delivery report may come in
public:
  MessageInfoScreen(UITask* task) : ListScreen(task) { }
  void build() {
    _n = 0;
    UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(_seq));
    if (!m) return;
    formatDateTime(_lines[_n], _lines[_n + 1], 40, m->timestamp, _task->prefs());
    if (_lines[_n][0]) _n += 2;
    if (m->state == MSG_IN) {
      formatRoute(_lines[_n++], 40, m->path_len);
      if (m->rssi != 0) {
        snprintf(_lines[_n++], 40, T(S_SNR_FMT), m->snr4 / 4.0f);
        snprintf(_lines[_n++], 40, T(S_RSSI_FMT), (int)m->rssi);
      }
    } else if (m->state == MSG_OUT_SENT) {
      snprintf(_lines[_n++], 40, "%s", T(S_SENT));
    } else {
      StrId st = m->state == MSG_OUT_ACKED ? S_DELIVERED : m->state == MSG_OUT_FAILED ? S_NOT_DELIVERED : S_WAITING;
      snprintf(_lines[_n++], 40, "%s", T(st));
      snprintf(_lines[_n++], 40, T(S_ATTEMPT_FMT), m->attempt + 1);
    }
  }
  void open(uint32_t seq) { _seq = seq; build(); reset(); }
};

static MessageInfoScreen* message_info;

static void openMessageInfo(UITask* task, uint32_t seq) {
  message_info->open(seq);
  task->push(message_info);
}

#ifdef UI_FILTER
// What the pop-ups ask about, kept for the confirmation that follows.
static uint8_t confirm_key[PUB_KEY_SIZE];
static char confirm_name[32];
static int confirm_slot = 0;

// The sender of a channel message: the text is "name: message". False when there is no such
// prefix or the name is too long for a sender rule. `out` may be NULL (only asks).
static bool senderOf(const UIMsgEntry* m, char* out, size_t cap) {
  const char* sep = strstr(m->text, ": ");
  if (sep == NULL || sep == m->text || (size_t)(sep - m->text) >= FILTER_SENDER_LEN) return false;
  if (sep[-1] == '*' && (size_t)(sep - m->text) + 1 >= FILTER_SENDER_LEN) return false;   // no room for the escape
  if (out != NULL) {
    size_t n = (size_t)(sep - m->text);
    if (n >= cap) n = cap - 1;
    memcpy(out, m->text, n);
    out[n] = '\0';
  }
  return true;
}

// The result of a block / mute: in dry-run the filter only counts, so the alert says that instead.
static void showFilterDone(UITask* task, StrId done) {
  if (the_mesh.filter().dryrun) task->showAlert(T(S_TEST_MODE), 1800);
  else task->showAlert(T(done), 800);
}

static void doMuteSender(UITask* task) {
  if (the_mesh.muteSender(confirm_name)) {
    task->haptic(UI_HAPTIC_ACK_MS);
    showFilterDone(task, S_MUTED);
  } else {
    task->showAlert(T(S_LIST_FULL), 1500);
  }
}

static void doMuteChannel(UITask* task) {
  // the slot may have been reassigned from the phone since the message arrived: it must still carry the
  // channel the message came from (confirm_name)
  ChannelDetails ch;
  if (!the_mesh.getChannel(confirm_slot, ch) || !ch.name[0] || strncmp(ch.name, confirm_name, sizeof(confirm_name) - 1) != 0) {
    task->showAlert(T(S_NO_TARGET), 1500);
    return;
  }
  if (the_mesh.hideChannel(confirm_slot)) {
    task->haptic(UI_HAPTIC_ACK_MS);
    showFilterDone(task, S_MUTED);
  } else {
    task->showAlert(T(S_LIST_FULL), 1500);
  }
}
#endif

// pop-up for one message: reply, send again (when not delivered), delete, delete conversation
class MessageActionsScreen : public ListScreen {
  uint32_t _seq = 0;   // the message acted on, independent of history shifts
  enum { A_REPLY, A_RETRY, A_INFO, A_DEL, A_DEL_CONV, A_MUTE_SND, A_MUTE_CH };
  uint8_t _acts[7];
  int _n = 0;
protected:
  void title(char* buf, size_t n) override {
    UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(_seq));
    snprintf(buf, n, "%s", m ? m->from : T(S_MSGS));
  }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_REPLY, S_RETRY, S_INFO, S_DEL, S_DEL_CONV, S_MUTE_SENDER, S_MUTE_CHANNEL };
    snprintf(buf, n, "%s", T(L[_acts[i]]));
  }
  bool onEnter(int i) override;
public:
  MessageActionsScreen(UITask* task) : ListScreen(task) { }
  void open(uint32_t seq) {
    _seq = seq;
    _n = 0;
    UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(seq));
    _acts[_n++] = A_REPLY;
    if (m && m->state == MSG_OUT_FAILED) _acts[_n++] = A_RETRY;
    _acts[_n++] = A_INFO;
    _acts[_n++] = A_DEL;
    _acts[_n++] = A_DEL_CONV;
#ifdef UI_FILTER
    if (m && m->src == MSG_SRC_CHANNEL && m->state == MSG_IN) {
      if (senderOf(m, NULL, 0)) _acts[_n++] = A_MUTE_SND;
      _acts[_n++] = A_MUTE_CH;
    }
#endif
    reset();
  }
};

static void openMessageActions(UITask* task, uint32_t seq) {
  message_actions->open(seq);
  task->push(message_actions);
}

static void doDeleteOne(UITask* task) {
  int idx = task->historyIndexOf(confirm_seq);
  if (idx < 0) return;   // already gone (pushed out of the history)
  task->deleteHistory(idx);
  task->haptic(UI_HAPTIC_ACK_MS);
  task->showAlert(T(S_DELETED), 800);
}

bool MessageActionsScreen::onEnter(int i) {
  _task->pop();   // close this pop-up
  UIMsgEntry* m = _task->historyAt(_task->historyIndexOf(_seq));
  if (!m) return true;
  switch (_acts[i]) {
    case A_REPLY:
      m->unread = false;
      replyTo(_task, m);
      break;
    case A_RETRY:
      if (_task->resend(_seq)) {
        _task->notify(UIEventType::ack);
        _task->showAlert(T(S_SENT), 1000);
      } else {
        _task->showAlert(failText(S_SEND_FAIL), 1500);
      }
      break;
    case A_INFO:
      openMessageInfo(_task, _seq);
      break;
    case A_DEL:
      confirm_seq = _seq;
      if (_task->prefs()->ui_delconf) doDeleteOne(_task);
      else askConfirm(_task, T(S_DEL_Q), doDeleteOne);
      break;
#ifdef UI_FILTER
    case A_MUTE_SND: {
      if (!senderOf(m, confirm_name, sizeof(confirm_name))) break;
      char q[64];
      snprintf(q, sizeof(q), T(S_MUTE_SENDER_Q_FMT), confirm_name);
      askConfirm(_task, q, doMuteSender);
      break;
    }
    case A_MUTE_CH: {
      {   // the same slot-or-name resolution as findTarget(): never hide whichever channel sits in the slot now
        ComposeTarget ct;
        if (!findTarget(m, ct) || !ct.is_channel) { _task->showAlert(T(S_NO_TARGET), 1500); break; }
        confirm_slot = ct.channel_idx;
        StrHelper::strncpy(confirm_name, ct.name, sizeof(confirm_name));
      }
      char q[64];
      snprintf(q, sizeof(q), T(S_MUTE_CHANNEL_Q_FMT), m->from);
      askConfirm(_task, q, doMuteChannel);
      break;
    }
#endif
    default:
      askDeleteConv(_task, _seq);
      break;
  }
  return true;
}

