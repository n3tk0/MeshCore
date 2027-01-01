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

// helper: our best known coordinates (live GPS, the phone's fix from our app, last GPS fix, or saved
// node_lat/node_lon). phone_age: seconds since the phone took it when that one was used, else UINT32_MAX.
static bool selfCoords(UITask* task, double& lat, double& lon, uint32_t* phone_age = NULL) {
  if (phone_age) *phone_age = UINT32_MAX;
#if ENV_INCLUDE_GPS == 1
  LocationProvider* nmea = sensors.getLocationProvider();
  if (nmea && task->getGPSState() && nmea->isValid()) {
    lat = nmea->getLatitude() / 1000000.0;
    lon = nmea->getLongitude() / 1000000.0;
    return true;
  }
#endif
#ifndef NO_PHONE_LOCATION
  {
    uint32_t age;
    double plat, plon;
    bool use = the_mesh.phoneFix(plat, plon, age);
#if ENV_INCLUDE_GPS == 1
    if (use && nmea && nmea->getLastFix().valid && nmea->getLastFixAge() < age) use = false;   // our GPS lost its fix later
#endif
    if (use) {
      lat = plat; lon = plon;
      if (phone_age) *phone_age = age;
      return true;
    }
  }
#endif
#if ENV_INCLUDE_GPS == 1
  if (nmea) {
    LocationProvider::LastFix last = nmea->getLastFix();
    if (last.valid) {
      lat = last.latitude / 1000000.0;
      lon = last.longitude / 1000000.0;
      return true;
    }
  }
#endif
  NodePrefs* p = task->prefs();
  if (p->node_lat != 0 || p->node_lon != 0) {
    lat = p->node_lat;
    lon = p->node_lon;
    return true;
  }
  return false;
}

// ---- contact telemetry & repeater admin pending state
// every request waits for its answer until the route's estimate (at least 5 s) + 3 s, then "No answer"
// (a repeater says nothing to a wrong password, so that is also how a failed login shows)
static uint32_t ui_telem_tag = 0;
static uint32_t ui_admin_status_tag = 0;
static bool ui_admin_login_pending = false;
static bool ui_admin_cli_pending = false;
static unsigned long ui_telem_until = 0, ui_admin_status_until = 0, ui_admin_login_until = 0, ui_admin_cli_until = 0;
static uint8_t ui_admin_key[PUB_KEY_SIZE];
static char ui_admin_name[32];
// logged in (the last good login), and the passwords that worked, in RAM until a restart (Petko 2026-12-19)
static uint8_t ui_admin_logged[6];
static bool ui_admin_logged_ok = false;
static char ui_admin_try_pwd[17];
struct AdminPwd { uint8_t key[6]; char pwd[17]; };
static AdminPwd ui_admin_pwds[4];
static uint8_t ui_admin_pwd_next = 0;

static unsigned long uiAnswerBy(uint32_t est_ms) { return millis() + (est_ms > 5000 ? est_ms : 5000) + 3000; }
static bool adminLoggedIn(const uint8_t* key) { return ui_admin_logged_ok && memcmp(ui_admin_logged, key, 6) == 0; }
static AdminPwd* adminPwdFor(const uint8_t* key) {
  for (AdminPwd& a : ui_admin_pwds) if (a.pwd[0] && memcmp(a.key, key, 6) == 0) return &a;
  return NULL;
}
static void adminLoginDone(bool ok) {   // the answer to a login: remember (or forget) the password tried
  AdminPwd* a = adminPwdFor(ui_admin_key);
  if (ok) {
    memcpy(ui_admin_logged, ui_admin_key, 6);
    ui_admin_logged_ok = true;
    if (!a) { a = &ui_admin_pwds[ui_admin_pwd_next]; ui_admin_pwd_next = (ui_admin_pwd_next + 1) % 4; }
    memcpy(a->key, ui_admin_key, 6);
    StrHelper::strncpy(a->pwd, ui_admin_try_pwd, sizeof(a->pwd));
  } else {
    if (a) a->pwd[0] = 0;
    if (adminLoggedIn(ui_admin_key)) ui_admin_logged_ok = false;
  }
}
// from UITask::loop: a request that got no answer in time
static void uiRequestsTick(UITask* task) {
  bool late = false;
  if (ui_admin_login_pending && timeReached(ui_admin_login_until)) { ui_admin_login_pending = false; adminLoginDone(false); late = true; }
  if (ui_admin_cli_pending && timeReached(ui_admin_cli_until)) { ui_admin_cli_pending = false; late = true; }
  if (ui_admin_status_tag != 0 && timeReached(ui_admin_status_until)) { ui_admin_status_tag = 0; late = true; }
  if (ui_telem_tag != 0 && timeReached(ui_telem_until)) { ui_telem_tag = 0; late = true; }
  if (late) task->showAlert(T(S_NO_ANSWER), 1500);
}

