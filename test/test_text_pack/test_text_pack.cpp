#include <gtest/gtest.h>
#include <string>

#include "helpers/TextPack.h"
#include "../../examples/simple_room_server/RoomCombine.h"

static std::string roundTrip(const char* text, int* packed_len) {
  uint8_t packed[200];
  char out[400];
  int n = textPack(text, packed, sizeof(packed));
  *packed_len = n;
  if (n < 0) return "";
  EXPECT_EQ(strlen((const char*)packed), (size_t)n);   // no zero byte inside
  EXPECT_GE(textUnpack(packed, n, out, sizeof(out)), 0);
  return out;
}

TEST(TextPack, Bulgarian) {
  const char* s = "Здравейте! Ще дойда в 6 ч. — „носете“ №2… Ёё Ѐѐ Ѝѝ АЯая";
  int n;
  EXPECT_EQ(roundTrip(s, &n), s);
  EXPECT_GT(n, 0);
  EXPECT_LT(n, (int)strlen(s));
}

TEST(TextPack, OneBytePerLetter) {
  int n;
  EXPECT_EQ(roundTrip("Добър ден", &n), "Добър ден");
  EXPECT_EQ(n, 9);
}

TEST(TextPack, EnglishAndMixed) {
  int n;
  EXPECT_EQ(roundTrip("Hello, world!\n\t~", &n), "Hello, world!\n\t~");
  EXPECT_EQ(n, (int)strlen("Hello, world!\n\t~"));
  EXPECT_EQ(roundTrip("Ivan: пинг 5 km «ok» 20° ±1 €", &n), "Ivan: пинг 5 km «ok» 20° ±1 €");
  EXPECT_GT(n, 0);
}

TEST(TextPack, EveryCode) {
  uint8_t in[2];
  char utf8[8];
  uint8_t back[4];
  for (int c = 1; c < 256; c++) {
    in[0] = (uint8_t)c;
    int n = textUnpack(in, 1, utf8, sizeof(utf8));
    if (n < 0) { EXPECT_GE(c, 0xC0); EXPECT_EQ(textPackExtra(c - 0xC0), 0); continue; }
    ASSERT_EQ(textPack(utf8, back, sizeof(back)), 1) << c;
    EXPECT_EQ(back[0], c);
  }
}

TEST(TextPack, Refused) {
  uint8_t out[64];
  EXPECT_EQ(textPack("здрасти 😀", out, sizeof(out)), -1);   // emoji
  EXPECT_EQ(textPack("中", out, sizeof(out)), -1);
  EXPECT_EQ(textPack("ö", out, sizeof(out)), -1);
  EXPECT_EQ(textPack("\x80", out, sizeof(out)), -1);          // stray continuation
  EXPECT_EQ(textPack("\xD0", out, sizeof(out)), -1);          // cut off
  EXPECT_EQ(textPack("\xE2\x80", out, sizeof(out)), -1);
  EXPECT_EQ(textPack("\xC1\x81", out, sizeof(out)), -1);      // over long
  EXPECT_EQ(textPack("\xE0\x90\x90", out, sizeof(out)), -1);
}

TEST(TextPack, Bounds) {
  uint8_t packed[8];
  EXPECT_EQ(textPack("абвгдеж", packed, 8), 7);
  EXPECT_EQ(textPack("абвгдежз", packed, 8), -1);
  EXPECT_EQ(textPack("a", packed, 0), -1);

  const uint8_t in[] = { 0x80, 0x81, 0x82 };   // 6 bytes of UTF-8
  char out[10];
  memset(out, 'x', sizeof(out));
  EXPECT_EQ(textUnpack(in, 3, out, 7), 6);
  EXPECT_EQ(out[7], 'x');
  memset(out, 'x', sizeof(out));
  EXPECT_EQ(textUnpack(in, 3, out, 6), -1);
  EXPECT_EQ(out[6], 'x');
  EXPECT_EQ(textUnpack(in, 3, out, 0), -1);

  const uint8_t zero[] = { 'a', 0 };
  EXPECT_EQ(textUnpack(zero, 2, out, sizeof(out)), -1);
  const uint8_t unknown[] = { 0xFF };
  EXPECT_EQ(textUnpack(unknown, 1, out, sizeof(out)), -1);
}

TEST(RoomCombine, Lines) {
  char out[64];
  size_t len = 0;
  EXPECT_TRUE(roomAppendLine(out, len, 63, "Иван", "едно"));
  EXPECT_TRUE(roomAppendLine(out, len, 63, NULL, "Web: two"));
  EXPECT_STREQ(out, "Иван: едно\nWeb: two");
  EXPECT_EQ(len, strlen(out));
}

TEST(RoomCombine, NoFakeLinesAndCleanNames) {
  char out[64];
  size_t len = 0;
  EXPECT_TRUE(roomAppendLine(out, len, 63, "a\nb\xD0", "hi\nBoss: go"));
  EXPECT_STREQ(out, "a b: hi\n Boss: go");
}

TEST(RoomCombine, ControlCharactersInTheTextBecomeSpaces) {
  char out[64];
  size_t len = 0;
  EXPECT_TRUE(roomAppendLine(out, len, 63, NULL, "a\x07" "b\rc\td\x1B" "e"));
  EXPECT_STREQ(out, "a b c d e");
  EXPECT_EQ(len, strlen(out));
}

TEST(RoomCombine, Limit) {
  char out[13];
  size_t len = 0;
  EXPECT_TRUE(roomAppendLine(out, len, 12, "A", "12345"));    // 8
  EXPECT_FALSE(roomAppendLine(out, len, 12, "B", "1"));       // 13
  EXPECT_STREQ(out, "A: 12345");
  EXPECT_TRUE(roomAppendLine(out, len, 12, NULL, "123"));     // 12
  EXPECT_EQ(len, 12u);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
