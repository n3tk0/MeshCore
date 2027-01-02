#pragma once

#include <stdint.h>
#include <math.h>

// A coulomb counter for a battery with a current sensor in its line (an INA219: battery on Vin+,
// load and charger on Vin-, so a positive current is the battery discharging).
//
// The voltage of a LiPo says little while it is loaded or on a solar charger; counting the charge
// that goes in and out does not. The gauge needs to know the capacity: it is set by hand
// (`battery capacity <mAh>`), or learnt from a full charge down to empty. It knows it is full when
// the cell sits at the top voltage with only a trickle going in. Before either, the percentage comes
// from the voltage as before. Pure logic: the caller feeds it readings and keeps the capacity.
//
// Estimate from rest points (a solar node never runs from full to empty): at night, 2 h after the last
// charge current or external power (under 1 mA out), the cell carries only the node's few mA, so its voltage is close to the resting one and
// the voltage curve gives a percentage. Every 30 min of such rest a point is taken (mean voltage of the
// window, TX bursts left out). Between two points the net mAh are counted; once the percentages of two
// points differ by GAUGE_EST_MIN_DP or more (usually last night vs. tonight, a sunny day in between, or
// a long night low on the steep end of the curve), mAh / percent difference is one capacity sample. The
// samples go into an average weighted by their percent difference, older ones fading (GAUGE_EST_W_MAX), so
// the estimate keeps adjusting. It stands in for the capacity while none is set or learnt, and with one set
// by hand it is shown next to it (a cell that lost contact shows as a much smaller estimate).
// Two points at temperatures GAUGE_EST_MAX_DT or more apart are no pair: a cold cell reads lower and gives less.
// Days without sun = counted charge above empty / the mean night current x 24 h.

// The estimate from rest points: repeater builds (`battery` CLI; room servers compute it but have no CLI for it),
// not companions or small-flash builds (-D NO_BATT_ESTIMATE); -D BATT_ESTIMATE forces it (tests).
#if defined(BATT_ESTIMATE) || (defined(ADMIN_PASSWORD) && !defined(NO_BATT_ESTIMATE))
#define GAUGE_ESTIMATE 1
#else
#define GAUGE_ESTIMATE 0
#endif

#define GAUGE_NO_CLOCK_DAY 100000UL   // day numbers from here on: uptime days, the clock is not set
#define GAUGE_FULL_MV          4150    // at or above, with only a trickle going in = full
#define GAUGE_EMPTY_MV         3300    // at or below while discharging = empty (learning ends here)
#define GAUGE_FULL_TRICKLE_MA    15    // charge current below this (or capacity / 20) at the top = full
#define GAUGE_FULL_SECS         120    // ... for this long
#define GAUGE_MAX_GAP_MS     600000    // a reading this long after the last one is not integrated
#define GAUGE_AVG_SECS        21600    // the discharge average behind 'hours left' (6 h)
#define GAUGE_REST_MIN_OUT_MA   1.0f  // less than this out (charging, a full cell on a power-path charger, USB): no rest
#define GAUGE_REST_LOW_N         3    // ... this many readings in a row; charging (as much going in) ends the rest at once
#define GAUGE_REST_RELAX_MS 7200000UL  // rest only this long after the last charge current (or a gap / boot)
#define GAUGE_REST_MAX_MA        60    // a sample with more going out (a TX burst) is left out of the rest voltage
#define GAUGE_REST_POINT_MS 1800000UL  // a rest point every 30 min of rest
#define GAUGE_REST_MIN_SAMPLES   10    // ... from at least this many samples
#define GAUGE_EST_MIN_DP         20    // percent between two rest points for a capacity sample
#define GAUGE_EST_MAX_AGE_MS 864000000UL   // an older first point (10 days: the counted mAh drift) is replaced
#define GAUGE_EST_MAX_DT      10.0f   // C between the two points: no sample
#define GAUGE_EST_DT_KEEP_MS 259200000UL   // a first point with a temperature no other comes near to is replaced after 3 days
#define GAUGE_EST_W_MAX         200    // weight (percent points) the average keeps: older samples fade
#define GAUGE_EST_MIN_MAH       100
#define GAUGE_EST_MAX_MAH     60000
#define GAUGE_NIGHT_TAU_MS 86400000.0f // the mean night current behind 'days without sun' (24 h of rest)

