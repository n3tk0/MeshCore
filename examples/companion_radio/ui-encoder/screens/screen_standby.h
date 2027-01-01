// Part of UITask.cpp, included there in one translation unit: standby, status bar, status cards.
// Not a standalone header: it relies on the includes, macros and statics above its
// #include line in UITask.cpp, and has no include guard.
// ---------------------------------------------------------------- standby: status bar + read-only status cards

// last packet heard, for the signal bars
static uint32_t rx_count_seen = 0;
static unsigned long rx_at = 0;
static float rx_snr = 0;
static bool rx_any = false;

// the activity dot in the status row: lit for a moment after a packet goes out (filled) or comes in (ring)
#define ACT_BLINK_MILLIS 600
static uint32_t tx_count_seen = 0;
static unsigned long act_at = 0;
static bool act_tx = false, act_on = false;

// true = a packet came in or went out since the last call (the status row should show it)
static bool trackReception() {
  bool changed = false;
  uint32_t n = radio_driver.getPacketsRecv();
  if (n != rx_count_seen) {
    rx_count_seen = n;
    rx_at = millis();
    rx_snr = radio_driver.getLastSNR();
    rx_any = true;
    act_at = millis(); act_tx = false; act_on = changed = true;
  }
  uint32_t t = radio_driver.getPacketsSent();
  if (t != tx_count_seen) {
    tx_count_seen = t;
    act_at = millis(); act_tx = true; act_on = changed = true;   // a send wins over a reception at the same time
  }
  return changed;
}

// milliseconds the activity dot stays lit (0 = off)
static unsigned long activityLeft() {
  if (!act_on) return 0;
  unsigned long age = millis() - act_at;
  if (age >= ACT_BLINK_MILLIS) { act_on = false; return 0; }
  return ACT_BLINK_MILLIS - age;
}

static bool isCharging() { return board.isExternalPowered(); }

static bool rangeRunning();   // the range test (Network) is on: an icon in the status row
static uint8_t currentProfile();

class StandbyScreen : public UIScreen {
  UITask* _task;
  NodePrefs* _prefs;
  uint8_t _card = 0;
#ifdef TELEMETRY_HISTORY
  uint8_t _batt_page = 0;
#endif
  unsigned long _since = 0;
  AdvertPath _recent[3];
  enum { SUMMARY, RECENT, RADIO, BATTERY,
#if ENV_INCLUDE_GPS == 1
    GPS,
#endif
    CARDS };

  // status row: card icon or unread count on the left; signal, Bluetooth, charging, battery on the right
  void renderHeader(DisplayDriver& d) {
    d.setColor(UIColor::title_txt);
    int unread = _task->unreadCount();
    // the left icon (and the unread count on the summary card) stays clear: an icon that does not
    // fit is left out, the less important ones (range test, repeat, signal bars) first
    int min_x = 18;
    char cnt[8] = "";
    bool mention = false;   // an unread message names this node: the @ badge after the count
    if (_card == SUMMARY && unread > 0) {
      snprintf(cnt, sizeof(cnt), unread > 99 ? "99+" : "%d", unread);
      min_x += d.getTextWidth(cnt) + 2;
      for (int i = 0; i < _task->historyCount() && !mention; i++) {
        UIMsgEntry* e = _task->historyAt(i);
        mention = e->unread && e->mention;
      }
      if (mention) min_x += 18;
    }
    int x = d.width() - 24;
    drawBattery(d, x, 2, battPercent(_task->battMilliVolts()));
    // radio activity: a 5x5 dot left of the battery, filled = sent, ring = heard (its 6 px stay reserved, so the
    // icons do not jump while it blinks)
    x -= 6;
    if (activityLeft() > 0) {
      if (act_tx) d.fillRect(x, 5, 5, 5);
      else d.drawRect(x, 5, 5, 5);
    }
    if (isCharging()) { x -= 16; drawIcon2(d, x, 0, icon_bolt); }
    if (_task->isBluetoothEnabled()) { x -= 16; drawIcon2(d, x, 0, icon_bt); }
    if (!the_mesh.isTxAllowed()) {   // crossed-out "TX": receive only
      x -= 2 * CW + 4;
      d.setCursor(x, TEXT_DY);
      d.print("TX");
      d.fillRect(x - 1, 7, 2 * CW + 1, 2);
    }
    if (the_mesh.signalShown() && x - 2 * (LINK_W + 2) >= min_x) {   // off, or TX off: no trace, no bars
      int8_t out4, in4;
      bool known = the_mesh.signalReading(out4, in4);
      x -= LINK_W + 2; drawLink(d, x, 0, false, known, in4);
      x -= LINK_W + 2; drawLink(d, x, 0, true, known, out4);
    }
    if (rangeRunning() && x - 16 >= min_x) { x -= 16; drawIcon2(d, x, 0, icon_range); }
    if (_prefs->isRepeatEn() && x - 16 >= min_x) { x -= 16; drawIcon2(d, x, 0, icon_tower); }   // repeat on (emergencies)
    if (_task->isQuietNow() && x - 16 >= min_x) { x -= 16; drawIcon2(d, x, 0, icon_moon); }   // quiet hours now
    if (_card == SUMMARY) {
      if (unread > 0) {
        drawIcon2(d, 0, 0, icon_mail);
        int cw = d.getTextWidth(cnt);
        if (18 + cw <= x - 2) {
          d.setCursor(18, TEXT_DY);
          d.print(cnt);
          if (mention && 18 + cw + 2 + 16 <= x - 2) drawIcon2(d, 18 + cw + 2, 0, icon_at);
        }
      }
    } else {
      static const uint8_t* const ICONS[] = { NULL, icon_person, icon_radio, icon_batt,
#if ENV_INCLUDE_GPS == 1
        icon_pin,
#endif
      };
      drawIcon2(d, 0, 0, ICONS[_card]);
    }
  }

