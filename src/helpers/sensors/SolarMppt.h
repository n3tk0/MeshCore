#pragma once

#include <stdint.h>
#include <math.h>
#include <stdio.h>

// Panel voltage set-point control for a CN3791 buck MPPT charger (xiao-solar-lite v0.6.4). Its MPPT pin has the
// 300k/100k divider from VIN and, through R6 (100k), a node with 1 uF that an N-MOSFET (driven by the PWM pin)
// pulls to GND through R7 (100k):
//
//   Vdef = Vref * (1 + Rtop/Rbot),   Vset = Vdef + Vref * Rtop * D / (Rsw + D * Rser),   D = share of time high
//
// With the defaults Vset = 4.82 V + 3.615 V * D / (1 + D): the pin low leaves 4.82 V, a HIGHER duty is a HIGHER
// set-point, 100 % is 6.63 V. The set-point is the voltage at the charger (VIN), which is what the panel sensor
// reads; the panel itself sits 0.05 .. 0.2 V higher. "Released" = the pin driven low (never hi-Z: a pull-up on
// the radio board's D0 would open the MOSFET). PWM of about 1 kHz: far faster PWM is offset by the capacitance of
// the MOSFET's drain (about 2.5 us with 100k).
//
// This class is the logic only (no pins, no I2C): the caller measures the panel (voltage, current) and drives the
// pin from driven() / pwmCounts(). It is a perturb & observe tracker on the panel power, with a scan over the
// whole range to find the best point (a 5 V or a 6 V panel): at the first real sun after boot or a dark period,
// then hourly. All steps are in volts.
#ifndef SOLAR_MPPT_R_TOP
#define SOLAR_MPPT_R_TOP   300000   // R4: VIN to the MPPT pin
#endif
#ifndef SOLAR_MPPT_R_BOT
#define SOLAR_MPPT_R_BOT   100000   // R5: MPPT pin to GND
#endif
#ifndef SOLAR_MPPT_R_SER
#define SOLAR_MPPT_R_SER   100000   // R6: MPPT pin to the filtered node
#endif
#ifndef SOLAR_MPPT_R_SW
#define SOLAR_MPPT_R_SW    100000   // R7: the filtered node to the MOSFET's drain
#endif
#ifndef SOLAR_MPPT_VREF
#define SOLAR_MPPT_VREF    1.205f   // the CN3791's MPPT pin regulation voltage
#endif
#ifndef SOLAR_MPPT_V_MIN
#define SOLAR_MPPT_V_MIN   4.85f    // the set-point stays in this range
#endif
#ifndef SOLAR_MPPT_V_MAX
#define SOLAR_MPPT_V_MAX   6.60f
#endif
#define SOLAR_MPPT_PWM_TOP 1000     // PWM steps per period (the caller: a 1 MHz count, 1 kHz)

#define SOLAR_MPPT_MODE_AUTO   0
#define SOLAR_MPPT_MODE_OFF    1
#define SOLAR_MPPT_MODE_FIXED  2

#define SOLAR_MPPT_STEP_MS        10000UL   // between two steps of the tracker
#define SOLAR_MPPT_RETRY_MS       60000UL   // between two looks at the panel while the pin is released
#define SOLAR_MPPT_STEP_V         0.10f     // one step of the tracker
#define SOLAR_MPPT_FLAT_REL       0.005f    // a power change under this (and under FLAT_W) is none
#define SOLAR_MPPT_FLAT_W         0.003f
// VIN this far over the set-point: the charger is not holding the panel there (it takes less than the panel gives:
// constant voltage, its current limit, full), so the set-point changes nothing and the tracker stays where it is
#define SOLAR_MPPT_UNREG_V        0.40f
#define SOLAR_MPPT_MIN_W          0.05f     // under this the panel gives nothing: no sun
#define SOLAR_MPPT_START_W        0.10f     // released: tracking starts again above this ...
#define SOLAR_MPPT_START_A        0.020f    // ... and this
#define SOLAR_MPPT_DONE_A         0.010f    // under this the charger is done (or there is no sun)
#define SOLAR_MPPT_BATT_MARGIN_V  0.10f     // panel under battery + this: no sun