// The cell chemistry the gauge and the voltage curve go by: 0 = Li-ion / LiPo (default), 1 = LiFePO4
// (a charger that knows it sets it, see BQ25798). One value shared by every file.
inline uint8_t& gaugeChemistry() { static uint8_t chem = 0; return chem; }
#define GAUGE_LFP_FULL_MV      3500
#define GAUGE_LFP_EMPTY_MV     3000
inline uint16_t gaugeFullMv() { return gaugeChemistry() == 1 ? GAUGE_LFP_FULL_MV : GAUGE_FULL_MV; }
inline uint16_t gaugeEmptyMv() { return gaugeChemistry() == 1 ? GAUGE_LFP_EMPTY_MV : GAUGE_EMPTY_MV; }

// resting voltage -> percent (rough: under load the cell reads lower; LiFePO4 is flat in the middle)
static inline float gaugeVoltagePercentF(float mv) {
  static const uint16_t liion[11] = { 3300, 3600, 3690, 3740, 3770, 3790, 3820, 3870, 3920, 4000, 4150 };
  static const uint16_t lfp[11]   = { 3000, 3150, 3200, 3220, 3250, 3260, 3270, 3280, 3300, 3330, 3400 };
  const uint16_t* curve = gaugeChemistry() == 1 ? lfp : liion;
  if (mv <= curve[0]) return 0;
  if (mv >= curve[10]) return 100;
  for (int i = 1; i < 11; i++) {
    if (mv < curve[i]) return (i - 1) * 10 + (mv - curve[i - 1]) * 10.0f / (curve[i] - curve[i - 1]);
  }
  return 100;
}
#if !GAUGE_ESTIMATE
static inline int gaugeVoltagePercent(uint16_t mv) {   // integer only (small flash builds)
  static const uint16_t liion[11] = { 3300, 3600, 3690, 3740, 3770, 3790, 3820, 3870, 3920, 4000, 4150 };
  static const uint16_t lfp[11]   = { 3000, 3150, 3200, 3220, 3250, 3260, 3270, 3280, 3300, 3330, 3400 };
  const uint16_t* curve = gaugeChemistry() == 1 ? lfp : liion;
  if (mv <= curve[0]) return 0;
  if (mv >= curve[10]) return 100;
  for (int i = 1; i < 11; i++) {
    if (mv < curve[i]) return (i - 1) * 10 + (int)(mv - curve[i - 1]) * 10 / (curve[i] - curve[i - 1]);
  }
  return 100;
}
#else
static inline int gaugeVoltagePercent(uint16_t mv) { return (int)gaugeVoltagePercentF(mv); }
#endif

class BatteryGauge {
  uint16_t _capacity;      // mAh, 0 = unknown
  bool     _learnt;        // _capacity came from a full charge down to empty
  float    _charge;        // mAh in the cell, < 0 = unknown
  bool     _since_full_valid;
  float    _since_full;    // net mAh out since the last full charge
  float    _in_today, _out_today, _in_yday, _out_yday;   // mAh
  uint32_t _day;           // day number the 'today' counters belong to
  float    _avg_ma;        // net discharge, averaged
  bool     _have_avg;
  uint32_t _last_ms;
  bool     _have_last;
  uint32_t _full_for_ms;   // how long the 'full' condition has held
  uint16_t _last_mv;
  float    _last_ma;
  bool     _capacity_changed;
  bool     _charger_full;  // only markFull() says full (a charger that terminates by itself)
#if GAUGE_ESTIMATE
  // the estimate from rest points (see the top); times are elapsed sums (no millis() wrap)
  uint32_t _rest_ms;       // since the last charge / external power / gap / first reading (saturates)
  uint32_t _win_ms;        // the current rest window, how long so far
  float    _win_sum;       // mV
  uint16_t _win_n;
  bool     _anc;           // the first point of the next pair
  float    _anc_pct;
  float    _anc_q;         // net mAh out since that point
  uint32_t _anc_age_ms;    // (saturates)
  uint16_t _anc_mv;
  float    _est;           // mAh, 0 = none yet
  float    _est_w;         // weight (percent points)
  uint8_t  _est_n;         // samples taken (up to 255)
  uint8_t  _est_rejects;   // samples in a row left out as far off
  bool     _est_changed;
  bool     _est_hold;      // `battery test` runs
  float    _night_ma;      // mean current out at rest
  uint32_t _night_ms;      // rest behind that mean, up to GAUGE_NIGHT_TAU_MS
  bool     _have_night;
  int32_t  _last_sample;   // the last capacity sample (mAh), 0 none; -1 = one left out, -2 = left out for the temperature
  uint8_t  _rest_low;      // readings in a row under GAUGE_REST_MIN_OUT_MA
  float    _temp_c;        // of the box, now (NAN = not known)
  float    _anc_temp;
#endif

public:
  BatteryGauge() { reset(); }

