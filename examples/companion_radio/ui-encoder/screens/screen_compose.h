// Part of UITask.cpp, included there in one translation unit: recipients, keyboard, compose, learned words, quick replies.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- recipients and sending

struct ComposeTarget {
  bool is_channel;
  uint8_t channel_idx;
  uint8_t pub_key[PUB_KEY_SIZE];
  char name[32];
};

static bool targetForContact(const ContactInfo& c, ComposeTarget& t) {
  memset(&t, 0, sizeof(t));
  if (the_mesh.isContactBlocked(c)) return false;   // blocked: stored but hidden, nobody to write to
  memcpy(t.pub_key, c.id.pub_key, PUB_KEY_SIZE);
  StrHelper::strncpy(t.name, c.name, sizeof(t.name));
  return true;
}

static bool targetForChannel(int idx, ComposeTarget& t) {
  memset(&t, 0, sizeof(t));
#ifdef MAX_GROUP_CHANNELS
  ChannelDetails ch;
  if (!the_mesh.getChannel(idx, ch) || !ch.name[0]) return false;
  t.is_channel = true;
  t.channel_idx = idx;
  StrHelper::strncpy(t.name, ch.name, sizeof(t.name));
  return true;
#else
  return false;
#endif
}

// who to answer for a message in the history: its recorded source, or (older entries) a channel
// or contact with the conversation's name
static bool findTarget(const UIMsgEntry* m, ComposeTarget& t) {
  memset(&t, 0, sizeof(t));
  const char* name = m->from;
  if (m->src == MSG_SRC_CONTACT) {
    ContactInfo* c = the_mesh.lookupContactByPubKey(m->pub_prefix, sizeof(m->pub_prefix));
    return c && targetForContact(*c, t);
  }
#ifdef MAX_GROUP_CHANNELS
  if (m->src == MSG_SRC_CHANNEL) {
    // the slot may have been reassigned from the phone since: it must still carry the same name
    ChannelDetails ch;
    if (the_mesh.getChannel(m->channel_idx, ch) && ch.name[0] &&
        strncmp(ch.name, m->from, sizeof(m->from) - 1) == 0) {
      return targetForChannel(m->channel_idx, t);
    }
    // otherwise fall through to the search by name below
  }
  ChannelDetails ch;
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    if (the_mesh.getChannel(i, ch) && ch.name[0] && strcmp(ch.name, name) == 0) return targetForChannel(i, t);
  }
  if (m->src == MSG_SRC_CHANNEL) return false;   // never answer a channel message privately
#endif
  ContactInfo c;
  // getContactByIdx() counts the reserved anonymous slots, getNumContacts() does not
  for (int i = MAX_ANON_CONTACTS; i < the_mesh.getNumContacts() + MAX_ANON_CONTACTS; i++) {
    if (the_mesh.getContactByIdx(i, c) && c.type != ADV_TYPE_NONE && strcmp(c.name, name) == 0) {
      return targetForContact(c, t);
    }
  }
  return false;
}

// Sends right away; on success the message goes into the history (direct ones wait for an ACK).
static UIMsgEntry* sendNow(UITask* task, const ComposeTarget& t, const char* text) {
  int len = strlen(text);
  if (len <= 0 || !the_mesh.isTxAllowed()) return NULL;
  uint32_t ts = rtc_clock.getCurrentTimeUnique();
  if (t.is_channel) {
#ifdef MAX_GROUP_CHANNELS
    ChannelDetails ch;
    if (the_mesh.getChannel(t.channel_idx, ch) && ch.name[0] && strcmp(ch.name, t.name) == 0 &&
        the_mesh.sendGroupMessage(ts, ch.channel, task->prefs()->node_name, text, len)) {
      return task->addSent(t.name, MSG_SRC_CHANNEL, t.channel_idx, NULL, text, ts, 0, 0);
    }
#endif
    return NULL;
  }
  ContactInfo* c = the_mesh.lookupContactByPubKey(t.pub_key, PUB_KEY_SIZE);
  uint32_t ack = 0, timeout = 0;
  if (!c || the_mesh.sendMessage(*c, ts, 0, text, ack, timeout) == MSG_SEND_FAILED) return NULL;
  if (ack) the_mesh.expectAck(ack, c);
  return task->addSent(t.name, MSG_SRC_CONTACT, 0, t.pub_key, text, ts, ack, timeout);
}

static void closeWriting(UITask* task);
static void showSentInThread(UITask* task, uint32_t seq);

// ---- sending with undo: the message waits SEND_UNDO_MILLIS, Back cancels it

