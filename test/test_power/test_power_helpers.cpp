#include <gtest/gtest.h>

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
