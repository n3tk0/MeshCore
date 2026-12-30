// SPDX-License-Identifier: GPL-3.0-only
// The screens for setting the device up: settings, this node and its radio, contacts, channels, colours, the battery.
#include "App.h"
#include "Backup.h"
#include <algorithm>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

struct Preset { const char* name; float freq, bw; uint8_t sf, cr; };   // as in the MeshCore app
static const Preset PRESETS[] = {{"EU/UK Narrow", 869.618f, 62.5f, 8, 8}, {"EU/UK (старо)", 869.525f, 250, 11, 5}};
static constexpr int N_PRESETS = 2;
static const float BWS[] = {7.8f, 10.4f, 15.6f, 20.8f, 31.25f, 41.7f, 62.5f, 125, 250, 500};
static int preset(const Radio& r) {
  for (int i = 0; i < N_PRESETS; i++) { Radio q = r; q.freq = PRESETS[i].freq; q.bw = PRESETS[i].bw; q.sf = PRESETS[i].sf; q.cr = PRESETS[i].cr; if (q == r) return i; }
  return -1;
}
void stepRadio(Radio& r, int what, int d, int max_power) {
  auto turn = [d](int v, int low, int high) { v += d; return v < low ? low : v > high ? high : v; };
  if (what == 0) { int p = preset(r); p = p < 0 ? (d > 0 ? 0 : N_PRESETS - 1) : (p + d + N_PRESETS) % N_PRESETS; r.freq = PRESETS[p].freq; r.bw = PRESETS[p].bw; r.sf = PRESETS[p].sf; r.cr = PRESETS[p].cr; }
  if (what == 1) { int i = 0; while (i < 9 && BWS[i] < r.bw - .1f) i++; r.bw = BWS[turn(i, 0, 9)]; }
  if (what == 2) r.sf = turn(r.sf, 5, 12);
  if (what == 3) r.cr = turn(r.cr, 5, 8);
  if (what == 4) r.power = turn(r.power, -9, max_power);
}

const Theme& App::theme(bool d) {
  int c = set.color << 8 | nightColor();
  if (_theme_color != c) { _theme_color = c; _themes[0] = makeTheme(set.color, false); _themes[1] = makeTheme(nightColor(), true); }
  return _themes[d];
}

std::string App::num(const char* f, double v) const { char b[32]; snprintf(b, sizeof(b), f, v); if (!set.lang) for (char* p = b; *p; p++) if (*p == '.') *p = ','; return b; }

// ---------------------------------------------------------------- lists

// what opens another screen gets an arrow; what changes on the spot or sends something does not
bool App::opens(Act a, int arg) {
  switch (a) {
    case A_GO: case A_GROUP: case A_EDIT: case A_FN: case A_ANSWER: case A_LAYOUT: case A_NEARBY: case A_REP: case A_UP_PACK: case A_BOARD: return true;
    case A_SET: return options(arg) > 3;
    case A_FIRST: return arg == 3;
    case A_MOUNT: return arg != 102;
    case A_TEAM: return arg <= 101;
    case A_ROW: switch (arg) {
      case D_WRITE: case D_TALK: case D_PROBE: case D_REP: case D_REP_NEAR: case D_REP_SET: case D_REP_CLI: case D_UP: case D_UP_VERS: case D_UP_KEPT: case D_UP_NETS: case D_NETS: case D_NET_HIDDEN: case D_DIAG:
      case D_QR: case D_MY_QR: case D_WEB: case D_GETMAP: case D_PIN: case D_COLOR: case D_COLOR_NIGHT: case D_REGION: case D_REGION_CH: case D_SHARE_TO: case D_SOS_TO: case D_SOS_ELSE: case D_MAP_WHO: case D_MSG_MAP: case D_MSG_FORWARD: return true;
      default: return false;
    }
    default: return false;
  }
}
void App::arrow(int y, uint16_t c) { const int h = _c->length(5), t = Canvas::size ? 3 : 2; for (int i = 0; i <= 5; i++) { _c->fill(_c->w() - 19 + i, y + h * i / 5, 2, t, c); _c->fill(_c->w() - 19 + i, y + h * 2 - h * i / 5, 2, t, c); } }

void App::rows(int top, const std::vector<Row>& r, int bot) {
  int w = _c->w(), rh = 44;
  if (!bot) bot = _c->h();
  scrollArea(top, bot, (int)r.size() * rh);
  _c->clip(0, top, w - 4, bot - top);
  for (int i = 0; i < (int)r.size(); i++) {
    int y = top + i * rh - _scroll, x = 12;
    if (y <= top - rh || y >= bot) continue;
    const Row& q = r[i];
    if (q.a && pressed(q.a, q.arg)) _c->fill(0, y, w, rh, T.me);
    if (q.icon >= 0) { _c->icon((Icon)q.icon, 12, y + 11, 22, q.bad ? T.er : T.ac); x = 44; }
    const bool more = opens(q.a, q.arg); const int end = more ? w - 26 : w - 12; if (more) arrow(y + 22 - _c->length(5), T.mu);
    int tw = Canvas::textW(F16B, q.t), room = end - x, vw = Canvas::textW(F15, q.v.c_str());
    uint16_t c = q.a && !q.dim ? T.ac : T.mu;
    if (vw && tw + 8 + vw > room) {                 // no room beside it: the value goes below, whole
      _c->textFit(F16B, F14B, x, y + 3, q.t, q.bad ? T.er : T.ink, room); _c->text(F14, x, y + 23, q.v.c_str(), c, room);
      { Canvas::Size z(0); if (Canvas::textW(F14, q.v.c_str()) > room) cuts++; }
    } else if (!vw && Canvas::textW(F14B, q.t) > room) {   // a long one takes two lines
      auto two = [&] { int a, n = wrapLine(F14B, q.t, room, &a); return Canvas::textW(F14B, q.t + n + a) <= room; };
      int k = Canvas::size; for (; k > 0; k--) { Canvas::Size z(k); if (two()) break; }
      Canvas::Size z(k); int sk, n = wrapLine(F14B, q.t, room, &sk); uint16_t ink = q.bad ? T.er : T.ink; _c->text(F14B, x, y + 4, std::string(q.t, n).c_str(), ink); _c->text(F14B, x, y + 22, q.t + n + sk, ink, room);
    } else { _c->textFit(F16B, F14B, x, y + 12, q.t, q.bad ? T.er : T.ink, room); if (vw) _c->textR(F15, end, y + 13, q.v.c_str(), c); }
    _c->fill(0, y + rh - 1, w, 1, T.ln);
    int a = y < top ? top : y, z = y + rh > bot ? bot : y + rh;
    if (q.a) hit(0, a, w, z - a, q.a, q.arg, q.t);
  }
  _c->noClip();
}

static const char* const GROUPS[] = {"Аз и хората", "Радио и региони", "Екран и меню", "Звук и съобщения", "Защита", "Система", "GPS и карта", "Bluetooth и Wi-Fi"};

void App::dSettings() {
  int top = header(L("Настройки"), nullptr);
  static const int IC[] = {IC_USER, IC_RANGE, IC_SUN, IC_VOL, IC_LOCK, IC_GEAR, IC_MAP, IC_BT};
  std::vector<Row> l;
  for (int i : {0, 1, 7, 6, 2, 3, 4, 5}) l.push_back({IC[i], L(GROUPS[i]), i == 0 ? _h.nodeName() : "", A_GROUP, i, false});
  rows(top, l);
}

// the kinds of places, as they are listed for the map; the rest of the bits are lines, people and places of ours
static const uint8_t KINDS[] = {C_HUT, C_WATER, C_PEAK, C_SADDLE, C_CAMP, C_VIEW, C_CAVE, C_FALL, C_INFO, C_TOWER, C_CHURCH, C_SIGHT, C_PARKING, C_STOP, C_FUEL, C_PHARMACY, C_HOSPITAL, C_SHOP, C_FOOD, C_HOTEL, C_POLICE};
static constexpr uint32_t PLACES = (1u << CATS) - 2;

// ---------------------------------------------------------------- what can be chosen

