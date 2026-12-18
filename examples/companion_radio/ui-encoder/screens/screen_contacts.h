// Part of UITask.cpp, included there in one translation unit: contacts, channels, blocked.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- contacts and channels

static const char* contactTypeName(uint8_t type) {
  switch (type) {
    case ADV_TYPE_REPEATER: return T(S_TYPE_RPT);
    case ADV_TYPE_ROOM: return T(S_TYPE_ROOM);
    case ADV_TYPE_SENSOR: return T(S_TYPE_SENSOR);
    default: return T(S_TYPE_CHAT);
  }
}

// read-only details of one contact
class ContactInfoScreen : public ListScreen {
  uint8_t _prefix[6];
  char _lines[7][40];
  int _n = 0;
  char _name[32];
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _name); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
public:
  ContactInfoScreen(UITask* task) : ListScreen(task) { _name[0] = 0; }
  void open(const uint8_t* pub_key) {
    memcpy(_prefix, pub_key, sizeof(_prefix));
    _n = 0;
    ContactInfo* c = the_mesh.lookupContactByPubKey(_prefix, sizeof(_prefix));
    if (!c) return;
    StrHelper::strncpy(_name, c->name, sizeof(_name));
    snprintf(_lines[_n++], 40, "%s", contactTypeName(c->type));
    if (c->out_path_len == OUT_PATH_UNKNOWN) snprintf(_lines[_n++], 40, "%s", T(S_FLOOD));
    else if ((c->out_path_len & 63) == 0) snprintf(_lines[_n++], 40, "%s", T(S_DIRECT));
    else snprintf(_lines[_n++], 40, T(S_HOPS_FMT), c->out_path_len & 63);
    char age[12];
    ageOf(age, sizeof(age), c->lastmod);
    if (age[0]) snprintf(_lines[_n++], 40, T(S_HEARD_AGO_FMT), age);
    char hex[16];
    snprintf(hex, sizeof(hex), "%02X%02X%02X%02X", c->id.pub_key[0], c->id.pub_key[1], c->id.pub_key[2], c->id.pub_key[3]);
    snprintf(_lines[_n++], 40, T(S_ID_FMT), hex);
    if (c->gps_lat != 0 || c->gps_lon != 0) {
      snprintf(_lines[_n++], 40, "%.4f", c->gps_lat / 1000000.0);
      snprintf(_lines[_n++], 40, "%.4f", c->gps_lon / 1000000.0);
    }
    reset();
  }
};

static ContactInfoScreen* contact_info;

static void traceContact(UITask* task, const ContactInfo& c);

static void refreshContactsScreen(const uint8_t* keep_prefix = NULL);

#ifdef UI_FILTER
static void doBlockContact(UITask* task) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(confirm_key, PUB_KEY_SIZE);
  if (c == NULL) { task->showAlert(T(S_NO_TARGET), 1200); return; }
  switch (the_mesh.blockContact(*c)) {
    case CBlockResult::ADDED:
    case CBlockResult::ALREADY:
      task->haptic(UI_HAPTIC_ACK_MS);
      showFilterDone(task, S_BLOCKED_DONE);
      refreshContactsScreen();   // the contact is hidden now: no empty row left in the list
      break;
    case CBlockResult::SAVE_FAILED:
      task->showAlert(T(S_SAVE_FAIL), 1500);
      break;
    default:   // full: nothing was changed, the contact is still there
      task->showAlert(T(S_LIST_FULL), 1500);
      break;
  }
}
#endif

// pop-up on a contact: write, trace, details, favourite, reset path, block
class ContactActionsScreen : public ListScreen {
  uint8_t _key[PUB_KEY_SIZE];
  char _name[32];
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _name); }
#ifdef UI_FILTER
  int count() override { return 6; }
#else
  int count() override { return 5; }
