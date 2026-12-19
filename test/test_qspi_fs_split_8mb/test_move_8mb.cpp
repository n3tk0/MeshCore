// The same move tests for an 8 MB chip whose bootloader layout sits in its last 2 MB (SenseCAP X1:
// -D OTA_STAGE_QSPI_BASE=0x600000): littlefs 7 MB, archive and signature in the last 1 MB. A test folder is a
// program of its own, so the engine is built here with these sizes only.
#define OTA_STAGE_QSPI_BASE 0x600000u
#include "../test_qspi_fs_split/test_move.cpp"

#if HAVE_LFS
TEST(QfsMove8MB, LayoutIsTheLastTwoMB) {
  EXPECT_EQ(2048u, QFS_FULL_BLOCKS);
  EXPECT_EQ(1792u, QFS_SMALL_BLOCKS);                                    // 7 MB of littlefs
  EXPECT_EQ(OTA_STAGE_QSPI_BASE + OTA_QSPI_SIG_ADDR, QFS_SIG_BLOCK * 4096u);
  EXPECT_EQ(OTA_STAGE_QSPI_BASE + OTA_DFU_BACKUP_ADDR, 1840u * 4096u);   // the backup is above the file system
  EXPECT_GE(OTA_STAGE_QSPI_BASE + OTA_DFU_BACKUP_ADDR, QFS_SMALL_BLOCKS * 4096u);
}
#endif