  void renderDots(DisplayDriver& d) {
    if (_prefs->ui_dots == DOTS_NONE) return;
    for (int i = 0; i < CARDS; i++) {
      if (_prefs->ui_dots == DOTS_RIGHT) {
        int x = d.width() - 3, y = HOME_TOP + (ui_height - HOME_TOP - CARDS * 8) / 2 + i * 8;
        if (i == _card) d.fillRect(x, y, 3, 5); else d.fillRect(x + 1, y + 1, 1, 3);
      } else {
        int x = d.width() / 2 - CARDS * 5 + i * 10;
        if (i == _card) d.fillRect(x, 62, 6, 2); else d.fillRect(x + 2, 62, 2, 2);
      }
    }
  }

  // the bottom row, above the page dots
  // the status row keeps the large size (16 px); the cards below it follow Settings > Display > Home font
  static const int HOME_TOP = 16;
  int bottomY() const { return ui_height - LH - (_prefs->ui_dots == DOTS_BOTTOM ? 4 : 0); }
  int contentRows() const { return (bottomY() + LH - HOME_TOP) / LH; }
  void homeSize(DisplayDriver& d) const { useSize(d, SIZE_LARGE - _prefs->ui_home_sz % 4); }
  int cols(DisplayDriver& d) const { return (_prefs->ui_dots == DOTS_RIGHT ? d.width() - 5 : d.width()) / CW; }

