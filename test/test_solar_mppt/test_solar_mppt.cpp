#include <gtest/gtest.h>
#include <string.h>

#include <helpers/sensors/SolarMppt.h>

#define VDEF 4.82f

TEST(SolarMppt, SetpointMathMatchesTheBoard) {
  EXPECT_NEAR(SolarMppt::defaultSetpoint(), 4.82f, 0.001f);        // pin low
  EXPECT_NEAR(SolarMppt::setpointForDuty(0.0f), 4.82f, 0.001f);
  EXPECT_NEAR(SolarMppt::setpointForDuty(1.0f), 6.6275f, 0.001f);
  // the board's table: duty -> VIN
  EXPECT_NEAR(SolarMppt::setpointForDuty(0.052f), 5.0f, 0.005f);
  EXPECT_NEAR(SolarMppt::setpointForDuty(0.232f), 5.5f, 0.005f);
  EXPECT_NEAR(SolarMppt::setpointForDuty(0.485f), 6.0f, 0.005f);
  EXPECT_NEAR(SolarMppt::setpointForDuty(0.868f), 6.5f, 0.005f);
  for (int i = 0; i < 1000; i++) {   // a higher duty is a higher set-point, everywhere
    EXPECT_GT(SolarMppt::setpointForDuty((i + 1) / 1000.0f), SolarMppt::setpointForDuty(i / 1000.0f));
  }
  EXPECT_NEAR(SolarMppt::setpointForDuty(NAN), 4.82f, 0.001f);
}

TEST(SolarMppt, DutyForSetpointRoundTripsAndClamps) {
  float last = -1;
  for (float v = SOLAR_MPPT_V_MIN; v <= SOLAR_MPPT_V_MAX; v += 0.01f) {
    float d = SolarMppt::dutyForSetpoint(v);
    EXPECT_GT(d, last);
    last = d;
    EXPECT_NEAR(SolarMppt::setpointForDuty(d), v, 0.001f);
    // and after rounding to PWM steps: a few mV
    EXPECT_NEAR(SolarMppt::setpointForDuty(lroundf(d * SOLAR_MPPT_PWM_TOP) / (float)SOLAR_MPPT_PWM_TOP), v, 0.003f);
  }
  EXPECT_NEAR(SolarMppt::setpointForDuty(SolarMppt::dutyForSetpoint(9.0f)), SOLAR_MPPT_V_MAX, 0.001f);
  EXPECT_NEAR(SolarMppt::setpointForDuty(SolarMppt::dutyForSetpoint(1.0f)), SOLAR_MPPT_V_MIN, 0.001f);
  EXPECT_NEAR(SolarMppt::setpointForDuty(SolarMppt::dutyForSetpoint(NAN)), SOLAR_MPPT_V_MIN, 0.001f);
}

TEST(SolarMppt, FixedAndOffModes) {
  SolarMppt m;
  m.setFixed(6.0f);
  EXPECT_TRUE(m.driven());
  EXPECT_EQ(m.state(), SolarMppt::ST_FIXED);
  EXPECT_NEAR(m.setpoint(), 6.0f, 0.001f);
  EXPECT_NEAR(m.pwmCounts(), 485, 1);
  m.update(0, 6.0f, 0.5f, 3.9f);   // measuring does not move a fixed point
  EXPECT_NEAR(m.setpoint(), 6.0f, 0.001f);
  m.setFixed(99.0f);
  EXPECT_NEAR(m.fixedVolts(), SOLAR_MPPT_V_MAX, 0.001f);
  m.setOff();
  EXPECT_FALSE(m.driven());
  EXPECT_EQ(m.state(), SolarMppt::ST_OFF);
  EXPECT_EQ(m.pwmCounts(), 0);
  EXPECT_NEAR(m.setpoint(), VDEF, 0.001f);
}

