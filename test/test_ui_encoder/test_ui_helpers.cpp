#include <gtest/gtest.h>

#include "../../examples/companion_radio/ui-encoder/UIHelpers.h"

// ---- UTF-8

TEST(UIHelpers, Utf8LenCountsCharactersNotBytes) {
  EXPECT_EQ(0, ui::utf8Len(""));
  EXPECT_EQ(5, ui::utf8Len("hello"));
  EXPECT_EQ(4, ui::utf8Len("Здр!"));
}

TEST(UIHelpers, Utf8SkipAndSliceStayOnCharacterBoundaries) {
  const char* s = "Аз съм";
  EXPECT_STREQ("съм", ui::utf8Skip(s, 3));
  EXPECT_STREQ("", ui::utf8Skip(s, 100));

  char buf[16];
  ui::utf8Slice(buf, sizeof(buf), s, 3, 2);
  EXPECT_STREQ("съ", buf);
  // a tiny buffer truncates instead of overflowing
  ui::utf8Slice(buf, 3, s, 0, 6);
  EXPECT_EQ(2u, strlen(buf));
}

TEST(UIHelpers, WrapBreaksAtTheLastSpaceThatFits) {
  const char* text = "Waiting at the entrance for 10 minutes.";
  uint8_t starts[8], lens[8];
  int n = ui::wrapLines(text, 21, starts, lens, 8);
  ASSERT_EQ(3, n);
  EXPECT_EQ(0, starts[0]);
  EXPECT_EQ(14, lens[0]);                   // "Waiting at the"
  EXPECT_EQ(std::string("entrance for 10"), std::string(text + starts[1], lens[1]));
  EXPECT_EQ(std::string("minutes."), std::string(text + starts[2]));
}

TEST(UIHelpers, WrapSplitsAWordLongerThanALine) {
  const char* text = "абвгдежзийклмнопрстуфхцч";   // 24 Cyrillic letters, no space
  uint8_t starts[4], lens[4];
  int n = ui::wrapLines(text, 21, starts, lens, 4);
  ASSERT_EQ(2, n);
  EXPECT_EQ(21, lens[0]);
  EXPECT_EQ(3, lens[1]);
  EXPECT_EQ(42, starts[1]);                 // 21 two-byte characters
}

TEST(UIHelpers, WrapStopsAtMaxLines) {
  uint8_t starts[2], lens[2];
  EXPECT_EQ(2, ui::wrapLines("a b c d e f g h", 3, starts, lens, 2));
  EXPECT_EQ(0, ui::wrapLines("   ", 21, starts, lens, 2));
}

// ---- battery

TEST(UIHelpers, LipoPercentFollowsTheCurve) {
  EXPECT_EQ(0, ui::lipoPercent(3000));
  EXPECT_EQ(0, ui::lipoPercent(3300));      // shutdown voltage is empty
  EXPECT_EQ(25, ui::lipoPercent(3700));
  EXPECT_EQ(80, ui::lipoPercent(4000));
  EXPECT_EQ(100, ui::lipoPercent(4200));
  EXPECT_EQ(100, ui::lipoPercent(4350));
  EXPECT_EQ(68, ui::lipoPercent(3920));     // interpolated between 3900 and 4000
}

TEST(UIHelpers, LipoPercentNeverDecreasesWithVoltage) {
  int prev = 0;
  for (int mv = 3000; mv <= 4300; mv += 5) {
    int p = ui::lipoPercent((uint16_t)mv);
    EXPECT_GE(p, prev) << mv;
    prev = p;
  }
}

// ---- time

TEST(UIHelpers, CivilDateRoundTrip) {
  EXPECT_EQ(0, ui::daysFromCivil(1970, 1, 1));
  EXPECT_EQ(11016, ui::daysFromCivil(2000, 2, 29));
  for (int32_t z = 0; z < 30000; z += 37) {
    int32_t y; uint32_t m, d;
    ui::civilFromDays(z, y, m, d);
    EXPECT_EQ(z, ui::daysFromCivil(y, m, d));
  }
}