class SendUndoScreen : public UIScreen {
  UITask* _task;
  ComposeTarget _target;
  char _text[MAX_TEXT_LEN + 1];
  unsigned long _started = 0;
  bool _from_compose = false;
public:
  SendUndoScreen(UITask* task) : _task(task) { _text[0] = 0; memset(&_target, 0, sizeof(_target)); }
  void open(const ComposeTarget& t, const char* text, bool from_compose) {
    _target = t;
    StrHelper::strncpy(_text, text, sizeof(_text));
    _from_compose = from_compose;
    _started = millis();
  }
  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::title_txt);
    char buf[48];
    drawIcon2(d, 0, 0, icon_sent);
    snprintf(buf, sizeof(buf), "%s%s", _target.is_channel ? "#" : "", _target.name);
    drawMarquee(d, 18, TEXT_DY, buf, (d.width() - 18) / CW, _started, true);
    d.setColor(UIColor::primary_txt);
    uint8_t starts[2], lens[2];
    int n = ui::wrapLines(_text, d.width() / CW, starts, lens, 2);
    char line[100], filtered[100];
    for (int i = 0; i < n; i++) {
      utf8Slice(line, sizeof(line), _text + starts[i], 0, lens[i]);
      d.translateUTF8ToBlocks(filtered, line, sizeof(filtered));
      d.setCursor(0, LH + i * LH + TEXT_DY);
      d.print(filtered);
    }
    // Back cancels; the bar runs out when the message goes
    int y = 3 * LH;
    drawIcon2(d, 0, y, icon_back);
    d.setCursor(18, y + TEXT_DY);
    d.print(T(S_BACK_CANCEL));
    int x = 18 + d.getTextWidth(T(S_BACK_CANCEL)) + 6;
    unsigned long el = millis() - _started;
    if (el > SEND_UNDO_MILLIS) el = SEND_UNDO_MILLIS;
    int full = d.width() - x;
    if (full > 4) {
      d.drawRect(x, y + 4, full, 8);
      d.fillRect(x + 2, y + 6, (int)((SEND_UNDO_MILLIS - el) * (unsigned long)(full - 4) / SEND_UNDO_MILLIS), 4);
    }
    return 100;
  }
  void poll() override;
  bool handleInput(char c) override {
    if (c == KEY_CANCEL) {
      _task->pop();
      _task->showAlert(T(S_CANCELLED), 800);
      return true;
    }
    return true;   // everything else waits for the send
  }
};

static SendUndoScreen* send_undo;

static void sendWithUndo(UITask* task, const ComposeTarget& t, const char* text, bool from_compose) {
  send_undo->open(t, text, from_compose);
  task->push(send_undo);
}

// ---------------------------------------------------------------- keyboard

#ifndef UI_DRAFTS
  #define UI_DRAFTS 4   // unsent messages kept, each for a different recipient
#endif

static void utf8Upper(char* dest, const char* ch, int bytes) {
  memcpy(dest, ch, bytes);
  dest[bytes] = 0;
  if (bytes == 1 && dest[0] >= 'a' && dest[0] <= 'z') dest[0] -= 32;
  if (bytes == 2) {
    uint16_t cp = ((uint16_t)(dest[0] & 0x1F) << 6) | (dest[1] & 0x3F);
    if (cp >= 0x0430 && cp <= 0x044F) {
      cp -= 0x20;
      dest[0] = 0xC0 | (cp >> 6);
      dest[1] = 0x80 | (cp & 0x3F);
    }
  }
}

static void utf8Lower(char* dest, const char* ch, int bytes) {
  memcpy(dest, ch, bytes);
  dest[bytes] = 0;
  if (bytes == 1 && dest[0] >= 'A' && dest[0] <= 'Z') dest[0] += 32;
  if (bytes == 2) {
    uint16_t cp = ((uint16_t)(dest[0] & 0x1F) << 6) | (dest[1] & 0x3F);
    if (cp >= 0x0410 && cp <= 0x042F) {
      cp += 0x20;
      dest[0] = 0xC0 | (cp >> 6);
      dest[1] = 0x80 | (cp & 0x3F);
    }
  }
}

static bool addHashtagChannel(UITask* task, const char* typed);

// Jog-dial keyboard: turn = move over the keys, press = type, Back = delete, hold = menu.
// While a word is being typed the dictionary suggests its completion; the cursor then sits on the
// suggestion (shown inverted), so a press takes it plus a space. Turning leaves the suggestion and
// lands on its next letter ("letter jump", Settings) or back on the last letter typed.
class ComposeScreen : public UIScreen {
public:
  enum Mode { MODE_SEND, MODE_QUICK, MODE_NAME, MODE_CHANNEL, MODE_PROMPT };
private:
  StrId _prompt_title = S_WRITE;
  void (*_prompt_cb)(UITask*, const char*) = NULL;
  enum Set { SET_BG, SET_EN, SET_SYM };
  enum Special { K_SHIFT = 1, K_SPACE, K_SYM, K_LANG, K_SEND };
  // rows 0-1: the text, row 2: the keys as a strip with the selected key in the middle,
  // row 3: recipient and characters left
  static const int LINE_CHARS = 10, TEXT_LINES = 2, KB_TOP = 32;   // the keyboard is always 2x

  // Two strips instead of one (UI_FOUR_WAY: joystick boards): rows 3 and 4 are strip A and strip B, scrolling
  // sideways together as a grid; the encoder, the Faketec buttons and the one-button boards keep one strip.
  // A: first half of the letters + shift + space; B: the rest + 123, language, send.
  static const int STRIP_MAX = 24;
  int _cx = 0;                   // grid scroll: the middle of the selected key, along its strip
  unsigned long _info_until = 0; // recipient and characters left over the second strip until then
  int _info_len = 0;
  bool _was_two = false;

