#include <gtest/gtest.h>

// Header-only forwarding policies of the repeater packet filter that need no
// radio, filesystem or clock: the per-origin advert limiter and the path-prefix
// block list. Both are pure functions of their inputs so they run on `native`.
#include "../../src/helpers/filter/AdvertLimiter.h"
#include "../../src/helpers/filter/MessageAge.h"
#include "../../src/helpers/filter/PathBlock.h"

static const uint32_t HOUR_MS = 3600UL * 1000UL;

static void origin(uint8_t* key, uint32_t n) {
  memset(key, 0x5A, ADVERT_KEY_LEN);
  key[0] = (uint8_t)(n >> 24);
  key[1] = (uint8_t)(n >> 16);
  key[2] = (uint8_t)(n >> 8);
  key[3] = (uint8_t)n;
  key[31] = (uint8_t)(n * 7);
}

// an origin is held for the window plus at most one bucket span: ADVERT_BUCKETS spans in all
static uint32_t held(const AdvertLimiter& lim) { return (uint32_t)(lim.getSpanMs() * ADVERT_BUCKETS); }

// ---- AdvertLimiter -----------------------------------------------------------

TEST(AdvertLimiter, IsOffByDefaultAndRecordsNothing) {
  AdvertLimiter lim;
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);

  EXPECT_EQ(0u, lim.getWindowHours());
  EXPECT_TRUE(lim.allow(key, 1000));
  EXPECT_TRUE(lim.allow(key, 1001));
  EXPECT_EQ(0, lim.getCount());
}

TEST(AdvertLimiter, FirstAdvertFromAnOriginPassesAndIsRemembered) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);

  EXPECT_TRUE(lim.allow(key, 1000));
  EXPECT_EQ(1, lim.getCount());
}

TEST(AdvertLimiter, RepeatWithinWindowIsDropped) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  EXPECT_FALSE(lim.allow(key, 1000 + HOUR_MS - 1));
  EXPECT_EQ(1, lim.getCount()) << "a dropped repeat is not recorded again";
}

TEST(AdvertLimiter, RepeatAfterWindowPassesAndRestartsTheWindow) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  EXPECT_TRUE(lim.allow(key, 1000 + held(lim) + 1));
  EXPECT_FALSE(lim.allow(key, 1000 + held(lim) + 10)) << "the pass must start a fresh window";
}

TEST(AdvertLimiter, OriginsAreIndependentOnTheFullKey) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t a[ADVERT_KEY_LEN], b[ADVERT_KEY_LEN];
  origin(a, 1);
  memcpy(b, a, ADVERT_KEY_LEN);
  b[20] ^= 0x01;   // same first 4 bytes: still another node
  ASSERT_TRUE(lim.allow(a, 1000));

  EXPECT_TRUE(lim.allow(b, 1001));
  EXPECT_FALSE(lim.allow(a, 1002));
  EXPECT_FALSE(lim.allow(b, 1003));
  EXPECT_EQ(2, lim.getCount());
}

TEST(AdvertLimiter, NeverForgetsARepeatInABusyNetwork) {
  AdvertLimiter lim;
  lim.setWindowHours(24);
  uint8_t key[ADVERT_KEY_LEN];
  const uint32_t n = ADVERT_NOMINAL;          // 2048 origins in the window (the old ring held 256)
  const uint32_t step = 23 * HOUR_MS / n;     // spread over 23 hours
  static bool passed[ADVERT_NOMINAL];
  int count = 0;
  for (uint32_t i = 0; i < n; i++) {
    origin(key, i);
    passed[i] = lim.allow(key, 1000 + i * step);
    if (passed[i]) count++;
  }
  EXPECT_GT(count, (int)(n * 95 / 100)) << "few false hits at the nominal load";
  for (uint32_t i = 0; i < n; i++) {
    if (!passed[i]) continue;
    origin(key, i);
    ASSERT_FALSE(lim.allow(key, 1000 + n * step + i, false)) << "origin " << i << " repeated inside the window";
  }
}

