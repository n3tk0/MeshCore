#include <gtest/gtest.h>

#define BATT_ESTIMATE 1   // the gauge's estimate from rest points is tested here

#include <helpers/BatteryGauge.h>
#include <helpers/PowerSaver.h>
#include <helpers/TelemetryHistory.h>
#include <helpers/LppScan.h>
#include <vector>

// ---------------- BatteryGauge ----------------

TEST(BatteryGauge, VoltageCurveIsMonotonic) {
  int last = -1;
  for (int mv = 3200; mv <= 4250; mv += 10) {
    int p = gaugeVoltagePercent(mv);
    EXPECT_GE(p, last);
    last = p;
  }
  EXPECT_EQ(gaugeVoltagePercent(3000), 0);
  EXPECT_EQ(gaugeVoltagePercent(4200), 100);
}

TEST(BatteryGauge, CountsInAndOutPerDay) {
  BatteryGauge g;
  uint32_t t = 0;
  g.update(t, 3900, 100, 1);
  for (int i = 0; i < 360; i++) { t += 10000; g.update(t, 3900, 100, 1); }   // 1 h at 100 mA out
  EXPECT_NEAR(g.outToday(), 100, 1);
  EXPECT_EQ(g.inToday(), 0);
  for (int i = 0; i < 180; i++) { t += 10000; g.update(t, 3950, -200, 1); }  // 30 min at 200 mA in
  EXPECT_NEAR(g.inToday(), 100, 1);
  t += 10000;
  g.update(t, 3950, 50, 2);   // next day
  EXPECT_NEAR(g.outYesterday(), 100, 1);
  EXPECT_NEAR(g.inYesterday(), 100, 1);
  EXPECT_EQ(g.inToday(), 0);
}

TEST(BatteryGauge, DayRollsOnlyForward) {
  BatteryGauge g;
  uint32_t t = 0;
  const uint32_t up = GAUGE_NO_CLOCK_DAY;   // uptime days: the clock is not set yet
  g.update(t, 3900, 100, up);
  for (int i = 0; i < 360; i++) { t += 10000; g.update(t, 3900, 100, up); }   // 1 h at 100 mA
  EXPECT_EQ(100, g.outToday());
  t += 10000; g.update(t, 3900, 100, 20433);   // the clock set: the same day goes on
  EXPECT_EQ(100, g.outToday());
  EXPECT_EQ(0, g.outYesterday());
  t += 10000; g.update(t, 3900, 100, up);      // the clock lost again: no new day
  t += 10000; g.update(t, 3900, 100, 20433);
  t += 10000; g.update(t, 3900, 100, 20432);   // put back (a wrong time corrected): no new day
  t += 10000; g.update(t, 3900, 100, 20433);
  EXPECT_EQ(101, g.outToday());
  EXPECT_EQ(0, g.outYesterday());
  t += 10000; g.update(t, 3900, 100, 20434);   // midnight
  EXPECT_EQ(101, g.outYesterday());
  t += 10000; g.update(t, 3900, 100, 20437);   // days later: nothing for yesterday
  EXPECT_EQ(0, g.outYesterday());
  t += 10000; g.update(t, 3900, 100, 20400);   // a wrong time put back by days: that day from now on
  t += 10000; g.update(t, 3900, 100, 20401);
  EXPECT_EQ(1, g.outYesterday());
}

TEST(BatteryGauge, LongGapIsNotIntegrated) {
  BatteryGauge g;
  g.update(0, 3900, 100, 1);
  g.update(3600000, 3900, 100, 1);   // an hour later: the node slept or the sensor was off
  EXPECT_EQ(g.outToday(), 0);
}

TEST(BatteryGauge, FullThenEmptyLearnsCapacity) {
  BatteryGauge g;
  uint32_t t = 0;
  g.update(t, 4180, -5, 1);
  for (int i = 0; i < 20; i++) { t += 10000; g.update(t, 4180, -5, 1); }   // full: trickle at the top
  EXPECT_FALSE(g.takeCapacityChanged());
  // discharge 500 mA for 2 h = 1000 mAh, then empty
  for (int i = 0; i < 720; i++) { t += 10000; g.update(t, 3800, 500, 1); }
  t += 10000;
  g.update(t, 3290, 500, 1);
  EXPECT_TRUE(g.takeCapacityChanged());
  EXPECT_NEAR(g.capacity(), 1001, 3);
  EXPECT_TRUE(g.capacityLearnt());
  EXPECT_EQ(g.percent(), 0);
}