// details of one contact, with interactive Telemetry request and Trusted toggle rows
class ContactInfoScreen : public ListScreen {
  uint8_t _prefix[6];
  char _lines[12][40];
  int _n = 0;
  char _name[32];
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _name); }
  int count() override { return _n + 2; }
  void label(int i, char* buf, size_t n) override {
    if (i < _n) { snprintf(buf, n, "%s", _lines[i]); return; }
    if (i == _n) { snprintf(buf, n, "%s", T(S_TELEM)); return; }
    ContactInfo* c = the_mesh.lookupContactByPubKey(_prefix, sizeof(_prefix));
    bool tr = c && ((c->flags >> 1) & TELEM_PERM_BASE);
    // the flag only counts with Settings > Radio > Telemetry = Trusted: say so where it does nothing
    // (battery/sensors or location: either one set to Trusted makes the flag count)
    if (_task->prefs()->telemetry_mode_base != TELEM_MODE_ALLOW_FLAGS && _task->prefs()->telemetry_mode_loc != TELEM_MODE_ALLOW_FLAGS)
      snprintf(buf, n, "%s (%s)", T(tr ? S_TRUSTED_YES : S_TRUSTED_NO), T(S_TRUSTED_NEEDS));
    else
      snprintf(buf, n, "%s", T(tr ? S_TRUSTED_YES : S_TRUSTED_NO));
  }
  bool onEnter(int i) override {
    ContactInfo* c = the_mesh.lookupContactByPubKey(_prefix, sizeof(_prefix));
    if (!c) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
    if (i == _n) {
      uint32_t tag = 0, est = 0;
      if (the_mesh.uiSendTelemetryReq(*c, tag, est) == MSG_SEND_FAILED) {
        _task->showAlert(T(S_SEND_FAIL), 1500);
      } else {
        ui_telem_tag = tag;
        ui_telem_until = uiAnswerBy(est);
        _task->haptic(UI_HAPTIC_ACK_MS);
        _task->showAlert(T(S_TELEM_SENT), 1000);
      }
      return true;
    }
    if (i == _n + 1) {
      bool tr = !((c->flags >> 1) & TELEM_PERM_BASE);
      the_mesh.setContactTelemTrusted(*c, tr);
      _task->haptic(UI_HAPTIC_ACK_MS);
      _task->showAlert(T(tr ? S_TRUSTED_YES : S_TRUSTED_NO), 1000);
      return true;
    }
    return false;
  }
public:
  ContactInfoScreen(UITask* task) : ListScreen(task) { _name[0] = 0; }
  const uint8_t* prefix() const { return _prefix; }
  void open(const uint8_t* pub_key) {
    memcpy(_prefix, pub_key, sizeof(_prefix));
    _n = 0;
    ContactInfo* c = the_mesh.lookupContactByPubKey(_prefix, sizeof(_prefix));
    if (!c) { _name[0] = 0; reset(); return; }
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
    const UITask::TelemEntry* t = _task->telemFor(_prefix);
    if (t) {
      if ((t->flags & 1) && _n < 12) {
        snprintf(_lines[_n++], 40, T(S_BATT_FMT), t->batt_mv / 1000, (t->batt_mv % 1000) / 10, battPercent(t->batt_mv));
      }
      if ((t->flags & 2) && _n < 12) {
        char tb[12];
        int v = t->temp_c10;
        snprintf(tb, sizeof(tb), "%s%d.%d", v < 0 ? "-" : "", abs(v) / 10, abs(v) % 10);
        snprintf(_lines[_n++], 40, T(S_TEMP_FMT), tb);
      }
      if ((t->flags & 4) && _n < 12) {
        snprintf(_lines[_n++], 40, T(S_HUM_FMT), (unsigned)t->hum_pct);
      }
    }
    if (c->gps_lat != 0 || c->gps_lon != 0) {
      double clat = c->gps_lat / 1000000.0, clon = c->gps_lon / 1000000.0;
      double slat, slon;
      uint32_t phone_age;
      if (selfCoords(_task, slat, slon, &phone_age) && _n < 12) {
        float dm = 0; int deg = 0;
        ui::geoDistBearing(slat, slon, clat, clon, dm, deg);
        if (dm >= 1000.0f) snprintf(_lines[_n++], 40, "%.1fkm %s", dm / 1000.0f, ui::compassDir(deg));
        else snprintf(_lines[_n++], 40, "%dm %s", (int)(dm + 0.5f), ui::compassDir(deg));
        if (phone_age != UINT32_MAX && _n < 12) {   // measured from the phone's position, and how old it is
          char ab[12];
          formatAge(ab, sizeof(ab), phone_age);
          snprintf(_lines[_n++], 40, T(S_FROM_PHONE_FMT), ab);
        }
      }
      char grid[8];
      ui::maidenhead(grid, sizeof(grid), clat, clon);
      if (_n < 12) snprintf(_lines[_n++], 40, T(S_GRID_FMT), grid);
      if (_n < 12) snprintf(_lines[_n++], 40, "%.4f", clat);
      if (_n < 12) snprintf(_lines[_n++], 40, "%.4f", clon);
    }
    reset();
  }
};

