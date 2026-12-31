#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

#include "../../examples/simple_room_server/RoomAirtime.h"
#include "../../examples/simple_room_server/RoomMembers.h"
#include "../../examples/simple_room_server/RoomPostStore.h"

// segment files in RAM; `budget` is the flash space left, `cut` drops the end of the next write
class FakeIO : public RoomPostIO {
public:
  std::map<uint32_t, std::vector<uint8_t>> files;
  size_t budget = SIZE_MAX;
  size_t cut = 0;

  int list(uint32_t* out, int max) override {
    int n = 0;
    for (auto& f : files) if (n < max) out[n++] = f.first;
    return n;
  }
  size_t size(uint32_t seg) override { return files.count(seg) ? files[seg].size() : 0; }
  bool read(uint32_t seg, size_t offset, void* buf, size_t len) override {
    if (!files.count(seg) || offset + len > files[seg].size()) return false;
    memcpy(buf, files[seg].data() + offset, len);
    return true;
  }
  bool append(uint32_t seg, const void* buf, size_t len) override {
    size_t used = 0;
    for (auto& f : files) used += f.second.size();
    if (used + len > budget) return false;
    size_t n = len - cut;
    bool ok = cut == 0;
    cut = 0;
    const uint8_t* p = (const uint8_t*)buf;
    files[seg].insert(files[seg].end(), p, p + n);
    return ok;
  }
  void remove(uint32_t seg) override { files.erase(seg); }
};

static uint8_t KEY_A[32] = { 1 }, KEY_B[32] = { 2 };
static const uint32_t DAY = 24 * 60 * 60, NOW = 1800000000;

static std::string textAt(RoomPostStore& s, int i) {
  RoomPostRec r;
  return s.read(i, r) ? std::string(r.text) : std::string("?");
}
static void trimAll(RoomPostStore& s) { while (s.trim()) { } }

TEST(RoomPostStore, AddReadReload) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  EXPECT_EQ(s.add(KEY_A, 100, "one"), 100u);
  EXPECT_EQ(s.add(KEY_B, 100, "two"), 101u);   // timestamps only go up
  EXPECT_EQ(s.add(KEY_A, 50, "three"), 102u);
  EXPECT_EQ(s.firstAfter(100), 1);
  EXPECT_TRUE(s.authorIs(1, KEY_B));

  static RoomPostStore again;
  again.begin(&io);
  ASSERT_EQ(again.count(), 3);
  EXPECT_EQ(again.lastTimestamp(), 102u);
  EXPECT_EQ(textAt(again, 2), "three");
}

TEST(RoomPostStore, RingWrapsAndOldFilesGoLater) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  for (int i = 0; i < ROOM_POSTS_MAX + 250; i++) ASSERT_NE(s.add(KEY_A, 1000 + i, std::to_string(i).c_str()), 0u);
  EXPECT_EQ(s.count(), ROOM_POSTS_MAX);
  EXPECT_EQ(textAt(s, 0), "250");
  EXPECT_EQ(io.files.size(), 13u);   // add() deletes nothing
  EXPECT_TRUE(s.trim());             // one file a call
  EXPECT_EQ(io.files.size(), 12u);
  trimAll(s);
  EXPECT_EQ(io.files.size(), 11u);   // the one with post 250 stays

  static RoomPostStore again;
  again.begin(&io);
  ASSERT_EQ(again.count(), ROOM_POSTS_MAX);
  EXPECT_EQ(textAt(again, 0), "250");
  EXPECT_EQ(textAt(again, ROOM_POSTS_MAX - 1), std::to_string(ROOM_POSTS_MAX + 249));
}

TEST(RoomPostStore, ExpiryAfterThirtyDays) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  s.add(KEY_A, NOW - 40 * DAY, "old");
  s.add(KEY_A, NOW - 31 * DAY, "older than a month");
  s.add(KEY_A, NOW - 29 * DAY, "kept");
  EXPECT_EQ(s.staleCount(NOW), 2);
  s.expire(NOW);
  ASSERT_EQ(s.count(), 1);
  EXPECT_EQ(textAt(s, 0), "kept");

  s.expire(NOW + 10 * DAY);
  EXPECT_EQ(s.count(), 0);
  trimAll(s);
  EXPECT_TRUE(io.files.empty());
  EXPECT_NE(s.add(KEY_A, NOW + 10 * DAY, "next"), 0u);
  EXPECT_EQ(s.count(), 1);
}

TEST(RoomPostStore, PostsFromBeforeTheClockWasSetAreNotAged) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  const uint32_t unset = NOW - 300 * DAY;   // where a clock that was never set starts
  s.add(KEY_A, unset, "before the clock", ROOM_POST_UNSYNCED);
  EXPECT_EQ(s.staleCount(NOW), 0);
  s.expire(NOW);
  EXPECT_EQ(s.count(), 1);

  s.add(KEY_A, NOW, "after");
  EXPECT_EQ(s.staleCount(NOW + 29 * DAY), 0);
  static RoomPostStore again;   // the mark is in flash
  again.begin(&io);
  EXPECT_EQ(again.staleCount(NOW + 29 * DAY), 0);
  EXPECT_EQ(again.staleCount(NOW + 31 * DAY), 2);   // goes with the later one
}

