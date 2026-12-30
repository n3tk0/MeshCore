#pragma once

// The one-time move of a companion's littlefs (v1, Adafruit_LittleFS) from the whole 2 MB QSPI flash into its first
// MB, so the bootloader can keep an app backup above it (OtaStage.h). The caller includes littlefs' lfs.h first and
// gives a QfsHost; QspiFsSplit.h does that for the device, test/test_qspi_fs_split for a RAM block device.
//
// Safety: the files are copied to an archive in free blocks of the upper half (raw writes, header last, CRC checked),
// only then is the file system formatted with 256 blocks and the files written back and compared; the archive header
// is erased after that. At every boot a complete archive found in the upper half means a cut move: it is restored.
// The first 256 blocks are only ever touched through littlefs.

#include "QspiFsSplitCore.h"
#include "OtaStage.h"

#ifndef QFS_LOG
  #define QFS_LOG(...) do {} while (0)
#endif

// OTA_QSPI_FREE_MAGIC must not sit in the image as a word: the bootloader takes an app that has it for one that
// leaves the QSPI flash alone, with no signature needed. So it is built at run time from a volatile key.
static inline uint32_t qfs_sig_word() {
  static volatile uint32_t key = 0xA5A5A5A5u;
  return (OTA_QSPI_FREE_MAGIC ^ 0xA5A5A5A5u) ^ key;
}

class QfsHost {
public:
  virtual ~QfsHost() {}
  virtual lfs_t* fs() = 0;
  virtual bool rawRead(uint32_t addr, void* buf, uint32_t n) = 0;        // 4-aligned buf, addr and n
  virtual bool rawWrite(uint32_t addr, const void* buf, uint32_t n) = 0;  // inside one 256 byte page
  virtual bool rawErase(uint32_t addr) = 0;                               // one 4 KB sector
  virtual void unmount() = 0;
  virtual bool mountSmall() = 0;    // mount with block_count 256
  virtual bool mountFull() = 0;     // mount with the whole flash
  virtual bool formatSmall() = 0;   // format with block_count 256 and leave it mounted that way
  virtual bool mounted() = 0;
  virtual void feed() {}
};

class QfsEngine {
public:
  explicit QfsEngine(QfsHost& host) : h(host) { pgIdx = 0xFFFFFFFFu; abase = 0; }

  // The file system is mounted with the whole flash (block_count 512) when this is called.
  QfsResult boot() {
    uint32_t blk, ent, len;
    if (scanArchive(&blk, &ent, &len)) {
      QFS_LOG("QSPI FS: a cut move found at block %u: restoring", (unsigned)blk);
      abase = blk;
      pgIdx = 0xFFFFFFFFu;
      archiveLive = true;
      if (!restore(ent, len)) return fail("restore failed (the archive stays for the next start)");
      h.rawErase(blk * QFS_BLOCK_SIZE);
      if (!ensureSig()) return fail("signature not written");
      return QFS_R_RESTORED;
    }

    QfsBitmap bm;
    bm.clear();
    h.feed();
    if (lfs_traverse(h.fs(), travCb, &bm) != 0) return fail("lfs_traverse failed: left as it is");
    bool high = bm.anyFrom(QFS_SMALL_BLOCKS);
    QfsAction act = qfs_decide(false, high, true);
    QFS_LOG("QSPI FS: upper half %s", high ? "in use" : "free");

    if (act == QFS_ACT_REMOUNT_SMALL) {
      h.unmount();
      if (!h.mountSmall()) { h.mountFull(); return fail("small mount failed"); }
      if (!ensureSig()) return fail("signature not written");
      return QFS_R_SMALL;
    }

    // files in the upper half (the file system was made for the whole flash): move them
    if (!bm.test(QFS_SIG_BLOCK)) clearSig();   // never a signature over a file system that reaches it
    uint32_t entries = 0, datalen = 0, est = 0;
    int run = -1;
    mode = 0; cnt = 0; dlen = 0; estBlocks = 0;
    strcpy(path, "/");
    if (walk(1, 0)) {
      entries = cnt; datalen = dlen; est = estBlocks;
      if (est <= QFS_MAX_EST_BLOCKS) run = qfs_find_run(bm, qfs_arch_blocks(datalen));
    } else {
      QFS_LOG("QSPI FS: could not list the files: left as they are");
    }
    QFS_LOG("QSPI FS: %u entries, %u bytes, est %u blocks, run %d", (unsigned)entries, (unsigned)datalen, (unsigned)est, run);
    act = qfs_decide(false, high, run >= 0);
    if (act == QFS_ACT_STAY_FULL) {
      QFS_LOG("QSPI FS: no room (%u blocks) for the archive: files stay (no app backup for this firmware)", (unsigned)est);
      return QFS_R_FULL;
    }

    abase = (uint32_t)run;
    if (!writeArchive(entries, datalen)) {
      h.rawErase(abase * QFS_BLOCK_SIZE);
      QFS_LOG("QSPI FS: archive not written: files left as they are");
      return QFS_R_FULL;
    }
    QFS_LOG("QSPI FS: %u entries, %u bytes archived at block %u", (unsigned)entries, (unsigned)datalen, (unsigned)abase);
    pgIdx = 0xFFFFFFFFu;
    archiveLive = true;
    if (!restore(entries, datalen)) return fail("restore failed (the archive stays for the next start)");
    h.rawErase(abase * QFS_BLOCK_SIZE);
    if (!ensureSig()) return fail("signature not written");
    return QFS_R_MIGRATED;
  }