static ContactInfoScreen* contact_info;

// read-only output list for repeater status or CLI command replies
class RepeaterStatusScreen : public ListScreen {
  char _title[32];
  char _lines[10][40];
  int _n = 0;
protected:
  bool isContent() override { return true; }
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _title); }
  int count() override { return _n; }
  void label(int i, char* buf, size_t n) override { snprintf(buf, n, "%s", _lines[i]); }
public:
  RepeaterStatusScreen(UITask* task) : ListScreen(task) { _title[0] = 0; }
  void openStatus(const char* name, const uint8_t* data, uint8_t len) {
    StrHelper::strncpy(_title, name, sizeof(_title));
    _n = 0;
    if (len >= 24) {
      uint16_t mv, q; int16_t nf, rssi; uint32_t rx, tx, air_s, up_s;
      memcpy(&mv, data + 0, 2);
      memcpy(&q, data + 2, 2);
      memcpy(&nf, data + 4, 2);
      memcpy(&rssi, data + 6, 2);
      memcpy(&rx, data + 8, 4);
      memcpy(&tx, data + 12, 4);
      memcpy(&air_s, data + 16, 4);
      memcpy(&up_s, data + 20, 4);
      snprintf(_lines[_n++], 40, T(S_BATT_FMT), mv / 1000, (mv % 1000) / 10, battPercent(mv));
      snprintf(_lines[_n++], 40, T(S_NOISE_FMT), (int)nf);
      snprintf(_lines[_n++], 40, T(S_RSSI_FMT), (int)rssi);
      if (len >= 44) {
        int16_t snr4; memcpy(&snr4, data + 42, 2);
        snprintf(_lines[_n++], 40, T(S_SNR_FMT), snr4 / 4.0f);
      }
      snprintf(_lines[_n++], 40, T(S_RX_FMT), (unsigned long)rx);
      snprintf(_lines[_n++], 40, T(S_TXN_FMT), (unsigned long)tx);
      snprintf(_lines[_n++], 40, T(S_QUEUE_FMT), (unsigned)q);
      char age[12];
      formatAge(age, sizeof(age), up_s);
      snprintf(_lines[_n++], 40, T(S_UPTIME_FMT), age);
      formatAge(age, sizeof(age), air_s);
      snprintf(_lines[_n++], 40, T(S_AIR_TOTAL_FMT), age);
    }
    reset();
  }
  void openText(const char* name, const char* text) {
    StrHelper::strncpy(_title, name, sizeof(_title));
    _n = 0;
    const char* p = text;
    while (*p && _n < 10) {
      const char* nl = strchr(p, '\n');
      size_t l = nl ? (size_t)(nl - p) : strlen(p);
      while (l > 0 && (p[l - 1] == '\r' || p[l - 1] == ' ')) l--;
      if (l > 0) {
        if (l >= 40) {
          l = 39;
          while (l > 0 && ((uint8_t)p[l] & 0xC0) == 0x80) l--;
        }
        if (l > 0) {
          memcpy(_lines[_n], p, l);
          _lines[_n][l] = 0;
          _n++;
        }
      }
      if (!nl) break;
      p = nl + 1;
    }
    if (_n == 0) snprintf(_lines[_n++], 40, "%s", T(S_EMPTY));
    reset();
  }
};

static RepeaterStatusScreen* repeater_status;

