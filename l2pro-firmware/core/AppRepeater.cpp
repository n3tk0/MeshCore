// SPDX-License-Identifier: GPL-3.0-only
// Managing a repeater from the device: log in, state, neighbours, its settings, commands.
#include "App.h"
#include <functional>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

// what can be set: the name of the command, what a number may be
struct Item { const char *t, *cmd; char kind; int low, high; const char* unit; };   // kind: t text, n number, b on/off, r radio, p password (never read), h here
static const Item ITEMS[] = {
  {"Име", "name", 't', 0, 0, ""}, {"Препраща", "repeat", 'b', 0, 0, ""}, {"Мощност", "tx", 'n', -9, 30, " dBm"}, {"Радио", "radio", 'r', 0, 0, ""}, {"Най-много скокове", "flood.max", 'n', 0, 64, ""},
  {"Обажда се близо", "advert.interval", 'n', 0, 240, " мин"}, {"Обажда се далеч", "flood.advert.interval", 'n', 0, 168, " ч"}, {"Описание", "owner.info", 't', 0, 0, ""},
  {"Място = моето", "lat", 'h', 0, 0, ""}, {"Парола за гости", "guest.password", 'p', 0, 0, ""}, {"Нова парола", "password", 'p', 0, 0, ""}};

bool App::repWait() { if (_rw != RW_NONE) toast(L("Още чакам отговор")); return _rw != RW_NONE; }

void App::repOpen(const ConvKey& k, Screen back) {
  boardDrop();
  if (!(k == _rk)) { _rin = _radm = _rst_ok = _rload = false; if (!_cfg_on) _us = US_NONE; _cfg_on = false; _rw = RW_NONE; _rlog.clear(); _rnear.clear(); for (int i = 0; i < REP_ITEMS; i++) { _rv[i].clear(); _rvs[i] = 0; } }
  _rk = k; _rk_back = back; _rtab = 0;
  if (_rin) { go(S_REP); if (!_rst_ok && _rw == RW_NONE && !_h.upRun().onSide() && !_h.repStatus(_rk)) { _rw = RW_STATUS; _rw_at = stamp(); } return; }
  if (_h.repKnown(k)) { go(S_REP); repLogin(nullptr); }
  else startEdit(E_REP_PW, "", back);
}
void App::repLogin(const char* pw) {
  boardDrop();
  if (repWait() || upBusy()) return;
  const char* why = _h.repLogin(_rk, pw);
  if (why) toast(L(why)); else { _rw = RW_LOGIN; _rw_at = stamp(); }
}
bool App::repSend(const std::string& cmd, RepJob j, int item) {
  boardDrop();
  if (repWait() || upBusy()) return false;
  const char* why = _h.repCommand(_rk, cmd.c_str());
  if (why) { toast(L(why)); return false; }
  _rw = RW_COMMAND; _rj = j; _ri = item; _rw_at = stamp(); _dirty = true;
  return true;
}
// the settings are read one after another while their screen is open
void App::repNext() {
  if (!_rload || _rw != RW_NONE || _scr != S_REP_SET) return;
  for (int i = 0; i < REP_ITEMS; i++) if (!_rvs[i] && ITEMS[i].kind != 'p' && ITEMS[i].kind != 'h') { if (!repSend(std::string("get ") + ITEMS[i].cmd, RJ_GET, i)) _rload = false; return; }
  _rload = false;
}
void App::repItem(int i) {
  const Item& t = ITEMS[i];
  if (_rw != RW_NONE) { repWait(); return; }
  _ri = i;
  if (t.kind == 'b') {
    bool on = _rv[i] == "on"; _rnew = on ? "off" : "on";
    ask(on ? L("Ако спре да препраща, мрежата през него прекъсва. Да го спра ли?") : L("Да започне ли да препраща?"), on ? L("Спри") : L("Пусни"), D_REP_SAVE);
  } else if (t.kind == 'h') {
    float a, o; char b[40];
    if (!_h.position(a, o)) { toast(L("Няма GPS място")); return; }
    snprintf(b, sizeof(b), "%.5f, %.5f", a, o); _rnew = b;
    ask(std::string(L("Рипитърът ще казва, че е тук: ")) + b, L("Запиши"), D_REP_SAVE);
  } else { startEdit(E_REP_SET, t.kind == 'p' ? "" : _rv[i].c_str(), S_REP_SET); _num = t.kind == 'n' || t.kind == 'r'; }
}