  // Rescue after the start hung again and again in the file steps (companion main.cpp): an empty small file
  // system. The files in it are lost (the identity and the settings are in the internal flash). An archive of
  // a cut move goes too, or the next start would restore the old files over the new file system. The app
  // backup above it (OTA_DFU_BACKUP_ADDR) stays. Any mount state on entry.
  QfsResult wipe() {
    for (uint32_t b = QFS_ARCH_FIRST; b <= QFS_ARCH_LAST; b++) {
      alignas(4) uint8_t hd[QFS_HDR_SIZE];
      uint32_t e, n, crc;   // the whole header, not the magic alone: the app backup lies in 304..508 too
      if (h.rawRead(b * QFS_BLOCK_SIZE, hd, sizeof(hd)) && qfs_hdr_decode(hd, b, &e, &n, &crc)) {
        QFS_LOG("QSPI FS: wipe: archive header at block %u erased", (unsigned)b);
        h.rawErase(b * QFS_BLOCK_SIZE);
      }
      if ((b & 31) == 0) h.feed();
    }
    h.feed();
    if (!h.formatSmall()) {   // left unmounted: the companion then keeps its files in the internal flash
      QFS_LOG("QSPI FS: wipe: format failed");
      h.unmount();
      return QFS_R_ERROR;
    }
    if (!ensureSig()) return fail("signature not written");
    return QFS_R_SMALL;
  }

  // ---- signature: {OTA_QSPI_FREE_MAGIC, ~OTA_QSPI_FREE_MAGIC} at OTA_QSPI_SIG_ADDR ----
  bool sigPresent() {
    alignas(4) uint32_t w[2] = {0, 0};
    return h.rawRead(OTA_QSPI_SIG_ADDR, w, 8) && w[0] == qfs_sig_word() && w[1] == ~qfs_sig_word();
  }
  bool ensureSig() {   // only with the small file system mounted
    if (sigPresent()) return true;
    if (!h.rawErase(OTA_QSPI_SIG_ADDR)) return false;
    alignas(4) uint8_t b[QFS_PAGE];
    memset(b, 0xFF, sizeof(b));
    qfs_put32(b, qfs_sig_word());
    qfs_put32(b + 4, ~qfs_sig_word());
    return h.rawWrite(OTA_QSPI_SIG_ADDR, b, sizeof(b)) && sigPresent();
  }
  bool clearSig() {
    if (!sigPresent()) return true;
    return h.rawErase(OTA_QSPI_SIG_ADDR);
  }

private:
  QfsHost& h;
  alignas(4) uint8_t pg[QFS_PAGE];       // archive page (read cache, or the page being written)
  alignas(4) uint8_t cbuf[512];          // file data
  alignas(4) uint8_t cbuf2[256];         // file data read back
  alignas(4) uint8_t fbuf[QFS_PAGE];     // littlefs file cache (read_size = prog_size = 256)
  char path[QFS_PATH_MAX];
  uint32_t pgIdx, abase;
  uint32_t wpos, wcrc;
  int mode;                              // 0 count, 1 write the archive
  uint32_t cnt, dlen, estBlocks;