  UITask* _task;
  WordPredictor _predict;
  ComposeTarget _target;
  char _text[MAX_TEXT_LEN + 1];
  int _len = 0, _max_len = MAX_TEXT_LEN;
  uint8_t _set = SET_BG, _letters = SET_BG;   // _letters: the set the 123 key returns to
  int _sel = 0;
  bool _shift = false;
  char _rest[48];                             // suggested completion of the current word
  bool _has_rest = false;
  bool _on_word = false;                      // the cursor is on the suggestion
  char _prev_word[PREDICT_MAX_WORD * 2 + 1];  // the word before the cursor, for the next-word suggestion
  uint8_t _mode = MODE_SEND;
  int _slot = 0;                              // quick reply being edited
  bool _draft = false;                        // _text is an unsent message for _target
  // unsent messages while the keyboard is used for another one, one per recipient (least recently
  // stashed is dropped when all are taken)
  struct Draft {
    ComposeTarget target;
    char text[MAX_TEXT_LEN + 1];
    uint32_t used;
  };
  Draft _drafts[UI_DRAFTS];
  uint32_t _draft_clock = 0;

  const char* chars() const {
    static const char* const SETS[3] = {
      "абвгдежзийклмнопрстуфхцчшщъьюя.,?!",
      "abcdefghijklmnopqrstuvwxyz.,?!'-",
      "1234567890@#&()/.,?!'\"-+=*:;%_<>",
    };
    return SETS[_set];
  }
  int numChars() const { return utf8Len(chars()); }

  // specials after the characters: shift, space, 123/abc, language, send
  int specialAt(int k) const {
    static const uint8_t LETTERS[] = { K_SHIFT, K_SPACE, K_SYM, K_LANG, K_SEND };
    static const uint8_t SYMBOLS[] = { K_SPACE, K_SYM, K_SEND };
    if (_set == SET_SYM) return k < 3 ? SYMBOLS[k] : 0;
    return k < 5 ? LETTERS[k] : 0;
  }
  int numKeys() const { return numChars() + (_set == SET_SYM ? 3 : 5); }
  // width of key i on the strip, in pixels
  int keyWidth(int i) const {
    int nc = numChars();
    if (i < nc) return CW + 2;
    switch (specialAt(i - nc)) {
      case K_SPACE: return 3 * CW + 2;
      case K_SYM: return 3 * CW + 4;
      case K_LANG: return 2 * CW + 4;
      case K_SEND: return _mode != MODE_SEND ? 2 * CW + 4 : 20;
      default: return 20;   // shift
    }
  }
  int findSpecial(int special) const {
    for (int i = numChars(); i < numKeys(); i++) if (specialAt(i - numChars()) == special) return i;
    return 0;
  }
  bool two() const { return fourWay(); }
  int halfLetters() const { return _set == SET_EN ? 13 : 16; }   // letters on strip A (BG: а-п, EN: a-m)
  // the keys of strip s (0 = A, 1 = B) as indices of the flat key list
  int strip(int s, uint8_t* out) const {
    int nc = numChars(), h = halfLetters(), n = 0;
    if (s == 0) {
      for (int i = 0; i < h; i++) out[n++] = i;
      if (_set != SET_SYM) out[n++] = findSpecial(K_SHIFT);
      out[n++] = findSpecial(K_SPACE);
    } else {
      for (int i = h; i < nc; i++) out[n++] = i;
      out[n++] = findSpecial(K_SYM);
      if (_set != SET_SYM) out[n++] = findSpecial(K_LANG);
      out[n++] = findSpecial(K_SEND);
    }
    return n;
  }
  int stripOf(int key) const {
    int nc = numChars();
    if (key < nc) return key < halfLetters() ? 0 : 1;
    int sp = specialAt(key - nc);
    return (sp == K_SHIFT || sp == K_SPACE) ? 0 : 1;
  }
  int stripWidth(const uint8_t* k, int n) const { int w = 0; for (int j = 0; j < n; j++) w += keyWidth(k[j]); return w; }
  // the middle of the selected key along its strip
  void recenter() {
    uint8_t k[STRIP_MAX];
    int n = strip(stripOf(_sel), k), x = 0;
    for (int j = 0; j < n; j++) {
      if (k[j] == _sel) { _cx = x + keyWidth(_sel) / 2; return; }
      x += keyWidth(k[j]);
    }
  }
  void moveAlong(int dir) {
    uint8_t k[STRIP_MAX];
    int n = strip(stripOf(_sel), k), at = 0;
    for (int j = 0; j < n; j++) if (k[j] == _sel) at = j;
    _sel = k[(at + dir + n) % n];
    recenter();
  }
  // to the key of the other strip that is nearest to the selected one on the screen (the grid is drawn
  // from _cx, and a strip repeats after its width)
  void moveVertical() {
    uint8_t k[STRIP_MAX], o[STRIP_MAX];
    int s = stripOf(_sel), n = strip(s, k), no = strip(1 - s, o);
    int x = 0, sx = 0;
    for (int j = 0; j < n; j++) {
      if (k[j] == _sel) sx = x + keyWidth(_sel) / 2 - _cx;
      x += keyWidth(k[j]);
    }
    int W = stripWidth(o, no), best = 0, best_d = 1 << 20;
    x = 0;
    for (int j = 0; j < no; j++) {
      int w = keyWidth(o[j]);
      for (int m = -1; m <= 2; m++) {
        int d = x + w / 2 + m * W - _cx - sx;
        if (d < 0) d = -d;
        if (d < best_d) { best_d = d; best = j; }
      }
      x += w;
    }
    _sel = o[best];
  }
  // key of a character (either case), -1 if the current set has none
  int keyOf(const char* ch) const {
    int bytes = utf8Skip(ch, 1) - ch;
    if (bytes <= 0 || bytes > 2) return -1;
    char low[4];
    utf8Lower(low, ch, bytes);
    const char* p = chars();
    for (int i = 0; *p; i++) {
      const char* q = utf8Skip(p, 1);
      if (q - p == bytes && memcmp(p, low, bytes) == 0) return i;
      p = q;
    }
    return -1;
  }

