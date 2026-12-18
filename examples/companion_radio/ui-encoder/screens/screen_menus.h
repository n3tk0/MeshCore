// Part of UITask.cpp, included there in one translation unit: main and quick menus.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- menus

static ListScreen* network_menu;   // Network: nearby, spectrum, airtime, range test (defined with the tools)

// The main menu. With the Menu font set to small or mini it is a strip of five icons (tabs) instead of a list:
// the title row names the one under the cursor, turning (or left / right, up / down) moves along the strip and
// press opens it, as in the list. Large and medium keep the list.
class MainMenuScreen : public ListScreen {
  enum { ITEMS = 5 };
  bool strip() { return level() <= SIZE_SMALL; }

  int renderStrip(DisplayDriver& d) {
    static const uint8_t* const ICONS[ITEMS] = { icon16_mail, icon16_person, icon16_hash, icon16_radio, icon16_gear };
    char buf[40];
    useSize(d, level());
    d.setColor(UIColor::title_txt);
    label(_sel, buf, sizeof(buf));
    d.drawTextCentered(d.width() / 2, TEXT_DY, buf);
    drawTitleRule(d);
    d.setColor(UIColor::primary_txt);
    const int CELL = d.width() / ITEMS, BOX = 22;
    const int top = ROW_TOP + (ui_height - ROW_TOP - BOX - 10) / 2;   // the boxes, with a row for the unread count below
    for (int i = 0; i < ITEMS; i++) {
      int cx = (d.width() - CELL * ITEMS) / 2 + i * CELL + CELL / 2;
      if (i == _sel) {
        fillPill(d, cx - BOX / 2, top, BOX, BOX);
        d.setColor(COLOR_BLACK);
      }
      d.drawXbm(cx - 8, top + (BOX - 16) / 2, ICONS[i], 16, 16);
      d.setColor(UIColor::primary_txt);
    }
    int unread = _task->unreadCount();   // under the envelope, as the status row shows it on standby
    if (unread > 0) {
      useSize(d, SIZE_TINY);
      snprintf(buf, sizeof(buf), unread > 99 ? "99+" : "%d", unread);
      d.drawTextCentered((d.width() - CELL * ITEMS) / 2 + CELL / 2, top + BOX + 2, buf);
    }
    return 1000;
  }

protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_MENU)); }
  int count() override { return ITEMS; }
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_MSGS, S_CONTACTS, S_CHANNELS, S_NETWORK, S_SETTINGS };
    snprintf(buf, n, "%s", T(L[i]));
  }
  bool onEnter(int i) override {
    if (i == 0) { conversations->reset(); _task->push(conversations); }
    else if (i == 1) { contacts_screen->open(); _task->push(contacts_screen); }
    else if (i == 2) { channels_screen->open(); channels_screen->reset(); _task->push(channels_screen); }
    else if (i == 3) { network_menu->reset(); _task->push(network_menu); }
    else { settings_screen->reset(); _task->push(settings_screen); }
    return true;
  }
public:
  MainMenuScreen(UITask* task) : ListScreen(task) { }
  int render(DisplayDriver& d) override { return strip() ? renderStrip(d) : ListScreen::render(d); }
  bool handleInput(char c) override {
    if (strip()) {   // across the strip: every direction moves, the ends wrap
      if (c == KEY_RIGHT || c == KEY_DOWN) c = KEY_NEXT;
      else if (c == KEY_LEFT || c == KEY_UP) c = KEY_PREV;
    }
    return ListScreen::handleInput(c);
  }
};

static void doHibernate(UITask* task) { task->hibernate(false); }

// ---- profiles: Normal, Quiet, Stealth, SOS. Leaving Normal takes a snapshot of what a profile touches (vibration,
// buzzer, brightness, transmit, repeat); every switch starts from that snapshot, so Normal puts back exactly what
// was there. Settings changed by hand while in a profile stay until the next switch. The profile and the snapshot
// live in /ui_prof (8 bytes), so a restart in Quiet and then Normal still restores the real settings.
#define PROF_FILE "/ui_prof"
static uint8_t prof_cur = ui::PROF_NORMAL;
static ui::ProfState prof_snap;
static bool prof_loaded;