struct Zone { int16_t min; uint8_t rule; const char* t; };   // rule: summer time 0 none, 1 as in the EU, 2 as in the USA; checked with the tz database, 2026
static const Zone ZONE[] = {{0, 1, "Лондон, Лисабон"}, {60, 1, "Берлин, Рим, Белград"}, {120, 1, "София, Атина, Букурещ"}, {180, 0, "Истанбул, Москва"},      // the number is what is saved: only add at the end
  {-60, 1, "Азорски острови"}, {0, 0, "Рейкявик"}, {60, 0, "Тунис, Лагос"}, {120, 0, "Калининград"}, {210, 0, "Техеран"}, {240, 0, "Тбилиси, Дубай"}, {270, 0, "Кабул"}, {300, 0, "Ташкент, Карачи"}, {330, 0, "Делхи, Коломбо"},
  {345, 0, "Катманду"}, {360, 0, "Дака, Бишкек"}, {390, 0, "Янгон"}, {420, 0, "Банкок, Ханой"}, {480, 0, "Пекин, Сингапур"}, {540, 0, "Токио, Сеул"}, {570, 0, "Дарвин"}, {600, 0, "Бризбейн, Владивосток"}, {660, 0, "Нумеа, Магадан"},
  {720, 0, "Фиджи, Камчатка"}, {780, 0, "Самоа, Тонга"}, {-60, 0, "Кабо Верде"}, {-120, 0, "Нороня"}, {-180, 0, "Сао Пауло, Буенос Айрес"}, {-210, 2, "Нюфаундленд"}, {-240, 2, "Халифакс"}, {-240, 0, "Ла Пас, Манаус"},
  {-300, 2, "Ню Йорк, Торонто"}, {-300, 0, "Лима, Богота"}, {-360, 2, "Чикаго, Далас"}, {-360, 0, "Мексико"}, {-420, 2, "Денвър"}, {-420, 0, "Финикс, Ванкувър"}, {-480, 2, "Лос Анджелис, Сиатъл"}, {-540, 2, "Аляска"}, {-600, 0, "Хаваи"}, {-660, 0, "Паго Паго"}};
const int ZONES = sizeof(ZONE) / sizeof(ZONE[0]);
int32_t zoneOffset(int zone, uint32_t utc) {
  const Zone& z = ZONE[zone >= 0 && zone < ZONES ? zone : 2]; const int32_t base = z.min * 60;
  if (!z.rule) return base;
  const uint32_t days = utc / 86400; const Ymd d = ymd(utc); const uint32_t first = days - (d.d - 1), wd = (first + 4) % 7;             // the weekday of the 1st, 0 = Sunday
  const int from = 3, to = z.rule == 1 ? 10 : 11; if ((int)d.m < from || (int)d.m > to) return base; if ((int)d.m > from && (int)d.m < to) return base + 3600;
  const uint32_t sun = 1 + (7 - wd) % 7, day = z.rule == 1 ? sun + (31 - sun) / 7 * 7 : (int)d.m == from ? sun + 7 : sun;               // EU: the last Sunday, 1:00 UTC; USA: the second of March and the first of November, 2:00 there
  const int64_t edge = ((int64_t)first + day - 1) * 86400 + (z.rule == 1 ? 3600 : ((int)d.m == from ? 7200 : 3600) - base);
  return base + (((int64_t)utc >= edge) == ((int)d.m == from) ? 3600 : 0);
}
static std::string zoneUtc(int i) { char b[16]; const int m = ZONE[i].min, a = abs(m); if (!m) return "UTC"; snprintf(b, sizeof(b), a % 60 ? "UTC%s%d:%02d" : "UTC%s%d", m < 0 ? "−" : "+", a / 60, a % 60); return b; }

static const struct { const char* name; const char* v[6]; } OPT[OPTIONS] = {
  {"Език", {"български", "български"}}, {"Долна лента", {"икони и текст", "икони", "текст"}}, {"Готов отговор", {"след 3 сек", "веднага", "пита"}}, {"Екран", {"легнал", "изправен, обърнат", "легнал, обърнат", "изправен"}},
  {"Тема", {"по слънцето", "светла", "тъмна"}}, {"Изгасва след", {"15 сек", "30 сек", "1 мин", "5 мин"}}, {"Отключване", {"Wake или 2 x User", "Wake или User", "само Wake"}}, {"Начало показва", {"лични", "всичко"}},
  {"Заключен екран", {"имена", "и текста", "само броя"}}, {"Анимации", {"пълни", "пестеливи", "без"}}, {"Часови пояс", {}}, {"Глас", {"далечен", "чист", "среден"}}, {"Приемай глас", {"от всички", "само лични", "не"}},
  {"Научавай думите ми", {"да", "не"}}, {"Звук", {"лични", "всички", "без"}}, {"Тихо през нощта", {"не", "22 до 7 ч", "23 до 8 ч"}}, {"Бутоните се скриват", {"след 5 сек", "след 10 сек", "след 30 сек", "не", "след 3 сек"}},
  {"През", {"5 мин", "15 мин", "30 мин", "1 час"}}, {"Колко време", {"1 час", "3 часа", "8 часа", "докато спра"}}, {"SOS с 5 x User", {"да", "не"}}, {"Без телефон заспива", {"след 30 мин", "след 1 час", "не", "след 5 мин", "след 15 мин"}},
  {"Дреме и с телефон", {"не", "да, на проба"}}, {"GPS обновява", {"всяка секунда", "на 3 сек", "на 5 сек", "на 10 сек", "на 60 сек"}}, {"Плочката GPS", {"сменя и колко често", "само вкл. и изкл."}}, {"GPS сън (beta)", {"не", "да"}},
  {"Бутон User", {"начало", "карта", "чатове", "последен чат", "хора", "фенерче"}}, {"Данни за сателитите", {"сами по Wi-Fi", "на ръка"}}, {"Пропуснато от стаи", {"само", "на ръка"}}, {"Групата ме вижда на", {"2 мин", "5 мин", "10 мин", "15 мин"}},
  {"Тревога, ако е по-далеч от", {}}, {"Тревога, ако мълчи", {"10 мин", "15 мин", "30 мин", "1 час"}}, {"Към TAK по Wi-Fi", {"не", "да"}}, {"Размер на текста", {"обикновен", "по-едър", "едър", "най-едър"}}, {"Пести при слушане", {"не", "леко", "средно", "силно"}}};
uint8_t* App::option(Settings& s, int i) {
  uint8_t* f[] = {&s.lang, &s.nav, &s.undo, &s.rotation, &s.theme, &s.off_after, &s.unlock, &s.home_all, &s.lock_text, &s.anim, &s.tz, &s.talk_mode, &s.talk_in, &s.learn, &s.sound, &s.quiet, &s.map_hide, &s.share_every, &s.share_for, &s.sos_keys, &s.bt_idle, &s.bt_nap, &s.gps_step, &s.gps_tile, &s.gps_sleep, &s.user_key, &s.sat_hand, &s.rooms_off, &s.team_every, &s.team_far, &s.team_quiet, &s.tak, &s.text};
  return i < OPTIONS - 1 ? f[i] : nullptr;          // the last one is kept by the radio
}
int App::options(int i) { if (i == 10) return ZONES; if (i == 29) return 5; int n = 0; while (n < 6 && OPT[i].v[n]) n++; return n; }
int App::optionNow(int i) const { const uint8_t* f = option(const_cast<App*>(this)->set, i); return f ? *f % options(i) : _h.rxSaving() & 3; }
const char* App::optionName(int i) const { return L(OPT[i].name); }
std::string App::optionText(int i, int v) const {
  if (i == 10) { std::string s = L(ZONE[v % ZONES].t); return s.substr(0, s.find(',')); }
  if (i == 29) return teamFar(v);
  return L(OPT[i].v[v % options(i)]);
}
void App::setOption(int i, int v) {
  uint8_t* f = option(set, i);
  if (!f) { if (v && !_h.rxSaving()) { _rx_want = v; ask(L("Радиото ще слуша на кратки паузи. Може да изпусне устройства със стар firmware. Да го включа ли?"), L("Включи"), D_RX_SAVE); } else if (!_h.setRxSaving(v)) toast(L("Радиото не може така")); return; }
  *f = v;
  if (i == 0) set.lang_en = set.lang;     // the keyboard follows the language
  if (i == 3) (set.rotation & 1 ? set.tall_rot : set.wide_rot) = set.rotation;
  if (i == 32) _hs.clear();               // the lines of a chat are counted anew
  if (i == 24 && set.gps_sleep) toast(L("На тъмно GPS се буди на 2 минути"));
  _h.saveSettings(set); _h.applySettings(set);
}
static std::vector<int> choices(int i) {   // in what order they are listed: zones from west to east, the rest as they follow each other in time or size
  std::vector<int> o; for (int k = 0; k < App::options(i); k++) o.push_back(k);
  if (i == 10) std::stable_sort(o.begin(), o.end(), [](int a, int b) { return ZONE[a].min < ZONE[b].min; });
  if (i == 16) o = {4, 0, 1, 2, 3};
  if (i == 20) o = {3, 4, 0, 1, 2};
  return o;
}
void App::choose(int i) {
  _opt = i; _opt_back = _scr; _opt_scroll = _scroll; go(S_CHOICE);
  const std::vector<int> o = choices(i); const int at = std::find(o.begin(), o.end(), optionNow(i)) - o.begin(); if (at > 2) _scroll = (at - 1) * 44;   // the chosen one is seen at once
}
void App::dChoice() {
  const int w = _c->w(), bot = _c->h(), rh = 44, top = header(optionName(_opt), nullptr), now = optionNow(_opt); const std::vector<int> o = choices(_opt);
  scrollArea(top, bot, (int)o.size() * rh); _c->clip(0, top, w - 4, bot - top);
  for (int i = 0; i < (int)o.size(); i++) {
    const int y = top + i * rh - _scroll, v = o[i]; if (y <= top - rh || y >= bot) continue;
    if (v == now || pressed(A_CHOOSE, v)) _c->fill(0, y, w, rh - 1, T.me);
    if (v == now) _c->icon(IC_CHECK, 12, y + 11, 22, T.ac);
    std::string s = optionText(_opt, v), u; int room = w - 56; const char* tap = OPT[_opt].v[0] ? L(OPT[_opt].v[v]) : nullptr;
    if (_opt == 10) {                    // as many of the towns as there is room for
      tap = L(ZONE[v].t); u = zoneUtc(v); Canvas::Size z(std::min(Canvas::size, 2)); room -= Canvas::textW(F15, u.c_str()) + 10; _c->textR(F15, w - 12, y + 13, u.c_str(), T.mu);
      for (std::string all = tap; ; all.resize(all.rfind(','))) { if (Canvas::textW(F16B, all.c_str()) <= room || all.find(',') == std::string::npos) { s = all; break; } }
    }
    _c->textFit(F16B, F14B, 44, y + 12, s.c_str(), T.ink, room); _c->fill(0, y + rh - 1, w, 1, T.ln);
    const int a = std::max(y, top), e = std::min(y + rh, bot); hit(0, a, w, e - a, A_CHOOSE, v, tap);
  }
  _c->noClip();
}
std::string App::radioName() const { const Radio r = _h.radio(); const int p = preset(r); return p >= 0 ? L(PRESETS[p].name) : num("%.3f MHz", r.freq); }