  // start of the word before the cursor
  int wordStart() const {
    int i = _len;
    while (i > 0) {
      unsigned char c = _text[i - 1];
      if (c < 0x80 && !isalpha(c)) break;   // space, digit or punctuation ends the word
      i--;
    }
    return i;
  }

  // after every edit: a suggestion, if any, takes the cursor
  void updateSuggestion() {
    int ws = wordStart();
    bool words = _mode != MODE_NAME && _mode != MODE_CHANNEL && _mode != MODE_PROMPT;
    _has_rest = words && ws < _len && _predict.suggest(&_text[ws], _rest, sizeof(_rest)) &&
                _len + (int)strlen(_rest) + 1 <= _max_len;
    if (!_has_rest && words && ws == _len && _len >= 2 && _text[_len - 1] == ' ' && !_shift) {
      // after "word ": the word that followed it last time in a sent message
      int we = _len - 1, wb = we;
      while (wb > 0 && (((unsigned char)_text[wb - 1] >= 0x80) || isalpha((unsigned char)_text[wb - 1]))) wb--;
      if (wb < we && we - wb < (int)sizeof(_prev_word)) {
        memcpy(_prev_word, &_text[wb], we - wb);
        _prev_word[we - wb] = 0;
        _has_rest = _predict.suggestNext(_prev_word, _rest, sizeof(_rest)) && _len + (int)strlen(_rest) + 1 <= _max_len;
      }
    }
    _on_word = fourWay() ? false   // four ways: Up from strip A steps onto the suggestion
                         : _has_rest;
  }

  void autoShift() {   // capital letter at the start and after . ! ?
    if (_mode == MODE_NAME || _mode == MODE_CHANNEL || _mode == MODE_PROMPT) { _shift = false; return; }
    if (_len == 0) { _shift = true; return; }
    if (_text[_len - 1] == ' ') {
      int i = _len - 1;
      while (i > 0 && _text[i - 1] == ' ') i--;
      _shift = i > 0 && strchr(".!?", _text[i - 1]) != NULL;
    } else {
      _shift = false;
    }
  }

  bool append(const char* s) {
    int n = strlen(s);
    if (_len + n > _max_len) {
      _task->haptic(UI_HAPTIC_LONG_MS / 3);   // full
      return false;
    }
    memcpy(&_text[_len], s, n + 1);
    _len += n;
    return true;
  }

  void learnLastWord() {
    if (_mode == MODE_CHANNEL) return;   // a channel name is no word to suggest in messages
    int ws = wordStart();
    if (ws < _len) _predict.learn(&_text[ws]);
  }

  void backspace() {
    if (_len == 0) return;
    do { _len--; } while (_len > 0 && ((unsigned char)_text[_len] & 0xC0) == 0x80);
    _text[_len] = 0;
    autoShift();
  }

  void acceptSuggestion() {
    append(_rest);
    learnLastWord();
    append(" ");
    autoShift();
    _task->haptic(UI_HAPTIC_ACK_MS);
  }

  // turning off the suggestion: onto its next letter, or back to the key last typed
  void leaveSuggestion() {
    _on_word = false;
    if (_task->prefs()->ui_skip == 0) {
      int k = keyOf(_rest);
      if (k >= 0) { _sel = k; if (two()) recenter(); }
    }
  }

  void press() {
    int nc = numChars();
    if (_sel < nc) {
      const char* p = utf8Skip(chars(), _sel);
      int bytes = utf8Skip(p, 1) - p;
      char ch[4];
      if (_shift) utf8Upper(ch, p, bytes);
      else { memcpy(ch, p, bytes); ch[bytes] = 0; }
      if (append(ch)) {
        if (_set != SET_SYM) _shift = false;
        if (bytes == 1 && strchr(".!?", ch[0])) _shift = false;   // takes effect after the space
      }
      return;
    }
    switch (specialAt(_sel - nc)) {
      case K_SHIFT: _shift = !_shift; break;
      case K_SPACE:
        learnLastWord();
        if (append(" ")) autoShift();
        break;
      case K_SYM:
        _set = (_set == SET_SYM) ? (int)_letters : (int)SET_SYM;
        _sel = findSpecial(K_SYM);
        recenter();
        break;
      case K_LANG:
        _set = _letters = (_set == SET_BG) ? SET_EN : SET_BG;
        _sel = findSpecial(K_LANG);
        recenter();
        break;
      case K_SEND:
        finish();
        break;
    }
  }