TEST(SolarMppt, FileRoundTripAndOldValues) {
  SolarMppt a, b;
  uint8_t raw[SolarMppt::FILE_LEN];
  a.setFixed(5.5f);
  a.toFile(raw);
  EXPECT_TRUE(b.fromFile(raw, sizeof(raw)));
  EXPECT_EQ(b.mode(), SOLAR_MPPT_MODE_FIXED);
  EXPECT_NEAR(b.fixedVolts(), 5.5f, 0.001f);
  a.setOff();
  a.toFile(raw);
  EXPECT_TRUE(b.fromFile(raw, sizeof(raw)));
  EXPECT_EQ(b.mode(), SOLAR_MPPT_MODE_OFF);
  a.setAuto();
  a.toFile(raw);
  EXPECT_TRUE(b.fromFile(raw, sizeof(raw)));
  EXPECT_EQ(b.mode(), SOLAR_MPPT_MODE_AUTO);
  uint8_t bad[3] = {7, 0, 0};
  EXPECT_FALSE(b.fromFile(bad, 3));
  EXPECT_FALSE(b.fromFile(raw, 2));
  uint8_t high[3] = {SOLAR_MPPT_MODE_FIXED, 0xF4, 0x1A};   // 6.9 V, the old top: clamped, still fixed
  EXPECT_TRUE(b.fromFile(high, 3));
  EXPECT_EQ(b.mode(), SOLAR_MPPT_MODE_FIXED);
  EXPECT_NEAR(b.fixedVolts(), SOLAR_MPPT_V_MAX, 0.001f);
  uint8_t low[3] = {SOLAR_MPPT_MODE_FIXED, 0xF8, 0x11};    // 4.6 V, the old bottom
  EXPECT_TRUE(b.fromFile(low, 3));
  EXPECT_NEAR(b.fixedVolts(), SOLAR_MPPT_V_MIN, 0.001f);
}

TEST(SolarMppt, FileKeepsTheLimitAndReadsTheOldFile) {
  SolarMppt a, b;
  uint8_t raw[SolarMppt::FILE_LEN];
  a.setIchg(304);
  EXPECT_EQ(a.ichg(), 300);
  a.toFile(raw);
  EXPECT_TRUE(b.fromFile(raw, sizeof(raw)));
  EXPECT_EQ(b.ichg(), 300);
  uint8_t old[3] = {SOLAR_MPPT_MODE_FIXED, 0x7C, 0x15};   // 5.5 V, no limit in the file
  EXPECT_TRUE(b.fromFile(old, 3));
  EXPECT_EQ(b.ichg(), SOLAR_MPPT_ICHG_HW_MA);
  EXPECT_NEAR(b.fixedVolts(), 5.5f, 0.001f);
  uint8_t bad[5] = {SOLAR_MPPT_MODE_AUTO, 0, 0, 50, 0};   // 50 mA: under the minimum
  EXPECT_FALSE(b.fromFile(bad, 5));
  a.setIchg(5000);
  EXPECT_EQ(a.ichg(), SOLAR_MPPT_ICHG_HW_MA);
}

// ---- a panel (simple diode curve) behind the CN3791 ----
// I = isc * (1 - exp((V - voc) / a)). The charger holds VIN at the set-point while it takes all the panel gives there;
// over the open voltage nothing flows; with a power cap (constant voltage / current) VIN floats above the set-point.
struct Panel {
  float voc, isc, a;
  float cap_w = 0;   // 0: the charger takes all
  float amps(float v) const { return v >= voc ? 0 : isc * (1.0f - expf((v - voc) / a)); }
  void at(float set, float* v, float* i) const {
    if (set >= voc) { *v = voc; *i = 0; return; }
    if (cap_w > 0 && set * amps(set) > cap_w) {
      float lo = set, hi = voc;
      // the point on the far side of the peak that gives cap_w
      for (int k = 0; k < 40; k++) { float m = (lo + hi) / 2; if (m * amps(m) > cap_w) lo = m; else hi = m; }
      *v = lo; *i = cap_w / lo; return;
    }
    *v = set; *i = amps(set);
  }
  float mppV() const {
    float best = 0, bv = 0;
    for (float v = SOLAR_MPPT_V_MIN; v <= SOLAR_MPPT_V_MAX + 0.001f; v += 0.01f) {
      if (v * amps(v) > best) { best = v * amps(v); bv = v; }
    }
    return bv;
  }
  float power(float v) const { return v * amps(v); }
};
static Panel panel5(float dt = 0) { return Panel{6.0f + dt, 0.40f, 0.35f}; }   // hot: dt < 0
static Panel panel6(float dt = 0) { return Panel{7.2f + dt, 0.35f, 0.42f}; }