static void onAdminPassword(UITask* task, const char* pwd) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(ui_admin_key, PUB_KEY_SIZE);
  if (!c) { task->showAlert(T(S_NO_TARGET), 1200); return; }
  uint32_t est = 0;
  StrHelper::strncpy(ui_admin_try_pwd, pwd, sizeof(ui_admin_try_pwd));
  int r = the_mesh.uiSendLogin(*c, pwd, est);
  if (r == MSG_SEND_FAILED) {
    task->showAlert(T(S_SEND_FAIL), 1500);
  } else {
    ui_admin_login_pending = true;
    ui_admin_login_until = uiAnswerBy(est);
    task->haptic(UI_HAPTIC_ACK_MS);
    task->showAlert(T(S_SENT), 1000);
  }
}

static void sendAdminCli(UITask* task, const char* cmd) {
  if (!cmd || !cmd[0]) return;
  ContactInfo* c = the_mesh.lookupContactByPubKey(ui_admin_key, PUB_KEY_SIZE);
  if (!c) { task->showAlert(T(S_NO_TARGET), 1200); return; }
  uint32_t est = 0;
  int r = the_mesh.uiSendCliCmd(*c, cmd, est);
  if (r == MSG_SEND_FAILED) {
    task->showAlert(T(S_SEND_FAIL), 1500);
  } else {
    ui_admin_cli_pending = true;
    ui_admin_cli_until = uiAnswerBy(est);
    task->haptic(UI_HAPTIC_ACK_MS);
    task->showAlert(T(S_SENT), 1000);
  }
}

static void doAdminReboot(UITask* task) { sendAdminCli(task, "reboot"); }

class RepeaterAdminScreen : public ListScreen {
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", ui_admin_name); }
  int count() override { return 5; }
  void label(int i, char* buf, size_t n) override {
    static const StrId L[] = { S_LOGIN, S_STATUS, S_SEND_ADV, S_CLI_CMD, S_REBOOT };
    // no check mark in the fonts: the Login row itself says "Logged in" (press logs in again)
    snprintf(buf, n, "%s", T(i == 0 && adminLoggedIn(ui_admin_key) ? S_LOGIN_OK : L[i]));
  }
  bool onEnter(int i) override {
    ContactInfo* c = the_mesh.lookupContactByPubKey(ui_admin_key, PUB_KEY_SIZE);
    if (!c) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
    if (i == 0) {
      AdminPwd* a = adminPwdFor(c->id.pub_key);
      if (a) {   // a password that worked before (until a restart): log in again without typing it
        char pwd[17];
        StrHelper::strncpy(pwd, a->pwd, sizeof(pwd));
        onAdminPassword(_task, pwd);
      } else {
        compose_screen->openPrompt(S_LOGIN_PWD, onAdminPassword, 16);
        _task->push(compose_screen);
      }
    } else if (i == 1) {
      uint32_t tag = 0, est = 0;
      if (the_mesh.uiSendStatusReq(*c, tag, est) == MSG_SEND_FAILED) {
        _task->showAlert(T(S_SEND_FAIL), 1500);
      } else {
        ui_admin_status_tag = tag;
        ui_admin_status_until = uiAnswerBy(est);
        _task->haptic(UI_HAPTIC_ACK_MS);
        _task->showAlert(T(S_TELEM_SENT), 1000);
      }
    } else if (i == 2) {
      sendAdminCli(_task, "advert");
    } else if (i == 3) {
      compose_screen->openPrompt(S_CLI_CMD, sendAdminCli, 48);
      _task->push(compose_screen);
    } else {
      askConfirm(_task, T(S_REBOOT_Q), doAdminReboot);
    }
    return true;
  }
  // hold on Login: type a password, also when one is remembered (e.g. guest -> admin)
  bool onContext(int i) override {
    if (i != 0) return false;
    if (!the_mesh.lookupContactByPubKey(ui_admin_key, PUB_KEY_SIZE)) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
    compose_screen->openPrompt(S_LOGIN_PWD, onAdminPassword, 16);
    _task->push(compose_screen);
    return true;
  }
public:
  RepeaterAdminScreen(UITask* task) : ListScreen(task) { }
  void open(const ContactInfo& c) {
    if (memcmp(ui_admin_key, c.id.pub_key, PUB_KEY_SIZE) != 0) {
      ui_admin_login_pending = false;
      ui_admin_cli_pending = false;
      ui_admin_status_tag = 0;
    }
    memcpy(ui_admin_key, c.id.pub_key, PUB_KEY_SIZE);
    StrHelper::strncpy(ui_admin_name, c.name, sizeof(ui_admin_name));
    reset();
  }
};