  bool renderSummary(DisplayDriver& d) {
    bool scrolling = false;
    char buf[200];
    int unread = _task->unreadCount();
    int w = cols(d) * CW;
    int by = bottomY();

    // the clock, 4x ("~" in the bottom row = time taken from an advert)
    uint32_t now = rtc_clock.getCurrentTime();
    if (now >= VALID_EPOCH) {
      uint32_t local = ui::localTime(now, _prefs->tz_offset, _prefs->ui_dst);
      snprintf(buf, sizeof(buf), "%02lu:%02lu", (unsigned long)((local / 3600) % 24), (unsigned long)((local / 60) % 60));
    } else {
      snprintf(buf, sizeof(buf), "--:--");
    }
    drawHomeBig(d, w / 2, HOME_TOP, by, buf);
    uint8_t prof = currentProfile();
    if (prof != ui::PROF_NORMAL && prof < ui::PROF_COUNT) {
      static const char* const TAGS[ui::PROF_COUNT] = { "", "QUI", "STL", "SOS" };
      useSize(d, SIZE_TINY);
      fillPill(d, 0, HOME_TOP + 1, 22, 10);
      d.setColor(COLOR_BLACK);
      d.drawTextCentered(11, HOME_TOP + 2, TAGS[prof]);
      d.setColor(UIColor::primary_txt);
      homeSize(d);
    }
    int max_chars = w / CW;
    if (now >= VALID_EPOCH && the_mesh.isClockApprox()) {
      d.drawTextRightAlign(w, by + TEXT_DY, "~");
      max_chars--;
    }

    // bottom row: the newest unread message (inverted for a few seconds after it arrives), else
    // the pairing PIN, the phone, or the last node heard
    UIMsgEntry* m = NULL;
    for (int i = 0; unread > 0 && i < _task->historyCount(); i++) {
      UIMsgEntry* e = _task->historyAt(i);
      if (e->unread) { m = e; break; }
    }
    if (m) {
      snprintf(buf, sizeof(buf), "%s: %s", m->from, m->text);
      bool fresh = millis() - _task->lastNewMsgAt() < NEW_MSG_HIGHLIGHT;
      if (fresh) {
        d.fillRect(0, by, w, LH);
        d.setColor(COLOR_BLACK);
        scrolling = true;
      }
      if (drawMarquee(d, 0, by + TEXT_DY, buf, max_chars, _task->lastNewMsgAt(), true)) scrolling = true;
      d.setColor(UIColor::primary_txt);
      return scrolling;
    }
    if (_task->isBluetoothEnabled() && !_task->hasConnection() && the_mesh.getBLEPin() != 0) {
      snprintf(buf, sizeof(buf), "PIN %06lu", (unsigned long)the_mesh.getBLEPin());
    } else if (_task->hasConnection()) {
      snprintf(buf, sizeof(buf), "%s", T(S_PHONE));
    } else if (the_mesh.getRecentlyHeard(_recent, 1) > 0 && _recent[0].name[0]) {
      char age[12];
      ageOf(age, sizeof(age), _recent[0].recv_timestamp);
      snprintf(buf, sizeof(buf), T(S_HEARD_FMT), _recent[0].name, age);
    } else {
      buf[0] = 0;
    }
    if (drawMarquee(d, 0, by + TEXT_DY, buf, max_chars, _since, true)) scrolling = true;
    return scrolling;
  }

  // rows below the status row (3 at large/medium, more in smaller home fonts)
  int rowY(int r) const {
    int rows = contentRows();
    int div = rows >= 3 ? rows - 1 : 2;
    return HOME_TOP + r * (bottomY() - HOME_TOP) / div;
  }

  void renderRecent(DisplayDriver& d) {
    int w = cols(d) * CW;
    int n = the_mesh.getRecentlyHeard(_recent, 3);
    char age[12];
    int row = 0;
    for (int i = 0; i < n; i++) {
      if (_recent[i].name[0] == 0) continue;
      ageOf(age, sizeof(age), _recent[i].recv_timestamp);
      int y = rowY(row++) + TEXT_DY;
      int age_chars = utf8Len(age);
      drawMarquee(d, 0, y, _recent[i].name, w / CW - (age_chars ? age_chars + 1 : 0), 0, false);
      d.drawTextRightAlign(w, y, age);
    }
    if (row == 0) drawLines(d, HOME_TOP, contentRows(), T(S_NOBODY), 2);
  }