TEST(UIHelpers, EuSummerTimeEdges2026) {
  const uint32_t start = 1774746000UL;   // 2026-03-29 01:00 UTC
  const uint32_t end = 1792890000UL;     // 2026-10-25 01:00 UTC
  EXPECT_EQ(start, ui::lastSunday0100(2026, 3));
  EXPECT_EQ(end, ui::lastSunday0100(2026, 10));
  EXPECT_FALSE(ui::euSummerTime(start - 1));
  EXPECT_TRUE(ui::euSummerTime(start));
  EXPECT_TRUE(ui::euSummerTime(end - 1));
  EXPECT_FALSE(ui::euSummerTime(end));
  EXPECT_TRUE(ui::euSummerTime(1782907200UL));    // 2026-07-01
  EXPECT_FALSE(ui::euSummerTime(1768478400UL));   // 2026-01-15
}

TEST(UIHelpers, EuSummerTimeEdges2024) {
  EXPECT_EQ(1711846800UL, ui::lastSunday0100(2024, 3));    // 2024-03-31
  EXPECT_EQ(1729990800UL, ui::lastSunday0100(2024, 10));   // 2024-10-27
}

TEST(UIHelpers, LocalTimeAddsZoneAndSummerHour) {
  const uint32_t july = 1782907200UL, jan = 1768478400UL;
  EXPECT_EQ(july + 3 * 3600, ui::localTime(july, 2, true));
  EXPECT_EQ(july + 2 * 3600, ui::localTime(july, 2, false));
  EXPECT_EQ(jan + 2 * 3600, ui::localTime(jan, 2, true));
  EXPECT_EQ(jan - 5 * 3600, ui::localTime(jan, -5, true));
  EXPECT_EQ(jan + 5 * 3600 + 1800, ui::localTime(jan, 5.5f, false));   // half-hour zone (tz.offset is a float)
  EXPECT_EQ(jan - 3 * 3600 - 1800, ui::localTime(jan, -3.5f, false));
}

// ---- encoder acceleration

TEST(UIHelpers, AccelerationOnlyForFastTurnsInOneDirection) {
  EXPECT_EQ(1, ui::accelSteps(10, false));
  EXPECT_EQ(5, ui::accelSteps(10, true));
  EXPECT_EQ(3, ui::accelSteps(45, true));
  EXPECT_EQ(2, ui::accelSteps(80, true));
  EXPECT_EQ(1, ui::accelSteps(100, true));
  EXPECT_EQ(1, ui::accelSteps(5000, true));
}

TEST(UIHelpers, QuietHoursWrapPastMidnight) {
  const uint32_t day = 20000 * 86400UL;
  EXPECT_FALSE(ui::quietNow(day + 23 * 3600, 0));        // off
  EXPECT_TRUE(ui::quietNow(day + 23 * 3600, 1));         // 22-07
  EXPECT_TRUE(ui::quietNow(day + 3 * 3600, 1));
  EXPECT_FALSE(ui::quietNow(day + 7 * 3600, 1));         // ends at 7:00
  EXPECT_FALSE(ui::quietNow(day + 21 * 3600 + 59 * 60, 1));
  EXPECT_FALSE(ui::quietNow(day + 23 * 3600, 3));        // 00-07
  EXPECT_TRUE(ui::quietNow(day + 30 * 60, 3));
  EXPECT_FALSE(ui::quietNow(day + 2 * 3600, QUIET_PRESETS));   // a bad value is off
}

// ---- range test

TEST(UIHelpers, LinkBarsFollowTheAppThresholds) {
  EXPECT_EQ(5, ui::linkBars(40));    // 10 dB
  EXPECT_EQ(4, ui::linkBars(39));
  EXPECT_EQ(4, ui::linkBars(20));    // 5 dB
  EXPECT_EQ(3, ui::linkBars(0));
  EXPECT_EQ(2, ui::linkBars(-1));
  EXPECT_EQ(2, ui::linkBars(-30));   // -7.5 dB
  EXPECT_EQ(1, ui::linkBars(-31));
}