#endif
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_WRITE, S_TRACE, S_INFO, S_FAV_NO, S_RESET_PATH, S_BLOCK };
    if (i == 3) {
      ContactInfo* c = the_mesh.lookupContactByPubKey(_key, PUB_KEY_SIZE);
      snprintf(buf, n, "%s", T(c && c->isFav() ? S_FAV_YES : S_FAV_NO));
    } else {
      snprintf(buf, n, "%s", T(L[i]));
    }
  }
  bool onEnter(int i) override {
    _task->pop();
    ContactInfo* c = the_mesh.lookupContactByPubKey(_key, PUB_KEY_SIZE);
    if (!c) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
    if (i == 0) {
      ComposeTarget t;
      targetForContact(*c, t);
      openReplyPick(_task, t);
    } else if (i == 1) {
      traceContact(_task, *c);
    } else if (i == 2) {
      contact_info->open(c->id.pub_key);
      _task->push(contact_info);
    } else if (i == 3) {   // favourite on / off: the app shows it too (flags bit 0)
      bool fav = !c->isFav();
      the_mesh.setContactFav(*c, fav);
      _task->haptic(UI_HAPTIC_ACK_MS);
      _task->showAlert(T(fav ? S_FAV_YES : S_FAV_NO), 1000);
      refreshContactsScreen(_key);   // it moves to or from the top
    } else if (i == 4) {
      the_mesh.resetContactPath(*c);
      _task->haptic(UI_HAPTIC_ACK_MS);
      _task->showAlert(T(S_PATH_RESET), 1000);
#ifdef UI_FILTER
    } else {
      memcpy(confirm_key, c->id.pub_key, PUB_KEY_SIZE);
      char q[64];
      snprintf(q, sizeof(q), T(S_BLOCK_Q_FMT), c->name);
      askConfirm(_task, q, doBlockContact);
#endif
    }
    return true;
  }
public:
  ContactActionsScreen(UITask* task) : ListScreen(task) { _name[0] = 0; }
  void open(const ContactInfo& c) {
    memcpy(_key, c.id.pub_key, PUB_KEY_SIZE);
    StrHelper::strncpy(_name, c.name, sizeof(_name));
    reset();
  }
};

static ContactActionsScreen* contact_actions;

// Contacts: chat and room contacts by name or by last heard. Sorted by name it has a row of first
// letters on top: turn left from the first entry to reach it, press to pick a letter, press again
// to jump to the first name with that letter. Press = write, hold = more.
class ContactsScreen : public ListScreen {
  struct Entry { uint8_t pub_prefix[6]; uint32_t lastmod; char key[14]; bool fav; };   // by key: the table can change while open
  struct Group { char label[3]; uint16_t first; };   // label "\x01" = the favourites, drawn as a star
  int _num_favs = 0;
  enum { BAR_OFF, BAR_FOCUS, BAR_ACTIVE };
  Entry* _contacts;
  int _num_contacts = 0;
  Group _groups[64];   // favourites, A..Z, А..Я, '*'
  int _num_groups = 0;
  uint8_t _bar = BAR_OFF;
  int _bar_sel = 0;

  bool byName() const { return _task->prefs()->ui_csort == 0; }