  void reset() {
    _capacity = 0; _learnt = false;
    _charge = -1; _since_full_valid = false; _since_full = 0;
    _in_today = _out_today = _in_yday = _out_yday = 0;
    _day = 0; _avg_ma = 0; _have_avg = false;
    _last_ms = 0; _have_last = false; _full_for_ms = 0; _last_mv = 0; _last_ma = 0;
    _capacity_changed = false;
    _charger_full = false;
#if GAUGE_ESTIMATE
    _rest_ms = 0; _win_ms = 0; _win_sum = 0; _win_n = 0;
    _anc = false; _anc_pct = _anc_q = 0; _anc_age_ms = 0; _anc_mv = 0;
    _night_ma = 0; _night_ms = 0; _have_night = false; _est_hold = false;
    _est = 0; _est_w = 0; _est_n = 0; _est_rejects = 0; _last_sample = 0;
    _est_changed = false;
    _rest_low = 0; _temp_c = NAN; _anc_temp = NAN;
#endif
  }

  // the capacity the gauge counts with: set by hand or learnt, else the estimate from rest points
  uint16_t effectiveCapacity() const {
#if !GAUGE_ESTIMATE
    return _capacity;
#else
    if (_capacity > 0) return _capacity;
    return _est_n > 0 ? (uint16_t)(_est + 0.5f) : 0;
#endif
  }

#if GAUGE_ESTIMATE
  // ---- the estimate from rest points ----
  uint16_t estimate() const { return _est_n > 0 ? (uint16_t)(_est + 0.5f) : 0; }
  uint8_t estimateSamples() const { return _est_n; }
  uint16_t estimateWeight() const { return (uint16_t)(_est_w + 0.5f); }
  int lastEstimateSample() const { return _last_sample; }
  // a kept estimate (after a restart); n = 0 clears it
  void setEstimate(uint16_t mah, uint16_t weight, uint8_t n) {
    if (n == 0 || mah < GAUGE_EST_MIN_MAH || mah > GAUGE_EST_MAX_MAH || weight == 0) { clearEstimate(); return; }
    _est = mah; _est_w = weight > GAUGE_EST_W_MAX ? GAUGE_EST_W_MAX : weight; _est_n = n; _est_rejects = 0;
  }
  void clearEstimate() {
    if (_capacity == 0 && _est_n > 0) _charge = -1;   // the count was scaled to it: from the voltage again
    _est = 0; _est_w = 0; _est_n = 0; _est_rejects = 0; _last_sample = 0; _anc = false;
    _est_changed = true;
  }
  // a measured capacity (`battery test`, the cell is full now): replaces the estimate, later samples refine it
  void setMeasured(uint16_t mah) {
    setEstimate(mah, GAUGE_EST_W_MAX / 2, 1);
    _est_changed = true;
    if (_capacity == 0) _charge = mah;
  }
  // no samples while `battery test` holds charging off: the mAh out alone are not to be trusted
  void holdEstimate(bool on) { if (on) _anc = false; _est_hold = on; }
  // true once after the estimate changed (the caller saves it)
  bool takeEstimateChanged() { bool c = _est_changed; _est_changed = false; return c; }
  // the first point of the next pair: false = none yet
  bool anchor(uint16_t* mv, uint32_t* age_ms) const {
    if (!_anc) return false;
    *mv = _anc_mv; *age_ms = _anc_age_ms;
    return true;
  }
  // the temperature by the cell, before the readings it belongs to (only its changes count: the chip's own will do)
  void setTemperature(float c) { _temp_c = c; }
  bool resting() const { return _have_last && _rest_ms >= GAUGE_REST_RELAX_MS; }
  // mean current at rest (mA), -1 none yet
  float nightMilliAmps() const { return _have_night ? _night_ma : -1; }
  // days until empty with no sun at the mean night current; -1 unknown
  float daysWithoutSun() const {
    if (!_have_night || _night_ma < 0.5f || effectiveCapacity() == 0 || _charge < 0) return -1;
    float d = _charge / (_night_ma * 24.0f);
    return d > 999 ? 999 : d;
  }
#endif