TEST(AdvertLimiter, SurvivesMillisWrapAround) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 7);
  ASSERT_TRUE(lim.allow(key, 0xFFFFFFFFu - 1000));

  EXPECT_FALSE(lim.allow(key, 500)) << "1500 ms later, across the wrap, is still inside the window";
  EXPECT_TRUE(lim.allow(key, held(lim)));
}

TEST(AdvertLimiter, AnEntryOlderThanTheMillisWrapIsNotRecentAgain) {
  AdvertLimiter lim;
  lim.setWindowHours(24);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 3);
  uint32_t ms = 1000;
  ASSERT_TRUE(lim.allow(key, ms));
  // 60 days pass with a tick every day; millis wraps at 49.7 days
  for (int day = 1; day <= 60; day++) {
    ms += 24u * 3600u * 1000u;   // unsigned wrap is intended
    lim.tick(ms);
  }
  EXPECT_TRUE(lim.allow(key, ms)) << "60 days old: the window (24h) is long over";
  EXPECT_FALSE(lim.allow(key, ms + 1000)) << "and a new window has started";
}

TEST(AdvertLimiter, LookingDoesNotRecord) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 9);
  EXPECT_TRUE(lim.allow(key, 1000, false));
  EXPECT_EQ(0, lim.getCount());
  EXPECT_TRUE(lim.allow(key, 1001, false)) << "still nothing recorded";
  EXPECT_TRUE(lim.allow(key, 1002, true));
  EXPECT_FALSE(lim.allow(key, 1003, false));
}

TEST(AdvertLimiter, ClearAndSaltForgetEveryOrigin) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));
  lim.clear();
  EXPECT_EQ(0, lim.getCount());
  EXPECT_TRUE(lim.allow(key, 1001));
  lim.setSalt(1234);
  EXPECT_TRUE(lim.allow(key, 1002));
}

TEST(AdvertLimiter, TurningTheWindowOffStopsDropping) {
  AdvertLimiter lim;
  lim.setWindowHours(1);
  uint8_t key[ADVERT_KEY_LEN];
  origin(key, 1);
  ASSERT_TRUE(lim.allow(key, 1000));

  lim.setWindowHours(0);

  EXPECT_TRUE(lim.allow(key, 1001));
}

// ---- PathBlock: parsing -------------------------------------------------------

TEST(PathBlockParse, AcceptsTwoToEightHexDigits) {
  PathPrefix p;

  ASSERT_TRUE(FilterPath::parse("A1", &p));
  EXPECT_EQ(1, p.len);
  EXPECT_EQ(0xA1, p.bytes[0]);

  ASSERT_TRUE(FilterPath::parse("a1b2c3d4", &p));
  EXPECT_EQ(4, p.len);
  EXPECT_EQ(0xA1, p.bytes[0]);
  EXPECT_EQ(0xB2, p.bytes[1]);
  EXPECT_EQ(0xC3, p.bytes[2]);
  EXPECT_EQ(0xD4, p.bytes[3]);
}

TEST(PathBlockParse, RejectsMalformedInput) {
  PathPrefix p;

  EXPECT_FALSE(FilterPath::parse("", &p));
  EXPECT_FALSE(FilterPath::parse("A", &p)) << "odd digit count";
  EXPECT_FALSE(FilterPath::parse("A1B", &p)) << "odd digit count";
  EXPECT_FALSE(FilterPath::parse("A1B2C3D4E5", &p)) << "more than 4 bytes";
  EXPECT_FALSE(FilterPath::parse("G1", &p)) << "not hex";
  EXPECT_FALSE(FilterPath::parse("0x", &p)) << "not hex";
  EXPECT_FALSE(FilterPath::parse(nullptr, &p));
}