  // upper-case UTF-8 copy of the start of a name, used for sorting and the letter row
  static void foldName(const char* name, char* key, int key_size) {
    const uint8_t* p = (const uint8_t*)name;
    int j = 0;
    while (*p && j < key_size - 2) {
      if (*p >= 'a' && *p <= 'z') { key[j++] = *p++ - 32; continue; }
      if (*p == 0xD0 && p[1] >= 0xB0 && p[1] <= 0xBF) { key[j++] = 0xD0; key[j++] = p[1] - 0x20; p += 2; continue; }   // а..п
      if (*p == 0xD1 && p[1] >= 0x80 && p[1] <= 0x8F) { key[j++] = 0xD0; key[j++] = p[1] + 0x20; p += 2; continue; }   // р..я
      key[j++] = *p++;
    }
    key[j] = 0;
  }
  // first letter group of a folded key: "A".."Z", "А".."Я", or "*" for anything else
  static void groupLabel(const char* key, char* label) {
    uint8_t c = key[0];
    if (c >= 'A' && c <= 'Z') { label[0] = c; label[1] = 0; return; }
    if (c == 0xD0 && (uint8_t)key[1] >= 0x90 && (uint8_t)key[1] <= 0xAF) { label[0] = key[0]; label[1] = key[1]; label[2] = 0; return; }
    label[0] = '*'; label[1] = 0;
  }
  static bool isLetterKey(const char* key) {
    char l[3];
    groupLabel(key, l);
    return l[0] != '*';
  }
  bool before(const Entry& a, const Entry& b) const {
    if (a.fav != b.fav) return a.fav;   // favourites first, each part sorted as usual
    if (!byName()) return a.lastmod > b.lastmod;
    bool la = isLetterKey(a.key), lb = isLetterKey(b.key);
    if (la != lb) return la;   // names starting with a symbol go last
    return strcmp(a.key, b.key) < 0;
  }
  int groupOf(int item) const {
    int g = 0;
    for (int i = 0; i < _num_groups; i++) if (_groups[i].first <= item) g = i;
    return g;
  }
  ContactInfo* contact(int i) {
    return (i >= 0 && i < _num_contacts) ? the_mesh.lookupContactByPubKey(_contacts[i].pub_prefix, 6) : NULL;
  }

protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_CONTACTS)); }
  int count() override { return _num_contacts; }
  const char* emptyText() override { return T(S_NO_CONTACTS); }
  bool listFocused() override { return _bar == BAR_OFF; }
  // the star column exists only while there are favourites (they are the first rows), so names keep
  // all 10 characters otherwise
  bool hasIcons() override { return _num_favs > 0; }
  const uint8_t* icon(int i) override { return _contacts[i].fav ? icon_star : NULL; }
  void label(int i, char* buf, size_t n) override {
    ContactInfo* c = contact(i);
    if (c) snprintf(buf, n, "%s", c->name);
    else buf[0] = 0;
  }
  // "(2)10m": hops to the contact (as its path stands; none while unknown), then when it was last heard.
  // A long name keeps the age only.
  void rightText(int i, char* buf, size_t n) override {
    ContactInfo* c = contact(i);
    if (!c) { buf[0] = 0; return; }
    char hops[8], age[12];
    ui::formatHops(hops, sizeof(hops), c->out_path_len, OUT_PATH_UNKNOWN);
    ageOf(age, sizeof(age), c->lastmod);
    snprintf(buf, n, "%s%s", hops, age);
  }
  void rightShort(int i, char* buf, size_t n) override {
    ContactInfo* c = contact(i);
    if (c) ageOf(buf, n, c->lastmod);
    else buf[0] = 0;
  }

  bool renderHeader(DisplayDriver& d) override {
    if (!byName() || _num_groups == 0) return false;
    int cur = _bar == BAR_ACTIVE ? _bar_sel : groupOf(_sel);
    const int CELL_W = CW + 2, VISIBLE = d.width() / CELL_W;
    int first = cur - VISIBLE / 2;
    if (first > _num_groups - VISIBLE) first = _num_groups - VISIBLE;
    if (first < 0) first = 0;
    d.setColor(UIColor::title_txt);
    for (int i = first; i < _num_groups && i < first + VISIBLE; i++) {
      int x = (i - first) * CELL_W;
      if (i == cur && _bar == BAR_ACTIVE) {
        d.fillRect(x, 0, CELL_W, ROW_TOP - 1);
        d.setColor(COLOR_BLACK);
      } else if (i == cur && _bar == BAR_FOCUS) {
        d.drawRect(x, 0, CELL_W, ROW_TOP - 1);
      } else if (i == cur) {
        d.fillRect(x + 1, ROW_TOP - 2, CELL_W - 2, 2);
      }
      if (_groups[i].label[0] == 1) {
        d.drawXbm(x + (CELL_W - 8) / 2, (ROW_TOP - 1 - 8) / 2, icon_star, 8, 8);
      } else {
        d.setCursor(x + 1, TEXT_DY);
        d.print(_groups[i].label);
      }
      d.setColor(UIColor::title_txt);
    }
    return true;
  }

  bool onEnter(int i) override {
    ContactInfo* c = contact(i);
    if (!c) return false;
    ComposeTarget t;
    targetForContact(*c, t);
    openReplyPick(_task, t);
    return true;
  }
  bool onContext(int i) override {
    ContactInfo* c = contact(i);
    if (!c) return false;
    contact_actions->open(*c);
    _task->push(contact_actions);
    return true;
  }

