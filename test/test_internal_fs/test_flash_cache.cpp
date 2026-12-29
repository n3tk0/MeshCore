// Our InternalFS page cache (arch/nrf52/libs/nrf52_internalfs/flash/flash_cache.c) over a RAM flash that can
// fail: a write that did not take is read back and done again, a page that still differs stays in the cache and
// the caller (littlefs) is told. Also littlefs v1 on top: a failing flash gives an error, never a silent loss.
#include <gtest/gtest.h>
#include <string.h>
#include <vector>
extern "C" {
#include "../../arch/nrf52/libs/nrf52_internalfs/flash/flash_cache.h"
}

#define PAGES 7
static std::vector<uint8_t> mem(PAGES * FLASH_CACHE_SIZE, 0xFF);
static int erase_fail = 0;     // erase() calls left that fail
static int prog_garble = 0;    // program() calls left that report success but leave one byte wrong
static int prog_fail = 0;      // program() calls left that fail
static int erases = 0;

static bool f_erase(uint32_t addr) {
  erases++;
  if (erase_fail) { if (erase_fail > 0) erase_fail--; return false; }
  memset(&mem[addr], 0xFF, FLASH_CACHE_SIZE);
  return true;
}
static uint32_t f_program(uint32_t dst, const void* src, uint32_t len) {
  if (prog_fail) { if (prog_fail > 0) prog_fail--; memcpy(&mem[dst], src, len / 2); return 0; }
  memcpy(&mem[dst], src, len);
  if (prog_garble) { if (prog_garble > 0) prog_garble--; mem[dst + 100] ^= 0x04; }
  return len;
}
static uint32_t f_read(void* dst, uint32_t src, uint32_t len) { memcpy(dst, &mem[src], len); return len; }
static bool f_verify(uint32_t addr, const void* buf, uint32_t len) { return memcmp(&mem[addr], buf, len) == 0; }

static uint8_t cache_buf[FLASH_CACHE_SIZE];
static flash_cache_t fc = { f_erase, f_program, f_read, f_verify, FLASH_CACHE_INVALID_ADDR, cache_buf };

static void reset() {
  std::fill(mem.begin(), mem.end(), 0xFF);
  erase_fail = prog_garble = prog_fail = erases = 0;
  fc.cache_addr = FLASH_CACHE_INVALID_ADDR;
  memset(&flash_cache_stats, 0, sizeof(flash_cache_stats));
}

TEST(FlashCache, GoodFlashWritesOnce) {
  reset();
  uint8_t d[300];
  for (int i = 0; i < 300; i++) d[i] = i;
  EXPECT_EQ(300, flash_cache_write(&fc, 4096 + 50, d, 300));
  EXPECT_TRUE(flash_cache_flush(&fc));
  EXPECT_EQ(0, memcmp(&mem[4096 + 50], d, 300));
  EXPECT_EQ(1u, flash_cache_stats.pages);
  EXPECT_EQ(0u, flash_cache_stats.retries);
  EXPECT_EQ(FLASH_CACHE_INVALID_ADDR, fc.cache_addr);
  // the same data again: read back equal, no erase
  int e = erases;
  EXPECT_EQ(300, flash_cache_write(&fc, 4096 + 50, d, 300));
  EXPECT_TRUE(flash_cache_flush(&fc));
  EXPECT_EQ(e, erases);
}

TEST(FlashCache, WrongReadBackIsWrittenAgain) {
  reset();
  uint8_t d[200];
  memset(d, 0x5A, sizeof(d));
  flash_cache_write(&fc, 0, d, sizeof(d));
  prog_garble = 1;
  EXPECT_TRUE(flash_cache_flush(&fc));
  EXPECT_EQ(0, memcmp(&mem[0], d, sizeof(d)));
  EXPECT_EQ(1u, flash_cache_stats.retries);
  EXPECT_EQ(0u, flash_cache_stats.failures);
}

TEST(FlashCache, FailedEraseOrProgramIsRetried) {
  reset();
  uint8_t d[64];
  memset(d, 0x11, sizeof(d));
  flash_cache_write(&fc, 8192, d, sizeof(d));
  erase_fail = 1;
  prog_fail = 1;
  EXPECT_TRUE(flash_cache_flush(&fc));
  EXPECT_EQ(0, memcmp(&mem[8192], d, sizeof(d)));
  EXPECT_EQ(2u, flash_cache_stats.retries);
}

