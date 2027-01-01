#include "Diagnose.h"
#ifndef NO_DIAGNOSE   // lite builds: -D NO_DIAGNOSE leaves the whole engine out
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define DIAG_NOISE_MS      60000UL    // idle RSSI once a second for a minute
#define DIAG_ARM_MS        180000UL   // each arm of an A/B test
#define DIAG_POWER_MS      20000UL    // the advert may wait for the radio or the duty cycle
#define DIAG_TRACE_MS      10000UL
#define DIAG_TRACES        3
#define DIAG_NB_AGE_S      3600UL
#define DIAG_PAGE_BODY     (DIAG_PAGE_MAX - 7)   // minus "d12/12|"

// millis() wraps after 49 days: only differences are compared
static inline bool due(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

// a counter the radio or the CLI reset (`clear stats`) during a window is below its start: 0, not a huge number
static inline uint32_t delta(uint32_t cur, uint32_t base) { return cur >= base ? cur - base : 0; }

DiagnoseRunner::DiagnoseRunner(DiagnoseHost& host) : _h(host) {
  _state = DIAG_IDLE;
  _full = false;
  _trace = false;
  _step = S_END;
  _t0 = _end = 0;
  _len = 0;
  _buf[0] = 0;
  _buf_ok = false;
  _load_tried = false;
  _changed = false;
  _kind = 0;
  _tr_wait = false;
  _nb_n = _tr_n = _tr_i = 0;
}

void DiagnoseRunner::add(const char* fmt, ...) {
  if (_len >= DIAG_RESULT_MAX - 1) return;
  int n = 0;
  if (_len) _buf[_len++] = ' ';
  va_list ap;
  va_start(ap, fmt);
  n = vsnprintf(&_buf[_len], DIAG_RESULT_MAX - _len, fmt, ap);
  va_end(ap);
  if (n < 0 || n >= DIAG_RESULT_MAX - _len) {   // no room: the key is dropped whole, not cut
    if (_len > 0) _len--;
    _buf[_len] = 0;
    return;
  }
  _len += n;
}

bool DiagnoseRunner::start(bool full, bool trace) {
  if (_state == DIAG_RUN || _h.busyForDiag()) return false;
  _full = full && !trace;
  _trace = trace;
  _state = DIAG_RUN;
  _buf_ok = false;
  _len = 0;
  _buf[0] = 0;
  memset(&_v, 0, sizeof(_v));
  memset(_ab, 0, sizeof(_ab));
  _changed = false;
  _kind = 0;
  _tr_wait = false;
  _nb_n = _tr_n = _tr_i = 0;
  _nb_total = 0;
  add("v=1 m=%c t=%lu", _trace ? 't' : (_full ? 'f' : 'q'), (unsigned long)(_h.clockValid() ? _h.unixTime() : 0));
  enter(S_SNAP);
  return true;
}

void DiagnoseRunner::abSet(uint16_t v) {
  if (_kind == 0) _h.setAgcTemp(v); else _h.setRxGainTemp(v != 0);
}

// The original goes back, unless the user changed the tested setting itself meanwhile (app, UI): the
// value in the settings is then no longer the one this test set, and that new value stays.
void DiagnoseRunner::restoreAll() {
  if (!_changed) return;
  uint16_t cur = _kind == 0 ? _h.agcSecs() : (_h.rxGain() ? 1 : 0);
  abSet(cur != _alt ? cur : _orig);   // the user's value is applied again too (the radio, for rxgain)
  _changed = false;
}

void DiagnoseRunner::stop() {
  if (_state != DIAG_RUN) return;
  restoreAll();
  _tr_wait = false;
  _state = DIAG_STOPPED;
  _buf_ok = false;       // half a result is not one; the stored one is read again when asked for
  _len = 0;
  _buf[0] = 0;
  _load_tried = false;
}

/* ------------------------------- sampling ------------------------------- */

void DiagnoseRunner::startSampler(Sampler& s, uint32_t now) {
  s.next = now + 1000;
  s.sum = 0;
  s.lo = 32767;
  s.hi = -32768;
  s.n = 0;
}

// once a second, from a moment the radio is idle; a second with no such moment is left out
void DiagnoseRunner::sample(Sampler& s, uint32_t now) {
  if (!due(now, s.next)) return;
  float r;
  if (_h.idleRssi(r)) {
    int v = (int)(r < 0 ? r - 0.5f : r + 0.5f);
    s.sum += v;
    if (v < s.lo) s.lo = v;
    if (v > s.hi) s.hi = v;
    s.n++;
    s.next += 1000;
  } else if ((uint32_t)(now - s.next) >= 1000) {
    s.next += 1000;
  }
}

int DiagnoseRunner::samplerAvg(const Sampler& s, bool& ok) const {
  ok = s.n > 0;
  if (!ok) return 0;
  int32_t a = s.sum / (int32_t)s.n;
  return (int)a;
}

/* ------------------------------- the steps ------------------------------- */

static void cleanWord(char* s) {   // a value in the result has no spaces, commas or '='
  for (; *s; s++) if (*s == ' ' || *s == ',' || *s == '=') *s = '_';
}

void DiagnoseRunner::enter(Step s) {
  uint32_t now = _h.nowMs();
  _step = s;
  _t0 = now;
  _end = now;
  switch (s) {
  case S_SNAP: {
    char rr[20];
    strncpy(rr, _h.resetReason(), sizeof(rr) - 1);
    rr[sizeof(rr) - 1] = 0;
    cleanWord(rr);
    _v.brownout = strstr(rr, "rownout") != NULL;
    add("up=%lu rr=%s clk=%d", (unsigned long)_h.uptimeS(), rr, _h.clockValid() ? 1 : 0);
    int kb = _h.fsFreeKb();
    if (kb >= 0) add("fs=%d", kb);
    enter(S_POWER);
    break;
  }
  case S_POWER:
    _bm = _h.battMv();
    if (_bm == 0) { enter(S_CHIP); break; }    // no reading: no sag to measure
    add("bm=%u", (unsigned)_bm);
    _tx0 = _h.txCount();
    _min_mv = 0xFFFF;
    _saw_tx = false;
    if (!_h.sendZeroHopAdvert()) { enter(S_CHIP); break; }
    _end = now + DIAG_POWER_MS;
    break;
  case S_CHIP:
    _v.de = _h.deviceErrors();
    _v.txr = _h.txRepairs();
    add("de=%x txr=%lu txp=%d", (unsigned)_v.de, (unsigned long)_v.txr, _h.txPowerDbm());
#if !defined(STM32_PLATFORM)   // the radio is in the same chip there
    _v.busy_bad = _h.busyLine() == 0;
    if (_h.busyLine() >= 0) add("busy=%d", _h.busyLine());
#endif
    if (_h.rxGainSupported()) add("rxg=%d", _h.rxGain() ? 1 : 0);
    add("agc=%u it=%d", (unsigned)_h.agcSecs(), _h.intThresh());
    enter(S_NOISE);
    break;
  case S_NOISE:
    startSampler(_smp, now);
    _rx0 = _h.rxOk();
    _ce0 = _h.rxErrors();
    _dup0 = _h.dups();
    _end = now + DIAG_NOISE_MS;
    break;
  case S_NBR: {
    int total = _h.neighbours(_nb, DIAG_NB_MAX, DIAG_NB_AGE_S);
    if (total < 0) total = 0;
    _nb_total = total;
    _nb_n = total > DIAG_NB_MAX ? DIAG_NB_MAX : total;
    for (int i = 1; i < _nb_n; i++) {            // best SNR first (the host may give any order)
      DiagNeighbour t = _nb[i];
      int j = i - 1;
      while (j >= 0 && _nb[j].snr_x4 < t.snr_x4) { _nb[j + 1] = _nb[j]; j--; }
      _nb[j + 1] = t;
    }
    _v.nb = total;
    add("nb=%d", total);
    if (_nb_n) {
      int med = (_nb_n & 1) ? _nb[_nb_n / 2].snr_x4 : (_nb[_nb_n / 2 - 1].snr_x4 + _nb[_nb_n / 2].snr_x4) / 2;
      _v.have_med = true;
      _v.med = med;
      add("sb=%d sm=%d", _nb[0].snr_x4, med);
    }
    enter(S_EXTRA);
    break;
  }
  case S_EXTRA: {
    char x[80];
    x[0] = 0;
    _h.extraStatus(x, sizeof(x));
    x[sizeof(x) - 1] = 0;
    for (char* p = x; *p; p++) if (*p == ' ') *p = ',';
    if (x[0]) add("x=%s", x);
    if (_full || _trace) enter(S_TRACE); else enter(S_END);
    break;
  }
  case S_TRACE:
    _tr_n = _nb_n < DIAG_TRACES ? _nb_n : DIAG_TRACES;
    _tr_i = 0;
    _tr_wait = false;
    if (_nb_n == 0) { add("tr=none"); enter(afterTrace()); break; }
    if (_h.airtimeLow()) { add("tr=skip"); enter(afterTrace()); break; }
    nextTrace();
    break;
  case S_AB_A:
    _orig = _kind == 0 ? _h.agcSecs() : (_h.rxGain() ? 1 : 0);
    _alt = _kind == 0 ? (_orig == 0 ? 8 : 0) : 1 - _orig;
    arm();
    break;
  case S_AB_B:
    abSet(_alt);
    _changed = true;
    arm();
    break;
  case S_END:
    finish();
    break;
  }
}

// one arm of an A/B test: the same counters as the noise window
void DiagnoseRunner::arm() {
  uint32_t now = _h.nowMs();
  startSampler(_smp, now);
  _rx0 = _h.rxOk();
  _ce0 = _h.rxErrors();
  _end = now + DIAG_ARM_MS;
}

void DiagnoseRunner::endArm(Arm& a, uint16_t val) {
  bool ok;
  a.val = val;
  a.nfa = (int16_t)samplerAvg(_smp, ok);
  a.ok = ok;
  a.rx = delta(_h.rxOk(), _rx0);
  a.ce = delta(_h.rxErrors(), _ce0);
}

// both arms of a test are in: put the setting back and write them (abA/abB for agc, gA/gB for rxgain)
void DiagnoseRunner::endAB() {
  restoreAll();
  for (int i = 0; i < 2; i++) {
    const Arm& a = _ab[_kind][i];
    char nf[8] = "-";
    if (a.ok) snprintf(nf, sizeof(nf), "%d", a.nfa);
    add(_kind ? "g%c=%u:%lu:%lu:%s" : "ab%c=%u:%lu:%lu:%s", 'A' + i, (unsigned)a.val, (unsigned long)a.rx, (unsigned long)a.ce, nf);
  }
  if (_kind == 0 && _h.rxGainSupported()) {
    _kind = 1;
    enter(S_AB_A);
  } else {
    enter(S_END);
  }
}

// the trace mode ends with the traces; a full run goes on to the A/B tests
DiagnoseRunner::Step DiagnoseRunner::afterTrace() const { return _trace ? S_END : S_AB_A; }

void DiagnoseRunner::nextTrace() {
  if (_tr_i >= _tr_n) { endTraces(); return; }
  Trace& t = _tr[_tr_i];
  t.hash = _nb[_tr_i].hash;
  t.ok = false;
  t.there = t.back = 0;
  if (!_h.sendTrace1(t.hash, _tr_tag)) {   // no packet free now: this one counts as no answer
    _tr_i++;
    nextTrace();
    return;
  }
  _tr_wait = true;
  _end = _h.nowMs() + DIAG_TRACE_MS;
}

void DiagnoseRunner::endTraces() {
  char t[DIAG_TRACES * 14 + 4];
  int n = 0;
  for (int i = 0; i < _tr_n; i++) {
    if (_tr[i].ok) n += snprintf(&t[n], sizeof(t) - n, "%s%02x:%d:%d", i ? "," : "", _tr[i].hash, _tr[i].there, _tr[i].back);
    else n += snprintf(&t[n], sizeof(t) - n, "%s%02x:-:-", i ? "," : "", _tr[i].hash);
  }
  add("tr=%s", t);
  enter(afterTrace());
}

bool DiagnoseRunner::onTraceResult(uint32_t tag, int8_t there_x4, int8_t back_x4) {
  if (_state != DIAG_RUN || _step != S_TRACE || !_tr_wait || tag != _tr_tag) return false;
  Trace& t = _tr[_tr_i];
  t.ok = true;
  t.there = there_x4;
  t.back = back_x4;
  _tr_wait = false;
  _tr_i++;
  nextTrace();
  return true;
}

void DiagnoseRunner::loop() {
  if (_state != DIAG_RUN) return;
  uint32_t now = _h.nowMs();
  if (_h.busyForDiag()) {   // OTA or a temporary radio: our test values must not be in the way
    stop();
    return;
  }
  switch (_step) {
  case S_POWER: {
    if (_h.transmitting()) {   // every pass while the advert is on the air
      uint16_t mv = _h.battMv();
      if (mv && mv < _min_mv) _min_mv = mv;
      _saw_tx = true;
    }
    if (((_saw_tx || _h.txCount() != _tx0) && !_h.transmitting()) || due(now, _end)) {
      if (_min_mv != 0xFFFF) {
        _v.have_sag = true;
        _v.sag = _bm > _min_mv ? _bm - _min_mv : 0;
        add("btx=%u sag=%d", (unsigned)_min_mv, (int)_v.sag);
      }
      enter(S_CHIP);
    }
    break;
  }
  case S_NOISE:
    sample(_smp, now);
    if (due(now, _end)) {
      bool ok;
      int avg = samplerAvg(_smp, ok);
      if (ok) {
        _v.have_nfa = true;
        _v.nfa = (int16_t)avg;
        add("nfn=%d nfa=%d nfx=%d", _smp.lo, avg, _smp.hi);
      }
      add("rx=%lu ce=%lu dup=%lu win=%lu", (unsigned long)delta(_h.rxOk(), _rx0), (unsigned long)delta(_h.rxErrors(), _ce0),
          (unsigned long)delta(_h.dups(), _dup0), (unsigned long)((now - _t0 + 500) / 1000));
      add("rxT=%lu ceT=%lu", (unsigned long)_h.rxOk(), (unsigned long)_h.rxErrors());
      enter(S_NBR);
    }
    break;
  case S_TRACE:
    if (_tr_wait && due(now, _end)) {
      _tr_wait = false;
      _tr_i++;
      nextTrace();
    }
    break;
  case S_AB_A:
    sample(_smp, now);
    if (due(now, _end)) { endArm(_ab[_kind][0], _orig); enter(S_AB_B); }
    break;
  case S_AB_B:
    sample(_smp, now);
    if (due(now, _end)) { endArm(_ab[_kind][1], _alt); endAB(); }
    break;
  default:
    break;
  }
}

/* -------------------------------- verdict -------------------------------- */

// The firmware's own short flags; the app has its own thresholds and texts.
void DiagnoseRunner::finish() {
  restoreAll();
  uint16_t f = 0;   // bit i = the i-th name below
  if (_v.have_nfa && _v.nfa > -95) f |= 1 << 0;
  if ((_v.have_sag && _v.sag > 300) || _v.brownout) f |= 1 << 1;
  if (_v.txr > 0 || _v.de != 0) f |= 1 << 2;
  // traces: how we are heard there against how we hear it back; the signal is x 4, so 10 dB = 40
  int valid = 0, asym = 0, weak = 0;
  for (int i = 0; i < _tr_n; i++) {
    if (!_tr[i].ok) continue;
    valid++;
    if (_tr[i].back - _tr[i].there >= 40) asym++;
    if (_tr[i].there < -20 && _tr[i].back < -20) weak++;     // both under -5 dB
  }
  if (valid && asym * 2 > valid) f |= 1 << 3;
  if (_v.nb <= 1 || (_v.have_med && _v.med < -20 && valid && weak * 2 > valid)) f |= 1 << 4;
  // an arm with the feature on that heard 20 % and at least 10 packets more than the arm with it off
  // (only when the original setting was off: with it already on there is nothing to switch on)
  for (int k = 0; k < 2; k++) {
    const Arm& on = _ab[k][0].val ? _ab[k][0] : _ab[k][1];
    const Arm& off = _ab[k][0].val ? _ab[k][1] : _ab[k][0];
    if (_ab[k][0].ok && _ab[k][1].ok && _ab[k][0].val == 0 && on.rx >= off.rx + 10 && on.rx * 5 >= off.rx * 6) f |= 1 << (5 + k);
  }
  if (!_h.clockValid()) f |= 1 << 7;
#if !defined(STM32_PLATFORM)
  if (_v.busy_bad) f |= 1 << 11;
#endif
  // the host's x= pieces: "i2c:ok", "qspi:bad", "ps:normal"
  int xl;
  const char* x = findKey("x", &xl);
  if (x) {
    char xs[80];
    if (xl > (int)sizeof(xs) - 1) xl = sizeof(xs) - 1;
    memcpy(xs, x, xl);
    xs[xl] = 0;
    static const char* const probe[] = { "i2c:", "qspi:", "ps:" };
    static const char* const good[] = { "ok", "ok", "normal" };
    for (int i = 0; i < 3; i++) {
      const char* p = strstr(xs, probe[i]);
      if (p && strncmp(p + strlen(probe[i]), good[i], strlen(good[i])) != 0) f |= 1 << (8 + i);
    }
  }
#if defined(STM32_PLATFORM)
  #define DIAG_FLAGS  11
  static const char names[] = "noise\0power\0tx\0txlink\0antenna\0agc\0rxgain\0clock\0i2c\0qspi\0batt";
#else
  #define DIAG_FLAGS  12
  static const char names[] = "noise\0power\0tx\0txlink\0antenna\0agc\0rxgain\0clock\0i2c\0qspi\0batt\0busy";
#endif
  char w[80];
  int wl = 0;
  w[0] = '-';
  w[1] = 0;
  const char* nm = names;
  for (int i = 0; i < DIAG_FLAGS; i++, nm += strlen(nm) + 1) {
    if (f & (1 << i)) wl += snprintf(&w[wl], sizeof(w) - wl, wl ? ",%s" : "%s", nm);
  }
  add("w=%s", w);
  _buf_ok = true;
  _state = DIAG_DONE;
  _h.saveResult(_buf);
}

/* ----------------------------- result and CLI ----------------------------- */

void DiagnoseRunner::ensureLoaded() {
  if (_state == DIAG_RUN || _buf_ok || _load_tried) return;
  _load_tried = true;
  _buf[0] = 0;
  _len = 0;
  if (_h.loadResult(_buf, DIAG_RESULT_MAX) && strncmp(_buf, "v=1", 3) == 0) {
    _buf[DIAG_RESULT_MAX - 1] = 0;
    _len = strlen(_buf);
    int l;
    _buf_ok = findKey("w", &l) != NULL;   // the last key: a file cut short by a reset has no such
    if (!_buf_ok) { _buf[0] = 0; _len = 0; }
    if (_buf_ok && _state == DIAG_IDLE) _state = DIAG_DONE;
  } else {
    _buf[0] = 0;
  }
}

DiagState DiagnoseRunner::state() {
  ensureLoaded();
  return _state;
}

bool DiagnoseRunner::hasResult() {
  ensureLoaded();
  return _buf_ok && _state != DIAG_RUN;
}

// the value of key in the result: a pointer into it and its length
const char* DiagnoseRunner::findKey(const char* key, int* len) {
  int kl = strlen(key);
  for (int i = 0; i < _len;) {
    int e = i;
    while (e < _len && _buf[e] != ' ') e++;
    if (e - i > kl && memcmp(&_buf[i], key, kl) == 0 && _buf[i + kl] == '=') {
      *len = e - i - kl - 1;
      return &_buf[i + kl + 1];
    }
    i = e + 1;
  }
  return NULL;
}

bool DiagnoseRunner::getKey(const char* key, char* out, int max) {
  if (!hasResult() || max < 1) return false;
  int l;
  const char* v = findKey(key, &l);
  if (!v) return false;
  if (l > max - 1) l = max - 1;
  memcpy(out, v, l);
  out[l] = 0;
  return true;
}

long DiagnoseRunner::keyInt(const char* key, long def) {
  char v[16];
  if (!getKey(key, v, sizeof(v))) return def;
  return strtol(v, NULL, 10);
}

bool DiagnoseRunner::hasFlag(const char* flag) {
  char w[80];
  if (!getKey("w", w, sizeof(w))) return false;
  int fl = strlen(flag);
  for (char* p = w; *p;) {
    char* e = strchr(p, ',');
    int l = e ? e - p : (int)strlen(p);
    if (l == fl && memcmp(p, flag, fl) == 0) return true;
    if (!e) break;
    p = e + 1;
  }
  return false;
}

int DiagnoseRunner::warnCount() {
  char w[80];
  if (!getKey("w", w, sizeof(w)) || strcmp(w, "-") == 0) return 0;
  int n = 1;
  for (char* p = w; *p; p++) if (*p == ',') n++;
  return n;
}

// pages: whole "k=v" words, at most DIAG_PAGE_BODY chars each (a word longer than that is cut)
static bool nextSlice(const char* b, int len, int& pos, int& from, int& to) {
  while (pos < len && b[pos] == ' ') pos++;
  if (pos >= len) return false;
  from = to = pos;
  for (;;) {
    int e = pos;
    while (e < len && b[e] != ' ') e++;   // the word at pos
    if (e - from > DIAG_PAGE_BODY) {
      if (to == from) to = from + DIAG_PAGE_BODY;
      break;
    }
    to = e;
    int n = e;
    while (n < len && b[n] == ' ') n++;
    if (n >= len) break;
    pos = n;
  }
  pos = to;
  return true;
}

int DiagnoseRunner::pageCount() {
  if (!hasResult()) return 0;
  int pos = 0, from, to, n = 0;
  while (nextSlice(_buf, _len, pos, from, to)) n++;
  return n;
}

bool DiagnoseRunner::page(int n, char* out, int max) {
  if (!hasResult() || n < 1) return false;
  int pages = pageCount(), pos = 0, from = 0, to = 0, i = 0;
  if (n > pages) return false;
  while (i < n && nextSlice(_buf, _len, pos, from, to)) i++;
  int k = snprintf(out, max, "d%d/%d|", n, pages);
  if (k < 0 || k >= max) return false;
  int l = to - from;
  if (l > max - 1 - k) l = max - 1 - k;
  memcpy(&out[k], &_buf[from], l);
  out[k + l] = 0;
  return true;
}

uint8_t DiagnoseRunner::stepNo() const {
  switch (_step) {
  case S_SNAP: return 1;
  case S_POWER: return 2;
  case S_CHIP: return 3;
  case S_NOISE: return 4;
  case S_NBR: return 5;
  case S_EXTRA: return 6;
  case S_TRACE: return 7;
  case S_AB_A: case S_AB_B: return 8;
  default: return stepCount();
  }
}

const char* DiagnoseRunner::modeName() const { return _trace ? "trace" : (_full ? "full" : "quick"); }

const char* DiagnoseRunner::stepName() const {
  static const char* const names[] = { "snap", "power", "chip", "noise", "nbr", "extra", "trace",
                                       "agcA", "agcB", "gainA", "gainB", "end" };
  return names[_step >= S_AB_A && _step <= S_AB_B ? _step + _kind * 2 : (_step == S_END ? 11 : _step)];
}

uint16_t DiagnoseRunner::stepSecsLeft() const {
  int32_t ms = (int32_t)(_end - _h.nowMs());
  if (ms <= 0) return 0;
  return (uint16_t)((ms + 999) / 1000);
}

// how far the run is, 0..99 while running: each timed step has a budget (the power step usually ends
// in a few seconds, a trace waits up to 10 s, a noise window and an A/B arm run their full time)
#define DIAG_POWER_BUDGET_MS  5000UL

uint8_t DiagnoseRunner::progressPercent() {
  DiagState st = state();   // reads the stored result first, so a finished run is 100 after a restart too
  if (st != DIAG_RUN) return st == DIAG_DONE ? 100 : 0;
  uint32_t now = _h.nowMs();
  uint32_t trace_ms = (_full || _trace) ? DIAG_TRACES * DIAG_TRACE_MS : 0;
  uint8_t arms = _full ? (_h.rxGainSupported() ? 4 : 2) : 0;
  uint32_t total = DIAG_POWER_BUDGET_MS + DIAG_NOISE_MS + trace_ms + arms * DIAG_ARM_MS;
  uint32_t left = (int32_t)(_end - now) > 0 ? _end - now : 0;
  uint32_t done = 0;
  switch (_step) {
  case S_SNAP: case S_POWER: {
    uint32_t in = now - _t0;
    done = in < DIAG_POWER_BUDGET_MS ? in : DIAG_POWER_BUDGET_MS;
    break;
  }
  case S_CHIP: done = DIAG_POWER_BUDGET_MS; break;
  case S_NOISE:
    done = DIAG_POWER_BUDGET_MS + (left < DIAG_NOISE_MS ? DIAG_NOISE_MS - left : 0);
    break;
  case S_NBR: case S_EXTRA: done = DIAG_POWER_BUDGET_MS + DIAG_NOISE_MS; break;
  case S_TRACE: {
    uint32_t t = (uint32_t)_tr_i * DIAG_TRACE_MS;
    if (_tr_wait && left < DIAG_TRACE_MS) t += DIAG_TRACE_MS - left;
    done = DIAG_POWER_BUDGET_MS + DIAG_NOISE_MS + (t < trace_ms ? t : trace_ms);
    break;
  }
  case S_AB_A: case S_AB_B: {
    uint32_t arm_i = (uint32_t)_kind * 2 + (_step == S_AB_B ? 1 : 0);
    done = DIAG_POWER_BUDGET_MS + DIAG_NOISE_MS + trace_ms + arm_i * DIAG_ARM_MS +
           (left < DIAG_ARM_MS ? DIAG_ARM_MS - left : 0);
    break;
  }
  default: done = total; break;
  }
  uint32_t pct = done * 100UL / total;   // done <= 815 s in ms: x100 fits 32 bits, no 64-bit division
  return pct > 99 ? 99 : (uint8_t)pct;   // 100 only once the result is in
}

void DiagnoseRunner::ageText(char* out, int max) {
  out[0] = 0;
  long t = keyInt("t", 0);
  if (t <= 0 || !_h.clockValid()) return;
  uint32_t now = _h.unixTime(), d = now > (uint32_t)t ? now - (uint32_t)t : 0;
  if (d < 60) snprintf(out, max, "%lus", (unsigned long)d);
  else if (d < 3600) snprintf(out, max, "%lum", (unsigned long)(d / 60));
  else if (d < 86400) snprintf(out, max, "%luh", (unsigned long)(d / 3600));
  else snprintf(out, max, "%lud", (unsigned long)(d / 86400));
}

bool DiagnoseRunner::statusReply(char* reply) {
  switch (state()) {
  case DIAG_RUN:
    sprintf(reply, "run %s %u/%u %s %us %u%%", modeName(), (unsigned)stepNo(), (unsigned)stepCount(),
            stepName(), (unsigned)stepSecsLeft(), (unsigned)progressPercent());
    break;
  case DIAG_DONE: {
    char m[4], age[12];
    if (!getKey("m", m, sizeof(m))) m[0] = 0;
    ageText(age, sizeof(age));
    sprintf(reply, "done %s %dw%s%s", m[0] == 'f' ? "full" : (m[0] == 't' ? "trace" : "quick"), warnCount(), age[0] ? " " : "", age);
    break;
  }
  case DIAG_STOPPED:
    strcpy(reply, "stopped");
    break;
  default:
    strcpy(reply, "idle");
    break;
  }
  return true;
}

bool DiagnoseRunner::handleCli(const char* cmd, char* reply) {
  if (strncmp(cmd, "diagnose", 8) != 0 || (cmd[8] != 0 && cmd[8] != ' ')) {
    if (_state == DIAG_RUN && (strncmp(cmd, "set ", 4) == 0 || strncmp(cmd, "tempradio", 9) == 0 ||
                            strncmp(cmd, "clear stats", 11) == 0)) stop();
    return false;
  }
  const char* a = cmd + 8;
  while (*a == ' ') a++;
  if (*a == 0) return statusReply(reply);
  if (strncmp(a, "start", 5) == 0 && (a[5] == 0 || a[5] == ' ')) {
    const char* m = a + 5;
    while (*m == ' ') m++;
    bool confirmed = strcmp(m, "full confirm") == 0;
    bool full = confirmed || strcmp(m, "full") == 0, trace = strcmp(m, "trace") == 0;
    if (!full && !trace && strcmp(m, "quick") != 0) {
      strcpy(reply, "Err - usage: diagnose start quick|full|trace");
    } else if (_state == DIAG_RUN) {
      sprintf(reply, "Err - running (progress %u%%)", (unsigned)progressPercent());
    } else if (full && !confirmed) {   // the A/B arms put a test value on the radio: ask first
      strcpy(reply, "Warn - full run degrades receive for ~6 min (A/B arms); send `diagnose start full confirm`");
    } else if (!start(full, trace)) {
      strcpy(reply, "Err - not now");
    } else {
      strcpy(reply, full ? "OK - full ~15 min" : (trace ? "OK - trace ~2 min" : "OK - quick ~80 s"));
    }
    return true;
  }
  if (strcmp(a, "stop") == 0) {
    stop();
    strcpy(reply, "OK - stopped");
    return true;
  }
  if (strncmp(a, "result", 6) == 0 && (a[6] == 0 || a[6] == ' ')) {
    const char* p = a + 6;
    while (*p == ' ') p++;
    int n = 1;
    if (*p) {
      char* end;
      long v = strtol(p, &end, 10);
      while (*end == ' ') end++;
      if (*end || v < 1 || v > 99) { strcpy(reply, "Err - bad page"); return true; }
      n = (int)v;
    }
    if (_state == DIAG_RUN) sprintf(reply, "Err - running (progress %u%%)", (unsigned)progressPercent());
    else if (!hasResult()) strcpy(reply, "Err - no result");
    else if (!page(n, reply, DIAG_PAGE_MAX + 1)) strcpy(reply, "Err - bad page");
    return true;
  }
  strcpy(reply, "Err - usage: diagnose [start quick|full|trace|result [n]|stop]");
  return true;
}

#endif   // NO_DIAGNOSE