TEST(RoomPostStore, AHalfWrittenRecordIsSkipped) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  s.add(KEY_A, 100, "one");
  s.add(KEY_A, 101, "two");
  io.files[1].resize(io.files[1].size() - 50);   // the power went in the middle of the second

  static RoomPostStore again;
  again.begin(&io);
  ASSERT_EQ(again.count(), 1);
  EXPECT_NE(again.add(KEY_A, 102, "three"), 0u);
  EXPECT_EQ(io.files.size(), 2u);   // never written behind the broken one

  static RoomPostStore third;
  third.begin(&io);
  ASSERT_EQ(third.count(), 2);
  EXPECT_EQ(textAt(third, 1), "three");
}

TEST(RoomPostStore, AShortWriteGoesToANewFile) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  s.add(KEY_A, 100, "one");
  io.cut = 10;
  EXPECT_NE(s.add(KEY_A, 101, "two"), 0u);
  static RoomPostStore again;
  again.begin(&io);
  ASSERT_EQ(again.count(), 2);
  EXPECT_EQ(textAt(again, 1), "two");
}

TEST(RoomPostStore, AFullFlashGivesUpTheOldestFile) {
  FakeIO io;
  static RoomPostStore s;
  s.begin(&io);
  io.budget = 250 * sizeof(RoomPostRec);
  for (int i = 0; i < 400; i++) ASSERT_NE(s.add(KEY_A, 100 + i, std::to_string(i).c_str()), 0u) << i;
  EXPECT_EQ(textAt(s, s.count() - 1), "399");
  EXPECT_LE(s.count(), 250);
}

TEST(RoomMembers, FlagsMoveWithTheirMember) {
  RoomMembers m;
  uint8_t c[32] = { 3 };
  m.add(KEY_A, "a");
  m.add(KEY_B, "b");
  m.add(c, "c");
  m.setReadOnly(2, true);
  m.setPacksText(1, true);
  m.setReadsMulti(2, true);
  EXPECT_TRUE(m.remove(KEY_A));
  EXPECT_TRUE(m.readsMulti(1));
  EXPECT_FALSE(m.readsMulti(0));
  EXPECT_EQ(m.find(c), 1);
  EXPECT_TRUE(m.isReadOnly(1));
  EXPECT_FALSE(m.isReadOnly(0));
  EXPECT_TRUE(m.packsText(0));
  EXPECT_FALSE(m.packsText(1));
  EXPECT_EQ(m.add(KEY_A, NULL), 2);
  EXPECT_FALSE(m.isReadOnly(2));
  EXPECT_FALSE(m.readsMulti(2));
}

TEST(RoomMembers, Full) {
  RoomMembers m;
  uint8_t k[32] = { 0 };
  for (int i = 0; i < ROOM_MAX_MEMBERS; i++) {
    k[0] = i + 1;
    ASSERT_EQ(m.add(k, "x"), i);
  }
  k[0] = 200;
  EXPECT_EQ(m.add(k, "y"), -1);
  k[0] = 32;
  EXPECT_EQ(m.add(k, "renamed"), 31);
}

TEST(RoomPath, Reversed) {
  uint8_t out[8] = { 0 };
  const uint8_t one[3] = { 10, 20, 30 };
  EXPECT_EQ(roomReversePath(out, one, 3), 3);
  EXPECT_EQ(out[0], 30); EXPECT_EQ(out[1], 20); EXPECT_EQ(out[2], 10);
  const uint8_t two[4] = { 1, 2, 3, 4 };   // two hops of 2 bytes
  EXPECT_EQ(roomReversePath(out, two, 0x42), 0x42);
  EXPECT_EQ(out[0], 3); EXPECT_EQ(out[1], 4); EXPECT_EQ(out[2], 1); EXPECT_EQ(out[3], 2);
}

TEST(RoomAirtime, FivePercentOfARollingHour) {
  RoomAirtime a;
  EXPECT_EQ(uint32_t(RoomAirtime::LIMIT_MS), 180000u);
  EXPECT_TRUE(a.fits(0, 180000));
  a.add(0, 100000);
  a.add(30, 80000);
  EXPECT_FALSE(a.fits(30, 1));
  EXPECT_FLOAT_EQ(a.percent(30), 5.0f);
  EXPECT_FALSE(a.fits(60, 1));          // minute 0 may still be within the hour
  EXPECT_TRUE(a.fits(61, 100000));
  EXPECT_FALSE(a.fits(61, 100001));
  EXPECT_EQ(a.used(500), 0u);
}

TEST(RoomAirtime, RetriesGetRarer) {
  const uint32_t min = 60000;
  EXPECT_EQ(roomRetryWait(0), 0u);
  EXPECT_EQ(roomRetryWait(2), 0u);
  EXPECT_EQ(roomRetryWait(3), 15 * min);
  EXPECT_EQ(roomRetryWait(4), 60 * min);
  EXPECT_EQ(roomRetryWait(5), 240 * min);
  EXPECT_EQ(roomRetryWait(ROOM_PUSH_FAILS_MAX), 720 * min);
  EXPECT_EQ(roomRetryWait(255), 720 * min);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
