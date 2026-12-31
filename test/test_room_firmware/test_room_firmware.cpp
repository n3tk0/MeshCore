#include <gtest/gtest.h>
#include <string>
#include <vector>

#include "../../examples/simple_room_server/RoomFirmware.h"

TEST(RoomFirmware, VersionsCompareByNumber) {
  EXPECT_LT(roomFwCompare("room-web-v1.19.0-r9", "room-web-v1.19.0-r10"), 0);
  EXPECT_GT(roomFwCompare("room-web-v1.20.0-r1", "room-web-v1.19.0-r12"), 0);
  EXPECT_GT(roomFwCompare("v1.19.0-r1", "v1.19.0"), 0);
  EXPECT_EQ(roomFwCompare("v1.19.0-r01", "v1.19.0-r1"), 0);
  EXPECT_GT(roomFwCompare("a", ""), 0);
}

static std::string ref(const char* tag) {
  std::string t(tag);
  return "{\"ref\": \"refs/tags/" + t + "\",\"url\":\"https://api.github.com/repos/x/y/git/refs/tags/" + t + "\"},";
}

TEST(RoomFirmware, NewestTagsInAnyPieces) {
  // GitHub sorts them as text
  std::string s = "[" + ref("room-web-v1.19.0-r1") + ref("room-web-v1.19.0-r10") + ref("room-web-v1.19.0-r11") + ref("room-web-v1.19.0-r9")
                  + ref("room-web-") + ref(("room-web-v9" + std::string(60, '9')).c_str()) + ref("repeaters-v2") + "]";
  for (size_t step : {1, 7, 64, 5000}) {
    RoomFwTags t;
    for (size_t i = 0; i < s.size(); i += step) t.feed(s.data() + i, std::min(step, s.size() - i));
    EXPECT_STREQ(t.newest[0], "room-web-v1.19.0-r11");
    EXPECT_STREQ(t.newest[1], "room-web-v1.19.0-r10");
  }
  RoomFwTags none;
  none.feed("[]", 2);
  EXPECT_STREQ(none.newest[0], "");
}

static const std::string SHA(64, 'a');
static std::string manifest(const std::string& env, const std::string& dfu, const std::string& sha = SHA) {
  return "{\n \"files\": [\n {\n \"env\": \"other\", \"dfu\": \"other.bin\", \"dfu_size\": 5, \"dfu_sha256\": \"" + SHA + "\" },\n {\n"
         " \"env\": \"" + env + "\",\n \"version\": \"v1\",\n \"dfu\": \"" + dfu + "\",\n \"dfu_size\": 1234567,\n \"dfu_sha256\": \"" + sha + "\"\n }\n ]\n}\n";
}

TEST(RoomFirmware, Manifest) {
  RoomFwFile f;
  ASSERT_TRUE(roomFwManifest(manifest("room", "room-v1.19.0-r1-abc1234.bin").c_str(), "room", f));
  EXPECT_STREQ(f.name, "room-v1.19.0-r1-abc1234.bin");
  EXPECT_EQ(f.size, 1234567u);
  EXPECT_EQ(f.sha256[31], 0xAA);
  EXPECT_FALSE(roomFwManifest(manifest("roomy", "a.bin").c_str(), "room", f));
  EXPECT_FALSE(roomFwManifest(manifest("room", "../a.bin").c_str(), "room", f));
  EXPECT_FALSE(roomFwManifest(manifest("room", std::string(200, 'a')).c_str(), "room", f));
  EXPECT_FALSE(roomFwManifest(manifest("room", "a.bin", "zz" + SHA.substr(2)).c_str(), "room", f));
  EXPECT_FALSE(roomFwManifest(manifest("room", "a.bin", "aa").c_str(), "room", f));
  std::string whole = manifest("room", "a.bin");
  for (size_t n = 0; n < whole.rfind("\"\n }"); n++) EXPECT_FALSE(roomFwManifest(whole.substr(0, n).c_str(), "room", f)) << n;
}

static std::vector<uint8_t> image(const char* mark, bool app = true) {
  std::vector<uint8_t> v(5000, 0xFF);
  v[0] = 0xE9;
  if (app) { v[32] = 0x32; v[33] = 0x54; v[34] = 0xCD; v[35] = 0xAB; }
  memcpy(&v[3000], mark, strlen(mark));
  return v;
}

TEST(RoomFirmware, OnlyItsOwnImage) {
  const char* mark = "\x01room web: this";
  auto check = [&](const std::vector<uint8_t>& v, size_t step) {
    RoomFwImageCheck c(mark);
    for (size_t i = 0; i < v.size(); i += step) c.feed(&v[i], std::min(step, v.size() - i));
    return c.ok();
  };
  for (size_t step : {1, 13, 1436, 6000}) {
    EXPECT_TRUE(check(image("\x01\x01room web: this"), step));
    EXPECT_FALSE(check(image("\x01room web: that"), step));
    EXPECT_FALSE(check(image(mark, false), step));   // a bootloader, as in a -merged.bin
  }
  RoomFwImageCheck c(mark);
  EXPECT_FALSE(c.ok());
  auto v = image(mark, false);
  c.feed(v.data(), 40);
  EXPECT_FALSE(c.isApp());
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
