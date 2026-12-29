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

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
static inline int countBlock(void* p, lfs_block_t) { (*(lfs_size_t*)p)++; return 0; }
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
  lfs_size_t used = 0;
  const lfs_config* cfg = fs->_getFS()->cfg;
  if (lfs_traverse(fs->_getFS(), countBlock, &used) != 0 || used > cfg->block_count) return false;
  *total = cfg->block_count * cfg->block_size;
  *free_bytes = (cfg->block_count - used) * cfg->block_size;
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
