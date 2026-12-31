// SPDX-License-Identifier: GPL-3.0-only
// The device itself: the check of the hardware, versions, copies, the unlock code; and telling others where we are, SOS.
#include "App.h"
#include "Backup.h"
#include "Spare.h"
#include "Voice.h"
#include <algorithm>
#include <math.h>
#include <string.h>

namespace l2 {

static constexpr uint32_t SOS_COUNT_MS = 10000, SOS_EVERY_MS = 300000, SOS_AGAIN_MS = 60000, HEALTH_MS = 1000;
static constexpr uint32_t SOS_HOLD_MS = 3000;
static constexpr uint32_t SKY_LIT_MS = 600000, TORCH_MS = 600000, QR_MS = 120000;
static constexpr uint32_t SHARE_MS[] = {300000, 900000, 1800000, 3600000}, SHARE_S[] = {3600, 3 * 3600, 8 * 3600, 0};
static constexpr int PIN_MIN = 4, PIN_MAX = 8, PIN_FREE = 5;     // wrong codes before it makes one wait
static constexpr uint32_t EMPTY_LOOK_MS = 10000, EMPTY_COUNT_MS = 30000, EMPTY_LATER_MS = 600000; static constexpr int EMPTY_LOOKS = 6;   // a minute long, not only while it sends

void App::devOpen(Screen s) {
  if (s == S_TEST) { _health_at = 0; if (!set.tested) { set.tested = 1; _h.saveSettings(set); } }
  if (s == S_TEST_TOUCH) { _spots = 0; _fx = -1; }
  if (s == S_VERSION) { _ver = Versions(); _h.versions(_ver); }
  if (s == S_SKY) { if (_scr == S_TEST || _scr == S_WHERE) _sky_back = _scr; _sky_open = _ms; }
  if (s == S_COPY) _copies.clear();
  if (s == S_CLOCK && _scr != S_LOCK) { _clock_back = _scr == S_TEST ? S_TEST : _scr == S_ASK && _q_back == S_CHAT ? S_CHAT : S_GROUP; clockOpen(); }
  if (s == S_TORCH && _scr != S_TORCH) { _torch_back = _scr; _lit_at = _ms; Settings b = set; b.brightness = 100; _h.applySettings(b); }
  if (_scr == S_TORCH && s != S_TORCH) _h.applySettings(set);
  if (s == S_QR) _lit_at = _ms;
  if (s == S_SLOTS && _scr != S_ASK) _slot_del = false;
  if (s == S_ERASE && _scr != S_PIN && _scr != S_JOB) _er_chats = true;
  if (s == S_CRASH) { _crash.resize(6); _crash.resize(_h.crashes(_crash.data(), 6)); }
  if (_scr == S_TEST_SOUND && s != S_TEST_SOUND) { _h.echo(false); _echo = 0; }
}

void App::device(uint32_t ms) {
  if (_scr == S_TEST && _on && (!_health_at || ms - _health_at >= HEALTH_MS)) { _health_at = stamp(); _h.health(_hw_ok); _dirty = true; }
  if (_scr == S_SKY && _on) {
    if (ms - _sky_at >= 1000) { _sky_at = ms; _dirty = true; }
    if (ms - _sky_open < SKY_LIT_MS) _input = ms;                  // outside one looks at it now and then
  }
  if (_on && ((_scr == S_TORCH && ms - _lit_at < TORCH_MS) || (_scr == S_QR && ms - _lit_at < QR_MS))) _input = ms;
  if (_scr == S_TEST_SOUND) {
    int p = _h.echoPhase();
    if (p != _echo) { _echo = p; _dirty = true; }
    if (p == 1 || p == 2) { _input = ms; _anim = true; }
  }
  if (_job_on) {
    int v = _h.job(_job_note);
    if (v != _job_now) { _job_now = v; _dirty = true; }
    if (v < 0 || v > 1000) _job_on = false;
    _input = ms;
  }
  if (_h.replaying()) _anim = true;
  if (_lost && !locked() && _scr != S_LOST && _scr != S_COPY && _scr != S_ASK && _scr != S_KEYS && _scr != S_JOB && _scr != S_PIN && _scr != S_EMPTY && _scr != S_USB) go(S_LOST);   // first this
  // an empty battery: it says so, saves everything and switches off, better than to stop in the middle of a write
  if (ms - _empty_look >= EMPTY_LOOK_MS) {
    _empty_look = ms;
    int mv = set.bat_ok && !set.bat_stay ? _h.batteryMv() : 0;
    _empty_n = mv && mv <= (set.sos || _sos_at ? OFF_SOS_MV : OFF_MV) && !_h.powered() ? _empty_n + 1 : 0;
  }
  bool busy = talking() || _job_on || _h.upRun().runs();
  if (_empty_later && (int32_t)(ms - _empty_later) >= 0) _empty_later = 0;
  if (!_empty_at && _empty_n >= EMPTY_LOOKS && !busy && !_empty_later) { wake(); _empty_at = stamp(); go(S_EMPTY); beep(2); }
  if (_empty_at) {
    if (busy || !_empty_n) { _empty_at = 0; if (_scr == S_EMPTY) go(S_HOME); }       // a call came in, or a charger was put on it
    else if (ms - _empty_at >= EMPTY_COUNT_MS) { _empty_at = 0; _empty_n = 0; _h.powerOff(); }
    else { _input = ms; _anim = true; }
  }
  if (_scr == S_PIN && _pin_until) { if ((int32_t)(ms - _pin_until) >= 0) { _pin_until = 0; _dirty = true; } else _anim = true; }
  alarmTick(ms);
  if (_down && _p.act == A_SOS_NO && set.sos && !_sos_at) { _anim = true; if (ms - _al_down >= SOS_HOLD_MS) { _p = Hit{}; beep(1); act(A_SOS_NO, 1); } }
  if (_down && _p.act == A_ERASE && !_p.arg) { _anim = true; if (ms - _al_down >= SOS_HOLD_MS) { _p = Hit{}; beep(1); act(A_ERASE, 1); } }
  // SOS: ten seconds to change one's mind, then again and again until it is stopped
  if (_sos_at) {
    _input = ms; _anim = true;
    if (ms - _sos_at >= SOS_COUNT_MS) { _sos_at = 0; set.sos = 1; _sos_n = _sos_got = 0; memset(_sos_ids, 0, sizeof(_sos_ids)); _sos_next = ms; _h.saveSettings(set); gpsNeed(); _dirty = true; }
    else if ((ms - _sos_at) / 1000 != (_drawn_at - _sos_at) / 1000 && _on) _h.beep(2);
  }
  Fix sf; bool fresh = set.sos && _h.fix(sf) && (sf.live || sf.age_s < 120);
  if (set.sos && ((int32_t)(ms - _sos_next) >= 0 || (fresh && !_sos_fresh && _sos_n && ms - _sos_last >= SOS_AGAIN_MS))) {   // the first good place goes out at once
    if (_sos_n == 0) gpsNeed();              // also when it goes on after a restart
    std::string t = L("SOS! Нужна е помощ. "), w; bool known = whereText(w); int b = _h.battery();
    t += known ? w : std::string(L("Още не знам къде съм."));
    if (b >= 0) t += std::string(". ") + L("Батерия ") + std::to_string(b) + "%";
    bool ok = autoSend(sosTo(), t);
    if (ok) { _sos_ids[_sos_n % 4] = _auto_id; _sos_n++; _sos_last = ms; _sos_fresh = fresh; }
    _sos_next = ms + (!ok ? 15000 : fresh || _sos_n >= 5 ? SOS_EVERY_MS : SOS_AGAIN_MS); _dirty = true;    // without a good place: sooner, but not for ever
  }
  if (set.share_until && (int32_t)(ms - _share_next) >= 0) {
    uint32_t t = _h.now(); std::string w;
    if (t && set.share_until != 0xFFFFFFFF && t >= set.share_until) { shareStop(); toast(L("Вече не казвам къде съм")); }
    else if (_h.txOn() && !_h.canSend(set.share_to)) { shareStop(); toast(L("Вече не казвам къде съм")); }      // that contact or channel is gone
    else if (!whereText(w)) _share_next = ms + 60000;
    else { bool ok = autoSend(set.share_to, L("Място: ") + w); if (ok) _share_n++; _share_next = ms + (ok ? SHARE_MS[set.share_every & 3] : 60000); _dirty = true; }
  }
}

// "42.58220, 23.29270" and how old it is, when the GPS does not have it now
bool App::whereText(std::string& out, std::string* old) {   // old: how old the place is, apart, for the screen
  Fix f;
  if (!_h.fix(f)) return false;
  char b[48]; snprintf(b, sizeof(b), "%.5f, %.5f", f.lat, f.lon); out = b;
  const std::string phone = L("от телефона") + (f.age_s >= 120 ? ", " + span(f.age_s) + L(" по-рано") : std::string());
  if (old) { *old = f.phone ? phone : f.age_s == 0xFFFFFFFF ? L("старо място") : !f.live && f.age_s >= 120 ? L("мястото е отпреди ") + span(f.age_s) : ""; return true; }
  if (f.phone) out += " (" + phone + ")";
  else if (f.age_s == 0xFFFFFFFF) out += std::string(" (") + L("старо място") + ")";
  else if (!f.live && f.age_s >= 120) out += " (" + span(f.age_s) + L(" по-рано") + ")";
  return true;
}
// a message nobody typed: it does not mark the chat as read
bool App::autoSend(const ConvKey& to, const std::string& s) {
  if (!to.kind || !_h.canSend(to) || _h.upRun().onSide()) return false;   // it tries again soon
  int i = _st.ensure(to, nullptr);
  Msg m; m.out = 1; m.ts = _h.now(); m.text = s; clipText(m.text, _h.maxText(to)); m.state = to.kind == 'd' ? ST_SENDING : ST_SENT;
  uint32_t id = _auto_id = _st.add(i, m);
  if (!_h.send(to, id, m.text.c_str())) { if (id) _st.setState(to, id, ST_FAILED); return false; }
  return true;
}
void App::gpsNeed() {
  bool sos = set.sos || _sos_at;
  bool more = set.share_until || set.team_on || _cov_on || set.back_state == 2 || (set.back_state == 1 && (_back_told || !_h.now()));   // the hour it waits for has to be known
  if ((sos || more) && !_h.gps()) { _h.setGps(true); _gps_mine = true; }
  else if (!sos && !more && _gps_mine) { _gps_mine = false; if (!_nav && !_rec) _h.setGps(false); }   // it was off before us
  _h.gpsStay(_nav || sos ? 2 : _rec || _cov_on ? 1 : 0);
}
void App::shareStop() { set.share_until = 0; _h.saveSettings(set); gpsNeed(); _dirty = true; }
void App::sosEnd() { bool ran = set.sos; _sos_at = 0; set.sos = 0; _presses = 0; _h.saveSettings(set); gpsNeed(); if (ran) toast(L("SOS е спрян")); }
// it was deleted or blocked: nothing goes there any more, and SOS asks for someone else
void App::forgetTo(const ConvKey& k) {
  if (set.back_to == k) { if (set.back_state) toast(L("Няма вече кой да чака, че се прибираш")); set.back_to = ConvKey{}; set.back_state = 0; _h.saveSettings(set); }
  if (set.team == k) { set.team = ConvKey{}; set.team_on = 0; _h.saveSettings(set); }
  if (boardAt(k) >= 0) boardPut(k, false);
  for (auto& s : set.scopes) if (s.ch.kind && s.ch == k) { s = Scope(); _h.saveSettings(set); }
  bool share = set.share_to == k, sos = set.sos_to == k, other = set.sos_else == k;
  if (!share && !sos && !other) return;
  if (share) { set.share_to = ConvKey{}; set.share_until = 0; }
  if (sos) set.sos_to = ConvKey{};
  if (other) set.sos_else = ConvKey{};
  if (!set.sos_to.kind && !set.sos_else.kind) { set.sos = 0; _sos_at = 0; }
  _h.saveSettings(set); gpsNeed();
}
ConvKey App::sosTo() { return set.sos_else.kind && (!set.sos_to.kind || (_h.txOn() && !_h.canSend(set.sos_to))) ? set.sos_else : set.sos_to; }
void App::sosAsk() {
  if (set.sos) { go(S_SOS); return; }
  ConvKey to = sosTo();
  if (!to.kind || (_h.txOn() && !_h.canSend(to))) { go(S_SOS); toast(L("Първо избери до кого")); _h.beep(2); return; }      // with a code that is asked first
  _sos_at = stamp(); go(S_SOS); gpsNeed();
}

std::string App::whoIs(const ConvKey& k) const { int i = k.kind ? _st.find(k) : -1; return k.kind ? i >= 0 ? std::string(_st.at(i).name) : std::string("?") : std::string(L("избери")); }
void App::picked(const ConvKey& k) {
  if (!_pick_for) { _tk_to = k; talkOpen(_tk_back); return; }
  if (_pick_for >= 4) { (_pick_for == 4 ? set.back_to : set.team) = k; if (_pick_for == 5 && !k.kind) set.team_on = 0; _h.saveSettings(set); pickBack(); return; }
  (_pick_for == 1 ? set.share_to : _pick_for == 2 ? set.sos_to : set.sos_else) = k; _h.saveSettings(set); go(_pick_for == 1 ? S_SHARE : S_SOS);
}
void App::pickBack() { if (_pick_for == 4) go(S_BACKHOME); else if (_pick_for == 5) go(S_TEAM); else if (_pick_for) go(_pick_for == 1 ? S_SHARE : S_SOS); else talkOpen(_tk_back); }

// ---------------------------------------------------------------- the check of the hardware

void App::dTest() {
  int top = header(L("Проверка"), nullptr);
  const Health& h = _hw_ok; char b[48];
  std::vector<Row> l;
  auto tried = [&](int r) { return r == 1 ? IC_CHECK : r == 2 ? IC_WARN : -1; };
  auto part = [&](const char* t, const std::string& v, int r, Act a = A_NONE, int arg = 0) { l.push_back({tried(r) < 0 ? (int)IC_UNTRIED : tried(r), t, v, a, arg, r == 2}); };   // r: 0 not known yet, 1 good, 2 bad
  bool snd = h.speaker && h.mic;
  part(L("Микрофон, звук"), !snd ? !h.mic && !h.speaker ? L("не отговарят") : h.mic ? L("няма говорител") : L("няма микрофон") : _t_sound == 1 ? L("чува се") : _t_sound == 2 ? L("не се чу") : L("опитай"), !snd ? 2 : _t_sound, A_GO, S_TEST_SOUND);
  part(L("Допир"), !h.touch ? L("не отговаря") : _t_touch ? L("работи") : L("опитай"), !h.touch ? 2 : _t_touch, A_GO, S_TEST_TOUCH);
  part(L("Бутони"), !h.expander ? L("Wake не отговаря") : _t_keys == 3 ? L("работят") : L("опитай"), !h.expander ? 2 : _t_keys == 3, A_GO, S_TEST_KEYS);
  if (h.card) snprintf(b, sizeof(b), h.card_mb >= 1024 ? "%u GB, %s" : "%u MB, %s", (unsigned)(h.card_mb >= 1024 ? (h.card_mb + 512) / 1024 : h.card_mb), h.map ? L("с карта на БГ") : L("без карта на БГ"));
  if (tall() && h.card) snprintf(b, sizeof(b), "%s", h.map ? L("с карта на БГ") : L("без карта на БГ"));
  part("microSD", h.card ? b : h.card_bad ? L("не е FAT32") : L("не я виждам"), h.card ? 1 : h.card_bad ? 2 : 0, A_GO, S_MAPINFO);
  if (h.gps_on && h.gps_talks) snprintf(b, sizeof(b), h.fix ? L("%d сателита") : !h.heard && _h.sky().shorted() ? L("антената е на късо") : L("търси, чува %d"), h.fix ? h.sats : h.heard); else snprintf(b, sizeof(b), "%s", h.gps_on ? L("мълчи") : L("изключен, пусни го"));
  part("GPS", b, h.gps_on ? h.fix ? 1 : h.gps_talks && !(!h.heard && _h.sky().shorted()) ? 0 : 2 : 0, h.gps_on ? A_GO : A_GPS, h.gps_on ? h.fix ? (int)S_WHERE : (int)S_SKY : 1);
  part(L("Батерия"), h.mv ? num("%.2f V", h.mv / 1000.) : L("не се чете"), h.mv ? 1 : 2, A_GO, S_BATTERY);
  snprintf(b, sizeof(b), L("шум %d dBm"), (int)h.noise);
  part(L("Радио"), !h.radio ? L("не отговаря") : h.noise ? b : L("готово"), h.radio ? 1 : 2, A_GO, S_AIR);
  part(L("Часовник"), _h.now() ? L("сверен") : L("чака GPS или телефона"), _h.now() ? 1 : 0, A_GO, S_CLOCK);
  if (h.card) l.push_back({IC_PLUS, L("Запиши я на картата"), "", A_ROW, D_CRASH_CARD, false});
  rows(top, l);
}

// Why there is no place yet: each satellite the module hears and how well. Under about 25 dB-Hz it cannot read from it where it is.
void App::dSky() {
  int w = _c->w(), H = _c->h(), top = header(L("Сателити"), nullptr), n, sk; char b[160];
  _scroll_max = 0;
  const Sky& s = _h.sky();
  if (!_h.gps()) { _c->text(F16B, 12, top + 12, L("GPS е изключен"), T.ink); button(12, H - 60, w - 24, 48, L("Включи GPS"), A_GPS, 1, true, F17B); return; }
  int heard = s.heard(_ms), strong = s.heard(_ms, Sky::STRONG), y = top + 4; bool talks = s.talks(_ms), fix = fixNow() && _fix.live;
  uint32_t secs = (_ms - s.from()) / 1000;
  if (fix) snprintf(b, sizeof(b), L("Мястото е намерено, %d сателита"), _fix.sats); else snprintf(b, sizeof(b), L("Търси от %s"), secs < 60 ? L("по-малко от минута") : span(secs).c_str());
  _c->text(tall() ? F15 : F16B, 12, y, b, T.ink, w - 24); y += 21;
  if (!talks) snprintf(b, sizeof(b), "%s", secs < 5 ? L("Модулът тръгва") : L("Модулът мълчи. Опитай „Отначало“."));
  else if (!heard && s.shorted()) snprintf(b, sizeof(b), "%s", s.gave_up ? L("Антената дава късо съединение. Пусках го отначало 3 пъти, иска ремонт.") : L("Антената дава късо съединение. Сам опитвам отначало."));
  else if (!heard) snprintf(b, sizeof(b), "%s", s.gave_up ? L("Не чува нито един, и след 3 опита отначало. Излез на открито.") : L("Не чува нито един. Дръж го изправен на открито, с антената нагоре."));
  else if (fix && s.found_ms) snprintf(b, sizeof(b), L("Намерено за %s. Чува %d, силни %d."), span(s.found_ms / 1000).c_str(), heard, strong);
  else snprintf(b, sizeof(b), L("Чува %d, силни %d. Трябват поне 4."), heard, strong);
  for (const char* q = b; *q; q += n + sk) { n = wrapLine(F14, q, w - 24, &sk); _c->text(F14, 12, y, std::string(q, n).c_str(), T.mu); y += 18; }
  const int by = H - 46, line = by - 20, base = line - 18, gy = y + 18, gh = base - gy, SNR = 50;
  Sat l[16]; int cols = (w - 24) / 27, k = s.list(_ms, l, cols < 16 ? cols : 16);
  _c->fill(12, base, w - 24, 1, T.ln);
  { Canvas::Size z(0); for (int i = 0; i < k; i++) {
    int x = 12 + i * 27, v = l[i].snr > SNR ? SNR : l[i].snr, h = v * gh / SNR;
    if (h) _c->fill(x, base - h, 23, h, heat(v >= 40 ? 0 : (40 - v) / 25.f > 1 ? 1 : (40 - v) / 25.f, dark()));
    snprintf(b, sizeof(b), "%d", l[i].snr); _c->textC(F13, x + 11, base - h - 16, b, T.ink);
    snprintf(b, sizeof(b), "%c%d", l[i].sys, l[i].id); _c->textC(F13, x + 11, base + 2, b, T.mu);
  } }
  SatNews o; _h.satNews(o); uint16_t c = T.mu; bool bad = !heard && s.shorted();
  if (bad) snprintf(b, sizeof(b), "%s", s.antenna);
  else if (o.st == 1) snprintf(b, sizeof(b), "%s", L("Свалям къде са сателитите"));
  else if (o.st < 0) { snprintf(b, sizeof(b), "%s", L(o.note)); c = T.er; }
  else if (o.count) snprintf(b, sizeof(b), L("Знае къде са %d, от %s"), o.count, o.age_s < 60 ? L("сега") : span(o.age_s).c_str());
  else snprintf(b, sizeof(b), "%s", L("Без данни от Wi-Fi, по-бавно"));
  char d[40]; snprintf(d, sizeof(d), L("данни: %u, грешни %u"), (unsigned)s.good, (unsigned)s.bad); 
  if (!heard && !bad && !o.st && !o.count) snprintf(b, sizeof(b), "%s", d);                      // whether the module speaks at all matters only while it hears none
  else if (!heard && Canvas::textW(F13, b) + Canvas::textW(F13, d) + 20 <= w - 24) _c->textR(F13, w - 12, line, d, T.mu);
  _c->text(F13, 12, line, b, c, w - 24);
  int bw = (w - 30) / 2; button(12, by, bw, 38, L("Отначало"), A_ROW, D_SKY, false); button(18 + bw, by, bw, 38, o.st == 1 ? L("Свалям") : tall() ? L("По Wi-Fi") : L("Данни по Wi-Fi"), A_ROW, D_SATS, false);
}

void App::dTestSound() {
  int w = _c->w(), H = _c->h(), y = header(L("Микрофон, звук"), nullptr) + 14, sk; _scroll_max = 0;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  if (_echo == 1 || _echo == 2) {
    say(_echo == 1 ? L("Кажи нещо, слушам") : L("Сега ти го пускам"), F19B, _echo == 1 ? T.ac : T.ok, 26);
    int v = _h.level(), n = (w - 24) / 14, on = (n * v + 50) / 100, mid = (y + H) / 2;
    for (int i = 0; i < n; i++) { int hh = 14 + i * 40 / n; _c->round(12 + i * 14, mid + 26 - hh, 10, hh, 3, i < on ? _echo == 1 ? T.ac : T.ok : T.ln); }
    return;
  }
  if (_echo == 3) {
    say(L("Чу ли гласа си ясно?"), F19B, T.ink, 26);
    int bw = (w - 32) / 2;
    button(12, H - 64, bw, 52, L("Не"), A_ROW, D_NOT_HEARD, false); button(20 + bw, H - 64, bw, 52, L("Да"), A_ROW, D_HEARD, true);
    return;
  }
  if (_echo == 4) say(L("Звукът не тръгна."), F19B, T.er, 26);
  say(L("Говори три секунди от една педя, после ще чуеш същото."), F18, T.ink, 23);
  if (set.volume < 40) say(L("Силата на звука е малка."), F15, T.mu, 20);
  button(12, H - 64, w - 24, 52, L("Започни"), A_ROW, D_ECHO, true, F17B);
}

void App::dTestTouch() {
  int w = _c->w(), H = _c->h(), n = 0; _scroll_max = 0;
  const int X[SPOTS] = {30, w - 30, w / 2, 30, w - 30}, Y[SPOTS] = {30, 30, H / 2, H - 30, H - 30};
  for (int i = 0; i < SPOTS; i++) {
    bool on = _spots >> i & 1; n += on;
    _c->round(X[i] - 20, Y[i] - 20, 40, 40, 20, on ? T.ok : T.ac); _c->round(X[i] - 16, Y[i] - 16, 32, 32, 16, on ? T.ok : T.bg);
    if (on) _c->icon(IC_CHECK, X[i] - 11, Y[i] - 11, 22, T.bg); else _c->round(X[i] - 3, Y[i] - 3, 6, 6, 3, T.ac);
    static const char* const N[] = {"1", "2", "3", "4", "5"};
    hit(X[i] - 24, Y[i] - 24, 48, 48, A_SPOT, i, N[i]);
  }
  char b[48]; snprintf(b, sizeof(b), L("Натисни петте кръга: %d от %d"), n, SPOTS);
  _c->textC(tall() ? F14B : F16B, w / 2, H / 2 - 54, b, T.ink);
  button(w / 2 - 50, H - 50, 100, 42, L("Назад"), A_BACK, 0, false);
}

void App::dTestKeys() {
  int w = _c->w(), y = header(L("Бутони"), nullptr) + 14, sk; _scroll_max = 0;
  for (const char* s = L("Натисни веднъж всеки от двата бутона."); *s;) { int n = wrapLine(F18, s, w - 24, &sk); _c->text(F18, 12, y, std::string(s, n).c_str(), T.ink); s += n + sk; y += 23; }
  y += 8;
  for (int i = 0; i < 2; i++, y += 52) {
    bool on = _t_keys >> i & 1;
    _c->round(12, y, w - 24, 46, 6, on ? T.me : T.sf); _c->text(F17B, 24, y + 12, i ? "Wake" : "User", T.ink);
    if (on) _c->icon(IC_CHECK, w - 46, y + 12, 22, T.ok); else _c->textR(F15, w - 24, y + 14, L("чака"), T.mu);
  }
}

// ---------------------------------------------------------------- versions, copies, what broke

void App::dVersion() {
  int top = header(L("Версия"), nullptr); std::vector<Row> l;
  l.push_back({IC_INFO, L("Работи"), std::string(_ver.now) + (_ver.trial ? L(", на изпитание") : ""), A_NONE, 0, false});
  if (_ver.card[0] && !_ver.why) l.push_back({IC_PLUS, _ver.same ? L("Сложи я пак от картата") : L("Обнови от картата"), _ver.card, A_ROW, D_UPDATE, false});
  else l.push_back({IC_PLUS, L("На картата"), _ver.why ? L(_ver.why) : L("няма файл"), A_NONE, 0, _ver.why != nullptr});
  l.push_back({IC_WIFI, L("Качи през Wi-Fi"), "", A_ROW, D_WEB, false});
  if (_ver.back) l.push_back({IC_ROT, L("Върни предишната"), _ver.old[0] ? _ver.old : L("по-стара"), A_ROW, D_OLD, false});
  rows(top, l);
  int y = top + (int)l.size() * 44 + 10, w = _c->w(), sk;
  if (_scroll_max) return;
  for (const char* s = L("Или сложи l2pro.bin на microSD. Ако новата не тръгне, старата се връща сама."); *s && y < _c->h() - 18;) { int n = wrapLine(F14, s, w - 24, &sk); _c->text(F14, 12, y, std::string(s, n).c_str(), T.mu); s += n + sk; y += 18; }
}

void App::jobRun(Job j, const char* pw, const char* file) {
  if (_rec) { toast(L("Спри първо записа на пътя")); return; }
  const char* why = _h.jobStart(j, pw, file);
  if (why) { toast(L(why)); return; }
  _job_back = j == J_UPDATE ? S_VERSION : j == J_ERASE ? S_ERASE : j != J_FORMAT ? S_COPY : _q_back == S_MAPINFO ? S_MAPINFO : S_MENU;
  _job = j; _job_on = true; _job_now = 0; _job_note = ""; go(S_JOB);
}
void App::dJob() {
  static const char* const N[] = {"Обновяване", "Правя копие", "Връщане от копие", "Форматиране", "Изтриване"};
  int w = _c->w(), H = _c->h(), y = H / 2 - 60, sk; _scroll_max = 0;
  bool bad = _job_now < 0, done = _job_now > 1000;
  _c->text(F22, 16, y, L(N[_job]), T.ink, w - 32); y += 40;
  if (!bad && !done) {
    _c->round(16, y, w - 32, 14, 7, T.ln); int f = (w - 32) * _job_now / 1000; if (f > 0) _c->round(16, y, f < 14 ? 14 : f, 14, 7, T.ac);
    char b[16]; snprintf(b, sizeof(b), "%d%%", _job_now / 10); int e = _c->text(F16B, 16, y + 22, b, T.ink);
    _c->textR(F15, w - 16, y + 23, L("Не го изключвай"), T.mu, e + 8);
    return;
  }
  if (bad) _c->icon(IC_WARN, 16, y, 22, T.er); else _c->icon(IC_CHECK, 16, y, 22, T.ok);
  for (const char* s = L(_job_note); *s;) { int n = wrapLine(F16B, s, w - 60, &sk); _c->text(F16B, 46, y + 1, std::string(s, n).c_str(), bad ? T.er : T.ink); s += n + sk; y += 21; }
  if (bad || _job == J_COPY || _job == J_FORMAT) button(16, H - 60, w - 32, 48, L("Добре"), A_JOB_END, 0, true);
}

void App::dCopy() {
  int top = header(L("Копие"), nullptr), w = _c->w(), sk; std::vector<Row> l;
  l.push_back({IC_PLUS, L("Направи копие"), "", A_ROW, D_COPY, false});
  for (int i = 0; i < (int)_copies.size(); i++) l.push_back({IC_ROT, _copies[i].c_str(), "", A_COPY_FILE, i, false});
  rows(top, l);
  int y = top + (int)l.size() * 44 + 10;
  if (!_scroll_max) for (const char* s = L("Съобщенията, хората, каналите, ключът и настройките, в един файл с парола на microSD. Без паролата никой не може да го прочете, и ти също."); *s && y < _c->h() - 18;) { int n = wrapLine(F14, s, w - 24, &sk); _c->text(F14, 12, y, std::string(s, n).c_str(), T.mu); s += n + sk; y += 18; }
}

// after a start that found files gone or damaged
void App::dLost() {
  bool ask = _lost & SN_ASK; int w = _c->w(), H = _c->h(), y = 12, sk; _scroll_max = 0;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 28, &sk); _c->text(f, 14, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } y += 4; };
  _c->icon(ask ? IC_WARN : IC_CHECK, 14, y, 22, ask ? T.er : T.ok); _c->text(tall() ? F16B : F19B, 44, y + (tall() ? 1 : -1), L(ask ? "Ключът се е загубил" : "Паметта е поправена"), T.ink, w - 56); y += 32;
  if (ask) {
    say(L("Паметта се е повредила, а резервно копие няма. Докато не избереш, нищо не се излъчва."), F15, T.ink, 19);
    if (tall()) say(L("С нов ключ другите ще трябва да те добавят отново."), F15, T.mu, 19);
    button(12, H - 108, w - 24, 46, L("Върни от копие на microSD"), A_ROW, D_LOST_CARD, true, F15); button(12, H - 56, w - 24, 46, L("Продължи с нов ключ"), A_ROW, D_LOST_OK, false, F15);
    return;
  }
  static const char* const N[] = {"ключът", "настройките", "контактите", "каналите", "паролите и местата"}; std::string l;
  for (int i = 0; i < 5; i++) if (_lost >> i & 1) { if (!l.empty()) l += ", "; l += L(N[i]); }
  say(L("Имаше загубени или повредени данни. Върнах ги от резервното копие:"), F15, T.ink, 19);
  say((l + ".").c_str(), F16B, T.ink, 21);
  button(12, H - 56, w - 24, 46, L("Добре"), A_ROW, D_LOST_OK, true, F17B);
}