struct Sim {
  SolarMppt m;
  Panel p;
  uint32_t t = 1000;
  int scans = 0;
  float batt_v = 3.8f;
  explicit Sim(Panel panel) : p(panel) {}
  void step(float batt_a = NAN) {
    float v, i;
    bool was = m.scanning();
    t += m.scanning() ? SOLAR_MPPT_SCAN_MS : (m.driven() ? SOLAR_MPPT_STEP_MS : SOLAR_MPPT_RETRY_MS);
    p.at(m.setpoint(), &v, &i);
    m.update(t, v, i, batt_v, batt_a);
    if (!was && m.scanning()) scans++;
    EXPECT_GE(m.setpoint(), VDEF - 0.001f);
    EXPECT_LE(m.setpoint(), SOLAR_MPPT_V_MAX + 0.001f);
  }
  void run(uint32_t ms) { uint32_t end = t + ms; while ((int32_t)(t - end) < 0) step(); }
  void finishScan() { for (int k = 0; k < 40 && !m.scanning(); k++) step(); for (int k = 0; k < 40 && m.scanning(); k++) step(); }
  float share() const { float v, i; p.at(m.setpoint(), &v, &i); return v * i / p.power(p.mppV()); }
};

TEST(SolarMppt, FindsTheBestPointOfA5VAnd6VPanelHotAndCold) {
  const Panel panels[] = { panel5(), panel5(-0.5f), panel5(0.4f), panel6(), panel6(-0.6f), panel6(0.4f) };
  for (const Panel& p : panels) {
    Sim s(p);
    s.finishScan();
    EXPECT_EQ(s.scans, 1);
    EXPECT_NEAR(s.m.setpoint(), p.mppV(), 0.15f) << "voc " << p.voc;
    s.run(600000);
    EXPECT_NEAR(s.m.setpoint(), p.mppV(), 0.2f) << "voc " << p.voc;
    EXPECT_GT(s.share(), 0.97f);
  }
}

TEST(SolarMppt, PandOAloneConvergesAfterTheLightChanges) {
  Sim s(panel6());
  s.finishScan();
  s.p = panel6(-0.6f);   // the panel warms up
  s.run(900000);
  EXPECT_GT(s.share(), 0.97f);
  s.p = panel6(0.3f);
  s.run(900000);
  EXPECT_GT(s.share(), 0.97f);
  EXPECT_EQ(s.scans, 1);
}

TEST(SolarMppt, LowOpenVoltagePanelScansWithoutBeingReleased) {
  Sim s(panel5(-0.5f));   // Voc 5.5 V: the top of the scan is above it
  while (!s.m.scanning()) s.step();
  int steps = 0;
  while (s.m.scanning()) { s.step(); EXPECT_TRUE(s.m.driven()); steps++; }
  EXPECT_EQ(steps, SOLAR_MPPT_SCAN_POINTS + 1);
  char buf[160];
  s.m.formatScan(buf, sizeof(buf), s.t);
  EXPECT_NE(strstr(buf, " 6.6:0.00"), (char*)NULL) << buf;
}

TEST(SolarMppt, ScanAtSunriseThenHourlyNotAfterAShortCloud) {
  Sim s(panel6());
  Panel day = s.p, night{0.0f, 0.0f, 0.4f};
  s.p = night;
  s.run(10 * 3600000UL);
  EXPECT_FALSE(s.m.driven());
  EXPECT_EQ(s.scans, 0);
  s.p = Panel{6.6f, 0.03f, 0.42f};   // dawn: tracking, but not enough to judge
  s.run(1200000);
  EXPECT_TRUE(s.m.driven());
  EXPECT_EQ(s.scans, 0);
  s.p = day;
  s.run(120000);
  EXPECT_EQ(s.scans, 1);
  s.run(3300000);
  EXPECT_EQ(s.scans, 1);
  s.run(600000);
  EXPECT_EQ(s.scans, 2);             // an hour later
  s.p = night;                       // 10 min of nothing: not a new day
  s.run(600000);
  s.p = day;
  s.run(120000);
  EXPECT_EQ(s.scans, 2);
  s.p = night;                       // 40 min: scan again
  s.run(2400000);
  s.p = day;
  s.run(120000);
  EXPECT_EQ(s.scans, 3);
}

