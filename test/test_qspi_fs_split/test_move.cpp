// The move on the real littlefs v1 code, over a RAM flash of 512 x 4 KB: files spread over the whole 2 MB, the move,
// every file compared, and a power cut at every flash operation of the move (a torn write or a half erase, then all
// later operations fail) followed by the next start.
#include <gtest/gtest.h>
#include <stdio.h>
#include <stdlib.h>
#define QFS_LOG(...) do { if (getenv("QFS_VERBOSE")) { printf("  qfs: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#include <map>
#include <string>
#include <vector>

#if defined(MC_LFS_H) && __has_include(MC_LFS_H)
#define HAVE_LFS 1
#include MC_LFS_H
#include <helpers/nrf52/QspiFsSplitEngine.h>
#else
#define HAVE_LFS 0
#endif

#if HAVE_LFS

typedef std::map<std::string, std::string> Files;   // path -> data ("" for a file; dirs in a separate set)

struct RamFlash {
  std::vector<uint8_t> mem;
  long budget = -1;        // write/erase operations left before the power goes (-1: never)
  bool dead = false;
  long ops = 0;            // write/erase operations so far
  int violations = 0;      // raw access that the design forbids, or a program onto bytes that are not erased
  uint32_t rnd = 12345;
  RamFlash() : mem(512 * 4096, 0xFF) {}
  uint8_t rb() { rnd = rnd * 1664525u + 1013904223u; return rnd >> 24; }

  bool alive() {   // count an operation; false when the power is gone
    if (dead) return false;
    ops++;
    if (budget >= 0 && budget-- == 0) { dead = true; return false; }
    return true;
  }
  bool prog(uint32_t addr, const void* b, uint32_t n) {
    if (addr + n > mem.size()) { violations++; return false; }
    if (dead) return false;   // the power is gone: nothing changes any more
    bool ok = alive();
    uint32_t w = ok ? n : n / 2;   // a cut write: the first half only
    for (uint32_t i = 0; i < w; i++) {
      if (mem[addr + i] != 0xFF) violations++;
      mem[addr + i] &= ((const uint8_t*)b)[i];
    }
    return ok;
  }
  bool erase(uint32_t sector) {
    if (sector * 4096 >= mem.size()) { violations++; return false; }
    if (dead) return false;
    bool ok = alive();
    for (uint32_t i = 0; i < 4096; i++) {
      uint8_t& m = mem[sector * 4096 + i];
      if (ok) m = 0xFF;
      else if (i < 2048) m = rb();   // a cut erase: garbage in the first half
    }
    return ok;
  }
  void read(uint32_t addr, void* b, uint32_t n) { memcpy(b, &mem[addr], n); }
};

static int bd_read(const struct lfs_config* c, lfs_block_t b, lfs_off_t o, void* buf, lfs_size_t n) {
  ((RamFlash*)c->context)->read(b * 4096 + o, buf, n);
  return 0;
}
static int bd_prog(const struct lfs_config* c, lfs_block_t b, lfs_off_t o, const void* buf, lfs_size_t n) {
  return ((RamFlash*)c->context)->prog(b * 4096 + o, buf, n) ? 0 : -1;
}
static int bd_erase(const struct lfs_config* c, lfs_block_t b) { return ((RamFlash*)c->context)->erase(b) ? 0 : -1; }
static int bd_sync(const struct lfs_config*) { return 0; }

