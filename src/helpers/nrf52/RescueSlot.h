#pragma once

// The rescue firmware (boards without QSPI flash, our bootloader mcota3; see OtaStage.h):
//   RescueConfig           the page of settings the repeater keeps for it (identity, admin password, radio)
//   NRF52RescueSlotTarget  the repeater: a LoRa OTA image (OTA_BEGIN_RESCUE) to the rescue firmware's place
//   NRF52MainSlotTarget    the rescue firmware: a whole new app (the delta from nothing) over the broken one

#include <Arduino.h>
#include <helpers/LoraOta.h>
#include <helpers/nrf52/OtaStage.h>
#include <helpers/nrf52/BootGuard.h>
#include <flash/flash_nrf5x.h>
#include <nrf_sdm.h>
#include <nrf_mbr.h>

extern "C" {
  extern uint32_t __flash_arduino_start[];
  extern uint32_t __flash_arduino_end[];
  extern uint32_t __etext[];
  extern uint32_t __data_start__[];
  extern uint32_t __data_end__[];
}

#define RESCUE_CFG_MAGIC   0x31464352u   // "RCF1"
#define RESCUE_BL_SETTINGS 0xFF000u      // bootloader settings: u16 bank_0, u16 bank_0_crc, u32 ?, u32 bank_0_size

struct RescueConfig {
  uint32_t magic;          // RESCUE_CFG_MAGIC
  uint32_t size;           // sizeof(RescueConfig)
  uint8_t prv_key[64];     // the repeater's identity: the rescue firmware answers as the same node
  uint8_t pub_key[32];
  char password[16];       // admin password (only the admin can log in)
  char name[32];
  float freq, bw;          // the repeater's radio
  uint8_t sf, cr;
  int8_t tx_power;
  uint8_t reserved;
  float airtime_factor;
  uint32_t crc;            // CRC-32 of everything above
};

static inline uint32_t rescueCfgCrc(const RescueConfig* c) {
  return ota_stage_crc32(0, (const uint8_t*) c, (uint32_t) offsetof(RescueConfig, crc));
}

// the settings the repeater left, or NULL
static inline const RescueConfig* rescueConfig() {
  const RescueConfig* c = (const RescueConfig*)(uintptr_t) OTA_RESCUE_CFG_ADDR;
  if (c->magic != RESCUE_CFG_MAGIC || c->size != sizeof(RescueConfig) || c->crc != rescueCfgCrc(c)) return NULL;
  return c;
}

// A second record, at +0x100 of the same page with its own size and CRC (RescueConfig stays as it was, so a rescue
// firmware from before it, or a repeater from before it, still read each other's page): the battery. The repeater
// writes the voltage under which the rescue firmware (radio always on) stops and sleeps, as its power steps say
// (`battsave`); 0 = no protection (also when the page has no such record: an older repeater wrote it).
#define RESCUE_CFG_EXT_MAGIC   0x31424352u   // "RCB1"
#define RESCUE_CFG_EXT_OFFSET  0x100u

struct RescueConfigExt {
  uint32_t magic;          // RESCUE_CFG_EXT_MAGIC
  uint32_t size;           // sizeof(RescueConfigExt); another size (a later version) is not read: no battery limit then
  uint16_t off_mv;         // sleep under this (0: never)
  uint16_t reserved;
  float adc_mult;          // the repeater's ADC multiplier (0: the board's own)
  uint32_t crc;            // CRC-32 of everything above
};

static_assert(sizeof(RescueConfig) <= RESCUE_CFG_EXT_OFFSET, "RescueConfig must end before its extension record");
static_assert(RESCUE_CFG_EXT_OFFSET + sizeof(RescueConfigExt) <= OTA_RESCUE_WANT_ADDR - OTA_RESCUE_CFG_ADDR,
              "the sticky-rescue words (OtaStage.h) are at the end of the page");

static inline uint32_t rescueCfgExtCrc(const RescueConfigExt* e) {
  return ota_stage_crc32(0, (const uint8_t*) e, (uint32_t) offsetof(RescueConfigExt, crc));
}

static inline const RescueConfigExt* rescueConfigExt() {
  const RescueConfigExt* e = (const RescueConfigExt*)(uintptr_t)(OTA_RESCUE_CFG_ADDR + RESCUE_CFG_EXT_OFFSET);
  if (e->magic != RESCUE_CFG_EXT_MAGIC || e->size != sizeof(RescueConfigExt) || e->crc != rescueCfgExtCrc(e)) return NULL;
  return e;
}