  void renderRadio(DisplayDriver& d) {
    char buf[40];
    snprintf(buf, sizeof(buf), "%.3f", _prefs->freq);
    d.setCursor(0, rowY(0) + TEXT_DY); d.print(buf);
    // time on air of a 32-byte packet, with the preamble MeshCore really sends (32 symbols at SF<=8, else 16)
    uint32_t toa = ui::loraAirtimeMs(_prefs->sf, _prefs->bw, _prefs->cr, 32, _prefs->sf <= 8 ? 32 : 16);
    char bw[10];
    ui::formatBw(bw, sizeof(bw), _prefs->bw);
    snprintf(buf, sizeof(buf), "SF%d BW%s", _prefs->sf, bw);
    d.setCursor(0, rowY(1) + TEXT_DY); d.print(buf);
    int8_t out4, in4;
    if (the_mesh.signalReading(out4, in4)) {   // the trace to a repeater next to us, as in the app
      // the arrows are 16 px tall: bottom-aligned with the text row, so they stay on screen in the smaller home fonts
      int x = 0, y = rowY(2), ya = y + LH - 16;
      drawArrow(d, x, ya, true);
      fmtSnr(buf, sizeof(buf), out4);
      d.setCursor(x + 5, y + TEXT_DY); d.print(buf);
      x = 5 + 4 * CW + 6;
      drawArrow(d, x, ya, false);
      fmtSnr(buf, sizeof(buf), in4);
      d.setCursor(x + 5, y + TEXT_DY); d.print(buf);
    } else {
      if (rx_any) snprintf(buf, sizeof(buf), "SNR %.1f", rx_snr);
      else snprintf(buf, sizeof(buf), "TX %ddBm", _prefs->tx_power_dbm);
      d.setCursor(0, rowY(2) + TEXT_DY); d.print(buf);
    }
    if (contentRows() >= 4 && toa > 0) {   // one labelled row, only where there is room (Petko 2026-12-19)
      snprintf(buf, sizeof(buf), "ToA 32B %lums", (unsigned long)toa);
      d.setCursor(0, rowY(3) + TEXT_DY); d.print(buf);
    }
  }