  bool archiveLive = false;              // an archive holds the files: never mount the whole flash over it
  QfsResult fail(const char* why) {
    QFS_LOG("QSPI FS: %s", why);
    // with the archive kept for the next start, a mount of the whole flash would let new files be written over it
    if (!h.mounted()) { if (archiveLive) h.mountSmall(); else h.mountFull(); }
    return QFS_R_ERROR;
  }

  static int travCb(void* p, lfs_block_t b) { ((QfsBitmap*)p)->set(b); return 0; }

  // ---- archive access (data starts in the block after the header block) ----
  uint32_t dataAddr() const { return (abase + 1) * QFS_BLOCK_SIZE; }

  bool aread(uint32_t pos, void* dst, uint32_t n) {
    uint8_t* d = (uint8_t*)dst;
    while (n) {
      uint32_t idx = pos / QFS_PAGE, off = pos % QFS_PAGE;
      if (idx != pgIdx) {
        if (!h.rawRead(dataAddr() + idx * QFS_PAGE, pg, QFS_PAGE)) { pgIdx = 0xFFFFFFFFu; return false; }
        pgIdx = idx;
      }
      uint32_t c = QFS_PAGE - off;
      if (c > n) c = n;
      memcpy(d, pg + off, c);
      d += c; pos += c; n -= c;
    }
    return true;
  }

  bool awrite(const void* src, uint32_t n) {
    const uint8_t* s = (const uint8_t*)src;
    wcrc = qfs_crc32(wcrc, src, n);
    while (n) {
      uint32_t off = wpos % QFS_PAGE, c = QFS_PAGE - off;
      if (c > n) c = n;
      memcpy(pg + off, s, c);
      s += c; wpos += c; n -= c;
      if (wpos % QFS_PAGE == 0) {
        if (!h.rawWrite(dataAddr() + (wpos / QFS_PAGE - 1) * QFS_PAGE, pg, QFS_PAGE)) return false;
        h.feed();
      }
    }
    return true;
  }

  bool aflush() {
    uint32_t off = wpos % QFS_PAGE;
    if (!off) return true;
    memset(pg + off, 0xFF, QFS_PAGE - off);
    return h.rawWrite(dataAddr() + (wpos / QFS_PAGE) * QFS_PAGE, pg, QFS_PAGE);
  }

  // a complete archive (header and data CRC) in the first block `b`? Sets abase when it is.
  bool checkArchiveAt(uint32_t b, uint32_t* entries, uint32_t* datalen) {
    alignas(4) uint8_t hd[QFS_HDR_SIZE];
    if (!h.rawRead(b * QFS_BLOCK_SIZE, hd, sizeof(hd))) return false;
    if (qfs_get32(hd) != QFS_ARCH_MAGIC) return false;
    uint32_t e, n, crcWant;
    if (!qfs_hdr_decode(hd, b, &e, &n, &crcWant)) return false;
    abase = b;
    pgIdx = 0xFFFFFFFFu;
    uint32_t crc = 0;
    for (uint32_t pos = 0; pos < n;) {
      uint32_t c = n - pos < sizeof(cbuf) ? n - pos : sizeof(cbuf);
      if (!aread(pos, cbuf, c)) return false;
      crc = qfs_crc32(crc, cbuf, c);
      pos += c;
      h.feed();
    }
    if (crc != crcWant) return false;
    *entries = e; *datalen = n;
    return true;
  }

