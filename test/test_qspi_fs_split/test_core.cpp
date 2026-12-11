#include <gtest/gtest.h>
#include <helpers/nrf52/QspiFsSplitCore.h>

TEST(QfsCore, Crc32KnownVectorAndChaining) {
  EXPECT_EQ(0xCBF43926u, qfs_crc32(0, "123456789", 9));
  uint32_t c = qfs_crc32(0, "1234", 4);
  EXPECT_EQ(0xCBF43926u, qfs_crc32(c, "56789", 5));
  EXPECT_EQ(0u, qfs_crc32(0, "", 0));
}

TEST(QfsCore, HeaderRoundTripAndEveryByteMatters) {
  uint8_t h[QFS_HDR_SIZE];
  qfs_hdr_encode(h, 7, 5000, 0x12345678u);
  uint32_t e, n, c;
  ASSERT_TRUE(qfs_hdr_decode(h, 300, &e, &n, &c));
  EXPECT_EQ(7u, e); EXPECT_EQ(5000u, n); EXPECT_EQ(0x12345678u, c);
  for (unsigned i = 0; i < QFS_HDR_SIZE; i++) {   // any one damaged byte: not an archive
    uint8_t d[QFS_HDR_SIZE];
    memcpy(d, h, sizeof(d));
    d[i] ^= 0x10;
    EXPECT_FALSE(qfs_hdr_decode(d, 300, &e, &n, &c)) << "byte " << i;
  }
  uint8_t erased[QFS_HDR_SIZE];
  memset(erased, 0xFF, sizeof(erased));
  EXPECT_FALSE(qfs_hdr_decode(erased, 300, &e, &n, &c));
  memset(erased, 0, sizeof(erased));
  EXPECT_FALSE(qfs_hdr_decode(erased, 300, &e, &n, &c));
}

TEST(QfsCore, HeaderPlaceLimits) {
  uint8_t h[QFS_HDR_SIZE];
  uint32_t e, n, c;
  qfs_hdr_encode(h, 1, 4096, 0);   // header block + 1 data block
  EXPECT_FALSE(qfs_hdr_decode(h, 255, &e, &n, &c));   // never in the file system's half
  EXPECT_TRUE(qfs_hdr_decode(h, 256, &e, &n, &c));
  EXPECT_TRUE(qfs_hdr_decode(h, 508, &e, &n, &c));    // blocks 508, 509
  EXPECT_FALSE(qfs_hdr_decode(h, 509, &e, &n, &c));   // would end on block 510 (the signature)
  qfs_hdr_encode(h, 0, 0, 0);
  EXPECT_TRUE(qfs_hdr_decode(h, 509, &e, &n, &c));
  EXPECT_FALSE(qfs_hdr_decode(h, 510, &e, &n, &c));
  qfs_hdr_encode(h, 1, 0x7FFFFFFF, 0);   // absurd length
  EXPECT_FALSE(qfs_hdr_decode(h, 256, &e, &n, &c));
  qfs_hdr_encode(h, 9, 40, 0);           // more entries than the data can hold
  EXPECT_FALSE(qfs_hdr_decode(h, 256, &e, &n, &c));
}

TEST(QfsCore, EntryEncodeDecode) {
  uint8_t b[QFS_ENTRY_HDR];
  uint8_t t; uint32_t pl, sz;
  qfs_entry_encode(b, QFS_ENT_FILE, 12, 70000);
  ASSERT_TRUE(qfs_entry_decode(b, &t, &pl, &sz));
  EXPECT_EQ(QFS_ENT_FILE, t); EXPECT_EQ(12u, pl); EXPECT_EQ(70000u, sz);
  qfs_entry_encode(b, QFS_ENT_DIR, 3, 0);
  EXPECT_TRUE(qfs_entry_decode(b, &t, &pl, &sz));
  qfs_entry_encode(b, QFS_ENT_DIR, 3, 5);
  EXPECT_FALSE(qfs_entry_decode(b, &t, &pl, &sz));
  qfs_entry_encode(b, 9, 3, 0);
  EXPECT_FALSE(qfs_entry_decode(b, &t, &pl, &sz));
  qfs_entry_encode(b, QFS_ENT_FILE, 0, 0);
  EXPECT_FALSE(qfs_entry_decode(b, &t, &pl, &sz));
  qfs_entry_encode(b, QFS_ENT_FILE, QFS_PATH_MAX, 0);
  EXPECT_FALSE(qfs_entry_decode(b, &t, &pl, &sz));
}

TEST(QfsCore, BitmapAndFreeRun) {
  QfsBitmap bm;
  bm.clear();
  EXPECT_FALSE(bm.anyFrom(256));
  bm.set(5); bm.set(255);
  EXPECT_FALSE(bm.anyFrom(256));
  bm.set(300);
  EXPECT_TRUE(bm.anyFrom(256));
  bm.set(100000);   // out of range: ignored
  EXPECT_FALSE(bm.test(100000));

  bm.clear();
  EXPECT_EQ(256, qfs_find_run(bm, 1));
  EXPECT_EQ(256, qfs_find_run(bm, 254));            // 256..509 is 254 blocks
  EXPECT_EQ(-1, qfs_find_run(bm, 255));              // block 510 is never offered
  EXPECT_EQ(-1, qfs_find_run(bm, 0));
  bm.set(256); bm.set(260);
  EXPECT_EQ(257, qfs_find_run(bm, 3));
  EXPECT_EQ(261, qfs_find_run(bm, 4));
  bm.set(509);
  EXPECT_EQ(261, qfs_find_run(bm, 248));             // 261..508
  EXPECT_EQ(-1, qfs_find_run(bm, 249));
  bm.clear();
  bm.set(510); bm.set(511); bm.set(10);              // not in the window: no effect
  EXPECT_EQ(256, qfs_find_run(bm, 254));
}

TEST(QfsCore, DecisionTable) {
  for (int a = 0; a < 2; a++)
    for (int hi = 0; hi < 2; hi++)
      for (int run = 0; run < 2; run++) {
        QfsAction act = qfs_decide(a, hi, run);
        if (a) EXPECT_EQ(QFS_ACT_RESTORE, act);
        else if (!hi) EXPECT_EQ(QFS_ACT_REMOUNT_SMALL, act);
        else if (run) EXPECT_EQ(QFS_ACT_MIGRATE, act);
        else EXPECT_EQ(QFS_ACT_STAY_FULL, act);
      }
}

TEST(QfsCore, ArchiveBlocksAndEstimate) {
  EXPECT_EQ(1u, qfs_arch_blocks(0));
  EXPECT_EQ(2u, qfs_arch_blocks(1));
  EXPECT_EQ(2u, qfs_arch_blocks(4096));
  EXPECT_EQ(3u, qfs_arch_blocks(4097));
  EXPECT_EQ(2u, qfs_est_add(0, QFS_ENT_DIR, 0));
  EXPECT_EQ(1u, qfs_est_add(0, QFS_ENT_FILE, 0));
  EXPECT_EQ(2u, qfs_est_add(0, QFS_ENT_FILE, 3900));
}