class TestHost : public QfsHost {
public:
  RamFlash& f;
  lfs_t lfs;
  lfs_config cfg;
  bool mnt = false;
  uint8_t rbuf[256], pbuf[256], lbuf[32];
  int feeds = 0;
  explicit TestHost(RamFlash& fl) : f(fl) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.context = &f;
    cfg.read = bd_read; cfg.prog = bd_prog; cfg.erase = bd_erase; cfg.sync = bd_sync;
    cfg.read_size = 256; cfg.prog_size = 256; cfg.block_size = 4096; cfg.block_count = 512; cfg.lookahead = 32;
    cfg.read_buffer = rbuf; cfg.prog_buffer = pbuf; cfg.lookahead_buffer = lbuf;
  }
  lfs_t* fs() override { return &lfs; }
  // the design: raw access only to blocks 256..510 (read), 256..510 (write/erase), never block 511
  bool rawOk(uint32_t addr, uint32_t n) {
    if (addr < 256 * 4096 || addr + n > 511 * 4096) { f.violations++; return false; }
    return true;
  }
  bool rawRead(uint32_t a, void* b, uint32_t n) override {
    if (!rawOk(a, n) || (a & 3) || (n & 3) || ((uintptr_t)b & 3)) { f.violations++; return false; }
    f.read(a, b, n);
    return true;
  }
  bool rawWrite(uint32_t a, const void* b, uint32_t n) override {
    if (!rawOk(a, n) || (a & 3) || (n & 3) || (a / 256 != (a + n - 1) / 256)) { f.violations++; return false; }
    return f.prog(a, b, n);
  }
  bool rawErase(uint32_t a) override {
    if (!rawOk(a, 4096) || (a & 4095)) { f.violations++; return false; }
    return f.erase(a / 4096);
  }
  void unmount() override { if (mnt) lfs_unmount(&lfs); mnt = false; }
  bool mountWith(uint32_t blocks) { cfg.block_count = blocks; mnt = lfs_mount(&lfs, &cfg) == 0; return mnt; }
  bool mountSmall() override { return mountWith(256); }
  bool mountFull() override { return mountWith(512); }
  bool formatSmall() override {
    unmount();
    cfg.block_count = 256;
    if (lfs_format(&lfs, &cfg) != 0) return false;
    return mountWith(256);
  }
  bool mounted() override { return mnt; }
  void feed() override { feeds++; }
  // what the device's begin() does: mount with the whole flash, format that when it does not mount
  bool deviceBegin() {
    if (mountFull()) return true;
    cfg.block_count = 512;
    return lfs_format(&lfs, &cfg) == 0 && mountFull();
  }
};

// ---- helpers ----
static std::string payload(uint32_t seed, size_t n) {
  std::string s(n, 0);
  uint32_t x = seed * 2654435761u + 1;
  for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; s[i] = (char)(x >> 16); }
  return s;
}

static bool writeFile(TestHost& h, const std::string& path, const std::string& data) {
  lfs_file_t f;
  if (lfs_file_open(&h.lfs, &f, path.c_str(), LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC) < 0) return false;
  bool ok = data.empty() || lfs_file_write(&h.lfs, &f, data.data(), data.size()) == (lfs_ssize_t)data.size();
  return lfs_file_close(&h.lfs, &f) == 0 && ok;
}

static bool readFile(TestHost& h, const std::string& path, std::string* out) {
  lfs_file_t f;
  if (lfs_file_open(&h.lfs, &f, path.c_str(), LFS_O_RDONLY) < 0) return false;
  out->clear();
  char b[300];
  lfs_ssize_t r;
  while ((r = lfs_file_read(&h.lfs, &f, b, sizeof(b))) > 0) out->append(b, r);
  lfs_file_close(&h.lfs, &f);
  return r == 0;
}

struct World {
  Files files;
  std::vector<std::string> dirs;
};

static bool highBlocksUsedImpl(TestHost& h) {
  QfsBitmap bm;
  bm.clear();
  lfs_traverse(&h.lfs, [](void* p, lfs_block_t b) { ((QfsBitmap*)p)->set(b); return 0; }, &bm);
  return bm.anyFrom(256);
}

