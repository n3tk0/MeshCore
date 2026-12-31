// SPDX-License-Identifier: GPL-3.0-only
// Message details, own ready answers, the hidden list, the range test and the air.
#include "App.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace l2 {

static constexpr uint32_t EVERY[] = {5000, 15000, 60000}, SCAN_MS = 40, SCAN_RUN = 120000, LEVEL_MS = 300;
static constexpr float FREQ_STEP = 0.1f;

static int clampDb(int v) { return v < -127 ? -127 : v > -1 ? -1 : v; }
static int db(int snr4) { return (snr4 + (snr4 >= 0 ? 2 : -2)) / 4; }

std::string App::since(uint32_t at) const { const uint32_t s = (_ms - at) / 1000; return s < 60 ? L("сега") : span(s); }
std::string App::span(uint32_t s) const {
  char b[40];
  if (s < 60) snprintf(b, sizeof(b), L("%d сек"), (int)s);
  else if (s < 3600) snprintf(b, sizeof(b), L("%d мин"), (int)(s / 60));
  else if (s < 86400) snprintf(b, sizeof(b), L("%d ч %d мин"), (int)(s / 3600), (int)(s / 60 % 60));
  else snprintf(b, sizeof(b), L("%d д %d ч"), (int)(s / 86400), (int)(s / 3600 % 24));
  return b;
}

// ---------------------------------------------------------------- one message

void App::dMsg() {
  int w = _c->w(), top = header(L("Съобщение"), nullptr), i = _st.find(_conv), sk;
  const Msg* m = nullptr;
  if (i >= 0) for (auto& x : _st.open(i)) if (x.id == _msg) m = &x;
  std::vector<Row> l;
  if (!m) { rows(top, l); return; }
  const char* t = m->text.c_str(); const char* p = !m->out && byName(_conv) ? strstr(t, ": ") : nullptr;
  bool named = p && p - t < 33;
  std::string who = m->out ? L("Аз") : named ? std::string(t, p - t) : _st.at(i).name;
  // the text in small letters: at most half the screen
  int y = top + 6, lines = tall() ? 6 : 3;
  _c->text(F14B, 12, y, who.c_str(), m->out ? T.ink : T.ac, w - 24); y += 20;
  for (const char* s = named ? p + 2 : t; *s && lines; lines--) {
    int n = wrapLine(F15, s, w - 24, &sk);
    if (lines == 1 && s[n + sk]) _c->text(F15, 12, y, s, T.ink, w - 24); else _c->text(F15, 12, y, std::string(s, n).c_str(), T.ink);
    s += n + sk; y += 20;
  }
  y += 5; _c->hline(y - 1, T.ln);
  char b[96];
  if (!m->out && _h.canSend(_conv)) {                      // a sign as an answer; ready() leaves three seconds to change one's mind
    static const uint8_t R[] = {0, 16, 3, 1, 12, 5}; int cw = (w - 16 - 5 * 4) / 6;
    for (int i = 0; i < 6; i++) { int x = 8 + i * (cw + 4); bool on = pressed(A_REACT, R[i]); _c->round(x, y + 4, cw, 38, 6, on ? T.ink : T.me); _c->textC(F18, x + cw / 2, y + 12, EMOJI_TEXT[R[i]], T.ink); hit(x - 2, y, cw + 4, 46, A_REACT, R[i], EMOJI_TEXT[R[i]]); }
    y += 47; _c->hline(y - 1, T.ln);
  }
  if (m->ts) l.push_back({-1, L("Кога"), when(m->ts, true), A_NONE, 0, false});
  if (!m->out) {
    if (m->hops == 0xFF) snprintf(b, sizeof(b), "%s", L("по познат път"));
    else snprintf(b, sizeof(b), m->hops == 0 ? L("направо") : m->hops == 1 ? L("1 рипитър") : L("%d рипитъра"), m->hops);
    l.push_back({-1, L("Път"), b, A_NONE, 0, false});
    snprintf(b, sizeof(b), "%s%d dB", plus(db(m->snr4)), db(m->snr4)); l.push_back({-1, L("Сигнал"), b, A_NONE, 0, false});
  } else {
    int by = _conv.kind == 'c' ? _h.heardBy(m->id) : 0;
    if (by) snprintf(b, sizeof(b), by == 1 ? L("чуто от %d рипитър") : L("чуто от %d рипитъра"), by); else snprintf(b, sizeof(b), "%s", L(m->state == ST_DELIVERED ? "получено" : m->state == ST_FAILED ? "не стигна" : m->state == ST_SENDING ? "изпраща се" : "изпратено"));
    l.push_back({-1, L("Състояние"), b, A_NONE, 0, false});
  }
  double a, o; if (findCoords(t, a, o)) l.push_back({IC_MAP, L("Виж на картата"), "", A_ROW, D_MSG_MAP, false});
  if (named) l.push_back({IC_CHAT, L("Отговори му"), "", A_ROW, D_MSG_REPLY, false});
  if (!m->out && _h.canSend(_conv)) l.push_back({IC_REPLY, L("Отговори с цитат"), "", A_ROW, D_QUOTE, false});
  if (m->out) l.push_back({IC_ROT, L("Прати пак"), "", A_ROW, D_MSG_AGAIN, false});
  l.push_back({IC_PEOPLE, L("Препрати на друг"), "", A_ROW, D_MSG_FORWARD, false});
  if (named) l.push_back({IC_LOCK, L("Скрий този човек"), "", A_ROW, D_MSG_HIDE, true});
  rows(y, l);
}