  // the charger reports the end of a charge (markFull): the voltage + trickle guess is not used
  void setChargerFull(bool on) { _charger_full = on; }

  // a capacity set by hand, or one kept from an earlier learning (learnt = true)
  void setCapacity(uint16_t mah, bool learnt = false) {
    _capacity = mah;
    _learnt = learnt && mah > 0;
    if (_capacity == 0) _charge = -1;
    else if (_charge > _capacity) _charge = _capacity;
  }
  uint16_t capacity() const { return _capacity; }
  bool capacityLearnt() const { return _learnt; }
  // true once after the gauge learnt a new capacity (the caller saves it)
  bool takeCapacityChanged() { bool c = _capacity_changed; _capacity_changed = false; return c; }

  // A reading: the battery voltage and its current (positive = out of the battery).
  // 'day' is a day number (e.g. local clock seconds / 86400, or GAUGE_NO_CLOCK_DAY + uptime days while the clock is
  // not set); the daily counters roll over only when it moves on. A clock that becomes known, is lost again, or is
  // put back (a resync over midnight, a wrong time corrected) is no new day: today's counts go on.
  void update(uint32_t now_ms, uint16_t mv, float discharge_ma, uint32_t day) {
    if (mv < 2000 || mv > 5000) return;   // not a battery reading
    if (day != _day) {
      bool clock_now = day < GAUGE_NO_CLOCK_DAY, clock_before = _day != 0 && _day < GAUGE_NO_CLOCK_DAY;
      if (_day != 0 && clock_now == clock_before && day > _day) {   // the next day (or later: then nothing yesterday)
        _in_yday = day == _day + 1 ? _in_today : 0;
        _out_yday = day == _day + 1 ? _out_today : 0;
        _in_today = _out_today = 0;
        _day = day;
      } else if (_day == 0 || (clock_now && !clock_before) || (clock_now && day + 1 < _day)) {
        _day = day;   // the first reading, the clock just set, or put back days (a wrong time corrected)
      }               // (the clock lost, or a step back over midnight: the day it had stays, no new day after it)
    }
    _last_mv = mv;
    _last_ma = discharge_ma;
    uint16_t cap = effectiveCapacity();
    if (_charge < 0 && cap > 0) _charge = (float)cap * gaugeVoltagePercent(mv) / 100.0f;
#if GAUGE_ESTIMATE
    if (!_have_last) _rest_ms = 0;   // the first reading: the cell may just have been charged
#endif

    if (_have_last) {
      uint32_t dt = now_ms - _last_ms;
      if (dt > GAUGE_MAX_GAP_MS) {
        _since_full_valid = false;
        _full_for_ms = 0;
#if GAUGE_ESTIMATE
        _anc = false;          // the mAh between the points are not known
        _rest_ms = 0;          // nor what the cell did: relax again
        _win_n = 0; _win_sum = 0;
#endif
      } else if (dt > 0) {
        float mah = discharge_ma * (float)dt / 3600000.0f;
        if (mah > 0) _out_today += mah; else _in_today -= mah;
        if (_charge >= 0) {
          _charge -= mah;
          if (_charge < 0) _charge = 0;
          if (cap > 0 && _charge > cap) _charge = cap;
        }
        if (_since_full_valid) _since_full += mah;
#if GAUGE_ESTIMATE
        restSample(dt, mv, discharge_ma, mah);
#endif

        float k = (float)dt / 1000.0f / GAUGE_AVG_SECS;
        if (k > 1) k = 1;
        _avg_ma = _have_avg ? _avg_ma + (discharge_ma - _avg_ma) * k : discharge_ma;
        _have_avg = true;

        // full: top voltage and only a trickle going in, for a while
        float trickle = cap > 0 && cap / 20 > GAUGE_FULL_TRICKLE_MA ? cap / 20 : GAUGE_FULL_TRICKLE_MA;
        if (!_charger_full && mv >= gaugeFullMv() && discharge_ma <= 0 && -discharge_ma < trickle) {
          _full_for_ms += dt;
          if (_full_for_ms >= GAUGE_FULL_SECS * 1000UL) {
            if (cap > 0) _charge = cap;
            _since_full_valid = true;
            _since_full = 0;
          }
        } else {
          _full_for_ms = 0;
        }

        // empty after a full charge: what came out is the capacity (unless set by hand)
        if (mv <= gaugeEmptyMv() && discharge_ma > 0 && _since_full_valid) {
          if ((_capacity == 0 || _learnt) && _since_full > 100 && _since_full < 60000) {
            uint16_t cap = (uint16_t)(_since_full + 0.5f);
            if (cap != _capacity || !_learnt) _capacity_changed = true;
            _capacity = cap;
            _learnt = true;
            _charge = 0;
          }
          _since_full_valid = false;
        }
      }
    }
    _last_ms = now_ms;
    _have_last = true;
  }