  bool scanArchive(uint32_t* blk, uint32_t* entries, uint32_t* datalen) {
    for (uint32_t b = QFS_ARCH_FIRST; b <= QFS_ARCH_LAST; b++) {
      if (checkArchiveAt(b, entries, datalen)) { *blk = b; return true; }
      if ((b & 31) == 0) h.feed();
    }
    return false;
  }

  // ---- walking the files ----
  bool onEntry(const char* p, bool isDir, uint32_t size) {
    uint32_t pl = (uint32_t)strlen(p);
    if (mode == 0) {
      cnt++;
      dlen += QFS_ENTRY_HDR + pl + (isDir ? 0 : size);
      estBlocks = qfs_est_add(estBlocks, isDir ? QFS_ENT_DIR : QFS_ENT_FILE, size);
      return true;
    }
    cnt++;
    alignas(4) uint8_t eh[QFS_ENTRY_HDR];
    qfs_entry_encode(eh, isDir ? QFS_ENT_DIR : QFS_ENT_FILE, pl, isDir ? 0 : size);
    if (!awrite(eh, sizeof(eh)) || !awrite(p, pl)) return false;
    if (isDir) return true;
    lfs_file_t f;
    struct lfs_file_config fc = {fbuf};
    if (lfs_file_opencfg(h.fs(), &f, p, LFS_O_RDONLY, &fc) < 0) return false;
    bool ok = lfs_file_size(h.fs(), &f) == (lfs_soff_t)size;
    for (uint32_t left = size; ok && left;) {
      uint32_t c = left < sizeof(cbuf) ? left : sizeof(cbuf);
      ok = lfs_file_read(h.fs(), &f, cbuf, c) == (lfs_ssize_t)c && awrite(cbuf, c);
      left -= c;
    }
    lfs_file_close(h.fs(), &f);
    return ok;
  }

  bool walk(size_t plen, int depth) {   // `path` is the directory ("/" or "/a/b")
    lfs_dir_t d;
    lfs_info info;
    if (lfs_dir_open(h.fs(), &d, path) < 0) return false;
    bool ok = true;
    while (ok) {
      int r = lfs_dir_read(h.fs(), &d, &info);
      if (r <= 0) { ok = (r == 0); break; }
      if (!strcmp(info.name, ".") || !strcmp(info.name, "..")) continue;
      size_t nl = strlen(info.name), cl = (plen == 1 ? 1 : plen + 1) + nl;
      bool isDir = info.type == LFS_TYPE_DIR;
      if (cl >= QFS_PATH_MAX || (isDir && depth >= QFS_DEPTH_MAX)) { ok = false; break; }
      if (plen != 1) path[plen] = '/';
      memcpy(path + (plen == 1 ? 1 : plen + 1), info.name, nl + 1);
      ok = onEntry(path, isDir, isDir ? 0 : (uint32_t)info.size);
      if (ok && isDir) ok = walk(cl, depth + 1);
      path[plen] = 0;
      h.feed();
    }
    lfs_dir_close(h.fs(), &d);
    return ok;
  }