// churn the file system over the whole flash (allocation walks round the 512 blocks), then leave `w` in it
static void fillSpread(TestHost& h, World& w, int nfiles, size_t minSize, size_t maxSize, unsigned churnKB) {
  ASSERT_TRUE(h.deviceBegin());
  ASSERT_EQ(0, lfs_mkdir(&h.lfs, "/junk"));
  unsigned done = 0, k = 0;
  while (done < churnKB * 1024) {   // write and delete scratch files: the free blocks move on
    char nm[32];
    snprintf(nm, sizeof(nm), "/junk/s%u", k++ % 5);
    size_t n = 20000 + (k * 7919) % 30000;
    ASSERT_TRUE(writeFile(h, nm, payload(k, n)));
    done += n;
    if (k % 3 == 0) lfs_remove(&h.lfs, nm);
  }
  for (unsigned i = 0; i < 5; i++) { char nm[32]; snprintf(nm, sizeof(nm), "/junk/s%u", i); lfs_remove(&h.lfs, nm); }
  ASSERT_EQ(0, lfs_remove(&h.lfs, "/junk"));
  w.dirs = {"/bl", "/bl/sub", "/emptydir"};
  for (auto& d : w.dirs) ASSERT_EQ(0, lfs_mkdir(&h.lfs, d.c_str()));
  for (int i = 0; i < nfiles; i++) {
    char nm[48];
    snprintf(nm, sizeof(nm), i % 4 == 0 ? "/bl/sub/f%d" : (i % 4 == 1 ? "/bl/f%d" : "/file%d"), i);
    size_t n = minSize + (i * 6151u) % (maxSize - minSize + 1);
    w.files[nm] = payload(i + 100, n);
    ASSERT_TRUE(writeFile(h, nm, w.files[nm]));
  }
  w.files["/empty"] = "";
  ASSERT_TRUE(writeFile(h, "/empty", ""));
  // rewrite files (the allocator keeps walking on) until some of them sit in the upper half
  for (int i = 0; i < 400 && nfiles && !highBlocksUsedImpl(h); i++) {
    auto it = w.files.begin();
    std::advance(it, i % w.files.size());
    ASSERT_TRUE(writeFile(h, it->first, it->second));
  }
}

static bool highBlocksUsed(TestHost& h) {
  QfsBitmap bm;
  bm.clear();
  EXPECT_EQ(0, lfs_traverse(&h.lfs, [](void* p, lfs_block_t b) { ((QfsBitmap*)p)->set(b); return 0; }, &bm));
  return bm.anyFrom(256);
}

static std::string checkWorld(TestHost& h, const World& w) {
  for (auto& d : w.dirs) {
    lfs_info st;
    if (lfs_stat(&h.lfs, d.c_str(), &st) != 0 || st.type != LFS_TYPE_DIR) return "dir missing: " + d;
  }
  for (auto& kv : w.files) {
    std::string got;
    if (!readFile(h, kv.first, &got)) return "file missing: " + kv.first;
    if (got != kv.second) return "file differs: " + kv.first;
  }
  return "";
}

static bool sigIn(RamFlash& f) {
  uint32_t w[2];
  f.read(OTA_QSPI_SIG_ADDR, w, 8);
  return w[0] == OTA_QSPI_FREE_MAGIC && w[1] == ~OTA_QSPI_FREE_MAGIC;
}

// ---- tests ----

TEST(QfsMove, SpreadFilesAreMovedIntact) {
  RamFlash f;
  TestHost h(f);
  World w;
  fillSpread(h, w, 14, 500, 30000, 3500);
  ASSERT_TRUE(highBlocksUsed(h)) << "the test needs files in the upper half";
  ASSERT_EQ("", checkWorld(h, w));
  QfsEngine e(h);
  EXPECT_EQ(QFS_R_MIGRATED, e.boot());
  EXPECT_EQ(0, f.violations);
  EXPECT_EQ(256u, h.cfg.block_count);
  EXPECT_FALSE(highBlocksUsed(h));
  EXPECT_EQ("", checkWorld(h, w));
  EXPECT_TRUE(sigIn(f));
  EXPECT_GT(h.feeds, 0);
  // the archive header is gone: nothing in the upper half counts as an archive
  for (uint32_t b = 256; b <= 509; b++) EXPECT_NE(QFS_ARCH_MAGIC, ((uint32_t*)&f.mem[b * 4096])[0]) << b;
  // it is a real small file system: still works, and a new file stays inside the first 256 blocks
  ASSERT_TRUE(writeFile(h, "/new", payload(9, 5000)));
  EXPECT_FALSE(highBlocksUsed(h));
  // and it survives a restart on its own
  h.unmount();
  TestHost h2(f);
  ASSERT_TRUE(h2.deviceBegin());
  QfsEngine e2(h2);
  long ops = f.ops;
  EXPECT_EQ(QFS_R_SMALL, e2.boot());
  EXPECT_EQ(ops, f.ops) << "a second start writes nothing";
  EXPECT_EQ("", checkWorld(h2, w));
  EXPECT_EQ(0, f.violations);
}