void App::repEdit(std::string& t, std::string& h) const {
  const Item& i = ITEMS[_ri];
  char b[48];
  t = L(i.t);
  if (i.kind == 'n') { snprintf(b, sizeof(b), L("От %d до %d"), i.low, i.high); h = b; }
  else h = i.kind == 'r' ? L("MHz,kHz,SF,CR") : i.kind == 'p' ? L("До 15 знака") : "";
}
// typed on the keyboard; false = not good, stay there
bool App::repSet(const std::string& s) {
  const Item& i = ITEMS[_ri];
  if (i.kind == 'n') { char* e; long v = strtol(s.c_str(), &e, 10); if (s.empty() || *e || v < i.low || v > i.high) { toast(L("Числото не става")); return false; } }
  if (s.empty()) return false;
  _rnew = s;
  go(S_REP_SET);
  if (i.kind == 'r') ask(L("С други настройки рипитърът вече не чува мрежата. Да ги запиша ли?"), L("Запиши"), D_REP_SAVE);
  else if (!strcmp(i.cmd, "password")) ask(std::string(L("Новата парола на рипитъра: ")) + s, L("Запиши"), D_REP_SAVE);
  else repSave();
  return true;
}
void App::repSave() {
  const Item& i = ITEMS[_ri];
  std::string v = i.kind == 'h' ? _rnew.substr(0, _rnew.find(',')) : _rnew;
  repSend((strcmp(i.cmd, "password") ? "set " : "") + std::string(i.cmd) + " " + v, RJ_SET, _ri);
}

void App::repAnswer(RepWait what, const char* text, const RepStats* st, bool admin) {
  if (what != _rw) return;
  _rw = RW_NONE; _dirty = true;
  if (_bd_wait >= 0) { boardAnswer(what, text != nullptr, st, 0); return; }
  if (what == RW_LOGIN) {
    if (!text) { toast(L("Парола или обхват?")); _rin = false; if (_scr == S_REP) go(_rk_back); return; }
    _rin = true; _radm = admin;
    if (_scr == S_REP && !_h.upRun().onSide()) { if (!_h.repStatus(_rk)) { _rw = RW_STATUS; _rw_at = stamp(); } }
    return;
  }
  if (what == RW_STATUS) { if (st) { _rst = *st; _rst_ok = true; } else toast(L("Няма отговор")); return; }
  std::string s = text ? text : "";
  switch (_rj) {
    case RJ_DIAG: diagAnswer(text); break;
    case RJ_KEEP: case RJ_PUT: cfgAnswer(text); break;
    case RJ_UP_ON: if (!text) toast(L("Няма отговор")); else if (s.compare(0, 2, "OK")) toast(s.c_str()); else if (_scr == S_UP) doIt(D_UP_LOOK); break;
    case RJ_CLI: _rlog.push_back(text ? s.empty() ? L("готово") : s : L("няма отговор")); if (_rlog.size() > 40) _rlog.erase(_rlog.begin(), _rlog.begin() + 2); break;
    case RJ_GET:
      _rvs[_ri] = text && !s.compare(0, 2, "> ") ? 1 : 2;
      if (_rvs[_ri] == 1) _rv[_ri] = s.substr(2);
      if (!text) { _rload = false; toast(L("Няма отговор")); }   // out of range: no use asking the rest
      break;
    case RJ_SET:
      if (!text) toast(L("Няма отговор, провери пак"));
      else if (!s.compare(0, 2, "OK") || !s.compare(0, 8, "password")) {
        if (ITEMS[_ri].kind == 'h' && _rnew[0] != '!') {   // the latitude is set, now the longitude
          size_t c = _rnew.find(", "); std::string lon = _rnew.substr(c + 2); _rnew = "!"; repSend("set lon " + lon, RJ_SET, _ri); return;
        }
        if (ITEMS[_ri].kind != 'p' && ITEMS[_ri].kind != 'h') { _rv[_ri] = _rnew; _rvs[_ri] = 1; }
        toast(ITEMS[_ri].kind == 'r' ? L("Записано, важи след рестарт") : L("Записано"));
        if (!strcmp(ITEMS[_ri].cmd, "password")) { _h.repForget(_rk); _rin = false; }   // the next login asks for the new one
      } else { _toast[0] = 0; toast(s.c_str()); }
      break;
    case RJ_NEAR: {
      _rnear.clear(); _rnear_at = stamp();
      for (size_t i = 0; text && i < s.size();) { size_t e = s.find('\n', i); if (e == std::string::npos) e = s.size(); if (e > i + 9 && s[i + 8] == ':') _rnear.push_back(s.substr(i, e - i)); i = e + 1; }
      if (!text) toast(L("Няма отговор"));
      break;
    }
    case RJ_DO: { toast(!text ? L("Няма отговор") : !s.compare(0, 2, "OK") || s.empty() ? L("Готово") : s.c_str()); break; }
  }
}