public:
  ContactsScreen(UITask* task) : ListScreen(task), _contacts(NULL) { }

  // the table changed under an open list (a contact was blocked or made a favourite): rebuild it and
  // stay near the same row, or on the contact with this key prefix
  void refresh(const uint8_t* keep_prefix) {
    int s = _sel;
    open();
    select(s);
    for (int i = 0; keep_prefix && i < _num_contacts; i++) if (memcmp(_contacts[i].pub_prefix, keep_prefix, 6) == 0) select(i);
  }

  bool handleInput(char c) override {
    if (_bar == BAR_ACTIVE) {
      if (c == KEY_RIGHT) c = KEY_NEXT;   // 4-way: along the letter row
      else if (c == KEY_LEFT) c = KEY_PREV;
      else if (c == KEY_UP || c == KEY_DOWN) return false;   // falls back to Prev / Next
      if (c == KEY_NEXT) { _bar_sel = (_bar_sel + 1) % _num_groups; return true; }
      if (c == KEY_PREV) { _bar_sel = (_bar_sel + _num_groups - 1) % _num_groups; return true; }
      if (c == KEY_ENTER) {
        int item = _groups[_bar_sel].first;
        select(item);
        int n = count();
        _top = item > n - rows() ? (n > rows() ? n - rows() : 0) : item;   // the letter's first name on top
        _bar = BAR_OFF;
        return true;
      }
      if (c == KEY_CANCEL) { _bar = BAR_FOCUS; return true; }
      return true;
    }
    if (_bar == BAR_FOCUS) {
      if (c == KEY_ENTER) { _bar = BAR_ACTIVE; _bar_sel = groupOf(_sel); return true; }
      if (c == KEY_NEXT) { _bar = BAR_OFF; return true; }
      if (c == KEY_CANCEL) return false;   // leave
      if (c >= KEY_LEFT && c <= KEY_RIGHT) return false;   // 4-way: falls back (down = list, right = open the row, left = Back)
      return true;
    }
    if (c == KEY_PREV && _sel == 0 && byName() && _num_groups > 0) { _bar = BAR_FOCUS; return true; }
    return ListScreen::handleInput(c);
  }

  __attribute__((noinline)) void open() {   // noinline: else GCC also copies it into MainMenuScreen::onEnter (+1.3 KB flash)
    _num_contacts = 0;
    if (_contacts == NULL) _contacts = new Entry[MAX_CONTACTS];   // kept once the list was used
    ContactInfo c;
    int total = the_mesh.getNumContacts() + MAX_ANON_CONTACTS;   // indices include the anonymous slots
    for (int i = MAX_ANON_CONTACTS; i < total && _num_contacts < MAX_CONTACTS; i++) {
      if (the_mesh.getContactByIdx(i, c) && (c.type == ADV_TYPE_CHAT || c.type == ADV_TYPE_ROOM) &&
          !the_mesh.isContactBlocked(c)) {
        Entry& e = _contacts[_num_contacts++];
        memcpy(e.pub_prefix, c.id.pub_key, sizeof(e.pub_prefix));
        e.lastmod = c.lastmod;
        e.fav = c.isFav();
        foldName(c.name, e.key, sizeof(e.key));
      }
    }
    // insertion sort: a few hundred entries, already mostly in order on the next open
    for (int i = 1; i < _num_contacts; i++) {
      Entry e = _contacts[i];
      int j = i - 1;
      while (j >= 0 && before(e, _contacts[j])) { _contacts[j + 1] = _contacts[j]; j--; }
      _contacts[j + 1] = e;
    }
    _num_groups = 0;
    _num_favs = 0;
    for (int i = 0; i < _num_contacts && _num_groups < (int)(sizeof(_groups) / sizeof(_groups[0])); i++) {
      char l[3];
      if (_contacts[i].fav) { l[0] = 1; l[1] = 0; _num_favs++; }
      else groupLabel(_contacts[i].key, l);
      if (_num_groups > 0 && strcmp(_groups[_num_groups - 1].label, l) == 0) continue;
      snprintf(_groups[_num_groups].label, sizeof(_groups[_num_groups].label), "%s", l);
      _groups[_num_groups].first = i;
      _num_groups++;
    }
    _bar = BAR_OFF;
    reset();
  }
};