  void drawKey(DisplayDriver& d, int i, int x, int y) {
    int w = keyWidth(i);
    bool sel = i == _sel;
    d.setColor(UIColor::primary_txt);
    if (sel && !_on_word) { d.fillRect(x, y, w, LH); d.setColor(COLOR_BLACK); }
    else if (sel) d.drawRect(x, y, w, LH);   // the cursor is on the suggestion: key outlined
    int nc = numChars();
    if (i < nc) {
      const char* p = utf8Skip(chars(), i);
      int bytes = utf8Skip(p, 1) - p;
      char ch[4];
      if (_shift && _set != SET_SYM) utf8Upper(ch, p, bytes);
      else { memcpy(ch, p, bytes); ch[bytes] = 0; }
      d.setCursor(x + 2, y + TEXT_DY);
      d.print(ch);
    } else {
      switch (specialAt(i - nc)) {
        case K_SHIFT: drawIcon2(d, x + 2, y, _shift ? icon_shift : icon_shift_o); break;
        case K_SPACE:
          d.fillRect(x + 4, y + 11, w - 8, 2);
          d.fillRect(x + 4, y + 6, 2, 5);
          d.fillRect(x + w - 6, y + 6, 2, 5);
          break;
        case K_SYM:
          d.setCursor(x + 3, y + TEXT_DY);
          d.print(_set != SET_SYM ? "123" : (_letters == SET_BG ? "абв" : "abc"));
          break;
        case K_LANG:
          d.setCursor(x + 2, y + TEXT_DY);
          d.print(_set == SET_BG ? "EN" : "БГ");
          break;
        case K_SEND:
          if (_mode != MODE_SEND) { d.setCursor(x + 2, y + TEXT_DY); d.print("OK"); }
          else drawIcon2(d, x + 2, y, icon_mail);
          break;
      }
    }
    d.setColor(UIColor::primary_txt);
  }

  // the key strip: the selected key centered, its neighbours (wrapping around) as far as they fit
  void renderKeys(DisplayDriver& d) {
    int n = numKeys();
    int w = keyWidth(_sel);
    int x = (d.width() - w) / 2;
    drawKey(d, _sel, x, KB_TOP);
    int left = x, right = x + w;
    for (int k = 1; k < n; k++) {   // to the left
      int i = (_sel - k + n) % n;
      int kw = keyWidth(i);
      if (left - kw < 0) break;
      left -= kw;
      drawKey(d, i, left, KB_TOP);
    }
    for (int k = 1; k < n; k++) {   // to the right
      int i = (_sel + k) % n;
      int kw = keyWidth(i);
      if (right + kw > d.width()) break;
      drawKey(d, i, right, KB_TOP);
      right += kw;
    }
  }

  // both strips, each key where it is along its strip, shifted so the selected key is in the middle
  void renderGrid(DisplayDriver& d, bool info) {
    for (int s = 0; s < 2; s++) {
      if (info && s == 1) break;   // the second row shows the recipient for a moment
      uint8_t k[STRIP_MAX];
      int n = strip(s, k), W = stripWidth(k, n), x = 0;
      for (int j = 0; j < n; j++) {
        int w = keyWidth(k[j]);
        for (int m = -1; m <= 2; m++) {
          int dx = d.width() / 2 + x + m * W - _cx - 0;
          if (dx >= 0 && dx + w <= d.width()) drawKey(d, k[j], dx, KB_TOP + s * LH);
        }
        x += w;
      }
    }
  }

  void renderText(DisplayDriver& d) {
    int tlen = utf8Len(_text);
    int glen = _has_rest ? utf8Len(_rest) : 0;
    int cursor_line = (tlen + glen) / LINE_CHARS;
    int first = cursor_line - (TEXT_LINES - 1);
    if (first < 0) first = 0;
    char part[100];
    for (int r = 0; r < TEXT_LINES; r++) {
      int a = (first + r) * LINE_CHARS, b = a + LINE_CHARS;
      int y = r * LH;
      if (a < tlen) {
        utf8Slice(part, sizeof(part), _text, a, (b < tlen ? b : tlen) - a);
        d.setCursor(0, y + TEXT_DY);
        d.print(part);
      }
      int ga = a > tlen ? a : tlen, gb = b < tlen + glen ? b : tlen + glen;
      if (gb > ga) {   // suggestion: inverted while the cursor is on it, underlined otherwise
        utf8Slice(part, sizeof(part), _rest, ga - tlen, gb - ga);
        int x = (ga - a) * CW;
        if (_on_word) {
          d.fillRect(x, y, (gb - ga) * CW, LH);
          d.setColor(COLOR_BLACK);
        } else {
          for (int u = x; u < x + (gb - ga) * CW; u += 2) d.fillRect(u, y + LH - 1, 1, 1);
        }
        d.setCursor(x, y + TEXT_DY);
        d.print(part);
        d.setColor(UIColor::primary_txt);
      }
      if (tlen >= a && tlen < b && glen == 0) d.fillRect((tlen - a) * CW, y, 2, LH);   // cursor
    }
  }

public:
  ComposeScreen(UITask* task) : _task(task) {
    _text[0] = 0;
    memset(&_target, 0, sizeof(_target));
    memset(_drafts, 0, sizeof(_drafts));
  }

  static bool sameTarget(const ComposeTarget& a, const ComposeTarget& b) {
    return a.is_channel == b.is_channel &&
           (a.is_channel ? a.channel_idx == b.channel_idx : memcmp(a.pub_key, b.pub_key, PUB_KEY_SIZE) == 0);
  }

  Draft* findDraft(const ComposeTarget& t) {
    for (int i = 0; i < UI_DRAFTS; i++) {
      if (_drafts[i].text[0] && sameTarget(_drafts[i].target, t)) return &_drafts[i];
    }
    return NULL;
  }