// The very first start, before the check: in which language, which time, which network. The two languages are written each in its own.
void App::dFirst() {
  const int w = _c->w(), H = _c->h(), bw = (w - 20) / 2; int sk;
  _c->textFit(F19B, F16B, 12, 10, L("Първо пускане"), T.ink, w - 24); _c->hline(43, T.ln);
  button(8, 50, bw, 38, "Български", A_FIRST, 0, !set.lang); button(12 + bw, 50, bw, 38, "English", A_FIRST, 1, set.lang); _c->fill(0, 95, w, 1, T.ln);
  rows(96, {{-1, L("Часови пояс"), optionText(10, set.tz), A_SET, 10, false}, {-1, L("Мрежа"), radioName(), A_FIRST, 3, false}}, H - 52);
  if (tall()) { int y = 196; for (const char* s = L("Всичко може да се смени после в Настройки."); *s && y + 19 < H - 52;) { int n = wrapLine(F14, s, w - 24, &sk); _c->text(F14, 12, y, std::string(s, n).c_str(), T.mu); s += n + sk; y += 19; } }
  button(8, H - 46, w - 16, 40, L("Напред"), A_FIRST, 2, true);
}
// room for buttons at the bottom, apart from the list above
int App::bottomBar(int h) { const int w = _c->w(), y = _c->h() - h; foot(h); _c->fill(0, y, w, h, T.bg); _c->fill(0, y, w, 1, T.ln); return y; }
// what is done most often, as large buttons with a picture; dim: it cannot be done now
void App::tiles(int y, const Row* r, int n) {
  const Font& f = tall() ? F13 : F14B; const int w = _c->w(), g = 4; int k = std::min(Canvas::size, 2), sp; auto name = [&](const Row& q) { return q.v.empty() ? q.t : q.v.c_str(); };
  do { Canvas::Size z(k); sp = w - 16 - g * (n - 1); for (int i = 0; i < n; i++) sp -= Canvas::textW(f, name(r[i])); } while (sp < n * 6 && k-- > 0);
  Canvas::Size z(std::max(k, 0)); int x = 8;
  for (int i = 0; i < n; i++) {
    const int bw = i == n - 1 ? w - 8 - x : Canvas::textW(f, name(r[i])) + sp / n; const bool p = pressed(r[i].a, r[i].arg);
    _c->round(x, y, bw, 54, 6, p ? T.ink : r[i].dim ? T.sf : !i ? T.ac : T.me); const uint16_t c = p ? T.bg : r[i].dim ? T.mu : !i ? T.on : T.ink;
    _c->icon((Icon)r[i].icon, x + bw / 2 - 11, y + 6, 22, !p && i && !r[i].dim ? T.ac : c); _c->textC(f, x + bw / 2, y + 32, name(r[i]), c);
    hit(x - 2, y - 2, bw + 4, 58, r[i].a, r[i].arg, r[i].t); x += bw + g;
  }
}
void App::stepButton(int x, int y, int w, int h, bool plus, Act a, int arg) {
  const bool p = pressed(a, arg); const uint16_t c = p ? T.bg : T.ink; const int m = y + h / 2;
  _c->round(x, y, w, h, 6, p ? T.ink : T.me); _c->fill(x + w / 2 - 7, m - 1, 14, 3, c); if (plus) _c->fill(x + w / 2 - 1, m - 7, 3, 15, c);
}

void App::dGroup() {
  int top = header(L(_grp_map ? "Карта" : GROUPS[_grp]), nullptr);
  std::vector<Row> l;
  auto opt = [&](int i, const char* shorter = nullptr) { l.push_back({-1, shorter ? L(shorter) : optionName(i), optionText(i, optionNow(i)), A_SET, i, false}); };
  auto yes = [&](bool b) { return std::string(b ? L("да") : L("не")); };
  switch (_grp) {
    case 0:
      l.push_back({-1, L("Име"), _h.nodeName(), A_EDIT, E_NAME, false});
      l.push_back({-1, L("Моят QR код"), "", A_ROW, D_MY_QR, false});
      l.push_back({-1, L("Място в обявата ми"), yes(_h.sharePlace()), A_ROW, D_PLACE, false});
      l.push_back({-1, L("Нови хора"), _h.autoAdd() ? L("влизат сами") : L("аз ги добавям"), A_ROW, D_AUTO_ADD, false});
      l.push_back({-1, L("Скрити хора"), std::to_string(_h.hidden(nullptr, 0)), A_GO, S_HIDDEN, false});
      break;
    case 2: l.push_back({-1, L("Меню и долна лента"), "", A_GO, S_LAYOUT, false});
      opt(32);
      opt(1); opt(3); opt(4); l.push_back({-1, L("Цвят"), L(COLOR_NAMES[set.color < COLORS ? set.color : 0]), A_ROW, D_COLOR, false}); l.push_back({-1, L("Цвят нощем"), set.night_color ? L(COLOR_NAMES[nightColor()]) : L("като деня"), A_ROW, D_COLOR_NIGHT, false}); opt(5);
      opt(25);
      opt(7); opt(9); break;
    case 3:
      opt(14); opt(15); opt(2);
      l.push_back({-1, L("Готови отговори"), "", A_GO, S_ANSWERS, false});
      opt(27);
      opt(11); opt(12);
      opt(13);
      l.push_back({-1, L("Научени думи"), std::to_string(_h.learned()), _h.learned() ? A_ROW : A_NONE, D_WORDS, false});
      break;
    case 4:
      l.push_back({-1, L("Код за отключване"), set.pin_on ? L("има") : L("няма"), A_ROW, D_PIN, false});
      opt(6); opt(8);
      break;
    case 5: {
      char b[32]; uint32_t t = _h.now(); t += t ? _h.tzOffset(t) : 0; Ymd d = ymd(t);
      snprintf(b, sizeof(b), "%d.%02d, %u:%02u", d.d, d.m, (unsigned)(t / 3600 % 24), (unsigned)(t / 60 % 60));
      opt(0); l.push_back({-1, L("Дата и час"), t ? b : L("не е сверен"), A_GO, S_CLOCK, false}); opt(10);
      l.push_back({-1, L("Версия"), "", A_GO, S_VERSION, false});
      l.push_back({-1, L("Изключва се при празна"), !set.bat_ok ? L("след сверка") : yes(!set.bat_stay), A_ROW, D_BAT_OFF, false});
      break;
    }
    case 7: {
      l.push_back({-1, "Bluetooth", set.bt_off ? L("изкл.") : _h.phoneConnected() ? L("свързан") : L("вкл."), A_BT, 0, false});
      if (_h.blePin()) { char p[12]; snprintf(p, sizeof(p), "%06u", (unsigned)_h.blePin()); l.push_back({-1, L("Код за телефона"), p, A_NONE, 0, false}); }
      opt(20, tall() ? "Заспива" : nullptr); opt(21);
      l.push_back({-1, "Wi-Fi", set.wifi_off ? L("изкл.") : L("при нужда"), A_WIFI_ON, 0, false});
      l.push_back({-1, L("Мрежи за Wi-Fi"), "", A_ROW, D_NETS, false});
      break;
    }
    case 6: {
      if (!_grp_map) {                      // opened from the map itself: only what it shows
        l.push_back({-1, "GPS", _h.gps() ? L("вкл.") : L("изкл."), A_GPS, 1, false});
        opt(22); opt(23); opt(26, tall() ? "Сателити" : nullptr); opt(24);
      }
      opt(16);
      l.push_back({-1, L("Карти"), set.map_file[0] ? mapName(set.map_file) : std::string(L("нашата")), A_GO, S_MAPS, false});
      static const char* const DN[] = {"Хоризонтали", "Лифтове", "Далекопроводи", "Хора", "Рипитъри", "Моите места"};
      static const Icon DI[] = {IC_PEAK, IC_FWD, IC_PYLON, IC_USER, IC_TOWER, IC_FLAG};
      for (int i = CATS; i < DETAILS; i++) l.push_back({DI[i - CATS], L(DN[i - CATS]), yes(!left(i)), A_DETAIL, i, false});
      l.push_back({-1, L("Всички видове места"), yes(!(mapOff() & PLACES)), A_DETAIL, 0, false});
      for (uint8_t c : KINDS) l.push_back({catIcon(c), L(catName(c)), yes(!left(c)), A_DETAIL, c, false});
      break;
    }
  }
  if (_grp) { rows(top, l); return; }
  const int w = _c->w(), H = _c->h(), h = tall() ? 72 : 50; rows(top, l, H - h); const int y = bottomBar(h); const char* call = L("Обади се:");
  const int x = tall() ? 8 : _c->text(F14, 12, y + 16, call, T.mu) + 8, bw = (w - 8 - x - 4) / 2; if (tall()) _c->text(F14, 12, y + 4, call, T.mu);
  button(x, H - 44, bw, 38, L("Наоколо"), A_ROW, D_ADV_NEAR, false); button(x + bw + 4, H - 44, bw, 38, L("До всички"), A_ROW, D_ADV_ALL, false);
}

