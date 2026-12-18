#pragma once

// Pure logic of the "file system in the first MB of the QSPI flash" move (QspiFsSplit.h, QspiFsSplitEngine.h).
// No Arduino, no littlefs: it is built and tested on the host (test/test_qspi_fs_split).
//
// Flash map (4 KB blocks, a 2 MB chip = 512 blocks; a bigger chip: QFS_FULL_BLOCKS, the last 256 blocks the same):
//   0..255    the companion's littlefs, once it is small (QFS_SMALL_BLOCKS; 8 MB SenseCAP X1: 0..1791, 7 MB)
//   256..509  free: the bootloader's app backup lives here (OTA_DFU_BACKUP_ADDR = block 304); during the one-time
//             move of the files it holds a temporary archive of them
//   510       OTA_QSPI_SIG_ADDR (the signature)        511  OTA_DFU_HDR_ADDR (the bootloader's, never touched)
// The bootloader's 2 MB layout (OtaStage.h) starts at OTA_STAGE_QSPI_BASE = (QFS_FULL_BLOCKS - 512) blocks.

#include <stdint.h>
#include <string.h>
#include <stddef.h>

#define QFS_BLOCK_SIZE     4096u
#define QFS_PAGE           256u
#ifndef QFS_FULL_BLOCKS
  #ifdef OTA_STAGE_QSPI_BASE
    #define QFS_FULL_BLOCKS  ((OTA_STAGE_QSPI_BASE) / QFS_BLOCK_SIZE + 512u)   // the chip: base + the 2 MB layout
  #else
    #define QFS_FULL_BLOCKS  512u
  #endif
#endif
#define QFS_SMALL_BLOCKS   (QFS_FULL_BLOCKS - 256u)   // the 1 MB below the bootloader's backup area stays free
#define QFS_ARCH_FIRST     QFS_SMALL_BLOCKS           // an archive starts in QFS_ARCH_FIRST..QFS_ARCH_LAST, ends before the signature
#define QFS_ARCH_LAST      (QFS_FULL_BLOCKS - 3u)
#define QFS_SIG_BLOCK      (QFS_FULL_BLOCKS - 2u)     // = OTA_STAGE_QSPI_BASE + OTA_QSPI_SIG_ADDR

#define QFS_ARCH_MAGIC     0x31485141u   // "AQH1"
#define QFS_ARCH_VERSION   1u
#define QFS_HDR_SIZE       32u
#define QFS_ENTRY_HDR      8u
#define QFS_PATH_MAX       100u          // longest path kept (with the NUL)
#define QFS_DEPTH_MAX      3             // directory levels below the root
#define QFS_MAX_EST_BLOCKS (QFS_SMALL_BLOCKS * 3u / 4u)   // the files must fit the small file system with room to spare

#define QFS_ENT_FILE       1
#define QFS_ENT_DIR        2

