#include <gtest/gtest.h>

#include <helpers/NeighbourNames.h>

#include <cstring>
#include <string>

static void makePubKey(uint8_t key[32], uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3) {
  memset(key, 0x11, 32);
  key[0] = b0;
  key[1] = b1;
  key[2] = b2;
  key[3] = b3;
}

TEST(NeighbourNames, PreservesExistingNameOnEmptyOrNullUpdate) {
  char name[NEIGHBOUR_NAME_MAX];
  NeighbourNames::clearName(name);
  NeighbourNames::setName(name, "Vitosha-Rep");
  EXPECT_STREQ("Vitosha-Rep", name);

  // Nameless DISCOVER_RESP or blank name must keep the previously heard advert name
  NeighbourNames::setName(name, nullptr);
  EXPECT_STREQ("Vitosha-Rep", name);
  NeighbourNames::setName(name, "");
  EXPECT_STREQ("Vitosha-Rep", name);
  NeighbourNames::setName(name, "   ");
  EXPECT_STREQ("Vitosha-Rep", name);

  // Eviction/reset clears it explicitly
  NeighbourNames::clearName(name);
  EXPECT_STREQ("", name);
}

TEST(NeighbourNames, SanitizesColonsAndTruncatesUtf8Cleanly) {
  char name[NEIGHBOUR_NAME_MAX];
  NeighbourNames::clearName(name);
  NeighbourNames::setName(name, "  BG:Test\nNode  ");
  EXPECT_STREQ("BG_Test_Node", name);

  // 16 two-byte Cyrillic 'А' characters = 32 bytes; must truncate to 15 chars (30 bytes), never splitting a codepoint
  std::string sixteenCyrillic;
  for (int i = 0; i < 16; i++) sixteenCyrillic += "\xD0\x90";
  NeighbourNames::clearName(name);
  NeighbourNames::setName(name, sixteenCyrillic.c_str());
  EXPECT_EQ(30u, strlen(name));
  EXPECT_EQ(static_cast<uint8_t>(0x90), static_cast<uint8_t>(name[29]));
}

TEST(NeighbourNames, FormatsCliReplyWithPaginationWithin155Bytes) {
  uint8_t k1[32], k2[32], k3[32], k4[32], k5[32];
  makePubKey(k1, 0x8B, 0x22, 0xA7, 0xB1);
  makePubKey(k2, 0xFA, 0xC6, 0xEF, 0xC2);
  makePubKey(k3, 0x01, 0x02, 0x03, 0x04);
  makePubKey(k4, 0xDE, 0xAD, 0xBE, 0xEF);
  makePubKey(k5, 0xCA, 0xFE, 0xBA, 0xBE);

  NeighbourNames::CliEntry entries[5] = {
    { k1, 15, 36, "BG-Vitosha-Cherni-Vrah-123456" },
    { k2, 42, -12, "Plovdiv-North-Repeater-01" },
    { k3, 120, 8, "Rila-Musala-Peak-Repeater" },
    { k4, 300, -28, nullptr },
    { k5, 600, 16, "Rhodope-Snezhanka-Tower" },
  };

  char reply1[160];
  NeighbourNames::formatCliReply(entries, 5, 0, reply1, 155);
  EXPECT_TRUE(strlen(reply1) <= 155);
  EXPECT_TRUE(strstr(reply1, "8B22A7B1:15:36:BG-Vitosha-Cherni-Vrah-123456") != nullptr);
  EXPECT_TRUE(strstr(reply1, "\n+") != nullptr);

  // Page 2 from offset 3 finishes without '+'
  char reply2[160];
  NeighbourNames::formatCliReply(entries, 5, 3, reply2, 155);
  EXPECT_TRUE(strstr(reply2, "DEADBEEF:300:-28:") != nullptr);
  EXPECT_TRUE(strstr(reply2, "CAFEBABE:600:16:Rhodope-Snezhanka-Tower") != nullptr);
  EXPECT_TRUE(strstr(reply2, "+") == nullptr);

  // Empty / out-of-range offset
  char empty[32];
  NeighbourNames::formatCliReply(entries, 0, 0, empty, 155);
  EXPECT_STREQ("-none-", empty);
  NeighbourNames::formatCliReply(entries, 5, 5, empty, 155);
  EXPECT_STREQ("-none-", empty);
}

TEST(NeighbourNames, PacksV1BinaryEntryWithinBuffer) {
  uint8_t k[32];
  makePubKey(k, 0xAA, 0xBB, 0xCC, 0xDD);
  uint8_t buf[130];
  size_t len = NeighbourNames::packV1Entry(buf, sizeof(buf), k, 32, 0x01020304u, -18, "Balkan-1");
  EXPECT_EQ(32u + 4u + 1u + 1u + 8u, len);
  EXPECT_EQ(0x04, buf[32]);
  EXPECT_EQ(0x03, buf[33]);
  EXPECT_EQ(0x02, buf[34]);
  EXPECT_EQ(0x01, buf[35]);
  EXPECT_EQ(static_cast<int8_t>(-18), static_cast<int8_t>(buf[36]));
  EXPECT_EQ(8u, buf[37]);
  EXPECT_EQ(0, memcmp(&buf[38], "Balkan-1", 8));

  // Fails gracefully when remaining buffer cannot fit the full entry
  EXPECT_EQ(0u, NeighbourNames::packV1Entry(buf, 40, k, 32, 10, 4, "Balkan-1"));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