  void renderBattery(DisplayDriver& d) {
    char buf[40];
    int w = cols(d) * CW;
    uint16_t mv = _task->battMilliVolts();
    snprintf(buf, sizeof(buf), "%d%%", battPercent(mv));
    drawHomeBig(d, w / 2, HOME_TOP, bottomY(), buf);
#ifdef TELEMETRY_HISTORY
    // how long it lasts at the rate it fell over the last hours (none while charging); the row
    // holds 10 characters, so the voltage loses a digit then
    int h = isCharging() ? -1 : the_mesh.getHistory().hoursLeft();
    if (h >= 0) {
      int n = snprintf(buf, sizeof(buf), "%d.%dV ", mv / 1000, (mv % 1000) / 100);
      if (h >= 48) snprintf(buf + n, sizeof(buf) - n, T(S_LEFT_DH_FMT), h / 24, h % 24);
      else snprintf(buf + n, sizeof(buf) - n, T(S_LEFT_H_FMT), h);
    } else
#endif
    snprintf(buf, sizeof(buf), "%d.%02d V", mv / 1000, (mv % 1000) / 10);
    d.drawTextCentered(w / 2, bottomY() + TEXT_DY, buf);
  }

#ifdef TELEMETRY_HISTORY
  // the battery over the last 24 hours, every 10 minutes: a line from 0 to 100 %
  void renderBatteryGraph(DisplayDriver& d) {
    const TelemetryHistory& h = the_mesh.getHistory();
    int w = cols(d) * CW;
    int top = HOME_TOP + 2, bottom = bottomY() - 2;
    int n = h.count(0);
    int lo = 101, hi = -1, px = -1, py = -1;
    for (int i = 0; i < n; i++) {
      int16_t p = h.at(0, i)->v[TH_F_BATT_PCT];
      if (p == TH_NONE) { px = -1; continue; }   // the node was off: a gap
      if (p < lo) lo = p;
      if (p > hi) hi = p;
      // the newest sample at the right edge; a full day fills the width
      int x = w - 1 - (n - 1 - i) * (w - 1) / (TH_DAY_SLOTS - 1);
      int y = bottom - p * (bottom - top) / 100;
      if (px >= 0) {   // joined to the one before: a vertical run at most, the steps are small
        int y0 = py < y ? py : y, y1 = py < y ? y : py;
        d.fillRect(x, y0, 1, y1 - y0 + 1);
        if (x - px > 1) d.fillRect(px + 1, py, x - px - 1, 1);
      } else {
        d.fillRect(x, y, 1, 1);
      }
      px = x; py = y;
    }
    for (int x = 0; x < w; x += 4) d.fillRect(x, bottom, 1, 1);   // the 0 % line, dotted
    d.setColor(UIColor::title_txt);
    big(d);   // the status row is always large
    d.setCursor(18, TEXT_DY);   // next to the card icon in the status row
    d.print(T(S_HIST_24H));
    homeSize(d);
    d.setColor(UIColor::primary_txt);
    char buf[24];
    if (hi < 0) snprintf(buf, sizeof(buf), "%s", T(S_NO_HISTORY));
    else if (lo == hi) snprintf(buf, sizeof(buf), "%d%%", lo);
    else snprintf(buf, sizeof(buf), "%d-%d%%", lo, hi);
    d.drawTextCentered(w / 2, bottomY() + TEXT_DY, buf);
  }
#endif

#if ENV_INCLUDE_GPS == 1
  uint8_t _gps_page = 0;
  void renderGPS(DisplayDriver& d) {
    char buf[40], grid[8];
    LocationProvider* nmea = sensors.getLocationProvider();
    bool gps_on = nmea != NULL && _task->getGPSState();
    bool live = gps_on && nmea->isValid();
    LocationProvider::LastFix last = nmea ? nmea->getLastFix() : LocationProvider::LastFix();
    double lat = 0, lon = 0;
    long alt = 0;
    const char* tag = NULL;
    double plat, plon;
    uint32_t page = UINT32_MAX;
#ifdef NO_PHONE_LOCATION
    bool phone = false;
#else
    bool phone = !live && the_mesh.phoneFix(plat, plon, page) && !(last.valid && nmea->getLastFixAge() < page);
#endif
    if (live) {
      lat = nmea->getLatitude() / 1000000.0;
      lon = nmea->getLongitude() / 1000000.0;
      alt = nmea->getAltitude() / 1000;
    } else if (phone) {   // from the phone (our app): newer than our last fix
      lat = plat;
      lon = plon;
      tag = T(S_POS_PHONE);
    } else if (last.valid) {
      lat = last.latitude / 1000000.0;
      lon = last.longitude / 1000000.0;
      alt = last.altitude / 1000;
      tag = T(S_POS_LAST);
    } else if (_prefs->node_lat != 0 || _prefs->node_lon != 0) {
      lat = _prefs->node_lat;
      lon = _prefs->node_lon;
      tag = T(S_POS_SAVED);
    }
    if (!gps_on && tag == NULL) {
      drawLines(d, HOME_TOP, contentRows(), nmea == NULL ? T(S_NO_GPS) : T(S_GPS_OFF), 2);
      return;
    }
    if (_gps_page == 1 && (live || tag != NULL)) {
      ui::maidenhead(grid, sizeof(grid), lat, lon);
      snprintf(buf, sizeof(buf), T(S_GRID_FMT), grid);
      d.setCursor(0, rowY(0) + TEXT_DY); d.print(buf);
      if (live || (last.valid && !phone)) {
        snprintf(buf, sizeof(buf), T(S_ALT_FMT), (int)alt);
        if (last.fixMode == 2 || last.fixMode == 3) snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " %uD", last.fixMode);
      } else {
        snprintf(buf, sizeof(buf), "%s", tag);
      }
      d.setCursor(0, rowY(1) + TEXT_DY); d.print(buf);
      uint32_t age = nmea ? nmea->getLastFixAge() : UINT32_MAX;
      if (phone) {
        char ab[12];
        formatAge(ab, sizeof(ab), page);
        snprintf(buf, sizeof(buf), T(S_FROM_PHONE_FMT), ab);
      } else if (age != UINT32_MAX) {
        char ab[12];
        formatAge(ab, sizeof(ab), age);
        snprintf(buf, sizeof(buf), T(S_FIX_AGE_FMT), ab);
      } else {
        snprintf(buf, sizeof(buf), "%s", tag ? tag : T(S_NOFIX));
      }
      d.setCursor(0, rowY(2) + TEXT_DY); d.print(buf);
      return;
    }
    if (gps_on) {
      snprintf(buf, sizeof(buf), T(S_SAT_FMT), (int)nmea->satellitesCount());
      if (!live) snprintf(buf + strlen(buf), sizeof(buf) - strlen(buf), " %s", tag ? tag : T(S_NOFIX));
    } else {
      snprintf(buf, sizeof(buf), "%s", tag);
    }
    d.setCursor(0, rowY(0) + TEXT_DY); d.print(buf);
    snprintf(buf, sizeof(buf), "%.5f", lat);
    d.setCursor(0, rowY(1) + TEXT_DY); d.print(buf);
    snprintf(buf, sizeof(buf), "%.5f", lon);
    d.setCursor(0, rowY(2) + TEXT_DY); d.print(buf);
    if (contentRows() >= 4 && (live || tag != NULL)) {
      ui::maidenhead(grid, sizeof(grid), lat, lon);
      snprintf(buf, sizeof(buf), T(S_GRID_FMT), grid);
      d.setCursor(0, rowY(3) + TEXT_DY); d.print(buf);
    }
  }
