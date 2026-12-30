// SPDX-License-Identifier: GPL-3.0-only
// My repeaters on one screen: each is asked to tell by itself when something changes (REQ_TYPE_SUBSCRIBE of our repeater firmware),
// others are asked for their state every half an hour. And the diagnosis of a repeater, in words.
#include "Menu.h"
#include <algorithm>
#include <math.h>
#include <string.h>

namespace l2 {

static constexpr uint32_t BD_FIRST_MS = 20000, BD_POLL_MS = 1800000, BD_GAP_MS = 8000;
static constexpr uint32_t BD_AGAIN_MS[] = {120000, 300000, 900000, 1800000};
static constexpr int BD_LOW = 3500, BD_FINE = 3600, BD_LOST = 3;

int App::boardAt(const ConvKey& k) const { for (int i = 0; i < 6; i++) if (k.kind && set.board[i] == k) return i; return -1; }
bool App::boardPut(const ConvKey& k, bool on) {
  int i = boardAt(k);
  if (on && i < 0) { for (i = 0; i < 6 && set.board[i].kind; i++) {} if (i == 6) { toast(L("Най-много 6 рипитъра")); return false; } set.board[i] = k; _bd[i] = Watched(); _bd[i].next = _ms; }
  else if (!on && i >= 0) { if (_bd_wait == i) { _bd_wait = -1; _rw = RW_NONE; } set.board[i] = ConvKey{}; _bd[i] = Watched(); }
  _h.saveSettings(set); return true;
}
std::string App::personName(const ConvKey& k) const {
  for (auto& p : _ppl) if (p.key == k) return p.name;
  std::string s = _h.contactName(k);
  return s.empty() ? std::string("?") : s;
}
// one step for one of them at a time, and never while a repeater is being managed or updated
void App::boardTick(uint32_t ms) {
  if (ms < BD_FIRST_MS || _bd_wait >= 0 || _rw != RW_NONE || _dg_on || _rload || _cfg_on || (int32_t)(ms - _bd_gap) < 0 || _h.upRun().runs() || _h.upRun().onSide() || _tk != TK_IDLE || !_h.txOn()) return;
  if (_on && (_scr == S_REP || (_scr >= S_REP_SET && _scr <= S_REP_NEAR) || (_scr >= S_UP && _scr <= S_UP_CFG) || _scr == S_DIAG)) return;
  for (int i = 0; i < 6; i++) {
    Watched& b = _bd[i]; const ConvKey& k = set.board[i];
    if (!k.kind || (int32_t)(ms - b.next) < 0) continue;
    if (!_h.repKnown(k)) { b.no_pw = true; b.next = ms + 60000; continue; }
    b.no_pw = false; _bd_gap = ms + BD_GAP_MS;
    const char* why; RepWait w;
    if (b.step == 0) { why = _h.repLogin(k, nullptr); w = RW_LOGIN; }
    else if (b.step == 1) { why = _h.repSubscribe(k); w = RW_SUBSCRIBE; }
    else { why = _h.repStatus(k); w = RW_STATUS; }
    if (why) { b.next = ms + 60000; return; }
    _bd_wait = i; _rw = w; _rw_at = stamp();
    return;
  }
}
// the answer to one of these steps; null = none came
void App::boardAnswer(RepWait what, bool ok, const RepStats* st, uint32_t secs) {
  int i = _bd_wait; _bd_wait = -1; _dirty = true;
  Watched& b = _bd[i]; _bd_gap = _ms + 1500;
  if (what == RW_LOGIN) {
    if (ok) { b.step = b.plain ? 2 : 1; b.next = _ms; boardHeard(i); } else boardMissed(i);
  } else if (what == RW_SUBSCRIBE) {               // an older firmware does not answer: then it is asked for its state now and then
    b.deaf = ok ? 0 : b.deaf + 1; b.plain = ok ? !secs : b.deaf >= BD_LOST; b.step = 2; b.next = _ms;
    b.renew = _ms + (ok ? std::min<uint32_t>(secs, 3600) * 800 : BD_AGAIN_MS[0]);      // one answer may get lost
    if (ok) boardHeard(i);
  } else {
    if (st) { boardHeard(i); b.noise = st->noise; b.up_s = st->up_s; boardVolts(i, st->mv); b.step = b.plain ? 2 : 1; b.next = b.plain ? _ms + BD_POLL_MS : b.renew; }
    else { b.plain = false; b.deaf = 0; boardMissed(i); }
  }
}
void App::boardHeard(int i) {
  Watched& b = _bd[i]; b.at = stamp(); b.fails = 0;
  if (b.lost) { b.lost = false; boardSay(i, L("пак отговаря"), 1); }
}
void App::boardMissed(int i) {
  Watched& b = _bd[i]; b.step = 0; b.next = _ms + BD_AGAIN_MS[std::min<int>(b.fails, 3)]; b.fails++;
  if (b.fails == BD_LOST && !b.lost) { b.lost = true; boardSay(i, L("не отговаря"), 2); }
}
void App::boardVolts(int i, int mv) {
  Watched& b = _bd[i]; if (!mv) return;
  b.mv = mv;
  if (!b.low && mv < BD_LOW) { b.low = true; boardSay(i, (std::string(L("слаба батерия, ")) + num("%.2f V", mv / 1000.)).c_str(), 2); }
  else if (b.low && mv > BD_FINE) b.low = false;
}
void App::boardSay(int i, const char* what, int sound) {
  toast((personName(set.board[i]) + ": " + what).c_str());
  if (!quietNow()) { if (sound == 2) wake(); beep(sound); }
}
// it told something by itself
void App::boardPushed(uint32_t ms, const ConvKey& k, int mv, int temp10) {
  _ms = ms; int i = boardAt(k); if (i < 0) return;
  boardHeard(i); if (temp10 != -32768) { _bd[i].temp10 = temp10; _bd[i].warm = true; } boardVolts(i, mv); _dirty = true;
}
void App::subscribed(uint32_t ms, bool ok, uint32_t secs) {
  _ms = ms; if (_rw != RW_SUBSCRIBE) return;
  _rw = RW_NONE; if (_bd_wait >= 0) boardAnswer(RW_SUBSCRIBE, ok, nullptr, secs);
}

void App::dBoard() {
  int top = header(L("Моите рипитъри"), nullptr); std::vector<Row> l; static std::string n[6]; char b[32]; int count = 0;   // the names stay: what can be pressed points to them
  for (int i = 0; i < 6; i++) if (set.board[i].kind) {
    const Watched& q = _bd[i]; std::string v; n[i] = personName(set.board[i]); count++;
    if (q.no_pw) v = L("няма парола");
    else if (!q.at) v = q.lost ? L("не отговаря") : L("питам го");
    else if (q.lost) v = L("мълчи от ") + span((_ms - q.at) / 1000);
    else {
      if (q.mv) v = num("%.2f V", q.mv / 1000.);
      if (q.warm) v += (v.empty() ? "" : ", ") + num("%.0f°", q.temp10 / 10.);
      if (q.noise && !tall()) { snprintf(b, sizeof(b), "%s%d dBm", v.empty() ? "" : ", ", q.noise); v += b; }
      v += (v.empty() ? "" : ", ") + span((_ms - q.at) / 1000);
    }
    l.push_back({q.low || q.lost ? IC_WARN : IC_TOWER, n[i].c_str(), v, A_BOARD, i, q.low || q.lost});
  }
  l.push_back({IC_PLUS, L("Добави рипитър"), "", A_BOARD, 100, false});
  l.push_back({IC_GEAR, L("Управление на рипитъри"), "", A_BOARD, 101, false});
  rows(top, l);
  if (!count) { int y = top + 100, sk; for (const char* s = L("Те сами казват батерията и температурата си. Ако някой замлъкне или батерията му падне, ще те предупредя."); *s;) { int k = wrapLine(F15, s, _c->w() - 24, &sk); _c->text(F15, 12, y, std::string(s, k).c_str(), T.mu); s += k + sk; y += 20; } }
}

// ---------------------------------------------------------------- the diagnosis

static const char* word(const std::string& all, const char* key, std::string& out) {   // the value after " key="
  std::string k = std::string(" ") + key + "="; size_t i = all.find(k);
  if (i == std::string::npos) return nullptr;
  i += k.size(); size_t e = all.find(' ', i); out = all.substr(i, e == std::string::npos ? e : e - i);
  return out.c_str();
}
void App::diagOpen() { if (!(_dg_of == _rk)) { _dg_of = _rk; _dg_text.clear(); _dg_on = false; _dg_note = ""; _dg_pct = 0; } go(S_DIAG); }
void App::diagStart(bool full) {
  if (!repSend(full ? "diagnose start full confirm" : "diagnose start quick", RJ_DIAG)) return;
  _dg_text.clear(); _dg_on = true; _dg_page = 0; _dg_pct = 0; _dg_miss = 0; _dg_note = ""; _dg_next = _ms + 20000;
}
void App::diagTick(uint32_t ms) {
  if (!_dg_on || _rw != RW_NONE || (int32_t)(ms - _dg_next) < 0 || !(_dg_of == _rk)) return;
  _dg_next = ms + 20000;
  if (_h.upRun().onSide()) return;
  repSend(_dg_page ? "diagnose result " + std::to_string(_dg_page) : std::string("diagnose"), RJ_DIAG);
}
void App::diagAnswer(const char* text) {
  if (!_dg_on) return;
  if (!text) { if (++_dg_miss >= 4) { _dg_on = false; _dg_note = "Няма отговор"; } else _dg_next = _ms + 5000; return; }
  _dg_miss = 0; int page, of; std::string s = text;
  if (!strncmp(text, "OK", 2)) return;                                   // it began
  if (!strncmp(text, "run", 3)) { size_t p = s.rfind(' '); _dg_pct = p == std::string::npos ? 0 : atoi(text + p + 1); return; }
  if (!strncmp(text, "done", 4)) { _dg_page = 1; _dg_next = _ms; return; }
  if (sscanf(text, "d%d/%d|", &page, &of) == 2 && page == _dg_page) {
    size_t p = s.find('|'); _dg_text += " " + s.substr(p + 1);
    if (page >= of || page >= 9) { _dg_on = false; _dg_page = 0; beep(1); wake(); } else { _dg_page++; _dg_next = _ms; }
    return;
  }
  _dg_on = false; _dg_note = strstr(text, "running") ? "Вече върви друга проверка, опитай след малко" : strstr(text, "not now") ? "Сега не може: върви обновяване" : "Този рипитър не го може: трябва му новият ни firmware";
}
// what was measured, in words; the first are the bad news
void App::diagWords(std::vector<Row>& l) {
  std::string v, f; const std::string& t = _dg_text; char b[64];
  bool flags = word(t, "w", f); f = "," + f + ","; int bad = 0;
  static const struct { const char *k, *t; } W[] = {{",power,", "Захранването поддава, виж кабела и батерията"}, {",batt,", "Батерията е слаба"}, {",tx,", "Предавателят дава грешки"}, {",antenna,", "Чува слабо: виж антената и кабела"}, {",txlink,", "Другите го чуват по-слабо, отколкото той тях"}, {",noise,", "Има силен шум наоколо"},
    {",clock,", "Часовникът му не е сверен"}, {",i2c,", "Датчиците не отговарят"}, {",qspi,", "Външната памет не отговаря"}, {",agc,", "По-добре е с опресняване на приемника"}, {",rxgain,", "По-добре е с усилване на приемника"}};
  if (flags) for (auto& w : W) if (f.find(w.k) != std::string::npos) { l.push_back({IC_WARN, L(w.t), "", A_NONE, 0, true}); bad++; }
  if (!bad) l.push_back({IC_CHECK, L("Всичко изглежда наред"), "", A_NONE, 0, false});
  if (word(t, "bm", v)) l.push_back({IC_CELL, L("Батерия"), num("%.2f V", atoi(v.c_str()) / 1000.), A_NONE, 0, false});
  if (word(t, "sag", v)) { snprintf(b, sizeof(b), "%d mV", atoi(v.c_str())); l.push_back({-1, L("Спад при предаване"), b, A_NONE, 0, atoi(v.c_str()) > 300}); }
  if (word(t, "nfa", v)) { snprintf(b, sizeof(b), "%d dBm", atoi(v.c_str())); l.push_back({-1, L("Шум"), b, A_NONE, 0, atoi(v.c_str()) > -95}); }
  if (word(t, "nb", v)) l.push_back({IC_TOWER, L("Чува рипитъри"), v, A_NONE, 0, atoi(v.c_str()) < 2});
  if (word(t, "sb", v)) { int d = (int)lroundf(atoi(v.c_str()) / 4.f); snprintf(b, sizeof(b), "%s%d dB", plus(d), d); l.push_back({-1, L("Най-добрият"), b, A_NONE, 0, false}); }
  if (word(t, "rx", v)) { std::string e; word(t, "ce", e); snprintf(b, sizeof(b), L("%d, сгрешени %d"), atoi(v.c_str()), atoi(e.c_str())); l.push_back({-1, L("Пакети за минута"), b, A_NONE, 0, false}); }
  if (word(t, "txp", v)) l.push_back({-1, L("Мощност"), v + " dBm", A_NONE, 0, false});
  if (word(t, "up", v)) l.push_back({-1, L("Работи от"), span(atoi(v.c_str())), A_NONE, 0, false});
}
void App::dDiag() {
  int w = _c->w(), H = _c->h(), top = header(L("Диагноза"), personName(_rk).c_str()), y = top + 10, sk;
  if (_rw != RW_NONE) _anim = true;
  auto say = [&](const char* s, const Font& f, uint16_t c, int step) { while (*s) { int n = wrapLine(f, s, w - 24, &sk); _c->text(f, 12, y, std::string(s, n).c_str(), c); s += n + sk; y += step; } };
  if (!_dg_on && !_dg_text.empty()) { std::vector<Row> l; diagWords(l); l.push_back({IC_ROT, L("Провери пак"), "", A_DIAG, 0, false}); rows(top, l); return; }
  _scroll_max = 0;
  if (_dg_on) {
    char b[64]; snprintf(b, sizeof(b), _dg_page ? L("Чета резултата") : L("Измерва се: %d%%"), _dg_pct);
    say(b, F19B, T.ink, 26); bar(y + 4, _dg_page ? 1000 : _dg_pct * 10); y += 22;
    say(L("Рипитърът работи нормално през това време. Може да излезеш оттук, резултатът ще те чака."), F15, T.mu, 20);
    button(12, H - 58, w - 24, 50, L("Спри"), A_DIAG, 2, false, F17B); return;
  }
  if (_dg_note[0]) { say(L(_dg_note), F16B, T.er, 21); y += 4; }
  if (!_dg_note[0] || tall()) say(L("Рипитърът сам измерва батерията, шума, предавателя и съседите си и казва какво не е наред."), F15, T.ink, 20);
  button(12, H - 108, w - 24, 48, L("Бърза, около 2 минути"), A_DIAG, 0, true, F17B);
  button(12, H - 54, w - 24, 46, L("Пълна, около 15 минути"), A_DIAG, 1, false, F16B);
}
bool App::boardAct(Act a, int arg) {
  if (a == A_DIAG) {
    if (arg == 2) { _dg_on = false; if (_rw == RW_NONE) repSend("diagnose stop", RJ_DO); }
    else diagStart(arg == 1);
    return true;
  }
  if (a != A_BOARD) return false;
  if (arg == 101) go(S_REPS);
  else if (arg == 100) { go(S_REPS); _bd_pick = true; }
  else if (arg < 6 && set.board[arg].kind) repOpen(set.board[arg], S_BOARD);
  return true;
}

}  // namespace l2