// nothing is applied before "Запиши": on other settings the device hears nobody
void App::dRadio() {
  int w = _c->w(), H = _c->h(), top = header(L("Радио и региони"), nullptr), rh = 44, bw = tall() ? 34 : 40, room = tall() ? 68 : 136;
  bool changed = !(_rs == _h.radio());
  int bot = H - (changed ? 58 : 0), p = preset(_rs);
  char s[8], c[8], d[16];
  snprintf(s, sizeof(s), "%d", _rs.sf); snprintf(c, sizeof(c), "%d", _rs.cr); snprintf(d, sizeof(d), "%d dBm", _rs.power);
  static const char* const SAVE[] = {"не", "леко", "средно", "силно"};
  std::string net = p >= 0 ? L(PRESETS[p].name) : L("друга мрежа");
  const struct { const char* t; std::string v; int step; } R[] = {{tall() ? net.c_str() : L("Мрежа"), tall() ? "" : net, 0}, {L("Честота"), num("%.3f MHz", _rs.freq), -1}, {L("Ширина"), num("%g kHz", _rs.bw), 1}, {"SF", s, 2}, {"CR", c, 3},
    {L("Мощност"), d, 4}, {L("Предаване"), _h.txOn() ? L("включено") : L("изключено"), -2}, {L("Препращай чужди"), _h.repeatOn() ? L("да") : L("не"), -3},
    {L("Пести при слушане"), L(SAVE[_h.rxSaving() & 3]), -4}, {tall() ? L("Опреснявай") : L("Опреснявай приемника"), _h.rxRefresh() ? L("на 5 мин") : L("не"), -5}, {L("Запазени настройки"), "", -6}, {L("Регион"), _h.region()[0] ? _h.region() : L("без"), -7}};
  static constexpr int LINES = 12;
  scrollArea(top, bot, LINES * rh);
  _c->clip(0, top, w - 4, bot - top);
  for (int i = 0; i < LINES; i++) {
    int y = top + i * rh - _scroll;
    if (y <= top - rh || y >= bot) continue;
    int a = y < top ? top : y, z = y + rh > bot ? bot : y + rh, r = w - 12;
    if (R[i].step >= 0) {
      for (int k = 1; k >= 0; k--) {   // [-] value [+]
        int arg = R[i].step << 1 | k, x = k ? w - 12 - bw : R[i].v.empty() ? w - 20 - 2 * bw : w - 12 - 2 * bw - room;
        stepButton(x, y + 4, bw, 35, k, A_STEP, arg);
        hit(x - 4, a, bw + 8, z - a, A_STEP, arg);
      }
      int m = w - 12 - bw - room / 2;
      Canvas::Size sz(Canvas::fits(F15, R[i].v.c_str(), room - 10)); int vw = Canvas::textW(F15, R[i].v.c_str());
      if (vw > room) _c->text(F15, m - room / 2, y + 13, R[i].v.c_str(), T.ac, room); else _c->textC(F15, m, y + 13, R[i].v.c_str(), T.ac);
      _c->text(F16B, 12, y + 12, R[i].t, T.ink, w - 28 - 2 * bw - (R[i].v.empty() ? 8 : room));
    } else {
      Act act = R[i].step == -1 ? A_EDIT : R[i].step == -6 ? A_GO : A_ROW; int arg = act == A_EDIT ? (int)E_FREQ : act == A_GO ? (int)S_SLOTS : R[i].step == -7 ? (int)D_REGION : R[i].step == -5 ? (int)D_REFRESH : R[i].step == -2 ? (int)D_TX : R[i].step == -3 ? (int)D_REPEAT : (int)D_RX_SAVE;
      if (pressed(act, arg)) _c->fill(0, y, w, rh, T.me);
      if (act != A_ROW || arg == D_REGION || arg == D_RX_SAVE) { arrow(y + 22 - _c->length(5), T.mu); r = w - 26; }
      const uint16_t vc = (arg == D_TX && act == A_ROW && !_h.txOn()) || (arg == D_REPEAT && act == A_ROW && _h.repeatOn()) ? T.er : T.ac; const char* v = R[i].v.c_str();
      Canvas::Size both(Canvas::both(F16B, R[i].t, F15, v, r - 20));
      if (Canvas::textW(F16B, R[i].t) + Canvas::textW(F15, v) + 8 > r - 12) { _c->text(F16B, 12, y + 3, R[i].t, T.ink, r - 12); _c->text(F14, 12, y + 23, v, vc, r - 12); }   // no room beside it: below
      else { _c->text(F16B, 12, y + 12, R[i].t, T.ink); _c->textR(F15, r, y + 13, v, vc); }
      hit(0, a, w, z - a, act, arg, R[i].t);
    }
    _c->fill(0, y + rh - 1, w, 1, T.ln);
  }
  _c->noClip();
  if (changed) { _c->fill(0, bot, w, 58, T.sf); button(12, bot + 6, w - 24, 46, L("Запиши"), A_RADIO_SAVE, 0, true); }
}

void App::dColor() {
  int w = _c->w(), H = _c->h(), top = _night ? header(tall() && set.night_color ? L("Нощем") : L("Цвят нощем"), nullptr, set.night_color ? L("Като деня") : nullptr, A_ROW, D_AS_DAY) : header(L("Цвят"), nullptr), gap = 8, cw = (w - 4 * gap) / 3, ch = (H - top - 4 * gap) / 3;
  _scroll_max = 0;
  for (int i = 0; i < COLORS; i++) {
    int x = gap + i % 3 * (cw + gap), y = top + gap + i / 3 * (ch + gap);
    Theme t = makeTheme(i, _night || dark());
    bool on = (_night ? nightColor() : (int)set.color) == i;
    _c->round(x - 3, y - 3, cw + 6, ch + 6, 9, on ? T.ink : T.ln); _c->round(x - (on ? 0 : 2), y - (on ? 0 : 2), cw + (on ? 0 : 4), ch + (on ? 0 : 4), 7, t.bg);
    int by = y + 5, bh = ch - 28;   // a small picture of the colours: the accent, a quiet button, the background
    _c->round(x + 6, by, cw / 2 - 8, bh, 5, t.ac); _c->round(x + cw / 2 + 2, by, cw / 2 - 8, bh, 5, t.me);
    if (on) _c->icon(IC_CHECK, x + 6 + (cw / 2 - 8 - 16) / 2, by + (bh - 16) / 2, 16, t.on);
    _c->textC(F14, x + cw / 2, y + ch - 21, L(COLOR_NAMES[i]), t.ink, cw - 4);
    hit(x - 3, y - 3, cw + 6, ch + 6, A_COLOR, i, L(COLOR_NAMES[i]));
  }
}