// written only when it changed (one page, erased each time; the sticky-rescue words at its end are kept)
static inline bool rescueConfigSave(RescueConfig& c, RescueConfigExt& e) {
  c.magic = RESCUE_CFG_MAGIC;
  c.size = sizeof(RescueConfig);
  c.crc = rescueCfgCrc(&c);
  e.magic = RESCUE_CFG_EXT_MAGIC;
  e.size = sizeof(RescueConfigExt);
  e.crc = rescueCfgExtCrc(&e);
  const void* at_c = (const void*)(uintptr_t) OTA_RESCUE_CFG_ADDR;
  const void* at_e = (const void*)(uintptr_t)(OTA_RESCUE_CFG_ADDR + RESCUE_CFG_EXT_OFFSET);
  bool same_c = memcmp(at_c, &c, sizeof(c)) == 0, same_e = memcmp(at_e, &e, sizeof(e)) == 0;
  if (same_c && same_e) return true;
  if (!same_c && flash_nrf5x_write(OTA_RESCUE_CFG_ADDR, &c, sizeof(c)) < 0) return false;
  if (!same_e && flash_nrf5x_write(OTA_RESCUE_CFG_ADDR + RESCUE_CFG_EXT_OFFSET, &e, sizeof(e)) < 0) return false;
  flash_nrf5x_flush();
  return memcmp(at_c, &c, sizeof(c)) == 0 && memcmp(at_e, &e, sizeof(e)) == 0;
}

// The sticky-rescue words (OtaStage.h) erased: the app ran well after a try, or a new image is in place. One page
// write; the rest of the page (RescueConfig) is kept. Nothing to do (and no write) when no word was ever written.
static inline bool rescueWantErase() {
  if (!ota_rescue_want_dirty()) return true;
  uint8_t erased[OTA_RESCUE_WANT_WORDS * 4];
  memset(erased, 0xFF, sizeof(erased));
  if (flash_nrf5x_write(OTA_RESCUE_WANT_ADDR, erased, sizeof(erased)) < 0) return false;
  flash_nrf5x_flush();
  return !ota_rescue_want_dirty();
}

static inline void rescueFeedWatchdog() {
  if (NRF_WDT->RUNSTATUS) {
    for (uint32_t r = 0; r < 8; r++) {
      if (NRF_WDT->RREN & (1UL << r)) NRF_WDT->RR[r] = WDT_RR_RR_Reload;
    }
  }
}

static inline uint32_t rescueFlashCrc32(uint32_t addr, uint32_t size) {
  uint32_t crc = 0;
  for (uint32_t off = 0; off < size; off += 4096) {
    uint32_t n = size - off < 4096 ? size - off : 4096;
    crc = ota_stage_crc32(crc, (const uint8_t*)(uintptr_t)(addr + off), n);
    rescueFeedWatchdog();
  }
  return crc;
}

// our bootloader can start a rescue firmware (mcota3)
static inline bool rescueBootloader() {
  const volatile uint32_t* info = (const volatile uint32_t*) OTA_STAGE_BL_INFO_ADDR;
  return info[0] == OTA_STAGE_BL_INFO_MAGIC && (info[1] & OTA_STAGE_FEAT_RESCUE) != 0;
}

// ... and keeps the rescue firmware over a power cut, and counts its tries of the app (mcota4)
static inline bool rescueBootloaderSticky() {
  const volatile uint32_t* info = (const volatile uint32_t*) OTA_STAGE_BL_INFO_ADDR;
  return info[0] == OTA_STAGE_BL_INFO_MAGIC && (info[1] & OTA_STAGE_FEAT_STICKY) != 0;
}

// The rescue firmware's place, written by the repeater. The image is a whole one (the delta comes from nothing);
// its info block is dropped first and written last, so the bootloader never starts half of one.
class NRF52RescueSlotTarget : public OtaTarget {
  uint32_t _size, _pos;

public:
  NRF52RescueSlotTarget() : _size(0), _pos(0) { }

  // this board can have one: our bootloader, the file system right after the region, the app before it
  static bool possible() {
    uint32_t img_end = (uint32_t) __etext + ((uint32_t) __data_end__ - (uint32_t) __data_start__);
    return rescueBootloader() && (uint32_t) __flash_arduino_end == OTA_RESCUE_END && img_end <= OTA_RESCUE_START;
  }
  static bool installed() { return ota_rescue_info() != NULL; }
  // the installed one is whole (reads 124 KB: seconds, not for every INFO)
  static bool intact() {
    const ota_rescue_info_t* i = ota_rescue_info();
    return i != NULL && rescueFlashCrc32(OTA_RESCUE_START, i->size) == i->crc;
  }

  uint8_t platform() const override { return OTA_PLATFORM_NRF52; }
  uint32_t imageSize() override { return 0; }
  bool fromNothing() override { return true; }
  bool readImage(uint32_t offset, uint8_t* dest, size_t len) override { return false; }
  uint32_t maxNewSize() override { return possible() ? OTA_RESCUE_MAX : 0; }

