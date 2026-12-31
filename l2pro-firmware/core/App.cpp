// SPDX-License-Identifier: GPL-3.0-only
#include "App.h"
#include "Menu.h"
#include "Voice.h"
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace l2 {

static const char* const READY[] = {"Добре", "Идвам", "Тръгвам", "Закъснявам", "Къде си?", "Тук съм", "Обади се", "Благодаря"};
static const uint32_t OFF_MS[] = {15000, 30000, 60000, 300000};
static constexpr int MAX_PEOPLE = 350;
static constexpr int SLIDER_X = 58, SLIDER_R = 74;   // the bars in the quick settings
static constexpr uint32_t TOAST_MS = 2500, LOCK_MS = 8000, SLIDE_MS = 160, ENTER_MS = 200, BUMP_MS = 350, OK_MS = 500, BLINK_MS = 250, SEARCH_MS = 6000, WARN_MS = 5000, FRAME_MS = 66, UNDO_MS = 3000, DOUBLE_MS = 450, ANSWER_MS = 8000, GPS_NEXT_MS = 4000;

// ---------------------------------------------------------------- time and place

Ymd ymd(uint32_t local) {   // civil from days
  int z = local / 86400, wd = (z + 4) % 7;
  z += 719468;
  int era = z / 146097, doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
  return {yoe + era * 400 + (m <= 2), m, d, wd};
}
bool sunTimes(uint32_t utc, float lat, float lon, int& rise, int& set) {
  const float R = 0.01745329f;
  float n = (float)(utc / 86400) - 10957.5f + 0.0008f - lon / 360;   // days since 2000-01-01 12:00
  float M = fmodf(357.5291f + 0.98560028f * n, 360) * R;
  float C = 1.9148f * sinf(M) + 0.02f * sinf(2 * M);
  float l = fmodf(M / R + C + 180 + 102.9372f, 360) * R;
  float noon = 720 - lon * 4 + (0.0053f * sinf(M) - 0.0069f * sinf(2 * l)) * 1440;
  float dec = asinf(sinf(l) * sinf(23.44f * R));
  float cw = (sinf(-0.833f * R) - sinf(lat * R) * sinf(dec)) / (cosf(lat * R) * cosf(dec));
  if (cw < -1 || cw > 1) return false;
  float w = acosf(cw) / R * 4;
  rise = (int)(noon - w); set = (int)(noon + w);
  return true;
}
bool App::dark() const {
  if (set.theme) return set.theme == 2;
  uint32_t t = _h.now();
  if (!t) return false;
  float lat = 42.7f, lon = 25.3f;   // the middle of Bulgaria until the GPS knows better
  _h.position(lat, lon);
  int r, s, m = t / 60 % 1440;
  if (!sunTimes(t, lat, lon, r, s)) return false;
  auto in = [](int m, int a, int b) { return a <= b ? m >= a && m < b : m >= a || m < b; };
  return !in(m, (r + 1440) % 1440, (s + 1440) % 1440);
}
std::string App::when(uint32_t ts, bool with_time) const {
  uint32_t now = _h.now();
  if (!ts) return "";
  uint32_t l = ts + _h.tzOffset(ts), n = now + _h.tzOffset(now);
  char hm[8], b[32];
  snprintf(hm, sizeof(hm), "%u:%02u", (unsigned)(l / 3600 % 24), (unsigned)(l / 60 % 60));
  if (l / 86400 == n / 86400) return hm;
  Ymd d = ymd(l);
  if (l / 86400 + 1 == n / 86400) snprintf(b, sizeof(b), with_time ? L("вчера, %s") : L("вчера"), hm);
  else snprintf(b, sizeof(b), with_time ? "%d.%02d, %s" : "%d.%02d", d.d, d.m, hm);
  return b;
}
std::string App::ago(uint32_t ts) const {
  uint32_t now = _h.now();
  if (!ts || !now) return "";
  uint32_t s = now > ts ? now - ts : 0;
  char b[32];
  if (s < 60) return L("сега");
  if (s < 3600) snprintf(b, sizeof(b), L("преди %u мин"), (unsigned)(s / 60));
  else if (s < 86400) snprintf(b, sizeof(b), L("преди %u ч"), (unsigned)(s / 3600));
  else if (s < 172800) return L("вчера");
  else snprintf(b, sizeof(b), L("преди %u дни"), (unsigned)(s / 86400));
  return b;
}
std::string App::distance(float lat, float lon, std::string* dir) const {
  float a, o;
  if (!_h.position(a, o)) return "";
  const float R = 0.01745329f;
  float dy = (lat - a) * 111.2f, dx = (lon - o) * 111.2f * cosf((lat + a) / 2 * R), d = sqrtf(dx * dx + dy * dy);
  if (dir) {
    static const char* const D[] = {"север", "североизток", "изток", "югоизток", "юг", "югозапад", "запад", "северозапад"};
    *dir = d < 0.02f ? L("тук") : L(D[(int)(atan2f(dx, dy) / R / 45 + 8.5f) % 8]);
  }
  char b[24];
  if (d < 1) snprintf(b, sizeof(b), L("%d м"), (int)(d * 100 + .5f) * 10);
  else if (d < 10) { int t = (int)(d * 10 + .5f); snprintf(b, sizeof(b), L("%d,%d км"), t / 10, t % 10); }
  else snprintf(b, sizeof(b), L("%d км"), (int)(d + .5f));
  return b;
}

// ---------------------------------------------------------------- state

void App::begin(uint32_t ms) { _ms = _input = ms; _lost = _h.startNews(); _toast[0] = 0; memset(_sug, 0, sizeof(_sug)); _h.applySettings(set);
  if (set.pin_on) { _need_pin = true; pinWait(); go(S_LOCK); } else if (!set.tested) { _test_back = S_HOME; go(S_FIRST); } else go(S_HOME);   // the very first start: the language, then the check of the hardware
  if (set.sos || set.share_until || set.back_state || set.team_on) gpsNeed();   // went on when the device started again
}

int App::animLevel() { int b = _h.battery(); return set.anim >= 2 ? 0 : set.anim == 1 || (b >= 0 && b < 15) ? 1 : 2; }
int App::ease(uint32_t at, uint32_t dur) {
  uint32_t t = _ms - at;
  if (!at || t >= dur || animLevel() < 2) return 1000;
  _moving = true;
  float x = 1 - (float)t / dur;
  return (int)(1000 * (1 - x * x * x));
}
void App::finishAnim() { _slide = 0; _slide_at = _nav_at = _enter_at = _bump_at = _ok_at = _tx_at = _rx_at = 0; _vel = 0; _dirty = true; if (_late) readLate(); }
void App::loadPeople() { _ppl.resize(MAX_PEOPLE); _ppl.resize(_h.people(_ppl.data(), MAX_PEOPLE)); }
static int depth(Screen s, bool picking) {
  switch (s) {
    case S_HOME: case S_CHATS: case S_MAP: case S_MORE: return 0;
    case S_PEOPLE: return picking ? 2 : 0;
    case S_READY: case S_GROUP: case S_RADIO: case S_CONTACT: return 2;
    case S_MSG: return 2;
    case S_COLOR: case S_HIDDEN: case S_ANSWERS: case S_RANGE: case S_REP: return 3;
    case S_REP_SET: case S_REP_CLI: case S_REP_NEAR: case S_UP: case S_UP_RUN: case S_UP_CFG: return 4;
    case S_UP_GET: case S_UP_KEPT: case S_UP_VERS: case S_UP_ASK: case S_WIFI: return 5;
    case S_UP_CHANNEL: return 6;
    case S_PLACES: case S_WHERE: return 2;
    case S_MAPS: return 3;
    case S_MAPINFO: case S_CHOICE: return 4;
    case S_TEST: case S_VERSION: case S_COPY: case S_CRASH: case S_ERASE: case S_CLOCK: case S_SKY: case S_QR: case S_SLOTS: case S_WEB: case S_GETMAP: case S_USB: case S_LAYOUT: case S_REGION: return 3;
    case S_LOST: return 1;
    case S_TEST_SOUND: case S_TEST_TOUCH: case S_TEST_KEYS: return 4;
    case S_SOS: return 2;
    case S_PICKFN: case S_DIAG: case S_PROFILE: return 4;
    case S_PICKSITE: return 3;
    case S_KEYS: case S_ASK: case S_PIN: case S_JOB: case S_EMPTY: return 5;
    default: return 1;
  }
}
void App::go(Screen s) {
  if (_need_pin && s != S_LOCK && s != S_PIN && s != S_TALK && !(s == S_SOS && sosOn()) && s != S_EMPTY && !(s == S_MAP && _map_lock)) { _after_pin = s; _pin.clear(); _pin_step = 0; s = S_PIN; }   // nothing else opens without the code
  if (s == S_CHAT && _edit != E_MSG) { _edit = E_MSG; _text.clear(); _pre = 0; unstash(); }          // something else was typed meanwhile
  if (s != S_CHATS && s != S_PEOPLE) _tk_pick = false;
  bool pick = _picking, now_pick = s == S_PEOPLE && _pick_next;
  _pick_next = false;
  _slide = 0;
  if (_on && s != _scr && s != S_LOCK && animLevel() == 2) {
    int a = depth(_scr, pick), b = depth(s, now_pick);
    _slide = s == S_QUICK ? 3 : _scr == S_QUICK || _scr == S_LOCK ? 4 : a < b ? 1 : a > b ? 2 : 0;
    _slide_at = 0;
  }
  _picking = now_pick;
  if (s != S_KEYS && _lang_was >= 0) { set.lang_en = _lang_was; _lang_was = -1; }
  if (s != S_CHATS && s != S_PEOPLE) _fwd.clear();
  if (s != S_RANGE && s != S_LOCK) _pr_on = false;
  if ((s == S_AIR) != (_scr == S_AIR)) _h.airListen(s == S_AIR);
  devOpen(s);
  if (s == S_WIFI && _scr != S_KEYS && _scr != S_ASK) {
    _nets_back = _scr == S_GROUP ? S_GROUP : S_UP;
    if (!set.wifi_off) { _h.wifiScan(); _nets_ok = _h.wifiNets(_nets); _nets_at = stamp(); }
  }
  if (s == S_HIDDEN) { _hid.resize(24); _hid.resize(_h.hidden(_hid.data(), 24)); }
  if (s == S_REP_SET && _scr == S_REP && !_rload) for (int i = 0; i < REP_ITEMS; i++) if (_rvs[i] != 1) { _rvs[i] = 0; _rload = true; }
  if (s == S_PEOPLE || s == S_CONTACT || s == S_REPS || s == S_REP_NEAR || s == S_PICKSITE || (s == S_HOME && _ppl.empty())) loadPeople();
  if (s == S_FOUND) { _found.resize(16); _found.resize(_h.found(_found.data(), 16)); }
  if (s == S_MAP) mapOpen();
  if (s == S_WHERE) fixNow();
  if (s == S_KEYS && _scr != S_KEYS) { _emo = false; _emo_page = 0; _after = _ks = 0; if (_text.empty()) _pre = 0; }
  if (s == S_KEYS && _edit != E_MSG) _pre = 0;
  if (s == S_MAPINFO && _scr != S_JOB && _scr != S_ASK) _info_back = _scr == S_MAP || _scr == S_MAPS ? _scr : S_TRACKS;
  if (s == S_MAPS) { if (_scr != S_MAPINFO && _scr != S_LOCK && _scr != S_MAPS) _maps_back = _scr == S_GROUP ? S_GROUP : S_TRACKS; if (_scr != S_MAPS) _maps.clear(); }
  if (s == S_TRACKS) _files.clear();
  _late = s == S_MAPS || s == S_TRACKS || s == S_COPY;
  if (s != S_MAP && s != S_TALK) _map_lock = false;
  if (s != S_MAP) _map_move = false;
  _graph_x = -1;
  if (s <= S_MORE || s == S_LOCK || s == S_MENU || s == S_SETTINGS) { _fn_back = S_MORE; _fn_scr = S_LOCK; }   // the lists of the menu lead to the menu, not to themselves
  _scr = s; _scroll = 0; _vel = 0; _enter_at = 0; _p = Hit{}; _dirty = true;
}
void App::search() { covAgain(); _site_ask = 0; _search_at = stamp(); if (!_h.findNearby()) { _search_at = 0; toast(L("Не може да се изпрати")); } _dirty = true; }
void App::openChat(int conv, Screen back) {
  if (_edit != E_MSG || !(_st.at(conv).key == _conv)) { stash(); _edit = E_MSG; _text.clear(); _pre = 0; _conv = _st.at(conv).key; unstash(); }   // what was being written stays, each in its chat
  _chat_back = back; _new_id = 0; _new_jump = true;
  if (int n = _st.at(conv).unread) { const auto& ms = _st.open(conv); for (size_t k = ms.size(); k-- > 0 && n; ) if (!ms[k].out) { _new_id = ms[k].id; n--; } }
  go(S_CHAT);
  if (_h.room(_conv) == 2) _h.roomLogin(_conv, nullptr);          // what was missed comes in
}
void App::stash() {
  if (_edit != E_MSG || !_conv.kind || _text.size() <= _pre) return;
  if (_drafts.size() >= 20) _drafts.erase(_drafts.begin());
  _drafts.push_back({_conv, _text, _pre, _re});
  _text.clear(); _pre = 0;
}
void App::unstash() {
  for (size_t i = _drafts.size(); i-- > 0;) if (_drafts[i].to == _conv) { _text = _drafts[i].text; _pre = _drafts[i].pre; _re = _drafts[i].re; _after = 0; _drafts.erase(_drafts.begin() + i); return; }
}
std::string App::draftOf(const ConvKey& k) const {
  if (_edit == E_MSG && k == _conv && _text.size() > _pre) return _text;
  for (size_t i = _drafts.size(); i-- > 0;) if (_drafts[i].to == k) return _drafts[i].text;
  return "";
}
// an answer to one message: what was written already goes on after it
void App::quoteWith(const std::string& q) {
  go(S_CHAT);
  std::string had = _text.size() > _pre ? _text.substr(_pre) : "";
  _text = q + had; _num = false; _shift = had.empty(); _after = 0; suggest(); _pre = q.size(); _re = _msg; go(S_KEYS);
}
void App::toast(const char* s) { snprintf(_toast, sizeof(_toast), "%s", s); _toast_until = _ms + TOAST_MS; _dirty = true; }
void App::lock() { _on = false; _down = false; _need_pin |= set.pin_on; if (!_map_lock) go(S_LOCK); else if (_scr != S_MAP) go(S_MAP); _h.screen(false); }   // a locked map stays
// dark, but as it was: nothing is locked
void App::dim() { _on = false; _down = false; _dark_at = stamp(); _h.screen(false); }
void App::unlock() {
  if (_map_lock && _scr == S_MAP) { _map_lock = false; showUi(); return; }
  if (_nav) { _full = true; showUi(); }
  go(_pr_on ? S_RANGE : _nav ? S_MAP : set.tested ? S_HOME : S_FIRST);
}
void App::wake() { _input = _ms; if (!_on) { _on = true; _dirty = true; _h.screen(true); } }

uint32_t App::offAfter() const { return _scr == S_LOCK ? LOCK_MS : OFF_MS[set.off_after & 3]; }

void App::readLate() {
  _late = false; _dirty = true;
  if (_scr == S_MAPS) _h.garminFiles(_maps); else if (_scr == S_TRACKS) _h.trackFiles(_files); else if (_scr == S_COPY) _h.copies(_copies);
}
bool App::tick(uint32_t ms) {
  _ms = ms;
  if (_late && !_slide) readLate();
  _anim = _sending;
  tools(ms);
  if (ms - _day_at >= 10000) { _day_at = ms; Air a{}; _h.air(a); _day.step(ms, (int)a.noise); }
  device(ms);
  upTick(ms);
  webTick(ms);
  mapTick(ms);
  backTick(ms); teamTick(ms); covTick(ms); siteTick(ms); diagTick(ms); boardTick(ms);
  repNext();
  if (_pend.on && !_pend.ask) {
    if ((int32_t)(ms - _pend.at) >= 0) { Pending p = _pend; _pend.on = false; sendText(p.to, p.text); _dirty = true; }
    else _anim = true;
  }
  if (_toast[0] && (int32_t)(ms - _toast_until) >= 0) { _toast[0] = 0; _dirty = true; }
  if (_toast[0] || (_scr == S_NEAR && _search_at && ms - _search_at < SEARCH_MS + 100)) _anim = true;
  if (_user_at && ms - _user_at > DOUBLE_MS) _user_at = 0;
  if (_tk != TK_IDLE) { _input = ms; _anim = true; }
  else if (_tk_back_at) {
    if (_scr != S_TALK) _tk_back_at = 0;
    else if ((int32_t)(ms - _tk_back_at) >= 0) talkBack(); else _anim = true;
  }
  holdWake();
  if (!_on && set.pin_on && !_need_pin && _dark_at && ms - _dark_at > 60000) { _dark_at = 0; lock(); }   // left dark and open: the code is there for something
  uint32_t idle = _down && !_map_lock ? 0 : ms - _input;
  if (_on && idle > offAfter()) lock();
  else if (idle + WARN_MS > offAfter()) _anim = true;
  if (_vel != 0) {   // the list runs on after the finger and slows down, more so near its end
    float dt = ms - _fling_at;
    _fling_at = ms;
    _pos += _vel * dt;
    float left = _vel > 0 ? _scroll_max - _pos : _pos;
    if (left <= 0) { _pos = _vel > 0 ? _scroll_max : 0; _vel = 0; }
    else { _vel *= expf(-dt / (left < 60 ? 90 : 300)); if (fabsf(_vel) < .02f) _vel = 0; }
    if ((int)_pos != _scroll) { _scroll = (int)_pos; _dirty = true; }
    _input = ms;
  }
  if (_ticks && animLevel() > 1) _anim = true;
  if (_ticks && ms / 3000 != _drawn_at / 3000) _dirty = true;      // fewer animations: it only changes sides every 3 seconds
  if (_moving || (_anim && ms - _drawn_at >= (animLevel() ? FRAME_MS : 1000))) _dirty = true;
  uint32_t m = _h.now() / 60;
  if (_on && m != _drawn_min) _dirty = true;
  return _on && _dirty;
}
void App::userPress(uint32_t ms) {
  _ms = ms;
  if (_tk != TK_IDLE) { if (_tk == TK_LISTEN) _h.talkStop(); return; }
  if (working()) return;
  if (_scr == S_TEST_KEYS && _on) { _t_keys |= 1; _input = ms; beep(1); _dirty = true; return; }
  _presses = _press_at && ms - _press_at <= DOUBLE_MS ? _presses + 1 : 1; _press_at = stamp();
  if (_presses >= SOS_PRESSES && !set.sos_keys) { _presses = 0; _user_at = 0; wake(); sosAsk(); return; }
  if (Alarm* a = alarm()) { wake(); a->quiet = true; a->dark = false; _dirty = true; return; }      // no more noise; it stays on the screen
  if (_scr == S_SOS && sosOn() && _on) return;               // the fingers may go on pressing
  bool twice = _user_at && ms - _user_at <= DOUBLE_MS;
  _user_at = twice ? 0 : (ms ? ms : 1);
  bool was_on = _on;
  wake();
  if (locked()) { if ((twice && !set.unlock) || set.unlock == 1) unlock(); }
  else if (was_on && _scr != S_PIN && _scr != S_EMPTY) userDo();
}
void App::wakeDown(uint32_t ms) {
  _ms = ms;
  if (_tk != TK_IDLE || working() || _sos_at) return;
  if (_scr == S_TEST_KEYS && _on) { _t_keys |= 2; _input = ms; beep(1); _dirty = true; return; }
  if (Alarm* a = alarm()) { a->quiet = true; a->dark = false; }
  _wk_lit = !_on; _wk_done = false; _wk_at = stamp();
  wake();
}
void App::wakeUp(uint32_t ms) {
  _ms = ms;
  if (!_wk_at) return;
  bool brief = ms - _wk_at < WAKE_SHORT_MS && !_wk_lit && !_wk_done;
  _wk_at = 0; _dirty = true;
  if (brief && _on) dim();
}
void App::holdWake() {
  if (!_wk_at) return;
  _input = _ms;
  if (_tk != TK_IDLE || working() || _sos_at || _scr == S_PIN || _scr == S_EMPTY) { _wk_at = 0; _dirty = true; return; }   // something else came meanwhile
  if (_wk_done || _ms - _wk_at < WAKE_SHORT_MS) return;
  _anim = true;
  if (_ms - _wk_at < WAKE_HOLD_MS) return;
  _wk_done = true; _dirty = true; beep(1);
  if (locked()) { unlock(); return; }
  _down = false; _p = Hit{};
  if (_scr == S_MAP && _full && (_mm == MM_LOOK || _mm == MM_NAV)) { _map_lock = true; _need_pin |= set.pin_on; return; }   // the map stays to be looked at
  _need_pin |= set.pin_on; go(S_LOCK);
}
// how long it is still to be held
void App::dHold() {
  if (!_wk_at || _wk_done || _ms - _wk_at < WAKE_SHORT_MS) return;
  uint32_t left = WAKE_HOLD_MS - std::min<uint32_t>(_ms - _wk_at, WAKE_HOLD_MS), all = WAKE_HOLD_MS - WAKE_SHORT_MS;
  char b[48]; snprintf(b, sizeof(b), "%s %d", locked() ? L("Отключвам след") : L("Заключвам след"), (int)((left + 999) / 1000));
  int w = std::max(180, Canvas::textW(F19B, b) + 68), h = 60, x = (_c->w() - w) / 2, y = (_c->h() - h) / 2;
  _c->round(x - 2, y - 2, w + 4, h + 4, 12, T.bg); _c->round(x, y, w, h, 10, T.ink);
  _c->icon(IC_LOCK, x + 16, y + 14, 22, T.bg); _c->text(F19B, x + 50, y + 13, b, T.bg); timer(x + 16, y + 46, w - 32, left, all, T.ac, T.mu);
}
// a short press of User on a screen that is lit and open
void App::userDo() {
  if (_scr == S_MAP && !_full) { _map_move = !_map_move; toast(_map_move ? L("Мести картата с пръст") : L("Картата стои на място")); return; }
  static const Screen TO[] = {S_HOME, S_MAP, S_CHATS, S_CHAT, S_PEOPLE};
  if (_scr == S_TORCH) { go(_torch_back); return; }
  if (set.user_key == 5) { go(S_TORCH); return; }
  Screen s = TO[set.user_key < 5 ? set.user_key : 0];
  if (s == _scr) s = S_HOME;                        // the second press
  if (s == S_CHAT) { auto o = _st.byTime(); if (o.empty()) s = S_CHATS; else { openChat(o[0], S_CHATS); return; } }
  if (s == S_MAP) { act(A_GO, S_MAP); return; }
  go(s);
}

// ---------------------------------------------------------------- voice

void App::talkOpen(Screen back) { _tk_back = back; _tk_back_at = 0; _tk_auto = false; _tk_note[0] = 0; go(S_TALK); }
void App::talkBack() { _tk_back_at = 0; if (_tk_back == S_LOCK) lock(); else go(_tk_back); }
void App::talkDown() {
  if (_tk != TK_IDLE || !_voice) return;       // the screen shows that it is off, and the switch
  if (!_tk_to.kind) { toast(L("Първо избери с кого")); return; }
  const char* why = _h.talkStart(_tk_to);
  if (why) toast(L(why));
}
// The first hold of a dark screen only lights it, so that nothing goes on air from a pocket.
void App::userHold(uint32_t ms) {
  _ms = ms;
  if (_tk != TK_IDLE || working() || (_scr == S_SOS && sosOn()) || _scr == S_TEST_KEYS || _scr == S_PIN) return;
  if (!_on) { wake(); return; }
  _input = ms;
  if (alarm()) return;
  if (_scr == S_CHAT || (_scr == S_KEYS && _edit == E_MSG) || _scr == S_READY) _tk_to = _conv;   // an open chat is whom we talk to
  if (_scr != S_TALK) talkOpen(_scr == S_LOCK ? S_HOME : _scr);
  talkDown();
}
void App::userRelease(uint32_t ms) { _ms = ms; if (_tk != TK_IDLE && _tk != TK_LISTEN) _h.talkStop(); }
void App::talkBegin(uint32_t ms, const ConvKey& who, TalkPhase p) {
  _ms = ms;
  bool dark = !_on;
  wake();
  if (_scr != S_TALK) { talkOpen(dark ? S_LOCK : _scr); _tk_auto = true; }
  if (p != TK_LISTEN) _tk_auto = false;
  _tk_to = who; _tk_note[0] = 0; _tk_back_at = 0; _tk_who[0] = 0;
  memset(_bars, 0, sizeof(_bars));
  _tk_at = stamp(); _tk_max = VOICE_MAX_MS;
  talkPhase(ms, p);
}
void App::talkPhase(uint32_t ms, TalkPhase p) { _ms = ms; _tk = p; _dirty = true; }
void App::talkLevel(int v) { memmove(_bars, _bars + 1, BARS - 1); _bars[BARS - 1] = v < 0 ? 0 : v > 100 ? 100 : v; _dirty = true; }
void App::talkEnd(uint32_t ms, const char* note, int percent, int secs, bool out, const char* speaker, Tone tone) {
  _ms = _input = ms; _tk_tone = tone;
  bool was = _tk != TK_IDLE;
  _tk = TK_IDLE; _dirty = true;
  if (!was) return;
  snprintf(_tk_note, sizeof(_tk_note), L(note), percent);
  if (secs && !out) { _sp_who = speaker; _sp_ts = _h.now(); }
  if (secs) {   // a line in the chat, so that it is known later who called
    char b[96], v[48];
    snprintf(v, sizeof(v), L("Глас, %d сек"), secs);
    if (!out && _tk_to.kind == 'c') snprintf(b, sizeof(b), "%s: %s", speaker, v); else snprintf(b, sizeof(b), "%s", v);
    Msg m;
    m.out = out; m.ts = _h.now(); m.text = b; m.state = !out ? ST_NONE : percent > 0 ? ST_DELIVERED : ST_SENT;
    int i = _st.ensure(_tk_to, nullptr);
    _st.add(i, m);
    if (out || _tk_back != S_LOCK) _st.markRead(i);   // nobody may have been there: the lock screen shows it
  }
  if (!out && _tk_auto) _tk_back_at = ms + ANSWER_MS;
}

void App::missed(uint32_t ms, const ConvKey& who, const char* name) {
  Msg m;
  m.ts = _h.now(); m.text = L("Търси те с глас, но говорът ти е изключен");
  int i = _st.ensure(who, name);
  _st.add(i, m);
  newMessage(ms, i, m);
}
void App::newMessage(uint32_t ms, int conv, const Msg& m) {
  _ms = ms;
  teamText(_st.at(conv).key, m);
  if (_scr == S_CHAT && _on && _st.at(conv).key == _conv && _scroll == 0) _st.markRead(conv);
  if (_scr == S_CHAT && _st.at(conv).key == _conv) _enter_at = stamp(); else _bump_at = stamp();
  _dirty = true;
  bool loud = !byName(_st.at(conv).key) || m.mention, seen = _on && _scr == S_CHAT && _st.at(conv).key == _conv;
  const char* say = m.text.c_str(); if (byName(_st.at(conv).key)) { const char* p = strstr(say, ": "); if (p && p - say < 33) say = p + 2; }
  if (!m.out && !strncmp(say, "SOS", 3) && !isalnum((uint8_t)say[3]) && (uint8_t)say[3] < 0x80 && !_st.at(conv).muted) {   // at night and without sound too
    const Conv& c = _st.at(conv);
    alarmNew(c.key, say == m.text.c_str() ? std::string(c.name) : m.text.substr(0, say - m.text.c_str() - 2), say, m.ts);
    wake(); _h.beep(2); if (!alarm()) toast(L("SOS! Виж съобщението")); return;
  }
  if (quietNow()) return;
  if (!_on && loud) wake();   // channels do not light the screen
  if (!seen && set.sound < 2 && (loud || (set.sound == 1 && !_st.at(conv).muted))) beep(0);
}
uint32_t App::fromPhone(const ConvKey& k, const char* name, uint32_t ts, const char* text, uint8_t state) {
  int i = _st.ensure(k, name);
  Msg m; m.out = 1; m.ts = ts; m.text = text; clipText(m.text, MAX_TEXT); m.state = state;
  uint32_t id = _st.add(i, m);
  if (id) _st.markRead(i);                     // it was read there
  _dirty = true;
  return id;
}
void App::roomNews(uint32_t ms, const ConvKey& k, bool in) {
  _ms = ms; _dirty = true;
  if (!in && _scr == S_CHAT && _conv == k) toast(L("Стаята не отговори: парола или обхват?"));
}
void App::lostMessage(uint32_t ms, int conv) { _ms = ms; wake(); toast((std::string(L("Няма място за съобщение от ")) + _st.at(conv).name).c_str()); beep(2); }
bool App::quietNow() {
  uint32_t t = _h.now();
  if (!set.quiet || !t) return false;
  int h = (t + _h.tzOffset(t)) / 3600 % 24;
  return h >= 21 + set.quiet || h < 6 + set.quiet;
}
const char* App::answer(int i) const { return set.ready[i][0] ? set.ready[i] : L(READY[i]); }

void App::sendText(const ConvKey& to, const std::string& all) {
  std::string s = all; clipText(s, _h.maxText(to));
  int i = _st.ensure(to, nullptr);
  Msg m;
  m.out = 1; m.ts = _h.now(); m.text = s; m.state = to.kind == 'd' ? ST_SENDING : ST_SENT;
  uint32_t id = _st.add(i, m);
  if (!id) { toast(L("Няма място за съобщението")); return; }
  if (to == _conv) { _new_id = 0; _new_jump = false; _scroll = 0; }
  if (!_h.send(to, id, s.c_str())) { _st.setState(to, id, ST_FAILED); toast(_h.upRun().onSide() ? L("Първо да свърши обновяването") : L("Не може да се изпрати")); }
  _st.markRead(i);   // answered = read
  if (_scr == S_CHAT) _enter_at = stamp();
}
void App::ready(const ConvKey& to, const char* s) {
  if (_pend.on && !_pend.ask) sendText(_pend.to, _pend.text);   // the one before has not been cancelled
  _pend.on = false;
  if (set.undo == 1) { sendText(to, s); toast(L("Изпратено")); return; }
  _pend.on = true; _pend.ask = set.undo == 2; _pend.to = to; _pend.text = s; _pend.at = _ms + UNDO_MS;
  _dirty = true;
}
const Msg& App::homeMsg(const Conv& c) const { return set.home_all && !c.last.out ? c.last : c.last_in; }
int App::homeConv() const {
  int best = -1;
  for (int i = 0; i < _st.count(); i++) if (homeMsg(_st.at(i)).id > (best < 0 ? 0 : homeMsg(_st.at(best)).id)) best = i;
  return best;
}
static size_t wordStart(const std::string& t) {
  size_t p = t.find_last_of(" \n.,!?:;()\"");
  p = p == std::string::npos ? 0 : p + 1;
  for (size_t i = p; i < t.size(); i++) if ((uint8_t)t[i] >= 0xE2) { while (++i < t.size() && (t[i] & 0xC0) == 0x80) {} p = i--; }   // after an emoji
  return p;
}
void App::suggest() { memset(_sug, 0, sizeof(_sug)); std::string t = _text.substr(0, cur()), w = t.substr(wordStart(t)); if (_edit != E_MSG || (w.empty() && (t.empty() || t.back() != ' '))) return;
  std::string before = t.substr(0, t.size() - w.size()), prev;   // the word before counts only when a single space is between
  if (before.size() > 1 && before.back() == ' ') { before.pop_back(); prev = before.substr(wordStart(before)); }
  _h.suggest(prev.c_str(), w.c_str(), _sug);
}

static std::string utf8(uint32_t cp) {
  if (cp < 0x80) return std::string(1, (char)cp);
  if (cp < 0x800) { char b[2] = {(char)(0xC0 | cp >> 6), (char)(0x80 | (cp & 63))}; return std::string(b, 2); }
  char b[3] = {(char)(0xE0 | cp >> 12), (char)(0x80 | (cp >> 6 & 63)), (char)(0x80 | (cp & 63))};
  return std::string(b, 3);
}

// ---------------------------------------------------------------- touch

void App::hit(int x, int y, int w, int h, Act a, int arg, const char* label) { Hit t; t.x = x; t.y = _c->real(y); t.w = w; t.h = _c->real(y + h) - t.y; t.act = a; t.arg = arg; t.label = label; _hits.push_back(t); }
bool App::pressed(Act a, int arg) const { return _p.act == a && _p.arg == arg; }

// _p is a copy of the touched button: the list is rebuilt on every draw and a new message may change it meanwhile
void App::touch(uint32_t ms, bool down, int x, int y) {
  _ms = ms;
  if (!_on) return;   // the button wakes the screen, not the touch
  if (_map_lock && _scr == S_MAP) { if (down && !_down && !_toast[0]) toast(set.unlock == 1 ? L("Отключи: бутон User") : set.unlock ? L("Отключи: задръж Wake") : L("Отключи: 2 пъти User")); _down = down; return; }
  _input = ms;
  if (_past) { _past = down; _down = down; return; }          // until this finger goes
  if (down && !_down && _toast[0] && !alarm()) {              // the first touch after it means it was read; on it, it does only that
    _toast[0] = 0; _dirty = true; if (y < _toast_h) { _past = _down = true; return; }
  }
  if (_scr == S_TORCH && down && !_down && !alarm()) { _past = _down = true; act(A_TORCH, 0); return; }      // any touch, also one that slides
  auto at = [&](int px, int py) {
    for (int i = (int)_hits.size() - 1; i >= 0; i--) { const Hit& h = _hits[i]; if (px >= h.x && px < h.x + h.w && py >= h.y && py < h.y + h.h) return h; }
    return Hit{};
  };
  if (alarm()) {                                  // it takes the whole screen; confirming is a hold, alarmTick()
    if (down && !_down) { _p = at(x, y); _al_down = ms; _dirty = true; }
    else if (!down && _down) { Hit h = _p; _p = Hit{}; _dirty = true; _tk_touch = false; if (h.act == A_ALARM && h.arg) act(h.act, h.arg); }
    _down = down;
    return;
  }
  if (down && !_down) {
    _down = true; _drag = false; _y0 = _move_y = y; _x0 = x; _s0 = _scroll; _move_at = ms;
    _al_down = ms;
    _p = _vel != 0 ? Hit{} : at(x, y);   // a touch on a running list only stops it
    _vel = 0; _edge = false;
    if (_scr == S_KEYS && _p.act == A_KEY) edgeKey(x);
    if (_p.act) _dirty = true;
    if (_p.act == A_BRIGHT || _p.act == A_VOL) slide(x);
    if (_p.act == A_GRAPH) _graph_x = x;
    if (_p.act == A_CURSOR) cursorAt(x, y);
    if (_scr == S_MAP) { _ui_tap = true; _ui_tap = _full && !mapUi(); if (!_ui_tap) _ui_at = stamp(); }
    if (_p.act == A_MAP) { _pan0 = _mc; _panned = false; }
    if (_p.act == A_TALK) { _tk_touch = true; talkDown(); }
  } else if (down) {
    if (_tk_touch) return;   // the finger may move while talking
    if (_p.act == A_BRIGHT || _p.act == A_VOL) { slide(x); return; }
    if (_p.act == A_GRAPH) { if (_graph_x != x) { _graph_x = x; _dirty = true; } return; }
    if (_p.act == A_MAP) { panTo(x, y); return; }
    if (_p.act == A_CURSOR) { cursorAt(x, y); return; }
    if (_scr == S_KEYS) {   // slide to the right key
      if (_edge && abs(x - _x0) < 7 && abs(y - _y0) < 9) return;   // it was chosen, see edgeKey()
      _edge = false;
      Hit h = at(x, y);
      if (h.act != _p.act || h.arg != _p.arg) { _p = h; _dirty = true; }
      return;
    }
    if (!_drag && abs(y - _y0) > 8 && _scroll_max > 0) { _drag = true; _drag_vel = 0; _p = Hit{}; }
    if (_drag) {
      const int d = _c->length(y - _y0); int s = _scr == S_CHAT ? _s0 + d : _s0 - d;
      s = s < 0 ? 0 : s > _scroll_max ? _scroll_max : s;
      if (s != _scroll) { _scroll = s; _dirty = true; }
      if (ms != _move_at) {
        float v = (float)(_scr == S_CHAT ? y - _move_y : _move_y - y) / (ms - _move_at);
        _drag_vel = _drag_vel * .4f + v * .6f; _move_at = ms; _move_y = y;
      }
    } else if (_p.act && (abs(x - _x0) > 24 || abs(y - _y0) > 24)) { _p = Hit{}; _dirty = true; }
  } else if (_down) {
    _down = false; _dirty = true;
    if (_tk_touch) { _tk_touch = false; _p = Hit{}; if (_tk != TK_LISTEN) _h.talkStop(); return; }
    if (_drag && ms - _move_at < 60 && fabsf(_drag_vel) > .15f && animLevel() == 2) { _vel = _drag_vel > 3 ? 3 : _drag_vel < -3 ? -3 : _drag_vel; _pos = _scroll; _fling_at = ms; }
    Hit h = _p; _p = Hit{};
    if (_scr == S_MAP && !_ui_tap) _ui_at = stamp();
    if (h.act == A_MAP) { if (_panned) return; if (!_full) { act(A_FULL, 0); return; } if (_ui_tap) showUi(); else mapTap(x, y); return; }
    if (h.act == A_BRIGHT || h.act == A_VOL) _h.saveSettings(set);
    else if (h.act) act(h.act, h.arg);
  }
}
// Upright the keys are narrower than a finger. On the border of two letters the one goes that some word goes on with: only when
// the touched one gives no word at all and its neighbour does.
void App::edgeKey(int x) {
  static constexpr int EDGE = 5;
  if (!tall() || _num || _emo || _edit != E_MSG) return;
  const int side = x - _p.x < EDGE ? -1 : _p.x + _p.w - x <= EDGE ? 1 : 0; if (!side) return;
  auto letter = [](uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 0x430 && c <= 0x44F); };
  const Hit* q = nullptr; for (auto& h : _hits) if (h.act == A_KEY && h.y == _p.y && (side < 0 ? h.x + h.w == _p.x : h.x == _p.x + _p.w)) q = &h;
  if (!q || !letter(q->arg) || !letter(_p.arg)) return;
  std::string t = _text.substr(0, cur()), w = t.substr(wordStart(t)); if (w.empty()) return;
  auto known = [&](uint32_t c) { char o[3][32]; memset(o, 0, sizeof(o)); _h.suggest("", (w + utf8(c)).c_str(), o); return o[0][0] != 0; };
  if (!known(_p.arg) && known(q->arg)) { _p = *q; _edge = true; }
}
void App::slide(int x) {
  bool bright = _p.act == A_BRIGHT;
  int v = ((x - SLIDER_X) * 100 / (_c->w() - SLIDER_X - SLIDER_R) + 2) / 5 * 5, low = 5;
  v = v < low ? low : v > 100 ? 100 : v;
  uint8_t& t = bright ? set.brightness : set.volume;
  if (t != v) { t = v; _h.applySettings(set); _dirty = true; }
}
bool App::tapLabel(uint32_t ms, const char* label) {
  if (_toast[0]) { _toast[0] = 0; _toast_h = 0; }         // the simulator has read it
  for (auto& h : _hits) if (h.label && !strcmp(h.label, label)) { int x = h.x + h.w / 2, y = h.y + h.h / 2; touch(ms, true, x, y); touch(ms + 60, false, x, y); return true; }
  return false;
}
bool App::has(const char* label) const { for (auto& h : _hits) if (h.label && !strcmp(h.label, label) && h.h >= 40) return true; return false; }
bool App::tapKey(uint32_t ms, uint32_t cp) {
  for (auto& h : _hits) if (h.act == A_KEY && h.arg == (int)cp) { int x = h.x + h.w / 2, y = h.y + h.h / 2; touch(ms, true, x, y); touch(ms + 60, false, x, y); return true; }
  return false;
}
int App::smallTargets() const {
  int n = 0;
  const int end = _c->pixelRows() - (_scr <= S_MORE ? 48 : 0);
  for (auto& h : _hits) if (h.h < 36 && h.y > 0 && !(_scroll_max > 0 && (h.y <= 46 || h.y + h.h >= end - 1)) && h.act != A_CHAT && h.act != A_PERSON && h.act != A_SET && h.act != A_ROW && h.act != A_EDIT && h.act != A_GROUP && h.act != A_GO && h.act != A_COLOR && h.act != A_INFO && h.act != A_ADD_FOUND && h.act != A_STEP && h.act != A_RESEND && h.act != A_MSG && h.act != A_REP_ITEM && h.act != A_REP && h.act != A_HIDDEN && h.act != A_ANSWER && h.act != A_PLACE && h.act != A_NEARBY && h.act != A_TRACK && h.act != A_DETAIL && h.act != A_MAPFILE && h.act != A_FN && h.act != A_LAYOUT && h.act != A_PICKFN && h.act != A_REGION && h.act != A_TEAM && h.act != A_BOARD && h.act != A_MOUNT && h.act != A_PICKSITE && h.act != A_DIAG) n++;   // rows may be cut by scrolling
  return n;
}