// ---------------------------------------------------------------- one contact or channel

void App::openInfo(const ConvKey& k, Screen back) { _who = k; _who_back = back; _show_key = false; go(S_CONTACT); }

void App::dContact() {
  int w = _c->w();
  std::vector<Row> l;
  int i = _st.find(_who);
  if (_who.kind == 'c') {
    char key[65];
    bool have = _h.channelKeyText(_who, key);
    int top = header(i >= 0 ? _st.at(i).name : "", L("канал"));
    if (_show_key && have) {   // for somebody else to type; 32 characters in groups of four
      std::string s; for (int k = 0; key[k]; k++) { if (k && k % 4 == 0) s += ' '; s += key[k]; }
      int sk, y = top + 8;
      _c->text(F14, 12, y, L("Ключ на канала"), T.mu); y += 20;
      for (const char* p = s.c_str(); *p;) { int n = wrapLine(F18, p, w - 24, &sk); _c->text(F18, 12, y, std::string(p, n).c_str(), T.ink); p += n + sk; y += 23; }
      top = y + 6; _c->hline(top - 1, T.ln);
    }
    if (have) { l.push_back({IC_CHAT, L("Пиши"), "", A_ROW, D_WRITE, false}); l.push_back({IC_MIC, L("Говори"), "", A_ROW, D_TALK, false}); if (!_show_key) l.push_back({IC_LOCK, L("Покажи ключа"), "", A_ROW, D_KEY, false}); l.push_back({IC_QR, L("QR код"), "", A_ROW, D_QR, false}); }
    if (have) l.push_back({IC_TOWER, L("Регион"), regionOf(_who), A_ROW, D_REGION_CH, false});
    if (i >= 0) l.push_back({IC_VOL, L("Нови съобщения"), _st.at(i).muted ? L("заглушени") : L("показвай"), A_ROW, D_MUTE, false});
    if (i >= 0 && _st.at(i).count) l.push_back({IC_BKSP, L("Изтрий съобщенията"), std::to_string(_st.at(i).count), A_ROW, D_DEL_CHAT, true});
    if (have) l.push_back({IC_BKSP, L("Изтрий канала"), "", A_ROW, D_DEL_CHANNEL, true});
    rows(top, l);
    return;
  }
  const Person* p = nullptr;
  for (auto& q : _ppl) if (q.key == _who) p = &q;
  static const char* const TY[] = {"", "човек", "рипитър", "стая", "сензор"};
  int top = header(p ? p->name : i >= 0 ? _st.at(i).name : "", p ? L(TY[p->type < 5 ? p->type : 0]) : L("не е в контактите"));
  if (p) {
    char b[48]; std::string s = p->heard ? ago(p->heard) : L("не е чуван скоро"), dir;
    if (p->hops != 0xFF) { snprintf(b, sizeof(b), p->hops == 0 ? L("направо") : p->hops == 1 ? L("1 рипитър") : L("%d рипитъра"), p->hops); s = std::string(b) + ", " + s; }
    std::string d = p->has_pos ? distance(p->lat, p->lon, &dir) : ""; if (!d.empty()) d += ", " + dir;
    const int e = _c->text(F15, 12, top + 5, s.c_str(), T.ink, w - 24);
    if (tall()) { top += 20; _c->text(F14, 12, top + 5, d.empty() ? L("не казва къде е") : shortSide(F14, d, w - 24).c_str(), T.mu, w - 24); }
    else if (!d.empty()) { const int room = w - 24 - e; Canvas::Size z(Canvas::fits(F14, d.c_str(), room)); d = shortSide(F14, d, room); if (Canvas::textW(F14, d.c_str()) <= room) _c->textR(F14, w - 12, top + 6, d.c_str(), T.mu); }
    top += 28;
    const bool man = p->type == 1 || p->type == 3; std::vector<Row> big;
    if (man) big.push_back({IC_CHAT, L("Пиши"), "", A_ROW, D_WRITE, false});
    if (p->type == 1) big.push_back({IC_MIC, L("Говори"), "", A_ROW, D_TALK, false});
    if (p->type == 2 || p->type == 3) big.push_back({IC_GEAR, L("Управление"), "", A_ROW, D_REP, false});
    if (!man) big.push_back({IC_RANGE, L("Провери връзката"), L("Връзка"), A_ROW, D_PROBE, false});
    big.push_back({IC_MAP, L("На картата"), tall() ? L("Карта") : "", A_ROW, D_MAP_WHO, false, !p->has_pos});
    tiles(top + 2, big.data(), big.size()); top += 62; _c->hline(top - 1, T.ln);
    if (man) l.push_back({IC_RANGE, L("Провери връзката"), "", A_ROW, D_PROBE, false});
    l.push_back({IC_CELL, L("Батерия"), _tel_of == _who && !_tel.empty() ? _tel : L("питай"), A_ROW, D_TELEM, false});
    l.push_back({IC_STAR, L("Любим"), p->fav ? L("да") : L("не"), A_ROW, D_FAV, false});
    if (p->type == 1) l.push_back({IC_GPS, L("Вижда къде съм"), p->trusted ? L("да") : L("не"), A_ROW, D_TRUST, false});
    l.push_back({IC_QR, L("QR код"), "", A_ROW, D_QR, false});
    if (p->type == 3 && _h.room(_who) > 1) l.push_back({IC_LOCK, L("Излез от стаята"), "", A_ROW, D_ROOM_OUT, true});
    if (p->hops != 0xFF) l.push_back({IC_ROT, L("Търси нов път"), "", A_ROW, D_PATH, false});
  }
  if (i >= 0 && _st.at(i).count) l.push_back({IC_BKSP, L("Изтрий съобщенията"), std::to_string(_st.at(i).count), A_ROW, D_DEL_CHAT, true});
  if (p) l.push_back({IC_LOCK, L("Блокирай"), "", A_ROW, D_BLOCK, true});
  if (p) l.push_back({IC_BKSP, L("Изтрий контакта"), "", A_ROW, D_DEL_CONTACT, true});
  if (p) { char b[16]; snprintf(b, sizeof(b), "%02X%02X%02X%02X", _who.id[0], _who.id[1], _who.id[2], _who.id[3]); l.push_back({IC_INFO, "ID", b, A_NONE, 0, false}); }
  rows(top, l);
}

void App::dFound() {
  int top = header(L("Нови наоколо"), nullptr);
  std::vector<Row> l;
  static const char* const TY[] = {"", "човек", "рипитър", "стая", "сензор"};
  for (int i = 0; i < (int)_found.size(); i++) l.push_back({_found[i].type == 2 ? IC_TOWER : IC_PLUS, _found[i].name, L(TY[_found[i].type < 5 ? _found[i].type : 0]), A_ADD_FOUND, i, false});
  rows(top, l);
}

// ---------------------------------------------------------------- questions, typing, doing

void App::ask(const std::string& q, const char* yes, Do d) { _q = q; _q_yes = yes; _q_do = d; _q_back = _scr;
  static const Do BAD[] = {D_SLOT_DEL, D_RESTORE, D_FORMAT, D_BLOCK, D_WORDS, D_DEL_CHAT, D_DEL_CONTACT, D_DEL_CHANNEL, D_WIFI_FORGET, D_UP_OLD}; _q_bad = std::find(std::begin(BAD), std::end(BAD), d) != std::end(BAD); go(S_ASK); }
void App::dAsk() {
  int w = _c->w(), H = _c->h(), sk, y = tall() ? 60 : 34;
  _scroll_max = 0;
  for (const char* s = _q.c_str(); *s;) { int n = wrapLine(F19B, s, w - 32, &sk); _c->text(F19B, 16, y, std::string(s, n).c_str(), T.ink); s += n + sk; y += 26; }
  int bw = (w - 32) / 2;
  button(12, H - 64, bw, 52, L("Не"), A_BACK, 0, false); if (_q_bad) danger(20 + bw, H - 64, bw, 52, _q_yes, A_YES, 0); else button(20 + bw, H - 64, bw, 52, _q_yes, A_YES, 0, true);
}