  // a charger that saw the charge end ("done"): the cell is full now
  void markFull() {
    uint16_t cap = effectiveCapacity();
    if (cap > 0) _charge = cap;
    _since_full_valid = true;
    _since_full = 0;
  }

  // 0..100; from the counted charge when the capacity is known, else from the voltage; -1 before any reading
  int percent() const {
    uint16_t cap = effectiveCapacity();
    if (cap > 0 && _charge >= 0) {
      int p = (int)(_charge * 100.0f / cap + 0.5f);
      return p < 0 ? 0 : p > 100 ? 100 : p;
    }
    return _last_mv ? gaugeVoltagePercent(_last_mv) : -1;
  }
  bool fromCount() const { return effectiveCapacity() > 0 && _charge >= 0; }

  // hours until empty at the average discharge; -1 unknown, -2 charging on average
  int hoursLeft() const {
    if (!_have_avg) return -1;
    if (_avg_ma < -1.0f) return -2;
    if (_avg_ma < 0.5f || effectiveCapacity() == 0 || _charge < 0) return -1;
    float h = _charge / _avg_ma;
    return h > 9999 ? 9999 : (int)h;
  }
  float averageMilliAmps() const { return _avg_ma; }
  float lastMilliAmps() const { return _last_ma; }
  bool hasReading() const { return _have_last; }
  int inToday() const { return (int)(_in_today + 0.5f); }
  int outToday() const { return (int)(_out_today + 0.5f); }
  int inYesterday() const { return (int)(_in_yday + 0.5f); }
  int outYesterday() const { return (int)(_out_yday + 0.5f); }

private:
#if GAUGE_ESTIMATE
  static uint32_t addSat(uint32_t a, uint32_t b) { return a + b < a ? 0xFFFFFFFFUL : a + b; }

