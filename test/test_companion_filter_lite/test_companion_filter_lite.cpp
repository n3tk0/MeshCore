#include <gtest/gtest.h>

#include <string>
#include <vector>

// The lite companion filter (CFILTER_LITE, our companion builds other than the Faketec): block list, hidden
// channels and muted senders still work; path block, text rules and the malformed / age checks are not used,
// and their settings in the file are kept as they are.
#define CFILTER_LITE
#include "../../src/helpers/filter/CompanionFilter.h"

namespace {

const uint32_t NOW_SECS = 1790000000;

struct MemSink {
  std::vector<uint8_t> v;
  void put(const void* d, size_t n) { v.insert(v.end(), (const uint8_t*)d, (const uint8_t*)d + n); }
};
struct MemSrc {
  const std::vector<uint8_t>& v;
  size_t at = 0;
  explicit MemSrc(const std::vector<uint8_t>& x) : v(x) {}
  bool get(void* d, size_t n) {
    if (at + n > v.size()) return false;
    memcpy(d, v.data() + at, n);
    at += n;
    return true;
  }
};

uint8_t KEY_A[32], KEY_B[32];
void initKeys() {
  for (int i = 0; i < 32; i++) { KEY_A[i] = (uint8_t)(0xA0 + i); KEY_B[i] = (uint8_t)(0x10 + i); }
}

mesh::Packet advertFrom(const uint8_t* key) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_ADVERT << PH_TYPE_SHIFT);
  p.setPathHashSizeAndCount(1, 0);
  memcpy(p.payload, key, 32);
  p.payload_len = 100;
  return p;
}

std::vector<uint8_t> groupText(uint32_t ts, const char* body) {
  std::vector<uint8_t> d(5);
  memcpy(d.data(), &ts, 4);
  d[4] = 0;
  d.insert(d.end(), body, body + strlen(body));
  return d;
}

CFilterVerdict judge(CompanionFilter& f, const std::vector<uint8_t>& d, uint32_t chan = 0) {
  return f.checkGroupText(d.data(), (int)d.size(), NOW_SECS, 1000, 0, chan);
}

std::string cli(CompanionFilter& f, const char* cmd, bool* changed = nullptr) {
  char reply[CFILTER_REPLY_SIZE + 40];
  memset(reply, 'Z', sizeof(reply));
  reply[sizeof(reply) - 1] = '\0';
  bool c = f.handleCommand(cmd, reply, NOW_SECS);
  if (changed) *changed = c;
  EXPECT_LT(strlen(reply), (size_t)CFILTER_REPLY_SIZE) << cmd << " -> " << reply;
  return reply;
}

}  // namespace

class CompanionFilterLiteTest : public ::testing::Test {
protected:
  void SetUp() override { initKeys(); }
};

TEST_F(CompanionFilterLiteTest, BlockListStillDrops) {
  CompanionFilter f;
  EXPECT_EQ(CBlockResult::ADDED, f.blockKey(KEY_A));
  mesh::Packet a = advertFrom(KEY_A), b = advertFrom(KEY_B);
  EXPECT_EQ(CFilterVerdict::DROP, f.checkFlood(&a));
  EXPECT_EQ(CFilterVerdict::PASS, f.checkFlood(&b));
  EXPECT_TRUE(f.isBlocked(KEY_A));
  EXPECT_TRUE(f.isPrefixBlocked(KEY_A, 8));
}

TEST_F(CompanionFilterLiteTest, MutedSenderAndHiddenChannelStillHide) {
  CompanionFilter f;
  ASSERT_TRUE(f.c.addSenderName("Spammer"));
  f.enabled = true;
  EXPECT_TRUE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::HIDE, judge(f, groupText(NOW_SECS, "Spammer: buy now")));
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, groupText(NOW_SECS, "Bob: hello")));
  ASSERT_TRUE(f.hideChannel(0x11223344, "news"));
  EXPECT_EQ(CFilterVerdict::HIDE, judge(f, groupText(NOW_SECS, "Bob: hello"), 0x11223344));
  EXPECT_EQ(CFilterVerdict::HIDE, f.checkGroupData(0x11223344));
}

TEST_F(CompanionFilterLiteTest, PathTextAgeAndMalformedAreNotUsed) {
  CompanionFilter f;
  f.enabled = true;
  // settings as a full build (or an older file) left them
  f.c.malformed = true;
  f.c.age_mins = 10;
  ASSERT_TRUE(FilterRules::addRule(f.c.text_rules, FILTER_RULE_COUNT, "buy", 0, 100));
  f.c.path_block[0].len = 1;
  f.c.path_block[0].bytes[0] = 0x77;
  EXPECT_FALSE(f.wantsGroupText());
  EXPECT_EQ(CFilterVerdict::PASS, judge(f, groupText(NOW_SECS - 3600, "Bob: buy old")));
  mesh::Packet p = advertFrom(KEY_B);
  p.path[0] = 0x77;
  p.setPathHashSizeAndCount(1, 1);
  EXPECT_EQ(CFilterVerdict::PASS, f.checkFlood(&p));
}

TEST_F(CompanionFilterLiteTest, CliHasOnlyTheLiteCommands) {
  CompanionFilter f;
  bool changed = false;
  EXPECT_EQ("> filter [ help | on | off | reset | dryrun | stats | sender | block ]", cli(f, "filter help"));
  EXPECT_EQ("> Filter: command error", cli(f, "filter path add 77", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> Filter: command error", cli(f, "filter age 10", &changed));
  EXPECT_EQ("> Filter: command error", cli(f, "filter malformed on", &changed));
  EXPECT_EQ("> Filter: command error", cli(f, "filter text add buy", &changed));
  EXPECT_FALSE(changed);
  EXPECT_EQ("> filter sender [ list [page] | add <pattern> [secs] [prob] | remove <pattern> ]", cli(f, "filter sender"));
  cli(f, "filter sender add Spammer", &changed);
  EXPECT_TRUE(changed);
  cli(f, "filter block add a0a1a2a3a4a5a6a7", &changed);
  EXPECT_TRUE(changed);
  std::string s = cli(f, "filter");
  EXPECT_NE(std::string::npos, s.find("Sender:")) << s;
  EXPECT_EQ(std::string::npos, s.find("Path:")) << s;
}

TEST_F(CompanionFilterLiteTest, FileKeepsTheUnusedSettings) {
  CompanionFilter f;
  f.enabled = true;
  f.c.age_mins = 10;
  ASSERT_TRUE(FilterRules::addRule(f.c.text_rules, FILTER_RULE_COUNT, "buy", 0, 100));
  MemSink w;
  f.write(w);
  CompanionFilter g;
  MemSrc r(w.v);
  ASSERT_TRUE(g.read(r));
  EXPECT_EQ(10, g.c.age_mins);
  EXPECT_STREQ("buy", g.c.text_rules[0].text);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