  // keep an unsent message aside, in its recipient's slot, a free one, or the oldest
  void stashDraft() {
    if (!_draft || _mode != MODE_SEND || _len == 0) return;
    Draft* d = findDraft(_target);
    for (int i = 0; !d && i < UI_DRAFTS; i++) if (!_drafts[i].text[0]) d = &_drafts[i];
    if (!d) {
      d = &_drafts[0];
      for (int i = 1; i < UI_DRAFTS; i++) if (_drafts[i].used < d->used) d = &_drafts[i];
    }
    memcpy(d->text, _text, _len + 1);
    d->target = _target;
    d->used = ++_draft_clock;
  }

  // write to t; 'prefill' (a quick reply to finish) replaces the text, otherwise an unsent draft
  // to the same recipient is kept
  void openSend(const ComposeTarget& t, const char* prefill) {
    bool same = _draft && _mode == MODE_SEND && sameTarget(t, _target);
    if (!same) stashDraft();
    _target = t;
    _mode = MODE_SEND;
    _max_len = MAX_TEXT_LEN;
    if (_target.is_channel) _max_len -= strlen(_task->prefs()->node_name) + 2;   // "<name>: " is prepended
    if (_max_len > MAX_TEXT_LEN || _max_len < 0) _max_len = MAX_TEXT_LEN;
    if (prefill) {
      setText(prefill);
    } else if (!same) {
      Draft* d = findDraft(t);
      setText(d ? d->text : "");
      if (d) d->text[0] = 0;   // the draft is back in the editor
    }
    _draft = true;
    start();
  }

  void openEdit(int slot) {
    stashDraft();
    _mode = MODE_QUICK;
    _draft = false;
    _slot = slot;
    _max_len = UI_QUICK_LEN - 1;
    setText(_task->quickReply(slot));
    start();
  }

  void openName() {
    stashDraft();
    _mode = MODE_NAME;
    _draft = false;
    _max_len = sizeof(_task->prefs()->node_name) - 1;
    setText(_task->prefs()->node_name);
    start();
  }

  // a hashtag channel: its name in Latin letters, digits and '-' (the key is derived from it)
  void openChannel() {
    stashDraft();
    _mode = MODE_CHANNEL;
    _draft = false;
    _max_len = 31;   // "#" + 30 letters fit the 32-byte channel name
    setText("#");
    start();
  }

  // generic Latin prompt (repeater password, CLI command)
  void openPrompt(StrId title, void (*cb)(UITask*, const char*), int max_len = 48) {
    stashDraft();
    _mode = MODE_PROMPT;
    _draft = false;
    _prompt_title = title;
    _prompt_cb = cb;
    _max_len = max_len < MAX_TEXT_LEN ? max_len : MAX_TEXT_LEN;
    setText("");
    start();
  }

  void start() {
    while (_len > _max_len) backspace();
    _set = _letters = (_task->prefs()->ui_lang % LANG_COUNT) == 0 && _mode != MODE_CHANNEL && _mode != MODE_PROMPT ? SET_BG : SET_EN;
    _sel = 0;
    _was_two = two();
    _info_until = millis() + 2000;
    _info_len = _len;
    recenter();
    autoShift();
    if (_len > 0 && _text[_len - 1] != ' ') _shift = false;
    updateSuggestion();
  }

  void setText(const char* s) {
    StrHelper::strncpy(_text, s, sizeof(_text));
    _len = strlen(_text);
  }

  void clear() { _len = 0; _text[0] = 0; autoShift(); updateSuggestion(); }
  bool isEmpty() const { return _len == 0; }
  uint8_t mode() const { return _mode; }
  void sent();   // the message went out
  WordPredictor& predictor() { return _predict; }
  void finish();

  int render(DisplayDriver& d) override {
    big(d);
    d.setColor(UIColor::primary_txt);
    renderText(d);
    bool grid = two(), info = true;
    if (grid != _was_two) { _was_two = grid; _sel = 0; if (grid) recenter(); }   // the input switched over
    if (grid) {
      // recipient and characters left: for a moment on open, then only with less than 20 left
      int room = (_max_len - _len) / (_set == SET_BG ? 2 : 1);
      if (_len != _info_len) { _info_len = _len; if (room < 20) _info_until = millis() + 1500; }
      info = !timeReached(_info_until);
      renderGrid(d, info);
    } else {
      renderKeys(d);
    }
    if (!info) return 5000;

    d.setColor(UIColor::title_txt);
    char left[8];
    // room left in letters of the current layout (a Cyrillic letter takes 2 bytes)
    snprintf(left, sizeof(left), "%d", (_max_len - _len) / (_set == SET_BG ? 2 : 1));
    int lw = d.getTextWidth(left);
    char title[40];
    if (_mode == MODE_QUICK) snprintf(title, sizeof(title), T(S_QUICK_N_FMT), _slot + 1);
    else if (_mode == MODE_NAME) snprintf(title, sizeof(title), "%s", T(S_NAME_TITLE));
    else if (_mode == MODE_CHANNEL) snprintf(title, sizeof(title), "%s", T(S_CH_TITLE));
    else if (_mode == MODE_PROMPT) snprintf(title, sizeof(title), "%s", T(_prompt_title));
    else snprintf(title, sizeof(title), "%s%s", _target.is_channel ? "#" : "", _target.name);
    int y = 3 * LH;
    for (int x = 0; x < d.width(); x += 2) d.fillRect(x, y, 1, 1);   // dotted rule over the bottom row
    drawMarquee(d, 0, y + TEXT_DY, title, (d.width() - lw - 4) / CW, 0, false);
    d.drawTextRightAlign(d.width(), y + TEXT_DY, left);
    d.setColor(UIColor::primary_txt);
    return grid ? 200 : 5000;
  }