// charge current limit (`charger ichg`): the CN3791 sets its own maximum with the sense resistor (120 mV / RCS);
// a lower limit is kept by moving the panel point up (off the power peak) while the battery takes more
#ifndef SOLAR_MPPT_ICHG_HW_MA
#define SOLAR_MPPT_ICHG_HW_MA     600       // xiao-solar-lite v0.6: 120 mV / (2 x 100 mOhm in series)
#endif
#define SOLAR_MPPT_ICHG_MIN_MA    100
#define SOLAR_MPPT_LIMIT_HYST_MA  30        // limited: P&O again only under limit - this
#define SOLAR_MPPT_LIMIT_FAR_MA   50        // over limit + this: big steps
#define SOLAR_MPPT_LIMIT_STEP_V   0.05f     // the step up near the limit (far over it: SOLAR_MPPT_STEP_V)

// scan: the set-point from the top down in steps (the last one at V_MIN), then the point it started from again
#define SOLAR_MPPT_SCAN_MS        2000UL    // per point
#define SOLAR_MPPT_SCAN_STEP_V    0.2f
#define SOLAR_MPPT_SCAN_POINTS    ((int)((SOLAR_MPPT_V_MAX - SOLAR_MPPT_V_MIN) / SOLAR_MPPT_SCAN_STEP_V + 0.999f) + 1)
#define SOLAR_MPPT_SCAN_MAX_POINTS 16
#define SOLAR_MPPT_SCAN_W         0.20f     // automatic scans only with at least this from the panel
#define SOLAR_MPPT_SCAN_DARK_MS   1800000UL // no sun this long: scan again at the next sun
#define SOLAR_MPPT_SCAN_PERIOD_MS 3600000UL // then once an hour
#define SOLAR_MPPT_SCAN_RETRY_MS  600000UL  // after a scan that was thrown away ...
#define SOLAR_MPPT_SCAN_RETRIES   3         // ... this many times, then the hourly pace
#define SOLAR_MPPT_SCAN_DRIFT_PCT 20        // the start point measured again at the end: more change = clouds
#define SOLAR_MPPT_SCAN_GROW      4         // power this many times the last scan's best: one more scan
#define SOLAR_MPPT_SCAN_GROW_MS   60000UL   // ... not sooner than this after it
#define SOLAR_MPPT_TIE_PCT        3         // scan points within this of the best count as equal ...
#define SOLAR_MPPT_TIE_SPAN_V     1.0f      // ... equal over more than this (or with VIN off the set-point): flat,
                                            // not a peak: the lowest of them

class SolarMppt {
public:
  enum State : uint8_t { ST_OFF, ST_FIXED, ST_TRACKING, ST_RELEASED, ST_NO_SENSOR };

  // ---- the set-point <-> duty maths ----
  // with the pin low (duty 0)
  static float defaultSetpoint() {
    return SOLAR_MPPT_VREF * (1.0f + (float)SOLAR_MPPT_R_TOP / (float)SOLAR_MPPT_R_BOT);
  }
  static float setpointForDuty(float duty) {
    if (!(duty > 0.0f)) duty = 0.0f;   // also NaN
    if (duty > 1.0f) duty = 1.0f;
    return defaultSetpoint() + SOLAR_MPPT_VREF * (float)SOLAR_MPPT_R_TOP * duty
                               / ((float)SOLAR_MPPT_R_SW + duty * (float)SOLAR_MPPT_R_SER);
  }
  static float clampSetpoint(float v) {
    if (!(v >= SOLAR_MPPT_V_MIN)) return SOLAR_MPPT_V_MIN;   // also NaN
    return v > SOLAR_MPPT_V_MAX ? SOLAR_MPPT_V_MAX : v;
  }
  static float dutyForSetpoint(float v) {
    float x = (clampSetpoint(v) - defaultSetpoint()) / (SOLAR_MPPT_VREF * (float)SOLAR_MPPT_R_TOP);   // D / (Rsw + D Rser)
    float d = x * (float)SOLAR_MPPT_R_SW / (1.0f - x * (float)SOLAR_MPPT_R_SER);
    if (!(d > 0.0f)) return 0.0f;
    return d > 1.0f ? 1.0f : d;
  }