  bool beginNew(uint32_t size) override {
    if (size < 256 || size > maxNewSize()) return false;
    static const uint8_t gone[sizeof(ota_rescue_info_t)] = { 0 };
    if (flash_nrf5x_write(OTA_RESCUE_INFO_ADDR, gone, sizeof(gone)) < 0) return false;
    flash_nrf5x_flush();
    _size = size;
    _pos = 0;
    return ota_rescue_info() == NULL;
  }

  bool writeNew(const uint8_t* src, size_t len) override {
    if (_pos + len > _size) return false;
    if (flash_nrf5x_write(OTA_RESCUE_START + _pos, src, len) < 0) return false;
    _pos += len;
    return true;
  }

  bool finishNew() override {
    flash_nrf5x_flush();
    return _pos == _size;
  }

  bool readNew(uint32_t offset, uint8_t* dest, size_t len) override {
    if (offset > _size || len > _size - offset) return false;
    memcpy(dest, (const void*)(uintptr_t)(OTA_RESCUE_START + offset), len);
    return true;
  }

  void abortNew() override {
    flash_nrf5x_flush();
    _pos = 0;
  }

  bool newLooksBootable() override {
    const uint32_t* v = (const uint32_t*)(uintptr_t) OTA_RESCUE_START;
    return v[0] > 0x20000000 && v[0] <= 0x20040000 && (v[0] & 3) == 0
           && (v[1] & 1) && v[1] > OTA_RESCUE_START && v[1] < OTA_RESCUE_START + _size;
  }

  void commit() override { }

  bool commitSide() override {
    flash_nrf5x_flush();
    if (_pos != _size || _size == 0) return false;
    ota_rescue_info_t info;
    info.magic = OTA_RESCUE_MAGIC;
    info.size = _size;
    info.crc = rescueFlashCrc32(OTA_RESCUE_START, _size);
    info.inv = ~OTA_RESCUE_MAGIC;
    if (flash_nrf5x_write(OTA_RESCUE_INFO_ADDR, &info, sizeof(info)) < 0) return false;
    flash_nrf5x_flush();
    return intact();
  }
};

// CRC16 as the Adafruit bootloader checks the app (crc16_compute of the nRF5 SDK); start with 0xFFFF
static inline uint16_t rescueCrc16(uint16_t crc, const uint8_t* p, uint32_t len) {
  while (len--) {
    crc = (uint8_t)(crc >> 8) | (crc << 8);
    crc ^= *p++;
    crc ^= (uint8_t)(crc & 0xFF) >> 4;
    crc ^= (crc << 8) << 4;
    crc ^= ((crc & 0xFF) << 4) << 1;
  }
  return crc;
}

// The rescue firmware: a whole new app straight over the broken one. The bootloader settings say "no valid
// app" from the first write on, so a power cut half way brings the rescue firmware back, not half an app.
class NRF52MainSlotTarget : public OtaTarget {
  uint32_t _size, _pos;
  uint8_t _page[4096] __attribute__((aligned(4)));
  uint32_t _page_off;

  static uint32_t appStart() { return SD_SIZE_GET(MBR_SIZE); }   // right after the SoftDevice

  // the first 8 words of the settings, as they are now
  static void readSettings(uint32_t* w) {
    memcpy(w, (const void*)(uintptr_t) RESCUE_BL_SETTINGS, 8 * 4);
  }

  static void nvmcEnsureReady() {
    uint8_t sd_en = 0;
    sd_softdevice_is_enabled(&sd_en);
    if (sd_en) sd_softdevice_disable();
  }

  static void nvmcErasePage(uint32_t addr) {
    nvmcEnsureReady();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een;
    while (NRF_NVMC->READY == 0) { }
    NRF_NVMC->ERASEPAGE = addr;
    while (NRF_NVMC->READY == 0) { }
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    while (NRF_NVMC->READY == 0) { }
  }

  static void nvmcWriteWords(uint32_t addr, const uint32_t* src, uint32_t words) {
    nvmcEnsureReady();
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
    while (NRF_NVMC->READY == 0) { }
    volatile uint32_t* dst = (volatile uint32_t*)(uintptr_t) addr;
    for (uint32_t i = 0; i < words; i++) {
      dst[i] = src[i];
      while (NRF_NVMC->READY == 0) { }
    }
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    while (NRF_NVMC->READY == 0) { }
  }