  // one integrated reading, for the rest points and the night current
  void restSample(uint32_t dt, uint16_t mv, float discharge_ma, float mah) {
    if (_anc) { _anc_q += mah; _anc_age_ms = addSat(_anc_age_ms, dt); }
    // charging, a charger at the end of its charge (0 mA, the panel feeds the node) or external power: no rest.
    // At rest the node always takes a few mA out of the cell; one low reading in between is the sensor's noise.
    if (discharge_ma >= GAUGE_REST_MIN_OUT_MA) _rest_low = 0;
    else if (discharge_ma <= -GAUGE_REST_MIN_OUT_MA) _rest_low = GAUGE_REST_LOW_N;   // charging
    else if (_rest_low < GAUGE_REST_LOW_N) _rest_low++;
    if (_rest_low >= GAUGE_REST_LOW_N) {
      _rest_ms = 0;
      _win_ms = 0; _win_n = 0; _win_sum = 0;
      return;
    }
    _rest_ms = addSat(_rest_ms, dt);
    if (_rest_ms < GAUGE_REST_RELAX_MS) { _win_ms = 0; _win_n = 0; _win_sum = 0; return; }
    // at rest: the night current (bursts included: they are part of what the node takes)
    // a plain mean over the first 24 h of rest, then a moving one: started from the first reading alone, a TX burst
    // caught there (100 mA instead of 12) stayed in the mean for days
    _night_ms = addSat(_night_ms, dt);
    if (_night_ms > (uint32_t)GAUGE_NIGHT_TAU_MS) _night_ms = (uint32_t)GAUGE_NIGHT_TAU_MS;
    float k = (float)dt / _night_ms;
    _night_ma += (discharge_ma - _night_ma) * (k > 1 ? 1 : k);
    _have_night = true;
    if (gaugeChemistry() == 1) return;   // LiFePO4: the curve is too flat (10 mV per 10 %) for points
    if (discharge_ma <= GAUGE_REST_MAX_MA) { _win_sum += mv; _win_n++; }
    _win_ms += dt;
    if (_win_ms >= GAUGE_REST_POINT_MS) {
      if (_win_n >= GAUGE_REST_MIN_SAMPLES) restPoint(_win_sum / _win_n);
      _win_ms = 0; _win_n = 0; _win_sum = 0;
    }
  }

  void restPoint(float mv) {
    float pct = gaugeVoltagePercentF(mv);
    if (_est_hold) return;
    if (pct >= 99.5f || pct <= 0.5f) return;   // the curve's flat ends (a cell resting at 4.17 V reads 100 %): no point
    if (_anc && _anc_age_ms <= GAUGE_EST_MAX_AGE_MS) {
      float dp = _anc_pct - pct, dq = _anc_q;
      if (dp > -GAUGE_EST_MIN_DP && dp < GAUGE_EST_MIN_DP) return;   // too close: keep the first point
      if (fabsf(_temp_c - _anc_temp) >= GAUGE_EST_MAX_DT) {   // (false when one is not known)
        _last_sample = -2;
        if (_anc_age_ms < GAUGE_EST_DT_KEEP_MS) return;   // a cold night: the first point waits for one like its own
        setAnchor(mv, pct);                               // the weather has changed: from here on
        return;
      }
      float w = dp < 0 ? -dp : dp;
      float s = dq * 100.0f / dp;
      bool in_range = s >= GAUGE_EST_MIN_MAH && s <= GAUGE_EST_MAX_MAH;
      bool far = _est_n >= 3 && (s >= _est * 3 || s * 3 <= _est);
      if (in_range && far && _est_rejects >= 2) {   // the third far one in a row: other cells, start again from it
        _est_n = 0; _est_w = 0; far = false;
      }
      if (in_range && !far) {
        uint16_t old_cap = effectiveCapacity();
        if (_est_n == 0) _est = s; else _est += (s - _est) * w / (_est_w + w);
        _est_w += w;
        if (_est_w > GAUGE_EST_W_MAX) _est_w = GAUGE_EST_W_MAX;
        if (_est_n < 255) _est_n++;
        _est_rejects = 0;
        _last_sample = (int32_t)(s + 0.5f);
        _est_changed = true;
        if (_capacity == 0) {   // the estimate is what the gauge counts with
          uint16_t cap = effectiveCapacity();
          if (old_cap > 0 && _charge >= 0) _charge = _charge * cap / old_cap;   // the same share of a different size
          else _charge = cap * pct / 100.0f;   // from the window's mean resting voltage
          if (_charge > cap) _charge = cap;
        }
      } else {
        if (in_range && _est_rejects < 255) _est_rejects++;
        _last_sample = -1;   // wrong sign (the count drifted) or far off: left out
      }
    }
    setAnchor(mv, pct);
  }

  void setAnchor(float mv, float pct) {
    _anc = true; _anc_pct = pct; _anc_q = 0; _anc_age_ms = 0; _anc_mv = (uint16_t)(mv + 0.5f); _anc_temp = _temp_c;
  }
#endif
};