void App::dHidden() {
  int top = header(L("Скрити"), nullptr);
  std::vector<Row> l;
  for (int i = 0; i < (int)_hid.size(); i++) l.push_back({_hid[i].kind == 'p' ? IC_USER : IC_HASH, _hid[i].name, L("покажи"), A_HIDDEN, i, false});
  rows(top, l);
  if (l.empty()) _c->textC(F15, _c->w() / 2, top + 34, L("Никой не е скрит"), T.mu);
}

void App::dAnswers() {
  int top = header(L("Готови отговори"), nullptr);
  std::vector<Row> l;
  for (int i = 0; i < 8; i++) l.push_back({-1, answer(i), set.ready[i][0] ? "" : L("обичаен"), A_ANSWER, i, false});
  rows(top, l);
}

// ---------------------------------------------------------------- the link to somebody

void App::tools(uint32_t ms) {
  if (_pr_on) {
    int r = _pr_wait ? _h.probeResult(_probe) : 0;
    if (r >= 2) {
      _pr_wait = false; _dirty = true;
      if (r == 2) _pr_ok++;
      _beats.push_back({_probe.out4, _probe.back4, r == 2});
      if (_beats.size() > 40) _beats.erase(_beats.begin());
      beep(r == 2 ? 1 : 2);
    }
    if (!_pr_wait && (int32_t)(ms - _pr_next) >= 0) {
      const char* why = _h.probe(_who);
      if (why) { _pr_on = false; toast(L(why)); } else { _pr_wait = true; _pr_sent++; _pr_next = ms + EVERY[_pr_every]; _dirty = true; }
    }
    if (_scr == S_RANGE && _on) { _input = ms; _anim = true; }   // it is being looked at while walking
  }
  if (_scr == S_AIR && _on) {
    if (_air == 0 && ms - _lev_at >= LEVEL_MS) {
      _lev_at = ms;
      memmove(_lev, _lev + 1, LEVELS - 1);
      int v = _h.airLevel();
      _lev_n++;
      _lev[LEVELS - 1] = v ? clampDb(v) : _lev[LEVELS - 2];
      _dirty = true;
    }
    if (_air == 1 && (int32_t)(_fq_until - ms) > 0 && ms - _fq_at >= SCAN_MS) {
      _fq_at = ms;
      int v = _h.scan(_h.radio().freq + (_fq_i - FREQS / 2) * FREQ_STEP);
      if (v) { _fq[_fq_i] = clampDb(v); if (!_fq_top[_fq_i] || _fq[_fq_i] > _fq_top[_fq_i]) _fq_top[_fq_i] = _fq[_fq_i]; }
      _fq_i = (_fq_i + 1) % FREQS;
      if (_fq_i % 8 == 0) _dirty = true;
    }
    if (_air < 2) _input = ms - (offAfter() > 60000 ? 0 : offAfter() / 2);   // lights on while it is watched, but not forever
  }
}