void App::dCrash() {
  static const char* const W[] = {"рестарт", "грешка", "забиване", "слаба батерия"};
  int top = header(L("Сривове"), nullptr); std::vector<Row> l;
  if (!_crash.empty()) l.push_back({IC_PLUS, L("Запиши ги на картата"), "", A_ROW, D_CRASH_CARD, false});
  for (auto& c : _crash) { l.push_back({-1, L(W[c.why & 3]), (c.ts ? when(c.ts, true) + ", " : "") + L("след ") + span(c.up_s), A_NONE, 0, false}); }
  rows(top, l);
  if (l.empty()) _c->textC(F15, _c->w() / 2, top + 34, L("Досега няма нито един"), T.mu);
}

// ---------------------------------------------------------------- the unlock code

void App::pinHash(const std::string& s, const uint8_t salt[8], uint8_t out[8]) const {
  uint8_t h[32], d[40];
  memcpy(d, salt, 8);
  voiceHmac(salt, 8, (const uint8_t*)s.data(), (int)s.size(), h);
  for (int i = 0; i < 200; i++) { memcpy(d + 8, h, 32); voiceHmac((const uint8_t*)s.data(), (int)s.size(), d, 40, h); }
  memcpy(out, h, 8);
}
void App::pinWait() {   // 30 s, 1, 2, 4, 8 minutes
  if (set.pin_fails < PIN_FREE) return;
  int k = set.pin_fails - PIN_FREE; _pin_wait = 30000u << (k > 4 ? 4 : k); _pin_until = stamp() + _pin_wait; if (!_pin_until) _pin_until = 1;
}
void App::pinDone() {
  if (_pin_until) return;
  if (_pin_step == 1) {
    if ((int)_pin.size() < PIN_MIN) { toast(L("Поне 4 цифри")); return; }
    for (int i = 0; i < 8; i += 4) { uint32_t r = _h.random(); memcpy(set.pin + i, &r, 4); }
    pinHash(_pin, set.pin, set.pin + 8); set.pin_on = 1; set.pin_fails = 0; _h.saveSettings(set);
    _pin.clear(); toast(L("Кодът е записан")); go(_after_pin); return;
  }
  uint8_t h[8]; pinHash(_pin, set.pin, h); _pin.clear(); _dirty = true;
  uint8_t diff = 0; for (int i = 0; i < 8; i++) diff |= h[i] ^ set.pin[8 + i];
  if (diff) { if (set.pin_fails < 250) set.pin_fails++; _h.saveSettings(set); beep(2); pinWait(); if (!_pin_until) toast(L("Грешен код")); return; }
  if (set.pin_fails) { set.pin_fails = 0; _h.saveSettings(set); }
  _need_pin = false;
  if (_pin_step == 2) { set.pin_on = 0; memset(set.pin, 0, sizeof(set.pin)); _h.saveSettings(set); toast(L("Кодът е махнат")); }
  const bool erase = _pin_step == 3;
  _pin_step = 0; go(_after_pin);
  if (erase) jobRun(J_ERASE, "", _er_chats ? "all" : "");
}
void App::dPin() {
  int w = _c->w(), top = 46; _scroll_max = 0;
  _c->icon(IC_BACK, 11, 12, 22, T.ac); hit(0, 0, 48, top, A_BACK, 0, L("Назад"));
  if (_pin_until) {
    char b[48]; snprintf(b, sizeof(b), L("Изчакай %d сек"), (int)((_pin_until - _ms + 999) / 1000)); _c->text(F17B, 52, 12, b, T.er, w - 60);
    timer(12, top - 4, w - 24, _pin_until - _ms, _pin_wait, T.er, T.ln);
  } else if (_pin.empty()) _c->text(F17B, 52, 12, _pin_step == 1 ? L("4 до 8 цифри") : L("Код"), T.mu, w - 60);
  else if (_pin_step == 1) _c->text(F22, 52, 9, _pin.c_str(), T.ink);
  else for (size_t i = 0; i < _pin.size(); i++) _c->round(54 + (int)i * 20, 17, 12, 12, 6, T.ink);
  pad(top);
}
void App::pad(int top) {
  int w = _c->w(), H = _c->h(), kh = (H - top) / 4, kw = w / 3;
  static const char* const K[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "", "0", ""};
  _c->fill(0, top, w, H - top, T.sf);
  for (int i = 0; i < 12; i++) {
    int x = i % 3 * kw, y = top + i / 3 * kh, ww = i % 3 == 2 ? w - 2 * kw : kw, hh = i >= 9 ? H - y : kh; bool p = pressed(A_DIGIT, i), ok = i == 11;
    _c->round(x + 1, y + 1, ww - 2, hh - 2, 5, ok ? p ? T.ink : T.ac : p ? T.ln : i == 9 ? T.me : T.key);      // islands, as the letters are
    if (i == 9) _c->icon(IC_BKSP, x + ww / 2 - 11, y + (hh - 22) / 2, 22, T.ink); else if (ok) _c->icon(IC_CHECK, x + ww / 2 - 13, y + (hh - 26) / 2, 26, p ? T.bg : T.on);
    else _c->textC(F22, x + ww / 2, y + (hh - F22.height) / 2, K[i], T.ink);
    hit(x, y, ww, hh, A_DIGIT, i, i == 9 ? L("Изтрий") : ok ? L("Готово") : K[i]);
  }
}