void App::dReps() {
  int top = header(L("Рипитъри"), nullptr);
  std::vector<Row> l;
  for (int i = 0; i < (int)_ppl.size(); i++) if (_ppl[i].type == 2 || _ppl[i].type == 3) l.push_back({_ppl[i].type == 2 ? IC_TOWER : IC_PEOPLE, _ppl[i].name, ago(_ppl[i].heard), A_REP, i, false, true});
  rows(top, l);
  if (l.empty()) { _c->textC(F16B, _c->w() / 2, top + 30, L("Още няма рипитъри"), T.ink); _c->textC(F14, _c->w() / 2, top + 54, L("Влизат тук, щом се обадят"), T.mu); }
}

// a request is out: a mark runs under the header
static void busy(Canvas& c, const Theme& t, uint32_t ms) { int w = c.w(), p = (ms / 4) % (w + 60) - 60; for (int x = p < 0 ? 0 : p; x < p + 60 && x < w; x += 4) c.fill(x, 42, 4, 2, t.ac); }

void App::dRep() {
  const char* name = "";
  for (auto& p : _ppl) if (p.key == _rk) name = p.name;
  int top = header(name, _rin ? _radm ? L("управление") : L("гост") : _rw == RW_LOGIN ? L("влизам") : L("не съм влязъл"));
  if (_rw != RW_NONE) { busy(*_c, T, _ms); _anim = true; }
  std::vector<Row> l;
  if (!_rin) { if (_rw != RW_LOGIN) l.push_back({IC_LOCK, L("Влез"), "", A_ROW, D_REP, false}); rows(top, l); return; }
  if (!_rtab && _rst_ok) {
    char b[64];
    l.push_back({IC_CELL, L("Батерия"), num("%.2f V", _rst.mv / 1000.), A_NONE, 0, _rst.mv && _rst.mv < 3500});
    l.push_back({-1, L("Работи от"), span(_rst.up_s), A_NONE, 0, false});
    snprintf(b, sizeof(b), "%s%%", num("%.1f", _rst.up_s ? _rst.air_s * 100. / _rst.up_s : 0).c_str()); l.push_back({-1, L("Предава"), b, A_NONE, 0, false});
    snprintf(b, sizeof(b), "%d dBm", _rst.noise); l.push_back({-1, L("Шум"), b, A_NONE, 0, false});
    snprintf(b, sizeof(b), "%d dBm, %s%d dB", _rst.rssi, plus(_rst.snr4 / 4), _rst.snr4 / 4); l.push_back({-1, L("Последен"), b, A_NONE, 0, false});
    snprintf(b, sizeof(b), "%u", (unsigned)_rst.received); l.push_back({-1, L("Чул"), b, A_NONE, 0, false});
    snprintf(b, sizeof(b), "%u", (unsigned)_rst.sent); l.push_back({-1, L("Пратил"), b, A_NONE, 0, false});
  }
  if (!_rtab) l.push_back({IC_ROT, L("Питай пак"), "", A_ROW, D_REP_STATUS, false});
  if (_rtab && _radm) {
    RepUpdate& u = _h.upRun(); char b[16]; snprintf(b, sizeof(b), "%d%%", u.total() ? (int)((uint64_t)u.sent() * 100 / u.total()) : 0);
    l.push_back({IC_FWD, L("Нова версия"), u.runs() ? b : _uget ? L("свалям") : "", A_ROW, D_UP, false});
    l.push_back({IC_DIAG, L("Диагноза"), _dg_on && _dg_of == _rk ? L("върви") : "", A_ROW, D_DIAG, false});
    l.push_back({IC_RANGE, L("Съседи"), "", A_ROW, D_REP_NEAR, false});
    l.push_back({IC_GEAR, L("Настройки му"), "", A_ROW, D_REP_SET, false});
    l.push_back({IC_TOWER, L("Да се обади"), "", A_ROW, D_REP_ADVERT, false});
    l.push_back({IC_CHECK, L("Свери часовника"), "", A_ROW, D_REP_CLOCK, false});
    l.push_back({IC_LIST, L("Команди"), "", A_ROW, D_REP_CLI, false});
    l.push_back({IC_ROT, L("Рестартирай"), "", A_ROW, D_REP_BOOT, true});
    std::string kept = cfgDate(); if (!kept.empty()) l.push_back({IC_SHIELD, L("Върни настройките"), kept, A_ROW, D_UP_BACK, false});
  }
  if (_rtab) l.push_back({IC_STAR, L("В моите рипитъри"), boardAt(_rk) >= 0 ? L("да") : L("не"), A_ROW, D_BOARD, false});
  if (_rtab) l.push_back({IC_LOCK, L("Забрави паролата"), "", A_ROW, D_REP_FORGET, true});
  const int w = _c->w(), H = _c->h(), bw = (w - 20) / 2; rows(top, l, H - 50); bottomBar(50);
  button(8, H - 44, bw, 38, L("Състояние"), A_REPTAB, 0, !_rtab); button(12 + bw, H - 44, bw, 38, L("Действия"), A_REPTAB, 1, _rtab);
}