void App::dRange() {
  int w = _c->w(), H = _c->h(), top = header(L("Връзка"), nullptr, _pr_on ? L("Спри") : L("Пусни"), A_PROBE);
  _scroll_max = 0;
  const char* name = "";
  for (auto& p : _ppl) if (p.key == _who) name = p.name;
  char b[96];
  snprintf(b, sizeof(b), L("%d от %d отговора"), _pr_ok, _pr_sent - (_pr_wait ? 1 : 0));
  int bw = Canvas::textW(F14, b), y = top + 5;
  _c->text(F14B, 12, y, name, T.ink, w - 24 - bw - 8); _c->textR(F14, w - 12, y, b, T.mu);
  if (_pr_wait) { int p = (_ms / 6) % (w - 24 - 30); _c->fill(12, y + 21, w - 24, 2, T.ln); _c->fill(12 + p, y + 21, 30, 2, T.ac); }
  y += 26;
  // the last answer, large
  const Beat* last = _beats.empty() ? nullptr : &_beats.back();
  const struct { const char* t; int v; uint16_t c; } N[] = {{L("чува ме"), last ? db(last->out4) : 0, T.ink}, {L("чувам го"), last ? db(last->back4) : 0, T.ink}};
  static constexpr int LOW = -20, STEPS = 14;               // 2.5 dB each, up to +15
  auto level = [&](int snr4) { int v = (int)floorf((snr4 / 4.f - LOW) / 2.5f + .5f); return v < 1 ? 1 : v > STEPS ? STEPS : v; };
  auto good = [&](int n) { return heat(1 - (n - 1) / (float)(STEPS - 1), dark()); };   // green = a strong link
  for (int i = 0; i < 2; i++) {
    int x = 12 + i * (w / 2);
    if (!last) strcpy(b, "--"); else if (!last->ok) strcpy(b, i ? "" : L("няма")); else snprintf(b, sizeof(b), "%s%d dB", plus(N[i].v), N[i].v);
    _c->text(F22, x, y, b, last && !last->ok ? T.er : N[i].c);
    if (i) _c->fill(x, y + 34, 10, 2, T.ink); else _c->round(x, y + 30, 10, 10, 2, last && last->ok ? good(level(last->out4)) : T.ln);   // how the graph shows it
    _c->text(F13, x + 15, y + 26, N[i].t, T.mu);
  }
  y += 48;
  int by = H - 44, bh = (by - y - 6) / STEPS, gh = bh * STEPS;
  // the last answers in steps: a column is how he hears us, in one colour, the mark how we hear him; a miss is two red lines at the foot
  int step = (w - 24) / 40, zero = y + gh - level(0) * bh;
  for (int k = 0; k < (int)_beats.size(); k++) {
    int x = 12 + k * step; const Beat& q = _beats[k];
    if (!q.ok) { _c->fill(x, y + gh - 3, step - 1, 3, T.er); _c->fill(x + 1, y + gh - 9, step - 3, 3, T.er); continue; }
    int n = level(q.out4);
    for (int s = 0; s < n; s++) _c->fill(x, y + gh - (s + 1) * bh + 1, step - 1, bh - 1, good(n));
    _c->fill(x, y + gh - level(q.back4) * bh, step - 1, 2, T.ink);
  }
  for (int x = 12; x < w - 12; x += 6) _c->fill(x, zero, 3, 1, T.ink);
  _c->textR(F13, w - 12, zero - 15, "0 dB", T.mu); _c->fill(12, y + gh, w - 24, 1, T.ln);
  if (last && last->ok && _probe.n > 2) {   // through repeaters: each hop
    std::string s;
    for (int i = 0; i < _probe.n; i++) { snprintf(b, sizeof(b), "%s%s %s%d", i ? ", " : "", _probe.name[i], plus(db(_probe.snr4[i])), db(_probe.snr4[i])); s += b; }
    int tw = std::min(w - 24, Canvas::textW(F13, s.c_str())); _c->round(8, y + gh - 20, tw + 8, 18, 4, T.bg); _c->text(F13, 12, y + gh - 19, s.c_str(), T.ink, w - 24);
  }
  static const char* const EN[] = {"5 сек", "15 сек", "1 мин"};
  int cw = (w - 24 - 12) / 3;
  for (int i = 0; i < 3; i++) button(12 + i * (cw + 6), by, cw, 38, L(EN[i]), A_EVERY, i, i == _pr_every, F14B);
}

// ---------------------------------------------------------------- the air

