// QspiRing (src/helpers/nrf52/QspiRing.h): the telemetry history and the safe copy of the settings in the
// external flash. A RAM flash with 4 KB sectors; a power cut at every operation of a save keeps the record before.
#include <gtest/gtest.h>
#include <string.h>
#include <string>
#include <vector>
#include <helpers/nrf52/QspiRing.h>

struct RamQspi {
  std::vector<uint8_t> mem;
  long budget = -1;   // operations left before the power goes (-1: never)
  int fail_reads = 0;  // reads left that fail
  long worn = -1;      // a sector (its address) that loses a bit of what is written, with no error
  long stuck = -1;     // a sector that does not erase, and says so
  RamQspi() : mem(64 * 1024, 0xFF) {}
  bool alive() { if (budget == 0) return false; if (budget > 0) budget--; return true; }
  bool erase(uint32_t a) {
    if (!alive()) return false;
    if (stuck == (long)(a & ~4095u)) return false;
    memset(&mem[a & ~4095u], 0xFF, 4096);
    return true;
  }
  bool write(uint32_t a, const uint8_t* p, size_t n) {
    if (!alive()) return false;
    for (size_t i = 0; i < n; i++) mem[a + i] &= p[i];
    for (size_t i = 0; i < n; i++) if (worn >= 0 && a + i == (size_t)worn + 20) mem[a + i] ^= 1;
    return true;
  }
  bool read(uint32_t a, uint8_t* p, size_t n) {
    if (fail_reads) { fail_reads--; return false; }
    memcpy(p, &mem[a], n);
    return true;
  }
};
typedef QspiRingT<RamQspi> Ring;

static bool save(Ring& r, const std::string& d) {
  Ring::Writer w(r);
  for (size_t i = 0; i < d.size(); i += 100) w.write((const uint8_t*)d.data() + i, std::min<size_t>(100, d.size() - i));
  return r.commit(w);
}
static std::string load(Ring& r) {
  std::string out(r.length(), 0);
  Ring::Reader rd(r);
  int n = rd.read((uint8_t*)&out[0], out.size());
  out.resize(n < 0 ? 0 : n);
  return out;
}

TEST(QspiRing, EmptyThenNewestWins) {
  RamQspi q;
  Ring r(q, 0x2000, 0x2000, 3, 0x31545348);
  EXPECT_FALSE(r.scan());
  for (int i = 0; i < 7; i++) ASSERT_TRUE(save(r, "record " + std::to_string(i) + std::string(5000, 'x')));
  Ring again(q, 0x2000, 0x2000, 3, 0x31545348);   // the next start
  ASSERT_TRUE(again.scan());
  EXPECT_EQ("record 6" + std::string(5000, 'x'), load(again));
  ASSERT_TRUE(save(again, "after restart"));
  Ring third(q, 0x2000, 0x2000, 3, 0x31545348);
  ASSERT_TRUE(third.scan());
  EXPECT_EQ("after restart", load(third));
  EXPECT_EQ(0xFF, q.mem[0x1FFF]);   // nothing outside the ring
  EXPECT_EQ(0xFF, q.mem[0x8000]);
}

TEST(QspiRing, TooBigIsRefusedAndOldKept) {
  RamQspi q;
  Ring r(q, 0, 0x2000, 2, 0x31464153);
  ASSERT_TRUE(save(r, "small"));
  EXPECT_FALSE(save(r, std::string(0x2000, 'y')));
  Ring again(q, 0, 0x2000, 2, 0x31464153);
  ASSERT_TRUE(again.scan());
  EXPECT_EQ("small", load(again));
}

TEST(QspiRing, PowerCutAtEveryStepKeepsTheRecordBefore) {
  for (long cut = 0; cut < 40; cut++) {
    RamQspi q;
    Ring r(q, 0, 0x2000, 2, 0x31464153);
    ASSERT_TRUE(save(r, "old" + std::string(3000, 'o')));
    ASSERT_TRUE(save(r, "older?" ));   // slot 1
    ASSERT_TRUE(save(r, "old" + std::string(3000, 'o')));   // slot 0 again: the newest
    q.budget = cut;
    bool done = save(r, "new" + std::string(6000, 'n'));
    q.budget = -1;
    Ring again(q, 0, 0x2000, 2, 0x31464153);
    ASSERT_TRUE(again.scan()) << cut;
    std::string got = load(again);
    if (done) EXPECT_EQ("new" + std::string(6000, 'n'), got) << cut;
    else EXPECT_EQ("old" + std::string(3000, 'o'), got) << cut;
  }
}