  // erases the entire 4 KB settings page (including staged install records) and writes w[0..7]
  static bool writeSettingsPage(const uint32_t w[8]) {
    nvmcErasePage(RESCUE_BL_SETTINGS);
    nvmcWriteWords(RESCUE_BL_SETTINGS, w, 8);
    return memcmp((const void*)(uintptr_t) RESCUE_BL_SETTINGS, w, 8 * 4) == 0;
  }

  bool flushPage(uint32_t page_start) {
    rescueFeedWatchdog();
    uint32_t addr = appStart() + page_start;
    nvmcErasePage(addr);
    nvmcWriteWords(addr, (const uint32_t*) _page, sizeof(_page) / 4);
    return memcmp((const void*)(uintptr_t) addr, _page, sizeof(_page)) == 0;
  }

public:
  NRF52MainSlotTarget() : _size(0), _pos(0), _page_off(0) { }

  uint8_t platform() const override { return OTA_PLATFORM_NRF52; }
  uint32_t imageSize() override { return 0; }
  bool fromNothing() override { return true; }
  bool readImage(uint32_t offset, uint8_t* dest, size_t len) override { return false; }
  uint32_t maxNewSize() override {
    uint32_t start = appStart();
    return start >= 0x1000 && start < OTA_RESCUE_START ? OTA_RESCUE_START - start : 0;
  }

  bool beginNew(uint32_t size) override {
    if (size < 256 || size > maxNewSize()) return false;
    uint32_t w[8];
    readSettings(w);
    w[0] &= 0xFFFF0000u;   // bank_0 = 0: no valid app while it is written
    if (!writeSettingsPage(w)) return false;
    _size = size;
    _pos = 0;
    _page_off = 0;
    memset(_page, 0xFF, sizeof(_page));
    return true;
  }

  bool writeNew(const uint8_t* src, size_t len) override {
    if (_pos > _size || len > _size - _pos) return false;
    while (len > 0) {
      size_t room = sizeof(_page) - _page_off;
      size_t n = len < room ? len : room;
      memcpy(&_page[_page_off], src, n);
      _page_off += n;
      _pos += n;
      src += n;
      len -= n;
      if (_page_off == sizeof(_page)) {
        if (!flushPage(_pos - sizeof(_page))) return false;
        _page_off = 0;
        memset(_page, 0xFF, sizeof(_page));
      }
    }
    return true;
  }

  bool finishNew() override {
    if (_pos != _size) return false;
    if (_page_off > 0) {
      if (!flushPage(_pos - _page_off)) return false;
      _page_off = 0;
    }
    return true;
  }

  bool readNew(uint32_t offset, uint8_t* dest, size_t len) override {
    if (offset > _size || len > _size - offset) return false;
    memcpy(dest, (const void*)(uintptr_t)(appStart() + offset), len);
    return true;
  }

  void abortNew() override {
    _pos = 0;
    _page_off = 0;
  }

  bool newLooksBootable() override {
    const uint32_t* v = (const uint32_t*)(uintptr_t) appStart();
    return v[0] > 0x20000000 && v[0] <= 0x20040000 && (v[0] & 3) == 0
           && (v[1] & 1) && v[1] > appStart() && v[1] < appStart() + _size;
  }

  // valid again with the new image's CRC16 (checked by the bootloader at every start); the page is written
  // anew (the records were cleared at beginNew)
  void commit() override {
    if (_pos != _size || _size == 0) return;
    uint16_t crc = 0xFFFF;
    for (uint32_t off = 0; off < _size; off += 4096) {
      uint32_t n = _size - off < 4096 ? _size - off : 4096;
      crc = rescueCrc16(crc, (const uint8_t*)(uintptr_t)(appStart() + off), n);
      rescueFeedWatchdog();
    }
    uint32_t w[8];
    readSettings(w);
    w[0] = 0x00000001u | ((uint32_t) crc << 16);
    w[2] = _size;
    if (!writeSettingsPage(w)) return;
    // a new app: the rescue firmware is not wanted at every start any more. After the app is valid: a power cut
    // in this page write then only costs the rescue settings (the app writes them again at its start), and a
    // word left set only starts the rescue firmware once more, which tries the app after 30 min.
    if (ota_rescue_want_dirty()) {
      memcpy(_page, (const void*)(uintptr_t) OTA_RESCUE_CFG_ADDR, sizeof(_page));
      memset(&_page[OTA_RESCUE_WANT_ADDR - OTA_RESCUE_CFG_ADDR], 0xFF, OTA_RESCUE_WANT_WORDS * 4);
      rescueFeedWatchdog();
      nvmcErasePage(OTA_RESCUE_CFG_ADDR);
      nvmcWriteWords(OTA_RESCUE_CFG_ADDR, (const uint32_t*) _page, sizeof(_page) / 4);
    }
    BootGuard::deliberate();
    __DSB();
    NVIC_SystemReset();
  }
};
