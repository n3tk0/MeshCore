#pragma once

#include <helpers/BatteryGauge.h>
#include <stdio.h>

// `battery test`: the capacity of a battery the sun tops up every day (it never drops far enough by itself for the
// estimate from rest points, see BatteryGauge.h).
//   fill    wait for a full charge (the charger's "done")
//   drain   charging is held off; the panel still feeds the node, so the battery goes down in the dark hours only.
//           Ends at a drop of 20 % by the resting voltage, at 3.80 V, or after 7 days (then 10 % is enough)
//   refill  charging is on again, up to the next "done"
// Full to full, what went in equals what came out. The charger's ADC is off by several mA, which is half of the night
// load but little of the charge current: so the mAh in are taken as right and the mAh out are scaled to them.
// capacity = (in - scaled out of the refill) / the drop. Only in RAM: a restart ends the test and charges as usual.
// Pure logic: the caller feeds it the charger's readings and keeps charging off while holdCharge().

#if GAUGE_ESTIMATE

#define BTEST_DROP_PCT         20
#define BTEST_MIN_DROP_PCT     10
#define BTEST_FLOOR_MV       3800    // mean of a window
#define BTEST_HARD_MV        3700    // a single quiet reading: three in a row
#define BTEST_DRAIN_MS  604800000UL  // 7 days
#define BTEST_REFILL_MS 1209600000UL // 14 days to get full (also before the drain)
#define BTEST_RELAX_MS    7200000UL  // no voltage window in the first 2 h after the charge
#define BTEST_WINDOW_MS   1800000UL
#define BTEST_SCALE_MIN      0.3f    // out-scale outside this: the count is no good
#define BTEST_SCALE_MAX      1.6f

class BatteryTest {
public:
  enum Phase : uint8_t { OFF, FILL, DRAIN, REFILL };
  enum Result : uint8_t { NONE, OK, STOPPED, GAP, SMALL_DROP, NOT_FULL, BAD_COUNT, CHEMISTRY };

private:
  Phase    _phase = OFF;
  Result   _result = NONE;
  bool     _have_last = false, _changed = false;
  uint32_t _last_ms = 0, _phase_ms = 0, _done_ms = 0;
  uint32_t _win_ms = 0, _win_n = 0;
  float    _win_sum = 0;
  uint8_t  _low_n = 0;
  float    _pct = 100;                       // by the last window
  float    _out1 = 0, _in2 = 0, _out2 = 0;   // mAh: drain, refill
  float    _scale = 0;
  uint16_t _mah = 0;

  void enter(Phase p) {
    _phase = p; _phase_ms = 0;
    _win_ms = 0; _win_n = 0; _win_sum = 0; _low_n = 0;
  }
  void finish(Result r) { enter(OFF); _result = r; _done_ms = _last_ms; }

  void drained(float pct) {
    _pct = pct;
    if (100 - pct < BTEST_MIN_DROP_PCT) finish(SMALL_DROP);
    else enter(REFILL);
  }

  void drain(uint32_t dt, uint16_t mv, float ma) {
    if (ma > GAUGE_REST_MAX_MA) {   // a TX burst sags the voltage
      if (_phase_ms >= BTEST_RELAX_MS) _win_ms += dt;
      return;
    }
    if (mv < BTEST_HARD_MV) {
      if (++_low_n >= 3) { drained(gaugeVoltagePercentF(mv)); return; }
    } else {
      _low_n = 0;
    }
    if (_phase_ms < BTEST_RELAX_MS) return;
    _win_ms += dt; _win_sum += mv; _win_n++;
    if (_win_ms < BTEST_WINDOW_MS || _win_n < GAUGE_REST_MIN_SAMPLES) return;
    float mean = _win_sum / _win_n;
    _win_ms = 0; _win_n = 0; _win_sum = 0;
    _pct = gaugeVoltagePercentF(mean);
    if (100 - _pct >= BTEST_DROP_PCT || mean <= BTEST_FLOOR_MV || _phase_ms >= BTEST_DRAIN_MS) drained(_pct);
  }