static RepeaterAdminScreen* repeater_admin;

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

// pop-up on a contact: write / admin (first for repeaters/rooms), info (with telemetry & trusted), trace, favourite, reset path, block
class ContactActionsScreen : public ListScreen {
  enum Act : uint8_t { ACT_WRITE, ACT_ADMIN, ACT_TRACE, ACT_INFO, ACT_FAV, ACT_RESET, ACT_BLOCK };
  uint8_t _key[PUB_KEY_SIZE];
  char _name[32];
  uint8_t _acts[7];
  int _nacts = 0;
protected:
  void title(char* buf, size_t n) override { snprintf(buf, n, "%s", _name); }
  int count() override { return _nacts; }
  void label(int i, char* buf, size_t n) override {
    ContactInfo* c = the_mesh.lookupContactByPubKey(_key, PUB_KEY_SIZE);
    switch (_acts[i]) {
      case ACT_WRITE: snprintf(buf, n, "%s", T(S_WRITE)); break;
      case ACT_ADMIN: snprintf(buf, n, "%s", T(S_ADMIN)); break;
      case ACT_TRACE: snprintf(buf, n, "%s", T(S_TRACE)); break;
      case ACT_INFO:  snprintf(buf, n, "%s", T(S_INFO)); break;
      case ACT_FAV:   snprintf(buf, n, "%s", T(c && c->isFav() ? S_FAV_YES : S_FAV_NO)); break;
      case ACT_RESET: snprintf(buf, n, "%s", T(S_RESET_PATH)); break;
      default: snprintf(buf, n, "%s", T(S_BLOCK)); break;
    }
  }
  bool onEnter(int i) override {
    _task->pop();
    ContactInfo* c = the_mesh.lookupContactByPubKey(_key, PUB_KEY_SIZE);
    if (!c) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
    switch (_acts[i]) {
      case ACT_WRITE: {
        ComposeTarget t;
        if (!targetForContact(*c, t)) { _task->showAlert(T(S_NO_TARGET), 1200); break; }
        openReplyPick(_task, t);
        break;
      }
      case ACT_ADMIN:
        repeater_admin->open(*c);
        _task->push(repeater_admin);
        break;
      case ACT_TRACE:
        traceContact(_task, *c);
        break;
      case ACT_INFO:
        contact_info->open(c->id.pub_key);
        _task->push(contact_info);
        break;
      case ACT_FAV: {   // favourite on / off: the app shows it too (flags bit 0)
        bool fav = !c->isFav();
        the_mesh.setContactFav(*c, fav);
        _task->haptic(UI_HAPTIC_ACK_MS);
        _task->showAlert(T(fav ? S_FAV_YES : S_FAV_NO), 1000);
        refreshContactsScreen(_key);   // it moves to or from the top
        break;
      }
      case ACT_RESET:
        the_mesh.resetContactPath(*c);
        _task->haptic(UI_HAPTIC_ACK_MS);
        _task->showAlert(T(S_PATH_RESET), 1000);
        break;
#ifdef UI_FILTER
      case ACT_BLOCK: {
        memcpy(confirm_key, c->id.pub_key, PUB_KEY_SIZE);
        char q[64];
        snprintf(q, sizeof(q), T(S_BLOCK_Q_FMT), c->name);
        askConfirm(_task, q, doBlockContact);
        break;
      }
#endif
    }
    return true;
  }
public:
  ContactActionsScreen(UITask* task) : ListScreen(task) { _name[0] = 0; }
  void open(const ContactInfo& c) {
    memcpy(_key, c.id.pub_key, PUB_KEY_SIZE);
    StrHelper::strncpy(_name, c.name, sizeof(_name));
    _nacts = 0;
    if (c.type == ADV_TYPE_REPEATER) {
      _acts[_nacts++] = ACT_ADMIN;
      _acts[_nacts++] = ACT_TRACE;
      _acts[_nacts++] = ACT_INFO;
    } else if (c.type == ADV_TYPE_ROOM) {
      _acts[_nacts++] = ACT_ADMIN;
      _acts[_nacts++] = ACT_WRITE;
      _acts[_nacts++] = ACT_INFO;
      _acts[_nacts++] = ACT_TRACE;
    } else {
      _acts[_nacts++] = ACT_WRITE;
      _acts[_nacts++] = ACT_INFO;
      _acts[_nacts++] = ACT_TRACE;
    }
    _acts[_nacts++] = ACT_FAV;
    _acts[_nacts++] = ACT_RESET;
#ifdef UI_FILTER
    _acts[_nacts++] = ACT_BLOCK;
#endif
    reset();
  }
};