static const char* const ROWS_BG[] = {"чявертъуиоп", "асдфгхйклш", "зьцжбнмщю"};
static const char* const ROWS_EN[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
static const char* const ROWS_123[] = {"1234567890", "@#№%&*()-+", "\"':;/=_€"};
static std::string upper(uint32_t cp) { return utf8((cp >= 'a' && cp <= 'z') || (cp >= 0x430 && cp <= 0x44F) ? cp - 32 : cp); }

void stepRadio(Radio& r, int what, int d, int max_power);   // AppSetup.cpp

void App::act(Act a, int arg) {
  const size_t LIMIT = _scr == S_KEYS ? limit() : 0;   // bytes that go in one packet
  auto put = [&](const std::string& s) { if (_text.size() + s.size() <= LIMIT) _text.insert(cur(), s); suggest(); };
  if (upAct(a, arg) || devAct(a, arg)) { _dirty = true; return; }
  if (mapAct(a, arg) || menuAct(a, arg) || teamAct(a, arg) || boardAct(a, arg) || surveyAct(a, arg)) { _dirty = true; return; }
  switch (a) {
    case A_MAP: case A_ZOOM: case A_ME: case A_CLOSE: case A_WAY: case A_NAV: case A_PLACE_SEND: case A_PLACE_KEEP: case A_NEARBY: case A_PLACE: case A_TRACK: case A_FULL: case A_DETAIL: case A_DETAILS: case A_MAPFILE: case A_DIGIT: case A_COPY_FILE: case A_REPLAY: case A_SPOT: case A_SOS_NO: case A_ERASE: case A_JOB_END: case A_WIFI_ON: case A_FIELD: case A_LATER: case A_ALARM: case A_FN: case A_MENU: case A_LAYOUT: case A_PICKFN: case A_REGION: case A_BACKH: case A_TEAM: case A_BOARD: case A_DIAG: case A_COVER: case A_MOUNT: case A_PICKSITE:
    case A_UP_PACK: case A_UP_VERS: case A_UP_CH: case A_UP_GO: case A_UP_PAUSE: case A_UP_STOP: case A_UP_END: case A_WIFI: break;   // mapAct(), devAct()
    case A_NONE: break;
    case A_ROOM: startEdit(E_ROOM_PW, "", S_CHAT); break;
    case A_GO: _from_test = _scr == S_TEST; if (arg == S_TALK) talkOpen(_scr); else { if (arg == S_MAP && _scr <= S_MORE) { _full = _mm == MM_PLACE || _mm == MM_WAY; _follow |= _me_ok && !_full; } go((Screen)arg); } break;
    case A_CHAT: if (_tk_pick && arg < _st.count()) picked(_st.at(arg).key); else if (arg < _st.count()) { std::string f = _fwd; openChat(arg, _scr); if (!f.empty()) { stash(); _text = f; _edit = E_MSG; _num = false; suggest(); go(S_KEYS); } } break;
    case A_PERSON: { if (arg >= (int)_ppl.size()) break; if (_tk_pick) { ConvKey k = _ppl[arg].key; _st.ensure(k, _ppl[arg].name); picked(k); break; } Screen b = _picking ? S_CHATS : _scr; std::string f = _fwd; openChat(_st.ensure(_ppl[arg].key, _ppl[arg].name), b); if (!f.empty()) { stash(); _text = f; _edit = E_MSG; _num = false; suggest(); go(S_KEYS); } break; }
    case A_BACK:
      if (_scr == _fn_scr) go(_fn_back);
      else if (_scr == S_CHOICE) { const int at = _opt_scroll; go(_opt_back); _scroll = at; }
      else if (_scr == S_PICKFN) go(S_LAYOUT);
      else if (_scr == S_LAYOUT) go(S_GROUP);
      else if (_scr == S_REGION) go(_rg_back);
      else if (_scr == S_DIAG) go(S_REP);
      else if (_scr == S_PROFILE || _scr == S_PICKSITE) go(S_MOUNT);
      else if (_scr == S_REPS && _fn_scr == S_BOARD) go(S_BOARD);
      else if (_from_test && (_scr == S_MAPINFO || _scr == S_WHERE || _scr == S_BATTERY || _scr == S_AIR)) go(S_TEST);
      else if (_scr == S_TEST_SOUND || _scr == S_TEST_TOUCH || _scr == S_TEST_KEYS) go(S_TEST);
      else if (_scr == S_TEST) { _menu = 2; go(_test_back); _test_back = S_MENU; }
      else if (_scr == S_VERSION) { _grp = 5; go(S_GROUP); }
      else if (_scr == S_COPY || _scr == S_CRASH || _scr == S_ERASE) { _menu = 2; go(S_MENU); }
      else if (_scr == S_CLOCK) go(_clock_back);
      else if (_scr == S_PIN) { if (_need_pin) lock(); else { _pin_step = 0; go(_after_pin); } }
      else if (_scr == S_SOS) { if (_need_pin) lock(); else { _menu = 0; go(S_MENU); } }
      else if (_scr == S_CHAT) go(_chat_back);
      else if (_scr == S_MSG) go(S_CHAT);
      else if (_scr == S_HIDDEN || _scr == S_ANSWERS) go(S_GROUP);
      else if (_scr == S_RANGE) go(S_CONTACT);
      else if (_scr == S_REP) go(_rk_back);
      else if (_scr == S_REP_SET || _scr == S_REP_CLI || _scr == S_REP_NEAR || _scr == S_UP || _scr == S_UP_RUN || _scr == S_UP_CFG) go(S_REP);
      else if (_scr == S_UP_GET || _scr == S_UP_KEPT || _scr == S_UP_VERS) go(S_UP);
      else if (_scr == S_WIFI) go(_nets_back);
      else if (_scr == S_UP_ASK) { _h.upKept(_ukept); go(_upb); }
      else if (_scr == S_UP_CHANNEL) go(_h.upRun().runs() || (_h.upRun().phase() == RepUpdate::FAILED && _h.upRun().resumable()) ? S_UP_RUN : S_UP_ASK);
      else if (_scr == S_CHATS && !_fwd.empty()) { _fwd.clear(); Screen b = _fwd_back; _fwd_back = S_CHAT; go(b); }
      else if (_scr == S_FIND || _scr == S_TRACKS) go(S_MAP);
      else if (_scr == S_PLACES) go(S_FIND);
      else if (_scr == S_MAPINFO) go(_info_back);
      else if (_scr == S_MAPS) go(_maps_back);
      else if (_scr == S_SKY) go(_sky_back);
      else if (_scr == S_WHERE) go(S_TRACKS);
      else if (_scr == S_KEYS && _edit != E_MSG) { _text.clear(); go(_edit_back); }
      else if (_scr == S_KEYS || _scr == S_READY) go(S_CHAT);
      else if (_scr == S_GROUP) go(_grp == 6 && _grp_map ? S_MAP : S_SETTINGS);
      else if (_scr == S_RADIO) { if (_rs == _h.radio()) go(_radio_back); else ask(L("Радиото не е записано. Да остане ли както беше?"), L("Остави"), D_RADIO); }
      else if (_scr == S_COLOR) go(S_GROUP);
      else if (_scr == S_QR) go(_qr_back);
      else if (_scr == S_WEB) { _h.webStop(); go(_web_back); }
      else if (_scr == S_GETMAP) go(_get_back);
      else if (_scr == S_SLOTS) go(S_RADIO);
      else if (_scr == S_TORCH) go(_torch_back);
      else if (_scr == S_CONTACT) go(_who_back);
      else if (_scr == S_FOUND) go(S_PEOPLE);
      else if (_scr == S_ASK) go(_q_back);
      else if (_scr == S_PEOPLE) go(S_CHATS);
      else if (_scr == S_CHATS) pickBack();
      else if (_scr == S_TALK) talkBack();
      else go(_fn_back);
      break;
    case A_KEY: put(_shift && !_num ? upper(arg) : utf8(arg)); _shift = false; break;
    case A_SPACE: put(" "); { size_t n = cur(); _shift = n > 1 && strchr(".!?", _text[n - 2]); } break;
    case A_BKSP:
      { std::string h = _text.substr(0, cur()); size_t p = lastSign(h.c_str()); _text.erase(p, h.size() - p); }
      if (_text.empty()) _shift = true;
      suggest(); break;
    case A_SHIFT: _shift = !_shift; break;
    case A_LAYER: _num = !_num; break;
    case A_EMO: { int per = tall() ? 18 : 27, n = EMOJIS / per; if (!arg) { _emo = !_emo; if (!_emo) _num = false; } else _emo_page = (_emo_page + arg + n) % n; break; }
    case A_EMOJI: put(EMOJI_TEXT[arg]); break;
    case A_LANG: set.lang_en ^= 1; _num = false; _h.saveSettings(set); break;
    case A_SUGGEST: { std::string w = std::string(_sug[arg]) + " "; size_t c = cur(); std::string h = _text.substr(0, c); size_t p = wordStart(h); if (_after && _text[c] == ' ') w.pop_back(); if (p + w.size() + _after <= LIMIT) _text = h.substr(0, p) + w + _text.substr(c); suggest(); break; }
    case A_SEND: {
      if (_edit != E_MSG) { endEdit(); break; }
      while (!_text.empty() && _text.back() == ' ') _text.pop_back();
      if (_text.empty()) break;
      if (_text.size() > LIMIT) { toast(L("Дълго е, изтрий малко")); break; }      // passed on from where more fits
      std::string s = _text; _text.clear(); _pre = 0; _re = 0; unstash();      // there may be one from before a text was passed on
      if (!set.learn) _h.learn(s.c_str());
      go(S_CHAT); sendText(_conv, s);
      if (!_h.now() && !set.clock_told) { set.clock_told = 1; _h.saveSettings(set); ask(L("Часът не е сверен и съобщенията остават без час. Да го сверим ли сега?"), L("Свери"), D_CLOCK); }
      break;
    }
    case A_WRITE: _edit = E_MSG; _shift = _text.empty(); _num = false; suggest(); go(S_KEYS); break;
    case A_HOME_WRITE: _edit = E_MSG; openChat(arg, S_HOME); _shift = _text.empty(); _num = false; suggest(); go(S_KEYS); break;
    case A_READY: { ConvKey k = _scr == S_READY || _scr == S_KEYS ? _conv : _home_to; if (!k.kind) break; if (_scr == S_READY || _scr == S_KEYS) go(S_CHAT);
      if (arg < 0) { std::string p; if (!whereText(p)) toast(L("Още не знам къде съм.")); else ready(k, (L("Място: ") + p).c_str()); break; }
      ready(k, answer(arg)); break; }
    case A_UNDO: _pend.on = false; toast(L("Отменено")); break;
    case A_GROUP: _radio_back = S_SETTINGS; _grp = arg; _grp_map = false; go(arg == 1 ? S_RADIO : S_GROUP); if (arg == 1) _rs = _h.radio(); break;
    case A_EDIT: { char b[16]; snprintf(b, sizeof(b), "%.3f", _rs.freq); startEdit((Edit)arg, arg == E_NAME ? _h.nodeName() : arg == E_FREQ ? b : "", arg == E_CHANNEL ? S_CHATS : _scr); break; }
    case A_MSG: _msg = arg; go(S_MSG); break;
    case A_HIDDEN: if (arg < (int)_hid.size()) { toast(_h.unhide(_hid[arg]) ? L("Вижда се пак") : L("Не стана")); go(S_HIDDEN); _slide = 0; } break;
    case A_ANSWER: _ans = arg; startEdit(E_READY, answer(arg), S_ANSWERS); break;
    case A_AIR: _air = arg; _graph_x = -1; _scroll = 0; if (arg == 1) { _fq_until = _ms + 120000; _fq_i = 0; memset(_fq, 0, sizeof(_fq)); memset(_fq_top, 0, sizeof(_fq_top)); } break;
    case A_EVERY: _pr_every = arg; if (!_pr_wait) _pr_next = _ms; break;
    case A_PROBE: _pr_on = !_pr_on; _pr_wait = false; if (_pr_on) { _beats.clear(); _pr_sent = _pr_ok = 0; _pr_next = _ms; } break;
    case A_REP: if (arg < (int)_ppl.size()) { ConvKey k = _ppl[arg].key; bool pick = _bd_pick; _bd_pick = false; if (!pick) repOpen(k, S_REPS); else if (boardPut(k, true)) { if (_h.repKnown(k)) go(S_BOARD); else repOpen(k, S_BOARD); } } break;
    case A_REP_ITEM: repItem(arg); break;
    case A_ROW: doIt((Do)arg); break;
    case A_STEP: stepRadio(_rs, arg >> 1, arg & 1 ? 1 : -1, _h.maxPower()); break;
    case A_RADIO_SAVE: {   // power is ours alone; the rest cuts us off from everyone who does not change it too
      Radio q = _h.radio(); q.power = _rs.power;
      if (q == _rs) doIt(D_RADIO_SAVE); else ask(L("Ще чуваш само устройства със същите настройки. Да ги запиша ли?"), L("Запиши"), D_RADIO_SAVE);
      break;
    }
    case A_COLOR: if (_night) set.night_color = arg + 1; else set.color = arg; _h.saveSettings(set); break;
    case A_INFO: if (arg < 0) openInfo(_conv, S_CHAT); else if (arg < (int)_ppl.size()) openInfo(_ppl[arg].key, S_PEOPLE); break;
    case A_ADD_FOUND: if (arg < (int)_found.size()) { toast(_h.addFound(_found[arg].key) ? L("Добавен") : L("Няма място за още контакти")); Screen b = _scr; go(b); _slide = 0; if (_found.empty()) go(S_PEOPLE); } break;
    case A_RANGE: _range = arg; _graph_x = -1; break;
    case A_GRAPH: break;
    case A_YES: if (_scr == S_ASK) { doIt(_q_do); break; } { Pending p = _pend; _pend.on = false; sendText(p.to, p.text); _dirty = true; break; }
    case A_NEW: if (_tk_pick && (_pick_for == 3 || _pick_for == 5)) { picked(ConvKey{}); break; } _pick_next = true; go(S_PEOPLE); break;
    case A_SEARCH: if (_scr != S_NEAR) go(S_NEAR); search(); break;
    case A_RESEND: {
      int i = _st.find(_conv);
      if (i < 0) break;
      for (auto& m : _st.open(i)) if ((int)m.id == arg) { std::string t = m.text; _st.setState(_conv, arg, ST_SENDING); if (!_h.send(_conv, arg, t.c_str())) { _st.setState(_conv, arg, ST_FAILED); toast(L("Не може да се изпрати")); } else if (_conv.kind == 'c') _st.setState(_conv, arg, ST_SENT); break; }
      break;
    }
    case A_BT: set.bt_off = !set.bt_off; _h.saveSettings(set); _h.setBluetooth(!set.bt_off); break;
    case A_GPS: {   // on with the step it had; pressed again soon, the next step; later: off. arg 1: only on or off
      bool on = _h.gps(), next = on && arg != 1 && !set.gps_tile && _gps_tap && _ms - _gps_tap < GPS_NEXT_MS;
      if (next) { set.gps_step = (set.gps_step + 1) % GPS_STEPS; _h.saveSettings(set); }
      else if (on && (_nav || _rec || telling())) { toast(L("GPS трябва сега")); if (arg != 1) _gps_tap = stamp(); break; }   // the step may still be changed
      else _h.setGps(!on);
      _gps_tap = _h.gps() ? stamp() : 0;
      if (_scr == S_QUICK) break;
      if (_h.gps()) { char b[64]; snprintf(b, sizeof(b), L("GPS обновява на %d сек"), (int)GPS_STEP_S[set.gps_step]); toast(b); } else toast(L("GPS е изключен"));
      break;
    }
    case A_ROTATE: set.rotation = set.rotation & 1 ? set.wide_rot & 2 : set.tall_rot | 1; _h.saveSettings(set); _h.applySettings(set); break;
    case A_THEME: { static const char* const TH[] = {"Тема: по слънцето", "Тема: светла", "Тема: тъмна"}; set.theme = (set.theme + 1) % 3; _h.saveSettings(set); if (_scr != S_QUICK) toast(L(TH[set.theme])); break; }
    case A_MUTE:
      set.mute ^= 1; _h.saveSettings(set); if (_scr != S_QUICK) toast(set.mute ? L("Без звук") : L("Със звук")); beep(0); break;
    case A_VOICE: _voice = !_voice; _tk_note[0] = 0; _tk_back_at = 0; toast(_voice ? L("Говорът е включен") : L("Говорът е изключен")); break;
    case A_LOCK: lock(); break;
    case A_CHOOSE: { const int at = _opt_scroll; const Screen b = _opt_back; go(b); _scroll = at; setOption(_opt, arg); break; }
    case A_FIRST:
      if (arg == 2) go(S_TEST); else if (arg == 3) { _radio_back = S_FIRST; _rs = _h.radio(); go(S_RADIO); } else setOption(0, arg);
      break;
    case A_REPTAB: _rtab = arg; _scroll = 0; _vel = 0; break;
    case A_DOWN: _scroll = 0; _vel = 0; break;
    case A_CURSOR: break;                             // touch()
    case A_FILTER: set.people = arg; _scroll = 0; _h.saveSettings(set); break;
    case A_USB_END: _h.usbEnd(); break;
    case A_WEB_END: _h.webStop(); go(_web_back); break;
    case A_GETMAP: {
      if (arg < 0) { _h.mapStop(); _getting = false; break; }
      if (arg >= (int)_ready.size()) break;
      const char* why = _h.mapGet(_ready[arg]);
      if (why) { toast(L(why)); break; }
      _getting = true; _get_now = 1; _get_note = ""; _get_name = set.lang ? _ready[arg].en : _ready[arg].bg; break;
    }
    case A_TORCH: if (_scr == S_TORCH) go(_torch_back); else go(S_TORCH); break;
    case A_REACT: {
      int c = _st.find(_conv); std::string t;
      if (c >= 0) for (auto& m : _st.open(c)) if (m.id == _msg) t = quote(m);
      if (t.empty()) break;
      go(S_CHAT); ready(_conv, (t + EMOJI_TEXT[arg]).c_str()); break;
    }
    case A_SLOT: {
      RadioSlot& q = set.radios[arg & 3]; _slot = arg & 3;
      if (!q.name[0]) { if (!_slot_del) startEdit(E_SLOT, "", S_SLOTS); break; }
      if (_slot_del) { ask(std::string(L("Да изтрия ли")) + " „" + q.name + "“?", L("Изтрий"), D_SLOT_DEL); break; }
      _rs = q.r; if (_rs.power > _h.maxPower()) _rs.power = _h.maxPower();
      go(S_RADIO); toast(L("Прегледай и запиши")); break;
    }
    case A_TALK_PICK: _pick_for = 0; _tk_pick = true; go(S_CHATS); break;
    case A_TALK_STOP: _h.talkStop(); break;
    case A_BRIGHT: case A_VOL: case A_TALK: break;   // slide(), talkDown()
    case A_SET: if (options(arg) > 3) choose(arg); else setOption(arg, (optionNow(arg) + 1) % options(arg)); break;
  }
  _dirty = true;
}

// ---------------------------------------------------------------- shared parts

void App::contour() {
  int d = tall() ? 60 : 0;
  for (int i = 0; i < 8; i++) _c->ring(_c->w() + 10, -20 - d / 2, 90 + i * 24 + d, 2, T.ct);
}
int App::strip() {
  int w = _c->w();
  uint32_t t = _h.now();
  char b[16];
  if (t) { t += _h.tzOffset(t); snprintf(b, sizeof(b), "%u:%02u", (unsigned)(t / 3600 % 24), (unsigned)(t / 60 % 60)); } else strcpy(b, "--:--");
  if (set.sos) {                                  // the whole strip says it, and leads back to it
    _c->fill(0, 0, w, 28, pressed(A_FN, FN_SOS) ? T.ink : T.er);
    int e = _c->text(F14B, 12, 5, b, T.bg), r = w - 12; int bat = _h.battery();
    if (bat >= 0) { snprintf(b, sizeof(b), "%d%%", bat); r -= Canvas::textW(F14B, b); _c->text(F14B, r, 5, b, T.bg); }
    _c->textC(F16B, (e + r) / 2, 4, L("SOS АКТИВЕН"), T.bg, r - e - 16);
    hit(0, 0, w, 28, A_FN, FN_SOS, L("SOS АКТИВЕН")); return 28;
  }
  _c->text(F14B, 12, 5, b, T.ink);
  int cx = 12 + Canvas::textW(F14B, b) + 9;
  // is the mesh alive: three bars = something was heard in the last 2 minutes, two = 10 minutes, one = an hour
  uint32_t quiet = _ms - _heard_at; int alive = !_heard_at ? 0 : quiet < 120000 ? 3 : quiet < 600000 ? 2 : quiet < 3600000 ? 1 : 0;
  for (int i = 0; i < 3; i++) _c->fill(cx + i * 5, 15 - i * 4, 3, 5 + i * 4, i < alive ? T.ok : T.ln);
  cx += 20;                                     // a packet came in or went out
  if (ease(_rx_at, BLINK_MS) < 1000) _c->round(cx, 8, 4, 12, 2, T.ok);
  if (ease(_tx_at, BLINK_MS) < 1000) _c->round(cx + 7, 8, 4, 12, 2, T.ac);
  int bat = _h.battery(), x = w - 12 - 24;
  _c->round(x, 8, 20, 11, 3, T.mu); _c->round(x + 1, 9, 18, 9, 2, T.bg); _c->fill(x + 21, 11, 2, 5, T.mu);
  if (bat >= 0) {
    _c->fill(x + 3, 11, (14 * bat + 99) / 100, 5, bat <= 15 ? T.er : T.ok);
    snprintf(b, sizeof(b), "%d%%", bat);
    x -= 6 + Canvas::textW(F14B, b);
    _c->text(F14B, x, 5, b, T.ink);
  }
  auto sign = [&](Icon i, uint16_t c) { if (x - 22 > cx + 12) { x -= 22; _c->icon(i, x, 6, 16, c); } };   // the most important first: upright there is not room for all
  if (set.share_until) sign(IC_FLAG, T.ac);
  if (_h.gps()) sign(IC_GPS, _h.gps() == 2 ? T.ink : T.ln);
  if (_h.phoneConnected()) sign(IC_PHONE, T.ink);
  if (set.mute) sign(IC_MUTE, T.ink);
  if (_voice) sign(IC_MIC, T.ok);
  _c->hline(27, T.ln);
  hit(0, 0, w, 28, A_GO, S_QUICK, L("Бързи настройки"));
  return 28;
}
void App::nav(Screen cur) {
  struct { const char* t; Icon i; Act a; int arg; } N[5];
  int now = 4, chats = 4;                       // a screen that is not on the bar belongs to the menu, and so do its new messages
  N[0] = {L("Начало"), IC_HOME, A_GO, S_HOME}; N[4] = {L("Меню"), IC_LIST, A_GO, S_MORE};
  for (int k = 0; k < 3; k++) {
    int f = set.tabs[k] < FN_COUNT ? set.tabs[k] : k, scr = FNS[f].scr;
    N[k + 1] = {fnName(f, true), FNS[f].i, A_FN, f};
    if (f == FN_CHATS) chats = k + 1;
    if (scr == cur && scr <= S_MORE) now = k + 1;
  }
  if (cur == S_HOME) now = 0;
  int w = _c->w(), H = set.nav ? 42 : 48, y = _c->h() - H, un = _st.unreadTotal(), x = 0;
  foot(H);
  const Font& f = tall() ? F13 : F14B;
  const bool words = set.nav == 2, loose = words || (tall() && set.nav == 0);        // each as wide as its name needs
  int total = 0, tw[5], z = std::min(Canvas::size, 2);
  char lab[5][32];
  for (int i = 0; i < 5; i++) snprintf(lab[i], 32, i == chats && un && words && cur != S_CHATS ? "%s %d" : "%s", N[i].t, un);
  auto measure = [&] { Canvas::Size k(z); total = 0; int most = 0; for (int i = 0; i < 5; i++) { total += tw[i] = Canvas::textW(words ? f : F13, lab[i]); most = std::max(most, tw[i]); } return loose ? (w - total) / 5 >= 7 : most <= w / 5 - 4; };
  while (!measure() && z > 0) z--;
  while (set.nav != 1 && !measure()) {              // still too tight: the longest is shortened, "Рип."
    int m = 0; for (int i = 1; i < 5; i++) if (tw[i] > tw[m]) m = i;
    const char *p = lab[m], *v = p; int n = 0; while (*p && n < 4) { v = p; nextSign(p); n++; }
    if (!*p || p[0] == '.') break;
    static const char* const VOWELS = "аъоуеияюaeiou"; if (strstr(VOWELS, std::string(v, p - v).c_str())) p = v;   // not after a vowel
    strcpy(lab[m] + (p - lab[m]), ".");
  }
  Canvas::Size k(z);
  int xs[6] = {0};
  for (int i = 0; i < 5; i++) xs[i + 1] = i == 4 ? w : xs[i] + (loose ? tw[i] + (w - total) / 5 : w / 5);
  // the mark: round the icon, or round the word when there are no icons; it slides to its new place
  const int mw = words ? tw[now] + std::min(14, (w - total) / 5 + 4) : set.nav ? 50 : 42, mh = words ? 28 : set.nav ? 32 : 25, my = y + (words ? 8 : set.nav ? 6 : 3), mx = (xs[now] + xs[now + 1] - mw) / 2;
  if (cur != _nav_cur) { _nav_from_x = _nav_x; _nav_from_w = _nav_w; _nav_at = _nav_w ? stamp() : 0; _nav_cur = cur; }
  int e = ease(_nav_at, SLIDE_MS);
  _nav_x = _nav_from_x + (mx - _nav_from_x) * e / 1000;
  _nav_w = _nav_from_w + (mw - _nav_from_w) * e / 1000;
  _c->fill(0, y, w, H, T.sf);
  for (int i = 0; i < 5; i++) if (i != now && pressed(N[i].a, N[i].arg)) _c->fill(xs[i], y, xs[i + 1] - xs[i], H, T.me);
  _c->fill(0, y, w, 1, T.ln);
  _c->round(_nav_x, my, _nav_w, mh, mh / 2, T.ac);
  for (int i = 0; i < 5; i++) {
    x = xs[i];
    int cw = xs[i + 1] - x, m = x + cw / 2;
    for (int k = 0; k < 2; k++) {   // dark everywhere, then light where the mark is
      uint16_t c = k ? T.on : T.ink;
      if (k) _c->clip(_nav_x, my, _nav_w, mh);
      if (words) _c->textC(f, m, y + 13, lab[i], c);
      else if (set.nav == 1) _c->icon(N[i].i, m - 13, y + 9, 26, c);
      else _c->icon(N[i].i, m - 11, y + 5, 22, c);
    }
    _c->noClip();
    if (!set.nav) _c->textC(F13, m, y + 29, lab[i], i == now ? T.ac : T.ink);
    if (i == chats && un && cur != S_CHATS && !words) {
      char b[8]; snprintf(b, sizeof(b), un > 99 ? "99" : "%d", un);
      Canvas::Size k(0); int bw = Canvas::textW(F13, b) + 10, up = (1000 - ease(_bump_at, BUMP_MS)) * 5 / 1000;   // jumps when a message comes
      if (bw < 18) bw = 18;
      _c->round(m + 7 - up / 2, y + 2 - up, bw + up, 18 + up, 9 + up / 2, T.ac); _c->textC(F13, m + 7 + bw / 2, y + 3 - up / 2, b, T.on);
    }
    hit(x, y, cw, H, N[i].a, N[i].arg, N[i].t);
  }
}
int App::header(const char* t, const char* sub, const char* right, Act a, int arg, int pad) {
  int w = _c->w(), r = w - 12 - pad;
  _c->icon(IC_BACK, 11, 11, 22, T.ac);
  hit(0, 0, 48, 44, A_BACK, 0, L("Назад"));
  Canvas::Size both(right ? Canvas::both(F17B, t, F16B, right, r - 52) : TEXTS);
  if (right) {
    int tw = Canvas::textW(F16B, right);
    r -= tw;
    _c->text(F16B, r, 12, right, pressed(a, arg) ? T.ink : T.ac);
    hit(r - 12, 0, tw + 24, 44, a, arg, right);
    r -= 8;
  }
  if (sub && sub[0] && tall()) { Canvas::Size k(1); _c->text(F17B, 44, 2, t, T.ink, r - 44); _c->text(F14, 44, 23, sub, T.mu, r - 44); }
  else if (sub && sub[0]) {
    Canvas::Size z(Canvas::both(F19B, t, F14, sub, r - 54));
    int e = _c->text(F19B, 44, 10, t, T.ink, 150), sw = Canvas::textW(F14, sub);
    if (e + 10 + sw <= r) _c->text(F14, r - sw, 14, sub, T.mu); else _c->text(F14, e + 10, 14, sub, T.mu, r - e - 10);
  } else if (tall() && [&] { Canvas::Size z(0); return Canvas::textW(F16B, t) > r - 44; }()) {     // a long one takes two lines
    Canvas::Size z(0); int sk; const int n = wrapLine(F14B, t, r - 44, &sk); if (!t[n]) _c->text(F14B, 44, 13, t, T.ink); else { _c->text(F14B, 44, 4, std::string(t, n).c_str(), T.ink); _c->text(F14B, 44, 22, t + n + sk, T.ink, r - 44); }
  } else _c->textFit(F19B, F16B, 44, 10, t, T.ink, r - 44);
  _c->hline(43, T.ln);
  return 44;
}
void App::button(int x, int y, int w, int h, const char* t, Act a, int arg, bool main, const Font& f) {
  bool p = pressed(a, arg); const int low = _c->low;
  if ((y + h > _c->h() - 30 || w > _c->w() / 2) && low > _c->real(y) - 2) _over = true;      // it would cover what is written
  if (y + h > _c->h() - 30) _btop = std::min(_btop, _c->real(y) + 2);                                          // and what is written afterwards would go under it
  _c->round(x, y, w, h, 6, p ? T.ink : main ? T.ac : T.me);
  if (y + h > _c->h() - 30) foot(_c->h() - y);
  const Font& k = Canvas::textW(f, t) <= w - 12 ? f : &f != &F13 && Canvas::textW(F14B, t) <= w - 6 ? F14B : F13;
  _c->textC(k, x + w / 2, y + (h - k.height) / 2, t, p ? T.bg : main ? T.on : T.ink, w - 4); _c->low = low;
  hit(x, y, w, h, a, arg, t);
}
// "Добре" след 3 сек [Отмени], or the question [Да] [Не]
int App::undoBar(int x, int y, int w, int h) {
  char b[160];
  std::string s = _pend.text;
  if (tall() || _pend.ask) strcpy(b, set.lang ? "”" : "“"); else snprintf(b, sizeof(b), L("“ след %d сек"), (int)((_pend.at - _ms + 999) / 1000));
  int bw = Canvas::textW(F16B, _pend.ask ? L("Прати") : L("Отмени")) + 24, no = _pend.ask ? 48 : 0;
  _c->round(x, y, w, h, 6, T.ink);
  const int room = w - bw - no - 16; s = (set.lang ? "“" : "„") + s;
  { Canvas::Size z(Canvas::both(F16B, s.c_str(), F16B, b, room)); const int most = room - Canvas::textW(F16B, b); const int e = _c->text(F16B, x + 10, y + (h - 20) / 2, s.c_str(), T.bg, most); _c->text(F16B, e, y + (h - 20) / 2, b, T.bg); }   // a long message is cut, not the seconds
  if (_pend.ask) { _c->textC(F16B, x + w - bw - 24, y + (h - 20) / 2, L("Не"), T.bg); hit(x + w - bw - 48, y, 48, h, A_UNDO, 0, L("Не")); }
  _c->round(x + w - bw, y, bw, h, 6, T.ac);
  _c->textC(F16B, x + w - bw / 2, y + (h - 20) / 2, _pend.ask ? L("Прати") : L("Отмени"), T.on);
  if (!_pend.ask) timer(x + 10, y + h - 7, w - bw - 20, _pend.at - _ms, UNDO_MS, T.ac, T.mu);
  hit(x + w - bw, y, bw, h, _pend.ask ? A_YES : A_UNDO, 0, _pend.ask ? L("Прати") : L("Отмени"));
  return h;
}
// what is left of a running timer
void App::timer(int x, int y, int w, uint32_t left, uint32_t all, uint16_t c, uint16_t track) {
  if (left > all) left = 0;
  _c->round(x, y, w, 3, 1, track);
  _c->fill(x, y, (int)((uint64_t)w * left / all), 3, c);
}
void App::scrollArea(int top, int bottom, int content) {
  _scroll_max = content > bottom - top ? content - (bottom - top) : 0;
  if (_scroll > _scroll_max) _scroll = _scroll_max;
  if (!_scroll_max) return;
  int h = bottom - top, bar = h * h / content, y = (h - bar) * _scroll / _scroll_max;
  if (bar < 16) bar = 16;
  if (_scr == S_CHAT) y = h - bar - y;
  if (y + bar > h) y = h - bar;
  if (y < 0) y = 0;
  _c->fill(_c->w() - 3, top + y, 2, bar, T.mu);
}

// ---------------------------------------------------------------- the screens

void App::dHome() {
  int w = _c->w(), nh = set.nav ? 42 : 48;
  contour();
  int y = strip();
  int i = homeConv();
  if (i < 0) {
    _c->text(tall() ? F19B : F22, 12, y + 12, L("Още няма съобщения"), T.ink, w - 24);
    const char* s = L("Избери човек и му пиши.");
    int sk, yy = y + 44;
    while (*s) { int l = wrapLine(F18, s, w - 24, &sk); _c->text(F18, 12, yy, std::string(s, l).c_str(), T.mu); s += l + sk; yy += 23; }
    button(12, _c->h() - nh - 60, w - 24, 48, L("Избери човек"), A_NEW, 0, true);
    return;
  }
  const Conv& c = _st.at(i);
  const Msg& m = homeMsg(c);
  if (!_down) _home_to = c.key;                     // under the finger the answer stays for whom it was, also when a new message comes
  y += tall() ? 9 : 7;
  std::string sub = " " + ago(m.ts);
  if (c.key.kind == 'd') for (auto& q : _ppl) if (q.key == c.key && q.has_pos) { std::string d = distance(q.lat, q.lon, nullptr); if (!d.empty()) sub += ", " + d; }
  int x = _c->text(F16B, 12, y, c.name, T.ac, w - 24);
  if (x < w - 80) _c->text(F15, x, y + 1, sub.c_str(), T.mu, w - 12 - x);
  y += 23;
  const bool few = Canvas::size > 1;                 // with large letters one ready answer, so that the message has room
  int one = few && !tall() ? 38 : 48, bh = tall() && !few ? 48 * 2 + 6 : one, by = _c->h() - nh - bh - (tall() || few ? 8 : 14);
  const Font* f = &F22;
  int lh = 27;
  const std::string body = noQuote(m.text);
  if (countLines(*f, body.c_str(), w - 24) * lh > by - y - 2) { f = &F18; lh = few ? 21 : 22; }
  int rows = (by - y - 2) / lh, sk;
  const char* s = body.c_str();
  for (int r = 0; r < rows && *s; r++) {
    int l = wrapLine(*f, s, w - 24, &sk);
    if (r == rows - 1 && s[l + sk]) { _c->text(*f, 12, y, s, T.ink, w - 24); break; }
    _c->text(*f, 12, y, std::string(s, l).c_str(), T.ink);
    s += l + sk; y += lh;
  }
  hit(0, 28, w, by - 28, A_CHAT, i, L("Последното"));
  if (_pend.on) { undoBar(10, by, w - 20, one); if (tall() && !few) button(10, by + 54, w - 20, 48, L("Отговори"), A_HOME_WRITE, i, true); return; }
  if (few) {
    int b = (w - 20 - 6) / 2;
    button(10, by, b, one, answer(0), A_READY, 0, false); button(16 + b, by, b, one, L("Отговори"), A_HOME_WRITE, i, true);
  } else if (tall()) {
    int b = (w - 20 - 6) / 2;
    button(10, by, b, 48, answer(0), A_READY, 0, false); button(16 + b, by, b, 48, answer(1), A_READY, 1, false);
    button(10, by + 54, w - 20, 48, L("Отговори"), A_HOME_WRITE, i, true);
  } else {
    int b = (w - 24 - 12) / 3;
    button(12, by, b, 48, answer(0), A_READY, 0, false); button(18 + b, by, b, 48, answer(1), A_READY, 1, false);
    button(24 + 2 * b, by, b, 48, L("Отговори"), A_HOME_WRITE, i, true);
  }
}

void App::dChats() {
  int w = _c->w(), top = _tk_pick || !_fwd.empty() ? header(_tk_pick && !_pick_for ? L("С кого?") : L("До кого?"), nullptr) : strip(), bot = _c->h() - (_tk_pick || !_fwd.empty() ? 0 : set.nav ? 42 : 48);
  auto ord = _st.byTime();
  bool only = _tk_pick && (_pick_for == 3 || _pick_for == 5);          // channels, and a row for none
  if (only) ord.erase(std::remove_if(ord.begin(), ord.end(), [&](int i) { return _st.at(i).key.kind != 'c'; }), ord.end());
  const char* first = only ? _pick_for == 5 ? L("Без канал") : L("Без резервен канал") : _tk_pick || !_fwd.empty() ? L("Друг човек") : L("Ново съобщение");
  const bool pick = _tk_pick || !_fwd.empty(); const int NEW_H = pick ? 44 : 0, FAB = _c->length(46), LEFT = FAB + 12;   // a row to choose somebody else; otherwise a round button over the list
  scrollArea(top, bot, (int)ord.size() * 50 + (pick ? NEW_H : LEFT));
  _c->clip(0, top, w - 4, bot - top);
  int y = top - _scroll;
  if (pick && y > top - NEW_H) {
    bool p = pressed(A_NEW, 0);
    if (p) _c->fill(0, y, w, NEW_H - 1, T.me);
    _c->icon(only ? IC_CLOSE : IC_PLUS, 10, y + 11, 22, T.ac); _c->text(F17B, 37, y + 12, first, T.ac);
    _c->fill(0, y + NEW_H - 1, w, 1, T.ln);
    int a = y < top ? top : y; hit(0, a, w, y + NEW_H - a, A_NEW, 0, first);
  }
  y += NEW_H;
  for (int i : ord) {
    if (y > top - 50 && y < bot) {
      const Conv& c = _st.at(i);
      if (pressed(A_CHAT, i)) _c->fill(0, y, w, 49, T.me);
      _c->icon(c.key.kind == 'c' ? IC_HASH : isRoom(c.key) ? IC_PEOPLE : IC_USER, 12, y + 7, 18, c.muted ? T.ln : T.mu);
      std::string t = when(c.last.ts, false);
      Canvas::Size cap(Canvas::both(F17B, c.name, F14, t.c_str(), w - 49 - (c.unread && !c.muted ? 44 : 8)));        // smaller before a name is cut
      int tw = Canvas::textW(F14, t.c_str()), bw = 0;
      char b[8];
      if (c.unread && !c.muted) { snprintf(b, sizeof(b), "%d", c.unread); bw = Canvas::textW(F14B, b) + 12; if (bw < 22) bw = 22; }
      int e = _c->text(F17B, 37, y + 4, c.name, T.ink, w - 12 - tw - 37 - (bw ? bw + 12 : 8));
      if (bw) { _c->round(e + 7, y + 5, bw, 22, 11, T.ac); _c->textC(F14B, e + 7 + bw / 2, y + 7, b, T.on); }
      _c->text(F14, w - 12 - tw, y + 7, t.c_str(), T.mu);
      std::string s = !c.last.id ? L("няма съобщения") : (c.last.out ? L("Аз: ") : "") + noQuote(c.last.text);
      std::string begun = _tk_pick || c.unread ? "" : draftOf(c.key); if (!begun.empty()) s = L("Чернова: ") + noQuote(begun);
      for (auto& ch : s) if (ch == '\n') ch = ' ';
      _c->text(F15, 12, y + 27, s.c_str(), !begun.empty() ? T.ac : c.unread && !c.muted ? T.ink : T.mu, w - 24);
      _c->fill(0, y + 49, w, 1, T.ln);
      int a = y < top ? top : y, z = y + 50 > bot ? bot : y + 50;
      hit(0, a, w, z - a, A_CHAT, i, c.name);
    }
    y += 50;
  }
  _c->noClip();
  if (ord.empty()) _c->textC(F18, w / 2, top + NEW_H + 30, L("Още няма разговори"), T.mu);
  if (pick) return;
  const int x = w - 57, fy = bot - LEFT + 3; const bool p = pressed(A_NEW, 0);
  _c->round(x - 2, fy - 2, 50, FAB + 4, 24, T.bg); _c->round(x, fy, 46, FAB, 23, p ? T.ink : T.ac); _c->icon(IC_PLUS, x + 12, fy + (FAB - 22) / 2, 22, p ? T.bg : T.on);
  hit(x - 4, fy - 4, 54, FAB + 8, A_NEW, 0, first);
}

void App::dPeople() {
  int w = _c->w(), top = _picking ? header(_tk_pick && !_pick_for ? L("С кого?") : L("До кого?"), nullptr) : strip(), bot = _c->h() - (_picking ? 0 : set.nav ? 42 : 48);
  // three groups: heard directly, through repeaters, not known
  static const char* const G[] = {"Любими", "Чуваме се направо", "През рипитър", "Още не знам пътя"};
  static constexpr int FILTER_H = 46;
  auto group = [](const Person& p) { return p.fav ? 0 : p.hops == 0 ? 1 : p.hops == 0xFF ? 3 : 2; };
  auto wanted = [&](const Person& p) { bool man = p.type == 1 || p.type == 3; return _picking ? man : set.people == 1 ? man : set.people == 2 ? !man : set.people == 3 ? p.fav : true; };
  int total = 0; bool any = false;
  for (int g = 0; g < 4; g++) { int n = 0; for (auto& p : _ppl) if (group(p) == g && wanted(p)) n++; if (n) { total += 23 + n * 49; any = true; } }
  if (!_picking) total += FILTER_H;
  bool chan = _picking && !_tk_pick;
  if (chan) total += 45;
  int fresh = _picking ? 0 : _h.found(nullptr, 0);
  if (fresh) total += 45;
  scrollArea(top, bot, total);
  _c->clip(0, top, w - 4, bot - top);
  int y = top - _scroll;
  if (!_picking) {
    static const char* const F[] = {"Всички", "Хора", "Рипитъри", "Любими"};
    if (y > top - FILTER_H) {
      const char* fl[4]; for (int i = 0; i < 4; i++) fl[i] = L(F[i]); if (tall() && set.lang) fl[3] = "Starred";
      int tw[4], x = tall() ? 4 : 8, all = 0, z = Canvas::size; const int have = w - 2 * x - 3 * 4;
      do { Canvas::Size k(z); all = 24; for (int i = 0; i < 4; i++) all += tw[i] = Canvas::textW(tall() ? F13 : F14B, fl[i]); } while (all > have && z-- > 0);
      int spare = have - all; for (int i = 0; i < 4; i++) { tw[i] += 6; int d = std::max(0, std::min(46 - tw[i], spare)); tw[i] += d; spare -= d; }      // first the short words get a button as wide as a finger
      Canvas::Size k(z < 0 ? 0 : z);
      for (int i = 0; i < 4; i++) {
        bool on = set.people == i || pressed(A_FILTER, i); int cw = tw[i] + spare / 4;
        _c->round(x, y + 5, cw, 36, 6, on ? T.ac : T.me); _c->textC(tall() ? F13 : F14B, x + cw / 2, y + 14, fl[i], on ? T.on : T.ink);
        int a = y < top ? top : y; hit(x - 2, a, cw + 4, y + FILTER_H - a, A_FILTER, i, L(F[i])); x += cw + 4;
      }
    }
    y += FILTER_H;
  }
  if (chan) {
    if (y > top - 45) {
      if (pressed(A_EDIT, E_CHANNEL)) _c->fill(0, y, w, 44, T.me);
      _c->icon(IC_HASH, 12, y + 11, 22, T.ac); _c->text(F17B, 44, y + 11, L("Нов канал"), T.ink, w - 56);
      int a = y < top ? top : y; hit(0, a, w, y + 44 - a, A_EDIT, E_CHANNEL, L("Нов канал"));
    }
    y += 45;
  }
  if (fresh) {
    char b[48]; snprintf(b, sizeof(b), L("Нови наоколо: %d"), fresh);
    if (y > top - 45) {
      if (pressed(A_GO, S_FOUND)) _c->fill(0, y, w, 44, T.me);
      _c->icon(IC_PLUS, 12, y + 11, 22, T.ac); _c->text(F17B, 44, y + 11, b, T.ink, w - 56);
      int a = y < top ? top : y; hit(0, a, w, y + 44 - a, A_GO, S_FOUND, L("Нови наоколо"));
    }
    y += 45;
  }
  for (int g = 0; g < 4; g++) {
    bool head = false;
    for (int i = 0; i < (int)_ppl.size(); i++) {
      const Person& p = _ppl[i];
      if (group(p) != g || !wanted(p)) continue;
      if (!head) { head = true; _c->fill(0, y, w, 23, T.sf); _c->text(F14B, 12, y + 2, L(G[g]), T.ink); y += 23; }
      if (y > top - 49 && y < bot) {
        bool person = p.type == 1 || p.type == 3;
        if (pressed(person ? A_PERSON : A_INFO, i)) _c->fill(0, y, w, 48, T.me);
        _c->icon(person ? IC_USER : IC_TOWER, 12, y + 13, 22, T.ac);
        std::string dir, d = p.has_pos ? distance(p.lat, p.lon, &dir) : "";
        int dw = 0, qw = 0;
        Canvas::Size zz(Canvas::both(F17B, p.name, F17B, d.c_str(), w - 64));
        if (!d.empty()) { dw = Canvas::textW(F17B, d.c_str()); qw = Canvas::textW(F14, dir.c_str()) + 8; dw += 8;
          _c->textR(F17B, w - 12, y + 4, d.c_str(), T.ink); }
        _c->text(F17B, 44, y + 4, p.name, T.ink, w - 12 - dw - 44);
        std::string s = ago(p.heard);
        if (p.hops && p.hops != 0xFF) { char b[40]; snprintf(b, sizeof(b), p.hops == 1 ? L("%d рипитър") : L("%d рипитъра"), p.hops); s = s.empty() || tall() ? b : std::string(b) + ", " + s; }
        if (s.empty()) s = L("не е чуван скоро");
        { Canvas::Size z(Canvas::both(F14, s.c_str(), F14, dir.c_str(), w - 64)); if (qw) qw = Canvas::textW(F14, dir.c_str()) + 8;
          _c->text(F14, 44, y + 26, s.c_str(), T.mu, w - 12 - qw - 44); if (qw) _c->textR(F14, w - 12, y + 26, dir.c_str(), T.mu); }
        _c->fill(0, y + 48, w, 1, T.ln);
        int a = y < top ? top : y, z = y + 49 > bot ? bot : y + 49;
        hit(0, a, w, z - a, person ? A_PERSON : A_INFO, i, p.name);
      }
      y += 49;
    }
  }
  _c->noClip();
  if (!_ppl.empty() && !any) _c->textC(F18, w / 2, y + 20, L("Няма такива"), T.mu);
  if (_ppl.empty() && !fresh) { if (chan) top += 45; if (!_picking) top += FILTER_H - 10; _c->textC(F18, w / 2, top + 34, L("Още не чувам никого"), T.ink); _c->textC(F14, w / 2, top + 62, L("Появяват се, когато се обадят"), T.mu); }
}


static constexpr int NEW_H = 24;
void App::dChat() {
  int w = _c->w(), i = _st.ensure(_conv, nullptr);
  const Conv& c = _st.at(i);
  const bool named = byName(_conv);
  // in a channel the sender's name is in the text, "name: text"
  auto msgText = [&](const Msg& m, const char* t) { const char* p = m.out || !named ? nullptr : strstr(t, ": "); return p && p - t < 33 ? p + 2 : t; };
  std::string sub;
  const int room = _conv.kind == 'd' ? _h.room(_conv) : 0;
  if (_conv.kind == 'c') sub = L("канал");
  else if (room) sub = L(room == 3 ? "стая, вътре съм" : room == 2 ? "стая, влизам" : "стая, вън съм");
  else for (auto& p : _ppl) if (p.key == _conv) {
    if (p.has_pos) sub = distance(p.lat, p.lon, nullptr);
    char b[32];
    snprintf(b, sizeof(b), p.hops == 0 ? L("направо") : p.hops == 1 ? L("1 рипитър") : L("%d рипитъра"), p.hops);
    if (p.hops != 0xFF) sub += (sub.empty() ? "" : ", ") + std::string(b);
  }
  int top = 44, bot = _c->h() - 46;
  const auto& ms = _st.open(i);
  if (_scroll == 0 && c.unread) _st.markRead(i);
  // every message is a bubble, ours on the right: the lines are as long as PAD and the widest bubble allow
  static constexpr int PAD = 10, LINE = 22; const int tw = w * 84 / 100 - 2 * PAD, right = w - 8, clock = Canvas::textW(F14, "00:00") + 10; int total = 0;
  // from the newest up; only the visible ones are measured when at the bottom, all of them for the bar
  // the line counts are kept: measuring 500 messages for every frame would be slow
  bool same = _hkey == _conv && _hw == tw * TEXTS + Canvas::size && !_hs.empty() && _hs.size() <= ms.size() && _hfirst == ms[0].id && _hlast == ms[_hs.size() - 1].id;
  if (!same) { _hs.clear(); _hg.clear(); }
  _hg.resize(_hs.size());
  // One after another from the same person within ten minutes: the name is not said again. _hg: bit 0 = such a one, bit 1 = its
  // last line has room for the time, bit 2 = it quotes another, bit 3 = the first one of a day.
  auto dayOf = [&](uint32_t ts) { return ts ? (ts + _h.tzOffset(ts)) / 86400 : 0; };
  auto follows = [&](size_t k) {
    if (!k || ms[k].out != ms[k - 1].out || (ms[k].out && named) || !ms[k].ts || ms[k].ts < ms[k - 1].ts || ms[k].ts - ms[k - 1].ts > 600) return false;
    const char *a = ms[k].text.c_str(), *b = ms[k - 1].text.c_str(); size_t n = msgText(ms[k], a) - a;
    return n == (size_t)(msgText(ms[k - 1], b) - b) && !strncmp(a, b, n);
  };
  for (size_t k = _hs.size(); k < ms.size(); k++) {
    const char* t = msgText(ms[k], ms[k].text.c_str()); Quote q = quoteOf(t); if (q.rest) t = q.rest;
    int sk, last = 0; for (const char* s = t; *s;) { int l = wrapLine(F18, s, tw, &sk); if (!s[l + sk]) last = Canvas::textW(F18, std::string(s, l).c_str()); s += l + sk; }
    _hs.push_back(countLines(F18, t, tw)); _hg.push_back(follows(k) | (last + clock + (ms[k].out ? 18 : 0) <= tw) << 1 | (q.rest ? 4 : 0) | (ms[k].ts && dayOf(ms[k].ts) != dayOf(k ? ms[k - 1].ts : _h.now()) ? 8 : 0));
  }
  size_t was = _hold_n; _hold_n = ms.size();
  _hkey = _conv; _hw = tw * TEXTS + Canvas::size;
  if (!ms.empty()) { _hfirst = ms[0].id; _hlast = ms.back().id; }
  std::vector<int> hs(ms.size());
  auto lost = [&](const Msg& m) { int n; return m.out && m.state == ST_FAILED && (_conv.kind != 'd' || _h.sending(m.id, n) < 0); };
  auto joined = [&](size_t k) { return (_hg[k] & 9) == 1 && ms[k].id != _new_id; };
  auto onAir = [&](size_t k, int& tries) { return ms[k].out && _conv.kind == 'd' && k + 12 >= ms.size() ? _h.sending(ms[k].id, tries) : -1; };   // the radio knows best what is still waited for
  auto heardBy = [&](size_t k) { return ms[k].out && ms[k].state == ST_SENT && _conv.kind == 'c' && k + 40 >= ms.size() ? _h.heardBy(ms[k].id) : 0; };
  // only the time to say, and room for it on the last line; everything else gets a line of its own
  auto brief = [&](size_t k) { int n; return (_hg[k] & 2) && !(ms[k].out && (ms[k].state == ST_SENDING || lost(ms[k]) || onAir(k, n) >= 0 || heardBy(k))); };
  auto named1 = [&](size_t k) { return named && !ms[k].out && !joined(k); };
  static constexpr int DAY_H = 24;
  for (size_t k = 0; k < ms.size(); k++) total += hs[k] = (joined(k) ? 3 : 8) + 9 + LINE * _hs[k] + (named1(k) ? 17 : 0) + (_hg[k] & 4 ? 19 : 0) + (brief(k) ? 0 : 17) + (_hg[k] & 8 ? DAY_H : 0) + (ms[k].id == _new_id ? NEW_H : 0);
  total += 6;
  if (same && _scroll > 0 && !_new_jump) for (size_t k = was; k < ms.size(); k++) _scroll += hs[k];   // what is read stays where it is
  if (_new_jump) {                                         // from the first new one on
    int below = 0; bool found = false;
    for (size_t k = ms.size(); k-- > 0 && !found; ) { below += hs[k]; found = ms[k].id == _new_id; }
    _scroll = found && below > bot - top ? below - (bot - top) : 0; _new_jump = false;
    _st.markRead(i);
  }
  scrollArea(top, bot, total);
  _c->clip(0, top + 3, _scroll_max ? w - 4 : w, bot - top - 3);   // a cut bubble does not touch the line of the header
  int y = bot - 6 + _scroll;
  if (!hs.empty() && _scroll == 0) y += hs.back() * (1000 - ease(_enter_at, ENTER_MS)) / 1000;   // the newest comes in from below
  for (int k = (int)ms.size() - 1; k >= 0 && y > top; k--) {
    const Msg& m = ms[k];
    y -= hs[k];
    if (y >= bot) continue;
    const int y0 = y, end = y + hs[k];
    if (_hg[k] & 8) { std::string d = when(m.ts, true); size_t c = d.find(", "); _c->textC(F13, w / 2, y + 7, c == std::string::npos ? L("днес") : d.substr(0, c).c_str(), T.mu); y += DAY_H; }
    if (m.id == _new_id) {
      const char* t = L("Нови съобщения"); int nw = Canvas::textW(F13, t);
      _c->fill(12, y + 12, (w - nw) / 2 - 20, 1, T.ac); _c->fill((w + nw) / 2 + 8, y + 12, (w - nw) / 2 - 20, 1, T.ac); _c->textC(F13, w / 2, y + 4, t, T.ac);
      y += NEW_H;
    }
    std::string who, text = m.text;
    size_t cut = msgText(m, text.c_str()) - text.c_str();
    if (cut) { who = text.substr(0, cut - 2); text = text.substr(cut); }
    if (!named1(k)) who.clear(); else if (who.empty()) who = c.name;
    Quote q = quoteOf(text.c_str());
    const bool quick = brief(k), press = pressed(A_MSG, m.id) || pressed(A_RESEND, m.id);
    std::string st = when(m.ts, true); if (size_t c = st.rfind(' '); c != std::string::npos) st = st.substr(c + 1);   // the day is above
    int tries = 1, left = onAir(k, tries), by = heardBy(k); const bool going = left >= 0 || (m.out && m.state == ST_SENDING), fail = m.out && m.state == ST_FAILED && left < 0, there = m.out && m.state == ST_DELIVERED && !going;
    char b[48];
    if (fail) st = L("не стигна, прати пак");
    else if (going) { snprintf(b, sizeof(b), L(tries > 1 ? "изпраща се, опит %d" : "изпраща се"), tries); st = b; }
    else if (by) { snprintf(b, sizeof(b), by == 1 ? L("чуто от %d рипитър") : L("чуто от %d рипитъра"), by);
      Canvas::Size z(0); if (Canvas::textW(F14, (st + ", " + b).c_str()) > tw - 20) snprintf(b, sizeof(b), L("чуто от %d"), by);
      st += ", " + std::string(b); }
    // the lines first: the bubble is as wide as the longest of them
    const char* s = q.rest ? q.rest : text.c_str(); std::vector<std::string> ls; int sk, bw = 0, last = 0;
    while (*s) { int l = wrapLine(F18, s, tw, &sk); ls.push_back(std::string(s, l)); last = Canvas::textW(F18, ls.back().c_str()); bw = std::max(bw, last); s += l + sk; }
    const Font& sf = fail ? F14B : F14; const int sw = std::min(Canvas::textW(sf, st.c_str()), tw - 20), sx = there ? 18 : fail ? 20 : 0;
    std::string a = q.rest ? (q.who_n ? std::string(q.who, q.who_n) + ": " : "") + std::string(q.text, q.text_n) : "";
    bw = std::max(bw, quick ? last + 10 + sw + sx : sw + sx); if (!who.empty()) bw = std::max(bw, Canvas::textW(F14B, who.c_str())); if (q.rest) bw = std::max(bw, Canvas::textW(F14, a.c_str()) + 8);
    if (going) bw = std::max(bw, 90);
    bw = std::min(bw, tw) + 2 * PAD;
    y += joined(k) ? 3 : 8;
    const int bx = m.out ? right - bw : 6, x = bx + PAD, xr = bx + bw - PAD; int yy = y + 4;
    _c->round(bx, y, bw, end - y, 9, press ? T.ln : m.out ? T.me : T.sf);
    if (!who.empty()) { _c->text(F14B, x, yy, who.c_str(), T.ac, tw); yy += 17; }
    if (q.rest) { _c->fill(x, yy + 2, 3, 15, T.ac); _c->text(F14, x + 8, yy + 1, a.c_str(), T.mu, bw - 2 * PAD - 8); yy += 19; }
    for (auto& l : ls) { _c->text(F18, x, yy, l.c_str(), T.ink); yy += LINE; }
    const int sy = quick ? yy - LINE + 4 : yy - 1;
    if (there) {
      _c->icon(IC_CHECK, xr - 16, sy + 1, 16, T.ok);
      int e = m.id == _ok_id ? ease(_ok_at, OK_MS) : 1000; if (e < 1000) _c->fill(x, end - 3, (bw - 2 * PAD) * e / 1000, 2, T.ok);   // arrived
    }
    if (fail) _c->icon(IC_WARN, xr - sw - 20, sy + 1, 16, T.er);
    _c->text(sf, xr - sw - (there ? sx : 0), sy, st.c_str(), fail ? T.ink : T.mu, sw + 1);
    if (left >= 0) { _sending = true; timer(x, end - 3, bw - 2 * PAD, left, 1000, T.ac, T.ln);
      if (animLevel() == 2) { int p = (_ms / 4) % (bw - 2 * PAD - 7); _c->round(x + p, end - 5, 7, 7, 3, T.ink); } }   // on its way
    { int a = y0 < top ? top : y0, z = end > bot ? bot : end; if (z > a) { if (fail) hit(0, a, w, z - a, A_RESEND, m.id, L("Прати пак")); else hit(0, a, w, z - a, A_MSG, m.id, m.text.c_str()); } }
    y = y0;
  }
  _c->noClip();
  if (ms.empty()) _c->textC(F15, w / 2, top + 30, L("Напиши първото съобщение"), T.mu);
  if (_scroll > 60) {                                      // back to the newest
    int bx = w - 52, by = bot - 50, n = c.unread; bool p = pressed(A_DOWN, 0);
    _c->round(bx - 1, by - 1, 44, 44, 22, T.bg); _c->round(bx, by, 42, 42, 21, p ? T.ac : T.ink); _c->icon(IC_DOWN, bx + 10, by + 10, 22, T.bg);
    if (n) { char b[8]; snprintf(b, sizeof(b), n > 99 ? "99" : "%d", n); int bw = std::max(18, Canvas::textW(F13, b) + 10); _c->round(bx + 32 - bw / 2, by - 8, bw, 18, 9, T.ac); _c->textC(F13, bx + 32, by - 7, b, T.on); }
    hit(bx - 6, by - 8, 58, 58, A_DOWN, 0, L("Най-новите"));
  }
  _c->fill(0, 0, w, 44, T.bg);
  header(c.name, sub.c_str(), nullptr, A_NONE, 0, 30);
  _c->icon(IC_MORE, w - 33, 11, 22, pressed(A_INFO, -1) ? T.ink : T.ac);
  hit(w - 100, 0, 100, 44, A_INFO, -1, L("Подробности"));
  _c->fill(0, bot, w, 46, T.sf); foot(48);
  if (_pend.on && _pend.to == _conv) { undoBar(0, bot - 2, w); return; }
  if (room == 1) {
    bool p = pressed(A_ROOM, 0); _c->fill(0, bot, w, 46, p ? T.ink : T.ac); _c->textC(F17B, w / 2, bot + 13, L("Влез в стаята"), p ? T.bg : T.on); hit(0, bot, w, 46, A_ROOM, 0, L("Влез в стаята")); return;
  }
  if (!_h.canSend(_conv)) { _c->text(F15, 12, bot + 14, L("Тук не можеш да пишеш"), T.mu, w - 24); return; }
  _c->text(F18, 12, bot + 12, _text.empty() ? L("Пиши тук") : _text.c_str(), _text.empty() ? T.mu : T.ink, w - 56 - 20);
  hit(0, bot, w - 56, 46, A_WRITE, 0, L("Пиши тук"));
  _c->fill(w - 56, bot, 56, 46, pressed(A_GO, S_READY) ? T.ac : T.ink);
  _c->icon(IC_READY, w - 56 + 17, bot + 12, 22, T.bg);
  hit(w - 56, bot, 56, 46, A_GO, S_READY, L("Готови отговори"));
}

void App::dReady() {
  // where I am stands first; what does not fit with large letters goes on below
  const int top = header(L("Готови отговори"), nullptr), w = _c->w(), H = _c->h(), gap = 6, n = tall() || Canvas::size > 1 ? 2 : 3, rows = n == 2 ? 5 : 3, bw = (w - 20 - (n - 1) * gap) / n;
  int h = std::min((H - top - gap) / rows - gap, 60); if (h < 34) h = 40;
  scrollArea(top, H, gap + rows * (h + gap)); _c->clip(0, top, w, H - top);
  for (int i = 0; i < 9; i++) {
    const int at = n == 2 && i ? i + 1 : i, x = 10 + at % n * (bw + gap), y = top + gap + at / n * (h + gap) - _scroll;
    if (y + h <= top + 12 || y >= H - 12) continue;
    button(x, y, n == 2 && !i ? w - 20 : bw, h, i ? answer(i - 1) : L("Моето място"), A_READY, i - 1, false, tall() ? F16B : F17B);
    Hit& t = _hits.back(); const int cut = _c->real(top) - t.y; if (cut > 0) { t.y += cut; t.h -= cut; }
  }
  _c->noClip(); _foot = 0;
}

// the emoji in place of the letters: 9 x 3 lying, 6 x 3 upright, page after page
void App::dEmoji(int ky, int kh) {
  int w = _c->w(), cols = tall() ? 6 : 9, per = cols * 3;
  auto cap = [&](int x, int y, int kw, bool fn, bool press) { _c->round(x + 1, y + 1, kw - 2, kh - 2, 4, press ? T.ln : fn ? T.me : T.key); };
  for (int i = 0; i < per; i++) {
    int e = _emo_page * per + i, x = w * (i % cols) / cols, x2 = w * (i % cols + 1) / cols, y = ky + i / cols * kh;
    cap(x, y, x2 - x, false, pressed(A_EMOJI, e));
    _c->textC(F18, (x + x2) / 2, y + (kh - F18.height) / 2, EMOJI_TEXT[e], T.ink);
    hit(x, y, x2 - x, kh, A_EMOJI, e, EMOJI_TEXT[e]);
  }
  const struct { const char* t; int u; Act a; int arg; } B[] = {{L("абв"), 48, A_EMO, 0}, {"←", 42, A_EMO, -1}, {"→", 42, A_EMO, 1}, {L("интервал"), 66, A_SPACE, 0}, {"", 42, A_BKSP, 0}};
  int y = ky + 3 * kh, x = 0;
  for (int k = 0, u = 0; k < 5; k++) {
    u += B[k].u; int x2 = w * u / 240;
    cap(x, y, x2 - x, k != 3, pressed(B[k].a, B[k].arg));
    if (k == 4) _c->icon(IC_BKSP, (x + x2) / 2 - 11, y + (kh - 22) / 2, 22, T.ink);
    else { const Font& f = k == 1 || k == 2 ? F20 : k == 3 && tall() ? F13 : F15; _c->textC(f, (x + x2) / 2, y + (kh - f.height) / 2, B[k].t, T.ink, x2 - x - 4); }
    hit(x, y, x2 - x, kh, B[k].a, B[k].arg, k == 4 ? L("Изтрий") : B[k].t);
    x = x2;
  }
}
void App::dKeys() {
  int w = _c->w(), H = _c->h(), kh = tall() ? 42 : 39, sh = 36;
  static const char* const ASK[] = {"", "Моето име", "Честота", "Нов канал", "Ключ", "Готов отговор", "Волтове", "Парола", "Команда", "", "Търси", "Име на мястото", "Нова парола", "Паролата му", "Парола", "Име", "Име на мрежата", "Регион", "Парола"};
  static const char* const HINT[] = {"", "Така те виждат другите", "От 150 до 960 MHz", "С # отпред е отворен за всички", "Празно = нов ключ", "Празно = обичайният", "По уред, напр. 3,95", "Паролата на рипитъра", "Команда до рипитъра", "", "Връх, село, хижа, улица", "Празно = Моето място", "Поне 6 знака, помни я", "Паролата, с която е правено", "Поне 8 знака", "Напр. Планина или Клуб", "Точно както е в рутера", "Без #, малки букви", "Празно = влизаш като гост"};
  std::string rt, rh; if (_edit == E_REP_SET) repEdit(rt, rh);
  bool msg = _edit == E_MSG, can = !_text.empty() || _edit == E_CHANNEL_KEY || _edit == E_READY || _edit == E_PLACE || (_edit == E_WIFI_PW && _net_hidden);
  const char* go_t = msg ? L("Прати") : L("Готово");
  std::string to = msg ? std::string(L("До ")) + _st.at(_st.ensure(_conv, nullptr)).name : _edit == E_REP_SET ? rt : L(tall() && (_edit == E_PLACE || _edit == E_NET_NAME) ? "Име" : ASK[_edit]);
  const int gz = tall() ? Canvas::both(F14B, to.c_str(), F16B, go_t, w - 78) : Canvas::size;        // both in one line
  int ky = H - 4 * kh, sy = ky - sh, sw; { Canvas::Size z(gz); sw = Canvas::textW(F16B, go_t) + 28; }
  _scroll_max = 0;
  _c->icon(IC_BACK, 11, 12, 22, T.ac); hit(0, 0, 44, 46, A_BACK, 0, L("Назад"));
  _c->fill(w - sw, 0, sw, 46, can ? T.ac : T.sf); { Canvas::Size z(gz); _c->textC(F16B, w - sw / 2, 13, go_t, can ? T.on : mix(T.mu, T.sf, .45f)); }
  hit(w - sw, 0, sw, 46, A_SEND, 0, go_t);
  char left[8];
  int free = (int)limit() - (int)_text.size();
  bool low = free < (msg ? 60 : 12);
  snprintf(left, sizeof(left), "%d", free / (set.lang_en ? 1 : 2));
  // what is answered: until something is typed
  std::string above, by;
  if (msg && _text.size() <= _pre) {
    int i = _st.find(_conv); const Msg* m = nullptr;
    if (i >= 0) for (auto& x : _st.open(i)) if (_re ? x.id == _re : !x.out) m = &x;
    if (m) { above = noQuote(m->text); size_t n = byName(_conv) ? above.find(": ") : std::string::npos; if (n < 33) { by = above.substr(0, n); above = above.substr(n + 2); } else by = m->out ? L("Аз") : _st.at(i).name; for (auto& ch : above) if (ch == '\n') ch = ' '; }
  }
  if (tall()) {
    { Canvas::Size z(gz); _c->textFit(F16B, F14B, 44, 13, to.c_str(), T.ink, w - sw - 50); }
    _c->hline(46, T.ln);
    int end = keysText(w, sy, low);
    if (low) _c->textR(F14, w - 6, sy - 20, left, T.mu);
    if (!above.empty() && sy - end >= 40) {
      int n = std::min(3, (sy - end - 4) / 18 - 1), y = sy - 5 - (n + 1) * 18, y1 = y; const char* s = above.c_str(); int sk;
      _c->text(F13, 22, y, by.c_str(), T.ac, w - 34); y += 17;
      for (; n > 0 && *s; n--, y += 18) { int l = wrapLine(F14, s, w - 34, &sk); if (n == 1) _c->text(F14, 22, y, s, T.mu, w - 34); else _c->text(F14, 22, y, std::string(s, l).c_str(), T.mu); s += l + sk; }
      _c->fill(12, y1 + 1, 3, y - y1 - 3, T.ac);
    }
  } else {
    int x = 44;
    if (_text.empty()) _c->text(F18, x + 6, 12, to.c_str(), T.mu, w - sw - x - 18);
    keysText(w - sw - (low ? 34 : 8), 46, low);
    if (low) _c->textR(F14, w - sw - 6, 15, left, T.mu);
    if (!above.empty() && !_sug[0][0]) {
      const char* s = above.c_str(); int sk, bw = Canvas::textW(F13, by.c_str()); if (bw > 110) bw = 110;
      _c->fill(8, sy + 5, 3, 27, T.ac); _c->text(F13, 16, sy + 3, by.c_str(), T.ac, 110);
      int l = wrapLine(F13, s, w - 34 - bw, &sk); _c->text(F13, 22 + bw, sy + 3, std::string(s, l).c_str(), T.mu, w - 30 - bw); s += l + sk;
      if (*s) _c->text(F13, 16, sy + 18, s, T.mu, w - 24);
    }
  }
  _c->hline(sy, T.ln);
  if (!msg && !_sug[0][0]) _c->textC(F15, w / 2, sy + 9, _edit == E_REP_SET ? rh.c_str() : _edit == E_WIFI_PW && _net_hidden ? L("Празно = без парола") : L(HINT[_edit]), T.mu);
  for (int k = 0; k < 3; k++) if (_sug[k][0]) {
    int cw = w / 3, x = k * cw;
    if (pressed(A_SUGGEST, k)) _c->fill(x, sy + 1, cw, sh - 1, T.me);
    int sW = Canvas::textW(F16B, _sug[k]);
    if (sW > cw - 8) _c->text(F16B, x + 4, sy + 8, _sug[k], T.ink, cw - 8); else _c->textC(F16B, x + cw / 2, sy + 8, _sug[k], T.ink);
    if (k) _c->fill(x, sy + 1, 1, sh - 1, T.ln);
    hit(x, sy, cw, sh, A_SUGGEST, k, _sug[k]);
  }
  _c->fill(0, ky, w, H - ky, T.sf);
  if (msg && _text.empty() && !_sug[0][0] && (tall() || above.empty())) for (int k = 0; k < 3; k++) {     // nothing is written yet: the ready answers
    int cw = w / 3, x = k * cw; if (pressed(A_READY, k)) _c->fill(x, sy + 1, cw, sh - 1, T.me);
    if (Canvas::textW(F16B, answer(k)) > cw - 8) _c->text(F14B, x + 4, sy + 9, answer(k), T.ink, cw - 8); else _c->textC(F16B, x + cw / 2, sy + 8, answer(k), T.ink);
    if (k) _c->fill(x, sy + 1, 1, sh - 1, T.ln);
    hit(x, sy, cw, sh, A_READY, k, answer(k));
  }
  if (_emo && emoOk()) { dEmoji(ky, kh); return; }
  const char* const* R = _num ? ROWS_123 : set.lang_en ? ROWS_EN : ROWS_BG;
  int px = -1, py = 0; std::string pop;
  // letters as large as the chosen size, but never wider than their key: one size for all of them
  const Font* kf = &F20; int kz = Canvas::size; auto most = [&] { int over = -99; for (int r = 0; r < 3; r++) { int n = 0; for (const char* s = R[r]; *s; n++) nextCp(s); int one = (w - (r == 2 ? 2 * (w * 27 / 240) : 0)) / n;
    for (const char* s = R[r]; *s;) { const char* s0 = s; uint32_t cp = nextCp(s); over = std::max(over, Canvas::textW(*kf, (_shift && !_num ? upper(cp) : std::string(s0, s - s0)).c_str()) - one); } } return over; };
  for (;;) { Canvas::Size z(kz); if (most() <= -2 || (kf == &F17B && !kz)) break; if (kz) kz--; else kf = kf == &F20 ? &F19B : &F17B; }
  auto cap = [&](int x, int y, int kw, bool fn, bool press) { _c->round(x + 1, y + 1, kw - 2, kh - 2, 4, press ? T.ln : fn ? T.me : T.key); };
  for (int r = 0; r < 3; r++) {
    int n = 0; for (const char* s = R[r]; *s; n++) nextCp(s);
    int side = r == 2 ? w * 27 / 240 : 0, y = ky + r * kh, x0 = side, tot = w - 2 * side, k = 0;
    if (r == 2) {
      cap(0, y, side, true, pressed(A_SHIFT, 0)); if (_num && emoOk()) { _c->textC(F18, side / 2, y + (kh - F18.height) / 2, EMOJI_TEXT[1], T.ink); hit(0, y, side, kh, A_EMO, 0, L("Емоджи")); }
      else { _c->icon(IC_SHIFT, (side - 18) / 2, y + (kh - 18) / 2, 18, _shift && !_num ? T.ac : T.ink); hit(0, y, side, kh, A_SHIFT, 0, L("Главни")); }
      cap(w - side, y, side, true, pressed(A_BKSP, 0)); _c->icon(IC_BKSP, w - side + (side - 22) / 2, y + (kh - 22) / 2, 22, T.ink); hit(w - side, y, side, kh, A_BKSP, 0, L("Изтрий"));
    }
    for (const char* s = R[r]; *s; k++) {
      const char* s0 = s; uint32_t cp = nextCp(s);
      int x = x0 + tot * k / n, x2 = x0 + tot * (k + 1) / n;
      std::string l = _shift && !_num ? upper(cp) : std::string(s0, s - s0);
      bool p = pressed(A_KEY, cp);
      cap(x, y, x2 - x, false, p);
      { Canvas::Size z(kz); _c->textC(*kf, (x + x2) / 2, y + (kh - kf->height) / 2, l.c_str(), T.ink); }
      hit(x, y, x2 - x, kh, A_KEY, cp);
      if (p) { px = (x + x2) / 2; py = y; pop = l; }
    }
  }
  int y = ky + 3 * kh, x = 0;
  const struct { const char* t; int u; Act a; int arg; } B[] = {{_num ? L("абв") : "123", 32, A_LAYER, 0}, {set.lang_en ? "BG" : "EN", 28, A_LANG, 0}, {L("интервал"), 108, A_SPACE, 0}, {",", 24, A_KEY, ','}, {".", 24, A_KEY, '.'}, {"?", 24, A_KEY, '?'}};
  for (int k = 0, u = 0; k < 6; k++) {
    u += B[k].u; int x2 = w * u / 240;
    cap(x, y, x2 - x, k < 2, pressed(B[k].a, B[k].arg));
    const Font& f = k < 3 ? F15 : F20; Canvas::Size z(tall() ? 1 : TEXTS);
    _c->textC(f, (x + x2) / 2, y + (kh - f.height) / 2, B[k].t, T.ink);
    hit(x, y, x2 - x, kh, B[k].a, B[k].arg, B[k].t);
    x = x2;
  }
  if (px >= 0) {   // the pressed letter, large, above the finger
    int bx = px - 23; if (bx < 0) bx = 0; if (bx > w - 46) bx = w - 46;
    _c->round(bx, py - 52, 46, 50, 8, T.ink); _c->textC(F30B, bx + 23, py - 52 + (50 - F30B.height) / 2, pop.c_str(), T.bg);
  }
}

// A text wider than its place: it stands, goes to its end, stands and begins again. With fewer animations: its beginning, then its end.
void App::ticker(const Font& f, int x, int y, const char* s, uint16_t c, int w) {
  Canvas::Size z(Canvas::fits(f, s, w));
  const int more = Canvas::textW(f, s) - w; if (more <= 0) { _c->text(f, x, y, s, c); return; }
  constexpr uint32_t STAND_MS = 1500, PX_MS = 35; const uint32_t go = more * PX_MS, at = _ms % (2 * STAND_MS + go);
  const int off = animLevel() < 2 ? (_ms / 3000 & 1 ? more : 0) : at < STAND_MS ? 0 : at < STAND_MS + go ? (int)((at - STAND_MS) / PX_MS) : more;
  _ticks = true; Canvas::Narrow in(*_c, x, w); _c->text(f, x - off, y, s, c);
}

void App::dQuick() {
  int w = _c->w();
  uint32_t t = _h.now();
  char b[48];
  snprintf(b, sizeof(b), "%s", L("Часът не е сверен"));
  int e = 12;
  if (t) {
    uint32_t l = t + _h.tzOffset(t); Ymd d = ymd(l);
    static const char* const WD[] = {"нд", "пн", "вт", "ср", "чт", "пт", "сб"};
    snprintf(b, sizeof(b), "%u:%02u", (unsigned)(l / 3600 % 24), (unsigned)(l / 60 % 60)); e = _c->text(F17B, 12, 11, b, T.ink);
    snprintf(b, sizeof(b), "%s, %d.%02d", L(WD[d.wd]), d.d, d.m);
  }
  { Canvas::Size z(Canvas::both(F15, b, F16B, L("Затвори"), w - 24 - e)); _c->text(F15, e + (t ? 7 : 0), 13, b, T.mu, w - 24 - e - Canvas::textW(F16B, L("Затвори")));
  _c->textR(F16B, w - 14, 12, L("Затвори"), T.ac); } hit(w - 100, 0, 100, 44, A_GO, S_HOME, L("Затвори"));
  int g = _h.gps(), wf = _h.wifiBusy();
  char step[24]; snprintf(step, sizeof(step), L("%d с"), (int)GPS_STEP_S[set.gps_step]);
  const struct { Icon i; const char *t, *s; bool on; Act a; } Q[] = {
    {IC_BT, "Bluetooth", set.bt_off ? L("изкл.") : _h.phoneConnected() ? L("свързан") : _h.bluetoothOn() ? L("чака") : L("спи"), !set.bt_off, A_BT},
    {IC_WIFI, "Wi-Fi", set.wifi_off ? L("изкл.") : wf == 2 ? L("сваля") : wf ? L("търси") : L("авто"), !set.wifi_off, A_WIFI_ON}, {IC_GPS, "GPS", g == 2 ? step : g ? L("търси") : L("изкл."), g > 0, A_GPS}, {IC_ROT, L("Завърти"), tall() ? L("легнал") : L("изправен"), false, A_ROTATE}};
  int n = tall() || Canvas::size > 1 ? 2 : 4, gap = n == 2 ? 6 : 3, cw = (w - 8 - (n - 1) * gap) / n; const int top = 44, bot = _c->h(), need = 4 / n * 68 + 84 + 44;
  scrollArea(top, bot, need); _c->clip(0, top, w, bot - top);
  const int low = need > bot - top ? top + need - _scroll : bot; int y = top - _scroll;                 // where the last row ends
  auto tap = [&](int x, int y, int w, int h, Act a, const char* t) { int u = std::max(y, top), z = std::min(y + h, bot); if (z - u > 12) hit(x, u, w, z - u, a, 0, t); };
  for (int i = 0; i < 4; i++) {
    int x = 4 + i % n * (cw + gap), yy = y + i / n * 68;
    bool on = Q[i].on || pressed(Q[i].a, 0);
    _c->round(x, yy, cw, 62, 6, on ? T.ink : T.sf);
    uint16_t c = on ? T.bg : T.ink;
    _c->icon(Q[i].i, x + cw / 2 - 11, yy + 5, 22, c); _c->textC(F13, x + cw / 2, yy + 28, Q[i].t, c);
    _c->textC(F13, x + cw / 2, yy + 43, Q[i].s, on ? T.bg : T.mu);
    tap(x, yy, cw, 62, Q[i].a, Q[i].t);
  }
  y += 4 / n * 68 + 4;
  for (int i = 0; i < 2; i++, y += 42) {
    static const Icon THI[] = {IC_AUTO, IC_SUN, IC_MOON};
    int v = i ? set.volume : set.brightness, bw = w - SLIDER_X - SLIDER_R;
    bool off = i && set.mute, p = pressed(i ? A_MUTE : A_THEME, 0) || off;   // the icon is a button too: the theme, the sound
    _c->round(4, y + 1, 44, 38, 6, p ? T.ink : T.sf); _c->icon(!i ? THI[set.theme % 3] : off ? IC_MUTE : IC_VOL, 15, y + 9, 22, p ? T.bg : T.ink);
    tap(4, y, 46, 41, i ? A_MUTE : A_THEME, i ? L("Звук") : L("Тема"));
    _c->round(SLIDER_X, y + 14, bw, 12, 6, T.ln); if (v) _c->round(SLIDER_X, y + 14, bw * v / 100 < 12 ? 12 : bw * v / 100, 12, 6, T.ac);
    { int cx = SLIDER_X + std::max(10, std::min(bw - 10, bw * v / 100)); _c->round(cx - 11, y + 9, 22, 22, 11, T.bg); _c->round(cx - 9, y + 11, 18, 18, 9, T.ac); }   // what the finger takes
    snprintf(b, sizeof(b), "%d%%", v); _c->textR(F16B, w - 12, y + 10, b, T.ink);
    tap(50, y, w - 62, 40, i ? A_VOL : A_BRIGHT, i ? L("Сила") : L("Яркост"));
  }
  int bat = _h.battery();
  const bool code = _h.bluetoothOn() && !_h.phoneConnected() && _h.blePin();
  if (code) {                                      // the digits are whole in any language, the words have what is left
    snprintf(b, sizeof(b), "%06u", (unsigned)_h.blePin()); const int xr = w - 108; const char* l = tall() ? L("Код") : L("Код за телефона");
    Canvas::Size z(Canvas::both(F15, l, F16B, b, xr - 20)); const int room = xr - Canvas::textW(F16B, b) - 20;
    ticker(Canvas::textW(F15, l) > room ? F14 : F15, 12, low - 28, l, T.mu, room); _c->textR(F16B, xr, low - 29, b, T.ink);
  } else if (bat >= 0) snprintf(b, sizeof(b), L("Батерия %d%%"), bat); else strcpy(b, tall() ? L("няма данни") : L("Батерия: няма данни"));
  if (!code && low - y > 20) _c->text(F15, 12, low - 28, b, T.mu, w - 120);
  int lx = w - 48, ly = low - 40; bool lp = pressed(A_LOCK, 0);
  _c->round(lx, ly, 44, 36, 6, lp ? T.ink : T.sf); _c->icon(IC_LOCK, lx + 11, ly + 7, 22, lp ? T.bg : T.ink);
  tap(lx - 4, ly - 2, 52, 42, A_LOCK, L("Заключи"));
  lx -= 50; lp = pressed(A_TORCH, 0);
  _c->round(lx, ly, 44, 36, 6, lp ? T.ink : T.sf); _c->icon(IC_TORCH, lx + 11, ly + 7, 22, lp ? T.bg : T.ink);
  tap(lx - 4, ly - 2, 50, 42, A_TORCH, L("Фенерче"));
  _c->noClip();
}

void App::dLock() {
  int w = _c->w();
  T = theme(true);
  _c->clear(T.bg);
  contour();
  uint32_t t = _h.now();
  char b[64] = "--:--", d[96] = "";
  snprintf(d, sizeof(d), "%s", L("часът не е сверен"));
  _scroll_max = 0;
  if (t) {
    uint32_t l = t + _h.tzOffset(t); Ymd q = ymd(l);
    static const char* const WD[] = {"неделя", "понеделник", "вторник", "сряда", "четвъртък", "петък", "събота"};
    static const char* const MO[] = {"яну", "фев", "март", "апр", "май", "юни", "юли", "авг", "сеп", "окт", "ное", "дек"};
    snprintf(b, sizeof(b), "%u:%02u", (unsigned)(l / 3600 % 24), (unsigned)(l / 60 % 60));
    snprintf(d, sizeof(d), "%s, %d %s", L(WD[q.wd]), q.d, L(MO[q.m - 1]));
  }
  int y = !tall() ? 14 : _nav ? 52 : 30;
  if (_nav && !tall()) _c->text(F30B, 20, 52, t ? b : _h.nodeName(), T.ink, w - 32);   // the next turn stands on top: a smaller clock under it
  else if (t) _c->text(F64B, 18, y, b, T.ink);
  else { _c->text(F14, 20, y + 14, L("Това е"), T.mu); _c->text(F30B, 20, y + 32, _h.nodeName(), T.ink, w - 32); }   // no dashes in place of a clock
  int bat = _h.battery();
  if (bat >= 0) { size_t n = strlen(d); snprintf(d + n, sizeof(d) - n, ", %d%%", bat); }
  _c->text(F15, 20, y + 76, d, T.mu, w - 32);
  int un = _st.unreadTotal();
  y += 106;
  if (un) {
    snprintf(b, sizeof(b), un == 1 ? L("%d ново") : L("%d нови"), un);
    int e = _c->text(F19B, 20, y, b, T.ac);
    std::string who;
    if (set.lock_text != 2) {
      int n = 0, all = 0;
      int newest = -1;
      for (int i : _st.byTime()) all += _st.at(i).unread && !_st.at(i).muted;
      for (int i : _st.byTime()) if (_st.at(i).unread && !_st.at(i).muted) { if (newest < 0) newest = i; if (n < 2) { who += (n ? all > 2 ? ", " : L(" и ") : "") + std::string(_st.at(i).name); n++; } }
      who = L("от ") + who + (all > 2 ? L(" и други") : "");
      int sk; const char* s = who.c_str(); int x = tall() ? 20 : e + 6, yy = tall() ? y + 26 : y;
      for (int r = 0; r < 2 && *s; r++) { int l = wrapLine(F18, s, w - 12 - x, &sk); _c->text(F18, x, yy, std::string(s, l).c_str(), T.ink); s += l + sk; yy += 23; x = 20; }
      if (set.lock_text == 1 && newest >= 0) { _c->text(F15, 20, yy + 2, noQuote(_st.at(newest).last.text).c_str(), T.mu, w - 32); }
    }
  }
  int bh = 46;
  if (!_team_note.empty() || set.back_state == 2) { std::string s = set.back_state == 2 ? L("Прибра ли се?") : _team_note.c_str(); _c->icon(IC_WARN, 18, _c->h() - bh - 27, 18, T.er); _c->text(F15, 42, _c->h() - bh - 28, s.c_str(), T.er, w - 54); }
  _c->fill(0, _c->h() - bh, w, bh, T.sf);
  _c->textFit(F16B, F14B, 20, _c->h() - bh + 13, set.unlock == 2 ? L("Отключи: задръж Wake") : set.unlock ? tall() ? L("Задръж Wake или User") : L("Задръж Wake или натисни User") : tall() ? L("Задръж Wake или 2 x User") : L("Задръж Wake или 2 пъти User"), T.ink, w - 26);
}

// "Кой ме чува": rings spread while the answers come in
void App::dNear() {
  int w = _c->w(), H = _c->h(), top = header(L("Кой ме чува"), nullptr);
  uint32_t t = _ms - _search_at;
  bool on = _search_at && t < SEARCH_MS;
  int cx = tall() ? w / 2 : 66, cy = tall() ? top + 58 : top + 72, R = tall() ? 52 : 58, lx = tall() ? 0 : 136, y = tall() ? top + 118 : top;
  _scroll_max = 0;
  if (!tall() && Canvas::size) { R = std::min(R, (H - 54 - top) / 2 - 5); cy = top + R + 4; }
  Near n[8];
  int cnt = _h.nearby(n, 8);
  const bool rings = !(tall() && Canvas::size > 0 && cnt); if (!rings) y = top;        // with large letters the names need the room
  if (rings) { _c->ring(cx, cy, R, 1, T.ln); _c->ring(cx, cy, R / 2, 1, T.ln); }
  if (rings && on && animLevel()) for (int k = 0; k < 3; k++) { int r = (t / 30 + k * R / 3) % R; if (r > 14) _c->ring(cx, cy, r, 2, r > R * 2 / 3 ? T.ln : T.ac); }
  if (rings) { _c->round(cx - 14, cy - 14, 28, 28, 14, T.ac); _c->icon(IC_RANGE, cx - 9, cy - 9, 18, T.on); }
  int by = tall() ? H - 50 : H - 54;
  if (on) timer(12, by + 22, tall() ? w - 24 : 108, SEARCH_MS - t, SEARCH_MS, T.ac, T.ln);
  else button(12, by, tall() ? w - 24 : 108, 44, L("Пак"), A_SEARCH, 0, true);
  if (!tall()) _c->fill(lx, top, 1, H - top, T.ln);
  if (!cnt) {
    const char* s = on ? L("Питам рипитърите наоколо") : L("Никой не отговори");
    int sk, yy = y + 14;
    while (*s) { int l = wrapLine(F16B, s, w - lx - 24, &sk); _c->text(F16B, lx + 12, yy, std::string(s, l).c_str(), T.mu); s += l + sk; yy += 21; }
  }
  for (int i = 0; i < cnt && y + 46 <= (tall() ? by : H); i++, y += 46) {
    char b[48];
    snprintf(b, sizeof(b), "↑ %d dB   ↓ %d dB", n[i].snr_out4 / 4, n[i].snr_in4 / 4);
    _c->text(F17B, lx + 12, y + 3, n[i].name, T.ink, w - lx - 60);
    _c->text(F14, lx + 12, y + 24, b, T.mu, w - lx - 60);
    int q = (n[i].snr_out4 < n[i].snr_in4 ? n[i].snr_out4 : n[i].snr_in4) / 4, bars = q >= 5 ? 4 : q >= 0 ? 3 : q >= -7 ? 2 : 1;   // the weaker way decides
    for (int k = 0; k < 4; k++) _c->round(w - 12 - (4 - k) * 8, y + 32 - (k + 1) * 6, 6, (k + 1) * 6, 1, k < bars ? heat(1 - (bars - 1) / 3.f, dark()) : T.ln);
    _c->fill(lx, y + 45, w - lx, 1, T.ln);
  }
}

// Puts the two pictures together where they are now; false = the slide is over.
bool App::slideScreens() {
  int w = _c->w(), h = _c->pixelRows(), e = ease(_slide_at, SLIDE_MS);
  if (e >= 1000) { _slide = 0; return false; }
  uint16_t* px = _c->pixels();
  if (_slide <= 2) {
    int d = w * (1000 - e) / 1000, k = w - d;
    for (int y = 0; y < h; y++) {
      uint16_t *to = px + y * w, *n = _new + y * w, *o = _old + y * w;
      if (_slide == 1) { memcpy(to, o + k, d * 2); memcpy(to + d, n, k * 2); }
      else { memcpy(to, n + d, k * 2); memcpy(to + k, o, d * 2); }
    }
  } else {
    int d = h * (1000 - e) / 1000;
    if (_slide == 3) { memcpy(px, _new + d * w, (h - d) * w * 2); memcpy(px + (h - d) * w, _old + (h - d) * w, d * w * 2); }
    else { memcpy(px, _old + (h - d) * w, d * w * 2); memcpy(px + d * w, _new + d * w, (h - d) * w * 2); }
  }
  return true;
}

// Talking and listening: the wave runs from right to left, the bar below shows what is left of the 30 seconds.
void App::dTalk() {
  int w = _c->w(), H = _c->h(), i = _tk_to.kind ? _st.ensure(_tk_to, nullptr) : -1;
  const char* name = i >= 0 ? _st.at(i).name : "";
  char b[96];
  _scroll_max = 0;
  auto lines = [&](const Font& f, int y, const char* s, uint16_t c, int step, int x = 12, int less = 0) { int sk; while (*s) { int l = wrapLine(f, s, w - 12 - x - less, &sk); _c->text(f, x, y, std::string(s, l).c_str(), c); s += l + sk; y += step; } return y; };
  auto wave = [&](int mid, int half, uint16_t c) {
    int n = (w - 24) / 6;
    if (n > BARS) n = BARS;
    int x = (w - n * 6) / 2 + 1;
    for (int k = 0; k < n; k++, x += 6) { int h = 2 + _bars[BARS - n + k] * (half - 2) / 100; _c->round(x, mid - h, 4, h * 2, 2, k < n / 4 ? T.ln : k < n / 2 ? T.mu : c); }
  };
  if (_tk != TK_IDLE) {
    bool in = _tk == TK_LISTEN;
    uint16_t c = in ? T.ok : T.ac;
    uint32_t t = _ms - _tk_at;
    if (in) snprintf(b, sizeof(b), "%s", _tk_who[0] ? _tk_who : name); else snprintf(b, sizeof(b), L("До %s"), name);
    _c->text(F19B, 12, 12, b, T.ink, w - 24);
    _c->text(F15, 12, 38, in ? (_tk_to.kind == 'c' ? name : L("говори")) : _tk == TK_CALL ? L("Обаждам се, говори") : _tk == TK_TALK ? L("В ефир, говори") : L("Довършвам изпращането"), c, w - 24);
    int mid = (60 + H - 62) / 2, half = (H - 62 - 60) / 2 - 6;
    if (half > 62) half = 62;
    wave(mid, half, c);
    if (in) button(12, H - 58, w - 24, 48, L("Спри"), A_TALK_STOP, 0, false);
    else {
      uint32_t left = t < _tk_max ? _tk_max - t : 0;
      if (_tk == TK_SENDING) _c->text(F16B, 12, H - 44, L("Готово, може да пуснеш"), T.ink, w - 24);
      else { snprintf(b, sizeof(b), tall() ? L("Пусни за край. Още %d сек") : L("Пусни, за да спреш. Още %d сек"), (int)((left + 999) / 1000)); _c->text(tall() ? F14 : F16B, 12, H - 44, b, T.ink, w - 24); timer(12, H - 16, w - 24, left, _tk_max, T.ac, T.ln); }
    }
    return;
  }
  int bh = 72, by = H - bh - 12;
  if (!_voice) {
    int y = header(L("Говори"), nullptr) + 12;
    y = lines(F19B, y, L("Говорът е изключен"), T.ink, 24) + 2;
    lines(F15, y, L("Докато е изключен, никой не може да ти говори. Включи го и от двете страни."), T.mu, 20);
    button(12, by, w - 24, bh, L("Включи говора"), A_VOICE, 0, true, F19B);
    return;
  }
  int top = header(L("Говори"), nullptr, i < 0 ? L("Изключи") : L("Смени"), i < 0 ? A_VOICE : A_TALK_PICK), y = top + 10;
  if (i < 0) {
    lines(F18, y, L("Гласът стига само направо, без рипитър."), T.mu, 23);
    button(12, by, w - 24, bh, L("Избери с кого"), A_TALK_PICK, 0, true, F19B);
    return;
  }
  button(w - 92, top + 8, 80, 40, L("Изключи"), A_VOICE, 0, false, F14B);
  int heard = _h.lastSpeech(), side = heard ? 92 : 0;   // the last voice once more, under the switch
  if (heard) button(w - 92, top + 54, 80, 40, _h.replaying() ? L("Спри") : L("Чуй пак"), A_REPLAY, 0, false, F14B);
  _c->text(F14, 12, y, _tk_to.kind == 'c' ? L("Всички в канала") : L("Говориш с"), T.mu, w - 112);
  _c->text(F22, 12, y + 17, name, T.ink, w - 112);
  y += 48;
  if (_tk_note[0]) {
    bool bad = _tk_tone == TONE_BAD;
    if (bad) _c->icon(IC_WARN, 12, y + 2, 18, T.er);
    y = lines(F16B, y, _tk_note, bad ? T.er : _tk_tone == TONE_GOOD ? T.ok : T.ink, 21, bad ? 36 : 12, side);
  }
  else {
    y = lines(F15, y, L("Гласът стига само направо, без рипитър."), T.mu, 19, 12, side);
    snprintf(b, sizeof(b), L("Този час: още %d мин говор"), _h.talkLeft() / 60);
    if (y + 20 < by) _c->text(F14, 12, y + 2, b, T.mu, w - 24 - (y < top + 90 ? side : 0));
  }
  if (heard && _sp_ts && y + 42 < by && tall()) { snprintf(b, sizeof(b), L("Последно говори %s, %s"), _sp_who.c_str(), ago(_sp_ts).c_str()); _c->text(F14, 12, by - 30, b, T.mu, w - 24); }
  if (_tk_back_at) timer(12, by - 8, w - 24, _tk_back_at - _ms, ANSWER_MS, T.ok, T.ln);
  const char* t = _tk_back_at ? L("Задръж и отговори") : L("Задръж и говори");
  const Font& f = tall() ? F17B : F19B;
  bool p = pressed(A_TALK, 0);
  foot(bh + 12);
  _c->round(12, by, w - 24, bh, 12, p ? T.ink : T.ac);
  if (_c->low > _c->real(by)) _over = true;
  Canvas::Size z(Canvas::fits(f, t, w - 70)); const int low = _c->low;
  int tw = Canvas::textW(f, t), x = (w - tw - 30) / 2;
  _c->icon(IC_MIC, x, by + (bh - 22) / 2, 22, p ? T.bg : T.on); _c->text(f, x + 30, by + (bh - f.height) / 2, t, p ? T.bg : T.on); _c->low = low;
  hit(12, by, w - 24, bh, A_TALK, 0, t);
}

void App::draw(Canvas& c) {
  _c = &c; _ticks = false;
  const Alarm* al = alarm(); if (al) _slide = 0;
  const size_t whole = c.w() * c.pixelRows() * 2;
  if (_slide == 5) { _slide = _slide_to; _slide_at = stamp() - 16; }    // both pictures are ready since the last frame: it starts now, however long the drawing took
  if (_slide && _slide_at) {
    _dirty = _moving = false; _drawn_at = _ms;
    if (slideScreens()) return;
  }
  if (_slide && (!_old || !_drawn_at || _old_w != c.w())) _slide = 0;
  if (_slide) memcpy(_old, c.pixels(), whole);                          // what is on the screen now
  _old_w = c.w();
  _dirty = _moving = false;
  _drawn_min = _h.now() / 60;
  _drawn_at = _ms;
  _sending = false;
  T = theme(dark());
again:
  _hits.clear(); _foot = 0;
  Canvas::size = set.text < TEXTS ? set.text : 0;
  if (_scr != _fit_scr) { _fit_scr = _scr; _fit = TEXTS - 1; }
  static const Screen CHARTS[] = {S_AIR, S_BATTERY, S_SKY, S_TALK};      // the picture or the large button needs the room
  if (!al) Canvas::size = std::min<int>(Canvas::size, std::find(std::begin(CHARTS), std::end(CHARTS), _scr) != std::end(CHARTS) && !(_scr == S_AIR && _air == 2) ? std::min<int>(_fit, 1) : _fit);
  // where the finger must find things at once, or a picture needs every pixel, only the letters grow
  static const Screen AS_IS[] = {S_MAP, S_KEYS, S_LOCK, S_PIN, S_CLOCK, S_TORCH, S_QR, S_TEST_TOUCH};
  const bool as_is = al || std::find(std::begin(AS_IS), std::end(AS_IS), _scr) != std::end(AS_IS), bar = _scr <= S_MORE && !_picking && !_tk_pick && _fwd.empty(), full = _scr == S_TALK;
  c.stretch(as_is ? 100 : TEXT_PERCENT[Canvas::size], bar ? 28 : full ? 0 : 44, bar ? set.nav ? 42 : 48 : _scr == S_CHAT ? 46 : 0);
  c.noClip();
  c.clear(T.bg); c.low = 0; _over = false; _btop = c.pixelRows();
  if (al) dAlarm(*al);
  else switch (_scr) {
    case S_HOME: dHome(); _scroll_max = 0; break;
    case S_CHATS: dChats(); break;
    case S_PEOPLE: dPeople(); break;
    case S_MAP: dMap(); _scroll_max = 0; break;
    case S_MORE: dMore(); break;
    case S_CHAT: dChat(); break;
    case S_KEYS: dKeys(); break;
    case S_READY: dReady(); break;
    case S_QUICK: dQuick(); break;
    case S_SETTINGS: dSettings(); break;
    case S_BATTERY: dBattery(); break;
    case S_NEAR: dNear(); break;
    case S_LOCK: dLock(); break;
    case S_TALK: dTalk(); break;
    case S_GROUP: dGroup(); break;
    case S_RADIO: dRadio(); break;
    case S_FIRST: dFirst(); break;
    case S_CHOICE: dChoice(); break;
    case S_COLOR: dColor(); break;
    case S_CONTACT: dContact(); break;
    case S_FOUND: dFound(); break;
    case S_ASK: dAsk(); break;
    case S_MSG: dMsg(); break;
    case S_HIDDEN: dHidden(); break;
    case S_ANSWERS: dAnswers(); break;
    case S_RANGE: dRange(); break;
    case S_AIR: dAir(); break;
    case S_REPS: dReps(); break;
    case S_REP: dRep(); break;
    case S_REP_SET: dRepSet(); break;
    case S_REP_CLI: dRepCli(); break;
    case S_REP_NEAR: dRepNear(); break;
    case S_FIND: dFind(); break;
    case S_PLACES: dPlaces(); break;
    case S_TRACKS: dTracks(); break;
    case S_WHERE: dWhere(); break;
    case S_MAPINFO: dMapInfo(); break;
    case S_MAPS: dMaps(); break;
    case S_TEST: dTest(); break;
    case S_SKY: dSky(); break;
    case S_TEST_SOUND: dTestSound(); break;
    case S_TEST_TOUCH: dTestTouch(); break;
    case S_TEST_KEYS: dTestKeys(); break;
    case S_VERSION: dVersion(); break;
    case S_JOB: dJob(); break;
    case S_COPY: dCopy(); break;
    case S_CRASH: dCrash(); break;
    case S_CLOCK: dClock(); break;
    case S_EMPTY: dEmpty(); break;
    case S_PIN: dPin(); break;
    case S_SHARE: dShare(); break;
    case S_SOS: dSos(); break;
    case S_UP: dUp(); break;
    case S_UP_GET: dUpGet(); break;
    case S_UP_ASK: dUpAsk(); break;
    case S_UP_CHANNEL: dUpChannel(); break;
    case S_UP_RUN: dUpRun(); break;
    case S_UP_KEPT: dUpKept(); break;
    case S_UP_VERS: dUpVers(); break;
    case S_UP_CFG: dUpCfg(); break;
    case S_WIFI: dWifi(); break;
    case S_TORCH: dTorch(); break;
    case S_QR: dQr(); break;
    case S_SLOTS: dSlots(); break;
    case S_WEB: dWeb(); break;
    case S_GETMAP: dGetMap(); break;
    case S_USB: dUsb(); break;
    case S_LOST: dLost(); break;
    case S_ERASE: dErase(); break;
    case S_MENU: dMenu(); break;
    case S_LAYOUT: dLayout(); break;
    case S_PICKFN: dPickFn(); break;
    case S_REGION: dRegion(); break;
    case S_TEAM: dTeam(); break;
    case S_BACKHOME: dBack(); break;
    case S_BOARD: dBoard(); break;
    case S_DIAG: dDiag(); break;
    case S_COVER: dCover(); break;
    case S_MOUNT: dMount(); break;
    case S_PROFILE: dProfile(); break;
    case S_PICKSITE: dPickSite(); break;
  }
  // a screen that does not move and has more on it than fits: the same with smaller letters, as long as it is open
  if (!al && !as_is && !bar && Canvas::size && _scroll_max <= 0 && (_over || c.low > _btop)) { _fit = Canvas::size - 1; goto again; }
  if (!al && _scr <= S_MORE && !_picking && !_tk_pick && _fwd.empty() && (_scr != S_MAP || !_full)) nav(_scr);
  if (!al && _scr == S_LOCK && _nav) navBanner(0);
  _toast_h = 0;
  if (!al && _toast[0] && _scr != S_LOCK) {               // over the title: what the screen says stays free
    int n, sk, w = c.w();
    if (_scr == S_MAP && _full && _mm == MM_NAV && mapUi() && Canvas::textW(F16B, _toast) + 28 <= w - 104) {   // the turns stand there: next to "Стоп"
      int tw = Canvas::textW(F16B, _toast) + 28, x = 100 + (w - 104 - tw) / 2, y = c.h() - 43;
      _c->round(x - 1, y - 1, tw + 2, 38, 19, T.bg); _c->round(x, y, tw, 36, 18, T.ink); _c->textC(F16B, x + tw / 2, y + 7, _toast, T.bg); timer(x + 18, y + 30, tw - 36, _toast_until - _ms, TOAST_MS, T.ac, T.mu);
    } else {
      n = wrapLine(F16B, _toast, w - 24, &sk); const char* more = _toast + n + sk; int h = *more ? 56 : 44;
      _c->fill(0, 0, w, h, T.ink); _c->textC(F16B, w / 2, *more ? 6 : 11, std::string(_toast, n).c_str(), T.bg);
      if (*more) { if (Canvas::textW(F16B, more) > w - 24) _c->text(F16B, 12, 28, more, T.bg, w - 24); else _c->textC(F16B, w / 2, 28, more, T.bg); }
      timer(0, h - 3, w, _toast_until - _ms, TOAST_MS, T.ac, T.mu); _toast_h = c.real(h);
    }
  }
  dHold();
  if (_slide) { memcpy(_new, c.pixels(), whole); memcpy(c.pixels(), _old, whole); _slide_to = _slide; _slide = 5; _moving = true; return; }
  // the last seconds before the screen turns off
  uint32_t idle = _down && !_map_lock ? 0 : _ms - _input, off = offAfter();
  if (al) {}
  else if (_scr == S_LOCK) timer(0, c.h() - 49, c.w(), off - idle, off, T.ac, T.ln);
  else if (idle + WARN_MS > off) timer(0, 0, c.w(), off - idle, WARN_MS, T.ac, T.ln);
}

}  // namespace l2