// ---------------------------------------------------------------- the clock by hand, the empty battery

static constexpr uint32_t A_DAY = 1798200000, TOO_OLD = 1796083200;   // 25 December 2026, when this was written; before 1 December the clock does not count as set
void App::clockOpen() {
  uint32_t t = _h.now(); bool known = t;
  for (int i = 0; !known && i < _st.count(); i++) t = std::max(t, _st.at(i).last.ts);
  if (!known && t < A_DAY) t = A_DAY;
  t += _h.tzOffset(t); Ymd d = ymd(t);
  snprintf(_ck, sizeof(_ck), "%02u%02u%04u%02u%02u", (unsigned)d.d % 100, (unsigned)d.m % 100, (unsigned)d.y % 10000, (unsigned)(t / 3600 % 24), (unsigned)(t / 60 % 60));
  _ck_at = known ? 8 : 0;
}
void App::clockDone() {
  auto n = [&](int at, int len) { int v = 0; while (len--) v = v * 10 + _ck[at++] - '0'; return v; };
  int d = n(0, 2), m = n(2, 2), y = n(4, 4), H = n(8, 2), M = n(10, 2);
  if (y < 2026 || y > 2099 || m < 1 || m > 12 || d < 1 || H > 23 || M > 59) { toast(L("Няма такъв час или дата")); return; }
  int yy = y - (m <= 2), mm = m > 2 ? m - 3 : m + 9, yoe = yy % 400;       // days from civil
  uint32_t days = yy / 400 * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + (153 * mm + 2) / 5 + d - 1 - 719468, l = days * 86400 + H * 3600 + M * 60;
  if (ymd(l).d != d) { toast(L("Няма такъв час или дата")); return; }      // 31 November
  uint32_t t = l - _h.tzOffset(l); t = l - _h.tzOffset(t);
  if (t < TOO_OLD) { toast(L("Тази дата вече мина")); return; }
  _h.setClock(t); go(_clock_back); toast(L("Часът е сверен"));
}
void App::dClock() {
  int w = _c->w(), y = 0, top = 46; _scroll_max = 0;
  _c->icon(IC_BACK, 11, 12, 22, T.ac); hit(0, 0, 48, 44, A_BACK, 0, L("Назад"));
  if (tall()) { _c->text(F19B, 44, 10, L("Дата и час"), T.ink); _c->hline(43, T.ln); y = 44; top = 92; }
  static const uint8_t AT[] = {0, 2, 4, 8, 10}, LEN[] = {2, 2, 4, 2, 2};
  int cw = 15, x = tall() ? (w - 12 * cw - 36) / 2 : 62;
  for (int f = 0; f < 5; f++) {
    int fw = LEN[f] * cw; bool on = _ck_at >= AT[f] && _ck_at < AT[f] + LEN[f];
    if (on) _c->round(x - 2, y + 6, fw + 4, 34, 5, T.me);
    for (int i = 0; i < LEN[f]; i++) { char c[2] = {_ck[AT[f] + i], 0}; int cx = x + i * cw + cw / 2; _c->textC(F22, cx, y + 9, c, T.ink); if (_ck_at == AT[f] + i) _c->fill(cx - 6, y + 36, 12, 3, T.ac); }
    hit(x - 4, y, fw + 8, 46, A_FIELD, AT[f]);
    x += fw;
    if (f < 2) _c->textC(F22, x + 4, y + 9, ".", T.mu); else if (f == 3) _c->textC(F22, x + 4, y + 8, ":", T.mu);
    x += f == 2 ? 18 : 8;
  }
  pad(top);
}
void App::dEmpty() {
  int w = _c->w(), H = _c->h(), y = tall() ? 40 : 22, sk; char b[96]; _scroll_max = 0;
  uint32_t left = _empty_at && _ms - _empty_at < EMPTY_COUNT_MS ? EMPTY_COUNT_MS - (_ms - _empty_at) : 0;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 32, &sk); _c->text(f, 16, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  say(L("Батерията свърши"), F22, T.er, 30);
  snprintf(b, sizeof(b), L("Изключвам се след %d сек"), (int)((left + 999) / 1000)); say(b, F19B, T.ink, 26);
  timer(16, y + 4, w - 32, left, EMPTY_COUNT_MS, T.er, T.ln); y += 18;
  say(L("Всичко е запазено. Зареди го и натисни User, за да тръгне пак."), F15, T.mu, 20);
  button(16, H - 62, w - 32, 50, L("Още 10 минути"), A_LATER, 0, true, F17B);
}