static void profLoad() {
  if (prof_loaded) return;
  prof_loaded = true;
  uint8_t buf[PROF_FILE_LEN + 1];   // one more: a longer file is damaged
  int n = the_mesh.loadUIFile(PROF_FILE, buf, sizeof(buf));
  if (!ui::profDecode(buf, n, BRIGHT_LEVELS, prof_cur, prof_snap)) prof_cur = ui::PROF_NORMAL;
}

static ui::ProfState profCapture(UITask* task) {
  NodePrefs* p = task->prefs();
  return { (uint8_t)(p->vibe_quiet ? 1 : 0), (uint8_t)(p->buzzer_quiet ? 1 : 0), (uint8_t)brightLevel(p),
           (uint8_t)(the_mesh.isTxAllowed() ? 1 : 0), (uint8_t)(p->isRepeatEn() ? 1 : 0) };
}

// a profile that turns TX on waits for the antenna answer (UITask::answerAntenna applies it then)
static int8_t prof_pending = -1;

// false = repeat is not allowed on this frequency: nothing was changed
static bool profApply(UITask* task, uint8_t prof) {
  profLoad();
  NodePrefs* p = task->prefs();
  ui::ProfState snap = prof_cur == ui::PROF_NORMAL ? profCapture(task) : prof_snap;
  ui::ProfState t = ui::profileTarget(snap, prof, 1);
  if (t.repeat && !p->isRepeatEn() && prof == ui::PROF_EMERGENCY && !the_mesh.canRepeatHere()) {
    task->showAlert(T(S_REPEAT_FREQ), 1500);   // before the antenna question: SOS cannot happen here anyway
    return false;
  }
  if (t.tx && !the_mesh.isTxAllowed() && prof_pending < 0) {
    // ask about the antenna first: a "no" must not leave SOS recorded with repeat on and TX off
    prof_pending = prof;
    turnTransmitOn(task);   // with "never ask" this answers (and applies) at once
    return true;
  }
  if (t.repeat != (p->isRepeatEn() ? 1 : 0) && !the_mesh.setRepeat(t.repeat != 0)) {   // the one step that can be refused
    if (prof == ui::PROF_EMERGENCY) {
      task->showAlert(T(S_REPEAT_FREQ), 1500);
      return false;
    }
    // back to a snapshot with repeat on, on a frequency changed since (by the app): leaving the profile must not fail
    snap.repeat = 0;
  }
  p->vibe_quiet = t.vibe_quiet;
  p->buzzer_quiet = t.buzzer_quiet;
  p->ui_bright_lvl = t.bright;
  task->applyBuzzerQuiet();
  task->applyContrast();
  the_mesh.savePrefs();
  if (t.tx != (the_mesh.isTxAllowed() ? 1 : 0)) {
    if (!t.tx) task->setTransmit(false);   // on: only after the antenna answer above
  }
  prof_cur = prof;
  prof_snap = snap;
  uint8_t buf[PROF_FILE_LEN];
  ui::profEncode(prof_cur, prof_snap, buf);
  the_mesh.saveUIFile(PROF_FILE, buf, sizeof(buf));
  task->haptic(UI_HAPTIC_ACK_MS);
  return true;
}

// SOS asks first, as Settings > Radio > Repeat does (it adds traffic to the mesh)
static void doProfileEmergency(UITask* task) {
  task->pop();   // the profile list
  profApply(task, ui::PROF_EMERGENCY);
}

class ProfileScreen : public ListScreen {
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_PROFILE)); }
  int count() override { return ui::PROF_COUNT; }
  bool hasIcons() override { return true; }
  const uint8_t* icon(int i) override { return i == prof_cur ? icon_acked : NULL; }   // the current one
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", T((StrId)(S_PROF_NORMAL + i))); }
  bool onEnter(int i) override {
    if (i == prof_cur) { _task->pop(); return true; }
    if (i == ui::PROF_EMERGENCY && !_task->prefs()->isRepeatEn()) {
      askConfirm(_task, T(S_REPEAT_Q), doProfileEmergency);
      return true;
    }
    _task->pop();
    profApply(_task, i);
    return true;
  }