TEST(UIHelpers, RangePulsesFollowTheWeakerDirection) {
  EXPECT_EQ(5, ui::rangePulses(60, 48));
  EXPECT_EQ(2, ui::rangePulses(60, -20));    // one good direction does not help
  EXPECT_EQ(2, ui::rangePulses(-20, 60));
  EXPECT_EQ(1, ui::rangePulses(-60, -50));
  EXPECT_EQ(3, ui::rangePulses(4, 4));
}

TEST(UIHelpers, GraphRowsSpanMinusTwentyToPlusFifteen) {
  EXPECT_EQ(10, ui::graphY(60, 10, 20));     // +15 dB: top row
  EXPECT_EQ(29, ui::graphY(-80, 10, 20));    // -20 dB: bottom row
  EXPECT_EQ(10, ui::graphY(127, 10, 20));    // clamped
  EXPECT_EQ(29, ui::graphY(-128, 10, 20));
  int zero = ui::graphY(0, 10, 20);
  EXPECT_GT(zero, 10);
  EXPECT_LT(zero, 29);
  EXPECT_LT(ui::graphY(20, 10, 20), ui::graphY(-20, 10, 20));   // better SNR is higher up
}

// ---- profiles

TEST(UIHelpers, ProfilesStartFromTheSnapshot) {
  const ui::ProfState snap = { 0, 0, 10, 1, 0 };
  ui::ProfState q = ui::profileTarget(snap, ui::PROF_QUIET, 1);
  EXPECT_EQ(1, q.vibe_quiet);
  EXPECT_EQ(1, q.buzzer_quiet);
  EXPECT_EQ(1, q.bright);
  EXPECT_EQ(1, q.tx);                         // quiet still transmits
  EXPECT_EQ(0, q.repeat);
  ui::ProfState s = ui::profileTarget(snap, ui::PROF_STEALTH, 1);
  EXPECT_EQ(1, s.vibe_quiet);
  EXPECT_EQ(0, s.tx);                         // receive only
  ui::ProfState e = ui::profileTarget(snap, ui::PROF_EMERGENCY, 1);
  EXPECT_EQ(1, e.repeat);
  EXPECT_EQ(1, e.tx);
  EXPECT_EQ(0, e.vibe_quiet);                 // emergency keeps the sound settings
  EXPECT_EQ(10, e.bright);
  ui::ProfState n = ui::profileTarget(snap, ui::PROF_NORMAL, 1);
  EXPECT_EQ(0, memcmp(&n, &snap, sizeof(n)));   // Normal restores it exactly
}

TEST(UIHelpers, EmergencyTurnsTransmitOnEvenIfTheSnapshotHadItOff) {
  const ui::ProfState snap = { 1, 1, 3, 0, 0 };
  ui::ProfState e = ui::profileTarget(snap, ui::PROF_EMERGENCY, 1);
  EXPECT_EQ(1, e.tx);
  EXPECT_EQ(1, e.vibe_quiet);                 // and does not undo what was already quiet
  ui::ProfState n = ui::profileTarget(snap, ui::PROF_NORMAL, 1);
  EXPECT_EQ(0, n.tx);
}

TEST(UIHelpers, ProfileFileRoundTripsAndRejectsDamage) {
  const ui::ProfState snap = { 0, 1, 12, 1, 0 };
  uint8_t buf[PROF_FILE_LEN];
  ui::profEncode(ui::PROF_STEALTH, snap, buf);
  uint8_t cur = 0;
  ui::ProfState got = {};
  ASSERT_TRUE(ui::profDecode(buf, sizeof(buf), 13, cur, got));
  EXPECT_EQ(ui::PROF_STEALTH, cur);
  EXPECT_EQ(0, memcmp(&got, &snap, sizeof(got)));

  uint8_t bad[PROF_FILE_LEN];
  memcpy(bad, buf, sizeof(bad));
  bad[4] ^= 1;                                // checksum
  EXPECT_FALSE(ui::profDecode(bad, sizeof(bad), 13, cur, got));
  EXPECT_FALSE(ui::profDecode(buf, sizeof(buf) - 1, 13, cur, got));   // short
  EXPECT_FALSE(ui::profDecode(buf, 0, 13, cur, got));                 // missing
  ui::profEncode(9, snap, bad);               // unknown profile
  EXPECT_FALSE(ui::profDecode(bad, sizeof(bad), 13, cur, got));
  const ui::ProfState wild = { 0, 0, 14, 1, 0 };   // brightness out of range
  ui::profEncode(ui::PROF_QUIET, wild, bad);
  EXPECT_FALSE(ui::profDecode(bad, sizeof(bad), 13, cur, got));
}