// ---------------------------------------------------------------- where I am, SOS

void App::dShare() {
  int top = header(L("Сподели къде съм"), nullptr); std::vector<Row> l; char b[64];
  const bool on = set.share_until; const int w = _c->w(), H = _c->h(), bw = (w - 20) / 2;
  if (on) { if (set.share_until == 0xFFFFFFFF) snprintf(b, sizeof(b), L("пратено %d пъти"), _share_n); else snprintf(b, sizeof(b), L("до %s"), when(set.share_until, false).c_str()); l.push_back({IC_FLAG, L("Праща се"), b, A_NONE, 0, false}); }
  l.push_back({-1, L("Пращай до"), whoIs(set.share_to), A_ROW, D_SHARE_TO, false});
  for (int i : {17, 18}) l.push_back({-1, optionName(i), optionText(i, optionNow(i)), A_SET, i, false});
  rows(top, l, H - 50); bottomBar(50);
  button(8, H - 44, bw, 38, L("Прати веднъж"), A_ROW, D_SHARE_NOW, false);
  if (on) danger(12 + bw, H - 44, bw, 38, L("Спри"), A_ROW, D_SHARE); else button(12 + bw, H - 44, bw, 38, L("Започни"), A_ROW, D_SHARE, true);
}
// Nothing goes out: to whom, and the button. Then ten seconds to change one's mind, and what happens while it is being sent.
void App::dSos() {
  int w = _c->w(), H = _c->h(), sk; char b[96];
  const ConvKey to = sosTo(); std::string who = whoIs(to);
  if (!sosOn()) {
    int top = header("SOS", nullptr); std::vector<Row> l;
    l.push_back({-1, L("SOS до"), whoIs(set.sos_to), A_ROW, D_SOS_TO, false});
    l.push_back({-1, L("SOS без получател"), set.sos_else.kind ? whoIs(set.sos_else) : L("не"), A_ROW, D_SOS_ELSE, false});
    l.push_back({-1, L("SOS с 5 x User"), set.sos_keys ? L("не") : L("да"), A_SET, 19, false});
    rows(top, l, H - 62);
    _c->fill(0, H - 62, w, 62, T.bg); _c->fill(0, H - 62, w, 1, T.ln);
    danger(12, H - 56, w - 24, 50, L("Прати SOS"), A_ROW, D_SOS);
    return;
  }
  _scroll_max = 0;
  _c->fill(0, 0, w, 44, T.er);                       // to be seen from two metres
  if (!_sos_at) { _c->icon(IC_BACK, 11, 11, 22, T.bg); hit(0, 0, 48, 44, A_BACK, 0, L("Назад")); }        // while it counts there is nowhere to go back to
  _c->text(F22, _sos_at ? 16 : 44, 9, _sos_at ? "SOS" : L("SOS АКТИВЕН"), T.bg, w - 56);
  const int by = H - 62; int y = 52;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s && y + step <= by + 4) { int n = wrapLine(f, s, w - 32, &sk); _c->text(f, 16, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  if (_sos_at) {
    uint32_t left = SOS_COUNT_MS - std::min<uint32_t>(_ms - _sos_at, SOS_COUNT_MS);
    snprintf(b, sizeof(b), L("До %s след %d сек"), who.c_str(), (int)((left + 999) / 1000)); say(b, F19B, T.ink, 26); timer(16, y + 6, w - 32, left, SOS_COUNT_MS, T.er, T.ln); y += 18; say(L("Праща се къде си, на всеки 5 минути, докато го спреш."), F15, T.mu, 20);
    button(16, by, w - 32, 50, L("Не пращай"), A_SOS_NO, 0, true, F17B); return;
  }
  if (_sos_n && to.kind == 'd') snprintf(b, sizeof(b), L("До %s, пратени: %d, стигнали: %d"), who.c_str(), _sos_n, _sos_got);
  else snprintf(b, sizeof(b), _sos_n ? L("До %s, пратени: %d") : L("Праща се до %s"), who.c_str(), _sos_n);
  // everything is read, so letters get smaller until it is all above the button
  struct Line { std::string s; const Font& f; uint16_t c; int step; }; std::vector<Line> ls; auto put = [&](const char* s, const Font& f, uint16_t c, int step) { ls.push_back({s, f, c, step}); };
  put(b, F19B, T.ink, 26);
  if (!_h.txOn()) put(L("Предаването е изключено"), F16B, T.er, 21); else if (!_h.canSend(to)) put(L("Този контакт вече го няма"), F16B, T.er, 21);
  std::string t, old; put(whereText(t, &old) ? t.c_str() : L("Още не знам къде съм."), F15, T.mu, 20); if (!old.empty()) put(old.c_str(), F15, T.mu, 20);
  if (_sos_n) { snprintf(b, sizeof(b), L("Следващото след %d мин"), (int)((_sos_next - _ms + 59999) / 60000)); put(b, F15, T.mu, 20); }
  int k = Canvas::size; for (; k > 0; k--) { Canvas::Size z(k); int e = y; for (const Line& l : ls) for (const char* s = l.s.c_str(); *s; e += l.step) { const int n = wrapLine(l.f, s, w - 32, &sk); s += n + sk; } if (e <= by + 4) break; }
  { Canvas::Size z(k); for (const Line& l : ls) say(l.s.c_str(), l.f, l.c, l.step); }
  // held for three seconds: in a pocket or in the rain a touch must not end it
  const bool held = pressed(A_SOS_NO, 0); danger(16, by, w - 32, 50, L("Задръж 3 сек за край"), A_SOS_NO, 0);
  if (held) _c->fill(28, by + 41, (w - 56) * std::min(_ms - _al_down, SOS_HOLD_MS) / SOS_HOLD_MS, 4, T.er);
}
// everything of the person goes; the version and the microSD stay
void App::dErase() {
  int w = _c->w(), H = _c->h(), top = header(L("Изтрий устройството"), nullptr), sk; std::vector<Row> l;
  l.push_back({-1, L("И чатовете"), _er_chats ? L("да") : L("не"), A_ERASE, 2, false});
  rows(top, l, H - 62);
  int y = top + 52; for (const char* s = L("Махат се ключът, настройките, контактите, каналите и паролите. Връщат се само от копие на microSD, самата карта остава."); *s;) { int n = wrapLine(F15, s, w - 24, &sk); _c->text(F15, 12, y, std::string(s, n).c_str(), T.mu); s += n + sk; y += 20; }
  _c->fill(0, H - 62, w, 62, T.bg); _c->fill(0, H - 62, w, 1, T.ln);
  const bool held = pressed(A_ERASE, 0); danger(12, H - 56, w - 24, 50, L("Задръж 3 сек и изтрий"), A_ERASE, 0);
  if (held) _c->fill(24, H - 15, (w - 48) * std::min(_ms - _al_down, SOS_HOLD_MS) / SOS_HOLD_MS, 4, T.er);
}
// what cannot be undone, or calls for help: dark red
void App::danger(int x, int y, int w, int h, const char* t, Act a, int arg) {
  const bool p = pressed(a, arg);
  _c->round(x, y, w, h, 6, T.er); if (p) _c->round(x + 2, y + 2, w - 4, h - 4, 5, T.bg);
  if (y + h > _c->h() - 30) foot(_c->h() - y);
  _c->textC(F17B, x + w / 2, y + (h - F17B.height) / 2, t, p ? T.er : T.bg, w - 12);
  hit(x, y, w, h, a, arg, t);
}

// ---------------------------------------------------------------- an SOS of somebody else

static constexpr uint32_t AL_LOUD_MS = 120000, AL_QUIET_MS = 1800000, AL_HOLD_MS = 1000;

// not over our own SOS, a call or a job that may not be disturbed: it shows after them
App::Alarm* App::alarm() {
  if (_tk != TK_IDLE || working() || (_scr == S_SOS && sosOn()) || _scr == S_EMPTY) return nullptr;
  for (size_t i = _alarms.size(); i-- > 0;) if (!_alarms[i].done) return &_alarms[i];
  return nullptr;
}
// false = the same one goes on calling after it was confirmed
bool App::alarmNew(const ConvKey& from, const std::string& who, const std::string& text, uint32_t ts) {
  Alarm n{from, who, text, ts, _ms, _ms, _ms, false, false, !_on};
  for (size_t i = 0; i < _alarms.size(); i++) {
    Alarm& a = _alarms[i];
    if (!(a.from == from) || a.who != who) continue;
    if (a.done && _ms - a.at < AL_QUIET_MS) { a.at = _ms; a.text = text; a.ts = ts; return false; }
    if (!a.done) n.since = a.since;                 // it rang loudly long enough already
    _alarms.erase(_alarms.begin() + i); break;
  }
  if (_alarms.size() >= 8) { size_t i = 0; while (i < 7 && !_alarms[i].done) i++; _alarms.erase(_alarms.begin() + (_alarms[i].done ? i : 0)); }
  _alarms.push_back(n);
  if (alarm()) { _p = Hit{}; _drag = false; _vel = 0; fixNow(); }
  return true;
}
// two minutes loudly with the screen lit, then twice a minute for half an hour; a button makes it quiet
void App::alarmTick(uint32_t ms) {
  Alarm* a = alarm();
  if (!a) return;
  uint32_t age = ms - a->since; bool loud = age < AL_LOUD_MS;
  if (age >= AL_QUIET_MS) a->quiet = true;
  if (!a->quiet) {
    if (ms - a->ring >= (loud ? 3000 : 30000)) { a->ring = ms; a->dark |= !_on; wake(); _h.beep(2); _dirty = true; }
    if (loud) _input = ms;
  }
  if (!_down || _p.act != A_ALARM || _p.arg) return;
  _anim = true;
  if (ms - _al_down >= AL_HOLD_MS) { a->done = true; _p = Hit{}; _dirty = true; beep(1); _input = ms; }
}
void App::dAlarm(const Alarm& a) {
  Canvas::Size z(1);                              // the whole message matters more than its size
  int w = _c->w(), H = _c->h(), y = 10, sk, by = H - 62; char b[96]; const uint16_t on = T.bg; bool shut = locked() || _need_pin || a.dark;
  _c->clear(T.er);
  _c->icon(IC_WARN, 14, y + 4, 26, on); const int e = _c->text(F30B, 48, y, "SOS", on);
  int more = -1; for (auto& x : _alarms) more += !x.done;
  std::string t = a.ts ? ago(a.ts) : ""; if (more > 0) { snprintf(b, sizeof(b), L("още %d"), more); t += (t.empty() ? "" : ", ") + std::string(b); }
  _c->textR(F15, w - 14, y + 10, t.c_str(), on, e + 8); y += 44;
  _c->text(F22, 14, y, a.who.c_str(), on, w - 28); y += 32;
  int left = (by - 6 - y) / 20;
  double la, lo; std::string way;
  if (_need_pin && set.lock_text != 1) way = L("Отключи, за да видиш къде е");         // as the lock screen: no texts
  else {
    if (findCoords(a.text.c_str(), la, lo)) way = toThere(toWorld(la, lo));
    if (!way.empty()) left--;
    for (const char* s = a.text.c_str(); *s && left > 0; left--, y += 20) { int n = wrapLine(F16B, s, w - 28, &sk); if (left == 1 && s[n + sk]) _c->text(F16B, 14, y, s, on, w - 28); else _c->text(F16B, 14, y, std::string(s, n).c_str(), on); s += n + sk; }
  }
  if (!way.empty()) _c->text(F16B, 14, y, way.c_str(), on, w - 28);
  // held, not touched: in a pocket it would confirm itself
  int cw = shut ? w - 24 : (w - 30) * 3 / 5; bool held = pressed(A_ALARM, 0); const char* c = L("Задръж: видях");
  _c->round(12, by, cw, 50, 8, on); const Font& f = Canvas::textW(F17B, c) > cw - 12 ? F14B : F17B; _c->textC(f, 12 + cw / 2, by + (50 - f.height) / 2, c, T.er, cw - 8); hit(12, by, cw, 50, A_ALARM, 0, c);
  if (held) { int n = std::min<uint32_t>(_ms - _al_down, AL_HOLD_MS) * (cw - 20) / AL_HOLD_MS; _c->fill(22, by + 40, n, 4, T.er); }
  if (!shut) { int x = 18 + cw, sw = w - 12 - x; bool p = pressed(A_ALARM, 1); _c->round(x, by, sw, 50, 8, p ? T.er : on); if (!p) _c->round(x + 2, by + 2, sw - 4, 46, 7, T.er); _c->textC(F17B, x + sw / 2, by + 13, L("Чат"), on); hit(x, by, sw, 50, A_ALARM, 1, L("Чат")); }
}

// ---------------------------------------------------------------- what the buttons do

bool App::devAct(Act a, int arg) {
  switch (a) {
    case A_DIGIT:
      if (_scr == S_CLOCK) {
        if (arg == 11) clockDone(); else if (arg == 9) { if (_ck_at) _ck_at--; }
        else if (_ck_at < 12) _ck[_ck_at++] = arg == 10 ? '0' : '1' + arg;
        return true;
      }
      if (_pin_until) return true;
      if (arg == 11) pinDone();
      else if (arg == 9) { if (!_pin.empty()) _pin.pop_back(); }
      else if ((int)_pin.size() < PIN_MAX) _pin += (char)(arg == 10 ? '0' : '1' + arg);
      return true;
    case A_COPY_FILE: if (arg < (int)_copies.size()) { _copy = arg; ask(L("Всичко тук ще се замени с това от копието, и ключът. Не го връщай на две устройства едновременно."), L("Замени"), D_RESTORE); } return true;
    case A_REPLAY: { bool on = !_h.replaying(); if (!_h.replay(on) && on) toast(L("Не стана")); return true; }
    case A_SPOT: _spots |= 1 << arg; beep(1); if (_spots == (1 << SPOTS) - 1) { _t_touch = 1; toast(L("Допирът работи")); } return true;
    case A_ALARM: if (Alarm* a = alarm()) { a->done = true; int i = _st.find(a->from); if (i >= 0) openChat(i, S_CHATS); } return true;
    case A_SOS_NO:                               // the one that goes out ends only when held, see devTick(); arg 1 = it was
      if (_sos_at) { sosEnd(); if (_need_pin) lock(); else go(S_SOS); }
      else if (!arg) toast(L("Задръж бутона 3 секунди"));
      else if (_need_pin) { _pin_step = 0; _pin.clear(); _after_pin = S_SOS; go(S_PIN); }
      else { sosEnd(); go(S_SOS); }
      return true;
    case A_ERASE:                                // arg 0 a touch, 1 it was held, 2 the chats too or not
      if (arg == 2) _er_chats = !_er_chats;
      else if (!arg) toast(L("Задръж бутона 3 секунди"));
      else if (sosOn()) toast(L("Първо спри SOS"));
      else if (set.pin_on) { _after_pin = S_ERASE; _pin_step = 3; _pin.clear(); go(S_PIN); }
      else jobRun(J_ERASE, "", _er_chats ? "all" : "");
      return true;
    case A_JOB_END: go(_job_back); return true;
    case A_FIELD: _ck_at = arg; return true;
    case A_LATER: _empty_at = 0; _empty_later = (_ms + EMPTY_LATER_MS) | 1; if (_need_pin) lock(); else go(S_HOME); return true;
    default: return false;
  }
}
bool App::devDo(Do d) {
  switch (d) {
    case D_ECHO: if (!_h.echo(true)) toast(L("Звукът не тръгна.")); return true;
    case D_HEARD: case D_NOT_HEARD: _t_sound = d == D_HEARD ? 1 : 2; go(S_TEST); return true;
    case D_UPDATE:
      if (_scr != S_ASK) { int b = _h.battery(); if (b >= 0 && b < 20) { toast(L("Зареди го над 20%")); return true; } ask(L("Да сложа ли версията от картата? Съобщенията остават."), L("Инсталирай"), d); return true; }
      go(S_VERSION); jobRun(J_UPDATE, "", ""); return true;
    case D_OLD: {
      if (_scr != S_ASK) { ask(L("Да върна ли предишната версия? Устройството ще се рестартира."), L("Върни"), d); return true; }
      go(S_VERSION); const char* why = _h.oldVersion(); toast(L(why ? why : "Рестартирам")); return true;
    }
    case D_LOST_CARD: go(S_COPY); return true;
    case D_LOST_OK: if (_lost & SN_ASK) _h.newKey(); _lost = 0; go(S_HOME); return true;
    case D_COPY: startEdit(E_COPY_PW, "", S_COPY); return true;
    case D_RESTORE: startEdit(E_RESTORE_PW, "", S_COPY); return true;
    case D_SATS: {
      if (set.wifi_off) { go(S_WIFI); return true; }
      std::vector<WifiNet> n; _h.wifiNets(n); bool known = false; for (auto& x : n) known |= x.known;
      if (!known) { toast(L("Първо избери мрежа")); go(S_WIFI); return true; }
      const char* why = _h.satLook(); _sky_open = _ms; if (why) toast(L(why)); return true;
    }
    case D_SKY: _h.gpsRestart(); _sky_open = _ms; toast(L("GPS започва отначало")); return true;
    case D_FORMAT:
      if (_scr != S_ASK) {
        if (!_h.cardSeen() && !_h.cardBad()) { toast(L("Няма карта")); return true; }
        ask(L("Всичко на картата с памет ще се изтрие: карти, пътища, копия. Връщане няма. Да я форматирам ли?"), L("Форматирай"), d); return true;
      }
      go(_q_back); jobRun(J_FORMAT, "", ""); return true;
    case D_BAT_OFF:
      if (!set.bat_ok) { go(S_BATTERY); toast(L("Първо свери батерията с уред")); return true; }
      set.bat_stay ^= 1; _h.saveSettings(set); return true;
    case D_CRASH_CARD: { const char* why = _h.crashesToCard(); toast(L(why ? why : "Записано на картата")); return true; }
    case D_PIN: _after_pin = _scr; _pin_step = set.pin_on ? 2 : 1; _pin.clear(); go(S_PIN); return true;
    case D_SHARE_TO: case D_SOS_TO: case D_SOS_ELSE: _pick_for = d == D_SHARE_TO ? 1 : d == D_SOS_TO ? 2 : 3; _tk_pick = true; go(S_CHATS); return true;
    case D_SHARE:
      if (set.share_until) { shareStop(); toast(L("Вече не казвам къде съм")); return true; }
      if (!set.share_to.kind) { toast(L("Първо избери до кого")); return true; }
      { uint32_t t = _h.now(), s = SHARE_S[set.share_for & 3]; if (s && !t) { toast(L("Часът не е сверен")); return true; } set.share_until = s ? t + s : 0xFFFFFFFF; }
      _share_n = 0; _share_next = _ms; _h.saveSettings(set); gpsNeed(); toast(L("Започвам")); return true;
    case D_SHARE_NOW: {
      std::string w;
      if (!set.share_to.kind) toast(L("Първо избери до кого")); else if (!whereText(w)) toast(L("Още не знам къде съм.")); else toast(autoSend(set.share_to, L("Място: ") + w) ? L("Изпратено") : L("Не стана"));
      return true;
    }
    case D_SOS: sosAsk(); return true;
    default: return false;
  }
}

}  // namespace l2
