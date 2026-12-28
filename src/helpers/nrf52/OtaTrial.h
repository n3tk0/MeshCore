#pragma once

// The trial of a new image, for firmware without the whole LoRa OTA target (a companion without COMPANION_OTA):
// confirm it, tell whether the image before it is kept, ask our bootloader for it back. The records and what the
// bootloader does with them: OtaStage.h. After a BLE/USB DFU our bootloader (OTA_STAGE_FEAT_DFU_BACKUP, QSPI boards
// whose firmware leaves the QSPI flash free) writes such a record itself.

#include <Arduino.h>
#include <nrf_soc.h>
#include <nrf_sdm.h>
#include "OtaStage.h"
#include "BootGuard.h"

extern "C" uint32_t __flash_arduino_start[];

namespace OtaTrial {

static inline uint32_t appStart() { return (uint32_t) __flash_arduino_start; }

// the record of the last install, if this app is what it installed
static inline const ota_stage_t* last() {
  const ota_stage_t* r = ota_stage_find();
  return r != NULL && r->installed == OTA_STAGE_SET && r->dst == appStart() ? r : NULL;
}

static inline bool unconfirmed() {
  const ota_stage_t* r = last();
  return r != NULL && ota_stage_on_trial(r);
}

// a state word of the record to 0 (the SoftDevice owns the flash while it runs)
static inline bool mark(const uint32_t* word) {
  static const uint32_t zero = 0;   // static: sd_flash_write() reads it later, after a timeout this frame is gone
  uint8_t sd_en = 0;
  sd_softdevice_is_enabled(&sd_en);
  if (sd_en) {
    if (sd_flash_write((uint32_t*) word, (uint32_t*) &zero, 1) != NRF_SUCCESS) return false;
    unsigned long start = millis();
    while (*(volatile const uint32_t*) word != 0 && millis() - start < 200) delay(1);
  } else {
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen;
    while (NRF_NVMC->READY == 0) { }
    *(volatile uint32_t*) word = zero;
    while (NRF_NVMC->READY == 0) { }
    NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren;
    while (NRF_NVMC->READY == 0) { }
  }
  return *(volatile const uint32_t*) word == 0;
}

// the new image works: kept (the bootloader no longer counts its starts)
static inline void confirm() {
  if (unconfirmed()) mark(&last()->confirmed);
}

// an image from before the last update to go back to (not when the last DFU did not change the app)
static inline bool hasPrevious() {
  const ota_stage_t* r = last();
  return r != NULL && (r->flags & OTA_STAGE_BACKUP) && r->rb_started != OTA_STAGE_SET && r->failed != OTA_STAGE_SET
         && r->backup_crc != r->crc;
}

// 0 no, 1 the trial ran out, 2 after crashes, 3 by hand (as NRF52OtaTarget::rolledBack())
static inline int rolledBack() {
  const ota_stage_t* r = ota_stage_find();
  if (r == NULL || r->rb_done != OTA_STAGE_SET) return 0;
  if (r->rb_request == OTA_STAGE_SET) return 3;
  return r->confirmed == OTA_STAGE_SET ? 2 : 1;
}

// asks the bootloader for the image before; restarts (does not return) when it could ask
static inline bool rollback() {
  if (!hasPrevious()) return false;
  const ota_stage_t* r = last();
  uint32_t crc = 0;
  for (uint32_t off = 0; off < r->size; off += 4096) {   // still the app the record is about
    uint32_t n = r->size - off < 4096 ? r->size - off : 4096;
    crc = ota_stage_crc32(crc, (const uint8_t*)(appStart() + off), n);
  }
  if (crc != r->crc) return false;
  if (r->rb_request != OTA_STAGE_SET && !mark(&r->rb_request)) return false;
  BootGuard::deliberate();
  __DSB();
  NVIC_SystemReset();
  return true;
}

}  // namespace OtaTrial