TEST(BatteryGauge, PercentFromCountWithKnownCapacity) {
  BatteryGauge g;
  g.setCapacity(1000);
  uint32_t t = 0;
  g.update(t, 4180, -5, 1);
  for (int i = 0; i < 20; i++) { t += 10000; g.update(t, 4180, -5, 1); }
  EXPECT_EQ(g.percent(), 100);
  for (int i = 0; i < 360; i++) { t += 10000; g.update(t, 3700, 250, 1); }   // 250 mAh out
  EXPECT_NEAR(g.percent(), 75, 1);
  EXPECT_TRUE(g.fromCount());
  EXPECT_GT(g.hoursLeft(), 0);
}

TEST(BatteryGauge, ChargingOnAverageHasNoHoursLeft) {
  BatteryGauge g;
  g.setCapacity(1000);
  uint32_t t = 0;
  for (int i = 0; i < 100; i++) { t += 10000; g.update(t, 3900, -300, 1); }
  EXPECT_EQ(g.hoursLeft(), -2);
}

// ---------------- PowerSaver ----------------

TEST(PowerSaver, NeedsThreeReadingsToGoDown) {
  PowerSaver p;
  EXPECT_EQ(p.update(3550, false), PSAVE_NORMAL);
  EXPECT_EQ(p.update(3550, false), PSAVE_NORMAL);
  EXPECT_EQ(p.update(3550, false), PSAVE_LOW);
}

TEST(PowerSaver, OneHighReadingBreaksTheRun) {
  PowerSaver p;
  p.update(3550, false);
  p.update(3550, false);
  p.update(3700, false);
  EXPECT_EQ(p.update(3550, false), PSAVE_NORMAL);
}

TEST(PowerSaver, GoesBackUpWithHysteresis) {
  PowerSaver p;
  for (int i = 0; i < 3; i++) p.update(3400, false);
  EXPECT_EQ(p.stage(), PSAVE_CRITICAL);
  EXPECT_EQ(p.update(3500, false), PSAVE_CRITICAL);   // above crit, but not by 100 mV
  EXPECT_EQ(p.update(3560, false), PSAVE_LOW);
  EXPECT_EQ(p.update(3710, false), PSAVE_NORMAL);
}

TEST(PowerSaver, OffStepIsNotOnByDefault) {
  PowerSaver p;
  EXPECT_EQ(p.config().off_mv, 0);
  for (int i = 0; i < 5; i++) p.update(3100, false);
  EXPECT_EQ(p.stage(), PSAVE_CRITICAL);
}

TEST(PowerSaver, ExternalPowerAndBadReadings) {
  PowerSaver p;
  p.config().off_mv = 3300;
  for (int i = 0; i < 3; i++) p.update(3250, false);
  EXPECT_EQ(p.stage(), PSAVE_OFF);
  EXPECT_EQ(p.update(0, false), PSAVE_OFF);         // cannot measure: no change
  EXPECT_EQ(p.update(3250, true), PSAVE_NORMAL);    // on a charger
}

TEST(PowerSaver, ValidOrder) {
  PowerSaver p;
  EXPECT_TRUE(p.valid());
  p.config().crit_mv = 3700;
  EXPECT_FALSE(p.valid());
  p.config().crit_mv = 0;
  EXPECT_TRUE(p.valid());
}

TEST(PowerSaver, NoRelayStepSitsBetweenCriticalAndOff) {
  PowerSaver p;
  EXPECT_EQ(p.config().norelay_mv, 0) << "not used unless set by hand";
  p.config().norelay_mv = 3400;
  p.config().off_mv = 3300;
  ASSERT_TRUE(p.valid());
  for (int i = 0; i < 3; i++) p.update(3420, false);
  EXPECT_EQ(p.stage(), PSAVE_CRITICAL);
  for (int i = 0; i < 3; i++) p.update(3390, false);
  EXPECT_EQ(p.stage(), PSAVE_NORELAY);
  EXPECT_STREQ("norelay", PowerSaver::name(p.stage()));
  EXPECT_EQ(p.update(3450, false), PSAVE_NORELAY) << "back only 100 mV above the step";
  EXPECT_EQ(p.update(3510, false), PSAVE_CRITICAL);
  for (int i = 0; i < 3; i++) p.update(3250, false);
  EXPECT_EQ(p.stage(), PSAVE_OFF);
  EXPECT_GT(PSAVE_OFF, PSAVE_NORELAY);
  EXPECT_GT(PSAVE_NORELAY, PSAVE_CRITICAL);
}

TEST(PowerSaver, NoRelayMustBeUnderCriticalAndOverOff) {
  PowerSaver p;
  p.config().norelay_mv = 3450;   // == crit
  EXPECT_FALSE(p.valid());
  p.config().norelay_mv = 3400;
  p.config().off_mv = 3400;
  EXPECT_FALSE(p.valid());
  p.config().off_mv = 3300;
  EXPECT_TRUE(p.valid());
  p.config().crit_mv = 0;
  p.config().norelay_mv = 3650;   // over low
  EXPECT_FALSE(p.valid());
}

