// littlefs v1 for test_flash_cache.cpp (same as test_qspi_fs_split/lfs_host.c)
#include <stdlib.h>
// littlefs asks the FreeRTOS heap for its buffers
void* pvPortMalloc(size_t n) { return malloc(n); }
void vPortFree(void* p) { free(p); }

// littlefs v1 (the Adafruit_LittleFS copy in the nRF52 Arduino framework package) built for the host, so the move
// can be tested on the real file system code. MC_LFS_C / MC_LFS_UTIL_C come from platformio.ini [env:native];
// without the package the test only runs the pure logic.
#if defined(MC_LFS_C) && defined(MC_LFS_UTIL_C) && __has_include(MC_LFS_C)
#include MC_LFS_C
#include MC_LFS_UTIL_C
#endif
