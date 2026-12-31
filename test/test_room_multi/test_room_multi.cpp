#include <gtest/gtest.h>
#include <stdio.h>
#include <string>
#include <vector>

#include "helpers/RoomMulti.h"

static const uint8_t SERVER[4] = { 9, 9, 9, 9 };
static const uint8_t ANNA[4] = { 1, 2, 3, 4 };
static const uint8_t BOB[4] = { 5, 6, 7, 8 };

// one Bulgarian post of 50 letters and spaces
static const char* BG50 = "Здравейте на всички, ще се видим довечера в осем ч";

static std::vector<uint8_t> bytes(const RoomMultiWriter& w) { return std::vector<uint8_t>(w.data, w.data + w.len); }

static bool opens(const std::vector<uint8_t>& v) {
  RoomMultiReader r;
  return r.open(v.data(), v.size());
}

TEST(RoomMulti, EachPostKeepsItsAuthorAndTime) {
  RoomMultiWriter w;
  w.begin(SERVER);
  ASSERT_TRUE(w.add(ANNA, 1000000, "Здравей"));
  ASSERT_TRUE(w.add(BOB, 1000007, "hi 😀\nthere"));   // not packable: stays UTF-8
  ASSERT_TRUE(w.add(BOB, 5000000, ""));
  ASSERT_TRUE(w.add(ANNA, 999999, "clock went back"));
  EXPECT_EQ(w.count, 4);

  std::vector<uint8_t> v = bytes(w);
  uint32_t header;
  memcpy(&header, v.data(), 4);
  EXPECT_EQ(header, 999999u);                    // the last one's: what the server waits to be ACKed
  EXPECT_EQ(v[4] >> 2, TXT_TYPE_SIGNED_MULTI);
  EXPECT_EQ(memcmp(&v[5], SERVER, 4), 0);
  EXPECT_EQ(v[10] & ROOM_MULTI_PACKED, ROOM_MULTI_PACKED);

  v[4] |= 3;                                     // the attempt number
  v.resize((v.size() + 15) / 16 * 16, 0);        // as decrypted
  RoomMultiReader r;
  ASSERT_TRUE(r.open(v.data(), v.size()));
  EXPECT_EQ(r.length(), w.len);                  // the ACK is over exactly what the server hashed
  EXPECT_EQ(r.count(), 4);
  const struct { const uint8_t* a; uint32_t ts; const char* text; } want[] = {
    { ANNA, 1000000, "Здравей" }, { BOB, 1000007, "hi 😀\nthere" }, { BOB, 5000000, "" },
    { ANNA, 999999, "clock went back" } };
  RoomMultiPost p;
  for (auto& x : want) {
    ASSERT_TRUE(r.next(p));
    EXPECT_EQ(memcmp(p.author, x.a, 4), 0);
    EXPECT_EQ(p.timestamp, x.ts);
    EXPECT_STREQ(p.text, x.text);
  }
  EXPECT_FALSE(r.next(p));
}

TEST(RoomMulti, HowManyFit) {
  RoomMultiWriter w;
  w.begin(SERVER);
  int n = 0;
  while (w.add(n & 1 ? BOB : ANNA, 1000000 + n * 300, BG50)) n++;
  printf("50 letter Bulgarian posts, two authors in turn: %d\n", n);
  EXPECT_EQ(n, 2);
  EXPECT_LE(w.len, (size_t)ROOM_MULTI_MAX_LEN);

  w.begin(SERVER);
  n = 0;
  while (w.add(ANNA, 1000000 + n * 60, BG50)) n++;
  printf("same author: %d\n", n);
  EXPECT_EQ(n, 3);

  const char* short_bg = "Ще дойда в шест, чакайте ме";
  w.begin(SERVER);
  n = 0;
  while (w.add(n & 1 ? BOB : ANNA, 1000000 + n * 300, short_bg)) n++;
  printf("27 letters: %d\n", n);
  EXPECT_GE(n, 4);

  w.begin(SERVER);
  n = 0;
  while (w.add(ANNA, 100 + n, "a")) n++;
  EXPECT_EQ(n, ROOM_MULTI_MAX_POSTS);
  EXPECT_TRUE(opens(bytes(w)));
}

TEST(RoomMulti, ALongestPostAlwaysFitsAlone) {
  std::string longest(151, 'x');
  RoomMultiWriter w;
  w.begin(SERVER);
  ASSERT_TRUE(w.add(ANNA, 1, longest.c_str()));
  size_t before = w.len;
  EXPECT_FALSE(w.add(BOB, 2, longest.c_str()));
  EXPECT_EQ(w.len, before);
  EXPECT_EQ(w.count, 1);
  EXPECT_TRUE(opens(bytes(w)));
}

TEST(RoomMulti, TextTheReceiverWouldRefuseIsCleaned) {
  RoomMultiWriter w;
  w.begin(SERVER);
  ASSERT_TRUE(w.add(ANNA, 1, "a\x01" "b\xD0"));   // a control character, a letter cut in half
  std::vector<uint8_t> v = bytes(w);
  RoomMultiReader r;
  ASSERT_TRUE(r.open(v.data(), v.size()));
  RoomMultiPost p;
  ASSERT_TRUE(r.next(p));
  EXPECT_STREQ(p.text, "a b");
}

