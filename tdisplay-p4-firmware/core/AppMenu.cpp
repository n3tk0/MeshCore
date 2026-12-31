// SPDX-License-Identifier: GPL-3.0-only
// The menu: four things of one's own choice on top, four groups below; what stands in the bottom bar; and the regions.
#include "Menu.h"
#include <algorithm>
#include <string.h>

namespace l2 {

const Fn FNS[FN_COUNT] = {
  {"Чатове", "Чатове", IC_CHAT, S_CHATS}, {"Хора", "Хора", IC_PEOPLE, S_PEOPLE}, {"Карта", "Карта", IC_MAP, S_MAP},
  {"Групата на картата", "Група", IC_PEOPLE, S_TEAM}, {"Сподели къде съм", "Сподели", IC_GPS, S_SHARE}, {"„Прибрах се“", "Прибрах се", IC_HOME, S_BACKHOME}, {"SOS", "SOS", IC_WARN, S_SOS},
  {"Моите рипитъри", "Рипитъри", IC_TOWER, S_BOARD}, {"Кой ме чува", "Чуват ме", IC_RANGE, S_NEAR}, {"Ефир", "Ефир", IC_AIR, S_AIR}, {"Покритие", "Покритие", IC_COVER, S_COVER}, {"Място за монтаж", "Монтаж", IC_PEAK, S_MOUNT},
  {"Говори", "Говори", IC_MIC, S_TALK}, {"Фенерче", "Фенерче", IC_TORCH, S_TORCH}, {"Батерия", "Батерия", IC_CELL, S_BATTERY}, {"Моят QR код", "QR код", IC_QR, S_QR}, {"Пътища и места", "Пътища", IC_TRAIL, S_TRACKS}, {"Проверка", "Проверка", IC_CHECK, S_TEST},
  {"Управление на рипитъри", "Админ", IC_GEAR, S_REPS}, {"Карти", "Карти", IC_LAYERS, S_MAPS}, {"Файлове през браузър", "Файлове", IC_WIFI, S_WEB}, {"microSD като USB диск", "USB диск", IC_USB, S_USB}, {"Копие на microSD", "Копие", IC_SHIELD, S_COPY},
  {"Сривове", "Сривове", IC_WARN, S_CRASH}, {"Форматирай microSD", "Формат", IC_BKSP, S_ASK}, {"Изтрий устройството", "Изтриване", IC_BKSP, S_ERASE}};

static const char* const MENUS[] = {"Група и безопасност", "Мрежа", "Инструменти"};
static const uint8_t IN_MENU[3][14] = {
  {FN_TEAM, FN_SHARE, FN_BACK, FN_SOS, FN_COUNT},
  {FN_BOARD, FN_NEAR, FN_AIR, FN_COVER, FN_MOUNT, FN_REPS, FN_COUNT},
  {FN_TALK, FN_TORCH, FN_BATTERY, FN_QR, FN_TRACKS, FN_MAPS, FN_WEB, FN_USB, FN_COPY, FN_TEST, FN_CRASH, FN_FORMAT, FN_ERASE, FN_COUNT}};

// ready arrangements; what fits none of them is one's own
struct Layout { const char* t; uint8_t tabs[3], favs[4]; };
static const Layout LAYOUTS[] = {
  {"Планина", {FN_MAP, FN_CHATS, FN_TEAM}, {FN_BACK, FN_SOS, FN_TRACKS, FN_TORCH}},
  {"Рипитъри", {FN_BOARD, FN_CHATS, FN_MAP}, {FN_NEAR, FN_AIR, FN_COVER, FN_MOUNT}},
  {"Просто", {FN_CHATS, FN_PEOPLE, FN_MAP}, {FN_TALK, FN_BATTERY, FN_TORCH, FN_SHARE}}};
static constexpr int N_LAYOUTS = 3;
static int layout(const Settings& s) {
  for (int i = 0; i < N_LAYOUTS; i++) if (!memcmp(s.tabs, LAYOUTS[i].tabs, 3) && !memcmp(s.favs, LAYOUTS[i].favs, 4)) return i;
  return -1;
}

const char* App::fnName(int f, bool brief) const { return f < 0 || f >= FN_COUNT ? "" : L(brief ? FNS[f].brief : FNS[f].t); }
// what is going on there now
std::string App::fnSays(int f) {
  char b[24];
  switch (f) {
    case FN_SHARE: return set.share_until ? L("пращам") : "";
    case FN_BACK: return set.back_state == 2 ? L("закъсняваш") : set.back_state == 1 ? when(set.back_at, false) : "";
    case FN_SOS: return set.sos ? L("изпраща се") : "";
    case FN_TEAM: return set.team_on ? L("включена") : "";
    case FN_TALK: return _voice ? L("включен") : "";
    case FN_BATTERY: { int p = _h.battery(); if (p < 0) return ""; snprintf(b, sizeof(b), "%d%%", p); return b; }
    case FN_TRACKS: return _rec ? L("записвам") : "";
    default: return "";
  }
}

void App::openFn(int f) {
  if (f < 0 || f >= FN_COUNT) return;
  Screen from = _scr <= S_MORE || _scr == S_MENU ? _scr : _fn_back;
  switch (f) {
    case FN_CHATS: case FN_PEOPLE: case FN_MAP: act(A_GO, FNS[f].scr); return;
    case FN_NEAR: act(A_SEARCH, 0); break;
    case FN_SOS: if (_scr == S_MENU) go(S_SOS); else sosAsk(); break;       // a button of one's own calls for help at once; the row in the menu only opens the screen
    case FN_FORMAT: doIt(D_FORMAT); return;
    case FN_TALK: talkOpen(from); return;
    case FN_QR: openQr(ConvKey{}, from); break;
    case FN_WEB: doIt(D_WEB); break;
    case FN_USB: doIt(D_USB); return;
    default: go(FNS[f].scr);
  }
  if (_scr == FNS[f].scr && _scr != from) { _fn_back = from; _fn_scr = _scr; }
}

bool App::menuAct(Act a, int arg) {
  switch (a) {
    case A_FN: openFn(arg); return true;
    case A_MENU: if (arg == 3) go(S_SETTINGS); else { _menu = arg; go(S_MENU); } return true;
    case A_LAYOUT: {
      if (arg) { _place = arg - 1; go(S_PICKFN); return true; }
      const Layout& n = LAYOUTS[(layout(set) + 1) % N_LAYOUTS];
      memcpy(set.tabs, n.tabs, 3); memcpy(set.favs, n.favs, 4); _h.saveSettings(set); return true;
    }
    case A_PICKFN: {   // what stands somewhere else already changes places with it
      uint8_t* p = _place < 3 ? set.tabs : set.favs; int n = _place < 3 ? 3 : 4, at = _place < 3 ? _place : _place - 3;
      for (int i = 0; i < n; i++) if (p[i] == arg) p[i] = p[at];
      p[at] = arg; _h.saveSettings(set); go(S_LAYOUT); return true;
    }
    case A_REGION: if (arg < 0) { startEdit(E_REGION, "", S_REGION); return true; }
      setRegion(arg == 100 ? "" : arg == 101 ? nullptr : set.regions[arg & 3]); return true;
    default: return false;
  }
}

void App::dMore() {
  int w = _c->w(), top = strip(), bot = _c->h() - (set.nav ? 42 : 48), y = top + 4;
  int cols = tall() ? 2 : 4, th = tall() ? 40 : 58, cw = (w - 8) / cols, fh = th * 4 / cols + 8, gc = tall() ? 1 : 2, gh = (bot - top - fh) / (4 / gc);
  if (gh < 36) { gc = 1; gh = 44; }               // large letters: one below the other, and the list moves
  scrollArea(top, bot, fh + gh * (4 / gc)); if (_scroll_max) _c->clip(0, top, w - 4, bot - top); y -= _scroll;
  auto tap = [&](int x, int y, int w, int h, Act a, int arg, const char* t) { int u = std::max(y, top), z = std::min(y + h, bot); if (z - u > 12) hit(x, u, w, z - u, a, arg, t); };
  for (int i = 0; i < 4; i++) {
    int f = set.favs[i] < FN_COUNT ? set.favs[i] : i, x = 4 + i % cols * cw, yy = y + i / cols * th; bool on = pressed(A_FN, f), hot = f == FN_SOS;
    _c->round(x + 2, yy + 2, cw - 4, th - 4, 8, on ? T.ink : T.sf);
    uint16_t ic = on ? T.bg : hot ? T.er : T.ac, tc = on ? T.bg : T.ink; const char* t = fnName(f, true);
    if (tall()) { _c->icon(FNS[f].i, x + 9, yy + 9, 22, ic); _c->textFit(F14B, F13, x + 36, yy + 11, t, tc, cw - 40); }
    else { _c->icon(FNS[f].i, x + cw / 2 - 11, yy + 9, 22, ic); _c->textC(F13, x + cw / 2, yy + 34, t, tc); }
    tap(x, yy, cw, th, A_FN, f, t);
  }
  y += th * 4 / cols + 4;
  static const Icon IC[] = {IC_SHIELD, IC_TOWER, IC_TOOLS, IC_GEAR};
  for (int i = 0; i < 4; i++) {
    int gw = w / gc, x = i % gc * gw, yy = y + i / gc * gh; const char* t = L(i < 3 ? MENUS[i] : "Настройки");
    if (pressed(A_MENU, i)) _c->fill(x, yy, gw, gh, T.me);
    _c->fill(x, yy, gw, 1, T.ln); if (gc > 1 && !(i & 1)) _c->fill(x + gw - 1, yy, 1, gh, T.ln);
    _c->icon(IC[i], x + 11, yy + (gh - 22) / 2, 22, i == 0 && set.sos ? T.er : T.ac);
    int sk, n = wrapLine(F16B, t, gw - 48, &sk);
    if (!t[n]) _c->text(F16B, x + 42, yy + (gh - F16B.height) / 2, t, T.ink, gw - 46);
    else { _c->text(F16B, x + 42, yy + gh / 2 - 20, std::string(t, n).c_str(), T.ink); _c->text(F16B, x + 42, yy + gh / 2, t + n + sk, T.ink, gw - 46); }
    tap(x, yy, gw, gh, A_MENU, i, t);
  }
  _c->noClip();
}
void App::dMenu() {
  int top = header(L(MENUS[_menu % 3]), nullptr);
  std::vector<Row> l;
  for (const uint8_t* p = IN_MENU[_menu % 3]; *p != FN_COUNT; p++) l.push_back({FNS[*p].i, fnName(*p, false), fnSays(*p), A_FN, *p, *p == FN_SOS || *p == FN_FORMAT || *p == FN_ERASE || (*p == FN_BACK && set.back_state == 2), false});
  rows(top, l);
}

void App::dLayout() {
  int top = header(L("Меню и долна лента"), nullptr), k = layout(set);
  std::vector<Row> l; static const char* const TB[] = {"Втори бутон", "Трети бутон", "Четвърти бутон"}; static const char* const FV[] = {"Любим 1", "Любим 2", "Любим 3", "Любим 4"};
  l.push_back({IC_LAYERS, L("Подредба"), k < 0 ? L("своя") : L(LAYOUTS[k].t), A_LAYOUT, 0, false});
  for (int i = 0; i < 3; i++) l.push_back({FNS[set.tabs[i]].i, L(TB[i]), fnName(set.tabs[i], true), A_LAYOUT, i + 1, false});
  for (int i = 0; i < 4; i++) l.push_back({FNS[set.favs[i]].i, L(FV[i]), fnName(set.favs[i], true), A_LAYOUT, i + 4, false});
  rows(top, l);
}
void App::dPickFn() {
  int top = header(L(_place < 3 ? "Бутон в лентата" : "Любим в менюто"), nullptr), cur = _place < 3 ? set.tabs[_place] : set.favs[_place - 3];
  std::vector<Row> l;
  for (int f = 0; f < FN_COUNT; f++) {
    if (f == FN_FORMAT || f == FN_ERASE) continue;                // not one touch away
    bool main = f <= FN_MAP;                    // these three are screens of the bar; on top of the menu they are of use when they do not stand there
    if (_place >= 3 && main && std::find(set.tabs, set.tabs + 3, f) != set.tabs + 3) continue;
    l.push_back({FNS[f].i, fnName(f, false), f == cur ? L("сега") : "", A_PICKFN, f, false});
  }
  rows(top, l);
}

// ---------------------------------------------------------------- regions

const char* App::channelRegion(const ConvKey& ch) const {
  for (auto& s : set.scopes) if (s.ch.kind && s.ch == ch) return s.region;
  return nullptr;
}
std::string App::regionOf(const ConvKey& ch) const {
  const char* r = channelRegion(ch);
  return !r ? L("общия") : r[0] ? r : L("без");
}
void App::regionOpen(const ConvKey& ch) { _rg = ch; _rg_back = _scr; go(S_REGION); }
// null = the channel goes with the common one again
void App::setRegion(const char* name) {
  char r[25] = {0}; if (name) snprintf(r, sizeof(r), "%s", name);
  if (_rg.kind) {
    Scope* at = nullptr;
    for (auto& s : set.scopes) if (s.ch.kind && s.ch == _rg) at = &s;
    if (!name) { if (at) *at = Scope(); }
    else {
      if (!at) for (auto& s : set.scopes) if (!s.ch.kind) { at = &s; break; }
      if (!at) { toast(L("Най-много 8 канала")); go(S_REGION); return; }
      at->ch = _rg; memcpy(at->region, r, sizeof(r));
    }
  } else _h.setRegion(r);
  if (r[0]) {   // the last four stay to be chosen again
    int i = 0; while (i < 3 && strcmp(set.regions[i], r)) i++;
    memmove(set.regions[1], set.regions[0], i * sizeof(set.regions[0])); memcpy(set.regions[0], r, sizeof(r));
  }
  _h.saveSettings(set); toast(L("Записано")); go(S_REGION); _slide = 0;
}
void App::dRegion() {
  int w = _c->w(), i = _rg.kind ? _st.find(_rg) : -1, top = header(L("Регион"), i >= 0 ? _st.at(i).name : nullptr), bot = _c->h() - 46, y = bot + 6, sk;
  const char* now = _rg.kind ? channelRegion(_rg) : _h.region();
  std::vector<Row> l;
  auto put = [&](const char* t, bool on, int arg) { l.push_back({on ? IC_CHECK : IC_TOWER, t, on ? L("сега") : "", A_REGION, arg, false}); };
  if (_rg.kind) put(L("Общият"), !now, 101);
  put(L("Без регион"), now && !now[0], 100);
  bool listed = false;
  for (int k = 0; k < 4; k++) if (set.regions[k][0]) { bool on = now && !strcmp(now, set.regions[k]); listed |= on; put(set.regions[k], on, k); }
  if (now && now[0] && !listed) l.push_back({IC_CHECK, now, L("сега"), A_NONE, 0, false});
  l.push_back({IC_PLUS, L("Друг регион"), "", A_REGION, -1, false});
  rows(top, l, bot);
  _c->fill(0, bot, w, 46, T.sf);
  for (const char* s = L("Рипитърите препращат само регионите, които познават."); *s;) { int n = wrapLine(F14, s, w - 24, &sk); _c->text(F14, 12, y, std::string(s, n).c_str(), T.mu); s += n + sk; y += 18; }
}

}  // namespace l2