static ContactsScreen* contacts_screen;
static void refreshContactsScreen(const uint8_t* keep_prefix) { if (contacts_screen) contacts_screen->refresh(keep_prefix); }

// Channels: press = the channel's conversation, hold = write / mute / delete. The last row adds a
// hashtag channel (its key comes from its name, like in the app).
class ChannelsScreen : public ListScreen {
  uint8_t _channels[64];
  int _n = 0;
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_CHANNELS)); }
  int count() override { return _n + 1; }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override {
    if (i >= _n) return NULL;
    return _task->isChannelMuted(_channels[i]) ? icon_mute : icon_hash;
  }
  void label(int i, char* buf, size_t n) override {
    ComposeTarget t;
    if (i >= _n) snprintf(buf, n, "%s", T(S_NEW_CHANNEL));
    else if (targetForChannel(_channels[i], t)) snprintf(buf, n, "%s", t.name);
    else buf[0] = 0;
  }
  // the newest message of the channel in the history, or NULL
  UIMsgEntry* lastMessage(const ComposeTarget& t) {
    for (int k = 0; k < _task->historyCount(); k++) {
      UIMsgEntry* m = _task->historyAt(k);
      if (m->src == MSG_SRC_CHANNEL && m->channel_idx == t.channel_idx && strcmp(m->from, t.name) == 0) return m;
    }
    return NULL;
  }
  void rightText(int i, char* buf, size_t n) override {
    ComposeTarget t;
    UIMsgEntry* m = i < _n && targetForChannel(_channels[i], t) ? lastMessage(t) : NULL;
    if (m) ageOf(buf, n, m->timestamp);
    else buf[0] = 0;
  }
  // press: the channel's conversation (press there to write), or straight to writing when it has none
  bool onEnter(int i) override;
  bool onContext(int i) override;
public:
  ChannelsScreen(UITask* task) : ListScreen(task) { }
  void open() {
    _n = 0;
#ifdef MAX_GROUP_CHANNELS
    ChannelDetails ch;
    for (int i = 0; i < MAX_GROUP_CHANNELS && _n < (int)sizeof(_channels); i++) {
      if (the_mesh.getChannel(i, ch) && ch.name[0]) _channels[_n++] = i;
    }
#endif
    if (_sel > _n) _sel = _n;
  }
};

static ChannelsScreen* channels_screen;

static int confirm_channel = -1;

static void doDeleteChannel(UITask* task) {
#ifdef MAX_GROUP_CHANNELS
  ChannelDetails empty;
  memset(&empty, 0, sizeof(empty));
  int idx = confirm_channel;
  task->setChannelMuted(idx, false);
  if (idx >= 0 && the_mesh.setChannelAndSave(idx, empty)) {
    task->haptic(UI_HAPTIC_ACK_MS);
    task->showAlert(T(S_DELETED), 800);
  } else {
    task->showAlert(T(S_SAVE_FAIL), 1500);
  }
  channels_screen->open();
#endif
}