TEST(SolarMppt, ScanIsThrownAwayOnDriftAndRetriedAFewTimes) {
  Sim s(panel6());
  while (!s.m.scanning()) s.step();
  float before = 0;
  while (s.m.scanning()) {
    static int k = 0;
    if (++k == 6) s.p.isc *= 0.5f;   // a cloud half way
    before = s.m.setpoint();
    s.step();
  }
  (void)before;
  EXPECT_NEAR(s.m.setpoint(), SOLAR_MPPT_V_MIN + SOLAR_MPPT_STEP_V, 0.001f);   // back where it started
  char buf[160];
  s.m.formatScan(buf, sizeof(buf), s.t);
  EXPECT_EQ(strncmp(buf, "scan failed: clouds", 19), 0) << buf;
  s.run(SOLAR_MPPT_SCAN_RETRY_MS - 30000);
  EXPECT_EQ(s.scans, 1);
  s.run(120000);
  EXPECT_EQ(s.scans, 2);             // retried after 10 min, this one is good
  s.run(60000);
  s.m.formatScan(buf, sizeof(buf), s.t);
  EXPECT_NE(strstr(buf, "m ago: best "), (char*)NULL) << buf;

  // every scan drifts: three retries, then the hourly pace
  Sim d(panel6());
  int n = 0;
  uint32_t end = d.t + 3000000UL;   // 50 min
  while ((int32_t)(d.t - end) < 0) {
    if (d.m.scanning()) { n++; d.p.isc = n % (SOLAR_MPPT_SCAN_POINTS + 1) == 0 ? 0.15f : 0.35f; }
    else d.p.isc = 0.35f;
    d.step();
  }
  EXPECT_EQ(d.scans, 1 + SOLAR_MPPT_SCAN_RETRIES);
}

TEST(SolarMppt, ScansAgainWhenThePowerHasGrownStrongly) {
  Sim s(Panel{6.9f, 0.05f, 0.42f});   // weak morning light, about 0.25 W
  s.finishScan();
  EXPECT_EQ(s.scans, 1);
  s.run(120000);
  EXPECT_EQ(s.scans, 1);
  s.p = panel6();                     // over 4 x
  s.run(120000);
  EXPECT_EQ(s.scans, 2);
  s.run(1200000);
  EXPECT_EQ(s.scans, 2);              // once
}

TEST(SolarMppt, FlatCurveStaysPut) {
  SolarMppt m;
  uint32_t t = 0;
  float lo = 9, hi = 0;
  // VIN on the set-point and the same power everywhere
  for (int i = 0; i < 300; i++) {
    t += m.scanning() ? SOLAR_MPPT_SCAN_MS : SOLAR_MPPT_STEP_MS;
    float v = m.setpoint();
    m.update(t, v, 1.0f / v, 3.8f);
    if (i > 40) { lo = fminf(lo, m.setpoint()); hi = fmaxf(hi, m.setpoint()); }
  }
  EXPECT_NEAR(lo, SOLAR_MPPT_V_MIN, 0.001f);   // the scan's near tie: the lowest
  EXPECT_LE(hi - lo, SOLAR_MPPT_STEP_V + 0.001f);
}

TEST(SolarMppt, DoesNotStickAtAnEndOfTheRange) {
  Sim s(Panel{5.3f, 0.40f, 0.35f});   // the peak is under the range: the bottom end
  s.finishScan();
  s.run(600000);
  EXPECT_LE(s.m.setpoint(), SOLAR_MPPT_V_MIN + SOLAR_MPPT_STEP_V + 0.001f);
  s.p = panel6();                     // the peak is far up now: climbs from there
  s.run(400000);
  EXPECT_GT(s.share(), 0.97f);
}

TEST(SolarMppt, ChargerLimitingItselfDoesNotWalkTheSetpoint) {
  Sim s(panel6());
  s.p.cap_w = 0.6f;   // constant voltage phase: VIN floats above the set-point
  s.run(120000);
  float v = s.m.setpoint();
  s.run(1800000);
  EXPECT_NEAR(s.m.setpoint(), v, SOLAR_MPPT_STEP_V + 0.001f);
  EXPECT_LT(s.m.setpoint(), 5.6f);
  s.p.cap_w = 0;      // the sun has to work again: P&O climbs to the peak
  s.run(600000);
  EXPECT_GT(s.share(), 0.97f);
}