TEST(PathBlockParse, FormatsBackToUppercaseHex) {
  PathPrefix p;
  ASSERT_TRUE(FilterPath::parse("a1b2", &p));

  char out[12];
  FilterPath::format(out, sizeof(out), p);

  EXPECT_STREQ("A1B2", out);
}

// ---- PathBlock: matching ------------------------------------------------------

static int slots(PathPrefix* list, int n, const char* const* hex) {
  for (int i = 0; i < n; i++) {
    if (hex[i] == nullptr) { list[i].len = 0; continue; }
    if (!FilterPath::parse(hex[i], &list[i])) return -1;
  }
  return n;
}

TEST(PathBlockMatch, FindsAOneBytePrefixAnywhereInTheFloodPath) {
  const uint8_t path[] = { 0x10, 0xA1, 0xB2 };
  PathPrefix list[2];
  const char* hex[] = { "C3", "A1" };
  ASSERT_EQ(2, slots(list, 2, hex));

  EXPECT_EQ(1, FilterPath::findMatch(path, 1, 3, list, 2));
}

TEST(PathBlockMatch, ReturnsMinusOneWhenNothingMatches) {
  const uint8_t path[] = { 0x10, 0xA1, 0xB2 };
  PathPrefix list[1];
  const char* hex[] = { "C3" };
  ASSERT_EQ(1, slots(list, 1, hex));

  EXPECT_EQ(-1, FilterPath::findMatch(path, 1, 3, list, 1));
  EXPECT_EQ(-1, FilterPath::findMatch(path, 1, 0, list, 1)) << "empty path";
}

TEST(PathBlockMatch, AWiderPrefixMatchesOnTheBytesThePathHolds) {
  const uint8_t path[] = { 0xA1, 0xB2 };   // two 1-byte hashes: A1, B2
  PathPrefix list[1];
  const char* hex[] = { "A1B2" };
  ASSERT_EQ(1, slots(list, 1, hex));

  EXPECT_EQ(0, FilterPath::findMatch(path, 1, 2, list, 1))
      << "a full ID A1B2 on a 1-byte path is the entry A1 (all the packet says about it)";

  const uint8_t other[] = { 0xB2, 0xA2 };
  EXPECT_EQ(-1, FilterPath::findMatch(other, 1, 2, list, 1))
      << "A1B2 is not B2 then A1: entries are compared one at a time";

  const uint8_t two[] = { 0xA1, 0xB3 };   // one 2-byte hash A1B3
  EXPECT_EQ(-1, FilterPath::findMatch(two, 2, 1, list, 1)) << "2-byte path: both bytes must agree";
}

TEST(PathBlockMatch, ComparesAlignedToTheHashSize) {
  const uint8_t path[] = { 0xA1, 0xB2, 0xC3, 0xD4 };   // two 2-byte hashes: A1B2, C3D4
  PathPrefix list[3];
  const char* hex[] = { "B2C3", "C3", "A1B2" };
  ASSERT_EQ(3, slots(list, 3, hex));

  EXPECT_EQ(1, FilterPath::findMatch(path, 2, 2, list, 3))
      << "B2C3 straddles two IDs and must not match; C3 is the start of the second ID";
}

TEST(PathBlockMatch, SkipsEmptySlotsAndReportsTheFirstHit) {
  const uint8_t path[] = { 0xA1, 0xB2 };
  PathPrefix list[3];
  const char* hex[] = { nullptr, "B2", "A1" };
  ASSERT_EQ(3, slots(list, 3, hex));

  EXPECT_EQ(1, FilterPath::findMatch(path, 1, 2, list, 3));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

// ---- MessageAge ---------------------------------------------------------------

static const uint32_t CLOCK_NOW = 1790000000;   // Sep 2026: a set clock
static const uint32_t BOOT_CLOCK = 1715770351;  // 15 May 2024: what an unset clock boots at
static const uint32_t MIN_S = 60;

TEST(MessageAge, ClockSetOnlyFromTheCutoffOn) {
  EXPECT_FALSE(MessageAge::clockSet(BOOT_CLOCK));
  EXPECT_FALSE(MessageAge::clockSet(MessageAge::CLOCK_SET_AFTER - 1));
  EXPECT_TRUE(MessageAge::clockSet(MessageAge::CLOCK_SET_AFTER));
  EXPECT_TRUE(MessageAge::clockSet(CLOCK_NOW));
}

TEST(MessageAge, OffWhenMaxIsZero) {
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW - 30 * 24 * 3600, CLOCK_NOW, 0));
}