public:
  ProfileScreen(UITask* task) : ListScreen(task) { }
  void open() {
    profLoad();
    reset();
    select(prof_cur);
  }
};

static ProfileScreen* profile_screen;

static uint8_t currentProfile() { profLoad(); return prof_cur; }

class QuickMenuScreen : public ListScreen {
  enum { ADVERT, ADVERT_ALL, TRANSMIT, PROFILE, BLUETOOTH, SYNC,   // Sync stays here (Petko 2026-12-04, again 2026-12-19)
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
#ifndef UI_INPUT_ENCODER
    LOCK,   // the Faketec locks with hold Back on the standby screen; the other boards have no such gesture
#endif
    HIBERNATE, COUNT };
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", T(S_QUICK)); }
  int count() override { return COUNT; }
  void label(int i, char* buf, size_t n) override {
    switch (i) {
      case ADVERT: snprintf(buf, n, "%s", T(S_SEND_ADV)); break;
      case ADVERT_ALL: snprintf(buf, n, "%s", T(S_SEND_ADV_ALL)); break;
      case TRANSMIT: snprintf(buf, n, T(S_TX_FMT), the_mesh.isTxAllowed() ? T(S_ON) : T(S_OFF)); break;
      case PROFILE: snprintf(buf, n, "%s: %s", T(S_PROFILE), T((StrId)(S_PROF_NORMAL + currentProfile()))); break;
      case BLUETOOTH:
        // the pairing PIN is shown while Bluetooth waits for a phone
        if (_task->isBluetoothEnabled() && !_task->hasConnection() && the_mesh.getBLEPin() != 0) {
          snprintf(buf, n, "PIN %06lu", (unsigned long)the_mesh.getBLEPin());
        } else {
          snprintf(buf, n, "BT: %s", _task->isBluetoothEnabled() ? T(S_ON) : T(S_OFF));
        }
        break;
      case SYNC: snprintf(buf, n, "%s", T(S_SYNC)); break;
#if ENV_INCLUDE_GPS == 1
      case GPS: snprintf(buf, n, "GPS: %s", _task->getGPSState() ? T(S_ON) : T(S_OFF)); break;
#endif
#ifndef UI_INPUT_ENCODER
      case LOCK: snprintf(buf, n, "%s", T(S_SET_LOCK)); break;
#endif
      default: snprintf(buf, n, "%s", T(S_HIBERNATE)); break;
    }
  }
  bool onEnter(int i) override {
    switch (i) {
      case ADVERT:
      case ADVERT_ALL:
        if (the_mesh.advert(i == ADVERT_ALL)) {
          _task->notify(UIEventType::ack);
          _task->showAlert(T(S_ADV_SENT), 1000);
        } else {
          _task->showAlert(failText(S_ADV_FAIL), 1000);
        }
        break;
      case TRANSMIT:
        if (the_mesh.isTxAllowed()) {
          _task->setTransmit(false);
          _task->notify(UIEventType::ack);
        } else {
          turnTransmitOn(_task);
        }
        break;
      case PROFILE:
        profile_screen->open();
        _task->push(profile_screen);
        break;
      case BLUETOOTH:
        if (_task->isBluetoothEnabled()) _task->disableBluetooth();
        else _task->enableBluetooth();
        _task->notify(UIEventType::ack);
        break;
      case SYNC:
        doClockSync(_task);
        break;
#if ENV_INCLUDE_GPS == 1
      case GPS:
        _task->toggleGPS();
        break;
#endif
#ifndef UI_INPUT_ENCODER
      case LOCK:
        _task->lock();
        break;
#endif
      default:
        askConfirm(_task, T(S_HIB_Q), doHibernate);
        break;
    }
    return true;
  }
public:
  QuickMenuScreen(UITask* task) : ListScreen(task) { }
};

static MainMenuScreen* main_menu;
static QuickMenuScreen* quick_menu;