TEST(SolarMppt, ReleasesWithoutSunAndComesBack) {
  SolarMppt m;
  uint32_t t = 0;
  for (int i = 0; i < 2; i++) { t += SOLAR_MPPT_STEP_MS; m.update(t, m.setpoint(), 0.03f, 3.8f); }   // about 0.15 W: too little for a scan
  EXPECT_TRUE(m.driven());
  t += SOLAR_MPPT_STEP_MS;
  m.update(t, 4.0f, 0.001f, 3.8f);   // dark
  EXPECT_FALSE(m.driven());
  EXPECT_EQ(m.state(), SolarMppt::ST_RELEASED);
  EXPECT_EQ(m.pwmCounts(), 0);
  EXPECT_FALSE(m.due(t + SOLAR_MPPT_RETRY_MS - 1));
  EXPECT_TRUE(m.due(t + SOLAR_MPPT_RETRY_MS));
  t += SOLAR_MPPT_RETRY_MS;
  m.update(t, 5.2f, 0.005f, 3.8f);   // dawn, no real current yet
  EXPECT_FALSE(m.driven());
  t += SOLAR_MPPT_RETRY_MS;
  m.update(t, 5.2f, 0.2f, 3.8f);     // sun
  EXPECT_TRUE(m.driven());
}

TEST(SolarMppt, ReleasesWhenPanelIsUnderTheBatteryOrChargeIsDone) {
  SolarMppt m;
  uint32_t t = 0;
  m.update(t += 1, 5.5f, 0.2f, 3.8f);
  EXPECT_TRUE(m.driven());
  m.update(t += SOLAR_MPPT_STEP_MS, 3.85f, 0.2f, 3.8f);   // panel pulled under battery + margin
  EXPECT_FALSE(m.driven());
  m.update(t += SOLAR_MPPT_RETRY_MS, 5.5f, 0.2f, 3.8f);
  EXPECT_TRUE(m.driven());
  m.update(t += SOLAR_MPPT_STEP_MS, 5.5f, 0.004f, 3.8f);  // charger done: tiny current
  EXPECT_FALSE(m.driven());
}

TEST(SolarMppt, PanelUnavailableReleasesInAutoOnly) {
  SolarMppt m;
  m.update(1, 5.5f, 0.2f, 3.8f);
  EXPECT_TRUE(m.driven());
  m.panelUnavailable(2, false);
  EXPECT_FALSE(m.driven());
  m.setFixed(5.0f);
  m.panelUnavailable(3, true);
  EXPECT_TRUE(m.driven());
  m.setAuto();
  m.update(4, NAN, 0.2f, 3.8f);
  EXPECT_FALSE(m.driven());
}

TEST(SolarMppt, FixedReleasesThePinWithoutSunAndDrivesAgain) {
  SolarMppt m;
  m.setFixed(5.5f);
  uint32_t t = 1000;
  m.update(t, 5.5f, 0.2f, 3.9f);
  EXPECT_TRUE(m.driven());
  m.update(t += 60000, 3.9f, 0.0f, 3.9f);
  EXPECT_FALSE(m.driven());
  EXPECT_EQ(m.state(), SolarMppt::ST_FIXED);
  m.update(t += 60000, 4.0f, 0.001f, 3.9f);
  EXPECT_FALSE(m.driven());
  m.update(t += 60000, 5.2f, 0.2f, 3.9f);
  EXPECT_TRUE(m.driven());
  EXPECT_NEAR(m.setpoint(), 5.5f, 0.001f);
}

TEST(SolarMppt, MillisWrap) {
  SolarMppt m;
  uint32_t t = 0xFFFFFFFFUL - 5000;
  m.update(t, 5.5f, 0.2f, 3.8f);
  EXPECT_FALSE(m.due(t + 100));
  EXPECT_TRUE(m.due(t + SOLAR_MPPT_STEP_MS));   // wrapped past zero

  Sim s(panel6());   // the hourly scan and the dark period across the wrap
  s.t = 0xFFFFFFFFUL - 1800000UL;
  s.finishScan();
  s.run(3500000UL);
  EXPECT_EQ(s.scans, 1);
  s.run(200000UL);
  EXPECT_EQ(s.scans, 2);
  Sim d(panel6());
  d.finishScan();
  d.t = 0xFFFFFFFFUL - 600000UL;
  d.p = Panel{0, 0, 0.4f};
  d.run(2400000UL);
  d.p = panel6();
  d.run(120000);
  EXPECT_EQ(d.scans, 2);
}