size_t App::limit() const {
  switch (_edit) { case E_NAME: case E_CHANNEL: return 31; case E_FREQ: return 8; case E_CHANNEL_KEY: return 39; case E_READY: return 63; case E_BAT: return 5; case E_REP_PW: return 15; case E_REP_CMD: return 120; case E_REP_SET: return 100; case E_FIND: return 40; case E_PLACE: return 38; case E_WIFI_PW: return 63; case E_NET_NAME: return 32; case E_SLOT: return 23; case E_REGION: return 24; case E_ROOM_PW: return 15; case E_COPY_PW: case E_RESTORE_PW: return 40; default: return _h.maxText(_conv); }
}
void App::startEdit(Edit e, const char* text, Screen back) {
  stash(); _edit = e; _edit_back = back; _text = text;
  _num = e == E_FREQ || e == E_CHANNEL_KEY || e == E_BAT; _shift = (e == E_NAME || e == E_READY || e == E_PLACE || e == E_SLOT) && !*text;
  if ((e == E_CHANNEL_KEY || e == E_REP_PW || e == E_REP_CMD || e == E_COPY_PW || e == E_RESTORE_PW || e == E_WIFI_PW || e == E_NET_NAME || e == E_REGION || e == E_ROOM_PW) && !set.lang_en) { _lang_was = 0; set.lang_en = 1; }   // the letters of a key are Latin
  suggest(); go(S_KEYS);
}
void App::endEdit() {
  if (_edit != E_WIFI_PW) while (!_text.empty() && _text.back() == ' ') _text.pop_back();      // in a password it is a character like any other
  std::string s = _text;
  switch (_edit) {
    case E_NAME: if (s.empty()) return; _h.setNodeName(s.c_str()); toast(L("Записано")); break;
    case E_FREQ: {
      for (auto& c : s) if (c == ',') c = '.';
      char* end; float f = strtof(s.c_str(), &end);
      if (*end || !(f >= 150 && f <= 960)) { toast(L("От 150 до 960 MHz")); return; }
      _rs.freq = f; break;
    }
    case E_ROOM_PW: { _text.clear(); go(S_CHAT); if (const char* why = _h.roomLogin(_conv, s.c_str())) toast(L(why)); return; }
    case E_REGION: { size_t n = 0; for (char& c : s) { if (c == '#' && !n) continue; if (strchr(" ,;|$*^", c) || (uint8_t)c < 33) { toast(L("Без интервали и знаци")); return; } n++; } if (s[0] == '#') s.erase(0, 1); if (s.empty()) return; _text.clear(); setRegion(s.c_str()); return; }
    case E_CHANNEL: case E_CHANNEL_KEY: {
      if (_edit == E_CHANNEL) { if (s.empty()) return; if (s[0] != '#') { _new_channel = s; startEdit(E_CHANNEL_KEY, "", S_CHATS); return; } _new_channel = s; s.clear(); }
      ConvKey k{};
      const char* why = _h.addChannel(_new_channel.c_str(), s.c_str(), k);
      if (why) { toast(L(why)); return; }
      _text.clear(); _st.ensure(k, _new_channel.c_str());
      openInfo(k, S_CHATS); _show_key = _edit == E_CHANNEL_KEY && s.empty();   // a new key: somebody has to copy it
      toast(L("Добавен")); return;
    }
    case E_READY: snprintf(set.ready[_ans], sizeof(set.ready[0]), "%s", s.c_str()); _h.saveSettings(set); toast(L("Записано")); break;
    case E_BAT: {
      for (auto& c : s) if (c == ',') c = '.';
      char* end; float v = strtof(s.c_str(), &end) * 1000, now = _h.batteryMv() / (1 + set.bat_adj / 1000.f);   // what the chip measures without the correction
      if (*end || !(v >= 2800 && v <= 4400) || now < 1000 || fabsf(v / now - 1) > .15f) { toast(L("Между 2,8 и 4,4 V")); return; }
      set.bat_adj = lroundf((v / now - 1) * 1000); set.bat_ok = 1; _h.saveSettings(set); _h.applySettings(set); toast(L("Записано")); break;
    }
    case E_REP_PW: if (s.empty()) return; _text.clear(); go(S_REP); repLogin(s.c_str()); return;
    case E_REP_CMD: if (s.empty()) return; if (repSend(s, RJ_CLI)) { _rlog.push_back("$ " + s); _text.clear(); go(S_REP_CLI); _scroll = _scroll_max = 0; } return;
    case E_REP_SET: { std::string keep = _text; if (repSet(s)) _text.clear(); return; }
    case E_FIND: if (s.empty()) return; if (findName(s.c_str())) _text.clear(); return;
    case E_PLACE: keepNamed(s.empty() ? std::string(L("Моето място")) : s); break;
    case E_NET_NAME: if (s.empty()) return; _net = s; _net_hidden = true; startEdit(E_WIFI_PW, "", S_WIFI); return;
    case E_WIFI_PW: if (s.size() < 8 && !(s.empty() && _net_hidden)) { toast(L("Поне 8 знака")); return; } _h.wifiAdd(_net.c_str(), s.c_str(), _net_hidden); _nets_ok = _h.wifiNets(_nets); break;
    case E_COPY_PW: case E_RESTORE_PW: {
      if (s.size() < Sealed::MIN_PASSWORD) { toast(L("Поне 6 знака")); return; }
      Edit e = _edit; std::string f = e == E_RESTORE_PW && _copy < (int)_copies.size() ? _copies[_copy] : "";
      _text.clear(); go(S_COPY); jobRun(e == E_COPY_PW ? J_COPY : J_RESTORE, s.c_str(), f.c_str()); return;
    }
    case E_SLOT: if (s.empty()) return; { RadioSlot& q = set.radios[_slot & 3]; snprintf(q.name, sizeof(q.name), "%s", s.c_str()); q.r = _h.radio(); _h.saveSettings(set); toast(L("Записано")); } break;
    default: break;
  }
  _text.clear(); go(_edit_back);
}
void App::doIt(Do d) {
  int i = _st.find(_who);
  if (upDo(d) || devDo(d) || mapDo(d)) { _dirty = true; return; }
  switch (d) {
    case D_TRACK: case D_BACK: case D_HIDE_TRACK: case D_FOLLOW: case D_SEND_ME: case D_KEEP_ME: case D_MAP_WHO: case D_NAV_STOP: break;   // mapDo()
    case D_LOST_CARD: case D_LOST_OK: case D_ECHO: case D_SATS: case D_HEARD: case D_NOT_HEARD: case D_UPDATE: case D_OLD: case D_COPY: case D_RESTORE: case D_CRASH_CARD: case D_PIN: case D_SHARE_TO: case D_SHARE: case D_SOS_TO: case D_SOS_ELSE: case D_SOS: case D_SHARE_NOW: case D_FORMAT: case D_SKY: case D_BAT_OFF: break;   // devDo()
    case D_UP: case D_UP_LOOK: case D_UP_ON: case D_UP_WIFI: case D_UP_PHONE: case D_UP_VERS: case D_UP_KEPT: case D_UP_OLD: case D_UP_NETS: case D_UP_STOP: case D_UP_PLAIN: case D_UP_BACK: case D_WIFI_SCAN: case D_WIFI_FORGET: case D_NET_HIDDEN: case D_NETS: break;   // upDo()
    case D_NONE: break;
    case D_REGION: regionOpen(ConvKey{}); break;
    case D_REGION_CH: regionOpen(_who); break;
    case D_DIAG: diagOpen(); break;
    case D_BOARD: boardPut(_rk, boardAt(_rk) < 0); break;
    case D_ROOM_OUT: _h.repForget(_who); toast(L("Паролата е забравена")); break;
    case D_ADV_NEAR: case D_ADV_ALL: toast(_h.advert(d == D_ADV_ALL) ? L("Изпратено") : L("Предаването е изключено")); break;
    case D_PLACE: _h.setSharePlace(!_h.sharePlace()); break;
    case D_AUTO_ADD: _h.setAutoAdd(!_h.autoAdd()); break;
    case D_TX: _h.setTx(!_h.txOn()); break;
    case D_RADIO: go(_radio_back); break;
    case D_RX_SAVE:
      if (_scr != S_ASK) { choose(33); break; }
      if (!_h.setRxSaving(_rx_want)) toast(L("Радиото не може така"));
      go(S_RADIO); _scroll = 5 * 44; break;
    case D_FAV: case D_TRUST:
      for (auto& p : _ppl) if (p.key == _who) { if (d == D_FAV) _h.setFav(_who, !p.fav); else _h.setTrusted(_who, !p.trusted); }
      loadPeople(); break;
    case D_BLOCK:
      if (_scr != S_ASK) { ask(L("Блокиран: няма да виждаш нищо от него. Да го блокирам ли?"), L("Блокирай"), d); break; }
      if (_h.block(_who)) { forgetTo(_who); toast(L("Блокиран")); } else toast(L("Не стана"));
      go(_who_back == S_CHAT ? S_CHATS : _who_back); break;
    case D_PROBE: _beats.clear(); _pr_sent = _pr_ok = 0; _probe = Probe{}; go(S_RANGE); _pr_on = true; _pr_wait = false; _pr_next = _ms; break;
    case D_TELEM: { const char* why = _h.askTelemetry(_who); _tel_of = _who; _tel = why ? "" : L("питам..."); if (why) toast(L(why)); break; }
    case D_MUTE: if (i >= 0) { _st.setMuted(i, !_st.at(i).muted); if (_st.at(i).muted) toast(L("Освен ако те споменат")); } break;
    case D_QUOTE: case D_MSG_REPLY: case D_MSG_AGAIN: case D_MSG_FORWARD: case D_MSG_HIDE: case D_MSG_MAP: {
      int c = _st.find(_conv); std::string t, name, q;
      if (c >= 0) for (auto& m : _st.open(c)) if (m.id == _msg) { t = m.text; q = quote(m); }
      size_t n = byName(_conv) ? t.find(": ") : std::string::npos;
      if (d != D_MSG_AGAIN && n < 33) { name = t.substr(0, n); t = t.substr(n + 2); }
      if (d == D_MSG_MAP) { Place p; p.cat = C_POINT; double a, o; if (findCoords(t.c_str(), a, o)) { p.at = toWorld(a, o); p.name = name; mapShow(p, 15); } }
      else if (d == D_MSG_REPLY) quoteWith("@[" + name + "] ");
      else if (d == D_QUOTE) quoteWith(q);
      else if (d == D_MSG_AGAIN) { go(S_CHAT); sendText(_conv, t); }
      else if (d == D_MSG_FORWARD) { go(S_CHATS); _fwd = noQuote(t); }
      else if (_scr != S_ASK) { char b[160]; snprintf(b, sizeof(b), L("Да не показвам вече нищо от „%s“ в каналите?"), name.c_str()); ask(b, L("Скрий"), d); }
      else { toast(_h.hideName(name.c_str()) ? L("Скрит") : L("Не стана")); go(S_CHAT); }
      break;
    }
    case D_REPEAT:
      if (_h.repeatOn()) { _h.setRepeat(false); break; }
      if (_scr != S_ASK) { ask(L("Само при авария: препращането товари ефира и батерията. Да го пусна ли?"), L("Пусни"), d); break; }
      if (!_h.setRepeat(true)) toast(L("Не е позволено на тази честота"));
      go(S_RADIO); break;
    case D_WORDS:
      if (_scr != S_ASK) { ask(L("Да забравя ли научените думи?"), L("Забрави"), d); break; }
      _h.forgetWords(); toast(L("Забравени")); go(S_GROUP); break;
    case D_BAT: break;
    case D_WEB: openWeb(); break;
    case D_USB: if (set.sos || _sos_at) { toast(L("Първо спри SOS")); break; } if (_rec) { toast(L("Спри първо записа на пътя")); break; } if (const char* why = _h.usbDisk()) toast(L(why)); else { _usb_st = 1; go(S_USB); } break;
    case D_GETMAP: openGetMap(); break;
    case D_WEB_INSTALL: if (const char* why = _h.webInstall()) toast(L(why)); else toast(L("Готово, рестартирам")); break;
    case D_QR: openQr(_who, S_CONTACT); break;
    case D_MY_QR: openQr(ConvKey{}, S_GROUP); break;
    case D_REFRESH: _h.setRxRefresh(!_h.rxRefresh()); break;
    case D_CLOCK: go(S_CLOCK); break;
    case D_SLOT_DEL:
      if (_scr == S_ASK) { set.radios[_slot & 3] = RadioSlot(); _h.saveSettings(set); _slot_del = false; go(S_SLOTS); toast(L("Изтрито")); } else _slot_del = !_slot_del;
      break;
    case D_COLOR: _night = false; go(S_COLOR); break;
    case D_COLOR_NIGHT: _night = true; go(S_COLOR); break;
    case D_AS_DAY: set.night_color = 0; _h.saveSettings(set); break;
    case D_REP: if (_scr == S_REP) startEdit(E_REP_PW, "", S_REP); else repOpen(_who, S_CONTACT); break;
    case D_REP_STATUS: { if (repWait() || upBusy()) break; const char* why = _h.repStatus(_rk); if (why) toast(L(why)); else { _rw = RW_STATUS; _rw_at = stamp(); } break; }
    case D_REP_NEAR: if (repSend("neighbors", RJ_NEAR)) go(S_REP_NEAR); break;
    case D_REP_ADVERT: repSend("advert", RJ_DO); break;
    case D_REP_CLOCK: repSend("clock sync", RJ_DO); break;
    case D_REP_SET: go(S_REP_SET); break;
    case D_REP_CLI: go(S_REP_CLI); break;
    case D_REP_BOOT:
      if (_scr != S_ASK) { ask(L("Да рестартирам ли рипитъра?"), L("Рестартирай"), d); break; }
      go(S_REP); if (repSend("reboot", RJ_DO)) { _rw = RW_NONE; toast(L("Изпратено")); } break;   // it restarts before it could answer
    case D_REP_FORGET: _h.repForget(_rk); _rin = false; toast(L("Паролата е забравена")); go(_rk_back); break;
    case D_REP_SAVE: go(S_REP_SET); repSave(); break;
    case D_RADIO_SAVE: { const char* why = _h.setRadio(_rs); toast(why ? L(why) : L("Записано")); _rs = _h.radio(); if (_scr == S_ASK) go(S_RADIO); break; }
    case D_WRITE: openChat(_st.ensure(_who, nullptr), _who_back == S_CHAT ? S_CHATS : _who_back); break;
    case D_TALK: _tk_to = _who; _st.ensure(_who, nullptr); talkOpen(S_CONTACT); break;
    case D_PATH: _h.forgetPath(_who); loadPeople(); toast(L("Следващото съобщение търси път")); break;
    case D_KEY: _show_key = true; break;
    case D_DEL_CHAT: case D_DEL_CONTACT: case D_DEL_CHANNEL: {
      if (_scr != S_ASK) {
        std::string n = i >= 0 ? _st.at(i).name : "";
        for (auto& p : _ppl) if (p.key == _who) n = p.name;
        char b[160];
        snprintf(b, sizeof(b), d == D_DEL_CHAT ? L("Изтриване на всички съобщения с „%s“?") : d == D_DEL_CONTACT ? L("Изтриване на „%s“ от контактите?") : L("Изтриване на канала „%s“? Ключът се губи."), n.c_str());
        ask(b, L("Изтрий"), d); break;
      }
      bool ok = true;
      if (d == D_DEL_CONTACT) ok = _h.removeContact(_who);
      if (d == D_DEL_CHANNEL) ok = _h.removeChannel(_who);
      if (d == D_DEL_CHAT && i >= 0) {
        if (_pend.on && _pend.to == _who) _pend.on = false;
        char key[65]; bool keep = _who.kind == 'c' && _h.channelKeyText(_who, key);
        if (keep) _st.clear(i); else _st.drop(i);
        _hs.clear();
      } else if (ok && i >= 0 && !_st.at(i).count) { _st.drop(i); _hs.clear(); }   // an empty chat has nothing to keep
      if (ok && d != D_DEL_CHAT) forgetTo(_who);
      if (ok) { _drafts.erase(std::remove_if(_drafts.begin(), _drafts.end(), [&](const Draft& x) { return x.to == _who; }), _drafts.end()); if (_edit == E_MSG && _conv == _who) { _text.clear(); _pre = 0; } }
      toast(ok ? L("Изтрито") : L("Не стана"));
      if (_tk_to == _who && d != D_DEL_CHAT) _tk_to = ConvKey{};
      go(d == D_DEL_CHAT || _who_back == S_CHAT ? S_CHATS : _who_back);
      break;
    }
  }
}