TEST(QspiRing, OtherMagicAndClear) {
  RamQspi q;
  Ring a(q, 0, 0x2000, 2, 0x31464153);
  ASSERT_TRUE(save(a, "settings"));
  Ring b(q, 0, 0x2000, 2, 0x31545348);   // another record kind over the same place: not seen
  EXPECT_FALSE(b.scan());
  EXPECT_TRUE(a.clear());
  Ring c(q, 0, 0x2000, 2, 0x31464153);
  EXPECT_FALSE(c.scan());
  ASSERT_TRUE(save(a, ""));   // empty record
  Ring d(q, 0, 0x2000, 2, 0x31464153);
  ASSERT_TRUE(d.scan());
  EXPECT_EQ(0u, d.length());
}

TEST(QspiRing, ReaderIgnoresNonPositiveCounts) {
  RamQspi q;
  Ring r(q, 0, 0x2000, 2, 0x31464153);
  ASSERT_TRUE(save(r, "abc"));
  Ring::Reader rd(r);
  uint8_t b[4] = {0};
  EXPECT_EQ(0, rd.read(b, -5));
  EXPECT_EQ(0, rd.read(b, 0));
  EXPECT_EQ(3, rd.read(b, 4));
}

TEST(QspiRing, FailedReadInScanNeverWritesUnderTheNewest) {
  RamQspi q;
  Ring a(q, 0, 0x2000, 3, 0x31545348);
  for (int i = 0; i < 5; i++) ASSERT_TRUE(save(a, "v" + std::to_string(i)));   // newest seq 5
  Ring b(q, 0, 0x2000, 3, 0x31545348);   // a start where the flash fails to read once
  q.fail_reads = 1;
  b.scan();
  EXPECT_FALSE(b.scanned());
  q.fail_reads = 100;   // still failing: the writer must refuse
  EXPECT_FALSE(save(b, "lost?"));
  q.fail_reads = 0;
  ASSERT_TRUE(save(b, "v5"));   // reads again: scans, goes after the newest
  Ring c(q, 0, 0x2000, 3, 0x31545348);
  ASSERT_TRUE(c.scan());
  EXPECT_EQ("v5", load(c));
}

TEST(QspiRing, WornSectorIsNotTakenForSaved) {
  for (uint32_t slots : {2u, 3u, 4u}) {
    RamQspi q;
    Ring r(q, 0, 0x2000, slots, 0x31464153);
    ASSERT_TRUE(save(r, "the good one, long enough"));       // slot 0
    q.worn = 0x2000;                                         // slot 1 keeps nothing right
    EXPECT_FALSE(save(r, "the next one, long enough"));
    EXPECT_EQ("the good one, long enough", load(r));
    Ring again(q, 0, 0x2000, slots, 0x31464153);
    ASSERT_TRUE(again.scan());
    EXPECT_EQ("the good one, long enough", load(again));
    if (slots > 2) {                                         // the slot after it is good: the save goes there
      EXPECT_TRUE(save(r, "the next one, long enough"));
      Ring c(q, 0, 0x2000, slots, 0x31464153);
      ASSERT_TRUE(c.scan());
      EXPECT_EQ("the next one, long enough", load(c));
    } else {                                                 // no other slot: never over the good one
      EXPECT_FALSE(save(r, "the next one, long enough"));
      EXPECT_EQ("the good one, long enough", load(r));
    }
  }
}

TEST(QspiRing, SectorThatDoesNotEraseIsPassedOver) {
  for (uint32_t at : {0x2000u, 0x3000u}) {   // the first or the second sector of slot 1
    RamQspi q;
    Ring r(q, 0, 0x2000, 3, 0x31464153);
    std::string d(5000, 'a'), e(5000, 'b'), f(5000, 'c');
    ASSERT_TRUE(save(r, d));
    q.stuck = at;
    EXPECT_FALSE(save(r, e));
    EXPECT_EQ(d, load(r));
    EXPECT_TRUE(save(r, e));                 // slot 2
    EXPECT_TRUE(save(r, f));                 // slot 0
    EXPECT_FALSE(save(r, d));
    Ring again(q, 0, 0x2000, 3, 0x31464153);
    ASSERT_TRUE(again.scan());
    EXPECT_EQ(f, load(again));
  }
}

TEST(QspiRing, ClearThatFailedDoesNotHideTheNextRecord) {
  RamQspi q;
  Ring r(q, 0, 0x2000, 3, 0x31464153);
  for (int i = 0; i < 3; i++) ASSERT_TRUE(save(r, "v" + std::to_string(i)));   // the newest in slot 2
  q.stuck = 0x4000;
  EXPECT_FALSE(r.clear());
  ASSERT_TRUE(save(r, "after"));
  Ring again(q, 0, 0x2000, 3, 0x31464153);
  ASSERT_TRUE(again.scan());
  EXPECT_EQ("after", load(again));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