static std::vector<uint8_t> twoPosts() {
  RoomMultiWriter w;
  w.begin(SERVER);
  w.add(ANNA, 1000, "Здравей");
  w.add(BOB, 1300, "hi 😀");
  return bytes(w);
}
// offsets in it: 10 flags, 11 len, 12..15 author, 16..22 text; 23 flags, 24 len, 25..26 delta, 27..30 author, 31.. text

TEST(RoomMulti, Malformed) {
  const std::vector<uint8_t> good = twoPosts();
  ASSERT_TRUE(opens(good));
  for (size_t n = 0; n < good.size(); n++) {
    EXPECT_FALSE(opens(std::vector<uint8_t>(good.begin(), good.begin() + n))) << n;
  }
  auto with = [&](size_t at, uint8_t val) { std::vector<uint8_t> v = good; v[at] = val; return opens(v); };
  EXPECT_FALSE(with(4, TXT_TYPE_SIGNED_PACKED << 2));
  EXPECT_FALSE(with(9, 0));
  EXPECT_FALSE(with(9, 1));                        // something left over
  EXPECT_FALSE(with(9, 3));
  EXPECT_FALSE(with(9, ROOM_MULTI_MAX_POSTS + 1));
  EXPECT_FALSE(with(9, 255));
  EXPECT_FALSE(with(10, 0x04));                    // unknown flag
  EXPECT_FALSE(with(10, ROOM_MULTI_PACKED | ROOM_MULTI_SAME_AUTHOR));   // nothing before the first
  EXPECT_FALSE(with(11, 152));
  EXPECT_FALSE(with(11, 255));
  EXPECT_FALSE(with(16, 0));                       // a zero in the text
  EXPECT_FALSE(with(16, 0xFF));                    // no such packed code
  EXPECT_FALSE(with(31, 0xFF));                    // broken UTF-8
  EXPECT_FALSE(with(31, 0x01));                    // control character

  std::vector<uint8_t> v = good;
  v.push_back(0);
  EXPECT_TRUE(opens(v));
  v.push_back(1);
  EXPECT_FALSE(opens(v));

  // a time difference that never ends, or is over 32 bits
  v = good;
  v.insert(v.begin() + 25, { 0x80, 0x80, 0x80, 0x80 });
  EXPECT_FALSE(opens(v));
}

TEST(RoomMulti, NoiseNeverReadsPastTheEnd) {   // run under a sanitizer to see it
  const std::vector<uint8_t> good = twoPosts();
  uint32_t s = 12345;
  for (int k = 0; k < 200000; k++) {
    std::vector<uint8_t> v = good;
    for (int j = 0; j <= k % 4; j++) {
      s = s * 1103515245 + 12345;
      v[9 + (s >> 8) % (v.size() - 9)] = (uint8_t)(s >> 20);
    }
    v.resize(10 + s % (v.size() - 9));
    RoomMultiReader r;
    if (!r.open(v.data(), v.size())) continue;
    RoomMultiPost p;
    int n = 0;
    while (r.next(p)) n++;
    ASSERT_EQ(n, r.count());
    ASSERT_LE(r.length(), v.size());
  }
}

TEST(RoomPostSeen, SamePostOnce) {
  RoomPostSeen seen;
  const uint8_t zero[4] = { 0 };
  EXPECT_FALSE(seen.has(zero, zero, 0));           // empty entries are no posts
  seen.add(SERVER, ANNA, 5);
  EXPECT_TRUE(seen.has(SERVER, ANNA, 5));
  EXPECT_FALSE(seen.has(SERVER, ANNA, 6));
  EXPECT_FALSE(seen.has(SERVER, BOB, 5));
  EXPECT_FALSE(seen.has(BOB, ANNA, 5));            // another room
  for (uint32_t i = 0; i < ROOM_MULTI_MAX_POSTS - 1; i++) seen.add(SERVER, BOB, 100 + i);
  seen.add(SERVER, BOB, 100);                      // there already: takes no room
  EXPECT_TRUE(seen.has(SERVER, ANNA, 5));
  seen.add(SERVER, BOB, 999);
  EXPECT_FALSE(seen.has(SERVER, ANNA, 5));
  seen.forget(SERVER);
  EXPECT_FALSE(seen.has(SERVER, BOB, 999));
}

TEST(TextCap, LoginMarker) {
  auto level = [](const char* s, size_t n) { return textPackCapLevel((const uint8_t*)s, n); };
  EXPECT_EQ(level(TEXT_PACK_CAP, TEXT_PACK_CAP_LEN), TEXT_CAP_MULTI);
  EXPECT_EQ(level("\0TP\x01\0\0\0\0", 8), TEXT_CAP_PACKED);   // an older build and the padding
  EXPECT_EQ(level("\0TP\x01", 4), TEXT_CAP_PACKED);
  EXPECT_EQ(level("\0\0\0\0\0\0\0\0", 8), TEXT_CAP_NONE);
  EXPECT_EQ(level("\0TP", 3), TEXT_CAP_NONE);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