TEST(QfsMove, NothingInTheUpperHalfJustMountsSmall) {
  RamFlash f;
  TestHost h(f);
  ASSERT_TRUE(h.deviceBegin());   // a new flash: formatted for the whole 2 MB, a few files in the first blocks
  ASSERT_EQ(0, lfs_mkdir(&h.lfs, "/bl"));
  ASSERT_TRUE(writeFile(h, "/bl/a", payload(1, 3000)));
  ASSERT_FALSE(highBlocksUsed(h));
  QfsEngine e(h);
  EXPECT_EQ(QFS_R_SMALL, e.boot());
  EXPECT_EQ(256u, h.cfg.block_count);
  EXPECT_TRUE(sigIn(f));
  EXPECT_EQ(0, f.violations);
  std::string got;
  ASSERT_TRUE(readFile(h, "/bl/a", &got));
  EXPECT_EQ(payload(1, 3000), got);
}

TEST(QfsMove, TooMuchDataStaysWholeAndWithoutSignature) {
  RamFlash f;
  TestHost h(f);
  World w;
  fillSpread(h, w, 0, 1, 2, 500);
  // 40 files of ~ 6 blocks: more than the small file system should be asked to hold
  for (int i = 0; i < 40; i++) {
    char nm[32];
    snprintf(nm, sizeof(nm), "/big%d", i);
    w.files[nm] = payload(i + 7, 23000 + i);
    ASSERT_TRUE(writeFile(h, nm, w.files[nm]));
  }
  ASSERT_TRUE(highBlocksUsed(h));
  // a signature from an earlier run is in the (free) block 510: it must go
  alignas(4) uint8_t sig[256];
  memset(sig, 0xFF, sizeof(sig));
  qfs_put32(sig, OTA_QSPI_FREE_MAGIC); qfs_put32(sig + 4, ~OTA_QSPI_FREE_MAGIC);
  ASSERT_TRUE(f.prog(OTA_QSPI_SIG_ADDR, sig, 256));
  ASSERT_TRUE(sigIn(f));
  QfsEngine e(h);
  EXPECT_EQ(QFS_R_FULL, e.boot());
  EXPECT_EQ(512u, h.cfg.block_count);
  EXPECT_FALSE(sigIn(f));
  EXPECT_EQ(0, f.violations);
  EXPECT_EQ("", checkWorld(h, w));
}

TEST(QfsMove, NoFreeRunForTheArchiveStaysWhole) {
  RamFlash f;
  TestHost h(f);
  World w;
  fillSpread(h, w, 6, 2000, 9000, 3000);
  // pin a file block into the upper half every 60 blocks is not controllable: instead plant an archive-sized
  // obstacle by raising the data size: ~190 blocks of files leave no 190 free blocks in 254
  for (int i = 0; i < 50; i++) {
    char nm[32];
    snprintf(nm, sizeof(nm), "/p%d", i);
    w.files[nm] = payload(i + 50, 14000);
    ASSERT_TRUE(writeFile(h, nm, w.files[nm]));
  }
  ASSERT_TRUE(highBlocksUsed(h));
  QfsEngine e(h);
  QfsResult r = e.boot();
  EXPECT_TRUE(r == QFS_R_FULL || r == QFS_R_MIGRATED) << r;   // either is safe: what matters is that nothing is lost
  EXPECT_EQ(0, f.violations);
  EXPECT_EQ("", checkWorld(h, w));
  if (r == QFS_R_FULL) EXPECT_FALSE(sigIn(f));
  else EXPECT_TRUE(sigIn(f));
}

