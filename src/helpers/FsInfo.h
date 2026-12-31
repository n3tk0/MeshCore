#pragma once

#include <Arduino.h>
#include <helpers/IdentityStore.h>   // FILESYSTEM
#if defined(ESP32)
  #include <SPIFFS.h>
#endif

// How full the node's own file system is, and what is in it: the `fs` CLI command and `diagnose` (fs=).
// On nRF52 the InternalFS is 28 KB (LittleFS, 128-byte blocks): a settings file that cannot be written
// usually means it is full.

namespace FsInfo {

#if defined(NRF52_PLATFORM)
  #include <InternalFileSystem.h>
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
// counts the blocks in use; a loop in damaged metadata would walk forever (into the watchdog, at every start):
// more blocks than the flash has stops the walk as damaged
struct FsBlockCount { lfs_size_t used, limit; };
static inline int countBlock(void* p, lfs_block_t) {
  FsBlockCount* c = (FsBlockCount*)p;
  return ++c->used > c->limit ? LFS_ERR_CORRUPT : 0;
}
#endif

// total and free bytes; false when not known
static inline bool space(FILESYSTEM* fs, uint32_t* total, uint32_t* free_bytes) {
  if (fs == NULL) return false;
#if defined(ESP32)
  *total = SPIFFS.totalBytes();
  uint32_t used = SPIFFS.usedBytes();
  *free_bytes = used < *total ? *total - used : 0;
  return true;
#elif defined(RP2040_PLATFORM)
  FSInfo info;
  info.totalBytes = info.usedBytes = 0;
  fs->info(info);
  *total = info.totalBytes;
  *free_bytes = info.usedBytes < info.totalBytes ? info.totalBytes - info.usedBytes : 0;
  return info.totalBytes != 0;
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#if defined(NRF52_PLATFORM)
  // not mounted (a failed mount or format): littlefs' buffers are freed and an empty walk would say "all free"
  if (fs == &InternalFS && !InternalFS.isMounted()) return false;
#endif
  const lfs_config* cfg = fs->_getFS()->cfg;
  if (cfg == NULL) return false;
  FsBlockCount c = { 0, cfg->block_count };
#if defined(NRF52_PLATFORM)
  fs->_lockFS();   // Bluetooth bonds are read and written from another task
#endif
  int err = lfs_traverse(fs->_getFS(), countBlock, &c);
#if defined(NRF52_PLATFORM)
  fs->_unlockFS();
#endif
  if (err != 0 || c.used > cfg->block_count) return false;
  *total = cfg->block_count * cfg->block_size;
  *free_bytes = (cfg->block_count - c.used) * cfg->block_size;
  return true;
#else
  (void)total; (void)free_bytes;
  return false;
#endif
}

static inline int freeKb(FILESYSTEM* fs) {
  uint32_t t, f;
  return space(fs, &t, &f) ? (int)(f / 1024) : -1;
}

}  // namespace FsInfo