void App::packet(const Packet& p) {
  (p.tx ? _tx_at : _rx_at) = stamp(); covPacket(p);
  if (!p.tx) _heard_at = stamp();
  if (_pk.size() >= PACKETS) _pk.erase(_pk.begin());
  _pk.push_back(p);
  _day.add(_h.airtime(p.len));
  if (_on && ((_scr <= S_MORE && animLevel() == 2) || (_scr == S_AIR && _air == 2))) _dirty = true;
}

void App::dAir() {
  int w = _c->w(), H = _c->h(), top = header(L("Ефир"), nullptr), by = H - 42;
  char b[128];
  static const char* const TABS[] = {"Сигнал", "Честоти", "Пакети", "24 ч"};
  auto tabs = [&] {                                     // each as wide as its word needs
    Canvas::Size z(1); const Font& f = tall() ? F13 : F14B; int spare = w - 12 - 3 * 4, x = 6;
    for (auto t : TABS) spare -= Canvas::textW(f, L(t));
    _c->fill(0, by - 4, w, H - by + 4, T.bg);
    for (int i = 0; i < 4; i++) { int cw = i < 3 ? Canvas::textW(f, L(TABS[i])) + spare / 4 : w - 6 - x; button(x, by, cw, 38, L(TABS[i]), A_AIR, i, i == _air, f); x += cw + 4; }
  };
  Air a{}; _h.air(a);
  if (_air == 2) {
    static const char* const TY[16] = {"заявка", "отговор", "лично", "потвърждение", "обаждане", "канал", "данни", "вход", "път", "проверка", "част", "служебен", "?", "?", "?", "друг"};
    int bot = by - 4, n = _pk.size();
    scrollArea(top, bot, n * 40);
    _c->clip(0, top, w - 4, bot - top);
    for (int i = 0; i < n; i++) {
      const Packet& p = _pk[n - 1 - i]; int y = top + i * 40 - _scroll;
      if (y <= top - 40 || y >= bot) continue;
      _c->round(12, y + 7, 5, 26, 2, p.tx ? T.ac : T.ok);
      _c->text(F15, 25, y + 3, L(TY[p.type & 15]), T.ink); _c->textR(F13, w - 12, y + 4, ((_ms - p.at) / 1000 < 5 ? std::string(L("сега")) : span((_ms - p.at) / 1000)).c_str(), T.mu);
      if (p.tx) snprintf(b, sizeof(b), L("от мен, %d байта"), p.len);
      else { snprintf(b, sizeof(b), L("%d dBm, %s%d dB, %d байта"), p.rssi, plus(db(p.snr4)), db(p.snr4), p.len); if (p.hops && p.hops != 0xFF && !tall()) { size_t e = strlen(b); snprintf(b + e, sizeof(b) - e, ", "); e += 2; snprintf(b + e, sizeof(b) - e, p.hops == 1 ? L("%d рипитър") : L("%d рипитъра"), p.hops); } }
      _c->text(F13, 25, y + 21, b, T.mu, w - 37);
      _c->fill(0, y + 39, w, 1, T.ln);
    }
    _c->noClip();
    if (!n) _c->textC(F15, w / 2, top + 34, L("Още нищо не се е чуло"), T.mu);
    tabs(); return;
  }
  _scroll_max = 0;
  if (_air == 3) { dDay(top, by - 6); tabs(); return; }
  const int LOW = -125, TOP = -60, STEPS = 13, info = _air ? 0 : tall() ? 84 : 42, gx = 38, gw = w - gx - 10, gy = top + 28, bh = (by - 10 - info - gy - (_air ? 18 : 0)) / STEPS, gh = bh * STEPS;
  auto Y = [&](int v) { v = v < LOW ? LOW : v > TOP ? TOP : v; return gy + gh - (v - LOW) * gh / (TOP - LOW); };
  for (int v = -120; v <= -60; v += 20) { _c->fill(gx, Y(v), gw, 1, T.ln); snprintf(b, sizeof(b), "%d", v); Canvas::Size z(0); if (v > -120 || gh > 60) _c->textR(F13, gx - 4, Y(v) - 8, b, T.mu); }
  // a column of steps, 5 dB each: green is quiet, red is a busy air
  auto column = [&](int x, int cw, int v) {
    int n = (v - LOW + 4) / 5; n = n < 1 ? 1 : n > STEPS ? STEPS : n;
    for (int s = 0; s < n; s++) _c->fill(x, gy + gh - (s + 1) * bh + 1, cw, bh - 1, heat(s / (float)(STEPS - 1), dark()));
  };
  Radio r = _h.radio();
  if (_air == 0) {
    int now = _lev[LEVELS - 1], top_v = 0;
    // each column is the strongest of a few readings; the groups move with the readings, so that a column keeps its height while it goes left
    const int per = tall() ? 4 : 2, cols = LEVELS / per; uint32_t base = _lev_n + 4 * LEVELS;
    for (int i = 0; i < cols; i++) {
      int from = (int)((base / per - (cols - 1 - i)) * per) - (int)base + LEVELS - 1, v = 0;
      for (int k = from; k < from + per; k++) if (k >= 0 && k < LEVELS && _lev[k] && (!v || _lev[k] > v)) v = _lev[k];
      if (!v) continue;
      int x = gx + i * gw / cols; column(x, gx + (i + 1) * gw / cols - x - 1, v);
      if (!top_v || v > top_v) top_v = v;
    }
    if (a.noise < 0) for (int x = gx; x < gx + gw; x += 6) _c->fill(x, Y((int)a.noise), 3, 1, T.ink);
    if (now) snprintf(b, sizeof(b), L("сега %d, макс. %d, шум %d"), now, top_v, (int)a.noise); else snprintf(b, sizeof(b), "%s", L("Слушам ефира"));
    _c->text(tall() ? F13 : F14, 12, top + 5, b, T.ink, w - 24);
    int y = gy + gh + 8; uint32_t pm = a.window_s ? a.tx_ms / a.window_s : 0;
    std::string s1, s2;
    snprintf(b, sizeof(b), L("Моят ефир за час: %s%%"), num("%.1f", pm / 10.).c_str()); s1 = b;
    snprintf(b, sizeof(b), L("Пакети: чути %u, пратени %u, грешни %u"), (unsigned)a.received, (unsigned)a.sent, (unsigned)a.errors); s2 = b;
    int sk, n;
    for (auto& s : {s1, s2}) for (const char* q = s.c_str(); *q; q += n + sk) { n = wrapLine(F14, q, w - 24, &sk); _c->text(F14, 12, y, std::string(q, n).c_str(), T.mu); y += 18; }
  } else {
    int cur = _graph_x < 0 ? FREQS / 2 : (_graph_x - gx) * FREQS / gw; cur = cur < 0 ? 0 : cur >= FREQS ? FREQS - 1 : cur;
    for (int i = 0; i < FREQS; i++) {
      int x = gx + i * gw / FREQS, bw = gw / FREQS - 1;
      if (_fq[i]) column(x, bw, _fq[i]);
      if (_fq_top[i]) _c->fill(x, Y(_fq_top[i]) - 1, bw, 2, T.ink);
      if (i == cur) { _c->fill(x + bw / 2 - 3, gy - 7, 7, 2, T.ac); _c->fill(x + bw / 2 - 1, gy - 5, 3, 4, T.ac); }
    }
    float f = r.freq + (cur - FREQS / 2) * FREQ_STEP;
    if (_fq_top[cur]) snprintf(b, sizeof(b), L("%s MHz: %d, макс. %d dBm"), num("%.1f", f).c_str(), _fq[cur], _fq_top[cur]); else snprintf(b, sizeof(b), "%s MHz", num("%.1f", f).c_str());
    _c->text(tall() ? F13 : F14B, 12, top + 5, b, T.ink, w - 24);
    int y = gy + gh + 3; bool run = (int32_t)(_fq_until - _ms) > 0;
    Canvas::Size z(0); _c->text(F13, gx, y, num("%.1f", r.freq - FREQS / 2 * FREQ_STEP).c_str(), T.mu); _c->textR(F13, w - 10, y, num("%.1f", r.freq + (FREQS / 2 - 1) * FREQ_STEP).c_str(), T.mu);
    _c->textC(F13, gx + gw / 2, y, run ? L("мрежата чака") : L("докосни Честоти"), run ? T.ac : T.mu);
    hit(gx - 10, gy, gw + 20, gh + 8, A_GRAPH, 0, L("Графика"));
  }
  tabs();
}

}  // namespace l2