void App::dRepSet() {
  int top = header(L("Настройки му"), nullptr);
  if (_rw != RW_NONE) { busy(*_c, T, _ms); _anim = true; }
  std::vector<Row> l;
  for (int i = 0; i < REP_ITEMS; i++) {
    const Item& t = ITEMS[i];
    std::string v = _rvs[i] == 1 ? t.kind == 'b' ? L(_rv[i] == "on" ? "да" : "не") : _rv[i] + (t.unit[0] ? L(t.unit) : "") : t.kind == 'p' || t.kind == 'h' ? "" : _rvs[i] == 2 ? L("няма") : "...";
    float mhz, khz; int sf, cr;
    if (t.kind == 'r' && _rvs[i] == 1 && sscanf(_rv[i].c_str(), "%f,%f,%d,%d", &mhz, &khz, &sf, &cr) == 4) { v = num("%.3f MHz", mhz) + ", SF" + std::to_string(sf); }
    bool can = t.kind == 'p' || t.kind == 'h' || _rvs[i] == 1;
    l.push_back({-1, L(t.t), v, can ? A_REP_ITEM : A_NONE, i, false});
  }
  rows(top, l);
}

void App::dRepCli() {
  int w = _c->w(), H = _c->h(), top = header(L("Команди"), nullptr), bot = H - 46, sk, y = 0;
  if (_rw != RW_NONE) { busy(*_c, T, _ms); _anim = true; }
  auto each = [&](const std::function<void(const std::string&, bool)>& f) { bool cmd = false; for (auto& s : _rlog) { cmd = !s.compare(0, 2, "$ "); const char* p = s.c_str() + (cmd ? 2 : 0); while (*p) { int n = wrapLine(cmd ? F14B : F14, p, w - 24, &sk); f(std::string(p, n), cmd); p += n + sk; } } };
  int total = 8; each([&](const std::string&, bool) { total += 18; });
  int was = _scroll_max;
  scrollArea(top, bot, total);
  if (_scroll == was) _scroll = _scroll_max;   // stays at the end
  _c->clip(0, top, w - 4, bot - top);
  y = top + 4 - _scroll;
  each([&](const std::string& s, bool cmd) { if (y > top - 18 && y < bot) _c->text(cmd ? F14B : F14, 12, y, s.c_str(), cmd ? T.ac : T.ink); y += 18; });
  _c->noClip();
  if (_rlog.empty()) { _c->textC(F14, w / 2, top + 30, "ver, neighbors", T.mu); _c->textC(F14, w / 2, top + 50, "get radio, set tx 20", T.mu); };
  _c->fill(0, bot, w, 46, pressed(A_EDIT, E_REP_CMD) ? T.me : T.sf); _c->text(F15, 14, bot + 13, L("Напиши команда"), T.mu);
  hit(0, bot, w, 46, A_EDIT, E_REP_CMD, L("Напиши команда"));
}

// "AABBCCDD:seconds:snr", one a line
void App::dRepNear() {
  int top = header(L("Съседи"), nullptr);
  if (_rw != RW_NONE) { busy(*_c, T, _ms); _anim = true; }
  std::vector<Row> l;
  std::vector<std::string> names(_rnear.size());
  for (size_t i = 0; i < _rnear.size(); i++) {
    unsigned id = 0; int secs = 0, snr = 0;
    if (sscanf(_rnear[i].c_str(), "%8x:%d:%d", &id, &secs, &snr) != 3) continue;
    char b[64];
    snprintf(b, sizeof(b), "%08X", id); names[i] = b;
    for (auto& p : _ppl) if (p.key.id[0] == id >> 24 && p.key.id[1] == (id >> 16 & 255) && p.key.id[2] == (id >> 8 & 255) && p.key.id[3] == (id & 255)) names[i] = p.name;
    int d = (int)lroundf(snr / 4.f);
    snprintf(b, sizeof(b), "%s%d dB, %s", plus(d), d, span(secs).c_str());
    l.push_back({-1, names[i].c_str(), b, A_NONE, 0, false});
  }
  rows(top, l);
  if (l.empty()) _c->textC(F15, _c->w() / 2, top + 34, _rw != RW_NONE ? L("Питам го") : L("Не е чул никого"), T.mu);
}

}  // namespace l2