TEST(MessageAge, DropsOnlyWhatIsOlderThanTheLimit) {
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW, CLOCK_NOW, 30));
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW - 30 * MIN_S, CLOCK_NOW, 30));   // exactly at the limit
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW - 30 * MIN_S - 1, CLOCK_NOW, 30));
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW - 3 * 24 * 3600, CLOCK_NOW, 30));
}

TEST(MessageAge, DropsWhatIsStampedFurtherAheadThanTheLimit) {
  // a spoofed stamp days ahead (still inside the malformed scan's week) would
  // otherwise never age out within the limit
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW + 30 * MIN_S, CLOCK_NOW, 30));   // exactly at the limit
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW + 30 * MIN_S + 1, CLOCK_NOW, 30));
  EXPECT_TRUE(MessageAge::outsideLimit(CLOCK_NOW + 56 * 3600, CLOCK_NOW, 30));
  EXPECT_FALSE(MessageAge::outsideLimit(CLOCK_NOW + 10 * MIN_S, CLOCK_NOW, 60));
}

TEST(MessageAge, FutureStampIsNotJudgedWhileTheClockIsUnset) {
  EXPECT_FALSE(MessageAge::outsideLimit(BOOT_CLOCK + 3 * 24 * 3600, BOOT_CLOCK, 30));
}

TEST(MessageAge, ZeroStampIsOutsideTheLimit) {
  EXPECT_TRUE(MessageAge::outsideLimit(0, CLOCK_NOW, 60));
}

TEST(MessageAge, InactiveWhileTheClockIsUnset) {
  // an unset clock would make every current message look far in the future,
  // and a message stamped before boot look old: never judge age against it
  EXPECT_FALSE(MessageAge::outsideLimit(BOOT_CLOCK - 3 * 24 * 3600, BOOT_CLOCK, 30));
  EXPECT_FALSE(MessageAge::outsideLimit(0, BOOT_CLOCK, 30));
}

TEST(MessageAge, LimitIsCappedAtOneWeek) {
  EXPECT_EQ(7u * 24u * 60u, (unsigned)FILTER_AGE_MAX_MINS);
}

TEST(MessageAgeImplausible, ZeroStampIsAlwaysImplausible) {
  EXPECT_TRUE(MessageAge::implausible(0, CLOCK_NOW));
  EXPECT_TRUE(MessageAge::implausible(0, BOOT_CLOCK));
}

TEST(MessageAgeImplausible, OutsideOneWeekIsImplausibleWithASetClock) {
  const uint32_t week = 7 * 24 * 3600;
  EXPECT_FALSE(MessageAge::implausible(CLOCK_NOW - week, CLOCK_NOW));
  EXPECT_FALSE(MessageAge::implausible(CLOCK_NOW + week, CLOCK_NOW));
  EXPECT_TRUE(MessageAge::implausible(CLOCK_NOW - week - 1, CLOCK_NOW));
  EXPECT_TRUE(MessageAge::implausible(CLOCK_NOW + week + 1, CLOCK_NOW));
}

TEST(MessageAgeImplausible, WindowIsNotAppliedWhileTheClockIsUnset) {
  // before this guard, a repeater without a set clock dropped every current
  // Public message as "time" malformed once the malformed scan was on
  EXPECT_FALSE(MessageAge::implausible(CLOCK_NOW, BOOT_CLOCK));
}