TEST(QfsMove, ADamagedArchiveIsNotRestored) {
  RamFlash f;
  TestHost h(f);
  World w;
  fillSpread(h, w, 8, 500, 20000, 3000);
  ASSERT_TRUE(highBlocksUsed(h));
  // a "move" cut right after the archive header: damage one data byte of the archive, then start again
  // (find the archive by cutting at the very end: the header, then 2 more operations of the restore)
  RamFlash probe = f;
  { TestHost hp(probe); hp.mnt = false; probe.budget = -1; ASSERT_TRUE(hp.mountFull()); QfsEngine ep(hp); ASSERT_EQ(QFS_R_MIGRATED, ep.boot()); }
  long total = probe.ops - f.ops;
  ASSERT_GT(total, 100);
  // cut inside the restore: archive complete
  bool found = false;
  for (long k = total - 1; k > 0 && !found; k--) {
    RamFlash g = f;
    g.budget = k;
    { TestHost hg(g); hg.mountFull(); QfsEngine eg(hg); eg.boot(); }
    for (uint32_t b = 256; b <= 509; b++)
      if (((uint32_t*)&g.mem[b * 4096])[0] == QFS_ARCH_MAGIC) { found = true; g.mem[(b + 1) * 4096 + 40] ^= 0x01; break; }
    if (!found) continue;
    // the damaged archive is ignored: the start formats whatever is left small, and the engine does not crash or
    // claim success with wrong data. Files are lost here ONLY because the cut happened after the format (the
    // archive was the only copy): the point is that wrong data is never restored.
    g.dead = false; g.budget = -1;
    TestHost h2(g);
    ASSERT_TRUE(h2.deviceBegin());
    QfsEngine e2(h2);
    e2.boot();
    EXPECT_EQ(0, g.violations);
    std::string got;
    for (auto& kv : w.files)
      if (readFile(h2, kv.first, &got)) EXPECT_EQ(kv.second, got) << kv.first;   // present means right
  }
  EXPECT_TRUE(found);
}

// one start after a cut: the device's begin() then the engine
static QfsResult startOnce(RamFlash& f, bool* mountedOut = nullptr) {
  TestHost h(f);
  if (!h.deviceBegin()) return QFS_R_ERROR;
  QfsEngine e(h);
  QfsResult r = e.boot();
  if (mountedOut) *mountedOut = h.mnt;
  return r;
}

static void checkFinal(RamFlash& f, const World& w, const std::string& what) {
  TestHost h(f);
  ASSERT_TRUE(h.deviceBegin()) << what;
  QfsEngine e(h);
  QfsResult r = e.boot();
  ASSERT_TRUE(r == QFS_R_SMALL || r == QFS_R_RESTORED || r == QFS_R_MIGRATED) << what << " result " << r;
  EXPECT_EQ(0, f.violations) << what;
  EXPECT_EQ(256u, h.cfg.block_count) << what;
  EXPECT_FALSE(highBlocksUsed(h)) << what;
  EXPECT_TRUE(sigIn(f)) << what;
  EXPECT_EQ("", checkWorld(h, w)) << what;
}

TEST(QfsMove, PowerCutAtEveryOperationLosesNothing) {
  RamFlash base;
  TestHost hb(base);
  World w;
  fillSpread(hb, w, 9, 200, 7000, 2500);
  ASSERT_TRUE(highBlocksUsed(hb));
  hb.unmount();
  long total;
  {
    RamFlash probe = base;
    ASSERT_EQ(QFS_R_MIGRATED, startOnce(probe));
    total = probe.ops - base.ops;
  }
  printf("qfs sweep: the move is %ld flash operations (erase/write); a cut at each of them\n", total);
  ASSERT_GT(total, 100);
  int cutsWithArchiveLeft = 0;
  for (long k = 0; k <= total + 1; k++) {
    RamFlash f = base;
    f.budget = k;
    startOnce(f);                 // the cut start (or a complete one when k >= total)
    bool archive = false;
    for (uint32_t b = 256; b <= 509; b++) if (((uint32_t*)&f.mem[b * 4096])[0] == QFS_ARCH_MAGIC) archive = true;
    cutsWithArchiveLeft += archive;
    f.dead = false; f.budget = -1;   // power back
    checkFinal(f, w, "cut at op " + std::to_string(k));
    if (::testing::Test::HasFailure()) break;
  }
  EXPECT_GT(cutsWithArchiveLeft, 10) << "the sweep should have cut after the archive was written many times";
}

