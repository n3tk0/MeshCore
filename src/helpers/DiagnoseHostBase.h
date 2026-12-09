#pragma once

#include <Arduino.h>
#include <Mesh.h>
#include <target.h>
#include <helpers/Diagnose.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>

#define DIAG_TMP_FILE DIAG_FILE ".tmp"

// What every device gives `diagnose` the same way: the radio's counters and settings, the clock, the
// reset reason, the result file. A MyMesh derives from this for the rest (battery, neighbours, advert, trace).
// The settings are pointers into its prefs, so a test value goes to RAM only and never marks them dirty.
class DiagnoseHostBase : public DiagnoseHost {
protected:
  mesh::Dispatcher* _disp;
  SimpleMeshTables* _tables;
  mesh::RTCClock* _rtc;
  uint8_t* _agc4;                 // prefs.agc_reset_interval (secs / 4)
  uint8_t* _rxgain;               // prefs.rx_boosted_gain
  const uint8_t* _intthresh;
  const int8_t* _txdbm;
  FILESYSTEM* _fs = NULL;         // set at begin(); a companion keeps its files elsewhere and overrides the file calls

  static File openRead(FILESYSTEM* fs, const char* name) {
#if defined(RP2040_PLATFORM)
    return fs->open(name, "r");
#else
    return fs->open(name);
#endif
  }
  static File openWrite(FILESYSTEM* fs, const char* name) {
#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    return fs->open(name, FILE_O_WRITE);
#elif defined(RP2040_PLATFORM)
    return fs->open(name, "w");
#else
    return fs->open(name, "w", true);
#endif
  }

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
  static int countBlock(void* p, lfs_block_t) { (*(lfs_size_t*)p)++; return 0; }
#endif

public:
  DiagnoseHostBase(mesh::Dispatcher* disp, SimpleMeshTables* tables, mesh::RTCClock* rtc, uint8_t* agc4,
                   uint8_t* rxgain, const uint8_t* intthresh, const int8_t* txdbm)
    : _disp(disp), _tables(tables), _rtc(rtc), _agc4(agc4), _rxgain(rxgain), _intthresh(intthresh), _txdbm(txdbm) { }

  void setFs(FILESYSTEM* fs) { _fs = fs; }

  uint32_t nowMs() override { return millis(); }
  bool idleRssi(float& dbm) override { return radio_driver.sampleIdleRSSI(dbm); }
  int noiseFloor() override { return radio_driver.getNoiseFloor(); }
  uint32_t rxOk() override { return radio_driver.getPacketsRecv(); }
  uint32_t rxErrors() override { return radio_driver.getPacketsRecvErrors(); }
  uint32_t dups() override { return _tables->getNumDirectDups() + _tables->getNumFloodDups(); }
  uint32_t txCount() override { return radio_driver.getPacketsSent(); }
  bool transmitting() override { return _disp->isSending(); }
  uint16_t deviceErrors() override { return radio_driver.getLastDeviceErrors(); }
  uint32_t txRepairs() override { return radio_driver.getTxRepairs(); }
  int txPowerDbm() override { return *_txdbm; }
  bool rxGainSupported() override { return radio_driver.supportsRxBoostedGain(); }
  bool rxGain() override { return *_rxgain != 0; }
  void setRxGainTemp(bool on) override {
    *_rxgain = on ? 1 : 0;
    radio_driver.setRxBoostedGainMode(on);
  }
  uint16_t agcSecs() override { return (uint16_t)*_agc4 * 4; }
  void setAgcTemp(uint16_t secs) override { *_agc4 = secs / 4; }
  int intThresh() override { return *_intthresh; }

  bool airtimeLow() override {
    return _disp->refreshTxBudget() < 6UL * radio_driver.getEstAirtimeFor(100);
  }

  // "Brownout (low voltage)" -> "brownout", "Panic / exception reset" -> "panic"
  const char* resetReason() override {
    static char rr[20];
    const char* s = board.getResetReasonString(board.getResetReason());
    int n = 0;
    for (; s[n] && s[n] != '(' && s[n] != '/' && n < (int)sizeof(rr) - 1; n++) rr[n] = tolower((unsigned char)s[n]);
    while (n > 0 && rr[n - 1] == ' ') n--;
    rr[n] = 0;
    return rr;
  }
  bool clockValid() override { return _rtc->getCurrentTime() >= 1735689600UL; }   // 2025-01-01: earlier = no clock yet
  uint32_t unixTime() override { return _rtc->getCurrentTime(); }
  uint32_t uptimeS() override { return millis() / 1000; }

  int fsFreeKb() override {
    if (!_fs) return -1;
#if defined(ESP32)
    return (int)((SPIFFS.totalBytes() - SPIFFS.usedBytes()) / 1024);
#elif defined(RP2040_PLATFORM)
    FSInfo info;
    info.totalBytes = info.usedBytes = 0;
    _fs->info(info);
    return (int)((info.totalBytes - info.usedBytes) / 1024);
#elif defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
    lfs_size_t used = 0;
    const lfs_config* cfg = _fs->_getFS()->cfg;
    if (lfs_traverse(_fs->_getFS(), countBlock, &used) != 0 || used > cfg->block_count) return -1;
    return (int)((cfg->block_count - used) * cfg->block_size / 1024);
#else
    return -1;
#endif
  }

  void saveResult(const char* text) override {
    if (!_fs) return;
    int n = strlen(text);
    _fs->remove(DIAG_TMP_FILE);
    File f = openWrite(_fs, DIAG_TMP_FILE);
    if (!f) return;
    bool ok = f.write((const uint8_t*)text, n) == (size_t)n;
    f.close();
    if (!ok) {   // flash full: no partial file left taking room
      _fs->remove(DIAG_TMP_FILE);
      return;
    }
    _fs->remove(DIAG_FILE);
    _fs->rename(DIAG_TMP_FILE, DIAG_FILE);
  }

  bool loadResult(char* out, int max) override {
    if (!_fs) return false;
    if (!_fs->exists(DIAG_FILE) && _fs->exists(DIAG_TMP_FILE)) _fs->rename(DIAG_TMP_FILE, DIAG_FILE);   // reset between remove and rename
    if (!_fs->exists(DIAG_FILE)) return false;
    File f = openRead(_fs, DIAG_FILE);
    if (!f) return false;
    int n = f.read((uint8_t*)out, max - 1);
    f.close();
    if (n <= 0) return false;
    out[n] = 0;
    return true;
  }
};