TEST(PowerSaver, DisabledIsNormal) {
  PowerSaver p;
  p.config().enabled = 0;
  for (int i = 0; i < 5; i++) EXPECT_EQ(p.update(3100, false), PSAVE_NORMAL);
}

// ---------------- TelemetryHistory ----------------

static TelemetrySample sample(int16_t mv) {
  TelemetrySample s;
  TelemetryHistory::emptySample(s);
  s.v[TH_F_BATT_MV] = mv;
  s.v[TH_F_RX] = 10;
  return s;
}

TEST(TelemetryHistory, DayRingWrapsAndHoursAverage) {
  static TelemetryHistory h;
  h.clear();
  uint32_t t = 1750000000;
  for (int i = 0; i < 200; i++) { t += 600; h.add(sample(3000 + i), t); }
  EXPECT_EQ(h.count(0), TH_DAY_SLOTS);
  EXPECT_EQ(h.at(0, 0)->v[TH_F_BATT_MV], 3000 + 200 - TH_DAY_SLOTS);
  EXPECT_EQ(h.at(0, TH_DAY_SLOTS - 1)->v[TH_F_BATT_MV], 3199);
  EXPECT_EQ(h.count(1), 200 / 6);
  EXPECT_EQ(h.at(1, 0)->v[TH_F_BATT_MV], (3000 + 3005) / 2);   // average of six
  EXPECT_EQ(h.at(1, 0)->v[TH_F_RX], 60);                     // counters add up
}

TEST(TelemetryHistory, GapsAreFilledWithEmptySlots) {
  static TelemetryHistory h;
  h.clear();
  uint32_t t = 1750000000;
  h.add(sample(3900), t);
  h.add(sample(3800), t + 600 * 4);   // three slots missed
  EXPECT_EQ(h.count(0), 5);
  EXPECT_EQ(h.at(0, 1)->v[TH_F_BATT_MV], TH_NONE);
  EXPECT_EQ(h.at(0, 4)->v[TH_F_BATT_MV], 3800);
}

TEST(TelemetryHistory, UnknownClockDoesNotFill) {
  static TelemetryHistory h;
  h.clear();
  h.add(sample(3900), 100);
  h.add(sample(3800), 100000);
  EXPECT_EQ(h.count(0), 2);
  // after a restart the clock reads May 2024 until it is set: not a time, so setting it later
  // (a jump of years) does not fill the rings with blanks
  h.add(sample(3700), 1715770351);
  h.add(sample(3600), 1760000000);
  EXPECT_EQ(h.count(0), 4);
  EXPECT_EQ(h.at(0, 0)->v[TH_F_BATT_MV], 3900);
}

TEST(TelemetryHistory, RestartWithoutClockKeepsTheTimeAxis) {
  static TelemetryHistory h;
  h.clear();
  h.add(sample(3900), 1760000000);
  h.add(sample(3800), 0);              // a restart, no clock yet
  EXPECT_EQ(h.lastTime(0), 1760000000u + TH_DAY_MINS * 60);
  h.add(sample(3700), 1760000000u + 5 * TH_DAY_MINS * 60);   // clock set: the 3 slots it was off are filled
  EXPECT_EQ(h.count(0), 6);
}

TEST(TelemetryHistory, ReplyForAFieldWithoutValuesIsOnlyTheHeader) {
  static TelemetryHistory h;
  h.clear();
  for (int i = 0; i < 5; i++) h.add(sample(3900), 1760000000 + i * 600);
  uint8_t req[5] = { 0, TH_F_TEMP_DC, 0, 0, 64 };
  uint8_t out[160];
  ASSERT_EQ(h.formatReply(req, 5, out, sizeof(out)), 14);
  EXPECT_EQ(out[2], 5);   // total
  EXPECT_EQ(out[6], 0);   // n
}

TEST(TelemetryHistory, ReplyFormat) {
  static TelemetryHistory h;
  h.clear();
  uint32_t t = 1750000000;
  for (int i = 0; i < 10; i++) { t += 600; h.add(sample(3000 + i), t); }
  uint8_t req[5] = { 0, TH_F_BATT_MV, 2, 0, 3 };
  uint8_t out[64];
  int n = h.formatReply(req, 5, out, sizeof(out));
  ASSERT_EQ(n, 14 + 3 * 2);
  EXPECT_EQ(out[2] | (out[3] << 8), 10);  // total
  EXPECT_EQ(out[6], 3);
  EXPECT_EQ(out[11], TH_DAY_MINS);
  EXPECT_EQ((int16_t)(out[12] | (out[13] << 8)), 3002);
  EXPECT_EQ(out[18] | (out[19] << 8), (1 << TH_F_BATT_MV) | (1 << TH_F_RX));   // only these have values
  uint8_t bad[5] = { 2, 0, 0, 0, 1 };
  EXPECT_EQ(h.formatReply(bad, 5, out, sizeof(out)), 0);
}