  // ---- mode (persisted by the caller) ----
  uint8_t mode() const { return _mode; }
  float fixedVolts() const { return _fixed_v; }
  void setAuto() { _mode = SOLAR_MPPT_MODE_AUTO; resetTracker(); }   // scans at the next real sun
  void setOff() { _mode = SOLAR_MPPT_MODE_OFF; _driven = false; endLimitAndScan(); }
  void setFixed(float volts) {
    endLimitAndScan();
    _mode = SOLAR_MPPT_MODE_FIXED;
    _fixed_v = clampSetpoint(volts);
    _v = _fixed_v;
    _driven = true;
    _due_now = true;   // look at the panel at once: no sun releases the pin
  }
  // charge current limit, mA: SOLAR_MPPT_ICHG_HW_MA = none (the CN3791's own); kept only in auto mode
  uint16_t ichg() const { return _ichg_ma; }
  void setIchg(int ma) {
    if (ma < SOLAR_MPPT_ICHG_MIN_MA) ma = SOLAR_MPPT_ICHG_MIN_MA;
    if (ma > SOLAR_MPPT_ICHG_HW_MA) ma = SOLAR_MPPT_ICHG_HW_MA;
    _ichg_ma = (uint16_t)(ma / 10 * 10);
    if (!limitSet()) { _limiting = false; _limit_stuck = false; }
  }
  bool limitSet() const { return _ichg_ma < SOLAR_MPPT_ICHG_HW_MA; }
  bool limiting() const { return _limiting; }        // the set-point is held up for the limit now
  bool limitStuck() const { return _limit_stuck; }   // at the highest set-point and still over the limit
  // the battery current is wanted with each update() (an extra read): a limit is set and could act
  bool wantsBatteryCurrent() const { return limitSet() && _mode == SOLAR_MPPT_MODE_AUTO && _driven && !_scanning; }

  // from the saved file: [mode][volts in mV, 2 bytes LE][ichg mA, 2 bytes LE]; the old 3-byte file has no limit
  static const int FILE_LEN = 5;
  static const int FILE_LEN_OLD = 3;
  void toFile(uint8_t* out) const {
    uint16_t mv = (uint16_t)lroundf(_fixed_v * 1000.0f);
    out[0] = _mode;
    out[1] = (uint8_t)(mv & 0xFF);
    out[2] = (uint8_t)(mv >> 8);
    out[3] = (uint8_t)(_ichg_ma & 0xFF);
    out[4] = (uint8_t)(_ichg_ma >> 8);
  }
  bool fromFile(const uint8_t* in, int len) {
    if (len < FILE_LEN_OLD || in[0] > SOLAR_MPPT_MODE_FIXED) return false;
    uint16_t ma = len >= FILE_LEN ? (uint16_t)(in[3] | (in[4] << 8)) : SOLAR_MPPT_ICHG_HW_MA;
    if (ma < SOLAR_MPPT_ICHG_MIN_MA || ma > SOLAR_MPPT_ICHG_HW_MA) return false;
    float v = ((uint16_t)(in[1] | (in[2] << 8))) / 1000.0f;
    setIchg(ma);
    // a fixed point saved for another range (older firmware: 4.6 .. 6.9 V) is kept at the nearest end
    if (in[0] == SOLAR_MPPT_MODE_FIXED || (v >= SOLAR_MPPT_V_MIN && v <= SOLAR_MPPT_V_MAX)) _fixed_v = clampSetpoint(v);
    if (in[0] == SOLAR_MPPT_MODE_OFF) setOff();
    else if (in[0] == SOLAR_MPPT_MODE_FIXED) setFixed(_fixed_v);
    else setAuto();
    return true;
  }

  // ---- what the pin does now ----
  bool driven() const { return _driven; }   // false: released = the pin driven low (the default set-point)
  float duty() const { return _driven ? dutyForSetpoint(_v) : 0.0f; }   // 0..1
  uint16_t pwmCounts() const { return (uint16_t)lroundf(duty() * SOLAR_MPPT_PWM_TOP); }
  float setpoint() const { return _driven ? _v : defaultSetpoint(); }
  State state() const {
    if (_mode == SOLAR_MPPT_MODE_OFF) return ST_OFF;
    if (_mode == SOLAR_MPPT_MODE_FIXED) return ST_FIXED;
    if (_no_sensor) return ST_NO_SENSOR;
    return _driven ? ST_TRACKING : ST_RELEASED;
  }
  static const char* stateName(State s) {
    switch (s) {
      case ST_OFF: return "off";
      case ST_FIXED: return "fixed";
      case ST_TRACKING: return "tracking";
      case ST_NO_SENSOR: return "released (no panel sensor)";
      default: return "released";
    }
  }
  const char* releaseReason() const { return _reason; }