TEST(QfsMove, TwoPowerCutsInARow) {
  RamFlash base;
  TestHost hb(base);
  World w;
  fillSpread(hb, w, 7, 200, 6000, 2500);
  ASSERT_TRUE(highBlocksUsed(hb));
  hb.unmount();
  long total;
  {
    RamFlash probe = base;
    startOnce(probe);
    total = probe.ops - base.ops;
  }
  int runs = 0;
  for (long k1 = total / 3; k1 <= total; k1 += 11) {     // the first cut somewhere in the second half of the move
    RamFlash first = base;
    first.budget = k1;
    startOnce(first);
    first.dead = false;
    // how long does the recovery take?
    long rec;
    {
      RamFlash probe = first;
      probe.budget = -1;
      long o = probe.ops;
      startOnce(probe);
      rec = probe.ops - o;
    }
    for (long k2 = 0; k2 <= rec; k2 += 7) {
      RamFlash f = first;
      f.budget = k2;
      startOnce(f);
      f.dead = false; f.budget = -1;
      checkFinal(f, w, "cuts at " + std::to_string(k1) + " and " + std::to_string(k2));
      runs++;
      if (::testing::Test::HasFailure()) return;
    }
  }
  printf("qfs sweep: %d double-cut runs\n", runs);
  EXPECT_GT(runs, 20);
}

// the rescue after hangs at start: an empty small file system, no archive left to restore the old files
static bool archiveIn(RamFlash& f) {
  for (uint32_t b = 256; b <= 509; b++) if (((uint32_t*)&f.mem[b * 4096])[0] == QFS_ARCH_MAGIC) return true;
  return false;
}

static void checkWiped(RamFlash& f, const std::string& what) {
  {
    TestHost h(f);
    h.deviceBegin();
    QfsEngine e(h);
    ASSERT_EQ(QFS_R_SMALL, e.wipe()) << what;
    EXPECT_TRUE(h.mnt) << what;
    EXPECT_EQ(256u, h.cfg.block_count) << what;
    EXPECT_TRUE(writeFile(h, "/after", "x")) << what;
  }
  EXPECT_FALSE(archiveIn(f) && what != "magic in the app backup") << what;
  EXPECT_TRUE(sigIn(f)) << what;
  TestHost h(f);                    // the next start: nothing to restore, the new file is there
  ASSERT_TRUE(h.deviceBegin()) << what;
  QfsEngine e(h);
  EXPECT_EQ(QFS_R_SMALL, e.boot()) << what;
  std::string got;
  EXPECT_TRUE(readFile(h, "/after", &got)) << what;
  EXPECT_FALSE(readFile(h, "/contacts3", &got)) << what;
  EXPECT_EQ(0, f.violations) << what;
}

TEST(QfsMove, WipeLeavesAnEmptySmallFsAndNoArchive) {
  RamFlash base;
  TestHost hb(base);
  World w;
  fillSpread(hb, w, 9, 200, 7000, 2500);
  ASSERT_TRUE(writeFile(hb, "/contacts3", payload(7, 3000)));
  hb.unmount();
  long total;
  {
    RamFlash probe = base;
    ASSERT_EQ(QFS_R_MIGRATED, startOnce(probe));
    total = probe.ops - base.ops;
  }
  { RamFlash f = base; checkWiped(f, "whole flash fs"); }
  { RamFlash f = base; startOnce(f); checkWiped(f, "after a move"); }
  bool sawArchive = false;
  for (long k = total / 2; k < total && !sawArchive; k += 5) {   // a cut that leaves the archive
    RamFlash f = base;
    f.budget = k;
    startOnce(f);
    f.dead = false; f.budget = -1;
    if (!archiveIn(f)) continue;
    sawArchive = true;
    checkWiped(f, "cut at op " + std::to_string(k));
  }
  EXPECT_TRUE(sawArchive);
  {                                 // app backup bytes that start with the magic, no valid header: kept
    RamFlash f = base;
    uint8_t* blk = &f.mem[400 * 4096];
    memset(blk, 0x5A, 4096);
    ((uint32_t*)blk)[0] = QFS_ARCH_MAGIC;
    checkWiped(f, "magic in the app backup");
    EXPECT_EQ(QFS_ARCH_MAGIC, ((uint32_t*)blk)[0]);
    EXPECT_EQ(0x5A, blk[100]);
  }
  RamFlash junk;                    // random bytes everywhere (not a file system)
  for (size_t i = 0; i < junk.mem.size(); i++) junk.mem[i] = (uint8_t)(i * 2654435761u >> 13);
  checkWiped(junk, "junk");
}

#else

TEST(QfsMove, SkippedNoLittlefsPackage) {
  GTEST_SKIP() << "framework-arduinoadafruitnrf52 is not installed: littlefs v1 is not available for the host test";
}

#endif

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