// pop-up on a channel: write, mute or unmute, delete
class ChannelActionsScreen : public ListScreen {
  int _idx = 0;
  char _name[32];
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _name); }
  int count() override { return 3; }
  void label(int i, char* buf, size_t n) override {
    if (i == 0) snprintf(buf, n, "%s", T(S_WRITE));
    else if (i == 1) snprintf(buf, n, "%s", T(_task->isChannelMuted(_idx) ? S_UNMUTE : S_MUTE));
    else snprintf(buf, n, "%s", T(S_DEL));
  }
  bool onEnter(int i) override {
    _task->pop();
    ComposeTarget t;
    if (!targetForChannel(_idx, t)) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
    if (i == 0) {
      openReplyPick(_task, t);
    } else if (i == 1) {
      bool mute = !_task->isChannelMuted(_idx);
      if (_task->setChannelMuted(_idx, mute)) {
        _task->haptic(UI_HAPTIC_ACK_MS);
        _task->showAlert(T(mute ? S_MUTED : S_UNMUTED), 800);
      } else {
        _task->showAlert(T(S_SAVE_FAIL), 1500);
      }
    } else {
      confirm_channel = _idx;
      char q[64];
      snprintf(q, sizeof(q), T(S_DEL_X_Q), t.name);
      askConfirm(_task, q, doDeleteChannel);
    }
    return true;
  }
public:
  ChannelActionsScreen(UITask* task) : ListScreen(task) { _name[0] = 0; }
  void open(int idx) {
    _idx = idx;
    ComposeTarget t;
    StrHelper::strncpy(_name, targetForChannel(idx, t) ? t.name : "", sizeof(_name));
    reset();
  }
};

static ChannelActionsScreen* channel_actions;

bool ChannelsScreen::onEnter(int i) {
  if (i >= _n) {   // + new channel
    compose_screen->openChannel();
    _task->push(compose_screen);
    return true;
  }
  ComposeTarget t;
  if (!targetForChannel(_channels[i], t)) return false;
  UIMsgEntry* m = lastMessage(t);
  if (m) {
    thread_screen->open(m->seq);
    _task->push(thread_screen);
  } else {
    openReplyPick(_task, t);
  }
  return true;
}

bool ChannelsScreen::onContext(int i) {
  if (i >= _n) return onEnter(i);
  channel_actions->open(_channels[i]);
  _task->push(channel_actions);
  return true;
}

// "#name" from what was typed: lower case a-z, digits and '-'; the key is the first 16 bytes of
// sha256("#name") (docs/companion_protocol.md), so everyone who types the name joins the same channel
static bool addHashtagChannel(UITask* task, const char* typed) {
#ifdef MAX_GROUP_CHANNELS
  char name[32];
  int j = 0;
  name[j++] = '#';
  for (const char* p = typed; *p; p++) {
    char c = *p;
    if (c == '#' && j == 1) continue;   // typed by hand: added anyway
    if (c >= 'A' && c <= 'Z') c += 32;
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
      task->showAlert(T(S_CH_BAD), 1500);
      return false;
    }
    if (j >= (int)sizeof(name) - 1) break;
    name[j++] = c;
  }
  name[j] = 0;
  if (j < 2) { task->showAlert(T(S_CH_BAD), 1500); return false; }
  ChannelDetails ch;
  int free_slot = -1;
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    if (!the_mesh.getChannel(i, ch) || !ch.name[0]) { if (free_slot < 0) free_slot = i; continue; }
    if (strcmp(ch.name, name) == 0) { task->showAlert(T(S_CH_EXISTS), 1200); return false; }
  }
  if (free_slot < 0) { task->showAlert(T(S_CH_FULL), 1500); return false; }
  memset(&ch, 0, sizeof(ch));
  StrHelper::strncpy(ch.name, name, sizeof(ch.name));
  uint8_t hash[32];
  mesh::Utils::sha256(hash, sizeof(hash), (const uint8_t*)name, strlen(name));
  memcpy(ch.channel.secret, hash, 16);   // 128-bit key, the rest stays zero
  if (!the_mesh.setChannelAndSave(free_slot, ch)) { task->showAlert(T(S_SAVE_FAIL), 1500); return false; }
  task->setChannelMuted(free_slot, false);   // a muted channel that was in this slot before
  task->haptic(UI_HAPTIC_ACK_MS);
  task->showAlert(T(S_CH_ADDED), 1000);
  channels_screen->open();
  return true;
#else
  return false;
#endif
}