// the battery takes what the panel gives at that point, at ~4 V
TEST(SolarMppt, LimitHoldsTheBatteryCurrentByRaisingTheSetpoint) {
  Sim s(panel5());
  s.finishScan();
  float mpp = s.m.setpoint();
  s.m.setIchg(300);   // the peak gives about 450 mA
  auto batt = [&]() { float v, i; s.p.at(s.m.setpoint(), &v, &i); return v * i / 4.0f; };
  float first = s.m.setpoint();
  s.step(batt());
  EXPECT_GT(s.m.setpoint(), first);   // up in volts
  for (int i = 0; i < 100; i++) s.step(s.m.wantsBatteryCurrent() ? batt() : NAN);
  EXPECT_TRUE(s.m.limiting());
  EXPECT_GT(s.m.setpoint(), mpp);
  EXPECT_NEAR(batt(), 0.300f, 0.06f);
  s.m.setIchg(SOLAR_MPPT_ICHG_HW_MA);
  for (int i = 0; i < 100; i++) s.step();
  EXPECT_FALSE(s.m.limiting());
  EXPECT_NEAR(s.m.setpoint(), mpp, 0.25f);
}

TEST(SolarMppt, LimitStuckAtTheTop) {
  SolarMppt m;
  m.setIchg(100);
  uint32_t t = 0;
  for (int i = 0; i < 100; i++) {
    t += SOLAR_MPPT_STEP_MS;
    float v = m.setpoint();
    m.update(t, v, 0.5f, 3.8f, 0.5f);   // the battery always takes 500 mA
  }
  EXPECT_TRUE(m.limitStuck());
  EXPECT_NEAR(m.setpoint(), SOLAR_MPPT_V_MAX, 0.001f);
}

TEST(SolarMppt, ManualScanAndItsReplies) {
  SolarMppt m;
  uint32_t t = 0;
  char buf[160];
  EXPECT_FALSE(m.scanStart(t));   // not tracking yet
  m.formatScan(buf, sizeof(buf), t);
  EXPECT_STREQ(buf, "scan: none yet");
  m.update(t += 1, 5.2f, 0.2f, 3.8f);
  ASSERT_TRUE(m.scanStart(t));
  EXPECT_FALSE(m.scanStart(t));   // one at a time
  EXPECT_NEAR(m.setpoint(), SOLAR_MPPT_V_MAX, 0.001f);
  EXPECT_FALSE(m.due(t + SOLAR_MPPT_SCAN_MS - 1));
  m.formatScan(buf, 155, t);
  EXPECT_STREQ(buf, "scan 1/11, ~22s left");
  Panel p = panel5();
  while (m.scanning()) {
    float v, i;
    p.at(m.setpoint(), &v, &i);
    if (m.scanning()) i = i * (5.2f * 0.2f) / p.power(4.95f);   // the same light as at the start
    m.update(t += SOLAR_MPPT_SCAN_MS, v, i, 3.8f);
  }
  int n = m.formatScan(buf, 155, t + 720000);
  EXPECT_LT(n, 155);
  EXPECT_EQ(strncmp(buf, "scan 12m ago: best ", 19), 0) << buf;
  EXPECT_NE(strstr(buf, " 4.85:"), (char*)NULL) << buf;
  // the longest table still fits
  ASSERT_TRUE(m.scanStart(t));
  while (m.scanning()) m.update(t += SOLAR_MPPT_SCAN_MS, m.setpoint(), 10.0f, 3.8f);
  n = m.formatScan(buf, 155, t + 4000000000UL);
  EXPECT_LT(n, 155);
  EXPECT_NE(strstr(buf, " 4.85:"), (char*)NULL) << buf;
  m.setOff();
  EXPECT_FALSE(m.scanning());
}

TEST(SolarMppt, ScanEndsWhenThePanelIsLostAndStaysDue) {
  Sim s(panel6());
  while (!s.m.scanning()) s.step();
  s.m.panelUnavailable(s.t, false);
  EXPECT_FALSE(s.m.scanning());
  EXPECT_FALSE(s.m.driven());
  s.run(120000);
  EXPECT_EQ(s.scans, 2);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