struct MemFile {
  std::vector<uint8_t> buf;
  size_t pos = 0;
  void write(const uint8_t* p, int n) { buf.insert(buf.end(), p, p + n); }
  int read(uint8_t* p, int n) {
    int k = (int)std::min((size_t)n, buf.size() - pos);
    memcpy(p, &buf[pos], k);
    pos += k;
    return k;
  }
};

TEST(TelemetryHistory, SaveAndLoad) {
  static TelemetryHistory a, b;
  a.clear();
  uint32_t t = 1750000000;
  for (int i = 0; i < 20; i++) { t += 600; a.add(sample(3500 + i), t); }
  MemFile f;
  a.save(f);
  ASSERT_TRUE(b.load(f));
  EXPECT_EQ(b.count(0), 20);
  EXPECT_EQ(b.at(0, 19)->v[TH_F_BATT_MV], 3519);
  EXPECT_EQ(b.lastTime(0), t);
  MemFile shortf;
  shortf.buf.assign(f.buf.begin(), f.buf.begin() + 100);
  EXPECT_FALSE(b.load(shortf));
  EXPECT_EQ(b.count(0), 0);
}

// ---------------- LppScan ----------------

TEST(LppScan, FindsTemperatureAfterOtherValues) {
  // ch1 voltage (116, 2 bytes), ch2 humidity (104, 1 byte), ch2 temperature (103) -12.5 C
  uint8_t buf[] = { 1, 116, 0x01, 0x80, 2, 104, 90, 2, 103, 0xFF, 0x83 };
  int32_t raw;
  ASSERT_TRUE(lppScanFirst(buf, sizeof(buf), LPP_SCAN_TEMPERATURE, &raw));
  EXPECT_EQ(raw, -125);
  ASSERT_TRUE(lppScanFirst(buf, sizeof(buf), LPP_SCAN_HUMIDITY, &raw));
  EXPECT_EQ(raw, 90);
  EXPECT_FALSE(lppScanFirst(buf, sizeof(buf), LPP_SCAN_BAROMETER, &raw));
  uint8_t unknown[] = { 1, 250, 0, 2, 103, 0, 10 };
  EXPECT_FALSE(lppScanFirst(unknown, sizeof(unknown), LPP_SCAN_TEMPERATURE, &raw));
}

static TelemetrySample pctSample(int pct) {
  TelemetrySample s;
  TelemetryHistory::emptySample(s);
  s.v[TH_F_BATT_PCT] = pct;
  return s;
}

TEST(TelemetryHistory, HoursLeftFromFallingPercent) {
  static TelemetryHistory h;
  h.clear();
  uint32_t t = 1750000000;
  for (int i = 0; i < 11; i++) { t += 600; h.add(pctSample(80 - i), t); }
  EXPECT_EQ(h.hoursLeft(), -1);                // under 2 h
  for (int i = 11; i < 18; i++) { t += 600; h.add(pctSample(80 - i), t); }
  // 1 % per 10 min = 6 %/h, at 63 % -> ~10 h
  EXPECT_NEAR(h.hoursLeft(), 10, 1);
}