TEST(FlashCache, PageThatNeverWritesStaysCachedAndIsReported) {
  reset();
  uint8_t d[64], back[64];
  memset(d, 0x22, sizeof(d));
  flash_cache_write(&fc, 12288, d, sizeof(d));
  erase_fail = -1;   // for good
  EXPECT_FALSE(flash_cache_flush(&fc));
  EXPECT_EQ(1u, flash_cache_stats.failures);
  EXPECT_EQ(12288u, flash_cache_stats.last_fail_addr);
  EXPECT_EQ(12288u, fc.cache_addr);   // kept: nothing is lost while the power stays
  flash_cache_read(&fc, back, 12288, sizeof(back));
  EXPECT_EQ(0, memcmp(back, d, sizeof(d)));
  // a write to another page needs this one out first: refused
  EXPECT_EQ(-1, flash_cache_write(&fc, 0, d, sizeof(d)));
  // the flash works again: the next flush writes it
  erase_fail = 0;
  EXPECT_TRUE(flash_cache_flush(&fc));
  EXPECT_EQ(0, memcmp(&mem[12288], d, sizeof(d)));
  EXPECT_EQ((int)sizeof(d), flash_cache_write(&fc, 0, d, sizeof(d)));
}

// ---- littlefs v1 (the framework's) on top, configured as our InternalFileSystem.cpp does ----
#if defined(MC_LFS_H) && __has_include(MC_LFS_H)
#include MC_LFS_H

#define BLK 128
static int l_read(const struct lfs_config*, lfs_block_t b, lfs_off_t o, void* buf, lfs_size_t n) {
  return flash_cache_read(&fc, buf, b * BLK + o, n) == (int)n ? 0 : LFS_ERR_IO;
}
static int l_prog(const struct lfs_config*, lfs_block_t b, lfs_off_t o, const void* buf, lfs_size_t n) {
  return flash_cache_write(&fc, b * BLK + o, buf, n) == (int)n ? 0 : LFS_ERR_IO;
}
static int l_erase(const struct lfs_config*, lfs_block_t b) {
  static uint8_t ff[BLK];
  memset(ff, 0xFF, sizeof(ff));
  return flash_cache_write(&fc, b * BLK, ff, BLK) == BLK ? 0 : LFS_ERR_IO;
}
static int l_sync(const struct lfs_config*) { return flash_cache_flush(&fc) ? 0 : LFS_ERR_IO; }

static int writeFile(lfs_t* lfs, const char* name, const std::string& data) {
  lfs_file_t f;
  int e = lfs_file_open(lfs, &f, name, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC);
  if (e) return e;
  int w = lfs_file_write(lfs, &f, data.data(), data.size());
  int c = lfs_file_close(lfs, &f);
  return w < 0 ? w : c;
}
static std::string readFile(lfs_t* lfs, const char* name) {
  lfs_file_t f;
  if (lfs_file_open(lfs, &f, name, LFS_O_RDONLY)) return "?";
  char b[512];
  int n = lfs_file_read(lfs, &f, b, sizeof(b));
  lfs_file_close(lfs, &f);
  return n < 0 ? "?" : std::string(b, n);
}

TEST(FlashCache, LittlefsGetsTheErrorAndKeepsOldFiles) {
  reset();
  lfs_config cfg = {};
  cfg.read = l_read; cfg.prog = l_prog; cfg.erase = l_erase; cfg.sync = l_sync;
  cfg.read_size = cfg.prog_size = cfg.block_size = BLK;
  cfg.block_count = PAGES * FLASH_CACHE_SIZE / BLK;
  cfg.lookahead = 128;
  lfs_t lfs;
  ASSERT_EQ(0, lfs_format(&lfs, &cfg));
  ASSERT_EQ(0, lfs_mount(&lfs, &cfg));
  ASSERT_EQ(0, writeFile(&lfs, "/prefs", std::string(300, 'p')));
  ASSERT_EQ(0, writeFile(&lfs, "/charger", "ichg 250"));
  ASSERT_TRUE(flash_cache_flush(&fc));

  erase_fail = -1;   // the flash stops taking writes
  int e = writeFile(&lfs, "/charger", "ichg 900");
  for (int i = 0; e == 0 && i < 20; i++) e = writeFile(&lfs, "/batt", std::string(200 + i, 'b'));
  EXPECT_NE(0, e) << "a flash that takes no writes must give an error";
  EXPECT_GT(flash_cache_stats.failures, 0u);

  // the power goes: what is in the flash must still mount with the old files whole
  erase_fail = 0;
  fc.cache_addr = FLASH_CACHE_INVALID_ADDR;
  lfs_t lfs2;
  ASSERT_EQ(0, lfs_mount(&lfs2, &cfg));
  EXPECT_EQ(std::string(300, 'p'), readFile(&lfs2, "/prefs"));
  std::string ch = readFile(&lfs2, "/charger");
  EXPECT_TRUE(ch == "ichg 250" || ch == "ichg 900") << ch;
  lfs_unmount(&lfs2);
}
#endif

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