static ContactActionsScreen* contact_actions;

// Contacts: chat and room contacts by name or by last heard. Sorted by name it has a row of first
// letters on top: turn left from the first entry to reach it, press to pick a letter, press again
// to jump to the first name with that letter. Press = write (a repeater: Admin, a sensor: Info), hold = more.
// Repeaters and sensors come after the people, as their own group with a tower in the letter row (Petko 2026-12-19).
class ContactsScreen : public ListScreen {
  struct Entry { uint8_t pub_prefix[6]; uint32_t lastmod; char key[14]; uint8_t type; bool fav; };   // by key: the table can change while open
  struct Group { char label[3]; uint16_t first; };   // label "\x01" = the favourites (star), "\x02" = repeaters (tower)
  int _num_favs = 0;
  bool _any_icon = false;   // a favourite, room, repeater or sensor in the list: only then the icon column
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
  static bool isInfra(uint8_t type) { return type == ADV_TYPE_REPEATER || type == ADV_TYPE_SENSOR; }
  bool before(const Entry& a, const Entry& b) const {
    if (a.fav != b.fav) return a.fav;   // favourites first, each part sorted as usual
    bool ia = !a.fav && isInfra(a.type), ib = !b.fav && isInfra(b.type);
    if (ia != ib) return ib;   // then the people and rooms, the repeaters and sensors last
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
  // no icon for a person (names keep their width); the column only when some row has one
  bool hasIcons() override { return _any_icon; }
  const uint8_t* icon(int i) override {
    if (_contacts[i].fav) return icon_star;
    switch (_contacts[i].type) {
      case ADV_TYPE_REPEATER: return icon_tower;
      case ADV_TYPE_ROOM: return icon_hash;
      case ADV_TYPE_SENSOR: return icon_radio;
      default: return NULL;
    }
  }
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
      if (_groups[i].label[0] == 1 || _groups[i].label[0] == 2) {
        d.drawXbm(x + (CELL_W - 8) / 2, (ROW_TOP - 1 - 8) / 2, _groups[i].label[0] == 1 ? icon_star : icon_tower, 8, 8);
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
    if (c->type == ADV_TYPE_REPEATER) {
      repeater_admin->open(*c);
      _task->push(repeater_admin);
      return true;
    }
    if (c->type == ADV_TYPE_SENSOR) {
      contact_info->open(c->id.pub_key);
      _task->push(contact_info);
      return true;
    }
    ComposeTarget t;
    if (!targetForContact(*c, t)) { _task->showAlert(T(S_NO_TARGET), 1200); return true; }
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
    if (_contacts == NULL) { _num_groups = 0; _num_favs = 0; _any_icon = false; _bar = BAR_OFF; reset(); return; }
    ContactInfo c;
    int total = the_mesh.getNumContacts() + MAX_ANON_CONTACTS;   // indices include the anonymous slots
    for (int i = MAX_ANON_CONTACTS; i < total && _num_contacts < MAX_CONTACTS; i++) {
      if (the_mesh.getContactByIdx(i, c) && !the_mesh.isContactBlocked(c)) {
        Entry& e = _contacts[_num_contacts++];
        memcpy(e.pub_prefix, c.id.pub_key, sizeof(e.pub_prefix));
        e.lastmod = c.lastmod;
        e.type = c.type;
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
    _any_icon = false;
    for (int i = 0; i < _num_contacts; i++) if (_contacts[i].fav || _contacts[i].type != ADV_TYPE_CHAT) _any_icon = true;
    for (int i = 0; i < _num_contacts && _num_groups < (int)(sizeof(_groups) / sizeof(_groups[0])); i++) {
      char l[3];
      if (_contacts[i].fav) { l[0] = 1; l[1] = 0; _num_favs++; }
      else if (isInfra(_contacts[i].type)) { l[0] = 2; l[1] = 0; }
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
  // unmute first: the mute entry is keyed on the channel secret, which is gone once the slot is cleared
  bool was_muted = idx >= 0 && task->isChannelMuted(idx);
  if (was_muted) task->setChannelMuted(idx, false);
  bool deleted = idx >= 0 && the_mesh.setChannelAndSave(idx, empty);
  if (!deleted && was_muted) task->setChannelMuted(idx, true);   // no-op if the slot was cleared anyway
  if (deleted) {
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