  // the last panel reading (see update())
  bool hasPanel() const { return _have_panel; }
  float panelV() const { return _pv; }
  float panelA() const { return _pa; }
  float panelW() const { return _pv * _pa; }

  // ---- timing ----
  // true when the caller should measure the panel and call update() (millis wrap safe)
  bool due(uint32_t now) const { return _due_now || (int32_t)(now - _next_ms) >= 0; }

  // The panel could not be read (no sensor, off, I2C errors): in auto the pin is released.
  void panelUnavailable(uint32_t now, bool no_sensor) {
    _have_panel = false;
    endLimitAndScan();
    _no_sensor = no_sensor;
    _due_now = false;
    _next_ms = now + (_mode == SOLAR_MPPT_MODE_AUTO && _driven ? SOLAR_MPPT_STEP_MS : SOLAR_MPPT_RETRY_MS);
    if (_mode == SOLAR_MPPT_MODE_AUTO) release("panel not readable");
    else if (_mode == SOLAR_MPPT_MODE_FIXED) { _driven = true; _reason = ""; }   // no way to tell the sun: keep driving
  }

  // ---- scan ----
  // false: not tracking now (auto, pin driven, a panel reading) or a scan is already running
  bool scanStart(uint32_t now) {
    if (_mode != SOLAR_MPPT_MODE_AUTO || !_driven || !_have_panel || _scanning) return false;
    _retries = 0;
    _grow_used = false;
    beginScan(now, panelW());
    _due_now = false;
    return true;
  }
  bool scanning() const { return _scanning; }
  // "scan 5/11, ~14s left 6.6:0.00 ..." / "scan 12m ago: best 5.60V 1.23W; 6.6:0.40 6.4:0.81 ..." /
  // "scan failed: clouds 3m ago" / "scan: none yet"; a failure after a good scan is noted at the end
  int formatScan(char* out, int max, uint32_t now) const {
    int n;
    int pts = SOLAR_MPPT_SCAN_POINTS;
    const uint16_t* mw = _table;
    if (_scanning) {
      int k = _scan_i < SOLAR_MPPT_SCAN_POINTS ? _scan_i + 1 : SOLAR_MPPT_SCAN_POINTS + 1;
      n = snprintf(out, max, "scan %d/%d, ~%ds left", k, SOLAR_MPPT_SCAN_POINTS + 1,
                   (int)((SOLAR_MPPT_SCAN_POINTS + 1 - _scan_i) * SOLAR_MPPT_SCAN_MS / 1000));
      pts = _scan_i < SOLAR_MPPT_SCAN_POINTS ? _scan_i : SOLAR_MPPT_SCAN_POINTS;
      mw = _work;
    } else if (!_scan_have) {
      if (!_scan_fail) return snprintf(out, max, "scan: none yet");
      return snprintf(out, max, "scan failed: %s %um ago", failText(), (unsigned)((now - _scan_ms) / 60000UL));
    } else {
      n = snprintf(out, max, "scan %um ago: best %d.%02dV %d.%02dW;", (unsigned)((now - _good_ms) / 60000UL),
                   x100i(_scan_best_v), x100f(_scan_best_v), _scan_best_mw / 1000, _scan_best_mw % 1000 / 10);
    }
    for (int i = 0; i < pts && n > 0 && n < max; i++) {
      int cv = (int)lroundf(scanVolts(i) * 100.0f);
      if (cv % 10) n += snprintf(out + n, max - n, " %d.%02d:%d.%02d", cv / 100, cv % 100, mw[i] / 1000, mw[i] % 1000 / 10);
      else n += snprintf(out + n, max - n, " %d.%d:%d.%02d", cv / 100, cv % 100 / 10, mw[i] / 1000, mw[i] % 1000 / 10);
    }
    if (!_scanning && _scan_fail && n > 0 && n < max) {
      char note[32];
      int k = snprintf(note, sizeof(note), "; then failed: %s", failText());
      if (k > 0 && n + k < max) n += snprintf(out + n, max - n, "%s", note);
    }
    return n < max ? n : max - 1;
  }
  static float scanVolts(int i) {
    float v = SOLAR_MPPT_V_MAX - SOLAR_MPPT_SCAN_STEP_V * i;
    return v > SOLAR_MPPT_V_MIN + 0.001f ? v : SOLAR_MPPT_V_MIN;
  }