TEST(TelemetryHistory, HoursLeftUnknownWhileCharging) {
  static TelemetryHistory h;
  h.clear();
  uint32_t t = 1750000000;
  for (int i = 0; i < 20; i++) { t += 600; h.add(pctSample(50 + i), t); }
  EXPECT_EQ(h.hoursLeft(), -1);
  for (int i = 0; i < 20; i++) { t += 600; h.add(pctSample(70), t); }
  EXPECT_EQ(h.hoursLeft(), -1);                // flat
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

// ---------------- BatteryGauge: capacity estimate from rest points ----------------

// a cell for the estimate tests: resting voltage from the gauge's own curve, a little IR drop / rise
struct SimCell {
  float cap_mah, soc;   // soc 0..1
  static float ocv(float pct) {
    static const float c[11] = { 3300, 3600, 3690, 3740, 3770, 3790, 3820, 3870, 3920, 4000, 4150 };
    if (pct <= 0) return c[0];
    if (pct >= 100) return c[10];
    int i = (int)(pct / 10);
    return c[i] + (c[i + 1] - c[i]) * (pct - i * 10) / 10.0f;
  }
  uint16_t mv(float discharge_ma) const { return (uint16_t)(ocv(soc * 100) - discharge_ma * 0.15f + 0.5f); }
  void step(float discharge_ma, uint32_t dt_ms) {
    soc -= discharge_ma * dt_ms / 3600000.0f / cap_mah;
    if (soc < 0) soc = 0;
    if (soc > 1) soc = 1;
  }
};

// one day of a solar node: 'sun_h' hours of 'chg_ma' going in around noon, 'night_ma' out the rest
static void simDay(BatteryGauge& g, SimCell& c, uint32_t& t, float night_ma, float chg_ma, int sun_h, int burst_every = 0) {
  for (int s = 0; s < 8640; s++) {   // 10 s steps
    int hour = s / 360;
    float ma = (hour >= 12 - sun_h / 2 && hour < 12 - sun_h / 2 + sun_h) ? -chg_ma : night_ma;
    if (ma > 0 && burst_every && s % burst_every == 0) ma = 120;   // a TX burst caught by a reading
    c.step(ma, 10000);
    t += 10000;
    g.update(t, c.mv(ma), ma, 1);
  }
}

TEST(BatteryGaugeEstimate, LearnsCapacityFromNightsAndSunnyDays) {
  BatteryGauge g;
  SimCell c = { 2400, 0.15f };
  uint32_t t = 0;
  g.update(t, c.mv(12), 12, 1);
  simDay(g, c, t, 12, 200, 5, 97);    // 1 Ah in, ~0.23 Ah out: the next night sits much higher
  simDay(g, c, t, 12, 0, 0, 97);      // no sun
  simDay(g, c, t, 12, 150, 4, 97);
  ASSERT_GE(g.estimateSamples(), 1);
  EXPECT_NEAR(g.estimate(), 2400, 2400 * 0.2);
  EXPECT_TRUE(g.takeEstimateChanged());
  EXPECT_EQ(g.capacity(), 0);              // not set by hand ...
  EXPECT_EQ(g.effectiveCapacity(), g.estimate());   // ... the estimate stands in
  EXPECT_TRUE(g.fromCount());
  EXPECT_NEAR(g.percent(), c.soc * 100, 12);
  EXPECT_NEAR(g.nightMilliAmps(), 12, 2);
  float d = g.daysWithoutSun();
  EXPECT_NEAR(d, c.soc * 2400 / (12 * 24.0f), 1.5);
}

TEST(BatteryGaugeEstimate, ShowsASmallerCellNextToTheSetCapacity) {
  BatteryGauge g;
  g.setCapacity(6800);           // two cells set, one lost contact: really 3400
  SimCell c = { 3400, 0.2f };
  uint32_t t = 0;
  g.update(t, c.mv(12), 12, 1);
  for (int i = 0; i < 4; i++) simDay(g, c, t, 12, 250, 5);
  ASSERT_GE(g.estimateSamples(), 2);
  EXPECT_NEAR(g.estimate(), 3400, 3400 * 0.2);
  EXPECT_EQ(g.capacity(), 6800);
  EXPECT_EQ(g.effectiveCapacity(), 6800);   // the one set by hand counts
}

TEST(BatteryGaugeEstimate, NoPointWhileChargingOrRelaxing) {
  BatteryGauge g;
  uint32_t t = 0;
  for (int i = 0; i < 360 * 6; i++) { t += 10000; g.update(t, 3950 - i / 10, -100, 1); }   // 6 h charging
  uint16_t mv; uint32_t age;
  EXPECT_FALSE(g.anchor(&mv, &age));
  EXPECT_FALSE(g.resting());
  for (int i = 0; i < 360 * 2 - 10; i++) { t += 10000; g.update(t, 3900, 12, 1); }   // under 2 h of rest
  EXPECT_FALSE(g.resting());
  EXPECT_FALSE(g.anchor(&mv, &age));
  for (int i = 0; i < 200; i++) { t += 10000; g.update(t, 3900, 12, 1); }   // 2 h + 30 min
  EXPECT_TRUE(g.resting());
  ASSERT_TRUE(g.anchor(&mv, &age));
  EXPECT_EQ(mv, 3900);
  EXPECT_EQ(g.estimateSamples(), 0);
}

TEST(BatteryGaugeEstimate, GapDropsTheFirstPoint) {
  BatteryGauge g;
  uint32_t t = 0;
  g.update(t, 3900, 12, 1);
  for (int i = 0; i < 360 * 3; i++) { t += 10000; g.update(t, 3900, 12, 1); }
  uint16_t mv; uint32_t age;
  ASSERT_TRUE(g.anchor(&mv, &age));
  t += GAUGE_MAX_GAP_MS + 1000;    // the node was off: the mAh in between are unknown
  g.update(t, 3700, 12, 1);
  EXPECT_FALSE(g.anchor(&mv, &age));
  EXPECT_FALSE(g.resting());
}

TEST(BatteryGaugeEstimate, WrongSignIsLeftOutAndKeptEstimateLoads) {
  BatteryGauge g;
  g.setEstimate(2500, 60, 3);
  EXPECT_EQ(g.estimate(), 2500);
  EXPECT_EQ(g.effectiveCapacity(), 2500);
  uint32_t t = 0;
  g.update(t, 3700, 12, 1);
  for (int i = 0; i < 360 * 3; i++) { t += 10000; g.update(t, 3700, 12, 1); }   // first point at 3.7 V
  // the voltage rises a lot while the count says it went out (a sensor offset): nonsense, left out
  for (int i = 0; i < 360; i++) { t += 10000; g.update(t, 3950, 12, 1); }
  EXPECT_EQ(g.lastEstimateSample(), -1);
  EXPECT_EQ(g.estimate(), 2500);
  g.clearEstimate();
  EXPECT_EQ(g.estimateSamples(), 0);
  EXPECT_EQ(g.effectiveCapacity(), 0);
  g.setEstimate(50, 10, 1);   // out of range: ignored
  EXPECT_EQ(g.estimateSamples(), 0);
}

TEST(BatteryGaugeEstimate, FullCellOnPowerPathIsNoRest) {
  BatteryGauge g;
  uint32_t t = 0;
  for (int i = 0; i < 360 * 3; i++) { t += 10000; g.update(t, 3900, 12, 1); }   // a night: rest
  ASSERT_TRUE(g.resting());
  float night = g.nightMilliAmps();
  // charge done, the panel feeds the node: 0 mA (and a CV taper of a few mA in) all afternoon
  for (int i = 0; i < 360 * 5; i++) { t += 10000; g.update(t, 4180, i % 2 ? 0 : -3, 1); }
  EXPECT_FALSE(g.resting());
  EXPECT_FLOAT_EQ(g.nightMilliAmps(), night);   // not pulled down by the 0 mA
  uint16_t mv; uint32_t age;
  ASSERT_TRUE(g.anchor(&mv, &age));
  EXPECT_EQ(mv, 3900);                          // no point taken at 4.18 V
}

TEST(BatteryGaugeEstimate, FirstSampleSetsChargeFromTheRestVoltage) {
  BatteryGauge g;
  uint32_t t = 0;
  SimCell c = { 2000, 0.5f };
  g.update(t, c.mv(12), 12, 1);
  EXPECT_FALSE(g.fromCount());
  while (g.estimateSamples() == 0 && t < 4 * 86400000UL) {   // a long night down the curve, 50 mA load
    c.step(50, 10000); t += 10000; g.update(t, c.mv(50) + 7, 50, 1);
  }
  ASSERT_EQ(g.estimateSamples(), 1);
  EXPECT_TRUE(g.fromCount());           // at once, not at the next reading
  EXPECT_GE(g.daysWithoutSun(), 0);
}

TEST(BatteryGaugeEstimate, MillisWrapKeepsAgesRight) {
  BatteryGauge g;
  uint32_t t = 0xFFFFFFFFUL - 3600000UL;   // an hour before millis() wraps
  for (int i = 0; i < 360 * 4; i++) { t += 10000; g.update(t, 3900, 12, 1); }
  EXPECT_TRUE(g.resting());
  uint16_t mv; uint32_t age;
  ASSERT_TRUE(g.anchor(&mv, &age));
  EXPECT_LT(age, 3UL * 3600000UL);
}

TEST(BatteryGaugeEstimate, ThreeFarSamplesInARowStartAgain) {
  BatteryGauge g;
  g.setEstimate(6800, 200, 10);   // an old estimate; the cells are now 2000 mAh
  SimCell c = { 2000, 0.15f };
  uint32_t t = 0;
  g.update(t, c.mv(12), 12, 1);
  for (int i = 0; i < 6; i++) { simDay(g, c, t, 12, 150, 4); simDay(g, c, t, 12, 0, 0); simDay(g, c, t, 12, 0, 0); }
  EXPECT_NEAR(g.estimate(), 2000, 2000 * 0.25) << "samples " << (int)g.estimateSamples() << " last " << g.lastEstimateSample();
}

TEST(BatteryGaugeEstimate, OneLowReadingIsNoEndOfRest) {
  BatteryGauge g;
  uint32_t t = 0;
  for (int i = 0; i < 360 * 3; i++) { t += 10000; g.update(t, 3900, i % 50 < 2 ? 0.2f : 4, 1); }   // two low ones now and then
  EXPECT_TRUE(g.resting());
  for (int i = 0; i < 2; i++) { t += 10000; g.update(t, 3900, 0, 1); }
  EXPECT_TRUE(g.resting());
  t += 10000; g.update(t, 3900, 0, 1);   // the third in a row
  EXPECT_FALSE(g.resting());
  for (int i = 0; i < 360 * 3; i++) { t += 10000; g.update(t, 3900, 4, 1); }
  ASSERT_TRUE(g.resting());
  t += 10000; g.update(t, 3900, -5, 1);  // charging: at once
  EXPECT_FALSE(g.resting());
}

// a night's rest point at mv, then the net mAh to the next one go out at 100 mA
static void restNight(BatteryGauge& g, uint32_t& t, uint16_t mv, float temp) {
  g.setTemperature(temp);
  for (int i = 0; i < 360 * 3; i++) { t += 10000; g.update(t, mv, 5, 1); }
}
static void sunnyDay(BatteryGauge& g, uint32_t& t) { for (int i = 0; i < 360 * 5; i++) { t += 10000; g.update(t, 3950, -200, 1); } }

TEST(BatteryGaugeEstimate, NightsWithAnotherTemperatureAreNoPair) {
  uint16_t low = 3780, high = 3980;   // about 45 % and 77 %
  BatteryGauge same, cold, unknown;
  uint32_t t = 0;
  restNight(same, t, low, 12); sunnyDay(same, t); restNight(same, t, high, 5);
  EXPECT_EQ(same.estimateSamples(), 1);
  t = 0;
  restNight(unknown, t, low, NAN); sunnyDay(unknown, t); restNight(unknown, t, high, 5);
  EXPECT_EQ(unknown.estimateSamples(), 1);
  t = 0;
  restNight(cold, t, low, 12); sunnyDay(cold, t); restNight(cold, t, high, -3);
  EXPECT_EQ(cold.estimateSamples(), 0);
  EXPECT_EQ(cold.lastEstimateSample(), -2);
  restNight(cold, t, high, 11);          // warm again: with the first point
  EXPECT_EQ(cold.estimateSamples(), 1);
}

TEST(BatteryGaugeEstimate, ChangedWeatherStartsAgainAfterThreeDays) {
  BatteryGauge g;
  uint32_t t = 0, age; uint16_t mv;
  restNight(g, t, 3780, 20);
  sunnyDay(g, t);
  for (int i = 0; i < 25; i++) restNight(g, t, 3980, 2);   // 75 h
  ASSERT_TRUE(g.anchor(&mv, &age));
  EXPECT_EQ(mv, 3980);
  EXPECT_EQ(g.estimateSamples(), 0);
}

TEST(BatteryGaugeEstimate, NoPointsOnLiFePO4) {
  gaugeChemistry() = 1;
  BatteryGauge g;
  uint32_t t = 0;
  for (int i = 0; i < 360 * 4; i++) { t += 10000; g.update(t, 3260, 12, 1); }
  uint16_t mv; uint32_t age;
  EXPECT_FALSE(g.anchor(&mv, &age));
  EXPECT_GE(g.nightMilliAmps(), 0);   // the night current still counts
  gaugeChemistry() = 0;
}

TEST(BatteryGaugeEstimate, TxBurstAtTheFirstRestReadingDoesNotStayInTheNightCurrent) {
  BatteryGauge g;
  uint32_t t = 0;
  g.update(t, 4090, 12, 1);
  bool burst = false;
  for (int i = 0; i < 360 * 26; i++) {
    t += 10000;
    bool first = !burst && g.nightMilliAmps() < 0 && t >= GAUGE_REST_RELAX_MS;   // the reading that starts the mean
    if (first) burst = true;
    g.update(t, 4090, first ? 120 : 12, 1);
    if (first) { ASSERT_GT(g.nightMilliAmps(), 100); }
  }
  ASSERT_TRUE(burst);
  EXPECT_NEAR(g.nightMilliAmps(), 12, 0.5);
}

// ---------------- BatteryTest (`battery test`) ----------------
#include <helpers/BatteryTest.h>

// a solar node with a power-path charger: in the sun the panel feeds the node, charging goes on only when it is let;
// the current reading may be off ('dis_scale' on the night load)
struct SimSolar {
  SimCell c;
  float night_ma, chg_ma, dis_scale;
  int sun_h;
  uint32_t t;
  bool held_off_ok = true;   // never charged while the test holds it off
  float min_soc = 1;
  void day(BatteryTest& b) {
    for (int s = 0; s < 8640; s++) {
      int hour = s / 360;
      bool sun = hour >= 9 && hour < 9 + sun_h, full = false;
      float ma = night_ma;
      if (sun) {
        if (b.holdCharge()) ma = 0;
        else if (c.soc >= 0.9999f) { ma = 0; full = true; }
        else ma = -chg_ma;
      }
      if (b.holdCharge() && ma < 0) held_off_ok = false;
      c.step(ma, 10000);
      if (c.soc < min_soc) min_soc = c.soc;
      t += 10000;
      b.update(t, c.mv(ma), ma > 0 ? ma * dis_scale : ma, full);
    }
  }
};

static void runTest(float cap, float dis_scale, float* got, float* scale, int* days, float* min_soc) {
  BatteryTest b;
  SimSolar s = { { cap, 0.97f }, 7, 200, dis_scale, 7, 1000 };
  ASSERT_TRUE(b.start());
  int d = 0;
  while (b.running() && d < 40) { s.day(b); d++; }
  char buf[155];
  b.format(buf, sizeof(buf), s.t);
  ASSERT_EQ(b.result(), BatteryTest::OK) << buf;
  EXPECT_LT(strlen(buf), 150u);
  EXPECT_TRUE(s.held_off_ok);
  *got = b.capacity(); *scale = b.scale(); *days = d; *min_soc = s.min_soc;
}

TEST(BatteryTest, TellsOneCellFromTwoAlsoWhenTheLoadReadsDouble) {
  for (float cap : { 1500.0f, 3400.0f, 6800.0f }) {
    for (float ds : { 1.0f, 1.8f }) {
      float got = 0, scale = 0, soc = 0; int days = 0;
      runTest(cap, ds, &got, &scale, &days, &soc);
      printf("  %.0f mAh, load shown x%.1f: %.0f mAh, scale %.2f, %d days, down to %.0f %%\n", cap, ds, got, scale, days, soc * 100);
      EXPECT_NEAR(got, cap, cap * 0.1);
      EXPECT_NEAR(scale, 1 / ds, 0.08);
      EXPECT_GT(soc, 0.7);
    }
  }
}

static void feedMs(BatteryTest& b, uint32_t& t, uint32_t ms, uint16_t mv, float ma, bool full = false) {
  for (uint32_t i = 0; i < ms / 10000 && b.running(); i++) { t += 10000; b.update(t, mv, ma, full); }
}

TEST(BatteryTest, AlwaysLetsGoOfTheCharger) {
  uint32_t t = 0xFFFFFFFFUL - 3600000UL;   // over the millis() wrap
  { BatteryTest b; b.start();
    feedMs(b, t, 60000, 4200, 0, true); EXPECT_TRUE(b.holdCharge());
    feedMs(b, t, BTEST_DRAIN_MS + 3600000UL, 4140, 8);   // hardly any drop in 7 days
    EXPECT_FALSE(b.holdCharge()); EXPECT_EQ(b.result(), BatteryTest::SMALL_DROP); }
  { BatteryTest b; b.start();
    feedMs(b, t, 60000, 4200, 0, true);
    feedMs(b, t, 20000, 3500, 110); EXPECT_TRUE(b.holdCharge());   // TX bursts only
    feedMs(b, t, 60000, 3650, 10);                                 // really low: at once
    EXPECT_FALSE(b.holdCharge()); EXPECT_EQ(b.phase(), BatteryTest::REFILL); }
  { BatteryTest b; b.start();
    feedMs(b, t, 60000, 4200, 0, true); EXPECT_TRUE(b.holdCharge());
    t += GAUGE_MAX_GAP_MS + 1; b.update(t, 4100, 10, false);
    EXPECT_FALSE(b.holdCharge()); EXPECT_EQ(b.result(), BatteryTest::GAP); }
  { BatteryTest b; b.start();   // polls go on, but no new reading comes
    feedMs(b, t, 60000, 4200, 0, true); EXPECT_TRUE(b.holdCharge());
    b.tick(t + 60000); EXPECT_TRUE(b.holdCharge());
    t += GAUGE_MAX_GAP_MS + 1; b.tick(t); EXPECT_FALSE(b.holdCharge()); EXPECT_EQ(b.result(), BatteryTest::GAP); }
  { BatteryTest b; b.start();
    feedMs(b, t, 60000, 4200, 0, true); b.stop(); EXPECT_FALSE(b.holdCharge()); EXPECT_FALSE(b.running()); }
  { BatteryTest b; b.start();
    feedMs(b, t, 60000, 4200, 0, true);
    gaugeChemistry() = 1; feedMs(b, t, 20000, 4100, 10); EXPECT_FALSE(b.holdCharge()); EXPECT_FALSE(b.start());
    gaugeChemistry() = 0; }
  { BatteryTest b; b.start();   // never full: charging is never held
    feedMs(b, t, BTEST_REFILL_MS + 60000, 3900, 1); EXPECT_EQ(b.result(), BatteryTest::NOT_FULL); }
}

TEST(BatteryGaugeEstimate, MeasuredCapacityReplacesTheEstimate) {
  BatteryGauge g;
  uint32_t t = 0;
  g.update(t, 4150, 0, 1);
  g.setMeasured(3300);
  EXPECT_TRUE(g.takeEstimateChanged());
  EXPECT_EQ(g.estimate(), 3300);
  EXPECT_EQ(g.percent(), 100);
  g.holdEstimate(true);
  for (int i = 0; i < 360 * 4; i++) { t += 10000; g.update(t, 4000, 12, 1); }
  uint16_t mv; uint32_t age;
  EXPECT_FALSE(g.anchor(&mv, &age));
}