  // ---- write the archive in the free run starting at abase ----
  bool writeArchive(uint32_t entries, uint32_t datalen) {
    uint32_t nb = qfs_arch_blocks(datalen);
    for (uint32_t i = 0; i < nb; i++) {
      if (!h.rawErase((abase + i) * QFS_BLOCK_SIZE)) return false;
      h.feed();
    }
    mode = 1; cnt = 0; wpos = 0; wcrc = 0; pgIdx = 0xFFFFFFFFu;
    strcpy(path, "/");
    if (!walk(1, 0) || !aflush() || wpos != datalen || cnt != entries) {
      QFS_LOG("QSPI FS: archive: listing/copy failed (%u of %u bytes, %u of %u entries)", (unsigned)wpos, (unsigned)datalen, (unsigned)cnt, (unsigned)entries);
      return false;
    }
    alignas(4) uint8_t hp[QFS_PAGE];
    memset(hp, 0xFF, sizeof(hp));
    qfs_hdr_encode(hp, entries, datalen, wcrc);
    if (!h.rawWrite(abase * QFS_BLOCK_SIZE, hp, sizeof(hp))) return false;   // the header last: now it counts
    uint32_t e2, l2;
    uint32_t keep = abase;
    bool ok = checkArchiveAt(keep, &e2, &l2) && e2 == entries && l2 == datalen;
    abase = keep;
    return ok;
  }

  // ---- format small, write the files back from the archive at abase, compare ----
  bool restore(uint32_t entries, uint32_t datalen) {
    h.unmount();
    if (!h.formatSmall()) return false;
    for (int pass = 0; pass < 2; pass++) {
      uint32_t pos = 0;
      for (uint32_t i = 0; i < entries; i++) {
        alignas(4) uint8_t eh[QFS_ENTRY_HDR];
        uint8_t type; uint32_t pl, size;
        if (pos + QFS_ENTRY_HDR > datalen || !aread(pos, eh, sizeof(eh)) || !qfs_entry_decode(eh, &type, &pl, &size)) return false;
        if (pos + QFS_ENTRY_HDR + pl + size > datalen) return false;
        if (!aread(pos + QFS_ENTRY_HDR, path, pl)) return false;
        path[pl] = 0;
        if (path[0] != '/' || strlen(path) != pl) return false;
        uint32_t dp = pos + QFS_ENTRY_HDR + pl;
        bool ok = (type == QFS_ENT_DIR) ? restoreDir(pass) : restoreFile(pass, dp, size);
        if (!ok) { QFS_LOG("QSPI FS: %s of %s failed", pass ? "check" : "write", path); return false; }
        pos = dp + size;
        h.feed();
      }
      if (pos != datalen) return false;
    }
    return true;
  }

  bool restoreDir(int pass) {
    if (pass == 0) {
      int r = lfs_mkdir(h.fs(), path);
      return r == 0 || r == LFS_ERR_EXIST;
    }
    lfs_info st;
    return lfs_stat(h.fs(), path, &st) == 0 && st.type == LFS_TYPE_DIR;
  }

  bool restoreFile(int pass, uint32_t dp, uint32_t size) {
    lfs_file_t f;
    struct lfs_file_config fc = {fbuf};
    if (pass == 0) {
      if (lfs_file_opencfg(h.fs(), &f, path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC, &fc) < 0) return false;
      bool ok = true;
      for (uint32_t done = 0; ok && done < size;) {
        uint32_t c = size - done < sizeof(cbuf) ? size - done : sizeof(cbuf);
        ok = aread(dp + done, cbuf, c) && lfs_file_write(h.fs(), &f, cbuf, c) == (lfs_ssize_t)c;
        done += c;
        h.feed();
      }
      int cr = lfs_file_close(h.fs(), &f);
      return ok && cr == 0;
    }
    lfs_info st;
    if (lfs_stat(h.fs(), path, &st) != 0 || st.type != LFS_TYPE_REG || st.size != size) return false;
    if (lfs_file_opencfg(h.fs(), &f, path, LFS_O_RDONLY, &fc) < 0) return false;
    bool ok = true;
    for (uint32_t done = 0; ok && done < size;) {
      uint32_t c = size - done < sizeof(cbuf2) ? size - done : sizeof(cbuf2);
      ok = aread(dp + done, cbuf, c) && lfs_file_read(h.fs(), &f, cbuf2, c) == (lfs_ssize_t)c && !memcmp(cbuf, cbuf2, c);
      done += c;
      h.feed();
    }
    lfs_file_close(h.fs(), &f);
    return ok;
  }
};