// ---- CRC-32 (IEEE, as zlib; chainable: crc = qfs_crc32(crc, ...), start 0) ----
static inline uint32_t qfs_crc32(uint32_t crc, const void* data, size_t len) {
  const uint8_t* p = (const uint8_t*)data;
  crc = ~crc;
  while (len--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

static inline void qfs_put32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static inline uint32_t qfs_get32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

// ---- archive header (first block of the archive, written LAST) ----
// magic, version, entries, datalen, datacrc, ~magic, 0, CRC-32 of the 28 bytes before
static inline void qfs_hdr_encode(uint8_t out[QFS_HDR_SIZE], uint32_t entries, uint32_t datalen, uint32_t datacrc) {
  qfs_put32(out + 0, QFS_ARCH_MAGIC);
  qfs_put32(out + 4, QFS_ARCH_VERSION);
  qfs_put32(out + 8, entries);
  qfs_put32(out + 12, datalen);
  qfs_put32(out + 16, datacrc);
  qfs_put32(out + 20, ~QFS_ARCH_MAGIC);
  qfs_put32(out + 24, 0);
  qfs_put32(out + 28, qfs_crc32(0, out, 28));
}

// blocks an archive of datalen bytes takes: the header block + the data
static inline uint32_t qfs_arch_blocks(uint32_t datalen) { return 1 + (datalen + QFS_BLOCK_SIZE - 1) / QFS_BLOCK_SIZE; }

// the header alone (not the data CRC): the archive must fit between `block` and block 510
static inline bool qfs_hdr_decode(const uint8_t in[QFS_HDR_SIZE], uint32_t block, uint32_t* entries, uint32_t* datalen,
                                  uint32_t* datacrc) {
  if (qfs_get32(in) != QFS_ARCH_MAGIC || qfs_get32(in + 4) != QFS_ARCH_VERSION) return false;
  if (qfs_get32(in + 20) != ~QFS_ARCH_MAGIC || qfs_get32(in + 24) != 0) return false;
  if (qfs_get32(in + 28) != qfs_crc32(0, in, 28)) return false;
  uint32_t e = qfs_get32(in + 8), n = qfs_get32(in + 12);
  if (block < QFS_ARCH_FIRST || block > QFS_ARCH_LAST) return false;
  if (n > QFS_BLOCK_SIZE * QFS_FULL_BLOCKS) return false;
  if (block + qfs_arch_blocks(n) > QFS_SIG_BLOCK) return false;
  if (e > n / QFS_ENTRY_HDR) return false;   // every entry takes at least its header
  *entries = e; *datalen = n; *datacrc = qfs_get32(in + 16);
  return true;
}

// ---- one entry in the data: type(1) 0(1) pathlen(2) size(4), path (no NUL), then size data bytes (files) ----
static inline void qfs_entry_encode(uint8_t out[QFS_ENTRY_HDR], uint8_t type, uint32_t pathlen, uint32_t size) {
  out[0] = type; out[1] = 0; out[2] = pathlen; out[3] = pathlen >> 8; qfs_put32(out + 4, size);
}
static inline bool qfs_entry_decode(const uint8_t in[QFS_ENTRY_HDR], uint8_t* type, uint32_t* pathlen, uint32_t* size) {
  *type = in[0]; *pathlen = in[2] | (in[3] << 8); *size = qfs_get32(in + 4);
  if (in[1] != 0 || (*type != QFS_ENT_FILE && *type != QFS_ENT_DIR)) return false;
  if (*pathlen < 2 || *pathlen >= QFS_PATH_MAX) return false;
  if (*type == QFS_ENT_DIR && *size != 0) return false;
  return true;
}

// ---- block bitmap (QFS_FULL_BLOCKS) ----
struct QfsBitmap {
  uint32_t w[QFS_FULL_BLOCKS / 32];
  void clear() { memset(w, 0, sizeof(w)); }
  void set(uint32_t b) { if (b < QFS_FULL_BLOCKS) w[b / 32] |= 1u << (b % 32); }
  bool test(uint32_t b) const { return b < QFS_FULL_BLOCKS && (w[b / 32] >> (b % 32) & 1u); }
  bool anyFrom(uint32_t first) const { for (uint32_t b = first; b < QFS_FULL_BLOCKS; b++) if (test(b)) return true; return false; }
};

// first block of `n` free blocks in a row inside QFS_ARCH_FIRST..QFS_ARCH_LAST, or -1
static inline int qfs_find_run(const QfsBitmap& used, uint32_t n) {
  if (n == 0) return -1;
  uint32_t run = 0;
  for (uint32_t b = QFS_ARCH_FIRST; b <= QFS_ARCH_LAST; b++) {
    if (used.test(b)) { run = 0; continue; }
    if (++run == n) return (int)(b - n + 1);
  }
  return -1;
}

// rough blocks the files will take in the small file system (data, a pair per directory, the entries)
static inline uint32_t qfs_est_add(uint32_t est, uint8_t type, uint32_t size) {
  if (type == QFS_ENT_DIR) return est + 2;
  return est + 1 + size / 3900u;
}

// ---- what to do at boot ----
enum QfsAction {
  QFS_ACT_RESTORE,        // a complete archive is in the upper half: a move was cut, finish it
  QFS_ACT_REMOUNT_SMALL,  // nothing in the upper part: just mount with QFS_SMALL_BLOCKS
  QFS_ACT_MIGRATE,        // files there: archive, format small, restore
  QFS_ACT_STAY_FULL       // files there and no room for the archive: leave everything as it is
};
static inline QfsAction qfs_decide(bool archiveValid, bool highUsed, bool runFound) {
  if (archiveValid) return QFS_ACT_RESTORE;
  if (!highUsed) return QFS_ACT_REMOUNT_SMALL;
  return runFound ? QFS_ACT_MIGRATE : QFS_ACT_STAY_FULL;
}

enum QfsResult {
  QFS_R_SMALL,        // small file system mounted, signature written (nothing to move)
  QFS_R_MIGRATED,     // files moved, small, signature written
  QFS_R_RESTORED,     // a cut move was finished
  QFS_R_FULL,         // the files stay as they are (no room to move them), no signature
  QFS_R_ERROR         // something failed: see the log; the file system may be mounted small or full
};