  // One measurement of the panel (volts and amps at the charger input) and the battery (volts, 0: not known;
  // amps, + = charging, NaN: not read).
  void update(uint32_t now, float panel_v, float panel_a, float batt_v, float batt_a = NAN) {
    _no_sensor = false;
    _due_now = false;
    if (!(panel_v >= 0.0f) || !(panel_a > -1000.0f)) {   // NaN
      panelUnavailable(now, false);
      return;
    }
    _pv = panel_v;
    _pa = panel_a < 0 ? 0 : panel_a;
    _have_panel = true;
    float p = _pv * _pa;
    bool no_sun = p < SOLAR_MPPT_MIN_W || (batt_v > 0 && _pv < batt_v + SOLAR_MPPT_BATT_MARGIN_V);
    if (_mode == SOLAR_MPPT_MODE_FIXED) {
      // as in auto: the pin is released without sun (same limits and hysteresis), the fixed value comes back with it
      if (_driven && no_sun) {
        _driven = false;
        _reason = "no sun";
      } else if (!_driven && !no_sun && p >= SOLAR_MPPT_START_W) {
        _driven = true;
        _reason = "";
      }
      _next_ms = now + SOLAR_MPPT_RETRY_MS;
      return;
    }
    if (_mode != SOLAR_MPPT_MODE_AUTO) {
      _next_ms = now + SOLAR_MPPT_RETRY_MS;   // only for the display
      return;
    }

    if (_scanning) {   // no release while scanning: the top points may be above the panel's open voltage
      scanStep(now, p);
      return;
    }
    noteDark(now, no_sun);
    bool done = _pa < SOLAR_MPPT_DONE_A;
    if (_driven) {
      if (no_sun || done) {
        release(no_sun ? "no sun" : "charge done");
        _next_ms = now + SOLAR_MPPT_RETRY_MS;
        return;
      }
      if (limitSet() && batt_a == batt_a && limitStep(now, batt_a)) return;   // batt_a NaN: not read, P&O
      _next_ms = now + SOLAR_MPPT_STEP_MS;
      if (_pv > _v + SOLAR_MPPT_UNREG_V) {   // the charger takes less than there is: nothing to track
        _have_last = false;
        return;
      }
      if (scanWanted(now, p)) {
        beginScan(now, p);
        return;
      }
      if (_have_last) {
        float tol = _last_p * SOLAR_MPPT_FLAT_REL;
        if (tol < SOLAR_MPPT_FLAT_W) tol = SOLAR_MPPT_FLAT_W;
        // worse, or no difference: the other way (on a flat curve the point rocks in place, it does not walk off)
        if (p <= _last_p + tol) _dir = -_dir;
      }
      _last_p = p;
      _have_last = true;
      step();
      return;
    }

    // released: sun and a charge going on -> take over at the lowest point, next to the one the pin low gave
    if (!no_sun && p >= SOLAR_MPPT_START_W && _pa >= SOLAR_MPPT_START_A) {
      _driven = true;
      _v = SOLAR_MPPT_V_MIN;
      _last_p = p;      // the power at the default point is the first reference
      _have_last = true;
      _reason = "";
      _dir = 1;
      step();
      _next_ms = now + SOLAR_MPPT_STEP_MS;
    } else {
      _reason = no_sun ? "no sun" : "charge done";
      _next_ms = now + SOLAR_MPPT_RETRY_MS;
    }
  }

private:
  void release(const char* why) {
    _driven = false;
    _have_last = false;
    _reason = why;
    endLimitAndScan();
  }
  void resetTracker() {
    _driven = false;
    _have_last = false;
    _dir = 1;
    _due_now = true;   // look at the panel at once
    _reason = "";
    _scan_armed = true;
    _retries = 0;
    endLimitAndScan();
  }
  void endLimitAndScan() {
    _scanning = false;   // an unfinished scan stays due: again when tracking
    _limiting = false;
    _limit_stuck = false;
  }
  void step() {
    // at the end of the range: back, at once (a step that does not move compares as flat and would turn again)
    if (clampSetpoint(_v + _dir * SOLAR_MPPT_STEP_V) == _v) _dir = -_dir;
    _v = clampSetpoint(_v + _dir * SOLAR_MPPT_STEP_V);
  }
  // true: the limit decided this step (the set-point went up, or is held); false: P&O as usual
  bool limitStep(uint32_t now, float batt_a) {
    float lim = _ichg_ma / 1000.0f;
    if (batt_a > lim) {
      float s = batt_a > lim + SOLAR_MPPT_LIMIT_FAR_MA / 1000.0f ? SOLAR_MPPT_STEP_V : SOLAR_MPPT_LIMIT_STEP_V;
      float c = clampSetpoint(_v + s);   // a higher set-point: off the peak towards the open voltage, less current
      _limit_stuck = c == _v;
      _v = c;
    } else if (!(_limiting && batt_a > lim - SOLAR_MPPT_LIMIT_HYST_MA / 1000.0f)) {
      if (_limiting) { _dir = -1; _have_last = false; }   // back to P&O, first towards the peak (lower volts)
      _limiting = false;
      _limit_stuck = false;
      return false;
    }
    _limiting = true;
    _have_last = false;
    _next_ms = now + SOLAR_MPPT_STEP_MS;
    return true;
  }
  // a long time without sun (night): scan again when it is back
  void noteDark(uint32_t now, bool no_sun) {
    if (!no_sun) { _dark = false; return; }
    if (!_dark) { _dark = true; _dark_ms = now; }
    else if ((uint32_t)(now - _dark_ms) >= SOLAR_MPPT_SCAN_DARK_MS) {
      _scan_armed = true;
      _retries = 0;
    }
  }
  // an automatic scan now? (tracking, the charger holding the panel, not limited)
  bool scanWanted(uint32_t now, float p) {
    if (p < SOLAR_MPPT_SCAN_W) return false;
    uint32_t since = now - _scan_ms;
    if (_scan_armed || since >= _scan_wait) {
      _grow_used = false;
      return true;
    }
    if (!_grow_used && _scan_have && since >= SOLAR_MPPT_SCAN_GROW_MS && p * 1000.0f >= (float)SOLAR_MPPT_SCAN_GROW * _scan_best_mw) {
      _grow_used = true;
      return true;
    }
    return false;
  }
  void beginScan(uint32_t now, float ref_w) {
    _scanning = true;
    _scan_i = 0;
    _limiting = false;
    _limit_stuck = false;
    _ref_v = _v;
    _ref_w = ref_w;
    _unheld = 0;
    _v = scanVolts(0);
    _next_ms = now + SOLAR_MPPT_SCAN_MS;
  }
  void scanStep(uint32_t now, float p) {
    if (_scan_i < SOLAR_MPPT_SCAN_POINTS) {
      float mw = p * 1000.0f;
      _work[_scan_i] = (uint16_t)(mw > 65535.0f ? 65535.0f : mw);
      if (_pv > _v + SOLAR_MPPT_UNREG_V && _pa >= SOLAR_MPPT_DONE_A) _unheld |= (uint16_t)(1 << _scan_i);
      ++_scan_i;
      _v = _scan_i < SOLAR_MPPT_SCAN_POINTS ? scanVolts(_scan_i) : _ref_v;   // last: the start point again
      _next_ms = now + SOLAR_MPPT_SCAN_MS;
      return;
    }
    scanFinish(now, p);
  }
  void scanFinish(uint32_t now, float ref_again) {
    int best = 0;
    for (int i = 1; i < SOLAR_MPPT_SCAN_POINTS; i++) if (_work[i] > _work[best]) best = i;
    float hi = ref_again > _ref_w ? ref_again : _ref_w;
    float diff = ref_again > _ref_w ? ref_again - _ref_w : _ref_w - ref_again;
    _scan_fail = 0;
    if (_work[best] < (uint16_t)(SOLAR_MPPT_MIN_W * 1000.0f)) _scan_fail = SCAN_FAIL_DARK;
    else if (diff * 100.0f > hi * SOLAR_MPPT_SCAN_DRIFT_PCT && diff > 0.02f) _scan_fail = SCAN_FAIL_CLOUDS;
    _scanning = false;
    _scan_armed = false;
    _scan_ms = now;
    if (_scan_fail) {
      _v = _ref_v;   // back where it was
      if (_retries < SOLAR_MPPT_SCAN_RETRIES) { _retries++; _scan_wait = SOLAR_MPPT_SCAN_RETRY_MS; }
      else _scan_wait = SOLAR_MPPT_SCAN_PERIOD_MS;
    } else {
      // near ties: on a peak the best one. A flat curve (the charger limits: equal over a wide span, or VIN not
      // held at the set-point): the lowest of them, which every panel can still hold when the light drops
      uint16_t tie = _work[best] - (uint16_t)((uint32_t)_work[best] * SOLAR_MPPT_TIE_PCT / 100);
      bool unheld = false;
      int first = -1, last = -1;   // indices from the top down: last = the lowest volts
      for (int i = 0; i < SOLAR_MPPT_SCAN_POINTS; i++) {
        if (_work[i] >= tie) {
          if (first < 0) first = i;
          last = i;
          if (_unheld & (1 << i)) unheld = true;
        }
      }
      int pick = unheld || scanVolts(first) - scanVolts(last) > SOLAR_MPPT_TIE_SPAN_V + 0.001f ? last : best;
      _v = scanVolts(pick);
      for (int i = 0; i < SOLAR_MPPT_SCAN_POINTS; i++) _table[i] = _work[i];
      _scan_best_v = _v;
      _scan_best_mw = _work[best];
      _scan_have = true;
      _good_ms = now;
      _retries = 0;
      _scan_wait = SOLAR_MPPT_SCAN_PERIOD_MS;
    }
    _have_last = false;   // P&O from here
    _dir = 1;
    _next_ms = now + SOLAR_MPPT_STEP_MS;
  }
  const char* failText() const { return _scan_fail == SCAN_FAIL_CLOUDS ? "clouds" : "too dark"; }
  static int x100i(float v) { return (int)lroundf(v * 100.0f) / 100; }
  static int x100f(float v) { return (int)lroundf(v * 100.0f) % 100; }