  bool hasText() const { return _len > 0; }
  bool twoStrips() const { return two(); }

  bool wantsAccel() override { return true; }
  bool handleInput(char c) override {
    int n = numKeys();
    if (two() && (c == KEY_LEFT || c == KEY_RIGHT || c == KEY_NEXT || c == KEY_PREV || c == KEY_UP || c == KEY_DOWN)) {
      if (_on_word) {   // off the suggestion first
        if (c != KEY_UP) _on_word = false;   // Up stays on it
        return true;
      }
      if (c == KEY_LEFT || c == KEY_PREV) moveAlong(-1);
      else if (c == KEY_RIGHT || c == KEY_NEXT) moveAlong(1);
      else if (c == KEY_UP && stripOf(_sel) == 0 && _has_rest) _on_word = true;
      else moveVertical();   // up / down: the other strip, same place
      return true;
    }
    if (c == KEY_NEXT || c == KEY_PREV) {
      if (_on_word) { leaveSuggestion(); return true; }
      _sel = (c == KEY_NEXT) ? (_sel + 1) % n : (_sel + n - 1) % n;
      return true;
    }
    if (c == KEY_ENTER) {
      if (_on_word) acceptSuggestion();
      else press();
      updateSuggestion();
      return true;
    }
    if (c == KEY_CANCEL) {
      if (_len == 0) return false;   // empty: leave
      if (_mode == MODE_CHANNEL && _len == 1) { setText(""); return false; }   // only the "#": leave
      backspace();
      updateSuggestion();
      return true;
    }
    if (c == KEY_CONTEXT_MENU) return openComposeMenu();
    return false;
  }
  bool openComposeMenu();
};

static ComposeScreen* compose_screen;

#ifdef UI_FOUR_WAY
static void doLeaveKeyboard(UITask* task) { if (task->current() == compose_screen) task->pop(); }
#endif
// four ways: holding Back on the keyboard leaves it (asks first when there is text; the draft is kept)
static bool keyboardLeave(UITask* task) {
#ifdef UI_FOUR_WAY
  if (!fourWay() || task->current() != compose_screen) return false;
  if (compose_screen->hasText()) {
    char q[40];
    snprintf(q, sizeof(q), "%s?", T(S_DISCARD));
    askConfirm(task, q, doLeaveKeyboard);
  } else {
    task->pop();
  }
  return true;
#else
  return false;
#endif
}

// ---- learned words: names and words the dictionary lacks, from sent messages, in /ui_words

#define WORDS_FILE "/ui_words"
#define WORDS_FILE_MAX (PREDICT_USER_WORDS * (PREDICT_MAX_WORD + 1))

// ... and which word followed which in sent messages (next-word suggestion), in /ui_pairs
#define PAIRS_FILE "/ui_pairs"
#define PAIRS_FILE_MAX (PREDICT_PAIRS * (PREDICT_PAIR_WORD + 3))

static void loadLearnedWords() {
  int max = WORDS_FILE_MAX > PAIRS_FILE_MAX ? WORDS_FILE_MAX : PAIRS_FILE_MAX;
  uint8_t* buf = (uint8_t*)malloc(max);
  if (!buf) return;
  int n = the_mesh.loadUIFile(WORDS_FILE, buf, WORDS_FILE_MAX);
  if (n > 0) compose_screen->predictor().importUser(buf, n);
  n = the_mesh.loadUIFile(PAIRS_FILE, buf, PAIRS_FILE_MAX);
  if (n > 0) compose_screen->predictor().importPairs(buf, n);
  free(buf);
}

static bool saveLearnedWords() {
  WordPredictor& p = compose_screen->predictor();
  if (!p.userDirty() && !p.pairsDirty()) return true;
  int max = WORDS_FILE_MAX > PAIRS_FILE_MAX ? WORDS_FILE_MAX : PAIRS_FILE_MAX;
  uint8_t* buf = (uint8_t*)malloc(max);
  if (!buf) return false;
  bool ok = true;
  if (p.userDirty()) {
    int n = p.exportUser(buf, WORDS_FILE_MAX);
    if (the_mesh.saveUIFile(WORDS_FILE, buf, n)) p.markUserSaved();   // a failed write is tried again with the next history save
    else ok = false;
  }
  if (p.pairsDirty()) {
    int n = p.exportPairs(buf, PAIRS_FILE_MAX);
    if (the_mesh.saveUIFile(PAIRS_FILE, buf, n)) p.markPairsSaved();
    else ok = false;
  }
  free(buf);
  return ok;
}

void ComposeScreen::sent() {
  learnLastWord();
  _predict.learnText(_text);   // written to flash with the history (saveHistory), not per message
  clear();
  _draft = false;
}

void SendUndoScreen::poll() {
  if (!timeReached(_started + SEND_UNDO_MILLIS)) return;
  _task->pop();   // this screen
  UIMsgEntry* sent = sendNow(_task, _target, _text);
  if (sent) {
    if (_from_compose) compose_screen->sent();
    closeWriting(_task);
    showSentInThread(_task, sent->seq);
    _task->notify(UIEventType::ack);
    _task->showAlert(T(S_SENT), 1000);
  } else {
    _task->showAlert(failText(S_SEND_FAIL), 1500);
  }
}