// ---------------------------------------------------------------- the battery

void App::dBattery() {
  int top = header(L("Батерия"), nullptr, L("Сверка"), A_EDIT, E_BAT), w = _c->w(), H = _c->h(), p = _h.battery(), mv = _h.batteryMv();
  char b[64];
  _scroll_max = 0;
  const BatLog* log = _h.batLog();
  uint32_t now = _h.now();
  float tr = log && now ? log->trend(now) : 0;
  int y = top + 6, e = 12, lx = 12, ly = y; std::string volts, lasts, fills;
  if (p < 0) _c->text(F19B, 12, y + 4, L("няма данни"), T.ink);
  else {
    snprintf(b, sizeof(b), "%d%%", p); e = _c->text(F30B, 12, y - 1, b, p <= 15 ? T.er : T.ink) + 10;
    int min = tr ? (int)((tr > 0 ? 100 - p : p) / fabsf(tr) * 60) : 0;
    b[0] = 0;
    if (tr > 0 && p >= 99) snprintf(b, sizeof(b), "%s", L("(пълна)"));
    else if (tr > 0) { snprintf(b, sizeof(b), min >= 90 ? L("Пълна след %d ч") : L("Пълна след %d мин"), min >= 90 ? (min + 30) / 60 : min); fills = b; b[0] = 0; }
    else if (tr < 0) snprintf(b, sizeof(b), min >= 48 * 60 ? L("(~ %d дни)") : min >= 90 ? L("(~ %d ч)") : L("(~ %d мин)"), min >= 48 * 60 ? min / 1440 : min >= 90 ? (min + 30) / 60 : min);
    lx = tall() ? 12 : e; ly = tall() ? y + 40 : y;
    volts = num("%.2f V", mv / 1000.); lasts = b;
  }
  // which days are shown: one button, each press takes the next
  static const uint32_t SPAN[] = {86400, 3 * 86400, 7 * 86400};
  static const char* const RN[] = {"24 часа", "3 дни", "7 дни"};
  int bw = 80, bx = w - bw - 10; bool bp = pressed(A_RANGE, (_range + 1) % 3);
  _c->round(bx, y - 2, bw, 38, 6, bp ? T.ink : mix(T.me, T.ink, .35f)); if (!bp) _c->round(bx + 1, y - 1, bw - 2, 36, 5, T.me);   // an edge: it is a button
  _c->textC(F14B, bx + bw / 2, y + 2, L(RN[_range]), bp ? T.bg : T.ink);
  for (int i = 0; i < 3; i++) _c->round(bx + bw / 2 - 13 + i * 10, y + 24, 6, 6, 3, i == _range ? T.ac : mix(T.me, T.ink, .3f));
  hit(bx - 4, y - 6, bw + 8, 46, A_RANGE, (_range + 1) % 3, L(RN[_range]));
  int lw = (tall() ? w - 12 : bx - 6) - lx;
  auto lines = [&](const std::string& a, const std::string& z, uint16_t ca, uint16_t cz) { _c->text(F14B, lx, ly, a.c_str(), ca, lw); _c->text(F14, lx, ly + 18, z.c_str(), cz, lw); };
  // the graph: percent up, time across. The colour fades to the background towards 10 %, the line stays
  int gx = 34, gw = w - gx - 10, gy = y + (tall() ? 88 : 48), gh = H - gy - 24;
  const uint32_t span = SPAN[_range];
  bool said = false; std::string range;
  if (!log || !now || log->points().empty() || log->points().back().ts + span < now) {
    const char* s = now ? L("Графиката започва след първите пет минути.") : L("Графиката започва, щом часът се свери.");
    int sk, yy = gy; while (*s) { int n = wrapLine(F15, s, w - 24, &sk); _c->text(F15, 12, yy, std::string(s, n).c_str(), T.mu); s += n + sk; yy += 20; }
  } else {
    const auto& P = log->points();
    uint32_t t0 = now - span;
    auto Y = [&](int pct) { return gy + gh - gh * pct / 100; };
    for (int v = 0; v <= 100; v += 50) { Canvas::Size z(0); snprintf(b, sizeof(b), "%d", v); _c->textR(F13, gx - 5, Y(v) - 8, b, T.mu); }
    // time marks: every 6 hours or every day, at local midnight
    uint32_t every = _range ? 86400 : 21600, lz = _h.tzOffset(now);
    for (uint32_t t = ((t0 + lz) / every + 1) * every - lz; t < now; t += every) {
      int x = gx + (int)((uint64_t)(t - t0) * gw / span);
      _c->fill(x, gy, 1, gh, T.ln);
      uint32_t l = t + lz;
      static const char* const WD[] = {"нд", "пн", "вт", "ср", "чт", "пт", "сб"};
      if (_range) snprintf(b, sizeof(b), "%s", L(WD[(l / 86400 + 4) % 7])); else snprintf(b, sizeof(b), "%u:00", (unsigned)(l / 3600 % 24));
      Canvas::Size z(0); if (x > gx + 12 && x < w - 18) _c->textC(F13, x, gy + gh + 3, b, T.mu);
    }
    size_t k = 0;
    int low = 101, high = -1;
    std::vector<int16_t> yy(gw, -1); std::vector<uint8_t> kind(gw, 0);   // the line, and what it does: 0 falls, 1 charges, 2 almost empty
    auto near = [&](uint32_t t) { while (k + 1 < P.size() && P[k + 1].ts <= t) k++; };
    for (int x = 0; x < gw; x++) {
      uint32_t t = t0 + (uint32_t)((uint64_t)(x + 1) * span / gw);
      near(t);
      if (P[k].ts > t || t - P[k].ts > BatLog::GAP_S + span / gw) continue;   // it was off then
      float v = P[k].pct;
      if (k + 1 < P.size() && P[k + 1].ts - P[k].ts <= BatLog::GAP_S) v += (float)(P[k + 1].pct - P[k].pct) * (t - P[k].ts) / (P[k + 1].ts - P[k].ts);
      if (v < low) low = (int)v;
      if (v > high) high = (int)v;
      yy[x] = gy + gh - (int)(gh * v / 100 + .5f);
      size_t back = k > 6 ? k - 6 : 0;   // going up over the last half hour = it charges
      kind[x] = P[k].pct > P[back].pct && P[k].ts - P[back].ts < 3600 * 2 ? 1 : v <= 15 ? 2 : 0;
    }
    uint16_t strong = mix(T.bg, T.ok, dark() ? .62f : .68f);
    for (int q = gy; q < gy + gh * 9 / 10; q++) {
      uint16_t c = mix(T.bg, strong, (gy + gh * .9f - q) / (gh * .9f));
      for (int x = 0; x < gw;) { if (yy[x] < 0 || yy[x] > q) { x++; continue; } int a = x; while (x < gw && yy[x] >= 0 && yy[x] <= q) x++; _c->fill(gx + a, q, x - a, 1, c); }
    }
    for (int v = 0; v <= 100; v += 25) for (int x = 0; x < gw; x += 4) _c->fill(gx + x, Y(v), 2, 1, T.ln);
    for (int x = 0; x < gw; x++) if (yy[x] >= 0) {
      int p0 = x && yy[x - 1] >= 0 ? yy[x - 1] : yy[x], a = std::min<int>(p0, yy[x]), z = std::max<int>(p0, yy[x]);
      _c->fill(gx + x, a - 1, 1, z - a + 3, kind[x] == 1 ? T.ok : kind[x] == 2 ? T.er : T.ink);
    }
    int cx = _graph_x < 0 ? -1 : _graph_x < gx ? 0 : _graph_x >= gx + gw ? gw - 1 : _graph_x - gx;
    if (cx >= 0) {                                  // what the finger points at takes the place of the two lines
      uint32_t t = t0 + (uint32_t)((uint64_t)(cx + 1) * span / gw);
      size_t best = 0; uint32_t d = 0xFFFFFFFF;
      for (size_t i = 0; i < P.size(); i++) { uint32_t q = P[i].ts > t ? P[i].ts - t : t - P[i].ts; if (q < d) { d = q; best = i; } }
      _c->fill(gx + cx, gy - 3, 1, gh + 3, T.ink);
      if (d <= BatLog::GAP_S + span / gw) {
        _c->round(gx + cx - 5, Y(P[best].pct) - 5, 11, 11, 5, T.bg); _c->round(gx + cx - 4, Y(P[best].pct) - 4, 9, 9, 4, T.ink);
        snprintf(b, sizeof(b), "%d%%, %s", P[best].pct, num("%.2f V", P[best].mv / 1000.).c_str());
        lines(when(P[best].ts, true), b, T.ink, T.ink);
      } else lines(L("тогава е бил изключен"), "", T.ink, T.ink);
      volts.clear(); fills.clear(); lasts.clear(); said = true;
    } else if (high >= 0 && fills.empty()) { snprintf(b, sizeof(b), L("между %d%% и %d%%"), low, high); range = b; Canvas::Size z(0); if (Canvas::textW(F14, b) > lw) range = std::to_string(low) + "-" + std::to_string(high) + "%"; }
    hit(gx - 10, gy - 8, gw + 20, gh + 16, A_GRAPH, 0, L("Графика"));
  }
  if (!said && !volts.empty()) {
    int x = _c->text(F14, lx, ly, volts.c_str(), T.mu, lw);
    if (!lasts.empty()) _c->text(F14B, x + 5, ly, lasts.c_str(), T.ink, lx + lw - x - 5);
    _c->text(F14, lx, ly + 18, fills.empty() ? range.c_str() : fills.c_str(), fills.empty() ? T.mu : T.ok, lw);
  }
}

void App::telemetry(const ConvKey& k, int mv, int temp10, int hum) {
  std::string s;
  char b[24];
  if (mv) s = num("%.2f V", mv / 1000.);
  if (temp10 != -32768) s += (s.empty() ? "" : ", ") + num("%.0f°", temp10 / 10.);
  if (hum >= 0 && !tall()) { snprintf(b, sizeof(b), "%s%d%%", s.empty() ? "" : ", ", hum); s += b; }
  _tel_of = k; _tel = s.empty() ? L("няма отговор") : s; _dirty = true;
}

}  // namespace l2