  static const uint8_t SCAN_FAIL_DARK = 1, SCAN_FAIL_CLOUDS = 2;

  uint8_t _mode = SOLAR_MPPT_MODE_AUTO;
  float _fixed_v = 5.5f;
  bool _driven = false;
  float _v = SOLAR_MPPT_V_MIN;   // the set-point while driven
  int8_t _dir = 1;
  bool _have_last = false;
  float _last_p = 0;
  uint32_t _next_ms = 0;
  bool _due_now = true;   // first look at once (and after a mode change: no millis() here)
  bool _have_panel = false;
  bool _no_sensor = false;
  float _pv = 0, _pa = 0;
  const char* _reason = "";
  uint16_t _ichg_ma = SOLAR_MPPT_ICHG_HW_MA;
  bool _limiting = false, _limit_stuck = false;
  bool _scanning = false, _scan_have = false;
  bool _scan_armed = true;       // boot, dark period, `vin mppt`: scan at the next real sun
  bool _grow_used = false;
  bool _dark = false;
  uint8_t _scan_i = 0, _scan_fail = 0, _retries = 0;
  uint32_t _scan_ms = 0, _scan_wait = SOLAR_MPPT_SCAN_PERIOD_MS, _good_ms = 0, _dark_ms = 0;
  float _scan_best_v = 0, _ref_v = 0, _ref_w = 0;
  uint16_t _scan_best_mw = 0, _unheld = 0;   // bit i: VIN was not on the set-point at scan point i
  uint16_t _work[SOLAR_MPPT_SCAN_MAX_POINTS] = {0};    // the running scan
  uint16_t _table[SOLAR_MPPT_SCAN_MAX_POINTS] = {0};   // the last good one
};

static_assert(SOLAR_MPPT_SCAN_POINTS <= SOLAR_MPPT_SCAN_MAX_POINTS, "SOLAR_MPPT_V_MIN..V_MAX: too wide for the scan");