static void doAdvertAll(UITask* task) {
  if (the_mesh.advert(true)) {
    task->notify(UIEventType::ack);
    task->showAlert(T(S_ADV_SENT), 1000);
  } else {
    task->showAlert(failText(S_ADV_FAIL), 1000);
  }
}

void ComposeScreen::finish() {
  while (_len > 0 && _text[_len - 1] == ' ') _text[--_len] = 0;   // trailing spaces of accepted words
  if (_mode == MODE_QUICK) {   // quick reply: saved at once (an empty one removes it)
    if (_task->setQuickReply(_slot, _text)) {
      if (_task->current() == this) _task->pop();
      _task->haptic(UI_HAPTIC_ACK_MS);
      _task->showAlert(T(S_SAVED), 800);
    } else {
      _task->showAlert(T(S_SAVE_FAIL), 1500);
    }
    return;
  }
  if (_mode == MODE_CHANNEL) {
    if (_len == 0) return;
    if (addHashtagChannel(_task, _text)) {
      if (_task->current() == this) _task->pop();
      clear();
    }
    return;
  }
  if (_mode == MODE_PROMPT) {
    void (*cb)(UITask*, const char*) = _prompt_cb;
    char copy[MAX_TEXT_LEN + 1];
    memcpy(copy, _text, _len + 1);
    if (_task->current() == this) _task->pop();
    clear();
    if (cb) cb(_task, copy);
    return;
  }
  if (_mode == MODE_NAME) {
    if (_len == 0) return;
    StrHelper::strncpy(_task->prefs()->node_name, _text, sizeof(_task->prefs()->node_name));
    the_mesh.savePrefs();
    if (_task->current() == this) _task->pop();
    _task->haptic(UI_HAPTIC_ACK_MS);
    // others learn the new name from an advert; Bluetooth keeps the old one until a restart
    _task->showAlert(T(S_NAME_SAVED), 2000);
    if (the_mesh.isTxAllowed()) askConfirm(_task, T(S_NAME_ADV_Q), doAdvertAll);
    return;
  }
  if (_len == 0) return;
  sendWithUndo(_task, _target, _text, true);
}

// hold on the keyboard: send / clear / discard
class ComposeMenuScreen : public ListScreen {
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_MENU)); }
  int count() override { return 3; }
  void label(int i, char* buf, size_t n) override {
    snprintf(buf, n, "%s", T(i == 0 && compose_screen->mode() != ComposeScreen::MODE_SEND ? S_SAVE : (StrId)(S_SEND + i)));
  }
  bool onEnter(int i) override {
    _task->pop();   // close this pop-up
    if (i == 0) {
      compose_screen->finish();
    } else {
      bool editing = compose_screen->mode() != ComposeScreen::MODE_SEND;
      if (i == 1 || !editing) compose_screen->clear();   // discarding an edit keeps the saved text
      if (i == 2 && _task->current() == compose_screen) _task->pop();
      _task->haptic(UI_HAPTIC_ACK_MS);
    }
    return true;
  }
public:
  ComposeMenuScreen(UITask* task) : ListScreen(task) { }
};

static ComposeMenuScreen* compose_menu;

bool ComposeScreen::openComposeMenu() {
  compose_menu->reset();
  _task->push(compose_menu);
  return true;
}

// ---- what to send: "Write..." first, then the quick replies. Press a quick reply = send it (with
// undo), hold = finish it on the keyboard first.

class ReplyPickScreen : public ListScreen {
  ComposeTarget _target;
  uint8_t _slots[UI_QUICK_COUNT];
  int _n = 0;
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s%s", _target.is_channel ? "#" : "", _target.name); }
  int count() override { return 1 + _n; }
  void label(int i, char* buf, size_t n) override {
    if (i == 0) snprintf(buf, n, "%s", T(S_WRITE));
    else snprintf(buf, n, "%s", _task->quickReply(_slots[i - 1]));
  }
  bool onEnter(int i) override {
    if (i == 0) {
      compose_screen->openSend(_target, NULL);
      _task->push(compose_screen);
    } else {
      sendWithUndo(_task, _target, _task->quickReply(_slots[i - 1]), false);
    }
    return true;
  }
  bool onContext(int i) override {
    compose_screen->openSend(_target, i == 0 ? NULL : _task->quickReply(_slots[i - 1]));
    _task->push(compose_screen);
    return true;
  }
public:
  ReplyPickScreen(UITask* task) : ListScreen(task) { memset(&_target, 0, sizeof(_target)); }
  void open(const ComposeTarget& t) {
    _target = t;
    _n = 0;
    for (int i = 0; i < UI_QUICK_COUNT; i++) if (_task->quickReply(i)[0]) _slots[_n++] = i;
    reset();
  }
};

static ReplyPickScreen* reply_pick;

static void openReplyPick(UITask* task, const ComposeTarget& t) {
  reply_pick->open(t);
  task->push(reply_pick);
}

static void replyTo(UITask* task, const UIMsgEntry* m) {
  ComposeTarget t;
  if (!findTarget(m, t)) {
    task->showAlert(T(S_NO_TARGET), 1200);
    return;
  }
  openReplyPick(task, t);
}

// back out of the writing screens after a message went out
static void closeWriting(UITask* task) {
  for (int guard = 0; guard < 8; guard++) {
    UIScreen* s = task->current();
    if (s != compose_screen && s != compose_menu && s != reply_pick && s != send_undo) break;
    task->pop();
  }
}