  void full() {
    float out = _out1 + _out2;
    _scale = out > 1 ? _in2 / out : 0;
    float cap = (_in2 - _scale * _out2) * 100.0f / (100 - _pct);
    if (_scale < BTEST_SCALE_MIN || _scale > BTEST_SCALE_MAX || cap < GAUGE_EST_MIN_MAH || cap > GAUGE_EST_MAX_MAH) {
      finish(BAD_COUNT);
      return;
    }
    _mah = (uint16_t)(cap + 0.5f);
    _changed = true;
    finish(OK);
  }

public:
  bool running() const { return _phase != OFF; }
  bool holdCharge() const { return _phase == DRAIN; }
  Phase phase() const { return _phase; }
  Result result() const { return _result; }
  uint16_t capacity() const { return _mah; }
  float scale() const { return _scale; }
  float percentNow() const { return _pct; }
  // true once after a good result
  bool takeResult() { bool c = _changed; _changed = false; return c; }

  bool start() {
    if (gaugeChemistry() == 1) return false;   // LiFePO4: no percentage from its flat curve
    _out1 = _in2 = _out2 = 0;
    _pct = 100; _scale = 0; _mah = 0; _changed = false; _have_last = false; _result = NONE;
    enter(FILL);
    return true;
  }
  void stop() { if (running()) finish(STOPPED); }

  // at every poll, also one without a new reading: a dead ADC must not leave charging held off
  void tick(uint32_t now) {
    if (running() && _have_last && now - _last_ms > GAUGE_MAX_GAP_MS) { _last_ms = now; finish(GAP); }
  }

  // one reading: discharge_ma + = out of the battery; full = the charger reports "done" now
  void update(uint32_t now, uint16_t mv, float discharge_ma, bool full_now) {
    uint32_t dt = now - _last_ms;
    bool had = _have_last;
    _last_ms = now;
    _have_last = true;
    if (!running() || !had || mv < 2000 || mv > 5000) return;
    if (gaugeChemistry() == 1) { finish(CHEMISTRY); return; }
    if (dt > GAUGE_MAX_GAP_MS) { finish(GAP); return; }   // what went in and out meanwhile is not known
    _phase_ms += dt;
    float mah = discharge_ma * (float)dt / 3600000.0f;
    switch (_phase) {
      case FILL:
        if (full_now) { _pct = 100; enter(DRAIN); }
        else if (_phase_ms >= BTEST_REFILL_MS) finish(NOT_FULL);
        break;
      case DRAIN:
        if (mah > 0) _out1 += mah;   // nothing can go in with charging off: + is only the ADC's offset
        drain(dt, mv, discharge_ma);
        break;
      case REFILL:
        if (mah > 0) _out2 += mah; else _in2 -= mah;
        if (full_now) full();
        else if (_phase_ms >= BTEST_REFILL_MS) finish(NOT_FULL);
        break;
      default: break;
    }
  }

  // the reply to `battery test`
  int format(char* buf, int len, uint32_t now) const {
    unsigned h = _phase_ms / 3600000UL;
    int drop = (int)(100 - _pct + 0.5f);
    switch (_phase) {
      case FILL:   return snprintf(buf, len, "test: waiting for a full charge, %uh", h);
      case DRAIN:  return snprintf(buf, len, "test: charging held off %uh, drop %d%% of %d, out %d mAh", h, drop, BTEST_DROP_PCT, (int)(_out1 + 0.5f));
      case REFILL: return snprintf(buf, len, "test: charging back %uh, drop was %d%%, +%d/-%d mAh", h, drop, (int)(_in2 + 0.5f), (int)(_out2 + 0.5f));
      default: break;
    }
    h = (now - _done_ms) / 3600000UL;
    if (_result == OK) {
      int s100 = (int)(_scale * 100 + 0.5f);
      return snprintf(buf, len, "test OK %uh ago: %u mAh, drop %d%%, +%d/-%d mAh, real load = shown x%d.%02d", h, _mah, drop,
                      (int)(_in2 + 0.5f), (int)(_out1 + _out2 + 0.5f), s100 / 100, s100 % 100);
    }
    static const char* why[] = { "", "", "stopped", "readings stopped for 10 min", "drop under 10% in 7 days", "not full in 14 days",
                                 "the mAh do not add up", "LiFePO4" };
    if (_result == NONE) return snprintf(buf, len, "no test since the restart (battery test start)");
    return snprintf(buf, len, "test ended %uh ago: %s", h, why[_result]);
  }
  const char* phaseName() const { return _phase == FILL ? "fill" : _phase == DRAIN ? "drain" : _phase == REFILL ? "refill" : "off"; }
};

#endif
