#pragma once

// Companions with the file system in the QSPI flash (-D QSPIFLASH=1: Xiao, T-Echo, Wio Tracker L1, ThinkNode M1,
// ikoka...) keep it in the first MB (QSPI_FS_1MB, on by default; -D QSPI_FS_1MB=0 keeps the whole flash as before).
// The upper half is then free for the bootloader's app backup (OtaStage.h: OTA_DFU_BACKUP_ADDR...).
//
// Use from one file only (companion main.cpp):  DataStore store(InternalFS, QSPI_FS, rtc_clock);
// and in setup():  qspiFsBegin(watchdogFeed)  instead of QSPIFlash.begin().
// How: QspiFsSplitEngine.h (the move, with an archive so a power cut never loses the files),
// QspiFsSplitCore.h (the logic the host test covers).

#if defined(NRF52_PLATFORM) && defined(QSPIFLASH)

#include <MeshCore.h>
#include <CustomLFS_QSPIFlash.h>
#include "OtaStage.h"

#ifndef QSPI_FS_1MB
  #define QSPI_FS_1MB 1
#endif

// The flash may be in deep power down (a repeater firmware flashed before leaves it so): wake it by hand on the
// pins, as QspiStorage::on() and the bootloader do, before the QSPI peripheral is started.
static inline void qspiFsWake() {
  uint32_t sck = g_ADigitalPinMap[PIN_QSPI_SCK], cs = g_ADigitalPinMap[PIN_QSPI_CS], io0 = g_ADigitalPinMap[PIN_QSPI_IO0];
  nrf_gpio_pin_set(cs);
  nrf_gpio_cfg_output(cs);
  nrf_gpio_pin_clear(sck);
  nrf_gpio_cfg_output(sck);
  nrf_gpio_cfg_output(io0);
  nrf_gpio_pin_set(g_ADigitalPinMap[PIN_QSPI_IO2]);
  nrf_gpio_cfg_output(g_ADigitalPinMap[PIN_QSPI_IO2]);
  nrf_gpio_pin_set(g_ADigitalPinMap[PIN_QSPI_IO3]);
  nrf_gpio_cfg_output(g_ADigitalPinMap[PIN_QSPI_IO3]);
  nrf_gpio_pin_clear(cs);
  for (int b = 7; b >= 0; b--) {
    nrf_gpio_pin_write(io0, (0xAB >> b) & 1);
    nrf_gpio_pin_set(sck);
    nrf_gpio_pin_clear(sck);
  }
  nrf_gpio_pin_set(cs);
  delayMicroseconds(50);   // tRES1
}

#if QSPI_FS_1MB

#define QFS_LOG(...) MESH_DEBUG_PRINTLN(__VA_ARGS__)
#include <new>
#include "QspiFsSplitEngine.h"

// The bootloader copies this app to the QSPI flash only if it has this word and the signature (below) is there.
extern "C" __attribute__((used, aligned(4))) const uint32_t mc_ota_qspi_fs1m = OTA_QSPI_FS1M_MAGIC;

// CustomLFS_QSPIFlash with a switchable block count (its _configure_lfs() is private: the count is changed in
// _lfs_config after begin(); littlefs v1 does not check it against the superblock when it mounts).
class QspiFlashFs : public CustomLFS_QSPIFlash {
public:
  void setSmall(bool small) {
    _lfs_config.block_count = small ? QFS_SMALL_BLOCKS : getFlashSize() / getSectorSize();
  }
  bool mountWith(bool small) { setSmall(small); return Adafruit_LittleFS::begin(&_lfs_config); }
  bool formatSmall() {
    Adafruit_LittleFS::end();
    setSmall(true);
    return Adafruit_LittleFS::format() && Adafruit_LittleFS::begin(&_lfs_config);
  }
  void unmountFs() { Adafruit_LittleFS::end(); }
  bool isMounted() const { return _mounted; }
};