#endif

public:
  StandbyScreen(UITask* task, NodePrefs* prefs) : _task(task), _prefs(prefs) { _since = millis(); }

  void showSummary() {
    _card = SUMMARY;
    _since = millis();
    prof_pending = -1;
    if (antenna_screen) antenna_screen->clear();
  }

  int render(DisplayDriver& d) override {
    big(d);
    renderHeader(d);
    homeSize(d);
    d.setColor(UIColor::primary_txt);
    bool scrolling = false;
    switch (_card) {
      case SUMMARY: scrolling = renderSummary(d); break;
      case RECENT: renderRecent(d); break;
      case RADIO: renderRadio(d); break;
      case BATTERY:
#ifdef TELEMETRY_HISTORY
        if (_batt_page == 1) renderBatteryGraph(d);
        else
#endif
        renderBattery(d);
        break;
#if ENV_INCLUDE_GPS == 1
      case GPS: renderGPS(d); break;
#endif
    }
    renderDots(d);
    // nothing moves: the clock shows minutes, so a slow refresh is enough (saves I2C traffic); a lit activity
    // dot comes back to go dark
    unsigned long act = activityLeft();
    int next = scrolling ? MARQUEE_STEP_MILLIS : 10000;
    if (act > 0 && (unsigned long)next > act + 20) next = act + 20;
    return next;
  }

  bool handleInput(char c) override;
};

static StandbyScreen* standby;

// press on standby: the newest unread message when there is one, otherwise the main menu.
// The screens under it (menu, conversations, thread) make Back walk up naturally.
bool StandbyScreen::handleInput(char c) {
  if (c == KEY_NEXT) { _card = (_card + 1) % CARDS; _since = millis(); return true; }
  if (c == KEY_PREV) { _card = (_card + CARDS - 1) % CARDS; _since = millis(); return true; }
  if (c == KEY_ENTER) {
#ifdef TELEMETRY_HISTORY
    // Battery / GPS cards: Enter always turns the page (Petko 2026-12-19); the menu opens from the other cards
    if (_card == BATTERY) { _batt_page ^= 1; return true; }
#endif
#if ENV_INCLUDE_GPS == 1
    if (_card == GPS) { _gps_page ^= 1; return true; }
#endif
    main_menu->reset();
    _task->push(main_menu);
    for (int i = 0; i < _task->historyCount(); i++) {
      UIMsgEntry* m = _task->historyAt(i);
      if (!m->unread) continue;
      conversations->reset();
      _task->push(conversations);
      thread_screen->open(m->seq);
      _task->push(thread_screen);
      break;
    }
    return true;
  }
  if (c == KEY_CONTEXT_MENU) { quick_menu->reset(); _task->push(quick_menu); return true; }
  // joystick shortcuts: up = the newest message, down = contacts (the quick menu is hold on the joystick press, as with the
  // other inputs; the Network menu is in the main menu)
  // (Back walks up through the main menu, as after Enter)
  if (c == KEY_UP) {
    UIMsgEntry* m = _task->historyAt(0);
    if (!m) { _task->showAlert(T(S_EMPTY), 800); return true; }
    main_menu->reset();
    _task->push(main_menu);
    conversations->reset();
    _task->push(conversations);
    thread_screen->open(m->seq);
    _task->push(thread_screen);
    return true;
  }
  if (c == KEY_DOWN) {
    main_menu->reset();
    _task->push(main_menu);
    contacts_screen->open();
    _task->push(contacts_screen);
    return true;
  }
  // left / right browse the status cards, as turning does
  if (c == KEY_LEFT || c == KEY_RIGHT) return handleInput(c == KEY_RIGHT ? KEY_NEXT : KEY_PREV);
  return false;   // Back: UITask turns the screen off
}