int main(int argc, char **argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

// ---- chat separator row

TEST(UIHelpers, SeparatorRowIsTheTopRowWhenTheGlyphsStartBelowIt) {
  EXPECT_EQ(0, ui::sepRow(1, 0));   // large / medium: glyphs start on row 1 of their cell, row 0 is blank
  EXPECT_EQ(0, ui::sepRow(1, 1));
  EXPECT_EQ(0, ui::sepRow(0, 1));   // small: the 6x12 font leaves its row 0 to ` Ё Й
  EXPECT_EQ(-1, ui::sepRow(0, 0));  // tiny: glyphs reach row 0, so the last row of the line above
}

// ---- radio text

TEST(UIHelpers, BandwidthDropsTrailingZeros) {
  char b[12];
  ui::formatBw(b, sizeof(b), 250.0f);  EXPECT_STREQ("250", b);
  ui::formatBw(b, sizeof(b), 62.5f);   EXPECT_STREQ("62.5", b);
  ui::formatBw(b, sizeof(b), 7.8f);    EXPECT_STREQ("7.8", b);
  ui::formatBw(b, sizeof(b), 31.25f);  EXPECT_STREQ("31.25", b);
  ui::formatBw(b, sizeof(b), 10.4f);   EXPECT_STREQ("10.4", b);
}

TEST(UIHelpers, HopsPrefixShowsDirectAndHopsButNotUnknown) {
  char b[8];
  ui::formatHops(b, sizeof(b), 0, 0xFF);    EXPECT_STREQ("(0)", b);
  ui::formatHops(b, sizeof(b), 2, 0xFF);    EXPECT_STREQ("(2)", b);
  ui::formatHops(b, sizeof(b), 0x43, 0xFF); EXPECT_STREQ("(3)", b);   // hash size bits above the count
  ui::formatHops(b, sizeof(b), 0xFF, 0xFF); EXPECT_STREQ("", b);
}

TEST(UIHelpers, LoraAirtimeCalculatesReasonableMs) {
  // EU/UK Narrow: SF8 BW62.5 CR8, 32 bytes payload, 16 preamble symbols
  uint32_t narrow = ui::loraAirtimeMs(8, 62.5f, 8, 32, 16);
  EXPECT_GT(narrow, 200u);
  EXPECT_LT(narrow, 450u);
  // Higher SF or narrower BW -> longer airtime
  EXPECT_GT(ui::loraAirtimeMs(11, 62.5f, 5, 32, 16), narrow);
  EXPECT_EQ(0u, ui::loraAirtimeMs(0, 62.5f, 5, 32, 16));
}

TEST(UIHelpers, PacketTypeNamesCoverKnownTypes) {
  EXPECT_STREQ("ADV", ui::packetTypeName(4));
  EXPECT_STREQ("TXT", ui::packetTypeName(2));
  EXPECT_STREQ("ACK", ui::packetTypeName(3));
  EXPECT_STREQ("TRC", ui::packetTypeName(9));
}

TEST(UIHelpers, MaidenheadLocatorMatchesSofia) {
  char g[8];
  ui::maidenhead(g, sizeof(g), 42.6977, 23.3219);
  EXPECT_STREQ("KN12pq", g);
}

TEST(UIHelpers, GeoDistBearingComputesDistanceAndCompass) {
  float dist = 0; int deg = 0;
  // Sofia to Plovdiv (~132 km ESE)
  ui::geoDistBearing(42.6977, 23.3219, 42.1354, 24.7453, dist, deg);
  EXPECT_GT(dist, 125000.0f);
  EXPECT_LT(dist, 140000.0f);
  EXPECT_STREQ("SE", ui::compassDir(deg));
  EXPECT_STREQ("N", ui::compassDir(0));
  EXPECT_STREQ("N", ui::compassDir(355));
  EXPECT_STREQ("E", ui::compassDir(90));
  EXPECT_STREQ("W", ui::compassDir(270));
}

TEST(UIHelpers, ParseLppTelemetryDecodesBattTempHum) {
  // ch1 voltage 3.92V (392 = 0x0188), ch1 temp 21.5C (215 = 0x00D7), ch1 hum 48% (96 = 0x60)
  const uint8_t pkt[] = { 1, 116, 0x01, 0x88,  1, 103, 0x00, 0xD7,  1, 104, 0x60 };
  uint16_t mv = 0; int16_t t10 = 0; uint8_t hum = 0;
  bool hb = false, ht = false, hh = false;
  EXPECT_TRUE(ui::parseLppTelemetry(pkt, sizeof(pkt), mv, t10, hum, hb, ht, hh));
  EXPECT_TRUE(hb); EXPECT_EQ(3920u, mv);
  EXPECT_TRUE(ht); EXPECT_EQ(215, t10);
  EXPECT_TRUE(hh); EXPECT_EQ(48u, hum);
}

TEST(UIHelpers, ParseLppTelemetrySkipsOtherSensorTypes) {
  // generic sensor (100, 4 B), altitude (121, 2 B), colour (135, 3 B), then the temperature still counts
  const uint8_t pkt[] = { 2, 100, 0, 0, 0, 7,  2, 121, 0x01, 0x2C,  2, 135, 1, 2, 3,  3, 103, 0xFF, 0x9C };
  uint16_t mv = 0; int16_t t10 = 0; uint8_t hum = 0;
  bool hb = false, ht = false, hh = false;
  EXPECT_TRUE(ui::parseLppTelemetry(pkt, sizeof(pkt), mv, t10, hum, hb, ht, hh));
  EXPECT_FALSE(hb);
  EXPECT_TRUE(ht); EXPECT_EQ(-100, t10);
}

TEST(UIHelpers, LoraAirtimeCountsTheLongerPreamble) {
  // MeshCore sends 32 preamble symbols at SF<=8: 16 more symbols of 4.096 ms at SF8 / 62.5 kHz
  uint32_t p16 = ui::loraAirtimeMs(8, 62.5f, 8, 32, 16), p32 = ui::loraAirtimeMs(8, 62.5f, 8, 32, 32);
  EXPECT_NEAR(65.5, (double)(p32 - p16), 1.0);
}

TEST(UIHelpers, JoyRepeatStepAcceleratesOnLongHold) {
  EXPECT_EQ(1, ui::joyRepeatStep(0));
  EXPECT_EQ(1, ui::joyRepeatStep(11));
  EXPECT_EQ(2, ui::joyRepeatStep(12));
  EXPECT_EQ(2, ui::joyRepeatStep(23));
  EXPECT_EQ(3, ui::joyRepeatStep(24));
}

TEST(UIHelpers, RemapDirIdxHandlesAxesAndFlip180) {
  // 0=UP, 1=DOWN, 2=LEFT, 3=RIGHT
  EXPECT_EQ(0u, ui::remapDirIdx(0, 0, false));
  EXPECT_EQ(1u, ui::remapDirIdx(0, 0, true));   // flip 180: UP -> DOWN
  EXPECT_EQ(3u, ui::remapDirIdx(2, 0, true));   // flip 180: LEFT -> RIGHT
  EXPECT_EQ(1u, ui::remapDirIdx(0, 1, false));  // flip UD only
  EXPECT_EQ(2u, ui::remapDirIdx(2, 1, false));  // LEFT unaffected by flip UD
  EXPECT_EQ(2u, ui::remapDirIdx(0, 4, false));  // swap axes: UP -> LEFT
  EXPECT_EQ(3u, ui::remapDirIdx(0, 4, true));   // swap + flip 180: UP -> LEFT -> RIGHT
}