class QfsDeviceHost : public QfsHost {
public:
  QfsDeviceHost(QspiFlashFs& f, void (*feedFn)()) : f(f), feedFn(feedFn) {}
  lfs_t* fs() override { return f._getFS(); }
  bool rawRead(uint32_t a, void* b, uint32_t n) override { return f.rawRead(a, b, n); }
  bool rawWrite(uint32_t a, const void* b, uint32_t n) override { return f.rawWrite(a, b, n); }
  bool rawErase(uint32_t a) override { return f.rawErase(a); }
  void unmount() override { f.unmountFs(); }
  bool mountSmall() override { return f.mountWith(true); }
  bool mountFull() override { return f.mountWith(false); }
  bool formatSmall() override { return f.formatSmall(); }
  bool mounted() override { return f.isMounted(); }
  void feed() override { if (feedFn) feedFn(); }
private:
  QspiFlashFs& f;
  void (*feedFn)();
};

QspiFlashFs qspi_fs;
#define QSPI_FS qspi_fs

// Start the QSPI flash and mount the file system, in the first MB when it can be moved there.
static inline bool qspiFsBegin(void (*feed)()) {
  qspiFsWake();
  if (!qspi_fs.begin()) return false;
  (void) *(const volatile uint32_t*) &mc_ota_qspi_fs1m;   // read once: the linker keeps the word in the image
  if (qspi_fs.getFlashSize() != OTA_STAGE_QSPI_SIZE) {    // other sizes: the layout of OtaStage.h does not apply
    QFS_LOG("QSPI FS: flash is not 2 MB: whole flash, no app backup");
    return true;
  }
  // on the heap: the engine holds about 1.2 KB of buffers, and the loop task's stack is not large
  QfsDeviceHost* host = new (std::nothrow) QfsDeviceHost(qspi_fs, feed);
  QfsEngine* eng = host ? new (std::nothrow) QfsEngine(*host) : nullptr;
  if (eng) {
    QfsResult r = eng->boot();
    QFS_LOG("QSPI FS: result %d (0 small, 1 moved, 2 finished a cut move, 3 stays whole, 4 error)", (int)r);
    delete eng;
  }
  delete host;
  return qspi_fs.isMounted();
}

// Instead of qspiFsBegin() when the start hung again and again in the file steps: start the flash and
// format the file system (QfsEngine::wipe(): small, no archive left). Contacts, channels, stored adverts lost.
static inline bool qspiFsWipe(void (*feed)()) {
  qspiFsWake();
  if (!qspi_fs.begin()) return false;
  (void) *(const volatile uint32_t*) &mc_ota_qspi_fs1m;
  if (qspi_fs.getFlashSize() != OTA_STAGE_QSPI_SIZE) return qspi_fs.format() && qspi_fs.isMounted();   // begin() once only
  QfsDeviceHost* host = new (std::nothrow) QfsDeviceHost(qspi_fs, feed);
  QfsEngine* eng = host ? new (std::nothrow) QfsEngine(*host) : nullptr;
  bool ok = false;   // out of memory: not formatted, so not "ok" either (the damaged file system stays unused)
  if (eng) {
    QfsResult r = eng->wipe();
    QFS_LOG("QSPI FS: wipe result %d (0 ok, 4 error)", (int)r);
    ok = r == QFS_R_SMALL;
    delete eng;
  }
  delete host;
  return ok && qspi_fs.isMounted();
}

#else   // QSPI_FS_1MB == 0

#define QSPI_FS QSPIFlash
static inline bool qspiFsBegin(void (*)()) { qspiFsWake(); return QSPIFlash.begin(); }   // a rollback leaves it asleep
// begin() refuses a second call (CustomLFS: QSPI already started); format() unmounts, formats and mounts again
static inline bool qspiFsWipe(void (*)()) { qspiFsWake(); return QSPIFlash.begin() && QSPIFlash.format(); }

#endif

#endif
